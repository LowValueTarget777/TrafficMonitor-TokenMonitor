#pragma once

#include "PluginSettings.h"
#include "ProviderCatalog.h"

#include <chrono>
#include <atomic>
#include <condition_variable>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <thread>
#include <vector>

using ProviderMonitorClock = std::function<long long()>;

class ProviderMonitorService
{
public:
    ProviderMonitorService();
    explicit ProviderMonitorService(
        std::vector<ProviderDefinition> provider_definitions,
        ProviderMonitorClock clock = ProviderMonitorClock{});
    ~ProviderMonitorService();

    void SetConfigPath(const std::wstring& config_path);
    void ApplyConfiguration(const LoadedConfiguration& configuration);
    LoadedConfiguration GetConfiguration() const;
    RuntimeSnapshot GetSnapshot() const;

    void Start();
    void Stop();
    void RequestImmediateRefresh();

private:
    struct ActiveProvider
    {
        ProviderSettingsEntry settings;
        std::shared_ptr<IProviderAdapter> adapter;
        std::wstring factory_error;
        std::chrono::steady_clock::time_point next_due{};
        int refresh_seconds = 30;
        bool in_flight = false;
        unsigned long long generation = 0;
    };

    struct PollJob
    {
        std::thread thread;
        std::shared_ptr<std::atomic<bool>> completed;
    };

    void WorkerMain();
    std::map<std::wstring, ActiveProvider> BuildActiveProviders(const LoadedConfiguration& configuration) const;
    void StartPollJob(const std::wstring& provider_id, ActiveProvider& active);
    void ReapCompletedPollJobs(std::unique_lock<std::mutex>& lock);
    void ApplyPollResult(const std::wstring& provider_id, int refresh_seconds, ProviderPollResult result);
    void PersistConfigurationIfPossible();

private:
    std::vector<ProviderDefinition> provider_definitions_;
    ProviderMonitorClock clock_;
    mutable std::mutex mutex_;
    std::mutex persistence_mutex_;
    std::condition_variable wake_signal_;
    std::thread worker_thread_;
    bool started_ = false;
    bool stop_requested_ = false;
    bool refresh_requested_ = false;
    bool adapters_dirty_ = true;
    unsigned long long configuration_generation_ = 0;
    LoadedConfiguration configuration_;
    RuntimeSnapshot runtime_snapshot_;
    std::map<std::wstring, ActiveProvider> active_providers_;
    std::vector<PollJob> poll_jobs_;
    std::wstring config_path_;
};
