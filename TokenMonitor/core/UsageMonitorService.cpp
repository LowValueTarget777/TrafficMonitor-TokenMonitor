#include "UsageMonitorService.h"

#include "ConfigStore.h"
#include "DailySpendCalculator.h"
#include "ProviderCatalog.h"
#include "../providers/deepseek/DeepSeekProvider.h"
#include "../util/SecurityUtils.h"
#include "../util/TimeUtils.h"

#include <algorithm>
#include <cwchar>

namespace
{
std::unique_ptr<IProviderAdapter> CreateDefaultProvider(const PluginSettings& settings, std::wstring* error_message)
{
    const ProviderDefinition* provider_definition = FindProviderDefinition(settings.provider);
    if (provider_definition == nullptr)
    {
        if (error_message != nullptr)
        {
            *error_message = L"Unsupported AI provider.";
        }
        return nullptr;
    }

    if (!provider_definition->supports_remote_balance)
    {
        if (error_message != nullptr)
        {
            error_message->clear();
        }
        return nullptr;
    }

    std::wstring api_key_plaintext;
    if (!DecryptStringForCurrentUser(settings.api_key_encrypted, &api_key_plaintext, error_message))
    {
        return nullptr;
    }

    if (api_key_plaintext.empty())
    {
        if (error_message != nullptr)
        {
            *error_message = L"Please configure an API key for " + provider_definition->display_name + L" first.";
        }
        return nullptr;
    }

    if (_wcsicmp(provider_definition->id.c_str(), L"deepseek") == 0)
    {
        return std::make_unique<DeepSeekProvider>(api_key_plaintext, settings.currency_preference);
    }

    if (error_message != nullptr)
    {
        *error_message = provider_definition->display_name + L" is registered but not implemented yet.";
    }
    return nullptr;
}
}

UsageMonitorService::UsageMonitorService(ProviderFactory provider_factory)
    : provider_factory_(std::move(provider_factory))
{
    if (!provider_factory_)
    {
        provider_factory_ = CreateDefaultProvider;
    }
}

UsageMonitorService::~UsageMonitorService()
{
    Stop();
}

void UsageMonitorService::SetConfigPath(const std::wstring& config_path)
{
    std::lock_guard<std::mutex> lock(mutex_);
    config_path_ = config_path;
}

void UsageMonitorService::ApplyConfiguration(const LoadedConfiguration& configuration)
{
    LoadedConfiguration configuration_to_save;
    std::wstring config_path;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        configuration_ = configuration;
        configuration_.settings.provider = NormalizeProviderId(configuration_.settings.provider);
        if (configuration_.settings.refresh_seconds < 5)
        {
            configuration_.settings.refresh_seconds = 30;
        }
        if (configuration_.settings.codex_official_refresh_seconds < 60)
        {
            configuration_.settings.codex_official_refresh_seconds = kDefaultCodexOfficialRefreshSeconds;
        }
        if (configuration_.settings.codex_official_refresh_seconds > 3600)
        {
            configuration_.settings.codex_official_refresh_seconds = 3600;
        }
        if (configuration_.settings.currency_preference.empty())
        {
            configuration_.settings.currency_preference = L"CNY";
        }
        refresh_requested_ = true;
        configuration_to_save = configuration_;
        config_path = config_path_;
    }

    if (!config_path.empty())
    {
        SaveConfiguration(config_path, configuration_to_save, nullptr);
    }

    wake_signal_.notify_all();
}

LoadedConfiguration UsageMonitorService::GetConfiguration() const
{
    std::lock_guard<std::mutex> lock(mutex_);
    return configuration_;
}

RuntimeSnapshot UsageMonitorService::GetSnapshot() const
{
    std::lock_guard<std::mutex> lock(mutex_);
    return runtime_snapshot_;
}

void UsageMonitorService::Start()
{
    std::lock_guard<std::mutex> lock(mutex_);
    if (started_)
    {
        return;
    }

    started_ = true;
    stop_requested_ = false;
    refresh_requested_ = true;
    worker_thread_ = std::thread(&UsageMonitorService::WorkerMain, this);
}

void UsageMonitorService::Stop()
{
    {
        std::lock_guard<std::mutex> lock(mutex_);
        if (!started_)
        {
            return;
        }
        stop_requested_ = true;
        refresh_requested_ = true;
    }

    wake_signal_.notify_all();
    if (worker_thread_.joinable())
    {
        worker_thread_.join();
    }

    std::lock_guard<std::mutex> lock(mutex_);
    started_ = false;
    stop_requested_ = false;
}

void UsageMonitorService::RequestImmediateRefresh()
{
    {
        std::lock_guard<std::mutex> lock(mutex_);
        refresh_requested_ = true;
    }
    wake_signal_.notify_all();
}

void UsageMonitorService::WorkerMain()
{
    std::unique_lock<std::mutex> lock(mutex_);
    while (!stop_requested_)
    {
        if (!refresh_requested_)
        {
            const int refresh_seconds = std::max(5, configuration_.settings.refresh_seconds);
            wake_signal_.wait_for(
                lock,
                std::chrono::seconds(refresh_seconds),
                [this]() { return stop_requested_ || refresh_requested_; });
        }

        if (stop_requested_)
        {
            break;
        }

        refresh_requested_ = false;
        lock.unlock();
        PollOnce();
        lock.lock();
    }
}

void UsageMonitorService::PollOnce()
{
    LoadedConfiguration configuration_copy;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        configuration_copy = configuration_;
    }

    const std::wstring balance_provider_id = ResolveBalanceProviderId(configuration_copy.settings);
    if (balance_provider_id.empty())
    {
        std::lock_guard<std::mutex> lock(mutex_);
        runtime_snapshot_ = RuntimeSnapshot{};
        runtime_snapshot_.is_stale = false;
        last_success_time_ = std::chrono::system_clock::time_point{};
        return;
    }

    const ProviderDefinition* provider_definition = FindProviderDefinition(balance_provider_id);
    if (provider_definition == nullptr)
    {
        HandleFailure(L"Unsupported AI provider.");
        return;
    }

    PluginSettings balance_settings = configuration_copy.settings;
    balance_settings.provider = balance_provider_id;

    std::wstring factory_error;
    std::unique_ptr<IProviderAdapter> provider = provider_factory_(balance_settings, &factory_error);
    if (!provider)
    {
        HandleFailure(factory_error.empty() ? L"Unable to create the provider." : factory_error);
        return;
    }

    const ProviderPollResult poll_result = provider->PollBalance();
    if (!poll_result.success)
    {
        const std::wstring provider_name = provider_definition == nullptr ? L"selected provider" : provider_definition->display_name;
        HandleFailure(poll_result.error_message.empty() ? L"Failed to fetch the " + provider_name + L" balance." : poll_result.error_message);
        return;
    }

    const std::wstring current_day_key = CurrentLocalDayKey();
    const std::wstring current_month_key = CurrentLocalMonthKey();
    const DailySpendUpdateResult daily_spend_update = UpdateDailySpendState(
        configuration_copy.persisted_state,
        poll_result.snapshot,
        current_day_key,
        poll_result.snapshot.fetched_at);
    const MonthlySpendUpdateResult monthly_spend_update = UpdateMonthlySpendState(
        daily_spend_update.persisted_state,
        poll_result.snapshot,
        current_month_key,
        poll_result.snapshot.fetched_at);

    {
        std::lock_guard<std::mutex> lock(mutex_);
        configuration_.persisted_state = monthly_spend_update.persisted_state;
        runtime_snapshot_.has_success = true;
        runtime_snapshot_.last_request_failed = false;
        runtime_snapshot_.is_stale = false;
        runtime_snapshot_.balance_increase_detected = daily_spend_update.balance_increased || monthly_spend_update.balance_increased;
        runtime_snapshot_.balance = poll_result.snapshot;
        runtime_snapshot_.daily_spend = daily_spend_update.state;
        runtime_snapshot_.monthly_spend = monthly_spend_update.state;
        runtime_snapshot_.last_error.clear();
        runtime_snapshot_.last_success_at = poll_result.snapshot.fetched_at;
        last_success_time_ = Now();
    }

    PersistConfigurationIfPossible();
}

void UsageMonitorService::HandleFailure(const std::wstring& error_message)
{
    std::lock_guard<std::mutex> lock(mutex_);
    runtime_snapshot_.last_request_failed = true;
    runtime_snapshot_.last_error = error_message;
    runtime_snapshot_.balance_increase_detected = false;
    if (runtime_snapshot_.has_success)
    {
        runtime_snapshot_.is_stale = IsStale(last_success_time_, configuration_.settings.refresh_seconds);
    }
    else
    {
        runtime_snapshot_.is_stale = true;
    }
}

void UsageMonitorService::PersistConfigurationIfPossible()
{
    LoadedConfiguration configuration_to_save;
    std::wstring config_path;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        configuration_to_save = configuration_;
        config_path = config_path_;
    }

    if (!config_path.empty())
    {
        SaveConfiguration(config_path, configuration_to_save, nullptr);
    }
}
