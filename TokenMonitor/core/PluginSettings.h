#pragma once

#include "ProviderTypes.h"

#include <algorithm>
#include <string>
#include <vector>

inline constexpr const wchar_t* kDeepSeekProviderId = L"deepseek";
inline constexpr const wchar_t* kCodexProviderId = L"codex";
inline constexpr const wchar_t* kOpenCodeProviderId = L"opencode";

inline constexpr const wchar_t* kDeepSeekBalanceItemId = L"DeepSeekBalance";
inline constexpr const wchar_t* kDeepSeekTodaySpendItemId = L"DeepSeekTodaySpend";
inline constexpr const wchar_t* kCodexFiveHourItemId = L"CodexFiveHour";
inline constexpr const wchar_t* kCodexWeeklyItemId = L"CodexWeekly";
inline constexpr const wchar_t* kOpenCodeFiveHourItemId = L"OpenCodeFiveHour";
inline constexpr const wchar_t* kOpenCodeWeeklyItemId = L"OpenCodeWeekly";
inline constexpr const wchar_t* kOpenCodeMonthlyItemId = L"OpenCodeMonthly";

inline constexpr const wchar_t* kCodexSourceModeAuto = L"auto";
inline constexpr const wchar_t* kCodexSourceModeLocal = L"local";
inline constexpr const wchar_t* kCodexSourceModeOff = L"off";
inline constexpr int kDefaultDeepSeekRefreshSeconds = 30;
inline constexpr int kDefaultCodexRefreshSeconds = 120;
inline constexpr int kDefaultOpenCodeRefreshSeconds = 300;

inline bool ContainsItemId(const std::vector<std::wstring>& item_ids, const std::wstring& item_id)
{
    return std::find(item_ids.begin(), item_ids.end(), item_id) != item_ids.end();
}

inline void SetItemIdEnabled(std::vector<std::wstring>* item_ids, const std::wstring& item_id, bool enabled)
{
    if (item_ids == nullptr)
    {
        return;
    }

    const auto existing = std::find(item_ids->begin(), item_ids->end(), item_id);
    if (enabled && existing == item_ids->end())
    {
        item_ids->push_back(item_id);
    }
    else if (!enabled && existing != item_ids->end())
    {
        item_ids->erase(existing);
    }
}

struct ProviderSettingsEntry
{
    std::wstring id = kDeepSeekProviderId;
    int refresh_seconds = kDefaultDeepSeekRefreshSeconds;
    std::vector<std::wstring> enabled_item_ids = {kDeepSeekBalanceItemId, kDeepSeekTodaySpendItemId};
    std::wstring api_key_encrypted;
    std::wstring currency_preference = L"CNY";
    std::wstring source_mode = kCodexSourceModeAuto;
    std::wstring cli_path;

    bool IsItemEnabled(const std::wstring& item_id) const
    {
        return ContainsItemId(enabled_item_ids, item_id);
    }

    void SetItemEnabled(const std::wstring& item_id, bool enabled)
    {
        SetItemIdEnabled(&enabled_item_ids, item_id, enabled);
    }
};

inline ProviderSettingsEntry BuildDefaultProviderSettings(const std::wstring& provider_id)
{
    ProviderSettingsEntry entry;
    entry.id = provider_id;
    if (provider_id == kCodexProviderId)
    {
        entry.refresh_seconds = kDefaultCodexRefreshSeconds;
        entry.enabled_item_ids.clear();
    }
    else if (provider_id == kOpenCodeProviderId)
    {
        entry.refresh_seconds = kDefaultOpenCodeRefreshSeconds;
        entry.enabled_item_ids = {kOpenCodeFiveHourItemId, kOpenCodeWeeklyItemId, kOpenCodeMonthlyItemId};
    }
    return entry;
}

struct PluginSettings
{
    std::wstring selected_provider = kDeepSeekProviderId;
    std::vector<ProviderSettingsEntry> providers;

    const ProviderSettingsEntry* FindProviderSettingsEntry(const std::wstring& provider_id) const
    {
        for (const ProviderSettingsEntry& entry : providers)
        {
            if (entry.id == provider_id)
            {
                return &entry;
            }
        }
        return nullptr;
    }

    ProviderSettingsEntry* FindProviderSettingsEntry(const std::wstring& provider_id)
    {
        for (ProviderSettingsEntry& entry : providers)
        {
            if (entry.id == provider_id)
            {
                return &entry;
            }
        }
        return nullptr;
    }

    ProviderSettingsEntry& EnsureProviderSettingsEntry(const std::wstring& provider_id)
    {
        if (ProviderSettingsEntry* existing = FindProviderSettingsEntry(provider_id))
        {
            return *existing;
        }
        providers.push_back(BuildDefaultProviderSettings(provider_id));
        return providers.back();
    }
};

struct LoadedConfiguration
{
    PluginSettings settings;
    PersistedPluginState persisted_state;
};

struct OptionsDialogProviderDraft
{
    std::wstring provider_id = kDeepSeekProviderId;
    std::wstring api_key_plaintext;
    std::wstring original_api_key_encrypted;
    bool api_key_decryption_failed = false;
    int refresh_seconds = kDefaultDeepSeekRefreshSeconds;
    std::wstring currency_preference = L"CNY";
    std::wstring source_mode = kCodexSourceModeAuto;
    std::wstring cli_path;
    std::vector<std::wstring> enabled_item_ids = {kDeepSeekBalanceItemId, kDeepSeekTodaySpendItemId};

    bool IsItemEnabled(const std::wstring& item_id) const
    {
        return ContainsItemId(enabled_item_ids, item_id);
    }

    void SetItemEnabled(const std::wstring& item_id, bool enabled)
    {
        SetItemIdEnabled(&enabled_item_ids, item_id, enabled);
    }
};

inline bool ShouldPreserveEncryptedApiKey(const OptionsDialogProviderDraft& draft)
{
    return draft.api_key_decryption_failed && draft.api_key_plaintext.empty();
}

struct OptionsDialogData
{
    std::wstring selected_provider = kDeepSeekProviderId;
    std::vector<OptionsDialogProviderDraft> provider_drafts;

    const OptionsDialogProviderDraft* FindProviderDraft(const std::wstring& provider_id) const
    {
        for (const OptionsDialogProviderDraft& draft : provider_drafts)
        {
            if (draft.provider_id == provider_id)
            {
                return &draft;
            }
        }
        return nullptr;
    }

    OptionsDialogProviderDraft* FindProviderDraft(const std::wstring& provider_id)
    {
        for (OptionsDialogProviderDraft& draft : provider_drafts)
        {
            if (draft.provider_id == provider_id)
            {
                return &draft;
            }
        }
        return nullptr;
    }

    OptionsDialogProviderDraft& EnsureProviderDraft(const std::wstring& provider_id)
    {
        if (OptionsDialogProviderDraft* existing = FindProviderDraft(provider_id))
        {
            return *existing;
        }

        OptionsDialogProviderDraft draft;
        draft.provider_id = provider_id;
        if (provider_id == kCodexProviderId)
        {
            draft.refresh_seconds = kDefaultCodexRefreshSeconds;
            draft.enabled_item_ids.clear();
        }
        else if (provider_id == kOpenCodeProviderId)
        {
            draft.refresh_seconds = kDefaultOpenCodeRefreshSeconds;
            draft.enabled_item_ids = {kOpenCodeFiveHourItemId, kOpenCodeWeeklyItemId, kOpenCodeMonthlyItemId};
        }
        provider_drafts.push_back(std::move(draft));
        return provider_drafts.back();
    }

    OptionsDialogProviderDraft& SelectProviderDraft(const std::wstring& provider_id)
    {
        selected_provider = provider_id;
        return EnsureProviderDraft(provider_id);
    }
};
