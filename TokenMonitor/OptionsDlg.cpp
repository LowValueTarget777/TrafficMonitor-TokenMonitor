#include "pch.h"

#include "OptionsDlg.h"
#include "core/ProviderCatalog.h"

#include <algorithm>
#include <string>

namespace
{
std::wstring GetDialogItemText(HWND dialog_handle, int control_id)
{
    const HWND control_handle = GetDlgItem(dialog_handle, control_id);
    if (control_handle == nullptr)
    {
        return {};
    }

    const int text_length = GetWindowTextLengthW(control_handle);
    if (text_length <= 0)
    {
        return {};
    }

    std::wstring value(static_cast<size_t>(text_length), L'\0');
    GetWindowTextW(control_handle, value.data(), text_length + 1);
    return value;
}

void SetRefreshSeconds(HWND dialog_handle, int refresh_seconds)
{
    wchar_t buffer[32]{};
    _snwprintf_s(buffer, _countof(buffer), _TRUNCATE, L"%d", refresh_seconds);
    SetDlgItemTextW(dialog_handle, IDC_EDIT_REFRESH_SECONDS, buffer);
}

void SetCodexOfficialRefreshSeconds(HWND dialog_handle, int refresh_seconds)
{
    wchar_t buffer[32]{};
    _snwprintf_s(buffer, _countof(buffer), _TRUNCATE, L"%d", refresh_seconds);
    SetDlgItemTextW(dialog_handle, IDC_EDIT_CODEX_OFFICIAL_REFRESH, buffer);
}

void SetControlVisible(HWND dialog_handle, int control_id, bool visible)
{
    const HWND control_handle = GetDlgItem(dialog_handle, control_id);
    if (control_handle != nullptr)
    {
        ShowWindow(control_handle, visible ? SW_SHOW : SW_HIDE);
    }
}

std::wstring GetCodexQuotaModeByIndex(LRESULT selected_index)
{
    if (selected_index == 1)
    {
        return kCodexQuotaModeOfficial;
    }
    if (selected_index == 2)
    {
        return kCodexQuotaModeOff;
    }
    return kCodexQuotaModeLocal;
}

int GetCodexQuotaModeIndex(const std::wstring& mode)
{
    if (mode == kCodexQuotaModeOfficial)
    {
        return 1;
    }
    if (mode == kCodexQuotaModeOff)
    {
        return 2;
    }
    return 0;
}

const ProviderDefinition* GetSelectedProvider(HWND dialog_handle)
{
    const HWND provider_combo = GetDlgItem(dialog_handle, IDC_COMBO_PROVIDER);
    if (provider_combo == nullptr)
    {
        return &GetDefaultProviderDefinition();
    }

    const auto& providers = GetSupportedProviderDefinitions();
    const LRESULT selected_index = SendMessageW(provider_combo, CB_GETCURSEL, 0, 0);
    if (selected_index < 0 || static_cast<size_t>(selected_index) >= providers.size())
    {
        return &GetDefaultProviderDefinition();
    }

    return &providers[static_cast<size_t>(selected_index)];
}

void UpdateProviderDependentLabels(HWND dialog_handle)
{
    const ProviderDefinition* provider = GetSelectedProvider(dialog_handle);
    if (provider == nullptr)
    {
        return;
    }

    SetDlgItemTextW(dialog_handle, IDC_STATIC_API_KEY, provider->api_key_label.c_str());
}

void UpdateProviderSections(HWND dialog_handle)
{
    const ProviderDefinition* provider = GetSelectedProvider(dialog_handle);
    const ProviderDialogSections sections = GetProviderDialogSections(provider == nullptr ? L"" : provider->id);

    SetControlVisible(dialog_handle, IDC_STATIC_API_KEY, sections.show_api_key);
    SetControlVisible(dialog_handle, IDC_EDIT_API_KEY, sections.show_api_key);
    SetControlVisible(dialog_handle, IDC_STATIC_CURRENCY, sections.show_currency);
    SetControlVisible(dialog_handle, IDC_COMBO_CURRENCY, sections.show_currency);
    SetControlVisible(dialog_handle, IDC_STATIC_REFRESH_SECONDS, sections.show_refresh_seconds);
    SetControlVisible(dialog_handle, IDC_EDIT_REFRESH_SECONDS, sections.show_refresh_seconds);
    SetControlVisible(dialog_handle, IDC_CHECK_BALANCE, sections.show_balance_items);
    SetControlVisible(dialog_handle, IDC_CHECK_TODAY_SPEND, sections.show_balance_items);
    SetControlVisible(dialog_handle, IDC_STATIC_CODEX_QUOTA_MODE, sections.show_codex_quota_items);
    SetControlVisible(dialog_handle, IDC_COMBO_CODEX_QUOTA_MODE, sections.show_codex_quota_items);
    SetControlVisible(dialog_handle, IDC_STATIC_CODEX_OFFICIAL_REFRESH, sections.show_codex_quota_items);
    SetControlVisible(dialog_handle, IDC_EDIT_CODEX_OFFICIAL_REFRESH, sections.show_codex_quota_items);
    SetControlVisible(dialog_handle, IDC_STATIC_CODEX_FIVE_HOUR, false);
    SetControlVisible(dialog_handle, IDC_EDIT_CODEX_FIVE_HOUR, false);
    SetControlVisible(dialog_handle, IDC_STATIC_CODEX_WEEKLY, false);
    SetControlVisible(dialog_handle, IDC_EDIT_CODEX_WEEKLY, false);
    SetControlVisible(dialog_handle, IDC_CHECK_CODEX_FIVE_HOUR, sections.show_codex_quota_items);
    SetControlVisible(dialog_handle, IDC_CHECK_CODEX_WEEKLY, sections.show_codex_quota_items);
}

void InitializeDialogControls(HWND dialog_handle, const OptionsDialogData& data)
{
    SetWindowTextW(dialog_handle, L"TokenMonitor \x8BBE\x7F6E");
    SetDlgItemTextW(dialog_handle, IDC_STATIC_PROVIDER, L"AI \x63D0\x4F9B\x5546");
    SetDlgItemTextW(dialog_handle, IDC_STATIC_REFRESH_SECONDS, L"\x5237\x65B0\x95F4\x9694\xFF08\x79D2\xFF09");
    SetDlgItemTextW(dialog_handle, IDC_STATIC_CURRENCY, L"\x8D27\x5E01\x663E\x793A");
    SetDlgItemTextW(dialog_handle, IDC_CHECK_BALANCE, L"\x542F\x7528 AI\x4F59\x989D");
    SetDlgItemTextW(dialog_handle, IDC_CHECK_TODAY_SPEND, L"\x542F\x7528 AI\x65E5");
    SetDlgItemTextW(dialog_handle, IDC_STATIC_CODEX_QUOTA_MODE, L"Codex \x8BFB\x53D6\x6A21\x5F0F");
    SetDlgItemTextW(dialog_handle, IDC_STATIC_CODEX_OFFICIAL_REFRESH, L"\x5B98\x65B9\x63A5\x53E3\x95F4\x9694\xFF08\x79D2\xFF09");
    SetDlgItemTextW(dialog_handle, IDC_STATIC_CODEX_FIVE_HOUR, L"Codex 5 \x5C0F\x65F6\x540E\x5907\x503C");
    SetDlgItemTextW(dialog_handle, IDC_STATIC_CODEX_WEEKLY, L"Codex \x5468\x540E\x5907\x503C");
    SetDlgItemTextW(dialog_handle, IDC_CHECK_CODEX_FIVE_HOUR, L"\x542F\x7528 CX5");
    SetDlgItemTextW(dialog_handle, IDC_CHECK_CODEX_WEEKLY, L"\x542F\x7528 CX\x5468");
    SetDlgItemTextW(dialog_handle, IDOK, L"\x786E\x5B9A");
    SetDlgItemTextW(dialog_handle, IDCANCEL, L"\x53D6\x6D88");

    SetDlgItemTextW(dialog_handle, IDC_EDIT_API_KEY, data.api_key_plaintext.c_str());
    SetRefreshSeconds(dialog_handle, data.refresh_seconds);
    SetCodexOfficialRefreshSeconds(dialog_handle, data.codex_official_refresh_seconds);
    SetDlgItemTextW(dialog_handle, IDC_EDIT_CODEX_FIVE_HOUR, data.codex_quotas.five_hour_text.c_str());
    SetDlgItemTextW(dialog_handle, IDC_EDIT_CODEX_WEEKLY, data.codex_quotas.weekly_text.c_str());

    const HWND provider_combo = GetDlgItem(dialog_handle, IDC_COMBO_PROVIDER);
    if (provider_combo != nullptr)
    {
        SendMessageW(provider_combo, CB_RESETCONTENT, 0, 0);
        const auto& providers = GetSupportedProviderDefinitions();
        int selected_index = 0;
        const std::wstring normalized_provider_id = NormalizeProviderId(data.provider);
        for (size_t index = 0; index < providers.size(); ++index)
        {
            SendMessageW(provider_combo, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(providers[index].display_name.c_str()));
            if (_wcsicmp(providers[index].id.c_str(), normalized_provider_id.c_str()) == 0)
            {
                selected_index = static_cast<int>(index);
            }
        }
        SendMessageW(provider_combo, CB_SETCURSEL, static_cast<WPARAM>(selected_index), 0);
    }

    const HWND currency_combo = GetDlgItem(dialog_handle, IDC_COMBO_CURRENCY);
    if (currency_combo != nullptr)
    {
        SendMessageW(currency_combo, CB_RESETCONTENT, 0, 0);
        SendMessageW(currency_combo, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(L"CNY"));
        SendMessageW(currency_combo, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(L"USD"));
        const LRESULT selected_index = _wcsicmp(data.currency_preference.c_str(), L"USD") == 0 ? 1 : 0;
        SendMessageW(currency_combo, CB_SETCURSEL, static_cast<WPARAM>(selected_index), 0);
    }

    CheckDlgButton(dialog_handle, IDC_CHECK_BALANCE, data.enabled_items.balance ? BST_CHECKED : BST_UNCHECKED);
    CheckDlgButton(dialog_handle, IDC_CHECK_TODAY_SPEND, data.enabled_items.today_spend ? BST_CHECKED : BST_UNCHECKED);
    CheckDlgButton(dialog_handle, IDC_CHECK_CODEX_FIVE_HOUR, data.enabled_items.codex_five_hour ? BST_CHECKED : BST_UNCHECKED);
    CheckDlgButton(dialog_handle, IDC_CHECK_CODEX_WEEKLY, data.enabled_items.codex_weekly ? BST_CHECKED : BST_UNCHECKED);

    const HWND codex_mode_combo = GetDlgItem(dialog_handle, IDC_COMBO_CODEX_QUOTA_MODE);
    if (codex_mode_combo != nullptr)
    {
        SendMessageW(codex_mode_combo, CB_RESETCONTENT, 0, 0);
        SendMessageW(codex_mode_combo, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(L"\x4EC5\x672C\x5730\x65E5\x5FD7\xFF08\x5B89\x5168\x9ED8\x8BA4\xFF09"));
        SendMessageW(codex_mode_combo, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(L"\x5B98\x65B9\x63A5\x53E3\x4F18\x5148\xFF08\x6700\x51C6\xFF09"));
        SendMessageW(codex_mode_combo, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(L"\x5173\x95ED"));
        SendMessageW(codex_mode_combo, CB_SETCURSEL, static_cast<WPARAM>(GetCodexQuotaModeIndex(data.codex_quota_mode)), 0);
    }

    UpdateProviderDependentLabels(dialog_handle);
    UpdateProviderSections(dialog_handle);
}

void SaveDialogControls(HWND dialog_handle, OptionsDialogData* data)
{
    if (data == nullptr)
    {
        return;
    }

    const ProviderDefinition* provider = GetSelectedProvider(dialog_handle);
    data->provider = provider == nullptr ? GetDefaultProviderDefinition().id : provider->id;
    data->api_key_plaintext = GetDialogItemText(dialog_handle, IDC_EDIT_API_KEY);

    const std::wstring refresh_text = GetDialogItemText(dialog_handle, IDC_EDIT_REFRESH_SECONDS);
    int refresh_seconds = _wtoi(refresh_text.c_str());
    if (refresh_seconds < 5)
    {
        refresh_seconds = 30;
    }
    data->refresh_seconds = std::clamp(refresh_seconds, 5, 3600);

    const std::wstring official_refresh_text = GetDialogItemText(dialog_handle, IDC_EDIT_CODEX_OFFICIAL_REFRESH);
    int official_refresh_seconds = _wtoi(official_refresh_text.c_str());
    if (official_refresh_seconds < 60)
    {
        official_refresh_seconds = kDefaultCodexOfficialRefreshSeconds;
    }
    data->codex_official_refresh_seconds = std::clamp(official_refresh_seconds, 60, 3600);

    const HWND currency_combo = GetDlgItem(dialog_handle, IDC_COMBO_CURRENCY);
    if (currency_combo != nullptr)
    {
        const LRESULT selected_index = SendMessageW(currency_combo, CB_GETCURSEL, 0, 0);
        data->currency_preference = selected_index == 1 ? L"USD" : L"CNY";
    }

    const HWND codex_mode_combo = GetDlgItem(dialog_handle, IDC_COMBO_CODEX_QUOTA_MODE);
    if (codex_mode_combo != nullptr)
    {
        data->codex_quota_mode = GetCodexQuotaModeByIndex(SendMessageW(codex_mode_combo, CB_GETCURSEL, 0, 0));
    }

    data->codex_quotas.five_hour_text = GetDialogItemText(dialog_handle, IDC_EDIT_CODEX_FIVE_HOUR);
    data->codex_quotas.weekly_text = GetDialogItemText(dialog_handle, IDC_EDIT_CODEX_WEEKLY);
    data->enabled_items.balance = IsDlgButtonChecked(dialog_handle, IDC_CHECK_BALANCE) == BST_CHECKED;
    data->enabled_items.today_spend = IsDlgButtonChecked(dialog_handle, IDC_CHECK_TODAY_SPEND) == BST_CHECKED;
    data->enabled_items.month_spend = false;
    data->enabled_items.codex_five_hour = IsDlgButtonChecked(dialog_handle, IDC_CHECK_CODEX_FIVE_HOUR) == BST_CHECKED;
    data->enabled_items.codex_weekly = IsDlgButtonChecked(dialog_handle, IDC_CHECK_CODEX_WEEKLY) == BST_CHECKED;
}

INT_PTR CALLBACK OptionsDialogProc(HWND dialog_handle, UINT message, WPARAM w_param, LPARAM l_param)
{
    switch (message)
    {
    case WM_INITDIALOG:
    {
        auto* data = reinterpret_cast<OptionsDialogData*>(l_param);
        SetWindowLongPtrW(dialog_handle, DWLP_USER, l_param);
        if (data != nullptr)
        {
            InitializeDialogControls(dialog_handle, *data);
        }
        return TRUE;
    }
    case WM_COMMAND:
        switch (LOWORD(w_param))
        {
        case IDOK:
        {
            auto* data = reinterpret_cast<OptionsDialogData*>(GetWindowLongPtrW(dialog_handle, DWLP_USER));
            SaveDialogControls(dialog_handle, data);
            EndDialog(dialog_handle, IDOK);
            return TRUE;
        }
        case IDCANCEL:
            EndDialog(dialog_handle, IDCANCEL);
            return TRUE;
        case IDC_COMBO_PROVIDER:
            if (HIWORD(w_param) == CBN_SELCHANGE)
            {
                UpdateProviderDependentLabels(dialog_handle);
                UpdateProviderSections(dialog_handle);
            }
            return TRUE;
        default:
            break;
        }
        break;
    default:
        break;
    }

    return FALSE;
}
}

bool ShowPluginOptionsDialog(HWND parent_window, HINSTANCE instance_handle, OptionsDialogData* data)
{
    if (data == nullptr || instance_handle == nullptr)
    {
        return false;
    }

    return DialogBoxParamW(
        instance_handle,
        MAKEINTRESOURCEW(IDD_OPTIONS_DIALOG),
        parent_window,
        OptionsDialogProc,
        reinterpret_cast<LPARAM>(data)) == IDOK;
}
