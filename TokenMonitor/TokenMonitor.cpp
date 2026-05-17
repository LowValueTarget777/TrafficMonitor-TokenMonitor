#include "pch.h"

#include "TokenMonitor.h"

#include "OptionsDlg.h"
#include "core/ConfigStore.h"
#include "core/ProviderCatalog.h"
#include "util/CodexQuotaReader.h"
#include "util/SecurityUtils.h"
#include "util/StringUtils.h"
#include "util/TimeUtils.h"

#include <algorithm>
#include <exception>

namespace
{
HMODULE g_module_handle = nullptr;
constexpr long long kCodexQuotaFreshSeconds = 15 * 60;

std::wstring DisplayQuotaValue(const std::wstring& value)
{
    return value.empty() ? L"--" : value;
}

long long CurrentUnixTimestamp()
{
    return static_cast<long long>(std::chrono::system_clock::to_time_t(std::chrono::system_clock::now()));
}

std::wstring DisplayCodexSourceName(const std::wstring& source_name)
{
    if (source_name == L"official")
    {
        return L"\x5B98\x65B9\x63A5\x53E3";
    }
    if (source_name == L"local-session")
    {
        return L"\x672C\x5730\x4F1A\x8BDD\x65E5\x5FD7";
    }
    if (source_name == L"local-header" || source_name == L"local-websocket")
    {
        return L"\x672C\x5730\x8FD0\x884C\x65E5\x5FD7";
    }
    return source_name.empty() ? L"--" : source_name;
}

bool IsCodexQuotaModeOfficial(const std::wstring& mode)
{
    return mode == kCodexQuotaModeOfficial;
}

bool IsCodexQuotaModeOff(const std::wstring& mode)
{
    return mode == kCodexQuotaModeOff;
}

std::wstring DisplayCodexQuotaMode(const std::wstring& mode)
{
    if (mode == kCodexQuotaModeOfficial)
    {
        return L"\x5B98\x65B9\x63A5\x53E3\x4F18\x5148";
    }
    if (mode == kCodexQuotaModeOff)
    {
        return L"\x5173\x95ED";
    }
    return L"\x4EC5\x672C\x5730\x65E5\x5FD7";
}
}

CTokenMonitorPlugin CTokenMonitorPlugin::m_instance;

CTokenMonitorPlugin::CTokenMonitorPlugin()
    : m_balance_item(L"AI\x4F59\x989D", L"DeepSeekBalance", L"DS", L"\x4F59\x989D:1234.56")
    , m_today_spend_item(L"AI\x65E5", L"DeepSeekTodaySpend", L"DS", L"\x65E5:1234.56")
    , m_codex_five_hour_item(L"CX5h", L"CodexFiveHourQuota", L"CX", L"5h:75%")
    , m_codex_weekly_item(L"CX\x5468", L"CodexWeeklyQuota", L"CX", L"\x5468:75%")
{
}

CTokenMonitorPlugin::~CTokenMonitorPlugin()
{
    m_service.Stop();
    if (m_codex_quota_thread.joinable())
    {
        m_codex_quota_thread.join();
    }
}

CTokenMonitorPlugin& CTokenMonitorPlugin::Instance()
{
    return m_instance;
}

IPluginItem* CTokenMonitorPlugin::GetItem(int index)
{
    switch (index)
    {
    case 0:
        return &m_balance_item;
    case 1:
        return &m_today_spend_item;
    case 2:
        return &m_codex_five_hour_item;
    case 3:
        return &m_codex_weekly_item;
    default:
        return nullptr;
    }
}

const wchar_t* CTokenMonitorPlugin::GetTooltipInfo()
{
    return m_tooltip_info.c_str();
}

void CTokenMonitorPlugin::DataRequired()
{
    const RuntimeSnapshot snapshot = m_service.GetSnapshot();
    const LoadedConfiguration configuration = m_service.GetConfiguration();
    RefreshCodexQuotaIfNeeded(configuration.settings);
    UpdateDisplayFromSnapshot(snapshot, configuration.settings);
}

ITMPlugin::OptionReturn CTokenMonitorPlugin::ShowOptionsDialog(void* hParent)
{
    LoadedConfiguration configuration = m_service.GetConfiguration();

    OptionsDialogData dialog_data;
    dialog_data.provider = configuration.settings.provider;
    dialog_data.refresh_seconds = configuration.settings.refresh_seconds;
    dialog_data.currency_preference = configuration.settings.currency_preference;
    dialog_data.codex_quota_mode = configuration.settings.codex_quota_mode;
    dialog_data.codex_official_refresh_seconds = configuration.settings.codex_official_refresh_seconds;
    dialog_data.enabled_items = configuration.settings.enabled_items;
    dialog_data.codex_quotas = configuration.settings.codex_quotas;

    std::wstring decrypt_error;
    DecryptStringForCurrentUser(configuration.settings.api_key_encrypted, &dialog_data.api_key_plaintext, &decrypt_error);

    if (!ShowPluginOptionsDialog(reinterpret_cast<HWND>(hParent), g_module_handle, &dialog_data))
    {
        return ITMPlugin::OR_OPTION_UNCHANGED;
    }

    configuration.settings.provider = dialog_data.provider;
    configuration.settings.refresh_seconds = dialog_data.refresh_seconds;
    configuration.settings.currency_preference = dialog_data.currency_preference;
    configuration.settings.codex_quota_mode = dialog_data.codex_quota_mode;
    configuration.settings.codex_official_refresh_seconds = dialog_data.codex_official_refresh_seconds;
    configuration.settings.enabled_items = dialog_data.enabled_items;
    configuration.settings.codex_quotas = dialog_data.codex_quotas;

    std::wstring encrypted_api_key;
    std::wstring encryption_error;
    if (!EncryptStringForCurrentUser(dialog_data.api_key_plaintext, &encrypted_api_key, &encryption_error))
    {
        MessageBoxW(reinterpret_cast<HWND>(hParent), (L"\x4FDD\x5B58 API Key \x5931\x8D25\xFF1A\r\n" + encryption_error).c_str(), L"TokenMonitor", MB_ICONERROR | MB_OK);
        return ITMPlugin::OR_OPTION_UNCHANGED;
    }

    configuration.settings.api_key_encrypted = encrypted_api_key;
    m_service.ApplyConfiguration(configuration);
    m_service.RequestImmediateRefresh();
    {
        std::lock_guard<std::mutex> lock(m_codex_quota_mutex);
        m_last_codex_quota_refresh = {};
    }
    return ITMPlugin::OR_OPTION_CHANGED;
}

const wchar_t* CTokenMonitorPlugin::GetInfo(PluginInfoIndex index)
{
    switch (index)
    {
    case TMI_NAME:
        return L"TokenMonitor";
    case TMI_DESCRIPTION:
        return L"\x5728 TrafficMonitor \x4E2D\x663E\x793A API \x4F59\x989D\x3001\x65E5\x6D88\x8017\x548C Codex \x989D\x5EA6";
    case TMI_AUTHOR:
        return L"lowvaluetarget";
    case TMI_COPYRIGHT:
        return L"Copyright (C) 2026";
    case TMI_VERSION:
        return L"1.0.0";
    case TMI_URL:
        return L"";
    default:
        return L"";
    }
}

void CTokenMonitorPlugin::OnExtenedInfo(ExtendedInfoIndex index, const wchar_t* data)
{
    if (index != EI_CONFIG_DIR || data == nullptr)
    {
        return;
    }

    const std::filesystem::path config_directory(data);
    m_config_path = (config_directory / L"TokenMonitor.json").wstring();
    LoadConfigurationFromDisk();
}

void CTokenMonitorPlugin::OnInitialize(ITrafficMonitor* pApp)
{
    m_app = pApp;
    m_service.Start();
    if (!m_config_path.empty())
    {
        m_service.RequestImmediateRefresh();
    }
}

void CTokenMonitorPlugin::LoadConfigurationFromDisk()
{
    std::wstring load_error;
    const LoadedConfiguration configuration = LoadConfiguration(m_config_path, &load_error);
    m_service.SetConfigPath(m_config_path);
    m_service.ApplyConfiguration(configuration);

    if (!load_error.empty() && m_app != nullptr)
    {
        m_app->ShowNotifyMessage((L"TokenMonitor \x914D\x7F6E\x52A0\x8F7D\x5931\x8D25\xFF1A" + load_error).c_str());
    }
}

void CTokenMonitorPlugin::RefreshCodexQuotaIfNeeded(const PluginSettings& settings)
{
    if (!settings.enabled_items.codex_five_hour && !settings.enabled_items.codex_weekly)
    {
        return;
    }

    if (IsCodexQuotaModeOff(settings.codex_quota_mode))
    {
        std::lock_guard<std::mutex> lock(m_codex_quota_mutex);
        m_codex_quota_snapshot = CodexQuotaSnapshot{};
        m_codex_quota_last_request_failed = false;
        m_codex_quota_error.clear();
        return;
    }

    if (m_codex_quota_thread.joinable())
    {
        bool refresh_in_progress = false;
        {
            std::lock_guard<std::mutex> lock(m_codex_quota_mutex);
            refresh_in_progress = m_codex_quota_refresh_in_progress;
        }
        if (refresh_in_progress)
        {
            return;
        }
        m_codex_quota_thread.join();
    }

    const auto now = std::chrono::steady_clock::now();
    {
        std::lock_guard<std::mutex> lock(m_codex_quota_mutex);
        const int requested_refresh_seconds = IsCodexQuotaModeOfficial(settings.codex_quota_mode)
            ? settings.codex_official_refresh_seconds
            : settings.refresh_seconds;
        const int refresh_seconds = IsCodexQuotaModeOfficial(settings.codex_quota_mode)
            ? std::clamp(requested_refresh_seconds, 60, 3600)
            : std::clamp(requested_refresh_seconds, 15, 3600);
        if (m_last_codex_quota_refresh.time_since_epoch().count() != 0 &&
            (now - m_last_codex_quota_refresh) < std::chrono::seconds(refresh_seconds))
        {
            return;
        }

        m_last_codex_quota_refresh = now;
        m_codex_quota_refresh_in_progress = true;
    }

    const std::wstring codex_quota_mode = settings.codex_quota_mode;
    m_codex_quota_thread = std::thread([this, codex_quota_mode]() {
        CodexQuotaSnapshot snapshot;
        std::wstring error_message;
        bool success = false;
        try
        {
            const std::wstring database_path = DefaultCodexLogDatabasePath();
            success = IsCodexQuotaModeOfficial(codex_quota_mode)
                ? TryReadLatestCodexQuotaSnapshot(database_path, &snapshot, &error_message)
                : TryReadLocalCodexQuotaSnapshot(database_path, &snapshot, &error_message);
        }
        catch (const std::exception& exception)
        {
            error_message = L"Codex quota refresh crashed: " + Utf8ToWide(exception.what());
        }
        catch (...)
        {
            error_message = L"Codex quota refresh crashed with an unknown error.";
        }

        std::lock_guard<std::mutex> lock(m_codex_quota_mutex);
        if (success)
        {
            m_codex_quota_snapshot = NormalizeCodexQuotaSnapshotForTime(snapshot, CurrentUnixTimestamp());
            m_codex_quota_last_request_failed = false;
            m_codex_quota_error.clear();
        }
        else
        {
            m_codex_quota_last_request_failed = true;
            if (!error_message.empty())
            {
                m_codex_quota_error = error_message;
            }
        }
        m_codex_quota_refresh_in_progress = false;
    });
}

std::wstring CTokenMonitorPlugin::BuildCodexFiveHourText(const PluginSettings& settings) const
{
    CodexQuotaSnapshot snapshot;
    {
        std::lock_guard<std::mutex> lock(m_codex_quota_mutex);
        snapshot = m_codex_quota_snapshot;
    }

    if (!IsCodexQuotaModeOff(settings.codex_quota_mode) &&
        IsCodexQuotaSnapshotFresh(snapshot, CurrentUnixTimestamp(), kCodexQuotaFreshSeconds) &&
        snapshot.five_hour.remaining_percent >= 0)
    {
        return L"5:" + std::to_wstring(snapshot.five_hour.remaining_percent) + L"%";
    }

    return L"5:--";
}

std::wstring CTokenMonitorPlugin::BuildCodexWeeklyText(const PluginSettings& settings) const
{
    CodexQuotaSnapshot snapshot;
    {
        std::lock_guard<std::mutex> lock(m_codex_quota_mutex);
        snapshot = m_codex_quota_snapshot;
    }

    if (!IsCodexQuotaModeOff(settings.codex_quota_mode) &&
        IsCodexQuotaSnapshotFresh(snapshot, CurrentUnixTimestamp(), kCodexQuotaFreshSeconds) &&
        snapshot.weekly.remaining_percent >= 0)
    {
        return L"\x5468:" + std::to_wstring(snapshot.weekly.remaining_percent) + L"%";
    }

    return L"\x5468:--";
}

bool CTokenMonitorPlugin::HasFreshCodexQuotaSnapshot() const
{
    std::lock_guard<std::mutex> lock(m_codex_quota_mutex);
    return IsCodexQuotaSnapshotFresh(m_codex_quota_snapshot, CurrentUnixTimestamp(), kCodexQuotaFreshSeconds);
}

bool CTokenMonitorPlugin::IsCodexQuotaSnapshotStale() const
{
    std::lock_guard<std::mutex> lock(m_codex_quota_mutex);
    if (!m_codex_quota_snapshot.has_data || m_codex_quota_snapshot.source_timestamp_unix <= 0)
    {
        return false;
    }

    return !IsCodexQuotaSnapshotFresh(m_codex_quota_snapshot, CurrentUnixTimestamp(), kCodexQuotaFreshSeconds);
}

void CTokenMonitorPlugin::UpdateDisplayFromSnapshot(const RuntimeSnapshot& snapshot, const PluginSettings& settings)
{
    const std::wstring balance_provider_id = ResolveBalanceProviderId(settings);
    const ProviderDefinition* balance_provider = balance_provider_id.empty() ? nullptr : FindProviderDefinition(balance_provider_id);
    const std::wstring provider_prefix = balance_provider == nullptr ? L"AI" : balance_provider->taskbar_prefix;
    const bool show_balance_items = balance_provider != nullptr;
    const bool show_codex_items = settings.enabled_items.codex_five_hour || settings.enabled_items.codex_weekly;

    m_balance_item.SetLabelText(provider_prefix);
    m_today_spend_item.SetLabelText(provider_prefix);
    m_balance_item.SetEnabled(show_balance_items && settings.enabled_items.balance);
    m_today_spend_item.SetEnabled(show_balance_items && settings.enabled_items.today_spend);
    m_codex_five_hour_item.SetEnabled(show_codex_items && settings.enabled_items.codex_five_hour);
    m_codex_weekly_item.SetEnabled(show_codex_items && settings.enabled_items.codex_weekly);
    m_codex_five_hour_item.SetValueText(BuildCodexFiveHourText(settings));
    m_codex_weekly_item.SetValueText(BuildCodexWeeklyText(settings));

    if (!show_balance_items)
    {
        m_balance_item.SetValueText(L"\x4F59\x989D:--");
        m_today_spend_item.SetValueText(L"\x65E5:--");
        m_tooltip_info = BuildTooltip(snapshot, settings);
        return;
    }

    if (!snapshot.has_success)
    {
        m_balance_item.SetValueText(L"\x4F59\x989D:--");
        m_today_spend_item.SetValueText(L"\x65E5:--");
        m_tooltip_info = BuildTooltip(snapshot, settings);
        return;
    }

    m_balance_item.SetValueText(L"\x4F59\x989D:" + FormatAmount(snapshot.balance.total_balance));
    m_today_spend_item.SetValueText(L"\x65E5:" + FormatAmount(snapshot.daily_spend.today_spend));
    m_tooltip_info = BuildTooltip(snapshot, settings);
}

std::wstring CTokenMonitorPlugin::BuildTooltip(const RuntimeSnapshot& snapshot, const PluginSettings& settings) const
{
    const std::wstring balance_provider_id = ResolveBalanceProviderId(settings);
    const ProviderDefinition* balance_provider = balance_provider_id.empty() ? nullptr : FindProviderDefinition(balance_provider_id);
    const std::wstring provider_name = balance_provider == nullptr ? L"AI" : balance_provider->display_name;
    const bool show_balance_items = balance_provider != nullptr;
    const bool show_codex_items = settings.enabled_items.codex_five_hour || settings.enabled_items.codex_weekly;
    CodexQuotaSnapshot codex_snapshot;
    bool codex_last_request_failed = false;
    std::wstring codex_error;
    {
        std::lock_guard<std::mutex> lock(m_codex_quota_mutex);
        codex_snapshot = m_codex_quota_snapshot;
        codex_last_request_failed = m_codex_quota_last_request_failed;
        codex_error = m_codex_quota_error;
    }
    const bool codex_snapshot_is_fresh = IsCodexQuotaSnapshotFresh(codex_snapshot, CurrentUnixTimestamp(), kCodexQuotaFreshSeconds);

    std::wostringstream tooltip;
    tooltip << L"TokenMonitor";

    if (show_balance_items && !snapshot.has_success)
    {
        tooltip << L"\r\n" << provider_name;
        tooltip << L"\r\n\x5C1A\x672A\x83B7\x53D6\x5230\x4F59\x989D\x6570\x636E";
        if (!snapshot.last_error.empty())
        {
            tooltip << L"\r\n\x9519\x8BEF\xFF1A" << snapshot.last_error;
        }
    }
    else if (show_balance_items)
    {
        tooltip << L"\r\n" << provider_name;
        tooltip << L"\r\n\x603B\x4F59\x989D\xFF1A" << FormatCurrency(snapshot.balance.currency, snapshot.balance.total_balance);
        tooltip << L"\r\n\x8D60\x91D1\x4F59\x989D\xFF1A" << FormatCurrency(snapshot.balance.currency, snapshot.balance.granted_balance);
        tooltip << L"\r\n\x5145\x503C\x4F59\x989D\xFF1A" << FormatCurrency(snapshot.balance.currency, snapshot.balance.topped_up_balance);
        tooltip << L"\r\n\x4ECA\x65E5\x6D88\x8017\xFF1A" << FormatCurrency(snapshot.balance.currency, snapshot.daily_spend.today_spend);
        tooltip << L"\r\n\x6700\x540E\x5237\x65B0\xFF1A" << snapshot.last_success_at;
        tooltip << L"\r\n\x72B6\x6001\xFF1A" << (snapshot.balance.is_available ? L"\x53EF\x7528" : L"\x4F59\x989D\x4E0D\x8DB3");

        if (snapshot.balance_increase_detected)
        {
            tooltip << L"\r\n\x63D0\x793A\xFF1A\x68C0\x6D4B\x5230\x4F59\x989D\x589E\x52A0\xFF0C\x65E5/\x6708\x6D88\x8017\x5DF2\x6309\x65B0\x57FA\x7EBF\x91CD\x7F6E";
        }

        if (snapshot.last_request_failed && !snapshot.last_error.empty())
        {
            tooltip << L"\r\n\x8B66\x544A\xFF1A\x6700\x8FD1\x4E00\x6B21\x5237\x65B0\x5931\x8D25\xFF0C\x5F53\x524D\x663E\x793A\x7684\x662F\x4E0A\x6B21\x6210\x529F\x5FEB\x7167";
            tooltip << L"\r\n\x9519\x8BEF\xFF1A" << snapshot.last_error;
        }
    }

    if (show_codex_items)
    {
        tooltip << L"\r\nCodex";
        tooltip << L"\r\n\x8BFB\x53D6\x6A21\x5F0F\xFF1A" << DisplayCodexQuotaMode(settings.codex_quota_mode);
        if (codex_snapshot.has_data)
        {
            tooltip << L"\r\n\x6765\x6E90\xFF1A" << DisplayCodexSourceName(codex_snapshot.source_name);
            tooltip << L"\r\n\x5957\x9910\xFF1A" << (codex_snapshot.plan_type.empty() ? L"unknown" : codex_snapshot.plan_type);
            if (codex_snapshot.five_hour.remaining_percent >= 0)
            {
                tooltip << L"\r\n5 \x5C0F\x65F6\x5269\x4F59\xFF1A" << codex_snapshot.five_hour.remaining_percent << L"%";
                tooltip << L"\uFF08\x5DF2\x7528 " << codex_snapshot.five_hour.used_percent << L"%\uFF09";
                const std::wstring reset_at = FormatLocalTimestampFromUnix(codex_snapshot.five_hour.reset_at_unix);
                if (!reset_at.empty())
                {
                    tooltip << L"\r\n5 \x5C0F\x65F6\x91CD\x7F6E\xFF1A" << reset_at;
                }
            }
            if (codex_snapshot.weekly.remaining_percent >= 0)
            {
                tooltip << L"\r\n\x5468\x5269\x4F59\xFF1A" << codex_snapshot.weekly.remaining_percent << L"%";
                tooltip << L"\uFF08\x5DF2\x7528 " << codex_snapshot.weekly.used_percent << L"%\uFF09";
                const std::wstring reset_at = FormatLocalTimestampFromUnix(codex_snapshot.weekly.reset_at_unix);
                if (!reset_at.empty())
                {
                    tooltip << L"\r\n\x5468\x91CD\x7F6E\xFF1A" << reset_at;
                }
            }
            if (!codex_snapshot.source_timestamp.empty())
            {
                tooltip << L"\r\nCodex \x6765\x6E90\x66F4\x65B0\xFF1A" << codex_snapshot.source_timestamp;
            }
            if (!codex_snapshot_is_fresh)
            {
                tooltip << L"\r\n\x63D0\x793A\xFF1A"
                        << L"Codex \x989D\x5EA6\x5FEB\x7167\x5DF2\x8D85\x8FC7 15 \x5206\x949F\x672A\x66F4\x65B0\xFF0C\x4EFB\x52A1\x680F\x5DF2\x663E\x793A --";
            }
        }
        else
        {
            tooltip << L"\r\n5 \x5C0F\x65F6\x989D\x5EA6\xFF1A--";
            tooltip << L"\r\n\x5468\x989D\x5EA6\xFF1A--";
        }
        if (codex_last_request_failed && !codex_error.empty())
        {
            tooltip << L"\r\nCodex \x989D\x5EA6\x5237\x65B0\x5931\x8D25\xFF1A" << codex_error;
        }
    }
    return tooltip.str();
}

ITMPlugin* TMPluginGetInstance()
{
    return &CTokenMonitorPlugin::Instance();
}

extern "C" BOOL WINAPI DllMain(HINSTANCE hInstance, DWORD reason, LPVOID reserved)
{
    (void)reserved;

    if (reason == DLL_PROCESS_ATTACH)
    {
        g_module_handle = hInstance;
    }
    else if (reason == DLL_PROCESS_DETACH)
    {
        g_module_handle = nullptr;
    }

    return TRUE;
}
