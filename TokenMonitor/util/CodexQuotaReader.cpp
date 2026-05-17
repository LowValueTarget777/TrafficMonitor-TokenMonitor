#include "CodexQuotaReader.h"

#include "../core\JsonUtils.h"
#include "StringUtils.h"
#include "TimeUtils.h"
#include "WinHttpClient.h"

#include <Windows.h>
#include <winsqlite/winsqlite3.h>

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

#pragma comment(lib, "winsqlite3.lib")

namespace
{
constexpr const char* kLatestQuotaSql =
    "SELECT ts, feedback_log_body "
    "FROM logs "
    "WHERE "
    "  (target = 'codex_client::default_client' "
    "   AND instr(feedback_log_body, 'Request completed') > 0 "
    "   AND instr(feedback_log_body, 'headers={') > 0 "
    "   AND instr(feedback_log_body, 'x-codex-primary-used-percent') > 0 "
    "   AND instr(feedback_log_body, 'x-codex-secondary-used-percent') > 0) "
    "  OR "
    "  (target = 'codex_api::endpoint::responses_websocket' "
    "   AND instr(feedback_log_body, 'websocket event: {\"type\":\"codex.rate_limits\"') > 0) "
    "  OR "
    "  (target = 'log' "
    "   AND instr(feedback_log_body, 'Received message {\"type\":\"codex.rate_limits\"') > 0) "
    "ORDER BY id DESC "
    "LIMIT 50;";
constexpr const wchar_t* kChatGptHost = L"chatgpt.com";
constexpr const wchar_t* kCodexUsagePath = L"/backend-api/wham/usage";
constexpr int kOfficialCodexTimeoutMs = 8000;

struct SqliteStatementCloser
{
    void operator()(sqlite3_stmt* statement) const
    {
        if (statement != nullptr)
        {
            sqlite3_finalize(statement);
        }
    }
};

struct SqliteConnectionCloser
{
    void operator()(sqlite3* connection) const
    {
        if (connection != nullptr)
        {
            sqlite3_close(connection);
        }
    }
};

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

size_t SkipJsonWhitespace(const std::string& text, size_t position)
{
    while (position < text.size() && std::isspace(static_cast<unsigned char>(text[position])) != 0)
    {
        ++position;
    }
    return position;
}

std::optional<std::string> CaptureBalancedObject(const std::string& text, size_t start_index)
{
    if (start_index >= text.size() || text[start_index] != '{')
    {
        return std::nullopt;
    }

    int depth = 0;
    bool in_string = false;
    bool escaping = false;
    for (size_t index = start_index; index < text.size(); ++index)
    {
        const char current = text[index];
        if (in_string)
        {
            if (escaping)
            {
                escaping = false;
            }
            else if (current == '\\')
            {
                escaping = true;
            }
            else if (current == '"')
            {
                in_string = false;
            }
            continue;
        }

        if (current == '"')
        {
            in_string = true;
            continue;
        }

        if (current == '{')
        {
            ++depth;
        }
        else if (current == '}')
        {
            --depth;
            if (depth == 0)
            {
                return text.substr(start_index, index - start_index + 1);
            }
        }
    }

    return std::nullopt;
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

    size_t start = SkipJsonWhitespace(json, colon_position + 1);
    if (start >= json.size())
    {
        return std::nullopt;
    }

    size_t end = start;
    if (json[end] == '-' || json[end] == '+')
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

std::optional<int> ExtractIntFromJsonValue(const std::string& json, const std::string& key)
{
    const std::optional<std::string> value = ExtractJsonNumberText(json, key);
    if (!value.has_value())
    {
        return std::nullopt;
    }

    try
    {
        return static_cast<int>(std::stod(*value));
    }
    catch (...)
    {
        return std::nullopt;
    }
}

std::optional<long long> ExtractLongLongFromJsonValue(const std::string& json, const std::string& key)
{
    const std::optional<std::string> value = ExtractJsonNumberText(json, key);
    if (!value.has_value())
    {
        return std::nullopt;
    }

    try
    {
        return static_cast<long long>(std::stod(*value));
    }
    catch (...)
    {
        return std::nullopt;
    }
}

std::optional<int> ExtractIntFromStringField(const std::string& json, const std::string& key)
{
    const std::optional<std::string> value = JsonUtils::ExtractString(json, key);
    if (!value.has_value())
    {
        return std::nullopt;
    }

    try
    {
        return std::stoi(*value);
    }
    catch (...)
    {
        return std::nullopt;
    }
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

    if (window.window_minutes <= 300)
    {
        snapshot->five_hour = window;
        FinalizeWindow(&snapshot->five_hour);
        return;
    }

    snapshot->weekly = window;
    FinalizeWindow(&snapshot->weekly);
}

void NormalizeWindowForTime(CodexQuotaWindow* window, long long now_unix)
{
    if (window == nullptr || window->window_minutes <= 0 || window->reset_at_unix <= 0)
    {
        return;
    }

    if (now_unix >= window->reset_at_unix)
    {
        window->reset_after_seconds = 0;
        return;
    }

    const long long reset_after_seconds = window->reset_at_unix - now_unix;
    window->reset_after_seconds = static_cast<int>(reset_after_seconds);
}

bool ParseHttpHeaderQuotaSnapshot(const std::string& log_entry, long long source_timestamp_unix, CodexQuotaSnapshot* snapshot, std::wstring* error_message)
{
    const size_t request_marker = log_entry.find("Request completed method=");
    if (request_marker == std::string::npos)
    {
        return false;
    }

    const size_t headers_marker = log_entry.find("headers=", request_marker);
    if (headers_marker == std::string::npos)
    {
        return false;
    }

    const size_t object_start = log_entry.find('{', headers_marker);
    if (object_start == std::string::npos)
    {
        if (error_message != nullptr)
        {
            *error_message = L"Codex quota headers were not found in the local log entry.";
        }
        return false;
    }

    const std::optional<std::string> headers_json = CaptureBalancedObject(log_entry, object_start);
    if (!headers_json.has_value())
    {
        if (error_message != nullptr)
        {
            *error_message = L"Codex quota headers were truncated in the local log entry.";
        }
        return false;
    }

    CodexQuotaWindow primary;
    CodexQuotaWindow secondary;
    primary.used_percent = ExtractIntFromStringField(*headers_json, "x-codex-primary-used-percent").value_or(-1);
    primary.window_minutes = ExtractIntFromStringField(*headers_json, "x-codex-primary-window-minutes").value_or(0);
    primary.reset_after_seconds = ExtractIntFromStringField(*headers_json, "x-codex-primary-reset-after-seconds").value_or(0);
    primary.reset_at_unix = ExtractIntFromStringField(*headers_json, "x-codex-primary-reset-at").value_or(0);
    secondary.used_percent = ExtractIntFromStringField(*headers_json, "x-codex-secondary-used-percent").value_or(-1);
    secondary.window_minutes = ExtractIntFromStringField(*headers_json, "x-codex-secondary-window-minutes").value_or(0);
    secondary.reset_after_seconds = ExtractIntFromStringField(*headers_json, "x-codex-secondary-reset-after-seconds").value_or(0);
    secondary.reset_at_unix = ExtractIntFromStringField(*headers_json, "x-codex-secondary-reset-at").value_or(0);

    if (primary.used_percent < 0 || secondary.used_percent < 0)
    {
        if (error_message != nullptr)
        {
            *error_message = L"Codex quota percentages are missing from the local header log.";
        }
        return false;
    }

    snapshot->plan_type = Utf8ToWide(JsonUtils::ExtractString(*headers_json, "x-codex-plan-type").value_or("unknown"));
    snapshot->source_name = L"local-header";
    AssignWindow(snapshot, primary);
    AssignWindow(snapshot, secondary);
    snapshot->source_timestamp_unix = source_timestamp_unix;
    snapshot->source_timestamp = FormatUnixTimestamp(source_timestamp_unix);
    snapshot->has_data = snapshot->five_hour.remaining_percent >= 0 || snapshot->weekly.remaining_percent >= 0;
    return snapshot->has_data;
}

bool ParseWebsocketQuotaSnapshot(const std::string& log_entry, long long source_timestamp_unix, CodexQuotaSnapshot* snapshot, std::wstring* error_message)
{
    size_t event_marker = log_entry.find("websocket event:");
    if (event_marker == std::string::npos)
    {
        event_marker = log_entry.find("Received message ");
        if (event_marker == std::string::npos)
        {
            return false;
        }
    }

    const size_t object_start = log_entry.find('{', event_marker);
    if (object_start == std::string::npos)
    {
        if (error_message != nullptr)
        {
            *error_message = L"Codex websocket quota data was not found in the local log entry.";
        }
        return false;
    }

    const std::optional<std::string> event_json = CaptureBalancedObject(log_entry, object_start);
    if (!event_json.has_value())
    {
        if (error_message != nullptr)
        {
            *error_message = L"Codex websocket quota data was truncated in the local log entry.";
        }
        return false;
    }

    const std::optional<std::string> event_type = JsonUtils::ExtractString(*event_json, "type");
    if (!event_type.has_value() || *event_type != "codex.rate_limits")
    {
        return false;
    }

    const std::optional<std::string> rate_limits_json = JsonUtils::ExtractObject(*event_json, "rate_limits");
    if (!rate_limits_json.has_value())
    {
        if (error_message != nullptr)
        {
            *error_message = L"Codex websocket quota payload does not contain rate limit details.";
        }
        return false;
    }

    const std::optional<std::string> primary_json = JsonUtils::ExtractObject(*rate_limits_json, "primary");
    const std::optional<std::string> secondary_json = JsonUtils::ExtractObject(*rate_limits_json, "secondary");
    if (!primary_json.has_value() || !secondary_json.has_value())
    {
        if (error_message != nullptr)
        {
            *error_message = L"Codex websocket quota payload is missing a quota window.";
        }
        return false;
    }

    CodexQuotaWindow primary;
    CodexQuotaWindow secondary;
    primary.used_percent = JsonUtils::ExtractInt(*primary_json, "used_percent").value_or(-1);
    primary.window_minutes = JsonUtils::ExtractInt(*primary_json, "window_minutes").value_or(0);
    primary.reset_after_seconds = JsonUtils::ExtractInt(*primary_json, "reset_after_seconds").value_or(0);
    primary.reset_at_unix = JsonUtils::ExtractInt(*primary_json, "reset_at").value_or(0);
    secondary.used_percent = JsonUtils::ExtractInt(*secondary_json, "used_percent").value_or(-1);
    secondary.window_minutes = JsonUtils::ExtractInt(*secondary_json, "window_minutes").value_or(0);
    secondary.reset_after_seconds = JsonUtils::ExtractInt(*secondary_json, "reset_after_seconds").value_or(0);
    secondary.reset_at_unix = JsonUtils::ExtractInt(*secondary_json, "reset_at").value_or(0);

    if (primary.used_percent < 0 || secondary.used_percent < 0)
    {
        if (error_message != nullptr)
        {
            *error_message = L"Codex websocket quota percentages are incomplete.";
        }
        return false;
    }

    snapshot->plan_type = Utf8ToWide(JsonUtils::ExtractString(*event_json, "plan_type").value_or("unknown"));
    snapshot->source_name = L"local-websocket";
    AssignWindow(snapshot, primary);
    AssignWindow(snapshot, secondary);
    snapshot->source_timestamp_unix = source_timestamp_unix;
    snapshot->source_timestamp = FormatUnixTimestamp(source_timestamp_unix);
    snapshot->has_data = snapshot->five_hour.remaining_percent >= 0 || snapshot->weekly.remaining_percent >= 0;
    return snapshot->has_data;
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
    if (!primary_json.has_value() || !secondary_json.has_value())
    {
        if (error_message != nullptr)
        {
            *error_message = L"Codex session quota payload is missing a quota window.";
        }
        return false;
    }

    std::optional<long long> line_timestamp;
    const std::optional<std::string> timestamp_text = JsonUtils::ExtractString(log_entry, "timestamp");
    if (timestamp_text.has_value())
    {
        line_timestamp = ParseIso8601UtcTimestamp(*timestamp_text);
    }
    const long long effective_timestamp = line_timestamp.value_or(source_timestamp_unix);

    CodexQuotaWindow primary;
    CodexQuotaWindow secondary;
    primary.used_percent = JsonUtils::ExtractInt(*primary_json, "used_percent").value_or(-1);
    primary.window_minutes = JsonUtils::ExtractInt(*primary_json, "window_minutes").value_or(0);
    primary.reset_at_unix = JsonUtils::ExtractInt(*primary_json, "resets_at").value_or(JsonUtils::ExtractInt(*primary_json, "reset_at").value_or(0));
    secondary.used_percent = JsonUtils::ExtractInt(*secondary_json, "used_percent").value_or(-1);
    secondary.window_minutes = JsonUtils::ExtractInt(*secondary_json, "window_minutes").value_or(0);
    secondary.reset_at_unix = JsonUtils::ExtractInt(*secondary_json, "resets_at").value_or(JsonUtils::ExtractInt(*secondary_json, "reset_at").value_or(0));

    if (effective_timestamp > 0)
    {
        primary.reset_after_seconds = static_cast<int>((std::max)(0LL, primary.reset_at_unix - effective_timestamp));
        secondary.reset_after_seconds = static_cast<int>((std::max)(0LL, secondary.reset_at_unix - effective_timestamp));
    }

    if (primary.used_percent < 0 || secondary.used_percent < 0)
    {
        if (error_message != nullptr)
        {
            *error_message = L"Codex session quota percentages are incomplete.";
        }
        return false;
    }

    snapshot->plan_type = Utf8ToWide(JsonUtils::ExtractString(*rate_limits_json, "plan_type").value_or("unknown"));
    snapshot->source_name = L"local-session";
    AssignWindow(snapshot, primary);
    AssignWindow(snapshot, secondary);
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
    return (std::filesystem::path(DefaultCodexHomePath()) / L"logs_2.sqlite").wstring();
}

CodexQuotaSnapshot NormalizeCodexQuotaSnapshotForTime(const CodexQuotaSnapshot& snapshot, long long now_unix)
{
    CodexQuotaSnapshot normalized = snapshot;
    NormalizeWindowForTime(&normalized.five_hour, now_unix);
    NormalizeWindowForTime(&normalized.weekly, now_unix);
    normalized.has_data = normalized.five_hour.remaining_percent >= 0 || normalized.weekly.remaining_percent >= 0;
    return normalized;
}

bool ParseOfficialUsageWindow(const std::string& window_json, long long source_timestamp_unix, CodexQuotaWindow* window, std::wstring* error_message)
{
    if (window == nullptr)
    {
        return false;
    }

    const std::optional<int> used_percent = ExtractIntFromJsonValue(window_json, "used_percent");
    const std::optional<long long> limit_window_seconds = ExtractLongLongFromJsonValue(window_json, "limit_window_seconds");
    if (!used_percent.has_value() || !limit_window_seconds.has_value() || *limit_window_seconds <= 0)
    {
        if (error_message != nullptr)
        {
            *error_message = L"Official Codex usage window is missing percent or window size.";
        }
        return false;
    }

    window->used_percent = *used_percent;
    window->window_minutes = static_cast<int>((*limit_window_seconds + 59) / 60);
    window->reset_after_seconds = ExtractIntFromJsonValue(window_json, "reset_after_seconds").value_or(0);
    window->reset_at_unix = ExtractLongLongFromJsonValue(window_json, "reset_at").value_or(0);

    if (window->reset_after_seconds <= 0 && window->reset_at_unix > 0 && source_timestamp_unix > 0)
    {
        window->reset_after_seconds = static_cast<int>((std::max)(0LL, window->reset_at_unix - source_timestamp_unix));
    }

    return true;
}

bool ParseCodexUsageResponse(const std::string& usage_response, long long source_timestamp_unix, CodexQuotaSnapshot* snapshot, std::wstring* error_message)
{
    if (snapshot == nullptr)
    {
        if (error_message != nullptr)
        {
            *error_message = L"The Codex usage output pointer is null.";
        }
        return false;
    }

    *snapshot = CodexQuotaSnapshot{};

    const std::optional<std::string> rate_limit_json = JsonUtils::ExtractObject(usage_response, "rate_limit");
    if (!rate_limit_json.has_value())
    {
        if (error_message != nullptr)
        {
            *error_message = L"Official Codex usage response does not contain rate_limit.";
        }
        return false;
    }

    const std::optional<std::string> primary_json = JsonUtils::ExtractObject(*rate_limit_json, "primary_window");
    const std::optional<std::string> secondary_json = JsonUtils::ExtractObject(*rate_limit_json, "secondary_window");
    if (!primary_json.has_value() || !secondary_json.has_value())
    {
        if (error_message != nullptr)
        {
            *error_message = L"Official Codex usage response is missing quota windows.";
        }
        return false;
    }

    const long long effective_timestamp = source_timestamp_unix > 0 ? source_timestamp_unix : CurrentUnixTimestamp();
    CodexQuotaWindow primary;
    CodexQuotaWindow secondary;
    std::wstring parse_error;
    if (!ParseOfficialUsageWindow(*primary_json, effective_timestamp, &primary, &parse_error) ||
        !ParseOfficialUsageWindow(*secondary_json, effective_timestamp, &secondary, &parse_error))
    {
        if (error_message != nullptr)
        {
            *error_message = parse_error.empty() ? L"Official Codex usage windows could not be parsed." : parse_error;
        }
        return false;
    }

    snapshot->plan_type = Utf8ToWide(JsonUtils::ExtractString(usage_response, "plan_type").value_or("unknown"));
    snapshot->source_name = L"official";
    AssignWindow(snapshot, primary);
    AssignWindow(snapshot, secondary);
    snapshot->source_timestamp_unix = effective_timestamp;
    snapshot->source_timestamp = FormatUnixTimestamp(effective_timestamp);
    snapshot->has_data = snapshot->five_hour.remaining_percent >= 0 || snapshot->weekly.remaining_percent >= 0;
    return snapshot->has_data;
}

bool TryReadCodexAccessToken(const std::filesystem::path& codex_home_path, std::string* access_token, std::wstring* error_message)
{
    if (access_token == nullptr)
    {
        return false;
    }

    const std::filesystem::path auth_path = codex_home_path / L"auth.json";
    std::error_code error_code;
    if (!std::filesystem::exists(auth_path, error_code))
    {
        if (error_message != nullptr)
        {
            *error_message = L"Codex auth.json was not found.";
        }
        return false;
    }

    std::ifstream input(auth_path, std::ios::binary);
    if (!input)
    {
        if (error_message != nullptr)
        {
            *error_message = L"Unable to open Codex auth.json.";
        }
        return false;
    }

    std::ostringstream stream;
    stream << input.rdbuf();
    const std::string auth_json = stream.str();
    const std::optional<std::string> tokens_json = JsonUtils::ExtractObject(auth_json, "tokens");
    if (!tokens_json.has_value())
    {
        if (error_message != nullptr)
        {
            *error_message = L"Codex auth.json does not contain tokens.";
        }
        return false;
    }

    const std::optional<std::string> token = JsonUtils::ExtractString(*tokens_json, "access_token");
    if (!token.has_value() || token->empty())
    {
        if (error_message != nullptr)
        {
            *error_message = L"Codex auth.json does not contain an access token.";
        }
        return false;
    }

    *access_token = *token;
    return true;
}

bool TryReadOfficialCodexUsageSnapshot(const std::wstring& codex_home_path, CodexQuotaSnapshot* snapshot, std::wstring* error_message)
{
    if (snapshot == nullptr)
    {
        if (error_message != nullptr)
        {
            *error_message = L"The Codex usage output pointer is null.";
        }
        return false;
    }

    std::wstring token_error;
    std::string access_token;
    if (!TryReadCodexAccessToken(std::filesystem::path(codex_home_path), &access_token, &token_error))
    {
        if (error_message != nullptr)
        {
            *error_message = token_error;
        }
        return false;
    }

    std::vector<std::wstring> headers;
    headers.push_back(L"Accept: application/json");
    headers.push_back(L"Authorization: Bearer " + Utf8ToWide(access_token));

    const long long request_timestamp = CurrentUnixTimestamp();
    const HttpResponse response = HttpGet(kChatGptHost, kCodexUsagePath, headers, kOfficialCodexTimeoutMs);
    if (!response.success)
    {
        if (error_message != nullptr)
        {
            *error_message = L"Official Codex usage request failed: " + response.error_message;
        }
        return false;
    }

    if (response.status_code != 200)
    {
        if (error_message != nullptr)
        {
            *error_message = L"Official Codex usage request returned HTTP " + std::to_wstring(response.status_code) + L".";
        }
        return false;
    }

    std::wstring parse_error;
    if (!ParseCodexUsageResponse(response.body, request_timestamp, snapshot, &parse_error))
    {
        if (error_message != nullptr)
        {
            *error_message = parse_error;
        }
        return false;
    }

    return true;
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
                *snapshot = candidate;
                return true;
            }
        }

        if (line_start == std::string::npos)
        {
            break;
        }
        line_end = line_start;
    }

    return false;
}

bool TryReadLatestCodexSessionQuotaSnapshot(const std::wstring& codex_home_path, CodexQuotaSnapshot* snapshot, std::wstring* error_message)
{
    if (snapshot == nullptr)
    {
        if (error_message != nullptr)
        {
            *error_message = L"The Codex session quota output pointer is null.";
        }
        return false;
    }

    const std::filesystem::path sessions_path = std::filesystem::path(codex_home_path) / L"sessions";
    std::error_code error_code;
    if (!std::filesystem::exists(sessions_path, error_code))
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
    for (std::filesystem::recursive_directory_iterator iterator(sessions_path, std::filesystem::directory_options::skip_permission_denied, error_code), end;
         !error_code && iterator != end;
         iterator.increment(error_code))
    {
        if (!iterator->is_regular_file(error_code) || iterator->path().extension() != L".jsonl")
        {
            continue;
        }

        const std::wstring filename = iterator->path().filename().wstring();
        if (filename.rfind(L"rollout-", 0) != 0)
        {
            continue;
        }

        session_files.push_back({iterator->path(), iterator->last_write_time(error_code)});
    }

    std::sort(session_files.begin(), session_files.end(), [](const SessionFile& left, const SessionFile& right) {
        return left.last_write_time > right.last_write_time;
    });

    constexpr size_t kMaxSessionFilesToScan = 20;
    const size_t files_to_scan = (std::min)(session_files.size(), kMaxSessionFilesToScan);
    for (size_t index = 0; index < files_to_scan; ++index)
    {
        if (TryReadLatestQuotaFromSessionFile(session_files[index].path, snapshot))
        {
            return true;
        }
    }

    if (error_message != nullptr)
    {
        *error_message = L"The Codex session files do not contain a recognized quota record.";
    }
    return false;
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
    if (ParseHttpHeaderQuotaSnapshot(log_entry, source_timestamp_unix, snapshot, &parse_error))
    {
        return true;
    }

    if (ParseWebsocketQuotaSnapshot(log_entry, source_timestamp_unix, snapshot, &parse_error))
    {
        return true;
    }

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

bool TryReadLocalCodexQuotaSnapshot(const std::wstring& database_path, CodexQuotaSnapshot* snapshot, std::wstring* error_message)
{
    if (snapshot == nullptr)
    {
        if (error_message != nullptr)
        {
            *error_message = L"The Codex quota output pointer is null.";
        }
        return false;
    }

    const std::filesystem::path codex_home_path = std::filesystem::path(database_path).parent_path();
    std::wstring session_error;
    if (!codex_home_path.empty() && TryReadLatestCodexSessionQuotaSnapshot(codex_home_path.wstring(), snapshot, &session_error))
    {
        return true;
    }

    if (database_path.empty() || !std::filesystem::exists(database_path))
    {
        if (error_message != nullptr)
        {
            *error_message = session_error.empty() ? L"The local Codex log database was not found." : session_error;
        }
        return false;
    }

    sqlite3* raw_connection = nullptr;
    const std::string database_path_utf8 = WideToUtf8(database_path);
    const int open_result = sqlite3_open_v2(database_path_utf8.c_str(), &raw_connection, SQLITE_OPEN_READONLY, nullptr);
    std::unique_ptr<sqlite3, SqliteConnectionCloser> connection(raw_connection);
    if (open_result != SQLITE_OK || connection == nullptr)
    {
        if (error_message != nullptr)
        {
            *error_message = L"Unable to open the local Codex log database.";
        }
        return false;
    }

    sqlite3_stmt* raw_statement = nullptr;
    const int prepare_result = sqlite3_prepare_v2(connection.get(), kLatestQuotaSql, -1, &raw_statement, nullptr);
    std::unique_ptr<sqlite3_stmt, SqliteStatementCloser> statement(raw_statement);
    if (prepare_result != SQLITE_OK || statement == nullptr)
    {
        if (error_message != nullptr)
        {
            *error_message = L"Unable to query the local Codex log database.";
        }
        return false;
    }

    bool saw_candidate_row = false;
    std::wstring last_parse_error = L"No Codex quota records were found in the local logs.";

    while (true)
    {
        const int step_result = sqlite3_step(statement.get());
        if (step_result == SQLITE_DONE)
        {
            break;
        }

        if (step_result != SQLITE_ROW)
        {
            if (error_message != nullptr)
            {
                *error_message = L"Unable to read the local Codex quota rows.";
            }
            return false;
        }

        saw_candidate_row = true;
        const long long source_timestamp_unix = sqlite3_column_int64(statement.get(), 0);
        const unsigned char* log_text = sqlite3_column_text(statement.get(), 1);
        if (log_text == nullptr)
        {
            last_parse_error = L"A Codex quota candidate log entry is empty.";
            continue;
        }

        CodexQuotaSnapshot parsed_snapshot;
        std::wstring parse_error;
        if (ParseCodexQuotaSnapshotFromLogEntry(reinterpret_cast<const char*>(log_text), source_timestamp_unix, &parsed_snapshot, &parse_error))
        {
            *snapshot = parsed_snapshot;
            return true;
        }

        if (!parse_error.empty())
        {
            last_parse_error = parse_error;
        }
    }

    if (error_message != nullptr)
    {
        *error_message = saw_candidate_row ? last_parse_error : L"No Codex quota records were found in the local logs.";
    }
    return false;
}

bool TryReadLatestCodexQuotaSnapshot(const std::wstring& database_path, CodexQuotaSnapshot* snapshot, std::wstring* error_message)
{
    if (snapshot == nullptr)
    {
        if (error_message != nullptr)
        {
            *error_message = L"The Codex quota output pointer is null.";
        }
        return false;
    }

    const std::filesystem::path codex_home_path = std::filesystem::path(database_path).parent_path();
    std::wstring official_error;
    if (!codex_home_path.empty() && TryReadOfficialCodexUsageSnapshot(codex_home_path.wstring(), snapshot, &official_error))
    {
        return true;
    }

    std::wstring local_error;
    if (TryReadLocalCodexQuotaSnapshot(database_path, snapshot, &local_error))
    {
        return true;
    }

    if (error_message != nullptr)
    {
        *error_message = official_error.empty() ? local_error : official_error;
    }
    return false;
}
