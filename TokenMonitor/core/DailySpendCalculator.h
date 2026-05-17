#pragma once

#include "ProviderTypes.h"

struct DailySpendUpdateResult
{
    DailySpendState state;
    PersistedPluginState persisted_state;
    bool balance_increased = false;
};

struct MonthlySpendUpdateResult
{
    MonthlySpendState state;
    PersistedPluginState persisted_state;
    bool balance_increased = false;
};

DailySpendUpdateResult UpdateDailySpendState(
    const PersistedPluginState& persisted_state,
    const ProviderBalanceSnapshot& snapshot,
    const std::wstring& current_day_key,
    const std::wstring& current_timestamp);

MonthlySpendUpdateResult UpdateMonthlySpendState(
    const PersistedPluginState& persisted_state,
    const ProviderBalanceSnapshot& snapshot,
    const std::wstring& current_month_key,
    const std::wstring& current_timestamp);
