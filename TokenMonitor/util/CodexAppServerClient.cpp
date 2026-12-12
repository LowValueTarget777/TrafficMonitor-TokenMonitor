#include "CodexAppServerClient.h"

#include "../core/JsonUtils.h"
#include "StringUtils.h"

#include <Windows.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <filesystem>
#include <cctype>
#include <ctime>
#include <iomanip>
#include <memory>
#include <optional>
#include <sstream>
#include <string_view>
#include <vector>

namespace
{
constexpr unsigned long kDefaultTimeoutMs = 8000;
constexpr unsigned long kPollWaitMs = 25;
constexpr const char* kInitializeRequestId = "initialize_1";
constexpr const char* kRateLimitsReadRequestId = "rate_limits_read_1";

struct HandleCloser
{
    void operator()(HANDLE handle) const
    {
        if (handle != nullptr && handle != INVALID_HANDLE_VALUE)
        {
            CloseHandle(handle);
        }
    }
};

using UniqueHandle = std::unique_ptr<void, HandleCloser>;

std::wstring FormatUnixTimestamp(long long unix_timestamp)
{
    if (unix_timestamp <= 0)
    {
        return {};
    }

    const auto time_point = std::chrono::system_clock::from_time_t(static_cast<std::time_t>(unix_timestamp));
    const std::time_t time_value = std::chrono::system_clock::to_time_t(time_point);
    std::tm local_time{};
    localtime_s(&local_time, &time_value);

    std::wostringstream stream;
    stream << std::put_time(&local_time, L"%Y-%m-%d %H:%M:%S");
    return stream.str();
}

long long CurrentUnixTimestamp()
{
    return static_cast<long long>(std::chrono::system_clock::to_time_t(std::chrono::system_clock::now()));
}

void FinalizeWindow(CodexQuotaWindow* window)
{
    if (window == nullptr || window->used_percent < 0)
    {
        return;
    }

    window->used_percent = std::clamp(window->used_percent, 0, 100);
    window->remaining_percent = 100 - window->used_percent;
}

void AssignWindow(CodexQuotaSnapshot* snapshot, const CodexQuotaWindow& window)
{
    if (snapshot == nullptr || window.window_minutes <= 0)
    {
        return;
    }

    if (window.window_minutes == 300)
    {
        snapshot->five_hour = window;
        FinalizeWindow(&snapshot->five_hour);
        return;
    }

    if (window.window_minutes == 10080)
    {
        snapshot->weekly = window;
        FinalizeWindow(&snapshot->weekly);
    }
}

std::optional<int> ExtractIntValue(const std::string& json, const char* camel_key, const char* snake_key)
{
    const auto value = JsonUtils::ExtractInt(json, camel_key);
    return value ? value : JsonUtils::ExtractInt(json, snake_key);
}

std::optional<long long> ExtractLongLongValue(const std::string& json, const char* camel_key, const char* snake_key)
{
    auto value = JsonUtils::ExtractDouble(json, camel_key);
    if (!value)
        value = JsonUtils::ExtractDouble(json, snake_key);
    if (!value || *value < 0 || *value > 32503680000.0)
        return std::nullopt;
    return static_cast<long long>(*value);
}

bool ParseRateLimitWindow(const std::string& window_json, long long source_timestamp_unix, CodexQuotaWindow* window, std::wstring* error_message)
{
    if (window == nullptr)
    {
        if (error_message != nullptr)
        {
            *error_message = L"RPC quota window output pointer is null.";
        }
        return false;
    }

    const double used = JsonUtils::ExtractDouble(window_json, "usedPercent").value_or(
        JsonUtils::ExtractDouble(window_json, "used_percent").value_or(-1));
    window->used_percent = used < 0 ? -1 : static_cast<int>(std::round((std::min)(100.0, used)));
    window->window_minutes = ExtractIntValue(window_json, "windowDurationMins", "window_duration_mins").value_or(0);
    if (window->window_minutes <= 0)
    {
        window->window_minutes = ExtractIntValue(window_json, "windowMinutes", "window_minutes").value_or(0);
    }

    window->reset_after_seconds = ExtractIntValue(window_json, "resetAfterSeconds", "reset_after_seconds").value_or(0);
    window->reset_at_unix = ExtractLongLongValue(window_json, "resetsAt", "resets_at").value_or(0);
    if (window->reset_at_unix <= 0)
    {
        window->reset_at_unix = ExtractLongLongValue(window_json, "resetAt", "reset_at").value_or(0);
    }

    if (window->used_percent < 0 || window->window_minutes <= 0)
    {
        if (error_message != nullptr)
        {
            *error_message = L"RPC quota window is missing usage fields.";
        }
        return false;
    }

    if (window->reset_at_unix == 0 && window->reset_after_seconds > 0 && source_timestamp_unix > 0)
        window->reset_at_unix = source_timestamp_unix + window->reset_after_seconds;
    if (window->reset_after_seconds <= 0 && window->reset_at_unix > 0 && source_timestamp_unix > 0)
    {
        window->reset_after_seconds = static_cast<int>(std::clamp(window->reset_at_unix - source_timestamp_unix, 0LL, 2147483647LL));
    }

    return true;
}

bool TryExtractRateLimitsSnapshot(const std::string& result_json, long long source_timestamp_unix, CodexQuotaSnapshot* snapshot, std::wstring* plan_type, std::wstring* error_message)
{
    if (snapshot == nullptr)
    {
        return false;
    }

    auto try_parse_container = [&](const std::string& container_json) {
        if (!IsCodexLimitGroup(container_json))
            return false;
        if (JsonUtils::GetValueType(container_json, "primary") == JsonUtils::ValueType::Null &&
            JsonUtils::GetValueType(container_json, "secondary") == JsonUtils::ValueType::Null)
        {
            *snapshot = {};
            snapshot->explicit_empty = true;
            return true;
        }
        CodexQuotaSnapshot candidate;
        const std::optional<std::string> primary_json = JsonUtils::ExtractObject(container_json, "primary");
        const std::optional<std::string> secondary_json = JsonUtils::ExtractObject(container_json, "secondary");
        CodexQuotaWindow primary;
        CodexQuotaWindow secondary;
        std::wstring parse_error;
        const bool has_primary = primary_json.has_value() && ParseRateLimitWindow(*primary_json, source_timestamp_unix, &primary, &parse_error);
        const bool has_secondary = secondary_json.has_value() && ParseRateLimitWindow(*secondary_json, source_timestamp_unix, &secondary, &parse_error);
        if (has_primary)
        {
            AssignWindow(&candidate, primary);
        }
        if (has_secondary)
        {
            AssignWindow(&candidate, secondary);
        }

        candidate.has_data = candidate.five_hour.remaining_percent >= 0 || candidate.weekly.remaining_percent >= 0;
        if (!candidate.has_data)
        {
            return false;
        }

        const std::optional<std::string> plan = JsonUtils::ExtractString(result_json, "planType");
        const std::optional<std::string> snake_plan = JsonUtils::ExtractString(container_json, "plan_type");
        candidate.plan_type = Utf8ToWide(plan.value_or(snake_plan.value_or("unknown")));
        *snapshot = candidate;
        if (plan_type != nullptr)
        {
            *plan_type = candidate.plan_type;
        }
        return true;
    };

    if (const std::optional<std::string> rate_limits_by_id = JsonUtils::ExtractObject(result_json, "rateLimitsByLimitId"); rate_limits_by_id.has_value())
    {
        if (JsonUtils::GetValueType(*rate_limits_by_id, "codex") != JsonUtils::ValueType::Missing)
        {
            const auto group = JsonUtils::ExtractObject(*rate_limits_by_id, "codex");
            if (group && try_parse_container(*group))
                return true;
            // An explicit empty group must suppress compatibility and session data.
            *snapshot = {};
            snapshot->explicit_empty = true;
            return true;
        }
    }

    if (const std::optional<std::string> compatibility_rate_limits = JsonUtils::ExtractObject(result_json, "rateLimits");
        compatibility_rate_limits.has_value() && try_parse_container(*compatibility_rate_limits))
    {
        return true;
    }

    if (const std::optional<std::string> compatibility_rate_limits = JsonUtils::ExtractObject(result_json, "rate_limits");
        compatibility_rate_limits.has_value() && try_parse_container(*compatibility_rate_limits))
    {
        return true;
    }

    if (error_message != nullptr)
    {
        *error_message = L"RPC rate limit response does not contain a recognized quota window.";
    }
    return false;
}

bool IsJsonTranscriptLine(const std::string& line)
{
    for (const char ch : line)
    {
        if (std::isspace(static_cast<unsigned char>(ch)) != 0)
        {
            continue;
        }

        return ch == '{' || ch == '[';
    }

    return false;
}

std::wstring FormatWindowsErrorMessage(unsigned long error_code)
{
    wchar_t* buffer = nullptr;
    const unsigned long size = FormatMessageW(
        FORMAT_MESSAGE_ALLOCATE_BUFFER | FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_IGNORE_INSERTS,
        nullptr,
        error_code,
        0,
        reinterpret_cast<wchar_t*>(&buffer),
        0,
        nullptr);
    std::wstring message;
    if (size > 0 && buffer != nullptr)
    {
        message.assign(buffer, size);
        while (!message.empty() && (message.back() == L'\r' || message.back() == L'\n'))
        {
            message.pop_back();
        }
    }
    LocalFree(buffer);
    return message.empty() ? L"Windows error " + std::to_wstring(error_code) : message;
}

bool WriteAll(HANDLE handle, const std::string& text, std::wstring* error_message)
{
    const char* data = text.data();
    size_t remaining = text.size();
    while (remaining > 0)
    {
        const DWORD chunk_size = static_cast<DWORD>((std::min)(remaining, static_cast<size_t>(4096)));
        DWORD written = 0;
        if (!WriteFile(handle, data, chunk_size, &written, nullptr))
        {
            if (error_message != nullptr)
            {
                *error_message = L"\u65e0\u6cd5\u5199\u5165 Codex \u8bf7\u6c42\uff0c" + FormatWindowsErrorMessage(GetLastError());
            }
            return false;
        }

        data += written;
        remaining -= written;
    }

    return true;
}

bool IsExpectedRpcResultId(const std::string& line, const char* expected_id)
{
    const std::optional<std::string> id = JsonUtils::ExtractString(line, "id");
    return id.has_value() && *id == expected_id;
}

bool IsSuccessfulRpcResponseLine(const std::string& line, const char* expected_id)
{
    return IsJsonTranscriptLine(line) &&
        JsonUtils::IsValidObject(line) && IsExpectedRpcResultId(line, expected_id) &&
        JsonUtils::ExtractObject(line, "result").has_value() &&
        !JsonUtils::ExtractObject(line, "error").has_value();
}

}

std::vector<std::string> BuildCodexRpcRequestLines()
{
    return {
        R"({"id":"initialize_1","method":"initialize","params":{"clientInfo":{"name":"TokenMonitor","version":"1.3.0"}}})",
        R"({"method":"initialized","params":{}})",
        R"({"id":"rate_limits_read_1","method":"account/rateLimits/read","params":{}})"
    };
}

std::optional<std::string> CodexRpcRequestSequencer::TakeNextRequest()
{
    const std::vector<std::string> requests = BuildCodexRpcRequestLines();
    if (requests.size() != 3)
    {
        return std::nullopt;
    }

    switch (state_)
    {
    case State::SendInitialize:
        state_ = State::WaitForInitialize;
        return requests[0];
    case State::SendInitialized:
        state_ = State::SendRateLimitsRead;
        return requests[1];
    case State::SendRateLimitsRead:
        state_ = State::WaitForRateLimitsRead;
        return requests[2];
    case State::WaitForInitialize:
    case State::WaitForRateLimitsRead:
    case State::Complete:
        return std::nullopt;
    }

    return std::nullopt;
}

void CodexRpcRequestSequencer::ObserveResponse(const std::string& response_line)
{
    if (state_ == State::WaitForInitialize && IsSuccessfulRpcResponseLine(response_line, kInitializeRequestId))
    {
        state_ = State::SendInitialized;
    }
    else if (state_ == State::WaitForRateLimitsRead && IsSuccessfulRpcResponseLine(response_line, kRateLimitsReadRequestId))
    {
        state_ = State::Complete;
    }
}

unsigned long GetCodexRpcRemainingTimeoutMs(unsigned long long start_tick, unsigned long timeout_ms, unsigned long long now_tick)
{
    const unsigned long long elapsed_ms = now_tick - start_tick;
    if (elapsed_ms >= timeout_ms)
    {
        return 0;
    }
    return timeout_ms - static_cast<unsigned long>(elapsed_ms);
}

unsigned long BoundCodexRpcWaitToDeadline(unsigned long long start_tick, unsigned long timeout_ms, unsigned long long now_tick, unsigned long requested_wait_ms)
{
    return (std::min)(requested_wait_ms, GetCodexRpcRemainingTimeoutMs(start_tick, timeout_ms, now_tick));
}

bool ParseCodexRpcTranscript(const std::vector<std::string>& stdout_lines, long long source_timestamp_unix, CodexQuotaSnapshot* snapshot, std::wstring* error_message)
{
    if (snapshot == nullptr)
    {
        if (error_message != nullptr)
        {
            *error_message = L"RPC transcript output pointer is null.";
        }
        return false;
    }

    *snapshot = CodexQuotaSnapshot{};
    bool saw_json_line = false;
    bool saw_rate_limits_result = false;

    const long long effective_timestamp = source_timestamp_unix > 0 ? source_timestamp_unix : CurrentUnixTimestamp();
    for (const std::string& line : stdout_lines)
    {
        if (!IsJsonTranscriptLine(line) || !JsonUtils::IsValidObject(line))
        {
            continue;
        }

        saw_json_line = true;
        const std::optional<std::string> result_json = JsonUtils::ExtractObject(line, "result");
        if (!result_json.has_value())
        {
            continue;
        }

        if (IsExpectedRpcResultId(line, kRateLimitsReadRequestId) &&
            TryExtractRateLimitsSnapshot(*result_json, effective_timestamp, snapshot, &snapshot->plan_type, error_message))
        {
            saw_rate_limits_result = true;
        }
    }

    if (!saw_json_line)
    {
        if (error_message != nullptr)
        {
            *error_message = L"RPC transcript did not contain any JSON output lines.";
        }
        return false;
    }

    if (!saw_rate_limits_result)
    {
        if (error_message != nullptr)
        {
            *error_message = L"RPC transcript did not contain account/rateLimits/read data.";
        }
        return false;
    }

    snapshot->source_name = L"rpc";
    snapshot->source_timestamp_unix = effective_timestamp;
    snapshot->source_timestamp = FormatUnixTimestamp(effective_timestamp);
    snapshot->has_data = snapshot->five_hour.remaining_percent >= 0 || snapshot->weekly.remaining_percent >= 0;
    if (!snapshot->has_data && !snapshot->explicit_empty)
    {
        if (error_message != nullptr)
        {
            *error_message = L"RPC transcript did not yield any quota window data.";
        }
        return false;
    }

    return true;
}

std::wstring ResolveCodexExecutable(const std::wstring& configured_path)
{
    namespace fs = std::filesystem;
    auto valid = [](const fs::path& path) {
        std::error_code ec;
        return path.is_absolute() && path.root_name().wstring().size() == 2 &&
            _wcsicmp(path.filename().c_str(), L"codex.exe") == 0 && fs::is_regular_file(path, ec);
    };
    if (!configured_path.empty())
        return valid(configured_path) ? configured_path : L"";

    auto env = [](const wchar_t* name) {
        std::wstring value(32768, L'\0');
        const DWORD length = GetEnvironmentVariableW(name, value.data(), static_cast<DWORD>(value.size()));
        value.resize(length < value.size() ? length : 0);
        return value;
    };
    std::wistringstream paths(env(L"PATH"));
    std::wstring dir;
    std::vector<fs::path> npm_roots;
    while (std::getline(paths, dir, L';'))
    {
        if (dir.size() >= 2 && dir.front() == L'"' && dir.back() == L'"')
            dir = dir.substr(1, dir.size() - 2);
        const fs::path root(dir);
        if (!root.is_absolute() || root.root_name().wstring().size() != 2)
            continue;
        const auto exe = root / L"codex.exe";
        if (valid(exe))
            return exe.wstring();
        std::error_code ec;
        if (fs::is_regular_file(root / L"codex.cmd", ec))
            npm_roots.push_back(root);
    }
    npm_roots.push_back(fs::path(env(L"APPDATA")) / L"npm");
    const fs::path home(env(L"USERPROFILE"));
    for (const auto& path : {home / L".local/bin/codex.exe", home / L".codex/bin/codex.exe"})
        if (valid(path))
            return path.wstring();

    SYSTEM_INFO info{};
    GetNativeSystemInfo(&info);
    const bool arm = info.wProcessorArchitecture == PROCESSOR_ARCHITECTURE_ARM64;
    const auto triplet = arm ? L"aarch64-pc-windows-msvc" : L"x86_64-pc-windows-msvc";
    for (const auto& root : npm_roots)
    {
        const auto base = root / L"node_modules/@openai";
        const auto pkg = arm ? L"codex-win32-arm64" : L"codex-win32-x64";
        for (const auto& package : {base / L"codex/node_modules/@openai" / pkg, base / pkg, base / L"codex"})
        {
            const auto vendor = package / L"vendor" / triplet;
            for (const auto& path : {vendor / L"bin/codex.exe", vendor / L"codex/codex.exe"})
                if (valid(path))
                    return path.wstring();
        }
    }
    return {};
}

struct CodexRpcClient::Session
{
    UniqueHandle process;
    UniqueHandle input;
    UniqueHandle output;
    UniqueHandle job;
    std::wstring executable;
    std::string pending;
    unsigned int sequence = 0;

    ~Session()
    {
        input.reset();
        if (process && WaitForSingleObject(process.get(), 150) != WAIT_OBJECT_0)
            TerminateProcess(process.get(), 1);
    }

    bool Start(const std::wstring& path)
    {
        SECURITY_ATTRIBUTES sa{sizeof(SECURITY_ATTRIBUTES), nullptr, TRUE};
        HANDLE read = nullptr, write = nullptr;
        if (!CreatePipe(&read, &write, &sa, 0))
            return false;
        UniqueHandle child_in(read);
        input.reset(write);
        if (!CreatePipe(&read, &write, &sa, 0))
            return false;
        output.reset(read);
        UniqueHandle child_out(write);
        UniqueHandle null_err(CreateFileW(L"NUL", GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE,
            &sa, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr));
        if (null_err.get() == INVALID_HANDLE_VALUE ||
            !SetHandleInformation(input.get(), HANDLE_FLAG_INHERIT, 0) ||
            !SetHandleInformation(output.get(), HANDLE_FLAG_INHERIT, 0))
            return false;

        STARTUPINFOEXW info{};
        info.StartupInfo.cb = sizeof(info);
        info.StartupInfo.dwFlags = STARTF_USESTDHANDLES;
        info.StartupInfo.hStdInput = child_in.get();
        info.StartupInfo.hStdOutput = child_out.get();
        info.StartupInfo.hStdError = null_err.get();
        HANDLE inherited[] = {child_in.get(), child_out.get(), null_err.get()};
        SIZE_T size = 0;
        InitializeProcThreadAttributeList(nullptr, 1, 0, &size);
        std::vector<unsigned char> memory(size);
        info.lpAttributeList = reinterpret_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(memory.data());
        if (!InitializeProcThreadAttributeList(info.lpAttributeList, 1, 0, &size))
            return false;
        PROCESS_INFORMATION pi{};
        std::wstring command = L"\"" + path + L"\" app-server --stdio";
        const bool launched = UpdateProcThreadAttribute(info.lpAttributeList, 0, PROC_THREAD_ATTRIBUTE_HANDLE_LIST,
            inherited, sizeof(inherited), nullptr, nullptr) &&
            CreateProcessW(path.c_str(), command.data(), nullptr, nullptr, TRUE,
                CREATE_NO_WINDOW | EXTENDED_STARTUPINFO_PRESENT | CREATE_SUSPENDED,
                nullptr, nullptr, &info.StartupInfo, &pi);
        DeleteProcThreadAttributeList(info.lpAttributeList);
        if (!launched)
            return false;
        process.reset(pi.hProcess);
        UniqueHandle thread(pi.hThread);
        job.reset(CreateJobObjectW(nullptr, nullptr));
        JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits{};
        limits.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
        if (!job || !SetInformationJobObject(job.get(), JobObjectExtendedLimitInformation, &limits, sizeof(limits)) ||
            !AssignProcessToJobObject(job.get(), process.get()) || ResumeThread(thread.get()) == DWORD(-1))
            return false;
        executable = path;
        return true;
    }

    bool Exchange(const std::string& request, const std::string& id, ULONGLONG deadline,
        std::string& response, std::wstring& error)
    {
        if (GetTickCount64() >= deadline || !WriteAll(input.get(), request + "\n", &error))
            return false;
        if (id.empty())
            return true;
        while (GetTickCount64() < deadline)
        {
            const auto end = pending.find('\n');
            if (end != std::string::npos)
            {
                auto line = pending.substr(0, end);
                pending.erase(0, end + 1);
                if (!IsExpectedRpcResultId(line, id.c_str()))
                    continue;
                if (!IsSuccessfulRpcResponseLine(line, id.c_str()))
                {
                    error = L"Codex \u62d2\u7edd\u8bf7\u6c42\uff0c\u8bf7\u68c0\u67e5 CLI \u767b\u5f55\u72b6\u6001";
                    return false;
                }
                response = std::move(line);
                return true;
            }
            DWORD available = 0;
            if (!PeekNamedPipe(output.get(), nullptr, 0, nullptr, &available, nullptr))
                return false;
            if (!available)
            {
                if (WaitForSingleObject(process.get(), kPollWaitMs) != WAIT_TIMEOUT)
                    return false;
                continue;
            }
            char chunk[8192];
            DWORD count = 0;
            if (!ReadFile(output.get(), chunk, (std::min)(available, DWORD(sizeof(chunk))), &count, nullptr) ||
                !count || pending.size() + count > 1024 * 1024)
                return false;
            pending.append(chunk, count);
        }
        error = L"Codex \u8fde\u63a5\u8d85\u65f6";
        return false;
    }
};

CodexRpcClient::CodexRpcClient() = default;
CodexRpcClient::~CodexRpcClient() = default;

bool CodexRpcClient::Read(const CodexRpcReadOptions& options, CodexQuotaSnapshot* snapshot, std::wstring* error)
{
    if (!snapshot)
        return false;
    *snapshot = {};
    if (error)
        error->clear();
    std::wstring detail;
    auto fail = [&](const wchar_t* fallback) {
        session_.reset();
        if (error)
            *error = detail.empty() ? fallback : detail;
        return false;
    };
    const auto path = ResolveCodexExecutable(options.cli_path);
    if (path.empty())
        return fail(L"\u672a\u627e\u5230 codex.exe\uff0c\u8bf7\u5728\u8bbe\u7f6e\u4e2d\u6307\u5b9a\u5b8c\u6574\u8def\u5f84");
    const ULONGLONG deadline = GetTickCount64() + (options.timeout_ms ? options.timeout_ms : kDefaultTimeoutMs);
    const auto requests = BuildCodexRpcRequestLines();
    std::string response;
    if (!session_ || session_->executable != path || WaitForSingleObject(session_->process.get(), 0) != WAIT_TIMEOUT)
    {
        session_ = std::make_unique<Session>();
        if (!session_->Start(path))
            return fail(L"\u65e0\u6cd5\u542f\u52a8 Codex CLI\uff0c\u8bf7\u68c0\u67e5\u8def\u5f84\u548c\u6743\u9650");
        if (!session_->Exchange(requests[0], kInitializeRequestId, deadline, response, detail) ||
            !session_->Exchange(requests[1], {}, deadline, response, detail))
            return fail(L"Codex \u521d\u59cb\u5316\u5931\u8d25");
    }
    const std::string id = "rate_limits_read_" + std::to_string(++session_->sequence);
    std::string request = requests[2];
    request.replace(request.find(kRateLimitsReadRequestId), std::char_traits<char>::length(kRateLimitsReadRequestId), id);
    if (!session_->Exchange(request, id, deadline, response, detail))
        return fail(L"Codex \u8fde\u63a5\u4e2d\u65ad\uff0c\u5c06\u5728\u4e0b\u6b21\u5237\u65b0\u91cd\u8bd5");
    const auto result = JsonUtils::ExtractObject(response, "result");
    const auto timestamp = options.source_timestamp_unix > 0 ? options.source_timestamp_unix : CurrentUnixTimestamp();
    if (!result || !TryExtractRateLimitsSnapshot(*result, timestamp, snapshot, &snapshot->plan_type, nullptr))
        return fail(L"Codex \u672a\u8fd4\u56de\u53ef\u8bc6\u522b\u7684\u4e3b\u989d\u5ea6");
    snapshot->source_name = L"rpc";
    snapshot->source_timestamp_unix = timestamp;
    snapshot->source_timestamp = FormatUnixTimestamp(timestamp);
    return true;
}

bool TryReadCodexRpcQuotaSnapshot(const CodexRpcReadOptions& options, CodexQuotaSnapshot* snapshot, std::wstring* error)
{
    return CodexRpcClient{}.Read(options, snapshot, error);
}
