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
    if ((snapshot.five_hour.reset_at_unix > now_unix && snapshot.five_hour.remaining_percent >= 0) ||
        (snapshot.weekly.reset_at_unix > now_unix && snapshot.weekly.remaining_percent >= 0))
    {
        return false;
    }
    const long long max_age_seconds = (std::max)(3LL * (std::max)(1, refresh_seconds), 300LL);
    return snapshot.source_timestamp_unix <= 0 || now_unix - snapshot.source_timestamp_unix > max_age_seconds;
}
}

CodexProvider::CodexProvider(std::wstring mode, std::wstring codex_home_path, int refresh_seconds)
    : mode_(std::move(mode))
    , codex_home_path_(std::move(codex_home_path))
    , refresh_seconds_(refresh_seconds)
{
}

ProviderPollResult CodexProvider::Poll()
{
    ProviderPollResult result;
    CodexQuotaSnapshot snapshot;
    std::wstring error_message;
    try
    {
        if (!TryReadCodexQuotaSnapshotForMode(NormalizeSourceMode(mode_), codex_home_path_, &snapshot, &error_message))
        {
            result.error_message = error_message.empty() ? L"Unable to read Codex quota data." : error_message;
            return result;
        }
    }
    catch (...)
    {
        result.error_message = L"Codex quota source failed unexpectedly.";
        return result;
    }

    const long long now_unix = std::chrono::duration_cast<std::chrono::seconds>(Now().time_since_epoch()).count();
    if (IsLocalSourceStale(snapshot, refresh_seconds_, now_unix))
    {
        result.error_message = L"Codex local quota snapshot is stale.";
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
    return std::make_unique<CodexProvider>(settings.source_mode, DefaultCodexHomePath(), ResolveCodexProviderRefreshSeconds(settings));
}

int ResolveCodexProviderRefreshSeconds(const ProviderSettingsEntry& settings)
{
    return std::clamp(settings.refresh_seconds, 60, 3600);
}
