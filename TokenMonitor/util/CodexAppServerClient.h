#pragma once

#include "CodexQuotaReader.h"

#include <optional>
#include <string>
#include <vector>

struct CodexRpcReadOptions
{
    unsigned long timeout_ms = 8000;
    long long source_timestamp_unix = 0;
};

class CodexRpcRequestSequencer
{
public:
    std::optional<std::string> TakeNextRequest();
    void ObserveResponse(const std::string& response_line);

private:
    enum class State
    {
        SendInitialize,
        WaitForInitialize,
        SendInitialized,
        SendRateLimitsRead,
        WaitForRateLimitsRead,
        Complete,
    };

    State state_ = State::SendInitialize;
};

std::vector<std::string> BuildCodexRpcRequestLines();
unsigned long GetCodexRpcRemainingTimeoutMs(unsigned long long start_tick, unsigned long timeout_ms, unsigned long long now_tick);
unsigned long BoundCodexRpcWaitToDeadline(unsigned long long start_tick, unsigned long timeout_ms, unsigned long long now_tick, unsigned long requested_wait_ms);
bool TryReadCodexRpcQuotaSnapshot(const CodexRpcReadOptions& options, CodexQuotaSnapshot* snapshot, std::wstring* error_message);
bool ParseCodexRpcTranscript(const std::vector<std::string>& stdout_lines, long long source_timestamp_unix, CodexQuotaSnapshot* snapshot, std::wstring* error_message);
