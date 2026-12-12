#pragma once

#include <string>
#include <chrono>
#include <filesystem>
#include <map>
#include <vector>

enum class CodexQuotaReadSource
{
    Rpc,
    LocalSession,
    LocalArchivedSession,
};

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
    bool explicit_empty = false;
    std::wstring plan_type;
    std::wstring source_name;
    CodexQuotaWindow five_hour;
    CodexQuotaWindow weekly;
    long long source_timestamp_unix = 0;
    std::wstring source_timestamp;
};

class CodexSessionIndex
{
public:
    bool Read(const std::wstring& home, CodexQuotaSnapshot* snapshot, std::wstring* error,
        bool include_archived = true);
    size_t LastReadBytes() const { return read_bytes_; }

private:
    struct FileState
    {
        std::filesystem::file_time_type modified{};
        uintmax_t size = 0;
        uintmax_t resume = 0;
        CodexQuotaSnapshot newest;
        size_t tail_hash = 0;
        size_t tail_length = 0;
        bool scanned = false;
    };
    bool UpdateFile(const std::filesystem::path& path, FileState& state, uintmax_t size,
        std::filesystem::file_time_type modified);
    void RefreshPaths(const std::filesystem::path& home, bool archived);
    std::filesystem::path home_;
    bool include_archived_ = false;
    std::chrono::steady_clock::time_point next_rescan_{};
    std::map<std::filesystem::path, std::filesystem::file_time_type> directories_;
    std::vector<std::pair<std::filesystem::path, bool>> paths_;
    std::map<std::filesystem::path, FileState> files_;
    size_t read_bytes_ = 0;
};

bool IsCodexLimitGroup(const std::string& object);
std::wstring DefaultCodexHomePath();
std::vector<CodexQuotaReadSource> BuildCodexQuotaReadSourceOrder(const std::wstring& mode);
bool TryReadLocalCodexQuotaSnapshot(const std::wstring& codex_home_path, CodexQuotaSnapshot* snapshot, std::wstring* error_message);
bool TryReadCodexQuotaSnapshotForMode(const std::wstring& mode, const std::wstring& codex_home_path, CodexQuotaSnapshot* snapshot, std::wstring* error_message);
bool TryReadLatestCodexSessionQuotaSnapshot(const std::wstring& codex_home_path, CodexQuotaSnapshot* snapshot, std::wstring* error_message);
bool ParseCodexQuotaSnapshotFromLogEntry(const std::string& log_entry, long long source_timestamp_unix, CodexQuotaSnapshot* snapshot, std::wstring* error_message);
CodexQuotaSnapshot NormalizeCodexQuotaSnapshotForTime(const CodexQuotaSnapshot& snapshot, long long now_unix);
bool IsCodexQuotaSnapshotFresh(const CodexQuotaSnapshot& snapshot, long long now_unix, long long max_age_seconds);
