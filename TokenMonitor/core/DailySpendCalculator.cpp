#include "DailySpendCalculator.h"

#include <algorithm>

namespace
{
constexpr double kEpsilon = 0.000001;
}

DailySpendUpdateResult UpdateDailySpendState(
    const PersistedProviderState& persisted_state,
    const ProviderBalanceSnapshot& snapshot,
    const std::wstring& current_day_key,
    const std::wstring& current_timestamp)
{
    DailySpendUpdateResult result;
    result.persisted_state = persisted_state;

    if (persisted_state.last_day_key.empty() || persisted_state.last_day_key != current_day_key)
    {
        result.state.day_key = current_day_key;
        result.state.opening_balance = snapshot.total_balance;
        result.state.current_balance = snapshot.total_balance;
        result.state.today_spend = 0.0;
        result.persisted_state.last_day_key = current_day_key;
        result.persisted_state.opening_balance = snapshot.total_balance;
        result.persisted_state.last_balance_snapshot = snapshot.total_balance;
        result.persisted_state.last_balance_increase_at.clear();
        return result;
    }

    result.state.day_key = current_day_key;
    result.state.opening_balance = persisted_state.opening_balance;
    result.state.current_balance = snapshot.total_balance;
    result.persisted_state.last_day_key = current_day_key;
    result.persisted_state.last_balance_snapshot = snapshot.total_balance;

    if (snapshot.total_balance > persisted_state.opening_balance + kEpsilon)
    {
        result.balance_increased = true;
        result.state.opening_balance = snapshot.total_balance;
        result.state.current_balance = snapshot.total_balance;
        result.state.today_spend = 0.0;
        result.state.last_balance_increase_at = current_timestamp;
        result.persisted_state.opening_balance = snapshot.total_balance;
        result.persisted_state.last_balance_increase_at = current_timestamp;
        return result;
    }

    result.state.today_spend = std::max(0.0, persisted_state.opening_balance - snapshot.total_balance);
    result.persisted_state.opening_balance = persisted_state.opening_balance;
    return result;
}
