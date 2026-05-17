#include "ProviderCatalog.h"

#include "PluginSettings.h"

#include <cwchar>

namespace
{
const std::vector<ProviderDefinition> kSupportedProviders = {
    {L"deepseek", L"DeepSeek", L"DS", L"DeepSeek API Key", true, true, true, true, true, false},
    {L"codex", L"Codex", L"CX", L"", false, false, false, false, false, true},
};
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
    if (!settings.enabled_items.balance && !settings.enabled_items.today_spend)
    {
        return {};
    }

    if (const ProviderDefinition* definition = FindProviderDefinition(settings.provider))
    {
        if (definition->supports_remote_balance)
        {
            return definition->id;
        }
    }

    return GetDefaultBalanceProviderDefinition().id;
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
