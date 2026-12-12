#include "pch.h"

#include "OptionsDlg.h"
#include "ProviderDialogLayout.h"
#include "core/ProviderCatalog.h"

#include "core/ProviderMonitorService.h"
#include "util/SecurityUtils.h"
#include "util/TimeUtils.h"
#include "util/CodexAppServerClient.h"
#include <commdlg.h>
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
    ProviderMonitorService* service = nullptr;
    std::future<ProviderPollResult> probe;
    std::wstring probe_provider;
    std::wstring last_status;
    std::map<std::wstring, ULONGLONG> next_action;
    std::wstring active_provider = kDeepSeekProviderId;
};

constexpr std::array<ConnectionBinding, 6> kConnectionBindings = {{
    {ProviderConnectionField::CodexCliPath, IDC_STATIC_CLI_PATH, IDC_EDIT_CLI_PATH, 14},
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
    SetDlgItemTextW(dialog, IDC_EDIT_CLI_PATH, draft.cli_path.c_str());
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
    if (!draft.api_key_plaintext.empty())
        SecureZeroMemory(draft.api_key_plaintext.data(), draft.api_key_plaintext.size() * sizeof(wchar_t));
    draft.api_key_plaintext = GetControlText(dialog, IDC_EDIT_API_KEY);
    draft.cli_path = GetControlText(dialog, IDC_EDIT_CLI_PATH);
    draft.currency_preference = SendDlgItemMessageW(dialog, IDC_COMBO_CURRENCY, CB_GETCURSEL, 0, 0) == 1 ? L"USD" : L"CNY";
    draft.source_mode = SourceModeFromIndex(SendDlgItemMessageW(dialog, IDC_COMBO_CODEX_SOURCE_MODE, CB_GETCURSEL, 0, 0));

    const int refresh_control = provider_id == kCodexProviderId ? IDC_EDIT_CODEX_REFRESH_SECONDS : IDC_EDIT_REFRESH_SECONDS;
    const int refresh_seconds = _wtoi(GetControlText(dialog, refresh_control).c_str());
    const auto* definition = FindProviderDefinition(provider_id);
    if (definition)
        draft.refresh_seconds = refresh_seconds < definition->min_refresh_seconds
            ? definition->default_refresh_seconds : (std::min)(refresh_seconds, 3600);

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
    ShowWindow(GetDlgItem(dialog, IDC_BUTTON_BROWSE), SW_HIDE);
    SetDlgItemTextW(dialog, IDC_BUTTON_TEST, L"\u6d4b\u8bd5\u8fde\u63a5");
    SetDlgItemTextW(dialog, IDC_BUTTON_REFRESH, L"\u7acb\u5373\u5237\u65b0");
    SetDlgItemTextW(dialog, IDC_BUTTON_BROWSE, L"\u6d4f\u89c8");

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
        const bool path = placement.field == ProviderConnectionField::CodexCliPath;
        SetBounds(dialog, binding->input_id, x, label_y + kFieldControlOffsetYDlu, path ? width - 42 : width, binding->input_height_dlu, true);
        if (path)
            SetBounds(dialog, IDC_BUTTON_BROWSE, x + width - 38, label_y + kFieldControlOffsetYDlu, 38, 14, true);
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

    const int status_y = display_y + kDisplayRowOffsetYDlu + (std::max)(1, CountDisplayRows(layout)) * kDisplayRowStepDlu;
    SetBounds(dialog, IDC_STATIC_STATUS, kMarginXDlu, status_y, kSectionWidthDlu, 36, true);
    SetBounds(dialog, IDC_STATIC_TEST_RESULT, kMarginXDlu, status_y + 38, kSectionWidthDlu, 26, true);
    const int buttons_y = status_y + 64 + kButtonGapYDlu;
    SetBounds(dialog, IDC_BUTTON_TEST, 10, buttons_y, 54, kButtonHeightDlu, true);
    SetBounds(dialog, IDC_BUTTON_REFRESH, 68, buttons_y, 54, kButtonHeightDlu, true);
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

std::wstring SourceLabel(const std::wstring& name)
{
    if (name == L"rpc") return L"Codex CLI";
    if (name == L"local-session") return L"\u672c\u5730\u4f1a\u8bdd";
    if (name == L"local-archived-session") return L"\u5f52\u6863\u4f1a\u8bdd";
    return name.empty() ? L"--" : name;
}

void UpdateStatus(HWND dialog, DialogState& state)
{
    const auto* definition = SelectedProvider(dialog);
    const auto config = state.service->GetConfiguration();
    const auto* saved = config.settings.FindProviderSettingsEntry(definition->id);
    const bool active = saved && HasAnyEnabledProviderItem(*definition, *saved);
    const bool codex = definition->id == kCodexProviderId;
    const auto mode = SourceModeFromIndex(SendDlgItemMessageW(dialog, IDC_COMBO_CODEX_SOURCE_MODE, CB_GETCURSEL, 0, 0));
    EnableWindow(GetDlgItem(dialog, IDC_BUTTON_BROWSE), codex && mode == kCodexSourceModeAuto);
    EnableWindow(GetDlgItem(dialog, IDC_EDIT_CLI_PATH), codex && mode == kCodexSourceModeAuto);

    const auto snapshot = state.service->GetSnapshot();
    const auto* current = FindProviderRuntimeSnapshot(snapshot, definition->id);
    std::wstring text = active ? L"\u6b63\u5728\u7b49\u5f85\u9996\u6b21\u5237\u65b0" : L"\u5f53\u524d\u914d\u7f6e\u672a\u542f\u7528\u6b64\u4f9b\u5e94\u5546";
    if (active && current)
    {
        const auto& result = current->latest_result;
        text = L"\u6765\u6e90  " + SourceLabel(result.source_name);
        text += current->refreshing ? L"    \u6b63\u5728\u5237\u65b0" : current->is_stale ? L"    \u8fc7\u671f\u6216\u4e0d\u53ef\u7528" :
            current->last_request_failed ? L"    \u6b63\u5728\u4f7f\u7528\u7f13\u5b58" : L"    \u5df2\u66f4\u65b0";
        if (current->last_success_at_unix > 0)
            text += L"\r\n\u4e0a\u6b21\u6210\u529f  " + FormatLocalTimestampFromUnix(current->last_success_at_unix);
        if (current->last_request_failed)
            text += L"\r\n" + current->last_error;
        else if (current->next_refresh_at_unix > 0)
            text += L"\r\n\u4e0b\u6b21\u5237\u65b0  " + FormatLocalTimestampFromUnix(current->next_refresh_at_unix);
    }
    if (text != state.last_status)
    {
        SetDlgItemTextW(dialog, IDC_STATIC_STATUS, text.c_str());
        state.last_status = text;
    }
    if (state.probe.valid() && state.probe.wait_for(std::chrono::seconds(0)) == std::future_status::ready)
    {
        std::wstring message;
        try
        {
            const auto result = state.probe.get();
            if (!result.success)
                message = L"\u6d4b\u8bd5\u5931\u8d25  " + result.error_message;
            else if (!result.source_warning.empty())
                message = result.source_warning + L"\uff0c\u5df2\u56de\u9000\u5230" + SourceLabel(result.source_name);
            else
                message = L"\u6d4b\u8bd5\u6210\u529f  " + SourceLabel(result.source_name);
        }
        catch (...)
        {
            message = L"\u8fde\u63a5\u6d4b\u8bd5\u5df2\u7ed3\u675f\uff0c\u8bf7\u91cd\u8bd5";
        }
        if (state.probe_provider == state.active_provider)
            SetDlgItemTextW(dialog, IDC_STATIC_TEST_RESULT, message.c_str());
    }
    const bool ready = !state.probe.valid() && GetTickCount64() >= state.next_action[definition->id];
    EnableWindow(GetDlgItem(dialog, IDC_BUTTON_TEST), ready && (!codex || mode != kCodexSourceModeOff));
    EnableWindow(GetDlgItem(dialog, IDC_BUTTON_REFRESH), ready && active && current && !current->refreshing &&
        (!codex || (saved && saved->source_mode == mode)));
}

void ResetTestLabel(HWND dialog, DialogState& state)
{
    state.probe_provider.clear();
    SetDlgItemTextW(dialog, IDC_STATIC_TEST_RESULT, L"\u6d4b\u8bd5\u4f7f\u7528\u5f53\u524d\u586b\u5199\u7684\u53c2\u6570\u3002\u7acb\u5373\u5237\u65b0\u4f7f\u7528\u5df2\u4fdd\u5b58\u7684\u8bbe\u7f6e\u3002");
}

INT_PTR CALLBACK DialogProc(HWND dialog, UINT message, WPARAM w_param, LPARAM l_param)
{
    if (message == WM_INITDIALOG)
    {
        auto* state = reinterpret_cast<DialogState*>(l_param);
        auto* data = state->data;
        state->active_provider = ResolveOptionsProviderId(data->selected_provider);
        InitializeDialog(dialog, data);
        SetWindowLongPtrW(dialog, DWLP_USER, l_param);
        ResetTestLabel(dialog, *state);
        UpdateStatus(dialog, *state);
        SetTimer(dialog, 1, 400, nullptr);
        return TRUE;
    }
    auto* state = reinterpret_cast<DialogState*>(GetWindowLongPtrW(dialog, DWLP_USER));
    if (!state)
        return FALSE;
    if (message == WM_TIMER && w_param == 1)
    {
        UpdateStatus(dialog, *state);
        return TRUE;
    }
    if (message == WM_COMMAND)
    {
        if (LOWORD(w_param) == IDC_BUTTON_BROWSE)
        {
            wchar_t path[32768]{};
            OPENFILENAMEW picker{sizeof(picker)};
            picker.hwndOwner = dialog;
            picker.lpstrFilter = L"Codex CLI (codex.exe)\0codex.exe\0\0";
            picker.lpstrFile = path;
            picker.nMaxFile = _countof(path);
            picker.Flags = OFN_FILEMUSTEXIST | OFN_NOCHANGEDIR | OFN_PATHMUSTEXIST;
            if (GetOpenFileNameW(&picker))
                SetDlgItemTextW(dialog, IDC_EDIT_CLI_PATH, path);
            return TRUE;
        }
        if (LOWORD(w_param) == IDC_BUTTON_REFRESH || LOWORD(w_param) == IDC_BUTTON_TEST)
        {
            if (!IsWindowEnabled(GetDlgItem(dialog, LOWORD(w_param))))
                return TRUE;
            state->next_action[state->active_provider] = GetTickCount64() + 15000;
        }
        if (LOWORD(w_param) == IDC_BUTTON_REFRESH)
        {
            UpdateStatus(dialog, *state);
            state->service->RequestImmediateRefresh(state->active_provider);
            SetDlgItemTextW(dialog, IDC_STATIC_TEST_RESULT, L"\u5df2\u8bf7\u6c42\u5237\u65b0\u5f53\u524d\u4f9b\u5e94\u5546");
            return TRUE;
        }
        if (LOWORD(w_param) == IDC_BUTTON_TEST && !state->probe.valid())
        {
            SaveControlsToDraft(dialog, state->data, state->active_provider);
            const auto* draft = state->data->FindProviderDraft(state->active_provider);
            ProviderSettingsEntry settings;
            std::wstring error;
            if (!BuildDraftSettings(*draft, &settings, &error))
            {
                SetDlgItemTextW(dialog, IDC_STATIC_TEST_RESULT, error.c_str());
                return TRUE;
            }
            state->probe_provider = state->active_provider;
            state->probe = state->service->TestConnection(std::move(settings));
            SetDlgItemTextW(dialog, IDC_STATIC_TEST_RESULT, L"\u6b63\u5728\u6d4b\u8bd5\u8fde\u63a5\u2026");
            UpdateStatus(dialog, *state);
            return TRUE;
        }
        if (HIWORD(w_param) == EN_CHANGE || (HIWORD(w_param) == CBN_SELCHANGE && LOWORD(w_param) != IDC_COMBO_PROVIDER))
        {
            ResetTestLabel(dialog, *state);
            if (LOWORD(w_param) == IDC_COMBO_CODEX_SOURCE_MODE)
                UpdateStatus(dialog, *state);
        }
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
            ResetTestLabel(dialog, *state);
            UpdateStatus(dialog, *state);
            return TRUE;
        }
    }
    if (message == WM_NCDESTROY)
    {
        KillTimer(dialog, 1);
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

bool BuildDraftSettings(const OptionsDialogProviderDraft& draft, ProviderSettingsEntry* entry, std::wstring* error)
{
    const auto* definition = FindProviderDefinition(draft.provider_id);
    if (!definition || !entry)
        return false;
    entry->id = draft.provider_id;
    entry->refresh_seconds = draft.refresh_seconds;
    entry->currency_preference = draft.currency_preference;
    entry->source_mode = draft.source_mode;
    entry->cli_path = draft.cli_path;
    entry->enabled_item_ids = draft.enabled_item_ids;
    if (definition->requires_api_key)
    {
        if (ShouldPreserveEncryptedApiKey(draft))
            entry->api_key_encrypted = draft.original_api_key_encrypted;
        else if (!EncryptStringForCurrentUser(draft.api_key_plaintext, &entry->api_key_encrypted, nullptr))
        {
            if (error) *error = L"\u65e0\u6cd5\u52a0\u5bc6 API Key\uff0c\u8bf7\u68c0\u67e5 Windows \u7528\u6237\u6743\u9650";
            return false;
        }
    }
    return true;
}

bool ShowPluginOptionsDialog(HWND parent_window, HINSTANCE instance_handle, OptionsDialogData* data,
    ProviderMonitorService& service)
{
    if (data == nullptr || instance_handle == nullptr)
    {
        return false;
    }
    DialogState state;
    state.data = data;
    state.service = &service;
    return DialogBoxParamW(instance_handle, MAKEINTRESOURCEW(IDD_OPTIONS_DIALOG), parent_window, DialogProc,
        reinterpret_cast<LPARAM>(&state)) == IDOK;
}
