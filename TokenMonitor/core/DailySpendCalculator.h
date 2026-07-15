#pragma once

#include "ProviderTypes.h"

struct DailySpendUpdateResult
{
    DailySpendState state;
    PersistedProviderState persisted_state;
    bool balance_increased = false;
};

DailySpendUpdateResult UpdateDailySpendState(
    const PersistedProviderState& persisted_state,
    const ProviderBalanceSnapshot& snapshot,
    const std::wstring& current_day_key,
    const std::wstring& current_timestamp);
