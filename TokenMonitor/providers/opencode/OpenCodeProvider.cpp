#include "OpenCodeProvider.h"

#include "../../core/JsonUtils.h"
#include "../../core/PluginSettings.h"
#include "../../util/SecurityUtils.h"
#include "../../util/TimeUtils.h"
#include "../../util/WinHttpClient.h"

#include <algorithm>
#include <chrono>
#include <ctime>
#include <iomanip>
#include <sstream>
#include <vector>

#include <Windows.h>

namespace
{
constexpr int kRollingWindowMinutes = 300;
constexpr int kWeeklyWindowMinutes = 10080;
constexpr int kMonthlyWindowMinutes = 43200;

void SecureErase(std::wstring* value) noexcept
{
    if (value == nullptr || value->empty())
    {
        return;
    }

    SecureZeroMemory(value->data(), value->size() * sizeof(wchar_t));
    value->clear();
}

struct OpenCodePollSecrets
{
    std::wstring api_key;
    std::vector<std::wstring> headers;

    ~OpenCodePollSecrets()
    {
        SecureErase(&api_key);
        for (std::wstring& header : headers)
        {
            SecureErase(&header);
        }
    }
};

long long NormalizeUnixTimestamp(double value)
{
    const long long timestamp = static_cast<long long>(value);
    if (timestamp > 100000000000LL)
    {
        return timestamp / 1000;
    }
    return timestamp;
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

bool ExtractUsedPercent(const std::string& window_json, int* used_percent)
{
    for (const char* key : {"percent", "used_percent", "usedPercent", "used"})
    {
        if (const std::optional<double> value = JsonUtils::ExtractDouble(window_json, key))
        {
            *used_percent = std::clamp(static_cast<int>(*value), 0, 100);
            return true;
        }
    }
    return false;
}

bool ExtractResetAtUnix(const std::string& window_json, long long now_unix, long long* reset_at_unix)
{
    for (const char* key : {"resetsAt", "resets_at", "resetAt", "reset_at"})
    {
        if (const std::optional<std::string> value = JsonUtils::ExtractString(window_json, key))
        {
            if (const std::optional<long long> parsed = ParseIso8601UtcTimestamp(*value))
            {
                *reset_at_unix = *parsed;
                return true;
            }
        }
    }

    for (const char* key : {"resets_at_unix", "reset_at_unix"})
    {
        if (const std::optional<double> value = JsonUtils::ExtractDouble(window_json, key))
        {
            if (*value > 0)
            {
                *reset_at_unix = NormalizeUnixTimestamp(*value);
                return true;
            }
        }
    }

    for (const char* key : {"resets_in_seconds", "resets_in", "reset_in_seconds"})
    {
        if (const std::optional<double> value = JsonUtils::ExtractDouble(window_json, key))
        {
            if (*value >= 0)
            {
                *reset_at_unix = now_unix + static_cast<long long>(*value);
                return true;
            }
        }
    }
    return false;
}

void ParseWindow(const std::string& root_json, const char* window_key, int duration_minutes, long long now_unix, QuotaWindowSnapshot* out)
{
    if (out == nullptr)
    {
        return;
    }

    if (const std::optional<std::string> window_object = JsonUtils::ExtractObject(root_json, window_key))
    {
        int used_percent = -1;
        if (!ExtractUsedPercent(*window_object, &used_percent))
        {
            return;
        }

        out->availability = MetricAvailability::Available;
        out->used_percent = used_percent;
        out->remaining_percent = 100 - used_percent;
        out->duration_minutes = duration_minutes;

        long long reset_at_unix = 0;
        if (ExtractResetAtUnix(*window_object, now_unix, &reset_at_unix))
        {
            out->reset_at_unix = reset_at_unix;
        }
        return;
    }

    if (const std::optional<double> value = JsonUtils::ExtractDouble(root_json, window_key))
    {
        const int used_percent = std::clamp(static_cast<int>(*value), 0, 100);
        out->availability = MetricAvailability::Available;
        out->used_percent = used_percent;
        out->remaining_percent = 100 - used_percent;
        out->duration_minutes = duration_minutes;
    }
}
}

ProviderPollResult ParseOpenCodeUsageResponse(const std::string& response_body)
{
    ProviderPollResult result;

    if (!JsonUtils::IsValidObject(response_body))
    {
        result.error_message = L"OpenCode Go returned an invalid payload.";
        return result;
    }

    const long long now_unix = std::chrono::duration_cast<std::chrono::seconds>(Now().time_since_epoch()).count();

    std::string root_json = response_body;
    if (const std::optional<std::string> usage_object = JsonUtils::ExtractObject(response_body, "usage"))
    {
        root_json = *usage_object;
    }

    ParseWindow(root_json, "rolling", kRollingWindowMinutes, now_unix, &result.five_hour);
    ParseWindow(root_json, "weekly", kWeeklyWindowMinutes, now_unix, &result.weekly);
    ParseWindow(root_json, "monthly", kMonthlyWindowMinutes, now_unix, &result.monthly);

    const bool has_any_window =
        result.five_hour.availability == MetricAvailability::Available ||
        result.weekly.availability == MetricAvailability::Available ||
        result.monthly.availability == MetricAvailability::Available;

    if (!has_any_window)
    {
        result.error_message = L"OpenCode Go returned no quota windows.";
        return result;
    }

    result.success = true;
    result.source_name = L"opencode-go-api";
    result.fetched_at_unix = now_unix;
    return result;
}

OpenCodeProvider::OpenCodeProvider(std::wstring api_key_encrypted, int refresh_seconds)
    : api_key_encrypted_(std::move(api_key_encrypted))
    , refresh_seconds_(refresh_seconds)
{
}

ProviderPollResult OpenCodeProvider::Poll()
{
    OpenCodePollSecrets secrets;
    std::wstring decrypt_error;
    if (!DecryptStringForCurrentUser(api_key_encrypted_, &secrets.api_key, &decrypt_error))
    {
        ProviderPollResult result;
        result.error_message = decrypt_error.empty() ? L"Failed to decrypt the OpenCode Go API key." : decrypt_error;
        return result;
    }

    if (secrets.api_key.empty())
    {
        ProviderPollResult result;
        result.error_message = L"The OpenCode Go API key is empty.";
        return result;
    }

    secrets.headers.emplace_back(L"Accept: application/json");
    secrets.headers.emplace_back(L"Authorization: Bearer " + secrets.api_key);

    const HttpResponse response = HttpGet(
        L"opencode.ai",
        L"/zen/go/v1/usage",
        secrets.headers,
        10000);

    if (!response.success)
    {
        ProviderPollResult result;
        result.error_message = response.error_message.empty() ? L"Failed to call the OpenCode Go API." : response.error_message;
        return result;
    }

    if (response.status_code != 200)
    {
        ProviderPollResult result;
        std::wostringstream message;
        message << L"OpenCode Go returned HTTP " << response.status_code << L".";
        result.error_message = message.str();
        return result;
    }

    return ParseOpenCodeUsageResponse(response.body);
}

std::unique_ptr<IProviderAdapter> CreateOpenCodeProviderAdapter(const ProviderSettingsEntry& settings, std::wstring* error_message)
{
    if (settings.api_key_encrypted.empty())
    {
        if (error_message != nullptr)
        {
            *error_message = L"Please configure an OpenCode Go API key first.";
        }
        return nullptr;
    }

    if (error_message != nullptr)
    {
        error_message->clear();
    }
    return std::make_unique<OpenCodeProvider>(settings.api_key_encrypted, ResolveOpenCodeProviderRefreshSeconds(settings));
}

int ResolveOpenCodeProviderRefreshSeconds(const ProviderSettingsEntry& settings)
{
    return std::clamp(settings.refresh_seconds, 60, 3600);
}
