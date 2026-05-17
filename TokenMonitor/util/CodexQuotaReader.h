#pragma once

#include <string>

struct CodexQuotaWindow
{
    int used_percent = -1;
    int remaining_percent = -1;
    int window_minutes = 0;
    int reset_after_seconds = 0;
    long long reset_at_unix = 0;
};

struct CodexQuotaSnapshot
{
    bool has_data = false;
    std::wstring plan_type;
    std::wstring source_name;
    CodexQuotaWindow five_hour;
    CodexQuotaWindow weekly;
    long long source_timestamp_unix = 0;
    std::wstring source_timestamp;
};

std::wstring DefaultCodexHomePath();
std::wstring DefaultCodexLogDatabasePath();
bool TryReadOfficialCodexUsageSnapshot(const std::wstring& codex_home_path, CodexQuotaSnapshot* snapshot, std::wstring* error_message);
bool TryReadLocalCodexQuotaSnapshot(const std::wstring& database_path, CodexQuotaSnapshot* snapshot, std::wstring* error_message);
bool TryReadLatestCodexQuotaSnapshot(const std::wstring& database_path, CodexQuotaSnapshot* snapshot, std::wstring* error_message);
bool TryReadLatestCodexSessionQuotaSnapshot(const std::wstring& codex_home_path, CodexQuotaSnapshot* snapshot, std::wstring* error_message);
bool ParseCodexUsageResponse(const std::string& usage_response, long long source_timestamp_unix, CodexQuotaSnapshot* snapshot, std::wstring* error_message);
bool ParseCodexQuotaSnapshotFromLogEntry(const std::string& log_entry, long long source_timestamp_unix, CodexQuotaSnapshot* snapshot, std::wstring* error_message);
CodexQuotaSnapshot NormalizeCodexQuotaSnapshotForTime(const CodexQuotaSnapshot& snapshot, long long now_unix);
bool IsCodexQuotaSnapshotFresh(const CodexQuotaSnapshot& snapshot, long long now_unix, long long max_age_seconds);
