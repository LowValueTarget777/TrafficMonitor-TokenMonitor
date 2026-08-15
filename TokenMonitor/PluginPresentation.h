#pragma once

#include "core/PluginSettings.h"

inline constexpr const wchar_t* kBalanceTrafficMonitorItemId = L"DeepSeekBalance";
inline constexpr const wchar_t* kTodaySpendTrafficMonitorItemId = L"DeepSeekTodaySpend";
inline constexpr const wchar_t* kCodexFiveHourTrafficMonitorItemId = L"CodexFiveHour";
inline constexpr const wchar_t* kCodexWeeklyTrafficMonitorItemId = L"CodexWeekly";
inline constexpr const wchar_t* kOpenCodeFiveHourTrafficMonitorItemId = L"OpenCodeFiveHour";
inline constexpr const wchar_t* kOpenCodeWeeklyTrafficMonitorItemId = L"OpenCodeWeekly";
inline constexpr const wchar_t* kOpenCodeMonthlyTrafficMonitorItemId = L"OpenCodeMonthly";

inline constexpr const wchar_t* kBalanceItemName = L"DS\u4F59\u989D";
inline constexpr const wchar_t* kTodaySpendItemName = L"DS\u65E5";
inline constexpr const wchar_t* kCodexFiveHourItemName = L"CX5";
inline constexpr const wchar_t* kCodexWeeklyItemName = L"CX\u5468";
inline constexpr const wchar_t* kOpenCodeFiveHourItemName = L"OC5";
inline constexpr const wchar_t* kOpenCodeWeeklyItemName = L"OC\u5468";
inline constexpr const wchar_t* kOpenCodeMonthlyItemName = L"OC\u6708";
inline constexpr const wchar_t* kBalanceItemLabel = L"DS\u4F59\u989D";
inline constexpr const wchar_t* kTodaySpendItemLabel = L"DS\u65E5";
inline constexpr const wchar_t* kCodexFiveHourItemLabel = L"CX5";
inline constexpr const wchar_t* kCodexWeeklyItemLabel = L"CX\u5468";
inline constexpr const wchar_t* kOpenCodeFiveHourItemLabel = L"OC5";
inline constexpr const wchar_t* kOpenCodeWeeklyItemLabel = L"OC\u5468";
inline constexpr const wchar_t* kOpenCodeMonthlyItemLabel = L"OC\u6708";

struct PresentedItem
{
    bool enabled = false;
    std::wstring value = L":--";
};

struct PluginPresentation
{
    PresentedItem balance;
    PresentedItem today_spend;
    PresentedItem codex_five_hour;
    PresentedItem codex_weekly;
    PresentedItem opencode_five_hour;
    PresentedItem opencode_weekly;
    PresentedItem opencode_monthly;
    std::wstring tooltip;
};

PluginPresentation BuildPluginPresentation(const RuntimeSnapshot& snapshot, const PluginSettings& settings);
