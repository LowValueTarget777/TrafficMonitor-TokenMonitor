#pragma once

#include <chrono>
#include <condition_variable>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <thread>

#include "PluginSettings.h"

using ProviderFactory = std::function<std::unique_ptr<IProviderAdapter>(const PluginSettings& settings, std::wstring* error_message)>;

class UsageMonitorService
{
public:
    explicit UsageMonitorService(ProviderFactory provider_factory = ProviderFactory{});
    ~UsageMonitorService();

    void SetConfigPath(const std::wstring& config_path);
    void ApplyConfiguration(const LoadedConfiguration& configuration);
    LoadedConfiguration GetConfiguration() const;
    RuntimeSnapshot GetSnapshot() const;

    void Start();
    void Stop();
    void RequestImmediateRefresh();

private:
    void WorkerMain();
    void PollOnce();
    void HandleFailure(const std::wstring& error_message);
    void PersistConfigurationIfPossible();

private:
    ProviderFactory provider_factory_;
    mutable std::mutex mutex_;
    std::condition_variable wake_signal_;
    std::thread worker_thread_;
    bool started_ = false;
    bool stop_requested_ = false;
    bool refresh_requested_ = false;
    std::chrono::system_clock::time_point last_success_time_{};
    LoadedConfiguration configuration_;
    RuntimeSnapshot runtime_snapshot_;
    std::wstring config_path_;
};
