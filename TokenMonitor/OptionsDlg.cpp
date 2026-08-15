#include "pch.h"

#include "OptionsDlg.h"
#include "ProviderDialogLayout.h"
#include "core/ProviderCatalog.h"

#include <algorithm>
#include <array>

namespace
{
constexpr int kDialogClientWidthDlu = 252;
constexpr int kSectionWidthDlu = 232;
constexpr int kMarginXDlu = 10;
constexpr int kRightColumnXDlu = 131;
constexpr int kHalfWidthDlu = 111;
constexpr int kProviderLabelYDlu = 10;
constexpr int kProviderComboYDlu = 22;
constexpr int kProviderComboHeightDlu = 80;
constexpr int kConnectionSectionYDlu = 50;
constexpr int kSectionLabelHeightDlu = 8;
constexpr int kFieldBlockOffsetYDlu = 14;
constexpr int kFieldRowStepDlu = 34;
constexpr int kFieldControlOffsetYDlu = 12;
constexpr int kVisibleControlHeightDlu = 14;
constexpr int kDisplaySectionGapYDlu = 12;
constexpr int kDisplayRowOffsetYDlu = 14;
constexpr int kDisplayRowStepDlu = 18;
constexpr int kButtonGapYDlu = 8;
constexpr int kButtonWidthDlu = 50;
constexpr int kButtonHeightDlu = 14;
constexpr int kOkButtonXDlu = 138;
constexpr int kCancelButtonXDlu = 192;
constexpr int kDialogBottomMarginDlu = 10;

struct ConnectionBinding
{
    ProviderConnectionField field;
    int label_id;
    int input_id;
    int input_height_dlu;
};

struct DisplayBinding
{
    ProviderDisplayItem item;
    int control_id;
};

struct DialogState
{
    OptionsDialogData* data = nullptr;
    std::wstring active_provider = kDeepSeekProviderId;
};

constexpr std::array<ConnectionBinding, 5> kConnectionBindings = {{
    {ProviderConnectionField::ApiKey, IDC_STATIC_API_KEY, IDC_EDIT_API_KEY, 14},
    {ProviderConnectionField::RefreshSeconds, IDC_STATIC_REFRESH_SECONDS, IDC_EDIT_REFRESH_SECONDS, 14},
    {ProviderConnectionField::CurrencyPreference, IDC_STATIC_CURRENCY, IDC_COMBO_CURRENCY, 80},
    {ProviderConnectionField::CodexSourceMode, IDC_STATIC_CODEX_SOURCE_MODE, IDC_COMBO_CODEX_SOURCE_MODE, 80},
    {ProviderConnectionField::CodexRefreshSeconds, IDC_STATIC_CODEX_REFRESH_SECONDS, IDC_EDIT_CODEX_REFRESH_SECONDS, 14},
}};

constexpr std::array<DisplayBinding, 7> kDisplayBindings = {{
    {ProviderDisplayItem::Balance, IDC_CHECK_BALANCE},
    {ProviderDisplayItem::TodaySpend, IDC_CHECK_TODAY_SPEND},
    {ProviderDisplayItem::CodexFiveHour, IDC_CHECK_CODEX_FIVE_HOUR},
    {ProviderDisplayItem::CodexWeekly, IDC_CHECK_CODEX_WEEKLY},
    {ProviderDisplayItem::OpenCodeFiveHour, IDC_CHECK_OPENCODE_FIVE_HOUR},
    {ProviderDisplayItem::OpenCodeWeekly, IDC_CHECK_OPENCODE_WEEKLY},
    {ProviderDisplayItem::OpenCodeMonthly, IDC_CHECK_OPENCODE_MONTHLY},
}};

std::wstring GetControlText(HWND dialog, int control_id)
{
    const HWND control = GetDlgItem(dialog, control_id);
    if (control == nullptr)
    {
        return {};
    }
    const int length = GetWindowTextLengthW(control);
    std::wstring text(static_cast<size_t>(length) + 1, L'\0');
    GetWindowTextW(control, text.data(), length + 1);
    text.resize(static_cast<size_t>(length));
    return text;
}

void SetInteger(HWND dialog, int control_id, int value)
{
    wchar_t buffer[32]{};
    _snwprintf_s(buffer, _countof(buffer), _TRUNCATE, L"%d", value);
    SetDlgItemTextW(dialog, control_id, buffer);
}

std::wstring SourceModeFromIndex(LRESULT index)
{
    if (index == 1)
    {
        return kCodexSourceModeLocal;
    }
    if (index == 2)
    {
        return kCodexSourceModeOff;
    }
    return kCodexSourceModeAuto;
}

int SourceModeIndex(const std::wstring& mode)
{
    if (mode == kCodexSourceModeLocal)
    {
        return 1;
    }
    if (mode == kCodexSourceModeOff)
    {
        return 2;
    }
    return 0;
}

void SetDraftControls(HWND dialog, const OptionsDialogProviderDraft& draft)
{
    SetDlgItemTextW(dialog, IDC_EDIT_API_KEY, draft.api_key_plaintext.c_str());
    SetInteger(dialog, IDC_EDIT_REFRESH_SECONDS, draft.refresh_seconds);
    SetInteger(dialog, IDC_EDIT_CODEX_REFRESH_SECONDS, draft.refresh_seconds);

    SendDlgItemMessageW(dialog, IDC_COMBO_CURRENCY, CB_SETCURSEL,
        draft.currency_preference == L"USD" ? 1 : 0, 0);
    SendDlgItemMessageW(dialog, IDC_COMBO_CODEX_SOURCE_MODE, CB_SETCURSEL,
        SourceModeIndex(draft.source_mode), 0);

    CheckDlgButton(dialog, IDC_CHECK_BALANCE, draft.IsItemEnabled(kDeepSeekBalanceItemId) ? BST_CHECKED : BST_UNCHECKED);
    CheckDlgButton(dialog, IDC_CHECK_TODAY_SPEND, draft.IsItemEnabled(kDeepSeekTodaySpendItemId) ? BST_CHECKED : BST_UNCHECKED);
    CheckDlgButton(dialog, IDC_CHECK_CODEX_FIVE_HOUR, draft.IsItemEnabled(kCodexFiveHourItemId) ? BST_CHECKED : BST_UNCHECKED);
    CheckDlgButton(dialog, IDC_CHECK_CODEX_WEEKLY, draft.IsItemEnabled(kCodexWeeklyItemId) ? BST_CHECKED : BST_UNCHECKED);
    CheckDlgButton(dialog, IDC_CHECK_OPENCODE_FIVE_HOUR, draft.IsItemEnabled(kOpenCodeFiveHourItemId) ? BST_CHECKED : BST_UNCHECKED);
    CheckDlgButton(dialog, IDC_CHECK_OPENCODE_WEEKLY, draft.IsItemEnabled(kOpenCodeWeeklyItemId) ? BST_CHECKED : BST_UNCHECKED);
    CheckDlgButton(dialog, IDC_CHECK_OPENCODE_MONTHLY, draft.IsItemEnabled(kOpenCodeMonthlyItemId) ? BST_CHECKED : BST_UNCHECKED);
}

void SaveControlsToDraft(HWND dialog, OptionsDialogData* data, const std::wstring& provider_id)
{
    if (data == nullptr)
    {
        return;
    }
    OptionsDialogProviderDraft& draft = data->EnsureProviderDraft(provider_id);
    draft.api_key_plaintext = GetControlText(dialog, IDC_EDIT_API_KEY);
    draft.currency_preference = SendDlgItemMessageW(dialog, IDC_COMBO_CURRENCY, CB_GETCURSEL, 0, 0) == 1 ? L"USD" : L"CNY";
    draft.source_mode = SourceModeFromIndex(SendDlgItemMessageW(dialog, IDC_COMBO_CODEX_SOURCE_MODE, CB_GETCURSEL, 0, 0));

    const int refresh_control = provider_id == kCodexProviderId ? IDC_EDIT_CODEX_REFRESH_SECONDS : IDC_EDIT_REFRESH_SECONDS;
    int refresh_seconds = _wtoi(GetControlText(dialog, refresh_control).c_str());
    if (provider_id == kCodexProviderId)
    {
        draft.refresh_seconds = refresh_seconds < 60 ? kDefaultCodexRefreshSeconds : std::clamp(refresh_seconds, 60, 3600);
    }
    else if (provider_id == kOpenCodeProviderId)
    {
        draft.refresh_seconds = refresh_seconds < 60 ? kDefaultOpenCodeRefreshSeconds : std::clamp(refresh_seconds, 60, 3600);
    }
    else
    {
        draft.refresh_seconds = refresh_seconds < 5 ? kDefaultDeepSeekRefreshSeconds : std::clamp(refresh_seconds, 5, 3600);
    }

    draft.SetItemEnabled(kDeepSeekBalanceItemId, IsDlgButtonChecked(dialog, IDC_CHECK_BALANCE) == BST_CHECKED);
    draft.SetItemEnabled(kDeepSeekTodaySpendItemId, IsDlgButtonChecked(dialog, IDC_CHECK_TODAY_SPEND) == BST_CHECKED);
    draft.SetItemEnabled(kCodexFiveHourItemId, IsDlgButtonChecked(dialog, IDC_CHECK_CODEX_FIVE_HOUR) == BST_CHECKED);
    draft.SetItemEnabled(kCodexWeeklyItemId, IsDlgButtonChecked(dialog, IDC_CHECK_CODEX_WEEKLY) == BST_CHECKED);
    draft.SetItemEnabled(kOpenCodeFiveHourItemId, IsDlgButtonChecked(dialog, IDC_CHECK_OPENCODE_FIVE_HOUR) == BST_CHECKED);
    draft.SetItemEnabled(kOpenCodeWeeklyItemId, IsDlgButtonChecked(dialog, IDC_CHECK_OPENCODE_WEEKLY) == BST_CHECKED);
    draft.SetItemEnabled(kOpenCodeMonthlyItemId, IsDlgButtonChecked(dialog, IDC_CHECK_OPENCODE_MONTHLY) == BST_CHECKED);
}

const ProviderDefinition* SelectedProvider(HWND dialog)
{
    const auto& providers = GetSupportedProviderDefinitions();
    const LRESULT index = SendDlgItemMessageW(dialog, IDC_COMBO_PROVIDER, CB_GETCURSEL, 0, 0);
    if (index < 0 || static_cast<size_t>(index) >= providers.size())
    {
        return &GetDefaultProviderDefinition();
    }
    return &providers[static_cast<size_t>(index)];
}

RECT DluRect(HWND dialog, int x, int y, int width, int height)
{
    RECT rect{x, y, x + width, y + height};
    MapDialogRect(dialog, &rect);
    return rect;
}

void SetBounds(HWND dialog, int control_id, int x, int y, int width, int height, bool visible)
{
    const HWND control = GetDlgItem(dialog, control_id);
    if (control == nullptr)
    {
        return;
    }
    if (!visible)
    {
        ShowWindow(control, SW_HIDE);
        return;
    }
    const RECT rect = DluRect(dialog, x, y, width, height);
    SetWindowPos(control, nullptr, rect.left, rect.top, rect.right - rect.left, rect.bottom - rect.top,
        SWP_NOACTIVATE | SWP_NOZORDER);
    ShowWindow(control, SW_SHOW);
}

const ConnectionBinding* FindBinding(ProviderConnectionField field)
{
    for (const ConnectionBinding& binding : kConnectionBindings)
    {
        if (binding.field == field)
        {
            return &binding;
        }
    }
    return nullptr;
}

const DisplayBinding* FindBinding(ProviderDisplayItem item)
{
    for (const DisplayBinding& binding : kDisplayBindings)
    {
        if (binding.item == item)
        {
            return &binding;
        }
    }
    return nullptr;
}

void ApplyLayout(HWND dialog)
{
    const ProviderDefinition& provider = *SelectedProvider(dialog);
    const ProviderDialogLayout& layout = GetProviderDialogLayout(provider.id);
    for (const ConnectionBinding& binding : kConnectionBindings)
    {
        SetBounds(dialog, binding.label_id, 0, 0, 0, 0, false);
        SetBounds(dialog, binding.input_id, 0, 0, 0, 0, false);
    }
    for (const DisplayBinding& binding : kDisplayBindings)
    {
        SetBounds(dialog, binding.control_id, 0, 0, 0, 0, false);
    }
    ShowWindow(GetDlgItem(dialog, IDC_STATIC_PROVIDER_HINT), SW_HIDE);

    SetWindowTextW(dialog, L"TokenMonitor \u8BBE\u7F6E");
    SetDlgItemTextW(dialog, IDC_STATIC_PROVIDER, L"AI \u63D0\u4F9B\u5546");
    SetDlgItemTextW(dialog, IDC_STATIC_CONNECTION_SECTION, L"\u8FDE\u63A5\u8BBE\u7F6E");
    SetDlgItemTextW(dialog, IDC_STATIC_DISPLAY_SECTION, L"\u663E\u793A\u9879");
    SetDlgItemTextW(dialog, IDOK, L"\u786E\u5B9A");
    SetDlgItemTextW(dialog, IDCANCEL, L"\u53D6\u6D88");
    SetBounds(dialog, IDC_STATIC_PROVIDER, kMarginXDlu, 10, kSectionWidthDlu, 8, true);
    SetBounds(dialog, IDC_COMBO_PROVIDER, kMarginXDlu, kProviderComboYDlu, kSectionWidthDlu, kProviderComboHeightDlu, true);
    SetBounds(dialog, IDC_STATIC_CONNECTION_SECTION, kMarginXDlu, kConnectionSectionYDlu, kSectionWidthDlu, 8, true);

    for (const ConnectionFieldPlacement& placement : BuildConnectionFieldPlacements(layout))
    {
        const ConnectionBinding* binding = FindBinding(placement.field);
        if (binding == nullptr)
        {
            continue;
        }
        const int x = placement.full_width ? kMarginXDlu : (placement.column == 0 ? kMarginXDlu : kRightColumnXDlu);
        const int width = placement.full_width ? kSectionWidthDlu : kHalfWidthDlu;
        const int label_y = kConnectionSectionYDlu + kFieldBlockOffsetYDlu + placement.row * kFieldRowStepDlu;
        SetDlgItemTextW(dialog, binding->label_id, GetConnectionFieldLabel(placement.field, provider.api_key_label).c_str());
        SetBounds(dialog, binding->label_id, x, label_y, width, 8, true);
        SetBounds(dialog, binding->input_id, x, label_y + kFieldControlOffsetYDlu, width, binding->input_height_dlu, true);
    }

    const int connection_rows = (std::max)(1, CountConnectionRows(layout));
    const int connection_bottom = kConnectionSectionYDlu + kFieldBlockOffsetYDlu +
        (connection_rows - 1) * kFieldRowStepDlu + kFieldControlOffsetYDlu + kVisibleControlHeightDlu;
    const int display_y = connection_bottom + kDisplaySectionGapYDlu;
    SetBounds(dialog, IDC_STATIC_DISPLAY_SECTION, kMarginXDlu, display_y, kSectionWidthDlu, 8, true);
    for (const DisplayItemPlacement& placement : BuildDisplayItemPlacements(layout))
    {
        const DisplayBinding* binding = FindBinding(placement.item);
        if (binding == nullptr)
        {
            continue;
        }
        const int x = placement.column == 0 ? kMarginXDlu : kRightColumnXDlu;
        const int y = display_y + kDisplayRowOffsetYDlu + placement.row * kDisplayRowStepDlu;
        SetDlgItemTextW(dialog, binding->control_id, GetDisplayItemLabel(placement.item, provider.taskbar_prefix).c_str());
        SetBounds(dialog, binding->control_id, x, y, kHalfWidthDlu, 10, true);
    }

    const int buttons_y = display_y + kDisplayRowOffsetYDlu + (std::max)(1, CountDisplayRows(layout)) * kDisplayRowStepDlu + kButtonGapYDlu;
    SetBounds(dialog, IDOK, kOkButtonXDlu, buttons_y, kButtonWidthDlu, kButtonHeightDlu, true);
    SetBounds(dialog, IDCANCEL, kCancelButtonXDlu, buttons_y, kButtonWidthDlu, kButtonHeightDlu, true);

    RECT client{};
    RECT window{};
    GetClientRect(dialog, &client);
    GetWindowRect(dialog, &window);
    const RECT desired = DluRect(dialog, 0, 0, kDialogClientWidthDlu, buttons_y + kButtonHeightDlu + kDialogBottomMarginDlu);
    const int non_client_height = (window.bottom - window.top) - (client.bottom - client.top);
    SetWindowPos(dialog, nullptr, 0, 0, window.right - window.left, desired.bottom + non_client_height,
        SWP_NOMOVE | SWP_NOACTIVATE | SWP_NOZORDER);
}

void InitializeDialog(HWND dialog, OptionsDialogData* data)
{
    const auto& providers = GetSupportedProviderDefinitions();
    const std::wstring selected_id = ResolveOptionsProviderId(data->selected_provider);
    int selected_index = 0;
    for (size_t index = 0; index < providers.size(); ++index)
    {
        SendDlgItemMessageW(dialog, IDC_COMBO_PROVIDER, CB_ADDSTRING, 0,
            reinterpret_cast<LPARAM>(providers[index].display_name.c_str()));
        if (providers[index].id == selected_id)
        {
            selected_index = static_cast<int>(index);
        }
    }
    SendDlgItemMessageW(dialog, IDC_COMBO_PROVIDER, CB_SETCURSEL, selected_index, 0);

    SendDlgItemMessageW(dialog, IDC_COMBO_CURRENCY, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(L"CNY"));
    SendDlgItemMessageW(dialog, IDC_COMBO_CURRENCY, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(L"USD"));
    SendDlgItemMessageW(dialog, IDC_COMBO_CODEX_SOURCE_MODE, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(L"\u81EA\u52A8"));
    SendDlgItemMessageW(dialog, IDC_COMBO_CODEX_SOURCE_MODE, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(L"\u4EC5\u672C\u5730"));
    SendDlgItemMessageW(dialog, IDC_COMBO_CODEX_SOURCE_MODE, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(L"\u5173\u95ED"));

    SetDraftControls(dialog, data->EnsureProviderDraft(selected_id));
    ApplyLayout(dialog);
}

INT_PTR CALLBACK DialogProc(HWND dialog, UINT message, WPARAM w_param, LPARAM l_param)
{
    if (message == WM_INITDIALOG)
    {
        auto* data = reinterpret_cast<OptionsDialogData*>(l_param);
        auto* state = new DialogState{};
        state->data = data;
        if (data != nullptr)
        {
            state->active_provider = ResolveOptionsProviderId(data->selected_provider);
            InitializeDialog(dialog, data);
        }
        SetWindowLongPtrW(dialog, DWLP_USER, reinterpret_cast<LONG_PTR>(state));
        return TRUE;
    }
    if (message == WM_COMMAND)
    {
        auto* state = reinterpret_cast<DialogState*>(GetWindowLongPtrW(dialog, DWLP_USER));
        if (LOWORD(w_param) == IDOK)
        {
            if (state != nullptr && state->data != nullptr)
            {
                SaveControlsToDraft(dialog, state->data, state->active_provider);
                state->data->selected_provider = state->active_provider;
            }
            EndDialog(dialog, IDOK);
            return TRUE;
        }
        if (LOWORD(w_param) == IDCANCEL)
        {
            EndDialog(dialog, IDCANCEL);
            return TRUE;
        }
        if (LOWORD(w_param) == IDC_COMBO_PROVIDER && HIWORD(w_param) == CBN_SELCHANGE && state != nullptr && state->data != nullptr)
        {
            SaveControlsToDraft(dialog, state->data, state->active_provider);
            state->active_provider = SelectedProvider(dialog)->id;
            SetDraftControls(dialog, state->data->SelectProviderDraft(state->active_provider));
            ApplyLayout(dialog);
            return TRUE;
        }
    }
    if (message == WM_NCDESTROY)
    {
        delete reinterpret_cast<DialogState*>(GetWindowLongPtrW(dialog, DWLP_USER));
        SetWindowLongPtrW(dialog, DWLP_USER, 0);
    }
    return FALSE;
}
}

std::wstring ResolveOptionsProviderId(const std::wstring& provider_id)
{
    const ProviderDefinition* provider = FindProviderDefinition(provider_id);
    return provider == nullptr ? GetDefaultProviderDefinition().id : provider->id;
}

bool ShowPluginOptionsDialog(HWND parent_window, HINSTANCE instance_handle, OptionsDialogData* data)
{
    if (data == nullptr || instance_handle == nullptr)
    {
        return false;
    }
    return DialogBoxParamW(instance_handle, MAKEINTRESOURCEW(IDD_OPTIONS_DIALOG), parent_window, DialogProc,
        reinterpret_cast<LPARAM>(data)) == IDOK;
}
