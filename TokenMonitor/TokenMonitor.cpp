#include "pch.h"

#include "TokenMonitor.h"

#include "OptionsDlg.h"
#include "core/ConfigStore.h"
#include "core/ProviderCatalog.h"
#include "util/SecurityUtils.h"

namespace
{
HMODULE g_module_handle = nullptr;

bool PinPluginModuleForProcessLifetime()
{
    HMODULE pinned_module = nullptr;
    return GetModuleHandleExW(
        GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_PIN,
        reinterpret_cast<LPCWSTR>(&g_module_handle),
        &pinned_module) != FALSE;
}
}

CTokenMonitorPlugin::CTokenMonitorPlugin()
    : m_balance_item(kBalanceItemName, kBalanceTrafficMonitorItemId, kBalanceItemLabel, L":1234.56")
    , m_today_spend_item(kTodaySpendItemName, kTodaySpendTrafficMonitorItemId, kTodaySpendItemLabel, L":12.34")
    , m_codex_five_hour_item(kCodexFiveHourItemName, kCodexFiveHourTrafficMonitorItemId, kCodexFiveHourItemLabel, L":100%")
    , m_codex_weekly_item(kCodexWeeklyItemName, kCodexWeeklyTrafficMonitorItemId, kCodexWeeklyItemLabel, L":100%")
    , m_opencode_five_hour_item(kOpenCodeFiveHourItemName, kOpenCodeFiveHourTrafficMonitorItemId, kOpenCodeFiveHourItemLabel, L":100%")
    , m_opencode_weekly_item(kOpenCodeWeeklyItemName, kOpenCodeWeeklyTrafficMonitorItemId, kOpenCodeWeeklyItemLabel, L":100%")
    , m_opencode_monthly_item(kOpenCodeMonthlyItemName, kOpenCodeMonthlyTrafficMonitorItemId, kOpenCodeMonthlyItemLabel, L":100%")
{
}

CTokenMonitorPlugin& CTokenMonitorPlugin::Instance()
{
    // TrafficMonitor has no plugin shutdown callback. Keep the singleton alive for
    // the process lifetime so no worker thread is joined while the loader lock is held.
    static CTokenMonitorPlugin* instance = new CTokenMonitorPlugin();
    return *instance;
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
    case 4:
        return &m_opencode_five_hour_item;
    case 5:
        return &m_opencode_weekly_item;
    case 6:
        return &m_opencode_monthly_item;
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
    RuntimeSnapshot snapshot;
    PluginSettings settings;
    if (m_service.ReadPresentationIfChanged(&m_presentation_revision, &snapshot, &settings))
        ApplyPresentation(BuildPluginPresentation(snapshot, settings));
}

void CTokenMonitorPlugin::ApplyPresentation(const PluginPresentation& presentation)
{
    m_balance_item.SetEnabled(presentation.balance.enabled);
    m_today_spend_item.SetEnabled(presentation.today_spend.enabled);
    m_codex_five_hour_item.SetEnabled(presentation.codex_five_hour.enabled);
    m_codex_weekly_item.SetEnabled(presentation.codex_weekly.enabled);
    m_balance_item.SetValueText(presentation.balance.value);
    m_today_spend_item.SetValueText(presentation.today_spend.value);
    m_codex_five_hour_item.SetValueText(presentation.codex_five_hour.value);
    m_codex_weekly_item.SetValueText(presentation.codex_weekly.value);
    m_opencode_five_hour_item.SetEnabled(presentation.opencode_five_hour.enabled);
    m_opencode_weekly_item.SetEnabled(presentation.opencode_weekly.enabled);
    m_opencode_monthly_item.SetEnabled(presentation.opencode_monthly.enabled);
    m_opencode_five_hour_item.SetValueText(presentation.opencode_five_hour.value);
    m_opencode_weekly_item.SetValueText(presentation.opencode_weekly.value);
    m_opencode_monthly_item.SetValueText(presentation.opencode_monthly.value);
    m_tooltip_info = presentation.tooltip;
}

ITMPlugin::OptionReturn CTokenMonitorPlugin::ShowOptionsDialog(void* hParent)
{
    LoadedConfiguration configuration = m_service.GetConfiguration();
    OptionsDialogData dialog_data;
    struct ClearDraftKeys
    {
        OptionsDialogData& data;
        ~ClearDraftKeys()
        {
            for (auto& draft : data.provider_drafts)
                if (!draft.api_key_plaintext.empty())
                    SecureZeroMemory(draft.api_key_plaintext.data(), draft.api_key_plaintext.size() * sizeof(wchar_t));
        }
    } clear_keys{dialog_data};
    dialog_data.provider_drafts.reserve(GetSupportedProviderDefinitions().size());
    dialog_data.selected_provider = ResolveOptionsProviderId(configuration.settings.selected_provider);

    for (const ProviderDefinition& definition : GetSupportedProviderDefinitions())
    {
        const ProviderSettingsEntry& entry = configuration.settings.EnsureProviderSettingsEntry(definition.id);
        OptionsDialogProviderDraft& draft = dialog_data.EnsureProviderDraft(definition.id);
        draft.refresh_seconds = entry.refresh_seconds;
        draft.currency_preference = entry.currency_preference;
        draft.source_mode = entry.source_mode;
        draft.cli_path = entry.cli_path;
        draft.enabled_item_ids = entry.enabled_item_ids;

        if (definition.requires_api_key)
        {
            draft.original_api_key_encrypted = entry.api_key_encrypted;
            std::wstring decrypt_error;
            if (!DecryptStringForCurrentUser(entry.api_key_encrypted, &draft.api_key_plaintext, &decrypt_error))
            {
                draft.api_key_plaintext.clear();
                draft.api_key_decryption_failed = true;
            }
        }
    }

    if (!ShowPluginOptionsDialog(reinterpret_cast<HWND>(hParent), g_module_handle, &dialog_data, m_service))
    {
        return ITMPlugin::OR_OPTION_UNCHANGED;
    }

    configuration.settings.selected_provider = dialog_data.selected_provider;
    for (const OptionsDialogProviderDraft& draft : dialog_data.provider_drafts)
    {
        auto& entry = configuration.settings.EnsureProviderSettingsEntry(draft.provider_id);
        std::wstring error;
        if (!BuildDraftSettings(draft, &entry, &error))
        {
            MessageBoxW(reinterpret_cast<HWND>(hParent), error.c_str(), L"TokenMonitor", MB_ICONERROR | MB_OK);
            return ITMPlugin::OR_OPTION_UNCHANGED;
        }
    }

    std::wstring save_error;
    if (!m_service.ApplyConfiguration(configuration, &save_error))
    {
        MessageBoxW(reinterpret_cast<HWND>(hParent),
            (L"\u8BBE\u7F6E\u5DF2\u4E34\u65F6\u751F\u6548\uFF0C\u4F46\u672A\u4FDD\u5B58\u5230\u78C1\u76D8\u3002\u91CD\u542F\u540E\u53EF\u80FD\u4E22\u5931\uFF1A\r\n" + save_error).c_str(),
            L"TokenMonitor", MB_ICONWARNING | MB_OK);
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
        return L"\u663e\u793a DeepSeek \u4f59\u989d\u4e0e\u65e5\u6d88\u8017\u3001Codex \u548c OpenCode Go \u5269\u4f59\u989d\u5ea6";
    case TMI_AUTHOR:
        return L"lowvaluetarget";
    case TMI_COPYRIGHT:
        return L"Copyright (C) 2026";
    case TMI_VERSION:
        return L"1.3.0";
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
    m_config_path = (std::filesystem::path(data) / L"TokenMonitor.json").wstring();
    LoadConfigurationFromDisk();
}

void CTokenMonitorPlugin::OnInitialize(ITrafficMonitor* pApp)
{
    m_app = pApp;
    static const bool module_pinned = PinPluginModuleForProcessLifetime();
    if (!module_pinned)
    {
        if (m_app != nullptr)
        {
            m_app->ShowNotifyMessage(L"TokenMonitor \u521D\u59CB\u5316\u5931\u8D25\uFF1A\u65E0\u6CD5\u5B89\u5168\u542F\u52A8\u540E\u53F0\u670D\u52A1\u3002");
        }
        return;
    }
    if (!m_config_load_error.empty() && m_app != nullptr)
    {
        m_app->ShowNotifyMessage((L"TokenMonitor \u914D\u7F6E\u52A0\u8F7D\u5931\u8D25\uFF1A" + m_config_load_error).c_str());
    }
    m_service.Start();
}

void CTokenMonitorPlugin::LoadConfigurationFromDisk()
{
    std::wstring load_error;
    const LoadedConfiguration configuration = LoadConfiguration(m_config_path, &load_error);
    if (!load_error.empty())
    {
        m_config_load_error = load_error;
        if (m_app != nullptr)
        {
            m_app->ShowNotifyMessage((L"TokenMonitor \u914D\u7F6E\u52A0\u8F7D\u5931\u8D25\uFF1A" + load_error).c_str());
        }
        return;
    }
    m_config_load_error.clear();
    m_service.SetConfigPath(m_config_path);
    m_service.ApplyConfiguration(configuration);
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
        DisableThreadLibraryCalls(hInstance);
    }
    else if (reason == DLL_PROCESS_DETACH)
    {
        g_module_handle = nullptr;
    }
    return TRUE;
}
