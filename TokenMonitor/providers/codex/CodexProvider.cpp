#include "CodexProvider.h"

#include "../../core/PluginSettings.h"
#include "../../util/CodexQuotaReader.h"
#include "../../util/TimeUtils.h"

#include <chrono>
#include <algorithm>
#include <utility>

namespace
{
std::wstring NormalizeSourceMode(const std::wstring& mode)
{
    if (mode == kCodexSourceModeLocal || mode == kCodexSourceModeOff)
    {
        return mode;
    }

    // Unknown and legacy source names use the automatic fallback chain.
    return kCodexSourceModeAuto;
}

QuotaWindowSnapshot ConvertWindow(const CodexQuotaWindow& source)
{
    QuotaWindowSnapshot result;
    if (source.used_percent < 0 && source.remaining_percent < 0)
    {
        return result;
    }

    result.availability = MetricAvailability::Available;
    result.used_percent = source.used_percent;
    result.remaining_percent = source.remaining_percent;
    result.duration_minutes = source.window_minutes;
    result.reset_at_unix = source.reset_at_unix;
    return result;
}

bool IsLocalSourceStale(const CodexQuotaSnapshot& snapshot, int refresh_seconds, long long now_unix)
{
    if (snapshot.source_name.rfind(L"local-", 0) != 0)
    {
        return false;
    }
    const long long max_age_seconds = (std::max)(3LL * (std::max)(1, refresh_seconds), 300LL);
    return snapshot.source_timestamp_unix <= 0 || now_unix - snapshot.source_timestamp_unix > max_age_seconds;
}
}

void CodexRetryPolicy::Record(bool success, int interval, Clock::time_point now)
{
    if (success)
    {
        failures_ = 0;
        retry_at_ = now + std::chrono::seconds(15);
        return;
    }
    failures_ = (std::min)(failures_ + 1, 6);
    const int delay = (std::min)(3600, std::clamp(interval, 60, 3600) * (1 << failures_));
    retry_at_ = now + std::chrono::seconds(delay);
}

CodexProvider::CodexProvider(std::wstring mode, std::wstring codex_home_path, int refresh_seconds, std::wstring cli_path)
    : mode_(std::move(mode))
    , codex_home_path_(std::move(codex_home_path))
    , refresh_seconds_(refresh_seconds)
{
    rpc_options_.cli_path = std::move(cli_path);
}

ProviderPollResult CodexProvider::Poll()
{
    ProviderPollResult result;
    CodexQuotaSnapshot snapshot;
    const auto mode = NormalizeSourceMode(mode_);
    if (mode == kCodexSourceModeOff)
    {
        result.error_message = L"Codex \u5df2\u5173\u95ed";
        return result;
    }
    std::wstring rpc_error;
    bool remote = false;
    if (mode == kCodexSourceModeAuto)
    {
        // A worker serializes ordinary polls and probes, including across adapter rebuilds.
        thread_local CodexRetryPolicy retry;
        if (retry.Ready(CodexRetryPolicy::Clock::now()))
        {
            remote = rpc_.Read(rpc_options_, &snapshot, &rpc_error);
            retry.Record(remote, refresh_seconds_, CodexRetryPolicy::Clock::now());
        }
        else
            rpc_error = L"Codex CLI \u67e5\u8be2\u51b7\u5374\u4e2d\uff0c\u7a0d\u540e\u81ea\u52a8\u91cd\u8bd5";
    }
    if (!remote && !sessions_.Read(codex_home_path_, &snapshot, &result.error_message))
    {
        if (!rpc_error.empty())
            result.error_message = rpc_error + L"\uff0c" + result.error_message;
        return result;
    }
    if (!remote && !rpc_error.empty())
        result.source_warning = rpc_error;

    const long long now_unix = std::chrono::duration_cast<std::chrono::seconds>(Now().time_since_epoch()).count();
    if (IsLocalSourceStale(snapshot, refresh_seconds_, now_unix))
    {
        result.error_message = (rpc_error.empty() ? L"" : rpc_error + L"\uff0c") + std::wstring(L"\u672c\u5730\u989d\u5ea6\u5df2\u8fc7\u671f\uff0c\u8bf7\u5237\u65b0 Codex \u4f1a\u8bdd");
        return result;
    }

    snapshot = NormalizeCodexQuotaSnapshotForTime(snapshot, now_unix);

    result.success = true;
    result.source_name = snapshot.source_name;
    result.fetched_at_unix = snapshot.source_timestamp_unix;
    if (result.fetched_at_unix <= 0)
    {
        result.fetched_at_unix = now_unix;
    }
    result.five_hour = ConvertWindow(snapshot.five_hour);
    result.weekly = ConvertWindow(snapshot.weekly);
    return result;
}

std::unique_ptr<IProviderAdapter> CreateCodexProviderAdapter(const ProviderSettingsEntry& settings, std::wstring* error_message)
{
    if (error_message != nullptr)
    {
        error_message->clear();
    }
    return std::make_unique<CodexProvider>(settings.source_mode, DefaultCodexHomePath(), ResolveCodexProviderRefreshSeconds(settings), settings.cli_path);
}

int ResolveCodexProviderRefreshSeconds(const ProviderSettingsEntry& settings)
{
    return std::clamp(settings.refresh_seconds, 60, 3600);
}
