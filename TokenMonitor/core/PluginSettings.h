#pragma once

#include "ProviderTypes.h"

struct EnabledItems
{
    bool balance = true;
    bool today_spend = true;
    bool month_spend = false;
    bool codex_five_hour = false;
    bool codex_weekly = false;
};

struct CodexQuotaSettings
{
    std::wstring five_hour_text;
    std::wstring weekly_text;
};

inline constexpr const wchar_t* kCodexQuotaModeLocal = L"local";
inline constexpr const wchar_t* kCodexQuotaModeOfficial = L"official";
inline constexpr const wchar_t* kCodexQuotaModeOff = L"off";
inline constexpr int kDefaultCodexOfficialRefreshSeconds = 120;

struct PluginSettings
{
    std::wstring provider = L"deepseek";
    std::wstring api_key_encrypted;
    int refresh_seconds = 30;
    std::wstring currency_preference = L"CNY";
    std::wstring codex_quota_mode = kCodexQuotaModeLocal;
    int codex_official_refresh_seconds = kDefaultCodexOfficialRefreshSeconds;
    EnabledItems enabled_items;
    CodexQuotaSettings codex_quotas;
};

struct LoadedConfiguration
{
    PluginSettings settings;
    PersistedPluginState persisted_state;
};

struct OptionsDialogData
{
    std::wstring provider = L"deepseek";
    std::wstring api_key_plaintext;
    int refresh_seconds = 30;
    std::wstring currency_preference = L"CNY";
    std::wstring codex_quota_mode = kCodexQuotaModeLocal;
    int codex_official_refresh_seconds = kDefaultCodexOfficialRefreshSeconds;
    EnabledItems enabled_items;
    CodexQuotaSettings codex_quotas;
};
