#include "CodexQuotaReader.h"

#include "../core/JsonUtils.h"
#include "CodexAppServerClient.h"
#include "StringUtils.h"
#include "TimeUtils.h"
#include <cmath>

#include <Windows.h>

#include <algorithm>
#include <chrono>
#include <cctype>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iomanip>
#include <memory>
#include <optional>
#include <sstream>
#include <string_view>
#include <vector>

namespace
{
std::wstring FormatUnixTimestamp(long long unix_timestamp)
{
    if (unix_timestamp <= 0)
    {
        return {};
    }

    const auto time_point = std::chrono::system_clock::from_time_t(static_cast<std::time_t>(unix_timestamp));
    const std::time_t time_value = std::chrono::system_clock::to_time_t(time_point);
    std::tm local_time{};
    localtime_s(&local_time, &time_value);

    std::wostringstream stream;
    stream << std::put_time(&local_time, L"%Y-%m-%d %H:%M:%S");
    return stream.str();
}

void FinalizeWindow(CodexQuotaWindow* window)
{
    if (window == nullptr || window->used_percent < 0)
    {
        return;
    }

    window->used_percent = std::clamp(window->used_percent, 0, 100);
    window->remaining_percent = 100 - window->used_percent;
}

void AssignWindow(CodexQuotaSnapshot* snapshot, const CodexQuotaWindow& window)
{
    if (snapshot == nullptr || window.window_minutes <= 0)
    {
        return;
    }

    if (window.window_minutes == 300)
    {
        snapshot->five_hour = window;
        FinalizeWindow(&snapshot->five_hour);
        return;
    }

    if (window.window_minutes == 10080)
    {
        snapshot->weekly = window;
        FinalizeWindow(&snapshot->weekly);
    }
}

void NormalizeWindowForTime(CodexQuotaWindow* window, long long now_unix)
{
    if (window == nullptr || window->window_minutes <= 0 || window->reset_at_unix <= 0)
    {
        return;
    }

    if (now_unix >= window->reset_at_unix)
    {
        window->used_percent = -1;
        window->remaining_percent = -1;
        window->reset_after_seconds = 0;
        return;
    }

    const long long reset_after_seconds = window->reset_at_unix - now_unix;
    window->reset_after_seconds = static_cast<int>((std::min)(reset_after_seconds, 2147483647LL));
}

bool ParseSessionQuotaSnapshot(const std::string& log_entry, long long source_timestamp_unix, CodexQuotaSnapshot* snapshot, std::wstring* error_message)
{
    const std::optional<std::string> payload_json = JsonUtils::ExtractObject(log_entry, "payload");
    if (!payload_json.has_value())
    {
        return false;
    }

    const std::optional<std::string> payload_type = JsonUtils::ExtractString(*payload_json, "type");
    if (!payload_type.has_value() || *payload_type != "token_count")
    {
        return false;
    }

    const std::optional<std::string> rate_limits_json = JsonUtils::ExtractObject(*payload_json, "rate_limits");
    if (!rate_limits_json || !IsCodexLimitGroup(*rate_limits_json))
    {
        return false;
    }

    const std::optional<std::string> primary_json = JsonUtils::ExtractObject(*rate_limits_json, "primary");
    const std::optional<std::string> secondary_json = JsonUtils::ExtractObject(*rate_limits_json, "secondary");

    std::optional<long long> line_timestamp;
    const std::optional<std::string> timestamp_text = JsonUtils::ExtractString(log_entry, "timestamp");
    if (timestamp_text.has_value())
    {
        line_timestamp = ParseIso8601UtcTimestamp(*timestamp_text);
    }
    const long long effective_timestamp = line_timestamp.value_or(source_timestamp_unix);
    if (effective_timestamp <= 0 || (timestamp_text && !line_timestamp))
        return false;

    auto parse_window = [&](const std::optional<std::string>& window_json, CodexQuotaWindow* window) {
        if (!window_json.has_value() || window == nullptr)
        {
            return false;
        }

        const auto percent = JsonUtils::ExtractDouble(*window_json, "used_percent");
        if (!percent || *percent < 0)
            return false;
        window->used_percent = static_cast<int>(std::round((std::min)(100.0, *percent)));
        window->window_minutes = JsonUtils::ExtractInt(*window_json, "window_minutes").value_or(0);
        const double reset = JsonUtils::ExtractDouble(*window_json, "resets_at").value_or(
            JsonUtils::ExtractDouble(*window_json, "reset_at").value_or(0));
        if (reset < 0 || reset > 32503680000.0)
            return false;
        window->reset_at_unix = static_cast<long long>(reset);
        if (effective_timestamp > 0)
        {
            window->reset_after_seconds = static_cast<int>(std::clamp(window->reset_at_unix - effective_timestamp, 0LL, 2147483647LL));
        }
        return window->used_percent >= 0 && window->window_minutes > 0;
    };

    CodexQuotaWindow primary;
    CodexQuotaWindow secondary;
    const bool has_primary = parse_window(primary_json, &primary);
    const bool has_secondary = parse_window(secondary_json, &secondary);
    if (!has_primary && !has_secondary)
    {
        if (JsonUtils::GetValueType(*rate_limits_json, "primary") == JsonUtils::ValueType::Null &&
            JsonUtils::GetValueType(*rate_limits_json, "secondary") == JsonUtils::ValueType::Null)
        {
            snapshot->explicit_empty = true;
            snapshot->source_timestamp_unix = effective_timestamp;
            snapshot->source_name = L"local-session";
            return true;
        }
        if (error_message != nullptr)
        {
            *error_message = L"Codex session quota payload does not contain a valid quota window.";
        }
        return false;
    }

    snapshot->plan_type = Utf8ToWide(JsonUtils::ExtractString(*rate_limits_json, "plan_type").value_or("unknown"));
    snapshot->source_name = L"local-session";
    if (has_primary)
    {
        AssignWindow(snapshot, primary);
    }
    if (has_secondary)
    {
        AssignWindow(snapshot, secondary);
    }
    snapshot->source_timestamp_unix = effective_timestamp;
    snapshot->source_timestamp = FormatUnixTimestamp(effective_timestamp);
    snapshot->has_data = snapshot->five_hour.remaining_percent >= 0 || snapshot->weekly.remaining_percent >= 0;
    return snapshot->has_data;
}

std::wstring GetEnvironmentValue(const wchar_t* name)
{
    if (name == nullptr || name[0] == L'\0')
    {
        return {};
    }

    wchar_t buffer[32767]{};
    const DWORD length = GetEnvironmentVariableW(name, buffer, _countof(buffer));
    if (length == 0 || length >= _countof(buffer))
    {
        return {};
    }

    return std::wstring(buffer, length);
}
}

bool IsCodexLimitGroup(const std::string& object)
{
    for (const auto* key : {"limit_id", "limitId"})
    {
        const auto type = JsonUtils::GetValueType(object, key);
        if (type != JsonUtils::ValueType::Missing && type != JsonUtils::ValueType::Null &&
            JsonUtils::ExtractString(object, key).value_or("") != "codex")
            return false;
    }
    return true;
}

std::wstring DefaultCodexHomePath()
{
    const std::wstring codex_home = GetEnvironmentValue(L"CODEX_HOME");
    if (!codex_home.empty())
    {
        return codex_home;
    }

    const std::wstring user_profile = GetEnvironmentValue(L"USERPROFILE");
    if (!user_profile.empty())
    {
        return (std::filesystem::path(user_profile) / L".codex").wstring();
    }

    return L"C:\\Users\\Default\\.codex";
}

std::vector<CodexQuotaReadSource> BuildCodexQuotaReadSourceOrder(const std::wstring& mode)
{
    if (mode == L"auto")
    {
        return {
            CodexQuotaReadSource::Rpc,
            CodexQuotaReadSource::LocalSession,
            CodexQuotaReadSource::LocalArchivedSession};
    }

    if (mode == L"off")
    {
        return {};
    }

    return {
        CodexQuotaReadSource::LocalSession,
        CodexQuotaReadSource::LocalArchivedSession};
}

CodexQuotaSnapshot NormalizeCodexQuotaSnapshotForTime(const CodexQuotaSnapshot& snapshot, long long now_unix)
{
    CodexQuotaSnapshot normalized = snapshot;
    NormalizeWindowForTime(&normalized.five_hour, now_unix);
    NormalizeWindowForTime(&normalized.weekly, now_unix);
    normalized.has_data = normalized.five_hour.remaining_percent >= 0 || normalized.weekly.remaining_percent >= 0;
    return normalized;
}

bool IsCodexQuotaSnapshotFresh(const CodexQuotaSnapshot& snapshot, long long now_unix, long long max_age_seconds)
{
    if (!snapshot.has_data || snapshot.source_timestamp_unix <= 0 || max_age_seconds <= 0)
    {
        return false;
    }

    if (now_unix < snapshot.source_timestamp_unix)
    {
        return snapshot.source_timestamp_unix - now_unix <= 60;
    }

    return (now_unix - snapshot.source_timestamp_unix) <= max_age_seconds;
}

bool CodexSessionIndex::UpdateFile(const std::filesystem::path& path, FileState& state,
    uintmax_t size, std::filesystem::file_time_type modified)
{
    if (state.scanned && state.size == size && state.modified == modified)
        return true;

    std::ifstream input(path, std::ios::binary);
    if (!input)
        return false;
    auto read = [&](uintmax_t offset, size_t length, std::string& bytes) {
        input.seekg(static_cast<std::streamoff>(offset));
        bytes.resize(length);
        input.read(bytes.data(), static_cast<std::streamsize>(length));
        read_bytes_ += static_cast<size_t>(input.gcount());
        return input && input.gcount() == static_cast<std::streamsize>(length);
    };

    // Check the previous boundary before treating growth as an append.
    const std::hash<std::string_view> hash;
    bool append = state.scanned && size > state.size && state.tail_length != 0;
    if (append)
    {
        std::string previous;
        const auto length = state.tail_length;
        append = read(state.size - length, length, previous) && hash(previous) == state.tail_hash;
    }
    FileState next;
    next.size = size;
    next.modified = modified;
    next.scanned = true;
    if (append)
        next.newest = state.newest;
    const uintmax_t max_tail = 8ULL * 1024 * 1024;
    const uintmax_t start = (std::max)(append ? state.resume : uintmax_t(0),
        size > max_tail ? size - max_tail : uintmax_t(0));
    uintmax_t end = size;
    std::string partial;
    bool first_block = true;
    bool found_event = false;
    bool discard_long_line = false;
    while (end > start)
    {
        const size_t count = static_cast<size_t>((std::min)(end - start, uintmax_t(65536)));
        end -= count;
        std::string block;
        if (!read(end, count, block))
            return false;
        if (first_block)
        {
            const size_t signature = (std::min)(count, size_t(64));
            next.tail_length = signature;
            next.tail_hash = hash(std::string_view(block).substr(count - signature));
            const size_t newline = block.rfind('\n');
            next.resume = newline == std::string::npos ? start : end + newline + 1;
            first_block = false;
        }
        if (!discard_long_line)
            block += partial;
        size_t begin = 0;
        if (end > start || (start != 0 && (!append || state.resume != start)))
        {
            const auto first_newline = block.find('\n');
            if (first_newline == std::string::npos)
            {
                // A huge unrelated event must not force repeated copies of a multi-MiB line.
                discard_long_line = discard_long_line || block.size() > 1024 * 1024;
                if (!discard_long_line)
                    partial = std::move(block);
                continue;
            }
            discard_long_line = false;
            partial = block.substr(0, first_newline);
            begin = first_newline + 1;
        }
        for (size_t pos = begin; pos < block.size();)
        {
            const auto newline = block.find('\n', pos);
            const std::string_view line(block.data() + pos,
                (newline == std::string::npos ? block.size() : newline) - pos);
            if (line.find("\"rate_limits\"") != std::string_view::npos)
            {
                CodexQuotaSnapshot candidate;
                if (ParseCodexQuotaSnapshotFromLogEntry(std::string(line), 0, &candidate, nullptr) &&
                    candidate.source_timestamp_unix <= std::time(nullptr) + 60)
                {
                    if (candidate.source_timestamp_unix >= next.newest.source_timestamp_unix)
                        next.newest = std::move(candidate);
                    found_event = true;
                }
            }
            if (newline == std::string::npos)
                break;
            pos = newline + 1;
        }
        if (found_event && !append)
            break;
    }
    state = std::move(next);
    return true;
}

void CodexSessionIndex::RefreshPaths(const std::filesystem::path& home, bool archived)
{
    namespace fs = std::filesystem;
    using Clock = std::chrono::steady_clock;
    auto timestamp = [](const fs::path& dir) {
        std::error_code ec;
        return fs::last_write_time(dir, ec);
    };
    const auto now = Clock::now();
    if (home_ == home && include_archived_ == archived && now < next_rescan_ &&
        std::all_of(directories_.begin(), directories_.end(),
            [&](const auto& d) { return timestamp(d.first) == d.second; }))
        return;

    // Directory timestamps track adds, renames and removals. Check known file sizes
    // separately: appends do not necessarily update the parent directory.
    next_rescan_ = now + std::chrono::minutes(5);
    home_ = home;
    include_archived_ = archived;
    directories_.clear();
    paths_.clear();
    for (bool archive : {false, true})
    {
        if (archive && !archived)
            continue;
        const auto root = home / (archive ? L"archived_sessions" : L"sessions");
        directories_[root] = timestamp(root);
        std::error_code ec;
        for (fs::recursive_directory_iterator it(root, fs::directory_options::skip_permission_denied, ec), end;
            !ec && it != end; it.increment(ec))
        {
            const auto attributes = GetFileAttributesW(it->path().c_str());
            if (attributes == INVALID_FILE_ATTRIBUTES || (attributes & FILE_ATTRIBUTE_REPARSE_POINT))
            {
                it.disable_recursion_pending();
                continue;
            }
            if (attributes & FILE_ATTRIBUTE_DIRECTORY)
                directories_[it->path()] = timestamp(it->path());
            else if (it->path().extension() == L".jsonl")
                paths_.emplace_back(it->path(), archive);
        }
        if (ec && fs::exists(root, ec))
            next_rescan_ = now;
    }
}

bool CodexSessionIndex::Read(const std::wstring& home, CodexQuotaSnapshot* snapshot,
    std::wstring* error, bool include_archived)
{
    namespace fs = std::filesystem;
    if (error)
        error->clear();
    if (!snapshot || home.empty())
        return false;
    *snapshot = {};
    read_bytes_ = 0;
    struct Candidate
    {
        fs::path path;
        fs::file_time_type modified;
        uintmax_t size;
        bool archived;
    };
    std::vector<Candidate> candidates;
    RefreshPaths(home, include_archived);
    for (const auto& [path, archived] : paths_)
    {
        std::error_code ec;
        const auto size = fs::file_size(path, ec);
        if (ec || !size)
            continue;
        const auto modified = fs::last_write_time(path, ec);
        if (!ec)
            candidates.push_back({path, modified, size, archived});
    }
    std::sort(candidates.begin(), candidates.end(), [](const auto& a, const auto& b) {
        return a.modified > b.modified;
    });
    std::map<fs::path, FileState> current;
    for (const auto& candidate : candidates)
    {
        auto existing = files_.extract(candidate.path);
        auto& state = current[candidate.path];
        if (existing)
            state = std::move(existing.mapped());
        // Bound cold-start I/O. Unscanned entries remain eligible on subsequent polls.
        if (read_bytes_ >= 16 * 1024 * 1024 &&
            (!state.scanned || state.modified != candidate.modified || state.size != candidate.size))
            continue;
        if (!UpdateFile(candidate.path, state, candidate.size, candidate.modified))
            continue;
        const auto ts = state.newest.source_timestamp_unix;
        if (ts > snapshot->source_timestamp_unix ||
            (ts > 0 && ts == snapshot->source_timestamp_unix && !candidate.archived))
        {
            *snapshot = state.newest;
            snapshot->source_name = candidate.archived ? L"local-archived-session" : L"local-session";
        }
    }
    files_.swap(current);
    if (snapshot->source_timestamp_unix > 0)
        return true;
    if (error)
        *error = L"\u672c\u5730\u4f1a\u8bdd\u6ca1\u6709\u53ef\u7528\u7684 Codex \u4e3b\u989d\u5ea6\u8bb0\u5f55";
    return false;
}

bool TryReadLatestCodexSessionQuotaSnapshot(const std::wstring& home, CodexQuotaSnapshot* snapshot, std::wstring* error)
{
    return CodexSessionIndex{}.Read(home, snapshot, error, false);
}

bool ParseCodexQuotaSnapshotFromLogEntry(const std::string& log_entry, long long source_timestamp_unix, CodexQuotaSnapshot* snapshot, std::wstring* error_message)
{
    if (snapshot == nullptr)
    {
        if (error_message != nullptr)
        {
            *error_message = L"The Codex quota output pointer is null.";
        }
        return false;
    }

    *snapshot = CodexQuotaSnapshot{};

    std::wstring parse_error;
    if (JsonUtils::IsValidObject(log_entry) && ParseSessionQuotaSnapshot(log_entry, source_timestamp_unix, snapshot, &parse_error))
    {
        return true;
    }

    if (error_message != nullptr)
    {
        *error_message = parse_error.empty() ? L"The local Codex logs do not contain a recognized quota record." : parse_error;
    }
    return false;
}

bool TryReadLocalCodexQuotaSnapshot(const std::wstring& home, CodexQuotaSnapshot* snapshot, std::wstring* error)
{
    return CodexSessionIndex{}.Read(home, snapshot, error);
}

bool TryReadCodexQuotaSnapshotForMode(const std::wstring& mode, const std::wstring& codex_home_path, CodexQuotaSnapshot* snapshot, std::wstring* error_message)
{
    if (snapshot == nullptr)
    {
        if (error_message != nullptr)
        {
            *error_message = L"The Codex quota output pointer is null.";
        }
        return false;
    }

    std::wstring first_error;
    std::wstring latest_error;
    auto remember_error = [&](const std::wstring& error) {
        if (error.empty())
        {
            return;
        }

        if (first_error.empty())
        {
            first_error = error;
        }
        latest_error = error;
    };

    for (const CodexQuotaReadSource source : BuildCodexQuotaReadSourceOrder(mode))
    {
        std::wstring source_error;
        bool success = false;
        switch (source)
        {
        case CodexQuotaReadSource::Rpc:
        {
            CodexRpcReadOptions options;
            success = TryReadCodexRpcQuotaSnapshot(options, snapshot, &source_error);
            break;
        }
        case CodexQuotaReadSource::LocalSession:
            success = TryReadLocalCodexQuotaSnapshot(codex_home_path, snapshot, &source_error);
            break;
        case CodexQuotaReadSource::LocalArchivedSession:
            // The local reader already compared both directories.
            continue;
        }

        if (success)
        {
            return true;
        }

        remember_error(source_error);
    }

    if (error_message != nullptr)
    {
        *error_message = first_error.empty() ? latest_error : first_error;
    }
    return false;
}
