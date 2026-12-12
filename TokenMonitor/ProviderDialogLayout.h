#pragma once

#include <string>
#include <vector>

enum class ProviderConnectionField
{
    ApiKey,
    RefreshSeconds,
    CurrencyPreference,
    CodexSourceMode,
    CodexRefreshSeconds,
    CodexCliPath,
};

enum class ProviderDisplayItem
{
    Balance,
    TodaySpend,
    CodexFiveHour,
    CodexWeekly,
    OpenCodeFiveHour,
    OpenCodeWeekly,
    OpenCodeMonthly,
};

struct ProviderDialogLayout
{
    std::vector<ProviderConnectionField> connection_fields;
    std::vector<ProviderDisplayItem> display_items;
    std::wstring hint_text;
};

struct ConnectionFieldPlacement
{
    ProviderConnectionField field;
    int row = 0;
    int column = 0;
    bool full_width = false;
};

struct DisplayItemPlacement
{
    ProviderDisplayItem item;
    int row = 0;
    int column = 0;
};

const ProviderDialogLayout& GetProviderDialogLayout(const std::wstring& provider_id);
std::wstring GetConnectionFieldLabel(ProviderConnectionField field, const std::wstring& provider_api_key_label);
std::wstring GetDisplayItemLabel(ProviderDisplayItem item, const std::wstring& taskbar_prefix);
std::vector<ConnectionFieldPlacement> BuildConnectionFieldPlacements(const ProviderDialogLayout& layout);
std::vector<DisplayItemPlacement> BuildDisplayItemPlacements(const ProviderDialogLayout& layout);
int CountConnectionRows(const ProviderDialogLayout& layout);
int CountDisplayRows(const ProviderDialogLayout& layout);
