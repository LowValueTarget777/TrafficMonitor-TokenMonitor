#include "ProviderCatalog.h"

#include "PluginSettings.h"
#include "../providers/codex/CodexProvider.h"
#include "../providers/deepseek/DeepSeekProvider.h"
#include "../providers/opencode/OpenCodeProvider.h"

#include <algorithm>
#include <cwchar>

namespace
{
std::vector<ProviderDefinition> BuildSupportedProviders()
{
    ProviderDefinition deepseek;
    deepseek.id = L"deepseek";
    deepseek.display_name = L"DeepSeek";
    deepseek.taskbar_prefix = L"DS";
    deepseek.api_key_label = L"DeepSeek API Key";
    deepseek.supports_remote_balance = true;
    deepseek.supports_daily_spend = true;
    deepseek.requires_api_key = true;
    deepseek.supports_currency_preference = true;
    deepseek.supports_refresh_interval = true;
    deepseek.supported_item_ids = {kDeepSeekBalanceItemId, kDeepSeekTodaySpendItemId};
    deepseek.settings_fields = {L"api_key_encrypted", L"currency_preference", L"refresh_seconds"};
    deepseek.layout = {{ProviderConnectionField::ApiKey, ProviderConnectionField::RefreshSeconds,
        ProviderConnectionField::CurrencyPreference}, {ProviderDisplayItem::Balance, ProviderDisplayItem::TodaySpend}};
    deepseek.min_refresh_seconds = 5;
    deepseek.default_refresh_seconds = kDefaultDeepSeekRefreshSeconds;
    deepseek.factory = CreateDeepSeekProviderAdapter;

    ProviderDefinition codex;
    codex.id = L"codex";
    codex.display_name = L"Codex";
    codex.taskbar_prefix = L"CX";
    codex.supports_codex_quotas = true;
    codex.supported_item_ids = {kCodexFiveHourItemId, kCodexWeeklyItemId};
    codex.settings_fields = {L"source_mode", L"refresh_seconds", L"cli_path"};
    codex.layout = {{ProviderConnectionField::CodexSourceMode, ProviderConnectionField::CodexRefreshSeconds,
        ProviderConnectionField::CodexCliPath}, {ProviderDisplayItem::CodexFiveHour, ProviderDisplayItem::CodexWeekly}};
    codex.supports_refresh_interval = true;
    codex.min_refresh_seconds = 60;
    codex.default_refresh_seconds = kDefaultCodexRefreshSeconds;
    codex.factory = CreateCodexProviderAdapter;
    codex.refresh_seconds_resolver = ResolveCodexProviderRefreshSeconds;

    ProviderDefinition opencode;
    opencode.id = kOpenCodeProviderId;
    opencode.display_name = L"OpenCode Go";
    opencode.taskbar_prefix = L"OC";
    opencode.api_key_label = L"OpenCode Go API Key";
    opencode.requires_api_key = true;
    opencode.supports_refresh_interval = true;
    opencode.supported_item_ids = {kOpenCodeFiveHourItemId, kOpenCodeWeeklyItemId, kOpenCodeMonthlyItemId};
    opencode.settings_fields = {L"api_key_encrypted", L"refresh_seconds"};
    opencode.layout = {{ProviderConnectionField::ApiKey, ProviderConnectionField::RefreshSeconds},
        {ProviderDisplayItem::OpenCodeFiveHour, ProviderDisplayItem::OpenCodeWeekly, ProviderDisplayItem::OpenCodeMonthly}};
    opencode.min_refresh_seconds = 60;
    opencode.default_refresh_seconds = kDefaultOpenCodeRefreshSeconds;
    opencode.factory = CreateOpenCodeProviderAdapter;
    opencode.refresh_seconds_resolver = ResolveOpenCodeProviderRefreshSeconds;
    return {deepseek, codex, opencode};
}

const std::vector<ProviderDefinition> kSupportedProviders = BuildSupportedProviders();
}

const std::vector<ProviderDefinition>& GetSupportedProviderDefinitions()
{
    return kSupportedProviders;
}

const ProviderDefinition& GetDefaultProviderDefinition()
{
    return kSupportedProviders.front();
}

const ProviderDefinition& GetDefaultBalanceProviderDefinition()
{
    for (const ProviderDefinition& definition : kSupportedProviders)
    {
        if (definition.supports_remote_balance)
        {
            return definition;
        }
    }
    return GetDefaultProviderDefinition();
}

const ProviderDefinition* FindProviderDefinition(const std::wstring& provider_id)
{
    for (const ProviderDefinition& definition : kSupportedProviders)
    {
        if (_wcsicmp(definition.id.c_str(), provider_id.c_str()) == 0)
        {
            return &definition;
        }
    }
    return nullptr;
}

std::wstring NormalizeProviderId(const std::wstring& provider_id)
{
    if (const ProviderDefinition* definition = FindProviderDefinition(provider_id))
    {
        return definition->id;
    }
    return GetDefaultProviderDefinition().id;
}

std::wstring ResolveBalanceProviderId(const PluginSettings& settings)
{
    const ProviderSettingsEntry* deepseek = settings.FindProviderSettingsEntry(kDeepSeekProviderId);
    if (deepseek == nullptr ||
        (!deepseek->IsItemEnabled(kDeepSeekBalanceItemId) && !deepseek->IsItemEnabled(kDeepSeekTodaySpendItemId)))
    {
        return {};
    }
    return kDeepSeekProviderId;
}

ProviderDialogSections GetProviderDialogSections(const std::wstring& provider_id)
{
    const ProviderDefinition* definition = FindProviderDefinition(provider_id);
    if (definition == nullptr)
    {
        definition = &GetDefaultProviderDefinition();
    }

    ProviderDialogSections sections;
    sections.show_api_key = definition->requires_api_key;
    sections.show_currency = definition->supports_currency_preference;
    sections.show_refresh_seconds = definition->supports_refresh_interval;
    sections.show_balance_items = definition->supports_remote_balance || definition->supports_daily_spend;
    sections.show_codex_quota_items = definition->supports_codex_quotas;
    return sections;
}

bool HasAnyEnabledProviderItem(const ProviderDefinition& definition, const ProviderSettingsEntry& settings)
{
    if (definition.id == kCodexProviderId && settings.source_mode == kCodexSourceModeOff)
        return false;
    for (const std::wstring& item_id : definition.supported_item_ids)
    {
        if (settings.IsItemEnabled(item_id))
        {
            return true;
        }
    }
    return false;
}

int ResolveProviderRefreshSeconds(const ProviderDefinition& definition, const ProviderSettingsEntry& settings)
{
    if (definition.refresh_seconds_resolver != nullptr)
    {
        return definition.refresh_seconds_resolver(settings);
    }
    return std::clamp(settings.refresh_seconds, definition.min_refresh_seconds, 3600);
}
