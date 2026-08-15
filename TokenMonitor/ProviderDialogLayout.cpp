#include "ProviderDialogLayout.h"

#include <algorithm>
#include <cwchar>

namespace
{
const ProviderDialogLayout kDeepSeekDialogLayout = {
    {ProviderConnectionField::ApiKey, ProviderConnectionField::RefreshSeconds, ProviderConnectionField::CurrencyPreference},
    {ProviderDisplayItem::Balance, ProviderDisplayItem::TodaySpend},
    L""};

const ProviderDialogLayout kCodexDialogLayout = {
    {ProviderConnectionField::CodexSourceMode, ProviderConnectionField::CodexRefreshSeconds},
    {ProviderDisplayItem::CodexFiveHour, ProviderDisplayItem::CodexWeekly},
    L""};

const ProviderDialogLayout kOpenCodeDialogLayout = {
    {ProviderConnectionField::ApiKey, ProviderConnectionField::RefreshSeconds},
    {ProviderDisplayItem::OpenCodeFiveHour, ProviderDisplayItem::OpenCodeWeekly, ProviderDisplayItem::OpenCodeMonthly},
    L""};

bool IsFullWidthConnectionField(ProviderConnectionField field)
{
    return field == ProviderConnectionField::ApiKey ||
        field == ProviderConnectionField::CodexSourceMode ||
        field == ProviderConnectionField::CodexRefreshSeconds;
}
}

const ProviderDialogLayout& GetProviderDialogLayout(const std::wstring& provider_id)
{
    if (_wcsicmp(provider_id.c_str(), L"codex") == 0)
    {
        return kCodexDialogLayout;
    }
    if (_wcsicmp(provider_id.c_str(), L"opencode") == 0)
    {
        return kOpenCodeDialogLayout;
    }

    return kDeepSeekDialogLayout;
}

std::wstring GetConnectionFieldLabel(ProviderConnectionField field, const std::wstring& provider_api_key_label)
{
    switch (field)
    {
    case ProviderConnectionField::ApiKey:
        return provider_api_key_label.empty() ? L"API Key" : provider_api_key_label;
    case ProviderConnectionField::RefreshSeconds:
        return L"\u5237\u65B0\u95F4\u9694\uFF08\u79D2\uFF09";
    case ProviderConnectionField::CurrencyPreference:
        return L"\u8D27\u5E01\u663E\u793A";
    case ProviderConnectionField::CodexSourceMode:
        return L"\u6765\u6E90\u6A21\u5F0F";
    case ProviderConnectionField::CodexRefreshSeconds:
        return L"\u5237\u65B0\u95F4\u9694\uFF08\u79D2\uFF09";
    default:
        return {};
    }
}

std::wstring GetDisplayItemLabel(ProviderDisplayItem item, const std::wstring& taskbar_prefix)
{
    switch (item)
    {
    case ProviderDisplayItem::Balance:
        return L"\u4F59\u989D\uFF08" + taskbar_prefix + L"\u4F59\u989D\uFF09";
    case ProviderDisplayItem::TodaySpend:
        return L"\u65E5\u6D88\u8017\uFF08" + taskbar_prefix + L"\u65E5\uFF09";
    case ProviderDisplayItem::CodexFiveHour:
        return L"5 \u5C0F\u65F6\u989D\u5EA6\uFF08CX5\uFF09";
    case ProviderDisplayItem::CodexWeekly:
        return L"\u5468\u989D\u5EA6\uFF08CX\u5468\uFF09";
    case ProviderDisplayItem::OpenCodeFiveHour:
        return L"5 \u5C0F\u65F6\u989D\u5EA6\uFF08OC5\uFF09";
    case ProviderDisplayItem::OpenCodeWeekly:
        return L"\u5468\u989D\u5EA6\uFF08OC\u5468\uFF09";
    case ProviderDisplayItem::OpenCodeMonthly:
        return L"\u6708\u989D\u5EA6\uFF08OC\u6708\uFF09";
    default:
        return {};
    }
}

std::vector<ConnectionFieldPlacement> BuildConnectionFieldPlacements(const ProviderDialogLayout& layout)
{
    std::vector<ConnectionFieldPlacement> placements;
    int row = 0;
    int half_column = 0;

    for (ProviderConnectionField field : layout.connection_fields)
    {
        if (IsFullWidthConnectionField(field))
        {
            if (half_column != 0)
            {
                row += 1;
                half_column = 0;
            }

            placements.push_back({field, row, 0, true});
            row += 1;
            continue;
        }

        placements.push_back({field, row, half_column, false});
        if (half_column == 0)
        {
            half_column = 1;
        }
        else
        {
            row += 1;
            half_column = 0;
        }
    }

    return placements;
}

std::vector<DisplayItemPlacement> BuildDisplayItemPlacements(const ProviderDialogLayout& layout)
{
    std::vector<DisplayItemPlacement> placements;
    for (size_t index = 0; index < layout.display_items.size(); ++index)
    {
        placements.push_back({layout.display_items[index], static_cast<int>(index / 2), static_cast<int>(index % 2)});
    }

    return placements;
}

int CountConnectionRows(const ProviderDialogLayout& layout)
{
    int max_row = -1;
    for (const ConnectionFieldPlacement& placement : BuildConnectionFieldPlacements(layout))
    {
        max_row = std::max(max_row, placement.row);
    }

    return max_row + 1;
}

int CountDisplayRows(const ProviderDialogLayout& layout)
{
    int max_row = -1;
    for (const DisplayItemPlacement& placement : BuildDisplayItemPlacements(layout))
    {
        max_row = std::max(max_row, placement.row);
    }

    return max_row + 1;
}
