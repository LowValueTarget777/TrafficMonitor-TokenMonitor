#pragma once

#include <string>
#include <vector>

struct PluginSettings;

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
