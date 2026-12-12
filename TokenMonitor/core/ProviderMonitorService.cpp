#include "ProviderMonitorService.h"

#include "ConfigStore.h"
#include "DailySpendCalculator.h"
#include "../util/TimeUtils.h"
#include "../util/SecurityUtils.h"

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

bool ExpireSnapshot(ProviderRuntimeSnapshot& runtime, int refresh_seconds, long long now_unix)
{
    if (!runtime.has_success)
        return false;
    if (runtime.last_success_at_unix <= 0 || now_unix - runtime.last_success_at_unix >
        (std::max)(3LL * refresh_seconds, 300LL))
    {
        runtime.is_stale = true;
        runtime.has_success = false;
        runtime.latest_result.success = false;
        runtime.latest_result.balance.reset();
        runtime.latest_result.five_hour = {};
        runtime.latest_result.weekly = {};
        runtime.latest_result.monthly = {};
        return true;
    }
    auto& result = runtime.latest_result;
    bool changed = ExpireQuotaWindow(result.five_hour, now_unix);
    changed |= ExpireQuotaWindow(result.weekly, now_unix);
    changed |= ExpireQuotaWindow(result.monthly, now_unix);
    return changed;
}

bool SameConnection(const ProviderSettingsEntry& left, const ProviderSettingsEntry& right)
{
    return left.refresh_seconds == right.refresh_seconds && left.source_mode == right.source_mode &&
        left.cli_path == right.cli_path && left.currency_preference == right.currency_preference &&
        left.api_key_encrypted == right.api_key_encrypted;
}

ProviderPollResult PollAdapter(const ProviderDefinition& definition, const ProviderSettingsEntry& settings,
    std::unique_ptr<IProviderAdapter>& adapter)
{
    ProviderPollResult result;
    try
    {
        if (!adapter && definition.factory)
            adapter = definition.factory(settings, &result.error_message);
        if (adapter)
            return adapter->Poll();
        if (result.error_message.empty())
            result.error_message = L"\u65e0\u6cd5\u521b\u5efa\u4f9b\u5e94\u5546\u8fde\u63a5";
    }
    catch (...)
    {
        adapter.reset();
        result.error_message = L"\u67e5\u8be2\u5f02\u5e38\uff0c\u8bf7\u68c0\u67e5\u8bbe\u7f6e\u540e\u91cd\u8bd5";
    }
    return result;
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

bool ProviderMonitorService::ApplyConfiguration(const LoadedConfiguration& configuration, std::wstring* error_message)
{
    {
        std::lock_guard<std::mutex> lock(mutex_);
        LoadedConfiguration merged_configuration = configuration;
        for (const auto& previous : configuration_.settings.providers)
        {
            const auto* incoming = configuration.settings.FindProviderSettingsEntry(previous.id);
            if (incoming == nullptr || incoming->currency_preference != previous.currency_preference ||
                !EncryptedStringsHaveSamePlaintext(previous.api_key_encrypted, incoming->api_key_encrypted))
            {
                merged_configuration.persisted_state.provider_states.erase(previous.id);
                runtime_snapshot_.providers.erase(previous.id);
                continue;
            }
            merged_configuration.settings.EnsureProviderSettingsEntry(previous.id).api_key_encrypted = previous.api_key_encrypted;
            if (incoming->source_mode != previous.source_mode || incoming->cli_path != previous.cli_path ||
                incoming->enabled_item_ids.empty())
                runtime_snapshot_.providers.erase(previous.id);
            const auto state = configuration_.persisted_state.provider_states.find(previous.id);
            if (state != configuration_.persisted_state.provider_states.end())
            {
                merged_configuration.persisted_state.provider_states[previous.id] = state->second;
            }
        }
        configuration_ = std::move(merged_configuration);
        ++configuration_generation_;
        ++presentation_revision_;
        refresh_requested_.clear();
    }

    const bool saved = PersistConfigurationIfPossible(error_message);
    wake_signal_.notify_all();
    return saved;
}

LoadedConfiguration ProviderMonitorService::GetConfiguration() const
{
    std::lock_guard<std::mutex> lock(mutex_);
    return configuration_;
}

void ProviderMonitorService::ExpireLocked(long long now_unix) const
{
    for (const auto& definition : provider_definitions_)
    {
        const auto* settings = configuration_.settings.FindProviderSettingsEntry(definition.id);
        auto* runtime = FindProviderRuntimeSnapshot(runtime_snapshot_, definition.id);
        if (settings && runtime && ExpireSnapshot(*runtime, ResolveProviderRefreshSeconds(definition, *settings), now_unix))
            ++presentation_revision_;
    }
}

RuntimeSnapshot ProviderMonitorService::GetSnapshot() const
{
    std::lock_guard<std::mutex> lock(mutex_);
    ExpireLocked(clock_());
    return runtime_snapshot_;
}

bool ProviderMonitorService::ReadPresentationIfChanged(unsigned long long* revision, RuntimeSnapshot* snapshot,
    PluginSettings* settings)
{
    std::lock_guard<std::mutex> lock(mutex_);
    ExpireLocked(clock_());
    if (*revision == presentation_revision_)
        return false;
    *snapshot = runtime_snapshot_;
    *settings = configuration_.settings;
    *revision = presentation_revision_;
    return true;
}

void ProviderMonitorService::Start()
{
    std::lock_guard<std::mutex> lock(mutex_);
    if (started_)
        return;
    started_ = true;
    stop_requested_ = false;
    workers_.reserve(provider_definitions_.size());
    for (const auto& definition : provider_definitions_)
        workers_.emplace_back(&ProviderMonitorService::WorkerMain, this, std::cref(definition));
}

void ProviderMonitorService::Stop()
{
    {
        std::lock_guard<std::mutex> lock(mutex_);
        if (!started_)
            return;
        stop_requested_ = true;
    }
    wake_signal_.notify_all();
    for (auto& worker : workers_)
        if (worker.joinable())
            worker.join();
    std::lock_guard<std::mutex> lock(mutex_);
    workers_.clear();
    probes_.clear();
    started_ = false;
}

void ProviderMonitorService::RequestImmediateRefresh(const std::wstring& provider_id)
{
    {
        std::lock_guard<std::mutex> lock(mutex_);
        for (const auto& definition : provider_definitions_)
            if (provider_id.empty() || provider_id == definition.id)
                refresh_requested_.insert(definition.id);
    }
    wake_signal_.notify_all();
}

std::future<ProviderPollResult> ProviderMonitorService::TestConnection(ProviderSettingsEntry settings)
{
    Probe probe;
    auto future = probe.result.get_future();
    const auto id = settings.id;
    std::lock_guard<std::mutex> lock(mutex_);
    const bool known = std::any_of(provider_definitions_.begin(), provider_definitions_.end(),
        [&](const auto& definition) { return definition.id == id; });
    if (!known || !started_ || stop_requested_ || probes_.count(id) ||
        (id == kCodexProviderId && settings.source_mode == kCodexSourceModeOff))
    {
        ProviderPollResult result;
        result.error_message = L"\u670d\u52a1\u5df2\u5173\u95ed\u6216\u6709\u6d4b\u8bd5\u6b63\u5728\u7b49\u5f85";
        probe.result.set_value(std::move(result));
        return future;
    }
    probe.settings = std::move(settings);
    probes_.emplace(id, std::move(probe));
    wake_signal_.notify_all();
    return future;
}

void ProviderMonitorService::WorkerMain(const ProviderDefinition& definition)
{
    using Clock = std::chrono::steady_clock;
    const auto& id = definition.id;
    std::unique_ptr<IProviderAdapter> adapter;
    std::optional<unsigned long long> generation;
    ProviderSettingsEntry settings;
    bool enabled = false;
    int interval = 30;
    auto due = Clock::now();
    std::unique_lock<std::mutex> lock(mutex_);
    while (!stop_requested_)
    {
        if (generation != configuration_generation_)
        {
            generation = configuration_generation_;
            const auto* entry = configuration_.settings.FindProviderSettingsEntry(id);
            const bool was_enabled = enabled;
            enabled = entry && HasAnyEnabledProviderItem(definition, *entry);
            if (enabled && was_enabled && adapter && SameConnection(settings, *entry))
            {
                settings = *entry;
                if (auto* previous = FindProviderRuntimeSnapshot(runtime_snapshot_, id))
                    previous->refreshing = false;
                continue;
            }
            if (enabled)
            {
                settings = *entry;
                interval = ResolveProviderRefreshSeconds(definition, settings);
                due = Clock::now();
            }
            else
            {
                runtime_snapshot_.providers.erase(id);
                refresh_requested_.erase(id);
            }
            // Closing the CLI process may wait for it to exit. Never hold the UI lock here.
            lock.unlock();
            adapter.reset();
            lock.lock();
            continue;
        }
        if (auto pending = probes_.extract(id); pending)
        {
            lock.unlock();
            auto& probe = pending.mapped();
            std::unique_ptr<IProviderAdapter> temporary;
            auto result = PollAdapter(definition, probe.settings, temporary);
            temporary.reset();
            probe.result.set_value(std::move(result));
            lock.lock();
            continue;
        }
        if (!enabled)
        {
            wake_signal_.wait(lock);
            continue;
        }
        if (!refresh_requested_.erase(id) && Clock::now() < due)
        {
            wake_signal_.wait_until(lock, due);
            continue;
        }
        if (auto* previous = FindProviderRuntimeSnapshot(runtime_snapshot_, id))
            previous->refreshing = true;
        lock.unlock();
        auto result = PollAdapter(definition, settings, adapter);
        lock.lock();
        if (stop_requested_)
            break;
        if (generation != configuration_generation_)
        {
            const auto* current = configuration_.settings.FindProviderSettingsEntry(id);
            if (!current || !HasAnyEnabledProviderItem(definition, *current) || !SameConnection(settings, *current))
                continue;
        }
        const bool changed = ApplyPollResult(id, interval, std::move(result));
        auto& runtime = runtime_snapshot_.providers.at(id);
        runtime.refreshing = false;
        runtime.next_refresh_at_unix = clock_() + interval;
        due = Clock::now() + std::chrono::seconds(interval);
        ++presentation_revision_;
        if (changed || !runtime_snapshot_.persistence_error.empty())
        {
            lock.unlock();
            PersistConfigurationIfPossible();
            lock.lock();
        }
    }
}

bool ProviderMonitorService::ApplyPollResult(const std::wstring& provider_id, int refresh_seconds, ProviderPollResult result)
{
    ProviderRuntimeSnapshot& runtime = runtime_snapshot_.providers[provider_id];
    const long long now_unix = clock_();
    if (result.success && runtime.has_success && !result.source_warning.empty() &&
        result.fetched_at_unix < runtime.last_success_at_unix)
    {
        // A fallback event predating the cached RPC snapshot must not rewind the taskbar.
        result.success = false;
        result.error_message = result.source_warning + L"\uff0c\u672c\u5730\u8bb0\u5f55\u65e9\u4e8e\u4e0a\u6b21\u6210\u529f\u65f6\u95f4";
    }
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
            const auto& next = daily_update.persisted_state;
            const bool changed = persisted_state.last_day_key != next.last_day_key ||
                persisted_state.currency != next.currency || persisted_state.opening_balance != next.opening_balance ||
                persisted_state.last_balance_snapshot != next.last_balance_snapshot ||
                persisted_state.last_balance_increase_at != next.last_balance_increase_at;
            persisted_state = next;
            runtime.daily_spend = daily_update.state;
            runtime.balance_increase_detected = daily_update.balance_increased;
            return changed;
        }
    }
    else
    {
        runtime.last_request_failed = true;
        runtime.last_error = result.error_message.empty() ? L"\u5237\u65b0\u5931\u8d25" : result.error_message;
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
            ExpireSnapshot(runtime, refresh_seconds, now_unix);
        }
    }
    return false;
}

bool ProviderMonitorService::PersistConfigurationIfPossible(std::wstring* error_message)
{
    std::lock_guard<std::mutex> persistence_lock(persistence_mutex_);

    LoadedConfiguration configuration_to_save;
    std::wstring config_path;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        configuration_to_save = configuration_;
        config_path = config_path_;
    }

    std::wstring save_error;
    bool saved = false;
    try
    {
        saved = SaveConfiguration(config_path, configuration_to_save, &save_error);
    }
    catch (...)
    {
        save_error = L"\u4fdd\u5b58\u914d\u7f6e\u6587\u4ef6\u5931\u8d25";
    }
    {
        std::lock_guard<std::mutex> lock(mutex_);
        if (runtime_snapshot_.persistence_error != save_error)
            ++presentation_revision_;
        runtime_snapshot_.persistence_error = saved ? L"" : save_error;
    }
    if (error_message != nullptr)
    {
        *error_message = saved ? L"" : save_error;
    }
    return saved;
}
