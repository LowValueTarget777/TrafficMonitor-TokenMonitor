#include "ProviderMonitorService.h"

#include "ConfigStore.h"
#include "DailySpendCalculator.h"
#include "../util/TimeUtils.h"

#include <algorithm>
#include <chrono>
#include <exception>
#include <set>
#include <utility>

namespace
{
long long CurrentUnixTime()
{
    return std::chrono::duration_cast<std::chrono::seconds>(Now().time_since_epoch()).count();
}

int NormalizeRuntimeRefreshSeconds(int refresh_seconds)
{
    return (std::max)(1, refresh_seconds);
}

void MergeCurrentProviderStates(
    const PersistedPluginState& current_state,
    PersistedPluginState* incoming_state)
{
    for (const auto& [provider_id, provider_state] : current_state.provider_states)
    {
        incoming_state->provider_states[provider_id] = provider_state;
    }

}
}

ProviderMonitorService::ProviderMonitorService()
    : ProviderMonitorService(GetSupportedProviderDefinitions())
{
}

ProviderMonitorService::ProviderMonitorService(
    std::vector<ProviderDefinition> provider_definitions,
    ProviderMonitorClock clock)
    : provider_definitions_(std::move(provider_definitions))
    , clock_(std::move(clock))
{
    if (!clock_)
    {
        clock_ = CurrentUnixTime;
    }
}

ProviderMonitorService::~ProviderMonitorService()
{
    Stop();
}

void ProviderMonitorService::SetConfigPath(const std::wstring& config_path)
{
    std::lock_guard<std::mutex> lock(mutex_);
    config_path_ = config_path;
}

void ProviderMonitorService::ApplyConfiguration(const LoadedConfiguration& configuration)
{
    {
        std::lock_guard<std::mutex> lock(mutex_);
        LoadedConfiguration merged_configuration = configuration;
        MergeCurrentProviderStates(configuration_.persisted_state, &merged_configuration.persisted_state);
        configuration_ = std::move(merged_configuration);
        ++configuration_generation_;
        adapters_dirty_ = true;
        refresh_requested_ = true;
    }

    PersistConfigurationIfPossible();
    wake_signal_.notify_all();
}

LoadedConfiguration ProviderMonitorService::GetConfiguration() const
{
    std::lock_guard<std::mutex> lock(mutex_);
    return configuration_;
}

RuntimeSnapshot ProviderMonitorService::GetSnapshot() const
{
    std::lock_guard<std::mutex> lock(mutex_);
    return runtime_snapshot_;
}

void ProviderMonitorService::Start()
{
    std::lock_guard<std::mutex> lock(mutex_);
    if (started_)
    {
        return;
    }

    started_ = true;
    stop_requested_ = false;
    refresh_requested_ = true;
    adapters_dirty_ = true;
    worker_thread_ = std::thread(&ProviderMonitorService::WorkerMain, this);
}

void ProviderMonitorService::Stop()
{
    {
        std::lock_guard<std::mutex> lock(mutex_);
        if (!started_)
        {
            return;
        }
        stop_requested_ = true;
    }

    wake_signal_.notify_all();
    if (worker_thread_.joinable())
    {
        worker_thread_.join();
    }

    for (PollJob& job : poll_jobs_)
    {
        if (job.thread.joinable())
        {
            job.thread.join();
        }
    }

    std::lock_guard<std::mutex> lock(mutex_);
    poll_jobs_.clear();
    active_providers_.clear();
    started_ = false;
    stop_requested_ = false;
}

void ProviderMonitorService::RequestImmediateRefresh()
{
    {
        std::lock_guard<std::mutex> lock(mutex_);
        refresh_requested_ = true;
    }
    wake_signal_.notify_all();
}

std::map<std::wstring, ProviderMonitorService::ActiveProvider> ProviderMonitorService::BuildActiveProviders(
    const LoadedConfiguration& configuration) const
{
    std::map<std::wstring, ActiveProvider> active_providers;
    const auto now = std::chrono::steady_clock::now();
    for (const ProviderDefinition& definition : provider_definitions_)
    {
        const ProviderSettingsEntry* settings = configuration.settings.FindProviderSettingsEntry(definition.id);
        if (settings == nullptr || !HasAnyEnabledProviderItem(definition, *settings))
        {
            continue;
        }

        ActiveProvider active;
        active.settings = *settings;
        active.refresh_seconds = ResolveProviderRefreshSeconds(definition, *settings);
        active.next_due = now;
        if (definition.factory == nullptr)
        {
            active.factory_error = L"Provider adapter factory is unavailable.";
        }
        else
        {
            try
            {
                std::unique_ptr<IProviderAdapter> adapter = definition.factory(active.settings, &active.factory_error);
                active.adapter = std::shared_ptr<IProviderAdapter>(std::move(adapter));
            }
            catch (...)
            {
                active.factory_error = L"Provider adapter creation failed unexpectedly.";
            }
            if (!active.adapter && active.factory_error.empty())
            {
                active.factory_error = L"Unable to create the provider adapter.";
            }
        }
        active_providers.emplace(definition.id, std::move(active));
    }
    return active_providers;
}

void ProviderMonitorService::WorkerMain()
{
    std::unique_lock<std::mutex> lock(mutex_);
    while (!stop_requested_)
    {
        ReapCompletedPollJobs(lock);
        if (stop_requested_)
        {
            break;
        }

        if (adapters_dirty_)
        {
            const LoadedConfiguration configuration_copy = configuration_;
            const unsigned long long generation = configuration_generation_;
            lock.unlock();
            auto rebuilt_providers = BuildActiveProviders(configuration_copy);
            lock.lock();
            if (generation != configuration_generation_)
            {
                continue;
            }

            active_providers_ = std::move(rebuilt_providers);
            for (auto& [provider_id, active] : active_providers_)
            {
                active.generation = generation;
            }
            adapters_dirty_ = false;
            std::set<std::wstring> active_ids;
            for (const auto& [provider_id, active] : active_providers_)
            {
                active_ids.insert(provider_id);
            }
            for (auto snapshot = runtime_snapshot_.providers.begin(); snapshot != runtime_snapshot_.providers.end();)
            {
                if (active_ids.find(snapshot->first) == active_ids.end())
                {
                    snapshot = runtime_snapshot_.providers.erase(snapshot);
                }
                else
                {
                    ++snapshot;
                }
            }
        }

        const bool force_refresh = refresh_requested_;
        refresh_requested_ = false;
        const auto now = std::chrono::steady_clock::now();
        std::vector<std::wstring> due_provider_ids;
        auto next_due = std::chrono::steady_clock::time_point::max();
        for (auto& [provider_id, active] : active_providers_)
        {
            if (active.in_flight)
            {
                if (force_refresh)
                {
                    active.next_due = now;
                }
                continue;
            }
            if (force_refresh || active.next_due <= now)
            {
                due_provider_ids.push_back(provider_id);
            }
            else
            {
                next_due = (std::min)(next_due, active.next_due);
            }
        }

        if (due_provider_ids.empty())
        {
            if (next_due == std::chrono::steady_clock::time_point::max())
            {
                wake_signal_.wait(lock);
            }
            else
            {
                wake_signal_.wait_until(lock, next_due);
            }
            continue;
        }

        for (const std::wstring& provider_id : due_provider_ids)
        {
            auto active = active_providers_.find(provider_id);
            if (active == active_providers_.end())
            {
                continue;
            }

            const int refresh_seconds = NormalizeRuntimeRefreshSeconds(active->second.refresh_seconds);
            active->second.next_due = std::chrono::steady_clock::now() + std::chrono::seconds(refresh_seconds);
            StartPollJob(provider_id, active->second);
        }
    }
}

void ProviderMonitorService::StartPollJob(const std::wstring& provider_id, ActiveProvider& active)
{
    const std::shared_ptr<IProviderAdapter> adapter = active.adapter;
    const std::wstring factory_error = active.factory_error;
    const unsigned long long generation = active.generation;
    const int refresh_seconds = NormalizeRuntimeRefreshSeconds(active.refresh_seconds);
    const auto completed = std::make_shared<std::atomic<bool>>(false);
    active.in_flight = true;

    PollJob job;
    job.completed = completed;
    job.thread = std::thread([this, provider_id, adapter, factory_error, generation, refresh_seconds, completed]() {
        ProviderPollResult result;
        if (!adapter)
        {
            result.error_message = factory_error;
        }
        else
        {
            try
            {
                result = adapter->Poll();
            }
            catch (...)
            {
                result.error_message = L"Provider poll failed unexpectedly.";
            }
        }

        const bool result_has_persisted_state = result.success && result.balance.has_value();
        bool should_persist = false;
        {
            std::lock_guard<std::mutex> lock(mutex_);
            auto active_provider = active_providers_.find(provider_id);
            if (!stop_requested_ && generation == configuration_generation_ &&
                active_provider != active_providers_.end() && active_provider->second.generation == generation)
            {
                active_provider->second.in_flight = false;
                ApplyPollResult(provider_id, refresh_seconds, std::move(result));
                should_persist = result_has_persisted_state;
            }
        }

        if (should_persist)
        {
            PersistConfigurationIfPossible();
        }
        completed->store(true);
        wake_signal_.notify_all();
    });
    poll_jobs_.push_back(std::move(job));
}

void ProviderMonitorService::ReapCompletedPollJobs(std::unique_lock<std::mutex>& lock)
{
    std::vector<std::thread> completed_threads;
    for (auto job = poll_jobs_.begin(); job != poll_jobs_.end();)
    {
        if (job->completed->load())
        {
            completed_threads.push_back(std::move(job->thread));
            job = poll_jobs_.erase(job);
        }
        else
        {
            ++job;
        }
    }

    lock.unlock();
    for (std::thread& thread : completed_threads)
    {
        if (thread.joinable())
        {
            thread.join();
        }
    }
    lock.lock();
}

void ProviderMonitorService::ApplyPollResult(const std::wstring& provider_id, int refresh_seconds, ProviderPollResult result)
{
    ProviderRuntimeSnapshot& runtime = runtime_snapshot_.providers[provider_id];
    const long long now_unix = clock_();
    if (result.success)
    {
        runtime.latest_result = std::move(result);
        runtime.has_success = true;
        runtime.last_request_failed = false;
        runtime.is_stale = false;
        runtime.last_error.clear();
        runtime.last_success_at_unix = runtime.latest_result.fetched_at_unix > 0
            ? runtime.latest_result.fetched_at_unix
            : now_unix;
        runtime.balance_increase_detected = false;

        if (runtime.latest_result.balance.has_value())
        {
            PersistedProviderState& persisted_state = configuration_.persisted_state.provider_states[provider_id];
            const ProviderBalanceSnapshot& balance = *runtime.latest_result.balance;
            const DailySpendUpdateResult daily_update = UpdateDailySpendState(
                persisted_state,
                balance,
                CurrentLocalDayKey(),
                balance.fetched_at);
            persisted_state = daily_update.persisted_state;
            runtime.daily_spend = daily_update.state;
            runtime.balance_increase_detected = daily_update.balance_increased;
        }
    }
    else
    {
        runtime.last_request_failed = true;
        runtime.last_error = result.error_message.empty() ? L"Provider poll failed." : result.error_message;
        runtime.balance_increase_detected = false;
        if (!runtime.has_success)
        {
            runtime.latest_result = std::move(result);
            runtime.is_stale = true;
        }
        else
        {
            runtime.latest_result.success = false;
            runtime.latest_result.error_message = runtime.last_error;
            const long long stale_after_seconds = (std::max)(3LL * refresh_seconds, 300LL);
            runtime.is_stale = now_unix - runtime.last_success_at_unix > stale_after_seconds;
            if (runtime.is_stale)
            {
                runtime.has_success = false;
                runtime.latest_result.balance.reset();
                runtime.latest_result.five_hour = QuotaWindowSnapshot{};
                runtime.latest_result.weekly = QuotaWindowSnapshot{};
            }
        }
    }
}

void ProviderMonitorService::PersistConfigurationIfPossible()
{
    std::lock_guard<std::mutex> persistence_lock(persistence_mutex_);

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
