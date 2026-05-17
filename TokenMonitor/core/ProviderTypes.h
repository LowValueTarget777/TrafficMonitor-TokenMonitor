#pragma once

#include <string>

struct ProviderBalanceSnapshot
{
    std::wstring currency;
    double total_balance = 0.0;
    double granted_balance = 0.0;
    double topped_up_balance = 0.0;
    bool is_available = false;
    std::wstring fetched_at;
};

struct DailySpendState
{
    std::wstring day_key;
    double opening_balance = 0.0;
    double current_balance = 0.0;
    double today_spend = 0.0;
    std::wstring last_balance_increase_at;
};

struct MonthlySpendState
{
    std::wstring month_key;
    double opening_balance = 0.0;
    double current_balance = 0.0;
    double month_spend = 0.0;
    std::wstring last_balance_increase_at;
};

struct PersistedPluginState
{
    std::wstring last_day_key;
    double opening_balance = 0.0;
    std::wstring last_month_key;
    double month_opening_balance = 0.0;
    double last_balance_snapshot = 0.0;
};

struct ProviderPollResult
{
    bool success = false;
    ProviderBalanceSnapshot snapshot;
    std::wstring error_message;
};

class IUsageSource
{
public:
    virtual ~IUsageSource() = default;
    virtual bool SupportsExactUsage() const = 0;
};

class IProviderAdapter : public IUsageSource
{
public:
    ~IProviderAdapter() override = default;
    virtual ProviderPollResult PollBalance() = 0;
};

struct RuntimeSnapshot
{
    bool has_success = false;
    bool last_request_failed = false;
    bool is_stale = true;
    bool balance_increase_detected = false;
    ProviderBalanceSnapshot balance;
    DailySpendState daily_spend;
    MonthlySpendState monthly_spend;
    std::wstring last_error;
    std::wstring last_success_at;
};
