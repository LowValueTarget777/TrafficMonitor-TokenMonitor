#include "CodexAppServerClient.h"

#include "../core/JsonUtils.h"
#include "StringUtils.h"

#include <Windows.h>

#include <algorithm>
#include <chrono>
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

std::optional<std::string> ExtractJsonNumberText(const std::string& json, const std::string& key)
{
    const std::string pattern = "\"" + key + "\"";
    const size_t key_position = json.find(pattern);
    if (key_position == std::string::npos)
    {
        return std::nullopt;
    }

    const size_t colon_position = json.find(':', key_position + pattern.size());
    if (colon_position == std::string::npos)
    {
        return std::nullopt;
    }

    size_t start = colon_position + 1;
    while (start < json.size() && std::isspace(static_cast<unsigned char>(json[start])) != 0)
    {
        ++start;
    }

    size_t end = start;
    if (end < json.size() && (json[end] == '-' || json[end] == '+'))
    {
        ++end;
    }

    bool saw_digit = false;
    while (end < json.size() && std::isdigit(static_cast<unsigned char>(json[end])) != 0)
    {
        saw_digit = true;
        ++end;
    }

    if (end < json.size() && json[end] == '.')
    {
        ++end;
        while (end < json.size() && std::isdigit(static_cast<unsigned char>(json[end])) != 0)
        {
            saw_digit = true;
            ++end;
        }
    }

    if (!saw_digit)
    {
        return std::nullopt;
    }

    return json.substr(start, end - start);
}

std::optional<int> ExtractIntValue(const std::string& json, const std::string& camel_key, const std::string& snake_key)
{
    if (const std::optional<int> camel_value = JsonUtils::ExtractInt(json, camel_key); camel_value.has_value())
    {
        return camel_value;
    }
    if (const std::optional<int> snake_value = JsonUtils::ExtractInt(json, snake_key); snake_value.has_value())
    {
        return snake_value;
    }

    const std::optional<std::string> camel_number = ExtractJsonNumberText(json, camel_key);
    if (camel_number.has_value())
    {
        try
        {
            return static_cast<int>(std::stod(*camel_number));
        }
        catch (...)
        {
        }
    }

    const std::optional<std::string> snake_number = ExtractJsonNumberText(json, snake_key);
    if (snake_number.has_value())
    {
        try
        {
            return static_cast<int>(std::stod(*snake_number));
        }
        catch (...)
        {
        }
    }

    return std::nullopt;
}

std::optional<long long> ExtractLongLongValue(const std::string& json, const std::string& camel_key, const std::string& snake_key)
{
    const std::optional<std::string> camel_number = ExtractJsonNumberText(json, camel_key);
    if (camel_number.has_value())
    {
        try
        {
            return static_cast<long long>(std::stod(*camel_number));
        }
        catch (...)
        {
        }
    }

    const std::optional<std::string> snake_number = ExtractJsonNumberText(json, snake_key);
    if (snake_number.has_value())
    {
        try
        {
            return static_cast<long long>(std::stod(*snake_number));
        }
        catch (...)
        {
        }
    }

    return std::nullopt;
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

    window->used_percent = ExtractIntValue(window_json, "usedPercent", "used_percent").value_or(-1);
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

    if (window->reset_after_seconds <= 0 && window->reset_at_unix > 0 && source_timestamp_unix > 0)
    {
        window->reset_after_seconds = static_cast<int>((std::max)(0LL, window->reset_at_unix - source_timestamp_unix));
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
        if (const std::optional<std::string> codex_rate_limits = JsonUtils::ExtractObject(*rate_limits_by_id, "codex");
            codex_rate_limits.has_value() && try_parse_container(*codex_rate_limits))
        {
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
                *error_message = L"Failed to write RPC request to codex.exe stdin: " + FormatWindowsErrorMessage(GetLastError());
            }
            return false;
        }

        data += written;
        remaining -= written;
    }

    return true;
}

void DrainPipe(HANDLE handle, std::string* buffer)
{
    if (handle == nullptr || handle == INVALID_HANDLE_VALUE || buffer == nullptr)
    {
        return;
    }

    for (;;)
    {
        DWORD available = 0;
        if (!PeekNamedPipe(handle, nullptr, 0, nullptr, &available, nullptr) || available == 0)
        {
            return;
        }

        std::string chunk;
        chunk.resize(available);
        DWORD bytes_read = 0;
        if (!ReadFile(handle, chunk.data(), available, &bytes_read, nullptr) || bytes_read == 0)
        {
            return;
        }

        chunk.resize(bytes_read);
        buffer->append(chunk);
    }
}

std::vector<std::string> SplitLines(const std::string& text)
{
    std::vector<std::string> lines;
    std::string current;
    for (const char ch : text)
    {
        if (ch == '\r')
        {
            continue;
        }

        if (ch == '\n')
        {
            lines.push_back(current);
            current.clear();
            continue;
        }

        current.push_back(ch);
    }

    if (!current.empty())
    {
        lines.push_back(current);
    }

    return lines;
}

bool IsExpectedRpcResultId(const std::string& line, const char* expected_id)
{
    const std::optional<std::string> id = JsonUtils::ExtractString(line, "id");
    return id.has_value() && *id == expected_id;
}

bool IsSuccessfulRpcResponseLine(const std::string& line, const char* expected_id)
{
    return IsJsonTranscriptLine(line) &&
        IsExpectedRpcResultId(line, expected_id) &&
        JsonUtils::ExtractObject(line, "result").has_value() &&
        !JsonUtils::ExtractObject(line, "error").has_value();
}

bool HasSuccessfulRpcResponse(const std::string& stdout_text, const char* expected_id)
{
    for (const std::string& line : SplitLines(stdout_text))
    {
        if (IsSuccessfulRpcResponseLine(line, expected_id))
        {
            return true;
        }
    }
    return false;
}
}

std::vector<std::string> BuildCodexRpcRequestLines()
{
    return {
        R"({"id":"initialize_1","method":"initialize","params":{"clientInfo":{"name":"TokenMonitor","version":"1.0"}}})",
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
        if (!IsJsonTranscriptLine(line))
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
    if (!snapshot->has_data)
    {
        if (error_message != nullptr)
        {
            *error_message = L"RPC transcript did not yield any quota window data.";
        }
        return false;
    }

    return true;
}

bool TryReadCodexRpcQuotaSnapshot(const CodexRpcReadOptions& options, CodexQuotaSnapshot* snapshot, std::wstring* error_message)
{
    if (snapshot == nullptr)
    {
        if (error_message != nullptr)
        {
            *error_message = L"RPC quota snapshot output pointer is null.";
        }
        return false;
    }

    *snapshot = CodexQuotaSnapshot{};

    const unsigned long timeout_ms = options.timeout_ms > 0 ? options.timeout_ms : kDefaultTimeoutMs;
    const unsigned long long start_tick = GetTickCount64();
    auto deadline_expired = [&]() {
        return GetCodexRpcRemainingTimeoutMs(start_tick, timeout_ms, GetTickCount64()) == 0;
    };
    auto set_timeout_error = [&]() {
        if (error_message != nullptr)
        {
            *error_message = L"codex.exe app-server timed out and was terminated.";
        }
    };

    wchar_t resolved_path[MAX_PATH] = {};
    const DWORD path_length = SearchPathW(nullptr, L"codex.exe", nullptr, MAX_PATH, resolved_path, nullptr);
    if (path_length == 0 || path_length >= MAX_PATH)
    {
        if (error_message != nullptr)
        {
            *error_message = L"Unable to locate codex.exe on PATH.";
        }
        return false;
    }

    SECURITY_ATTRIBUTES security_attributes{};
    security_attributes.nLength = sizeof(security_attributes);
    security_attributes.bInheritHandle = TRUE;

    HANDLE stdin_read_raw = nullptr;
    HANDLE stdin_write_raw = nullptr;
    HANDLE stdout_read_raw = nullptr;
    HANDLE stdout_write_raw = nullptr;
    HANDLE stderr_read_raw = nullptr;
    HANDLE stderr_write_raw = nullptr;
    if (!CreatePipe(&stdin_read_raw, &stdin_write_raw, &security_attributes, 0) ||
        !CreatePipe(&stdout_read_raw, &stdout_write_raw, &security_attributes, 0) ||
        !CreatePipe(&stderr_read_raw, &stderr_write_raw, &security_attributes, 0))
    {
        if (error_message != nullptr)
        {
            *error_message = L"Failed to create codex.exe stdio pipes: " + FormatWindowsErrorMessage(GetLastError());
        }
        return false;
    }

    UniqueHandle stdin_read(stdin_read_raw);
    UniqueHandle stdin_write(stdin_write_raw);
    UniqueHandle stdout_read(stdout_read_raw);
    UniqueHandle stdout_write(stdout_write_raw);
    UniqueHandle stderr_read(stderr_read_raw);
    UniqueHandle stderr_write(stderr_write_raw);

    SetHandleInformation(stdin_write.get(), HANDLE_FLAG_INHERIT, 0);
    SetHandleInformation(stdout_read.get(), HANDLE_FLAG_INHERIT, 0);
    SetHandleInformation(stderr_read.get(), HANDLE_FLAG_INHERIT, 0);

    STARTUPINFOW startup_info{};
    startup_info.cb = sizeof(startup_info);
    startup_info.dwFlags = STARTF_USESTDHANDLES;
    startup_info.hStdInput = stdin_read.get();
    startup_info.hStdOutput = stdout_write.get();
    startup_info.hStdError = stderr_write.get();

    PROCESS_INFORMATION process_info{};
    std::wstring command_line = L"\"";
    command_line += resolved_path;
    command_line += L"\" app-server --stdio";

    if (deadline_expired())
    {
        set_timeout_error();
        return false;
    }

    if (!CreateProcessW(nullptr, command_line.data(), nullptr, nullptr, TRUE, CREATE_NO_WINDOW, nullptr, nullptr, &startup_info, &process_info))
    {
        if (error_message != nullptr)
        {
            *error_message = L"Failed to start codex.exe app-server process: " + FormatWindowsErrorMessage(GetLastError());
        }
        return false;
    }

    UniqueHandle process_handle(process_info.hProcess);
    UniqueHandle thread_handle(process_info.hThread);
    stdin_read.reset();
    stdout_write.reset();
    stderr_write.reset();

    std::string stdout_text;
    std::string stderr_text;
    auto stop_process = [&]() {
        stdin_write.reset();
        const unsigned long close_wait_ms = BoundCodexRpcWaitToDeadline(start_tick, timeout_ms, GetTickCount64(), 250);
        const DWORD wait_result = WaitForSingleObject(process_handle.get(), close_wait_ms);
        if (wait_result != WAIT_OBJECT_0)
        {
            TerminateProcess(process_handle.get(), 1);
            const unsigned long terminate_wait_ms = BoundCodexRpcWaitToDeadline(start_tick, timeout_ms, GetTickCount64(), 2000);
            if (terminate_wait_ms > 0)
            {
                WaitForSingleObject(process_handle.get(), terminate_wait_ms);
            }
        }
    };
    CodexRpcRequestSequencer sequencer;
    auto observe_responses = [&]() {
        for (const std::string& line : SplitLines(stdout_text))
        {
            sequencer.ObserveResponse(line);
        }
    };
    auto wait_for_response = [&](const char* expected_id) {
        for (;;)
        {
            DrainPipe(stdout_read.get(), &stdout_text);
            DrainPipe(stderr_read.get(), &stderr_text);
            observe_responses();

            const unsigned long remaining_wait_ms = GetCodexRpcRemainingTimeoutMs(start_tick, timeout_ms, GetTickCount64());
            if (remaining_wait_ms == 0)
            {
                set_timeout_error();
                stop_process();
                return false;
            }

            if (HasSuccessfulRpcResponse(stdout_text, expected_id))
            {
                return true;
            }

            const DWORD wait_result = WaitForSingleObject(process_handle.get(), (std::min)(kPollWaitMs, remaining_wait_ms));
            if (wait_result == WAIT_OBJECT_0)
            {
                DrainPipe(stdout_read.get(), &stdout_text);
                DrainPipe(stderr_read.get(), &stderr_text);
                observe_responses();
                if (HasSuccessfulRpcResponse(stdout_text, expected_id))
                {
                    return true;
                }
                if (error_message != nullptr)
                {
                    *error_message = L"codex.exe app-server exited before completing the RPC request.";
                }
                return false;
            }

            if (wait_result != WAIT_TIMEOUT)
            {
                if (error_message != nullptr)
                {
                    *error_message = L"Waiting for codex.exe app-server failed: " + FormatWindowsErrorMessage(GetLastError());
                }
                stop_process();
                return false;
            }
        }
    };

    auto send_next_request = [&]() {
        if (deadline_expired())
        {
            set_timeout_error();
            return false;
        }
        const std::optional<std::string> request = sequencer.TakeNextRequest();
        if (!request.has_value())
        {
            if (error_message != nullptr)
            {
                *error_message = L"Codex RPC request sequence is invalid.";
            }
            return false;
        }
        return WriteAll(stdin_write.get(), *request + "\n", error_message);
    };

    if (!send_next_request() || !wait_for_response(kInitializeRequestId))
    {
        stop_process();
        return false;
    }
    if (!send_next_request() || !send_next_request() || !wait_for_response(kRateLimitsReadRequestId))
    {
        stop_process();
        return false;
    }

    stop_process();
    DrainPipe(stdout_read.get(), &stdout_text);
    DrainPipe(stderr_read.get(), &stderr_text);

    const long long effective_timestamp = options.source_timestamp_unix > 0 ? options.source_timestamp_unix : CurrentUnixTimestamp();
    if (!ParseCodexRpcTranscript(SplitLines(stdout_text), effective_timestamp, snapshot, error_message))
    {
        return false;
    }

    return true;
}
