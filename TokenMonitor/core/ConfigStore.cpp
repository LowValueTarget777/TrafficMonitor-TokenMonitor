#include "ConfigStore.h"

#include "JsonUtils.h"
#include "ProviderCatalog.h"
#include "../util/StringUtils.h"

#include <filesystem>
#include <fstream>
#include <iterator>
#include <sstream>

namespace
{
LoadedConfiguration BuildDefaultConfiguration()
{
    return LoadedConfiguration{};
}

std::wstring NormalizeCodexQuotaMode(std::wstring mode)
{
    if (mode == kCodexQuotaModeOfficial || mode == kCodexQuotaModeLocal || mode == kCodexQuotaModeOff)
    {
        return mode;
    }
    return kCodexQuotaModeLocal;
}

int NormalizeCodexOfficialRefreshSeconds(int refresh_seconds)
{
    if (refresh_seconds < 60)
    {
        return kDefaultCodexOfficialRefreshSeconds;
    }
    if (refresh_seconds > 3600)
    {
        return 3600;
    }
    return refresh_seconds;
}
}

LoadedConfiguration LoadConfiguration(const std::wstring& file_path, std::wstring* error_message)
{
    LoadedConfiguration configuration = BuildDefaultConfiguration();

    if (file_path.empty() || !std::filesystem::exists(file_path))
    {
        return configuration;
    }

    std::ifstream input_stream(std::filesystem::path(file_path), std::ios::binary);
    if (!input_stream)
    {
        if (error_message != nullptr)
        {
            *error_message = L"Unable to open the configuration file.";
        }
        return configuration;
    }

    std::string json_content((std::istreambuf_iterator<char>(input_stream)), std::istreambuf_iterator<char>());
    if (json_content.empty())
    {
        return configuration;
    }

    if (const std::optional<std::string> provider = JsonUtils::ExtractString(json_content, "provider"); provider.has_value())
    {
        configuration.settings.provider = Utf8ToWide(*provider);
    }
    if (const std::optional<std::string> api_key_encrypted = JsonUtils::ExtractString(json_content, "api_key_encrypted"); api_key_encrypted.has_value())
    {
        configuration.settings.api_key_encrypted = Utf8ToWide(*api_key_encrypted);
    }
    if (const std::optional<int> refresh_seconds = JsonUtils::ExtractInt(json_content, "refresh_seconds"); refresh_seconds.has_value())
    {
        configuration.settings.refresh_seconds = *refresh_seconds;
    }
    if (const std::optional<int> codex_official_refresh_seconds = JsonUtils::ExtractInt(json_content, "codex_official_refresh_seconds"); codex_official_refresh_seconds.has_value())
    {
        configuration.settings.codex_official_refresh_seconds = *codex_official_refresh_seconds;
    }
    if (const std::optional<std::string> currency_preference = JsonUtils::ExtractString(json_content, "currency_preference"); currency_preference.has_value())
    {
        configuration.settings.currency_preference = Utf8ToWide(*currency_preference);
    }
    if (const std::optional<std::string> codex_quota_mode = JsonUtils::ExtractString(json_content, "codex_quota_mode"); codex_quota_mode.has_value())
    {
        configuration.settings.codex_quota_mode = Utf8ToWide(*codex_quota_mode);
    }
    if (const std::optional<std::string> codex_five_hour_text = JsonUtils::ExtractString(json_content, "codex_five_hour_text"); codex_five_hour_text.has_value())
    {
        configuration.settings.codex_quotas.five_hour_text = Utf8ToWide(*codex_five_hour_text);
    }
    if (const std::optional<std::string> codex_weekly_text = JsonUtils::ExtractString(json_content, "codex_weekly_text"); codex_weekly_text.has_value())
    {
        configuration.settings.codex_quotas.weekly_text = Utf8ToWide(*codex_weekly_text);
    }
    if (const std::optional<std::string> enabled_items = JsonUtils::ExtractObject(json_content, "enabled_items"); enabled_items.has_value())
    {
        if (const std::optional<bool> balance_enabled = JsonUtils::ExtractBool(*enabled_items, "balance"); balance_enabled.has_value())
        {
            configuration.settings.enabled_items.balance = *balance_enabled;
        }
        if (const std::optional<bool> today_enabled = JsonUtils::ExtractBool(*enabled_items, "today_spend"); today_enabled.has_value())
        {
            configuration.settings.enabled_items.today_spend = *today_enabled;
        }
        if (const std::optional<bool> month_enabled = JsonUtils::ExtractBool(*enabled_items, "month_spend"); month_enabled.has_value())
        {
            configuration.settings.enabled_items.month_spend = *month_enabled;
        }
        if (const std::optional<bool> codex_five_hour_enabled = JsonUtils::ExtractBool(*enabled_items, "codex_five_hour"); codex_five_hour_enabled.has_value())
        {
            configuration.settings.enabled_items.codex_five_hour = *codex_five_hour_enabled;
        }
        if (const std::optional<bool> codex_weekly_enabled = JsonUtils::ExtractBool(*enabled_items, "codex_weekly"); codex_weekly_enabled.has_value())
        {
            configuration.settings.enabled_items.codex_weekly = *codex_weekly_enabled;
        }
    }
    if (const std::optional<std::string> last_day_key = JsonUtils::ExtractString(json_content, "last_day_key"); last_day_key.has_value())
    {
        configuration.persisted_state.last_day_key = Utf8ToWide(*last_day_key);
    }
    if (const std::optional<double> opening_balance = JsonUtils::ExtractDoubleFromString(json_content, "opening_balance"); opening_balance.has_value())
    {
        configuration.persisted_state.opening_balance = *opening_balance;
    }
    if (const std::optional<std::string> last_month_key = JsonUtils::ExtractString(json_content, "last_month_key"); last_month_key.has_value())
    {
        configuration.persisted_state.last_month_key = Utf8ToWide(*last_month_key);
    }
    if (const std::optional<double> month_opening_balance = JsonUtils::ExtractDoubleFromString(json_content, "month_opening_balance"); month_opening_balance.has_value())
    {
        configuration.persisted_state.month_opening_balance = *month_opening_balance;
    }
    if (const std::optional<double> last_balance_snapshot = JsonUtils::ExtractDoubleFromString(json_content, "last_balance_snapshot"); last_balance_snapshot.has_value())
    {
        configuration.persisted_state.last_balance_snapshot = *last_balance_snapshot;
    }

    if (configuration.settings.refresh_seconds < 5)
    {
        configuration.settings.refresh_seconds = 30;
    }
    configuration.settings.provider = NormalizeProviderId(configuration.settings.provider);
    if (configuration.settings.currency_preference.empty())
    {
        configuration.settings.currency_preference = L"CNY";
    }
    configuration.settings.codex_quota_mode = NormalizeCodexQuotaMode(configuration.settings.codex_quota_mode);
    configuration.settings.codex_official_refresh_seconds = NormalizeCodexOfficialRefreshSeconds(configuration.settings.codex_official_refresh_seconds);

    return configuration;
}

bool SaveConfiguration(const std::wstring& file_path, const LoadedConfiguration& configuration, std::wstring* error_message)
{
    if (file_path.empty())
    {
        if (error_message != nullptr)
        {
            *error_message = L"The configuration file path is empty.";
        }
        return false;
    }

    try
    {
        std::filesystem::create_directories(std::filesystem::path(file_path).parent_path());
    }
    catch (...)
    {
        if (error_message != nullptr)
        {
            *error_message = L"Unable to create the configuration directory.";
        }
        return false;
    }

    std::ostringstream json;
    json << "{\n";
    json << "  \"provider\": \"" << EscapeJsonString(WideToUtf8(configuration.settings.provider)) << "\",\n";
    json << "  \"api_key_encrypted\": \"" << EscapeJsonString(WideToUtf8(configuration.settings.api_key_encrypted)) << "\",\n";
    json << "  \"refresh_seconds\": " << configuration.settings.refresh_seconds << ",\n";
    json << "  \"codex_official_refresh_seconds\": " << NormalizeCodexOfficialRefreshSeconds(configuration.settings.codex_official_refresh_seconds) << ",\n";
    json << "  \"currency_preference\": \"" << EscapeJsonString(WideToUtf8(configuration.settings.currency_preference)) << "\",\n";
    json << "  \"codex_quota_mode\": \"" << EscapeJsonString(WideToUtf8(NormalizeCodexQuotaMode(configuration.settings.codex_quota_mode))) << "\",\n";
    json << "  \"codex_five_hour_text\": \"" << EscapeJsonString(WideToUtf8(configuration.settings.codex_quotas.five_hour_text)) << "\",\n";
    json << "  \"codex_weekly_text\": \"" << EscapeJsonString(WideToUtf8(configuration.settings.codex_quotas.weekly_text)) << "\",\n";
    json << "  \"enabled_items\": {\n";
    json << "    \"balance\": " << (configuration.settings.enabled_items.balance ? "true" : "false") << ",\n";
    json << "    \"today_spend\": " << (configuration.settings.enabled_items.today_spend ? "true" : "false") << ",\n";
    json << "    \"month_spend\": " << (configuration.settings.enabled_items.month_spend ? "true" : "false") << ",\n";
    json << "    \"codex_five_hour\": " << (configuration.settings.enabled_items.codex_five_hour ? "true" : "false") << ",\n";
    json << "    \"codex_weekly\": " << (configuration.settings.enabled_items.codex_weekly ? "true" : "false") << "\n";
    json << "  },\n";
    json << "  \"last_day_key\": \"" << EscapeJsonString(WideToUtf8(configuration.persisted_state.last_day_key)) << "\",\n";
    json << "  \"opening_balance\": \"" << configuration.persisted_state.opening_balance << "\",\n";
    json << "  \"last_month_key\": \"" << EscapeJsonString(WideToUtf8(configuration.persisted_state.last_month_key)) << "\",\n";
    json << "  \"month_opening_balance\": \"" << configuration.persisted_state.month_opening_balance << "\",\n";
    json << "  \"last_balance_snapshot\": \"" << configuration.persisted_state.last_balance_snapshot << "\"\n";
    json << "}\n";

    std::ofstream output_stream(std::filesystem::path(file_path), std::ios::binary | std::ios::trunc);
    if (!output_stream)
    {
        if (error_message != nullptr)
        {
            *error_message = L"Unable to write the configuration file.";
        }
        return false;
    }

    const std::string content = json.str();
    output_stream.write(content.data(), static_cast<std::streamsize>(content.size()));
    return static_cast<bool>(output_stream);
}
