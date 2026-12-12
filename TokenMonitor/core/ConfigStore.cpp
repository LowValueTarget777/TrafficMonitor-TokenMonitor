#include "ConfigStore.h"

#include "JsonUtils.h"
#include "ProviderCatalog.h"
#include "../util/StringUtils.h"

#include <Windows.h>

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <iterator>
#include <mutex>
#include <set>
#include <sstream>

namespace
{
std::mutex g_configuration_save_mutex;

bool IsSupportedProviderId(const std::wstring& provider_id)
{
    const auto* definition = FindProviderDefinition(provider_id);
    return definition && definition->id == provider_id;
}

bool IsSupportedItemId(const std::wstring& provider_id, const std::wstring& item_id)
{
    const auto* definition = FindProviderDefinition(provider_id);
    return definition && ContainsItemId(definition->supported_item_ids, item_id);
}

std::wstring CanonicalItemId(const std::wstring& item_id)
{
    if (item_id == L"CodexFiveHourQuota")
    {
        return kCodexFiveHourItemId;
    }
    if (item_id == L"CodexWeeklyQuota")
    {
        return kCodexWeeklyItemId;
    }
    return item_id;
}

int NormalizeRefreshSeconds(const std::wstring& provider_id, int refresh_seconds)
{
    const auto* definition = FindProviderDefinition(provider_id);
    if (!definition || refresh_seconds < definition->min_refresh_seconds)
        return definition ? definition->default_refresh_seconds : 30;
    return (std::min)(refresh_seconds, 3600);
}

std::wstring NormalizeSourceMode(const std::wstring& mode)
{
    if (mode == kCodexSourceModeLocal || mode == kCodexSourceModeOff)
    {
        return mode;
    }
    return kCodexSourceModeAuto;
}

void NormalizeEntry(ProviderSettingsEntry* entry)
{
    if (!entry || !IsSupportedProviderId(entry->id))
        return;

    entry->refresh_seconds = NormalizeRefreshSeconds(entry->id, entry->refresh_seconds);
    if (entry->id == kDeepSeekProviderId)
    {
        if (entry->currency_preference != L"USD")
        {
            entry->currency_preference = L"CNY";
        }
    }
    else if (entry->id == kCodexProviderId)
    {
        entry->source_mode = NormalizeSourceMode(entry->source_mode);
        entry->api_key_encrypted.clear();
    }

    std::vector<std::wstring> filtered;
    for (const auto& stable_id : FindProviderDefinition(entry->id)->supported_item_ids)
    {
        if (IsSupportedItemId(entry->id, stable_id) && entry->IsItemEnabled(stable_id))
        {
            filtered.emplace_back(stable_id);
        }
    }
    entry->enabled_item_ids = std::move(filtered);
}

void EnsureStableProviders(PluginSettings* settings)
{
    if (settings == nullptr)
    {
        return;
    }
    for (const auto& definition : GetSupportedProviderDefinitions())
        settings->EnsureProviderSettingsEntry(definition.id);
}

LoadedConfiguration BuildDefaultConfiguration()
{
    LoadedConfiguration configuration;
    EnsureStableProviders(&configuration.settings);
    return configuration;
}

void LoadLegacyEnabledItems(const std::string& json, ProviderSettingsEntry* deepseek, ProviderSettingsEntry* codex)
{
    if (deepseek != nullptr)
    {
        if (const auto value = JsonUtils::ExtractBool(json, "balance"); value.has_value())
        {
            deepseek->SetItemEnabled(kDeepSeekBalanceItemId, *value);
        }
        if (const auto value = JsonUtils::ExtractBool(json, "today_spend"); value.has_value())
        {
            deepseek->SetItemEnabled(kDeepSeekTodaySpendItemId, *value);
        }
    }
    if (codex != nullptr)
    {
        if (const auto value = JsonUtils::ExtractBool(json, "codex_five_hour"); value.has_value())
        {
            codex->SetItemEnabled(kCodexFiveHourItemId, *value);
        }
        if (const auto value = JsonUtils::ExtractBool(json, "codex_weekly"); value.has_value())
        {
            codex->SetItemEnabled(kCodexWeeklyItemId, *value);
        }
    }
}

void LoadEntry(const std::string& json, bool schema_v2, ProviderSettingsEntry* entry)
{
    if (entry == nullptr)
    {
        return;
    }

    if (const auto refresh = JsonUtils::ExtractInt(json, "refresh_seconds"); refresh.has_value())
    {
        entry->refresh_seconds = *refresh;
    }

    if (json.find("\"enabled_item_ids\"") != std::string::npos)
    {
        entry->enabled_item_ids.clear();
        for (const std::string& item_id : JsonUtils::ExtractStringArray(json, "enabled_item_ids"))
        {
            const std::wstring wide_item_id = CanonicalItemId(Utf8ToWide(item_id));
            if (IsSupportedItemId(entry->id, wide_item_id))
            {
                entry->SetItemEnabled(wide_item_id, true);
            }
        }
    }
    else if (const auto enabled_items = JsonUtils::ExtractObject(json, "enabled_items"); enabled_items.has_value())
    {
        LoadLegacyEnabledItems(*enabled_items,
            entry->id == kDeepSeekProviderId ? entry : nullptr,
            entry->id == kCodexProviderId ? entry : nullptr);
    }

    const auto* definition = FindProviderDefinition(entry->id);
    if (!definition)
        return;
    if (definition->requires_api_key)
    {
        if (const auto api_key = JsonUtils::ExtractString(json, "api_key_encrypted"); api_key.has_value())
        {
            entry->api_key_encrypted = Utf8ToWide(*api_key);
        }
        if (definition->supports_currency_preference)
        {
            if (const auto currency = JsonUtils::ExtractString(json, "currency_preference"); currency.has_value())
            {
                entry->currency_preference = Utf8ToWide(*currency);
            }
        }
    }
    if (definition->supports_codex_quotas)
    {
        if (const auto path = JsonUtils::ExtractString(json, "cli_path"))
            entry->cli_path = Utf8ToWide(*path);
        if (const auto source_mode = JsonUtils::ExtractString(json, "source_mode"); source_mode.has_value())
        {
            entry->source_mode = Utf8ToWide(*source_mode);
        }
        else if (const auto legacy_mode = JsonUtils::ExtractString(json, "codex_quota_mode"); legacy_mode.has_value())
        {
            entry->source_mode = NormalizeSourceMode(Utf8ToWide(*legacy_mode));
        }

        if (!schema_v2)
        {
            if (const auto official_refresh = JsonUtils::ExtractInt(json, "codex_official_refresh_seconds"); official_refresh.has_value())
            {
                entry->refresh_seconds = *official_refresh;
            }
        }
    }
    NormalizeEntry(entry);
}

bool IsLegacyDeepSeekConfig(const std::string& json)
{
    // Early dual-provider builds used "codex" for the selected page only.
    const auto id = JsonUtils::ExtractString(json, "provider");
    if (!id)
        return JsonUtils::GetValueType(json, "provider") == JsonUtils::ValueType::Missing &&
            JsonUtils::GetValueType(json, "providers") == JsonUtils::ValueType::Missing &&
            JsonUtils::GetValueType(json, "provider_id") == JsonUtils::ValueType::Missing &&
            JsonUtils::GetValueType(json, "selected_provider") == JsonUtils::ValueType::Missing &&
            JsonUtils::ExtractString(json, "currency_preference").has_value() &&
            JsonUtils::ExtractObject(json, "enabled_items").has_value();
    return *id == "deepseek" || (*id == "codex" && JsonUtils::ExtractString(json, "codex_quota_mode") &&
        JsonUtils::ExtractString(json, "currency_preference"));
}

void LoadFlatSettings(const std::string& json, PluginSettings* settings)
{
    ProviderSettingsEntry& deepseek = settings->EnsureProviderSettingsEntry(kDeepSeekProviderId);
    ProviderSettingsEntry& codex = settings->EnsureProviderSettingsEntry(kCodexProviderId);

    if (const auto api_key = JsonUtils::ExtractString(json, "api_key_encrypted"); api_key && IsLegacyDeepSeekConfig(json))
    {
        deepseek.api_key_encrypted = Utf8ToWide(*api_key);
    }
    if (const auto refresh = JsonUtils::ExtractInt(json, "refresh_seconds"); refresh.has_value())
    {
        deepseek.refresh_seconds = *refresh;
    }
    if (const auto currency = JsonUtils::ExtractString(json, "currency_preference"); currency.has_value())
    {
        deepseek.currency_preference = Utf8ToWide(*currency);
    }
    if (const auto mode = JsonUtils::ExtractString(json, "codex_quota_mode"); mode.has_value())
    {
        codex.source_mode = NormalizeSourceMode(Utf8ToWide(*mode));
    }
    if (const auto refresh = JsonUtils::ExtractInt(json, "codex_official_refresh_seconds"); refresh.has_value())
    {
        codex.refresh_seconds = *refresh;
    }
    if (const auto enabled_items = JsonUtils::ExtractObject(json, "enabled_items"); enabled_items.has_value())
    {
        LoadLegacyEnabledItems(*enabled_items, &deepseek, &codex);
    }
    NormalizeEntry(&deepseek);
    NormalizeEntry(&codex);
}

void LoadPersistedStateObject(const std::string& json, PersistedProviderState* state)
{
    if (state == nullptr)
    {
        return;
    }
    if (const auto currency = JsonUtils::ExtractString(json, "currency"); currency.has_value())
    {
        state->currency = Utf8ToWide(*currency);
    }
    if (const auto day_key = JsonUtils::ExtractString(json, "day_key"); day_key.has_value())
    {
        state->last_day_key = Utf8ToWide(*day_key);
    }
    else if (const auto day_key = JsonUtils::ExtractString(json, "last_day_key"); day_key.has_value())
    {
        state->last_day_key = Utf8ToWide(*day_key);
    }
    const auto opening = JsonUtils::ExtractDouble(json, "opening_balance");
    const auto balance = JsonUtils::ExtractDouble(json, "last_balance_snapshot");
    if (!opening || !balance || *opening < *balance - 0.000001)
    {
        *state = {};
        return;
    }
    state->opening_balance = *opening;
    state->last_balance_snapshot = *balance;
    if (const auto increased_at = JsonUtils::ExtractString(json, "last_balance_increase_at"); increased_at.has_value())
    {
        state->last_balance_increase_at = Utf8ToWide(*increased_at);
    }
}

void LoadPersistedState(const std::string& json, PersistedPluginState* persisted_state)
{
    if (const auto state_object = JsonUtils::ExtractObject(json, "state"); state_object.has_value())
    {
        if (const auto deepseek_object = JsonUtils::ExtractObject(*state_object, "deepseek"); deepseek_object.has_value())
        {
            LoadPersistedStateObject(*deepseek_object, &persisted_state->provider_states[kDeepSeekProviderId]);
            return;
        }
    }

    for (const std::string& provider_state : JsonUtils::ExtractObjectArray(json, "provider_states"))
    {
        const auto provider_id = JsonUtils::ExtractString(provider_state, "provider");
        if (provider_id.has_value() && Utf8ToWide(*provider_id) == kDeepSeekProviderId)
        {
            LoadPersistedStateObject(provider_state, &persisted_state->provider_states[kDeepSeekProviderId]);
            return;
        }
    }

    if (!IsLegacyDeepSeekConfig(json))
        return;
    PersistedProviderState legacy_state;
    LoadPersistedStateObject(json, &legacy_state);
    if (!legacy_state.last_day_key.empty())
    {
        persisted_state->provider_states[kDeepSeekProviderId] = legacy_state;
    }
}

bool HasOptionalType(const std::string& json, const std::string& key, JsonUtils::ValueType expected)
{
    const JsonUtils::ValueType actual = JsonUtils::GetValueType(json, key);
    return actual == JsonUtils::ValueType::Missing || actual == expected;
}

bool HasOptionalFiniteNumber(const std::string& json, const std::string& key)
{
    const JsonUtils::ValueType type = JsonUtils::GetValueType(json, key);
    if (type == JsonUtils::ValueType::Missing)
    {
        return true;
    }
    const std::optional<double> value = JsonUtils::ExtractDouble(json, key);
    return type == JsonUtils::ValueType::Number && value.has_value() && std::isfinite(*value);
}

bool HasOptionalInteger(const std::string& json, const std::string& key)
{
    if (!HasOptionalFiniteNumber(json, key))
    {
        return false;
    }
    const std::optional<double> value = JsonUtils::ExtractDouble(json, key);
    return !value.has_value() || std::floor(*value) == *value;
}

bool ValidatePersistedProviderState(const std::string& json)
{
    return HasOptionalType(json, "currency", JsonUtils::ValueType::String) &&
        HasOptionalType(json, "day_key", JsonUtils::ValueType::String) &&
        HasOptionalType(json, "last_day_key", JsonUtils::ValueType::String) &&
        HasOptionalFiniteNumber(json, "opening_balance") &&
        HasOptionalFiniteNumber(json, "last_balance_snapshot") &&
        HasOptionalType(json, "last_balance_increase_at", JsonUtils::ValueType::String);
}

bool ValidateSchemaV2(const std::string& json)
{
    if (!HasOptionalType(json, "selected_provider", JsonUtils::ValueType::String) ||
        JsonUtils::GetValueType(json, "providers") != JsonUtils::ValueType::Array ||
        !JsonUtils::IsArrayOfObjects(json, "providers"))
    {
        return false;
    }

    bool found_supported_provider = false;
    std::set<std::wstring> seen_supported_providers;
    const std::vector<std::string> providers = JsonUtils::ExtractObjectArray(json, "providers");
    for (const std::string& provider : providers)
    {
        std::optional<std::string> id = JsonUtils::ExtractString(provider, "id");
        if (!id.has_value())
        {
            id = JsonUtils::ExtractString(provider, "provider");
        }
        if (!id.has_value())
        {
            id = JsonUtils::ExtractString(provider, "provider_id");
        }
        if (!id.has_value())
        {
            return false;
        }

        const std::wstring provider_id = Utf8ToWide(*id);
        if (!IsSupportedProviderId(provider_id))
        {
            continue;
        }
        if (!seen_supported_providers.insert(provider_id).second)
        {
            return false;
        }
        found_supported_provider = true;
        if (!HasOptionalInteger(provider, "refresh_seconds") ||
            !HasOptionalType(provider, "enabled_items", JsonUtils::ValueType::Object))
        {
            return false;
        }
        if (JsonUtils::GetValueType(provider, "enabled_item_ids") != JsonUtils::ValueType::Missing &&
            (JsonUtils::GetValueType(provider, "enabled_item_ids") != JsonUtils::ValueType::Array ||
                !JsonUtils::IsArrayOfStrings(provider, "enabled_item_ids")))
        {
            return false;
        }
        if (provider_id == kDeepSeekProviderId &&
            (!HasOptionalType(provider, "api_key_encrypted", JsonUtils::ValueType::String) ||
                !HasOptionalType(provider, "currency_preference", JsonUtils::ValueType::String)))
        {
            return false;
        }
        if (provider_id == kCodexProviderId &&
            (!HasOptionalType(provider, "source_mode", JsonUtils::ValueType::String) ||
                !HasOptionalType(provider, "cli_path", JsonUtils::ValueType::String)))
        {
            return false;
        }
        if (provider_id == kOpenCodeProviderId &&
            !HasOptionalType(provider, "api_key_encrypted", JsonUtils::ValueType::String))
        {
            return false;
        }
    }
    if (!found_supported_provider)
    {
        return false;
    }

    const JsonUtils::ValueType state_type = JsonUtils::GetValueType(json, "state");
    if (state_type != JsonUtils::ValueType::Missing && state_type != JsonUtils::ValueType::Object)
    {
        return false;
    }
    if (const std::optional<std::string> state = JsonUtils::ExtractObject(json, "state"); state.has_value())
    {
        const JsonUtils::ValueType deepseek_type = JsonUtils::GetValueType(*state, "deepseek");
        if (deepseek_type != JsonUtils::ValueType::Missing && deepseek_type != JsonUtils::ValueType::Object)
        {
            return false;
        }
        if (const std::optional<std::string> deepseek = JsonUtils::ExtractObject(*state, "deepseek");
            deepseek.has_value() && !ValidatePersistedProviderState(*deepseek))
        {
            return false;
        }
    }
    if (JsonUtils::GetValueType(json, "provider_states") != JsonUtils::ValueType::Missing &&
        (JsonUtils::GetValueType(json, "provider_states") != JsonUtils::ValueType::Array ||
            !JsonUtils::IsArrayOfObjects(json, "provider_states")))
    {
        return false;
    }
    return true;
}

void WriteEnabledItemIds(std::ostringstream& json, const ProviderSettingsEntry& entry)
{
    json << "\"enabled_item_ids\":[";
    bool first = true;
    for (const auto& item_id : entry.enabled_item_ids)
    {
        if (!first)
        {
            json << ',';
        }
        json << '"' << EscapeJsonString(WideToUtf8(item_id)) << '"';
        first = false;
    }
    json << ']';
}
}

LoadedConfiguration LoadConfiguration(const std::wstring& file_path, std::wstring* error_message)
{
    if (error_message != nullptr)
    {
        error_message->clear();
    }
    LoadedConfiguration configuration = BuildDefaultConfiguration();
    std::error_code ec;
    const bool exists = !file_path.empty() && std::filesystem::exists(file_path, ec);
    if (ec && error_message)
        *error_message = L"\u65e0\u6cd5\u8bbf\u95ee\u914d\u7f6e\u6587\u4ef6\uff0c\u8bf7\u68c0\u67e5\u6743\u9650";
    if (!exists)
    {
        return configuration;
    }

    std::ifstream input(std::filesystem::path(file_path), std::ios::binary);
    if (!input)
    {
        if (error_message != nullptr)
        {
            *error_message = L"\u65e0\u6cd5\u6253\u5f00\u914d\u7f6e\u6587\u4ef6";
        }
        return configuration;
    }

    const std::string json((std::istreambuf_iterator<char>(input)), std::istreambuf_iterator<char>());
    if (!JsonUtils::IsValidObject(json))
    {
        if (error_message != nullptr)
        {
            *error_message = L"\u914d\u7f6e\u6587\u4ef6\u683c\u5f0f\u635f\u574f\uff0c\u8bf7\u5148\u5907\u4efd\u5e76\u68c0\u67e5 JSON";
        }
        return configuration;
    }

    const JsonUtils::ValueType schema_type = JsonUtils::GetValueType(json, "schema_version");
    if (schema_type != JsonUtils::ValueType::Missing && schema_type != JsonUtils::ValueType::Number)
    {
        if (error_message != nullptr)
        {
            *error_message = L"\u914d\u7f6e\u6587\u4ef6\u7248\u672c\u65e0\u6548";
        }
        return configuration;
    }
    const std::optional<double> schema_number = JsonUtils::ExtractDouble(json, "schema_version");
    if (schema_type == JsonUtils::ValueType::Number &&
        (!schema_number.has_value() || !std::isfinite(*schema_number) ||
            (*schema_number != 1.0 && *schema_number != 2.0)))
    {
        if (error_message != nullptr)
        {
            *error_message = L"\u4e0d\u652f\u6301\u6b64\u914d\u7f6e\u6587\u4ef6\u7248\u672c";
        }
        return configuration;
    }
    const bool schema_v2 = schema_number.has_value() && *schema_number == 2.0;
    if (schema_v2 && !ValidateSchemaV2(json))
    {
        if (error_message != nullptr)
        {
            *error_message = L"\u914d\u7f6e\u6587\u4ef6\u5b57\u6bb5\u683c\u5f0f\u9519\u8bef";
        }
        return configuration;
    }

    if (const auto selected = JsonUtils::ExtractString(json, "selected_provider"); selected.has_value())
    {
        configuration.settings.selected_provider = Utf8ToWide(*selected);
    }
    else if (const auto selected = JsonUtils::ExtractString(json, "provider"); selected.has_value())
    {
        configuration.settings.selected_provider = Utf8ToWide(*selected);
    }

    const std::vector<std::string> provider_objects = JsonUtils::ExtractObjectArray(json, "providers");
    if (provider_objects.empty())
    {
        LoadFlatSettings(json, &configuration.settings);
    }
    else
    {
        configuration.settings.providers.clear();
        for (const std::string& provider_object : provider_objects)
        {
            std::optional<std::string> id = JsonUtils::ExtractString(provider_object, "id");
            if (!id.has_value())
            {
                id = JsonUtils::ExtractString(provider_object, "provider");
            }
            if (!id.has_value())
            {
                id = JsonUtils::ExtractString(provider_object, "provider_id");
            }
            if (!id.has_value() || !IsSupportedProviderId(Utf8ToWide(*id)))
            {
                continue;
            }

            ProviderSettingsEntry entry = BuildDefaultProviderSettings(Utf8ToWide(*id));
            LoadEntry(provider_object, schema_v2, &entry);
            configuration.settings.providers.push_back(std::move(entry));
        }
        EnsureStableProviders(&configuration.settings);
    }

    LoadPersistedState(json, &configuration.persisted_state);
    const auto legacy_state = configuration.persisted_state.provider_states.find(kDeepSeekProviderId);
    if (legacy_state != configuration.persisted_state.provider_states.end() && legacy_state->second.currency.empty())
    {
        // Older files have no currency marker; retain their configured currency.
        const auto* settings = configuration.settings.FindProviderSettingsEntry(kDeepSeekProviderId);
        if (settings != nullptr)
        {
            legacy_state->second.currency = settings->currency_preference;
        }
    }
    return configuration;
}

bool SaveConfiguration(const std::wstring& file_path, const LoadedConfiguration& configuration, std::wstring* error_message)
{
    if (error_message)
        error_message->clear();
    if (file_path.empty())
    {
        if (error_message != nullptr)
        {
            *error_message = L"\u914d\u7f6e\u8def\u5f84\u4e0d\u53ef\u7528\uff0c\u8bf7\u68c0\u67e5\u63d2\u4ef6\u76ee\u5f55\u548c\u539f\u914d\u7f6e";
        }
        return false;
    }

    std::lock_guard<std::mutex> save_lock(g_configuration_save_mutex);
    const std::filesystem::path path(file_path);
    try
    {
        if (!path.parent_path().empty())
        {
            std::filesystem::create_directories(path.parent_path());
        }
    }
    catch (...)
    {
        if (error_message != nullptr)
        {
            *error_message = L"\u65e0\u6cd5\u521b\u5efa\u914d\u7f6e\u76ee\u5f55";
        }
        return false;
    }

    PluginSettings settings = configuration.settings;
    EnsureStableProviders(&settings);
    PersistedProviderState deepseek_state;
    if (const auto state = configuration.persisted_state.provider_states.find(kDeepSeekProviderId);
        state != configuration.persisted_state.provider_states.end())
    {
        deepseek_state = state->second;
    }

    if (!std::isfinite(deepseek_state.opening_balance) || !std::isfinite(deepseek_state.last_balance_snapshot))
    {
        if (error_message)
            *error_message = L"\u4f59\u989d\u72b6\u6001\u65e0\u6548\uff0c\u5df2\u4fdd\u7559\u539f\u914d\u7f6e";
        return false;
    }
    std::ostringstream json;
    json.imbue(std::locale::classic());
    json << std::setprecision(17);
    json << "{\n";
    json << "  \"schema_version\":2,\n";
    json << "  \"selected_provider\":\"" << EscapeJsonString(WideToUtf8(settings.selected_provider)) << "\",\n";
    json << "  \"providers\":[\n";
    bool first = true;
    for (const auto& definition : GetSupportedProviderDefinitions())
    {
        auto& entry = settings.EnsureProviderSettingsEntry(definition.id);
        NormalizeEntry(&entry);
        if (!first)
            json << ",\n";
        first = false;
        json << "    {\"id\":\"" << EscapeJsonString(WideToUtf8(entry.id)) << "\",\"refresh_seconds\":" << entry.refresh_seconds << ',';
        WriteEnabledItemIds(json, entry);
        if (definition.requires_api_key)
            json << ",\"api_key_encrypted\":\"" << EscapeJsonString(WideToUtf8(entry.api_key_encrypted)) << '"';
        if (definition.supports_currency_preference)
            json << ",\"currency_preference\":\"" << EscapeJsonString(WideToUtf8(entry.currency_preference)) << '"';
        if (definition.supports_codex_quotas)
        {
            json << ",\"cli_path\":\"" << EscapeJsonString(WideToUtf8(entry.cli_path)) << '"';
            json << ",\"source_mode\":\"" << EscapeJsonString(WideToUtf8(entry.source_mode)) << '"';
        }
        json << '}';
    }
    json << '\n';
    json << "  ],\n";
    json << "  \"state\":{\"deepseek\":{";
    json << "\"currency\":\"" << EscapeJsonString(WideToUtf8(deepseek_state.currency)) << "\",";
    json << "\"day_key\":\"" << EscapeJsonString(WideToUtf8(deepseek_state.last_day_key)) << "\",";
    json << "\"opening_balance\":" << deepseek_state.opening_balance << ',';
    json << "\"last_balance_snapshot\":" << deepseek_state.last_balance_snapshot << ',';
    json << "\"last_balance_increase_at\":\"" << EscapeJsonString(WideToUtf8(deepseek_state.last_balance_increase_at)) << "\"}}\n";
    json << "}\n";

    const std::string content = json.str();
    if (!JsonUtils::IsValidObject(content) || !ValidateSchemaV2(content))
    {
        if (error_message) *error_message = L"\u914d\u7f6e\u6821\u9a8c\u5931\u8d25\uff0c\u5df2\u4fdd\u7559\u539f\u6587\u4ef6";
        return false;
    }

    const std::wstring temporary_file_path = file_path + L".tmp";
    std::ofstream output(std::filesystem::path(temporary_file_path), std::ios::binary | std::ios::trunc);
    if (!output)
    {
        if (error_message != nullptr)
        {
            *error_message = L"\u65e0\u6cd5\u5199\u5165\u914d\u7f6e\u6587\u4ef6\uff0c\u8bf7\u68c0\u67e5\u6743\u9650";
        }
        return false;
    }

    output.write(content.data(), static_cast<std::streamsize>(content.size()));
    output.flush();
    output.close();
    if (!output)
    {
        DeleteFileW(temporary_file_path.c_str());
        if (error_message != nullptr)
        {
            *error_message = L"\u65e0\u6cd5\u5199\u5165\u4e34\u65f6\u6587\u4ef6\uff0c\u8bf7\u68c0\u67e5\u78c1\u76d8\u7a7a\u95f4";
        }
        return false;
    }

    if (!MoveFileExW(temporary_file_path.c_str(), file_path.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH))
    {
        DeleteFileW(temporary_file_path.c_str());
        if (error_message != nullptr)
        {
            *error_message = L"\u65e0\u6cd5\u66ff\u6362\u914d\u7f6e\u6587\u4ef6\uff0c\u8bf7\u68c0\u67e5\u76ee\u5f55\u6743\u9650\u6216\u6587\u4ef6\u5360\u7528";
        }
        return false;
    }
    return true;
}
