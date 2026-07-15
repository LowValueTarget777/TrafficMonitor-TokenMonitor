#include "CodexQuotaReader.h"

#include "../core\JsonUtils.h"
#include "CodexAppServerClient.h"
#include "StringUtils.h"

#include <Windows.h>

#include <algorithm>
#include <chrono>
#include <cctype>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <memory>
#include <optional>
#include <sstream>
#include <string_view>
#include <vector>

namespace
{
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

std::optional<long long> ParseIso8601UtcTimestamp(const std::string& timestamp)
{
    if (timestamp.size() < 19)
    {
        return std::nullopt;
    }

    std::tm parsed_time{};
    std::istringstream stream(timestamp.substr(0, 19));
    stream >> std::get_time(&parsed_time, "%Y-%m-%dT%H:%M:%S");
    if (stream.fail())
    {
        return std::nullopt;
    }

    return static_cast<long long>(_mkgmtime(&parsed_time));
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

void NormalizeWindowForTime(CodexQuotaWindow* window, long long now_unix)
{
    if (window == nullptr || window->window_minutes <= 0 || window->reset_at_unix <= 0)
    {
        return;
    }

    if (now_unix >= window->reset_at_unix)
    {
        window->used_percent = -1;
        window->remaining_percent = -1;
        window->reset_after_seconds = 0;
        return;
    }

    const long long reset_after_seconds = window->reset_at_unix - now_unix;
    window->reset_after_seconds = static_cast<int>(reset_after_seconds);
}

bool ParseSessionQuotaSnapshot(const std::string& log_entry, long long source_timestamp_unix, CodexQuotaSnapshot* snapshot, std::wstring* error_message)
{
    const std::optional<std::string> payload_json = JsonUtils::ExtractObject(log_entry, "payload");
    if (!payload_json.has_value())
    {
        return false;
    }

    const std::optional<std::string> payload_type = JsonUtils::ExtractString(*payload_json, "type");
    if (!payload_type.has_value() || *payload_type != "token_count")
    {
        return false;
    }

    const std::optional<std::string> rate_limits_json = JsonUtils::ExtractObject(*payload_json, "rate_limits");
    if (!rate_limits_json.has_value())
    {
        return false;
    }

    const std::optional<std::string> primary_json = JsonUtils::ExtractObject(*rate_limits_json, "primary");
    const std::optional<std::string> secondary_json = JsonUtils::ExtractObject(*rate_limits_json, "secondary");

    std::optional<long long> line_timestamp;
    const std::optional<std::string> timestamp_text = JsonUtils::ExtractString(log_entry, "timestamp");
    if (timestamp_text.has_value())
    {
        line_timestamp = ParseIso8601UtcTimestamp(*timestamp_text);
    }
    const long long effective_timestamp = line_timestamp.value_or(source_timestamp_unix);

    auto parse_window = [&](const std::optional<std::string>& window_json, CodexQuotaWindow* window) {
        if (!window_json.has_value() || window == nullptr)
        {
            return false;
        }

        window->used_percent = JsonUtils::ExtractInt(*window_json, "used_percent").value_or(-1);
        window->window_minutes = JsonUtils::ExtractInt(*window_json, "window_minutes").value_or(0);
        window->reset_at_unix = JsonUtils::ExtractInt(*window_json, "resets_at").value_or(JsonUtils::ExtractInt(*window_json, "reset_at").value_or(0));
        if (effective_timestamp > 0)
        {
            window->reset_after_seconds = static_cast<int>((std::max)(0LL, window->reset_at_unix - effective_timestamp));
        }
        return window->used_percent >= 0 && window->window_minutes > 0;
    };

    CodexQuotaWindow primary;
    CodexQuotaWindow secondary;
    const bool has_primary = parse_window(primary_json, &primary);
    const bool has_secondary = parse_window(secondary_json, &secondary);
    if (!has_primary && !has_secondary)
    {
        if (error_message != nullptr)
        {
            *error_message = L"Codex session quota payload does not contain a valid quota window.";
        }
        return false;
    }

    snapshot->plan_type = Utf8ToWide(JsonUtils::ExtractString(*rate_limits_json, "plan_type").value_or("unknown"));
    snapshot->source_name = L"local-session";
    if (has_primary)
    {
        AssignWindow(snapshot, primary);
    }
    if (has_secondary)
    {
        AssignWindow(snapshot, secondary);
    }
    snapshot->source_timestamp_unix = effective_timestamp;
    snapshot->source_timestamp = FormatUnixTimestamp(effective_timestamp);
    snapshot->has_data = snapshot->five_hour.remaining_percent >= 0 || snapshot->weekly.remaining_percent >= 0;
    return snapshot->has_data;
}

std::wstring GetEnvironmentValue(const wchar_t* name)
{
    if (name == nullptr || name[0] == L'\0')
    {
        return {};
    }

    wchar_t buffer[32767]{};
    const DWORD length = GetEnvironmentVariableW(name, buffer, _countof(buffer));
    if (length == 0 || length >= _countof(buffer))
    {
        return {};
    }

    return std::wstring(buffer, length);
}
}

std::wstring DefaultCodexHomePath()
{
    const std::wstring codex_home = GetEnvironmentValue(L"CODEX_HOME");
    if (!codex_home.empty())
    {
        return codex_home;
    }

    const std::wstring user_profile = GetEnvironmentValue(L"USERPROFILE");
    if (!user_profile.empty())
    {
        return (std::filesystem::path(user_profile) / L".codex").wstring();
    }

    return L"C:\\Users\\Default\\.codex";
}

std::wstring DefaultCodexLogDatabasePath()
{
    return DefaultCodexHomePath();
}

std::vector<CodexQuotaReadSource> BuildCodexQuotaReadSourceOrder(const std::wstring& mode)
{
    if (mode == L"auto")
    {
        return {
            CodexQuotaReadSource::Rpc,
            CodexQuotaReadSource::LocalSession,
            CodexQuotaReadSource::LocalArchivedSession};
    }

    if (mode == L"off")
    {
        return {};
    }

    return {
        CodexQuotaReadSource::LocalSession,
        CodexQuotaReadSource::LocalArchivedSession};
}

CodexQuotaSnapshot NormalizeCodexQuotaSnapshotForTime(const CodexQuotaSnapshot& snapshot, long long now_unix)
{
    CodexQuotaSnapshot normalized = snapshot;
    NormalizeWindowForTime(&normalized.five_hour, now_unix);
    NormalizeWindowForTime(&normalized.weekly, now_unix);
    normalized.has_data = normalized.five_hour.remaining_percent >= 0 || normalized.weekly.remaining_percent >= 0;
    return normalized;
}

bool IsCodexQuotaSnapshotFresh(const CodexQuotaSnapshot& snapshot, long long now_unix, long long max_age_seconds)
{
    if (!snapshot.has_data || snapshot.source_timestamp_unix <= 0 || max_age_seconds <= 0)
    {
        return false;
    }

    if (now_unix < snapshot.source_timestamp_unix)
    {
        return true;
    }

    return (now_unix - snapshot.source_timestamp_unix) <= max_age_seconds;
}

bool TryReadLatestQuotaFromSessionFile(const std::filesystem::path& session_file, CodexQuotaSnapshot* snapshot)
{
    std::error_code error_code;
    const uintmax_t file_size = std::filesystem::file_size(session_file, error_code);
    if (error_code || file_size == 0)
    {
        return false;
    }

    constexpr uintmax_t kMaxTailBytes = 8ULL * 1024ULL * 1024ULL;
    const uintmax_t read_size = (std::min)(file_size, kMaxTailBytes);

    std::ifstream input(session_file, std::ios::binary);
    if (!input)
    {
        return false;
    }

    input.seekg(static_cast<std::streamoff>(file_size - read_size), std::ios::beg);
    std::string buffer(static_cast<size_t>(read_size), '\0');
    input.read(buffer.data(), static_cast<std::streamsize>(buffer.size()));
    buffer.resize(static_cast<size_t>(input.gcount()));

    CodexQuotaSnapshot newest_snapshot;
    bool found_snapshot = false;
    size_t line_end = buffer.size();
    while (line_end > 0)
    {
        const size_t line_start = buffer.rfind('\n', line_end - 1);
        const size_t content_start = (line_start == std::string::npos) ? 0 : line_start + 1;
        std::string line = buffer.substr(content_start, line_end - content_start);
        if (!line.empty() && line.back() == '\r')
        {
            line.pop_back();
        }

        if (line.find("\"rate_limits\"") != std::string::npos)
        {
            CodexQuotaSnapshot candidate;
            std::wstring ignored_error;
            if (ParseCodexQuotaSnapshotFromLogEntry(line, 0, &candidate, &ignored_error))
            {
                if (!found_snapshot || candidate.source_timestamp_unix > newest_snapshot.source_timestamp_unix)
                {
                    newest_snapshot = candidate;
                    found_snapshot = true;
                }
            }
        }

        if (line_start == std::string::npos)
        {
            break;
        }
        line_end = line_start;
    }

    if (found_snapshot)
    {
        *snapshot = newest_snapshot;
    }
    return found_snapshot;
}

bool TryReadLatestQuotaFromJsonlDirectory(
    const std::filesystem::path& directory_path,
    bool recursive,
    const wchar_t* source_name,
    CodexQuotaSnapshot* snapshot,
    std::wstring* error_message)
{
    if (snapshot == nullptr)
    {
        if (error_message != nullptr)
        {
            *error_message = L"The Codex session quota output pointer is null.";
        }
        return false;
    }

    std::error_code error_code;
    if (!std::filesystem::exists(directory_path, error_code))
    {
        if (error_message != nullptr)
        {
            *error_message = L"The Codex session directory was not found.";
        }
        return false;
    }

    struct SessionFile
    {
        std::filesystem::path path;
        std::filesystem::file_time_type last_write_time;
    };

    std::vector<SessionFile> session_files;
    auto append_if_candidate = [&](const std::filesystem::directory_entry& entry) {
        if (!entry.is_regular_file(error_code) || entry.path().extension() != L".jsonl")
        {
            return;
        }

        session_files.push_back({entry.path(), entry.last_write_time(error_code)});
    };

    if (recursive)
    {
        for (std::filesystem::recursive_directory_iterator iterator(directory_path, std::filesystem::directory_options::skip_permission_denied, error_code), end;
             !error_code && iterator != end;
             iterator.increment(error_code))
        {
            append_if_candidate(*iterator);
        }
    }
    else
    {
        for (std::filesystem::directory_iterator iterator(directory_path, std::filesystem::directory_options::skip_permission_denied, error_code), end;
             !error_code && iterator != end;
             iterator.increment(error_code))
        {
            append_if_candidate(*iterator);
        }
    }

    std::sort(session_files.begin(), session_files.end(), [](const SessionFile& left, const SessionFile& right) {
        return left.last_write_time > right.last_write_time;
    });

    constexpr size_t kMaxSessionFilesToScan = 20;
    const size_t files_to_scan = (std::min)(session_files.size(), kMaxSessionFilesToScan);
    CodexQuotaSnapshot newest_snapshot;
    bool found_snapshot = false;
    for (size_t index = 0; index < files_to_scan; ++index)
    {
        CodexQuotaSnapshot candidate;
        if (TryReadLatestQuotaFromSessionFile(session_files[index].path, &candidate) &&
            (!found_snapshot || candidate.source_timestamp_unix > newest_snapshot.source_timestamp_unix))
        {
            newest_snapshot = candidate;
            found_snapshot = true;
        }
    }

    if (found_snapshot)
    {
        if (source_name != nullptr && source_name[0] != L'\0')
        {
            newest_snapshot.source_name = source_name;
        }
        *snapshot = newest_snapshot;
        return true;
    }

    if (error_message != nullptr)
    {
        *error_message = L"The Codex session files do not contain a recognized quota record.";
    }
    return false;
}

bool TryReadLatestCodexSessionQuotaSnapshot(const std::wstring& codex_home_path, CodexQuotaSnapshot* snapshot, std::wstring* error_message)
{
    return TryReadLatestQuotaFromJsonlDirectory(
        std::filesystem::path(codex_home_path) / L"sessions",
        true,
        L"local-session",
        snapshot,
        error_message);
}

bool TryReadLatestCodexArchivedSessionQuotaSnapshot(const std::wstring& codex_home_path, CodexQuotaSnapshot* snapshot, std::wstring* error_message)
{
    return TryReadLatestQuotaFromJsonlDirectory(
        std::filesystem::path(codex_home_path) / L"archived_sessions",
        false,
        L"local-archived-session",
        snapshot,
        error_message);
}

bool ParseCodexQuotaSnapshotFromLogEntry(const std::string& log_entry, long long source_timestamp_unix, CodexQuotaSnapshot* snapshot, std::wstring* error_message)
{
    if (snapshot == nullptr)
    {
        if (error_message != nullptr)
        {
            *error_message = L"The Codex quota output pointer is null.";
        }
        return false;
    }

    *snapshot = CodexQuotaSnapshot{};

    std::wstring parse_error;
    if (ParseSessionQuotaSnapshot(log_entry, source_timestamp_unix, snapshot, &parse_error))
    {
        return true;
    }

    if (error_message != nullptr)
    {
        *error_message = parse_error.empty() ? L"The local Codex logs do not contain a recognized quota record." : parse_error;
    }
    return false;
}

bool TryReadLocalCodexQuotaSnapshot(const std::wstring& codex_home_path, CodexQuotaSnapshot* snapshot, std::wstring* error_message)
{
    if (snapshot == nullptr)
    {
        if (error_message != nullptr)
        {
            *error_message = L"The Codex quota output pointer is null.";
        }
        return false;
    }

    std::wstring local_file_error;
    if (!codex_home_path.empty() && TryReadLatestCodexSessionQuotaSnapshot(codex_home_path, snapshot, &local_file_error))
    {
        return true;
    }

    if (!codex_home_path.empty() && TryReadLatestCodexArchivedSessionQuotaSnapshot(codex_home_path, snapshot, &local_file_error))
    {
        return true;
    }

    if (error_message != nullptr)
    {
        *error_message = local_file_error.empty() ? L"No Codex session quota snapshot is available." : local_file_error;
    }
    return false;
}

bool TryReadLatestCodexQuotaSnapshot(const std::wstring& codex_home_path, CodexQuotaSnapshot* snapshot, std::wstring* error_message)
{
    return TryReadCodexQuotaSnapshotForMode(L"auto", codex_home_path, snapshot, error_message);
}

bool TryReadCodexQuotaSnapshotForMode(const std::wstring& mode, const std::wstring& codex_home_path, CodexQuotaSnapshot* snapshot, std::wstring* error_message)
{
    if (snapshot == nullptr)
    {
        if (error_message != nullptr)
        {
            *error_message = L"The Codex quota output pointer is null.";
        }
        return false;
    }

    std::wstring first_error;
    std::wstring latest_error;
    auto remember_error = [&](const std::wstring& error) {
        if (error.empty())
        {
            return;
        }

        if (first_error.empty())
        {
            first_error = error;
        }
        latest_error = error;
    };

    for (const CodexQuotaReadSource source : BuildCodexQuotaReadSourceOrder(mode))
    {
        std::wstring source_error;
        bool success = false;
        switch (source)
        {
        case CodexQuotaReadSource::Rpc:
        {
            CodexRpcReadOptions options;
            success = TryReadCodexRpcQuotaSnapshot(options, snapshot, &source_error);
            break;
        }
        case CodexQuotaReadSource::LocalSession:
            if (!codex_home_path.empty())
            {
                success = TryReadLatestCodexSessionQuotaSnapshot(codex_home_path, snapshot, &source_error);
            }
            break;
        case CodexQuotaReadSource::LocalArchivedSession:
            if (!codex_home_path.empty())
            {
                success = TryReadLatestCodexArchivedSessionQuotaSnapshot(codex_home_path, snapshot, &source_error);
            }
            break;
        }

        if (success)
        {
            return true;
        }

        remember_error(source_error);
    }

    if (error_message != nullptr)
    {
        *error_message = first_error.empty() ? latest_error : first_error;
    }
    return false;
}
