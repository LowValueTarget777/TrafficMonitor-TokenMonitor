#pragma once

#include "ProviderTypes.h"
#include "../ProviderDialogLayout.h"

#include <memory>
#include <string>
#include <vector>

struct PluginSettings;
struct ProviderSettingsEntry;

using ProviderAdapterFactory = std::unique_ptr<IProviderAdapter> (*)(const ProviderSettingsEntry& settings, std::wstring* error_message);
using ProviderRefreshSecondsResolver = int (*)(const ProviderSettingsEntry& settings);

struct ProviderDefinition
{
    std::wstring id;
    std::wstring display_name;
    std::wstring taskbar_prefix;
    std::wstring api_key_label;
    bool supports_remote_balance = false;
    bool supports_daily_spend = false;
    bool requires_api_key = false;
    bool supports_currency_preference = false;
    bool supports_refresh_interval = false;
    bool supports_codex_quotas = false;
    ProviderDialogLayout layout;
    int min_refresh_seconds = 1;
    int default_refresh_seconds = 30;
    std::vector<std::wstring> supported_item_ids;
    std::vector<std::wstring> settings_fields;
    ProviderAdapterFactory factory = nullptr;
    ProviderRefreshSecondsResolver refresh_seconds_resolver = nullptr;
};

struct ProviderDialogSections
{
    bool show_api_key = false;
    bool show_currency = false;
    bool show_refresh_seconds = false;
    bool show_balance_items = false;
    bool show_codex_quota_items = false;
};

const std::vector<ProviderDefinition>& GetSupportedProviderDefinitions();
const ProviderDefinition& GetDefaultProviderDefinition();
const ProviderDefinition& GetDefaultBalanceProviderDefinition();
const ProviderDefinition* FindProviderDefinition(const std::wstring& provider_id);
std::wstring NormalizeProviderId(const std::wstring& provider_id);
std::wstring ResolveBalanceProviderId(const PluginSettings& settings);
ProviderDialogSections GetProviderDialogSections(const std::wstring& provider_id);
bool HasAnyEnabledProviderItem(const ProviderDefinition& definition, const ProviderSettingsEntry& settings);
int ResolveProviderRefreshSeconds(const ProviderDefinition& definition, const ProviderSettingsEntry& settings);
