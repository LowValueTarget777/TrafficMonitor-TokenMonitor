#pragma once

#include <map>
#include <optional>
#include <string>

enum class MetricAvailability
{
    NotProvided,
    Available,
};

struct ProviderBalanceSnapshot
{
    std::wstring currency;
    double total_balance = 0.0;
    double granted_balance = 0.0;
    double topped_up_balance = 0.0;
    bool is_available = false;
    std::wstring fetched_at;
};

struct QuotaWindowSnapshot
{
    MetricAvailability availability = MetricAvailability::NotProvided;
    int used_percent = -1;
    int remaining_percent = -1;
    int duration_minutes = 0;
    long long reset_at_unix = 0;
};

inline bool ExpireQuotaWindow(QuotaWindowSnapshot& window, long long now_unix)
{
    if (window.availability == MetricAvailability::Available &&
        window.reset_at_unix > 0 && window.reset_at_unix <= now_unix)
    {
        window = {};
        return true;
    }
    return false;
}

struct DailySpendState
{
    std::wstring day_key;
    double opening_balance = 0.0;
    double current_balance = 0.0;
    double today_spend = 0.0;
    std::wstring last_balance_increase_at;
};

struct PersistedProviderState
{
    std::wstring currency;
    std::wstring last_day_key;
    double opening_balance = 0.0;
    double last_balance_snapshot = 0.0;
    std::wstring last_balance_increase_at;
};

struct PersistedPluginState
{
    std::map<std::wstring, PersistedProviderState> provider_states;
};

struct ProviderPollResult
{
    bool success = false;
    std::optional<ProviderBalanceSnapshot> balance;
    QuotaWindowSnapshot five_hour;
    QuotaWindowSnapshot weekly;
    QuotaWindowSnapshot monthly;
    std::wstring source_name;
    std::wstring source_warning;
    long long fetched_at_unix = 0;
    std::wstring error_message;
};

class IProviderAdapter
{
public:
    virtual ~IProviderAdapter() = default;
    virtual ProviderPollResult Poll() = 0;
};

struct ProviderRuntimeSnapshot
{
    ProviderPollResult latest_result;
    bool has_success = false;
    bool last_request_failed = false;
    bool is_stale = true;
    bool balance_increase_detected = false;
    long long last_success_at_unix = 0;
    std::wstring last_error;
    long long next_refresh_at_unix = 0;
    bool refreshing = false;
    DailySpendState daily_spend;
};

struct RuntimeSnapshot
{
    std::wstring persistence_error;
    std::map<std::wstring, ProviderRuntimeSnapshot> providers;
};

inline const ProviderRuntimeSnapshot* FindProviderRuntimeSnapshot(const RuntimeSnapshot& snapshot, const std::wstring& provider_id)
{
    const auto found = snapshot.providers.find(provider_id);
    return found == snapshot.providers.end() ? nullptr : &found->second;
}

inline ProviderRuntimeSnapshot* FindProviderRuntimeSnapshot(RuntimeSnapshot& snapshot, const std::wstring& provider_id)
{
    const auto found = snapshot.providers.find(provider_id);
    return found == snapshot.providers.end() ? nullptr : &found->second;
}
