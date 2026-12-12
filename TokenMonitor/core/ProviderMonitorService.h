#pragma once

#include "PluginSettings.h"
#include "ProviderCatalog.h"

#include <chrono>
#include <future>
#include <set>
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
    bool ApplyConfiguration(const LoadedConfiguration& configuration, std::wstring* error_message = nullptr);
    LoadedConfiguration GetConfiguration() const;
    RuntimeSnapshot GetSnapshot() const;

    void Start();
    void Stop();
    void RequestImmediateRefresh(const std::wstring& provider_id = {});
    bool ReadPresentationIfChanged(unsigned long long* revision, RuntimeSnapshot* snapshot, PluginSettings* settings);
    std::future<ProviderPollResult> TestConnection(ProviderSettingsEntry settings);

private:
    struct Probe
    {
        ProviderSettingsEntry settings;
        std::promise<ProviderPollResult> result;
    };
    void WorkerMain(const ProviderDefinition& definition);
    bool ApplyPollResult(const std::wstring& provider_id, int refresh_seconds, ProviderPollResult result);
    void ExpireLocked(long long now_unix) const;
    bool PersistConfigurationIfPossible(std::wstring* error_message = nullptr);

private:
    std::vector<ProviderDefinition> provider_definitions_;
    ProviderMonitorClock clock_;
    mutable std::mutex mutex_;
    std::mutex persistence_mutex_;
    std::condition_variable wake_signal_;
    std::vector<std::thread> workers_;
    bool started_ = false;
    bool stop_requested_ = false;
    std::set<std::wstring> refresh_requested_;
    std::map<std::wstring, Probe> probes_;
    mutable unsigned long long presentation_revision_ = 1;
    unsigned long long configuration_generation_ = 0;
    LoadedConfiguration configuration_;
    mutable RuntimeSnapshot runtime_snapshot_;
    std::wstring config_path_;
};
