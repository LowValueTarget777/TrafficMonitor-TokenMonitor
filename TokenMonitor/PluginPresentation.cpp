#include "pch.h"

#include "PluginPresentation.h"

#include "util/StringUtils.h"
#include "util/TimeUtils.h"

#include <sstream>

namespace
{
std::wstring SanitizeError(std::wstring error)
{
    for (wchar_t& character : error)
    {
        if (character == L'\r' || character == L'\n' || character == L'\t' || character < L' ')
        {
            character = L' ';
        }
    }
    while (error.find(L"  ") != std::wstring::npos)
    {
        error.replace(error.find(L"  "), 2, L" ");
    }
    constexpr size_t kMaximumErrorLength = 200;
    if (error.size() > kMaximumErrorLength)
    {
        error.resize(kMaximumErrorLength);
        error += L"...";
    }
    return error;
}

std::wstring FormatLastSuccess(long long timestamp)
{
    const std::wstring formatted = FormatLocalTimestampFromUnix(timestamp);
    return formatted.empty() ? L"--" : formatted;
}

std::wstring FormatFreshness(bool available, bool last_request_failed)
{
    if (!available)
    {
        return L"\u8FC7\u671F\u6216\u4E0D\u53EF\u7528";
    }
    return last_request_failed ? L"\u7F13\u5B58\uFF08\u5237\u65B0\u5931\u8D25\uFF09" : L"\u65B0\u9C9C";
}

void AppendResetTime(std::wostringstream& tooltip, const wchar_t* window_name, const QuotaWindowSnapshot& window)
{
    if (window.reset_at_unix <= 0)
    {
        return;
    }
    const std::wstring reset_time = FormatLocalTimestampFromUnix(window.reset_at_unix);
    if (!reset_time.empty())
    {
        tooltip << L"\r\n" << window_name << L"\u91CD\u7F6E\u65F6\u95F4\uFF1A" << reset_time;
    }
}
}

PluginPresentation BuildPluginPresentation(const RuntimeSnapshot& snapshot, const PluginSettings& settings)
{
    PluginPresentation presentation;
    const ProviderSettingsEntry* deepseek_settings = settings.FindProviderSettingsEntry(kDeepSeekProviderId);
    const ProviderSettingsEntry* codex_settings = settings.FindProviderSettingsEntry(kCodexProviderId);
    const ProviderRuntimeSnapshot* deepseek = FindProviderRuntimeSnapshot(snapshot, kDeepSeekProviderId);
    const ProviderRuntimeSnapshot* codex = FindProviderRuntimeSnapshot(snapshot, kCodexProviderId);
    const ProviderSettingsEntry* opencode_settings = settings.FindProviderSettingsEntry(kOpenCodeProviderId);
    const ProviderRuntimeSnapshot* opencode = FindProviderRuntimeSnapshot(snapshot, kOpenCodeProviderId);

    if (deepseek_settings != nullptr)
    {
        presentation.balance.enabled = deepseek_settings->IsItemEnabled(kDeepSeekBalanceItemId);
        presentation.today_spend.enabled = deepseek_settings->IsItemEnabled(kDeepSeekTodaySpendItemId);
    }
    if (codex_settings != nullptr)
    {
        presentation.codex_five_hour.enabled = codex_settings->IsItemEnabled(kCodexFiveHourItemId);
        presentation.codex_weekly.enabled = codex_settings->IsItemEnabled(kCodexWeeklyItemId);
    }
    if (opencode_settings != nullptr)
    {
        presentation.opencode_five_hour.enabled = opencode_settings->IsItemEnabled(kOpenCodeFiveHourItemId);
        presentation.opencode_weekly.enabled = opencode_settings->IsItemEnabled(kOpenCodeWeeklyItemId);
        presentation.opencode_monthly.enabled = opencode_settings->IsItemEnabled(kOpenCodeMonthlyItemId);
    }

    const bool deepseek_fresh = deepseek != nullptr && deepseek->has_success && !deepseek->is_stale &&
        deepseek->latest_result.balance.has_value();
    if (deepseek_fresh)
    {
        presentation.balance.value = L":" + FormatAmount(deepseek->latest_result.balance->total_balance);
        presentation.today_spend.value = L":" + FormatAmount(deepseek->daily_spend.today_spend);
    }

    const bool codex_fresh = codex_settings != nullptr && codex_settings->source_mode != kCodexSourceModeOff &&
        codex != nullptr && codex->has_success && !codex->is_stale;
    if (codex_fresh && codex->latest_result.five_hour.availability == MetricAvailability::Available)
    {
        presentation.codex_five_hour.value = L":" + std::to_wstring(codex->latest_result.five_hour.remaining_percent) + L"%";
    }
    if (codex_fresh && codex->latest_result.weekly.availability == MetricAvailability::Available)
    {
        presentation.codex_weekly.value = L":" + std::to_wstring(codex->latest_result.weekly.remaining_percent) + L"%";
    }

    const bool opencode_fresh = opencode != nullptr && opencode->has_success && !opencode->is_stale;
    if (opencode_fresh && opencode->latest_result.five_hour.availability == MetricAvailability::Available)
    {
        presentation.opencode_five_hour.value = L":" + std::to_wstring(opencode->latest_result.five_hour.remaining_percent) + L"%";
    }
    if (opencode_fresh && opencode->latest_result.weekly.availability == MetricAvailability::Available)
    {
        presentation.opencode_weekly.value = L":" + std::to_wstring(opencode->latest_result.weekly.remaining_percent) + L"%";
    }
    if (opencode_fresh && opencode->latest_result.monthly.availability == MetricAvailability::Available)
    {
        presentation.opencode_monthly.value = L":" + std::to_wstring(opencode->latest_result.monthly.remaining_percent) + L"%";
    }

    std::wostringstream tooltip;
    tooltip << L"TokenMonitor";
    if (!snapshot.persistence_error.empty())
    {
        tooltip << L"\r\n\u914D\u7F6E\u4FDD\u5B58\u5931\u8D25\uFF08\u91CD\u542F\u540E\u8BBE\u7F6E\u6216\u65E5\u6D88\u8017\u53EF\u80FD\u4E22\u5931\uFF09\uFF1A"
            << SanitizeError(snapshot.persistence_error);
    }
    if (presentation.balance.enabled || presentation.today_spend.enabled)
    {
        tooltip << L"\r\nDeepSeek";
        tooltip << L"\r\n\u6765\u6E90\uFF1A" << (deepseek_fresh ? deepseek->latest_result.source_name : L"--");
        tooltip << L"\r\n\u65B0\u9C9C\u5EA6\uFF1A" << FormatFreshness(deepseek_fresh, deepseek != nullptr && deepseek->last_request_failed);
        tooltip << L"\r\n\u6700\u540E\u6210\u529F\uFF1A" << (deepseek == nullptr ? L"--" : FormatLastSuccess(deepseek->last_success_at_unix));
        if (deepseek_fresh)
        {
            const ProviderBalanceSnapshot& balance = *deepseek->latest_result.balance;
            tooltip << L"\r\n\u603B\u4F59\u989D\uFF1A" << FormatCurrency(balance.currency, balance.total_balance);
            tooltip << L"\r\n\u4ECA\u65E5\u6D88\u8017\uFF1A" << FormatCurrency(balance.currency, deepseek->daily_spend.today_spend);
        }
        if (deepseek_fresh && !deepseek->daily_spend.last_balance_increase_at.empty())
            tooltip << L"\r\n\u68c0\u6d4b\u5230\u4f59\u989d\u589e\u52a0\uff0c\u5df2\u4fdd\u7559\u6b64\u524d\u7684\u65e5\u6d88\u8017";
        if (deepseek != nullptr && deepseek->last_request_failed && !deepseek->last_error.empty())
        {
            tooltip << L"\r\n\u9519\u8BEF\uFF1A" << SanitizeError(deepseek->last_error);
        }
    }

    if (presentation.codex_five_hour.enabled || presentation.codex_weekly.enabled)
    {
        tooltip << L"\r\nCodex";
        tooltip << L"\r\n\u6765\u6E90\uFF1A" << (codex_fresh && !codex->latest_result.source_name.empty() ? codex->latest_result.source_name : L"--");
        tooltip << L"\r\n\u65B0\u9C9C\u5EA6\uFF1A" << FormatFreshness(codex_fresh, codex != nullptr && codex->last_request_failed);
        tooltip << L"\r\n\u6700\u540E\u6210\u529F\uFF1A" << (codex == nullptr ? L"--" : FormatLastSuccess(codex->last_success_at_unix));
        if (codex && !codex->latest_result.source_warning.empty())
            tooltip << L"\r\n\u63d0\u793a\uff1a" << SanitizeError(codex->latest_result.source_warning);
        if (codex_fresh)
        {
            tooltip << L"\r\n\u53EF\u7528\u7A97\u53E3\uFF1A";
            bool wrote_window = false;
            if (codex->latest_result.five_hour.availability == MetricAvailability::Available)
            {
                tooltip << L"5 \u5C0F\u65F6";
                wrote_window = true;
            }
            if (codex->latest_result.weekly.availability == MetricAvailability::Available)
            {
                tooltip << (wrote_window ? L"\u3001" : L"") << L"\u5468";
                wrote_window = true;
            }
            if (!wrote_window)
            {
                tooltip << L"--";
            }

            if (codex->latest_result.five_hour.availability == MetricAvailability::Available)
            {
                tooltip << L"\r\n5 \u5C0F\u65F6\u5269\u4F59\uFF1A" << codex->latest_result.five_hour.remaining_percent << L"%";
                AppendResetTime(tooltip, L"5 \u5C0F\u65F6", codex->latest_result.five_hour);
            }
            else
            {
                tooltip << L"\r\n\u5F53\u524D\u8D26\u6237\u672A\u542F\u7528\u6216\u672A\u8FD4\u56DE 5 \u5C0F\u65F6\u9650\u5236";
            }
            if (codex->latest_result.weekly.availability == MetricAvailability::Available)
            {
                tooltip << L"\r\n\u5468\u5269\u4F59\uFF1A" << codex->latest_result.weekly.remaining_percent << L"%";
                AppendResetTime(tooltip, L"\u5468", codex->latest_result.weekly);
            }
        }
        if (codex != nullptr && codex->last_request_failed && !codex->last_error.empty())
        {
            tooltip << L"\r\n\u9519\u8BEF\uFF1A" << SanitizeError(codex->last_error);
        }
    }
    if (presentation.opencode_five_hour.enabled || presentation.opencode_weekly.enabled || presentation.opencode_monthly.enabled)
    {
        tooltip << L"\r\nOpenCode Go";
        tooltip << L"\r\n\u6765\u6E90\uFF1A" << (opencode_fresh && !opencode->latest_result.source_name.empty() ? opencode->latest_result.source_name : L"--");
        tooltip << L"\r\n\u65B0\u9C9C\u5EA6\uFF1A" << FormatFreshness(opencode_fresh, opencode != nullptr && opencode->last_request_failed);
        tooltip << L"\r\n\u6700\u540E\u6210\u529F\uFF1A" << (opencode == nullptr ? L"--" : FormatLastSuccess(opencode->last_success_at_unix));
        if (opencode_fresh)
        {
            if (opencode->latest_result.five_hour.availability == MetricAvailability::Available)
            {
                tooltip << L"\r\n5 \u5C0F\u65F6\u5269\u4F59\uFF1A" << opencode->latest_result.five_hour.remaining_percent << L"%";
                AppendResetTime(tooltip, L"5 \u5C0F\u65F6", opencode->latest_result.five_hour);
            }
            if (opencode->latest_result.weekly.availability == MetricAvailability::Available)
            {
                tooltip << L"\r\n\u5468\u5269\u4F59\uFF1A" << opencode->latest_result.weekly.remaining_percent << L"%";
                AppendResetTime(tooltip, L"\u5468", opencode->latest_result.weekly);
            }
            if (opencode->latest_result.monthly.availability == MetricAvailability::Available)
            {
                tooltip << L"\r\n\u6708\u5269\u4F59\uFF1A" << opencode->latest_result.monthly.remaining_percent << L"%";
                AppendResetTime(tooltip, L"\u6708", opencode->latest_result.monthly);
            }
        }
        if (opencode != nullptr && opencode->last_request_failed && !opencode->last_error.empty())
        {
            tooltip << L"\r\n\u9519\u8BEF\uFF1A" << SanitizeError(opencode->last_error);
        }
    }
    presentation.tooltip = tooltip.str();
    return presentation;
}
