#pragma once

#include "../../core/ProviderTypes.h"

#include <memory>
#include <chrono>
#include "../../util/CodexAppServerClient.h"

struct ProviderSettingsEntry;

// Shared by automatic polls and connection probes on the Codex worker.
class CodexRetryPolicy
{
public:
    using Clock = std::chrono::steady_clock;
    bool Ready(Clock::time_point now) const { return now >= retry_at_; }
    void Record(bool success, int interval, Clock::time_point now);

private:
    int failures_ = 0;
    Clock::time_point retry_at_{};
};

class CodexProvider : public IProviderAdapter
{
public:
    CodexProvider(std::wstring mode, std::wstring codex_home_path, int refresh_seconds = 120, std::wstring cli_path = {});

    ProviderPollResult Poll() override;

private:
    std::wstring mode_;
    std::wstring codex_home_path_;
    int refresh_seconds_ = 120;
    CodexRpcReadOptions rpc_options_;
    CodexRpcClient rpc_;
    CodexSessionIndex sessions_;
};

std::unique_ptr<IProviderAdapter> CreateCodexProviderAdapter(const ProviderSettingsEntry& settings, std::wstring* error_message);
int ResolveCodexProviderRefreshSeconds(const ProviderSettingsEntry& settings);
