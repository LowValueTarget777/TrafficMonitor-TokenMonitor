#include "../TokenMonitor/core/ConfigStore.h"
#include "../TokenMonitor/core/DailySpendCalculator.h"
#include "../TokenMonitor/core/ProviderCatalog.h"
#include "../TokenMonitor/core/UsageMonitorService.h"
#include "../TokenMonitor/providers/deepseek/DeepSeekProvider.h"
#include "../TokenMonitor/util/CodexQuotaReader.h"
#include "../TokenMonitor/util/SecurityUtils.h"

#include <chrono>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iostream>
#include <memory>
#include <mutex>
#include <stdexcept>
#include <thread>

namespace
{
void Assert(bool condition, const std::string& message)
{
    if (!condition)
    {
        throw std::runtime_error(message);
    }
}

void WaitUntil(const std::function<bool()>& condition, int timeout_ms, const std::string& failure_message)
{
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(timeout_ms);
    while (std::chrono::steady_clock::now() < deadline)
    {
        if (condition())
        {
            return;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(20));
    }
    throw std::runtime_error(failure_message);
}

class FakeProvider : public IProviderAdapter
{
public:
    explicit FakeProvider(std::function<ProviderPollResult()> callback)
        : callback_(std::move(callback))
    {
    }

    bool SupportsExactUsage() const override
    {
        return false;
    }

    ProviderPollResult PollBalance() override
    {
        return callback_();
    }

private:
    std::function<ProviderPollResult()> callback_;
};

void TestDailySpendCalculator()
{
    ProviderBalanceSnapshot first_snapshot;
    first_snapshot.currency = L"CNY";
    first_snapshot.total_balance = 100.0;
    first_snapshot.fetched_at = L"2026-05-09 10:00:00";

    const DailySpendUpdateResult first_result = UpdateDailySpendState({}, first_snapshot, L"2026-05-09", first_snapshot.fetched_at);
    Assert(first_result.state.today_spend == 0.0, "initial spend should be zero");
    Assert(first_result.state.opening_balance == 100.0, "initial opening balance mismatch");

    ProviderBalanceSnapshot second_snapshot = first_snapshot;
    second_snapshot.total_balance = 97.5;
    second_snapshot.fetched_at = L"2026-05-09 11:00:00";
    const DailySpendUpdateResult second_result = UpdateDailySpendState(first_result.persisted_state, second_snapshot, L"2026-05-09", second_snapshot.fetched_at);
    Assert(second_result.state.today_spend == 2.5, "spend delta calculation failed");
    Assert(second_result.persisted_state.last_day_key == L"2026-05-09", "day state should persist after daily update");

    ProviderBalanceSnapshot increased_snapshot = first_snapshot;
    increased_snapshot.total_balance = 102.0;
    increased_snapshot.fetched_at = L"2026-05-09 12:00:00";
    const DailySpendUpdateResult increased_result = UpdateDailySpendState(second_result.persisted_state, increased_snapshot, L"2026-05-09", increased_snapshot.fetched_at);
    Assert(increased_result.balance_increased, "balance increase should be detected");
    Assert(increased_result.state.today_spend == 0.0, "spend should reset after balance increase");
    Assert(increased_result.state.opening_balance == 102.0, "opening balance should reset after increase");

    ProviderBalanceSnapshot next_day_snapshot = first_snapshot;
    next_day_snapshot.total_balance = 101.0;
    next_day_snapshot.fetched_at = L"2026-05-10 08:00:00";
    const DailySpendUpdateResult next_day_result = UpdateDailySpendState(increased_result.persisted_state, next_day_snapshot, L"2026-05-10", next_day_snapshot.fetched_at);
    Assert(next_day_result.state.today_spend == 0.0, "new day should reset today spend");
    Assert(next_day_result.state.opening_balance == 101.0, "new day opening balance mismatch");

    const MonthlySpendUpdateResult first_month_result = UpdateMonthlySpendState({}, first_snapshot, L"2026-05", first_snapshot.fetched_at);
    Assert(first_month_result.state.month_spend == 0.0, "initial month spend should be zero");

    const MonthlySpendUpdateResult second_month_result = UpdateMonthlySpendState(first_month_result.persisted_state, second_snapshot, L"2026-05", second_snapshot.fetched_at);
    Assert(second_month_result.state.month_spend == 2.5, "month spend delta calculation failed");
    Assert(second_month_result.persisted_state.last_month_key == L"2026-05", "month state should persist after monthly update");

    const MonthlySpendUpdateResult combined_state_result = UpdateMonthlySpendState(second_result.persisted_state, second_snapshot, L"2026-05", second_snapshot.fetched_at);
    Assert(combined_state_result.persisted_state.last_day_key == L"2026-05-09", "monthly update should preserve day state");

    const MonthlySpendUpdateResult increased_month_result = UpdateMonthlySpendState(second_month_result.persisted_state, increased_snapshot, L"2026-05", increased_snapshot.fetched_at);
    Assert(increased_month_result.balance_increased, "month balance increase should be detected");
    Assert(increased_month_result.state.month_spend == 0.0, "month spend should reset after balance increase");

    const MonthlySpendUpdateResult next_month_result = UpdateMonthlySpendState(increased_month_result.persisted_state, next_day_snapshot, L"2026-06", next_day_snapshot.fetched_at);
    Assert(next_month_result.state.month_spend == 0.0, "new month should reset month spend");
    Assert(next_month_result.state.opening_balance == 101.0, "new month opening balance mismatch");
}

void TestConfigStoreRoundTrip()
{
    LoadedConfiguration configuration;
    configuration.settings.provider = L"deepseek";
    configuration.settings.refresh_seconds = 45;
    configuration.settings.currency_preference = L"USD";
    configuration.settings.codex_quota_mode = L"official";
    configuration.settings.codex_official_refresh_seconds = 180;
    configuration.settings.enabled_items.balance = false;
    configuration.settings.enabled_items.today_spend = true;
    configuration.settings.enabled_items.month_spend = true;
    configuration.settings.enabled_items.codex_five_hour = true;
    configuration.settings.enabled_items.codex_weekly = true;
    configuration.settings.codex_quotas.five_hour_text = L"37%";
    configuration.settings.codex_quotas.weekly_text = L"82%";
    configuration.persisted_state.last_day_key = L"2026-05-09";
    configuration.persisted_state.opening_balance = 12.34;
    configuration.persisted_state.last_month_key = L"2026-05";
    configuration.persisted_state.month_opening_balance = 18.76;
    configuration.persisted_state.last_balance_snapshot = 9.87;

    std::wstring encrypted_key;
    std::wstring error_message;
    Assert(EncryptStringForCurrentUser(L"sk-test-123", &encrypted_key, &error_message), "failed to encrypt api key");
    configuration.settings.api_key_encrypted = encrypted_key;

    const std::filesystem::path test_path = std::filesystem::current_path() / L"trafficmonitor_deepseek_test_config.json";
    Assert(SaveConfiguration(test_path.wstring(), configuration, &error_message), "failed to save config");

    const LoadedConfiguration loaded = LoadConfiguration(test_path.wstring(), &error_message);
    Assert(loaded.settings.refresh_seconds == 45, "refresh seconds mismatch");
    Assert(loaded.settings.currency_preference == L"USD", "currency preference mismatch");
    Assert(loaded.settings.codex_quota_mode == L"official", "Codex quota mode mismatch");
    Assert(loaded.settings.codex_official_refresh_seconds == 180, "Codex official refresh seconds mismatch");
    Assert(!loaded.settings.enabled_items.balance, "balance item flag mismatch");
    Assert(loaded.settings.enabled_items.month_spend, "month item flag mismatch");
    Assert(loaded.settings.enabled_items.codex_five_hour, "Codex five-hour flag mismatch");
    Assert(loaded.settings.enabled_items.codex_weekly, "Codex weekly flag mismatch");
    Assert(loaded.settings.codex_quotas.five_hour_text == L"37%", "Codex five-hour value mismatch");
    Assert(loaded.settings.codex_quotas.weekly_text == L"82%", "Codex weekly value mismatch");
    Assert(loaded.persisted_state.last_day_key == L"2026-05-09", "persisted day key mismatch");
    Assert(loaded.persisted_state.last_month_key == L"2026-05", "persisted month key mismatch");
    Assert(loaded.persisted_state.opening_balance == 12.34, "opening balance mismatch");
    Assert(loaded.persisted_state.month_opening_balance == 18.76, "month opening balance mismatch");

    std::wstring decrypted_key;
    Assert(DecryptStringForCurrentUser(loaded.settings.api_key_encrypted, &decrypted_key, &error_message), "failed to decrypt api key");
    Assert(decrypted_key == L"sk-test-123", "api key round trip mismatch");

    std::filesystem::remove(test_path);
}

void TestConfigStoreNormalizesCodexQuotaMode()
{
    const std::filesystem::path test_path = std::filesystem::current_path() / L"trafficmonitor_codex_mode_test_config.json";
    {
        std::ofstream output(test_path, std::ios::binary | std::ios::trunc);
        output << R"({"provider":"deepseek","codex_quota_mode":"unexpected"})";
    }

    std::wstring error_message;
    const LoadedConfiguration loaded = LoadConfiguration(test_path.wstring(), &error_message);
    Assert(loaded.settings.codex_quota_mode == L"local", "invalid Codex quota mode should normalize to local");

    std::filesystem::remove(test_path);
}

void TestConfigStoreNormalizesCodexOfficialRefreshSeconds()
{
    const std::filesystem::path test_path = std::filesystem::current_path() / L"trafficmonitor_codex_refresh_test_config.json";
    {
        std::ofstream output(test_path, std::ios::binary | std::ios::trunc);
        output << R"({"provider":"deepseek","codex_official_refresh_seconds":15})";
    }

    std::wstring error_message;
    const LoadedConfiguration loaded = LoadConfiguration(test_path.wstring(), &error_message);
    Assert(loaded.settings.codex_official_refresh_seconds == 120, "unsafe Codex official refresh interval should normalize to default");

    std::filesystem::remove(test_path);
}

void TestDeepSeekResponseParsing()
{
    const std::string valid_json =
        R"({"is_available":true,"balance_infos":[{"currency":"USD","total_balance":"10.00","granted_balance":"1.00","topped_up_balance":"9.00"},{"currency":"CNY","total_balance":"80.50","granted_balance":"5.00","topped_up_balance":"75.50"}]})";
    const ProviderPollResult valid_result = ParseDeepSeekBalanceResponse(valid_json, L"CNY");
    Assert(valid_result.success, "valid DeepSeek response should parse");
    Assert(valid_result.snapshot.currency == L"CNY", "currency preference should select CNY");
    Assert(valid_result.snapshot.total_balance == 80.50, "total balance parse mismatch");

    const std::string invalid_json =
        R"({"is_available":true,"balance_infos":[{"currency":"CNY","granted_balance":"5.00","topped_up_balance":"75.50"}]})";
    const ProviderPollResult invalid_result = ParseDeepSeekBalanceResponse(invalid_json, L"CNY");
    Assert(!invalid_result.success, "missing total_balance should fail parsing");
}

void TestProviderCatalog()
{
    const auto& providers = GetSupportedProviderDefinitions();
    Assert(!providers.empty(), "provider catalog should not be empty");

    const ProviderDefinition* deepseek = FindProviderDefinition(L"deepseek");
    Assert(deepseek != nullptr, "deepseek provider should be registered");
    Assert(deepseek->display_name == L"DeepSeek", "deepseek display name mismatch");
    Assert(deepseek->taskbar_prefix == L"DS", "deepseek taskbar prefix mismatch");
    Assert(deepseek->supports_remote_balance, "deepseek should support remote balance polling");
    Assert(!deepseek->supports_codex_quotas, "deepseek should not expose Codex quota settings");

    const ProviderDefinition* codex = FindProviderDefinition(L"codex");
    Assert(codex != nullptr, "codex provider should be registered");
    Assert(codex->display_name == L"Codex", "codex display name mismatch");
    Assert(codex->taskbar_prefix == L"CX", "codex taskbar prefix mismatch");
    Assert(!codex->supports_remote_balance, "codex should not use remote balance polling");
    Assert(codex->supports_codex_quotas, "codex should expose local quota settings");
    Assert(ResolveBalanceProviderId(PluginSettings{}) == L"deepseek", "default balance provider should be deepseek");

    PluginSettings codex_page_settings;
    codex_page_settings.provider = L"codex";
    codex_page_settings.enabled_items.balance = true;
    codex_page_settings.enabled_items.today_spend = true;
    Assert(ResolveBalanceProviderId(codex_page_settings) == L"deepseek", "Codex settings page should not stop DeepSeek balance polling");

    const ProviderDialogSections deepseek_sections = GetProviderDialogSections(L"deepseek");
    Assert(deepseek_sections.show_api_key, "deepseek settings should show api key");
    Assert(deepseek_sections.show_balance_items, "deepseek settings should show balance toggles");
    Assert(!deepseek_sections.show_codex_quota_items, "deepseek settings should hide Codex controls");

    const ProviderDialogSections codex_sections = GetProviderDialogSections(L"codex");
    Assert(!codex_sections.show_api_key, "codex settings should hide api key");
    Assert(!codex_sections.show_balance_items, "codex settings should hide balance toggles");
    Assert(codex_sections.show_codex_quota_items, "codex settings should show Codex controls");

    Assert(NormalizeProviderId(L"unknown-provider") == L"deepseek", "unknown provider should normalize to default");
}

void TestCodexQuotaHeaderParsing()
{
    const std::string header_log =
        R"(Request completed method=POST url=https://chatgpt.com/backend-api/codex/responses status=200 OK headers={"x-codex-plan-type": "plus", "x-codex-primary-used-percent": "19", "x-codex-secondary-used-percent": "42", "x-codex-primary-window-minutes": "300", "x-codex-secondary-window-minutes": "10080", "x-codex-primary-reset-after-seconds": "13509", "x-codex-secondary-reset-after-seconds": "346739", "x-codex-primary-reset-at": "1778418445", "x-codex-secondary-reset-at": "1778751676"} version=HTTP/1.1)";

    CodexQuotaSnapshot snapshot;
    std::wstring error_message;
    Assert(ParseCodexQuotaSnapshotFromLogEntry(header_log, 1778404938, &snapshot, &error_message), "header-based Codex quota parsing should succeed");
    Assert(snapshot.has_data, "header-based Codex quota snapshot should contain data");
    Assert(snapshot.plan_type == L"plus", "Codex plan type mismatch");
    Assert(snapshot.five_hour.used_percent == 19, "five-hour used percent mismatch");
    Assert(snapshot.five_hour.remaining_percent == 81, "five-hour remaining percent mismatch");
    Assert(snapshot.weekly.used_percent == 42, "weekly used percent mismatch");
    Assert(snapshot.weekly.remaining_percent == 58, "weekly remaining percent mismatch");
}

void TestCodexQuotaWebsocketParsing()
{
    const std::string websocket_log =
        R"(websocket event: {"type":"codex.rate_limits","plan_type":"plus","rate_limits":{"allowed":true,"limit_reached":false,"primary":{"used_percent":1,"window_minutes":300,"reset_after_seconds":16070,"reset_at":1778418445},"secondary":{"used_percent":39,"window_minutes":10080,"reset_after_seconds":349301,"reset_at":1778751676}},"credits":null})";

    CodexQuotaSnapshot snapshot;
    std::wstring error_message;
    Assert(ParseCodexQuotaSnapshotFromLogEntry(websocket_log, 1778400454, &snapshot, &error_message), "websocket-based Codex quota parsing should succeed");
    Assert(snapshot.has_data, "websocket-based Codex quota snapshot should contain data");
    Assert(snapshot.five_hour.remaining_percent == 99, "websocket five-hour remaining percent mismatch");
    Assert(snapshot.weekly.remaining_percent == 61, "websocket weekly remaining percent mismatch");
}

void TestCodexQuotaReceivedMessageParsing()
{
    const std::string websocket_log =
        R"(Received message {"type":"codex.rate_limits","plan_type":"plus","rate_limits":{"allowed":true,"limit_reached":false,"primary":{"used_percent":12,"window_minutes":300,"reset_after_seconds":16070,"reset_at":1778418445},"secondary":{"used_percent":41,"window_minutes":10080,"reset_after_seconds":349301,"reset_at":1778751676}},"credits":null})";

    CodexQuotaSnapshot snapshot;
    std::wstring error_message;
    Assert(ParseCodexQuotaSnapshotFromLogEntry(websocket_log, 1778400454, &snapshot, &error_message), "received-message Codex quota parsing should succeed");
    Assert(snapshot.has_data, "received-message Codex quota snapshot should contain data");
    Assert(snapshot.five_hour.remaining_percent == 88, "received-message five-hour remaining percent mismatch");
    Assert(snapshot.weekly.remaining_percent == 59, "received-message weekly remaining percent mismatch");
}

void TestCodexQuotaSessionJsonParsing()
{
    const std::string session_line =
        R"({"timestamp":"2026-05-14T06:37:42.496Z","type":"event_msg","payload":{"type":"token_count","info":{"total_token_usage":{"total_tokens":53071770}},"rate_limits":{"limit_id":"codex","limit_name":null,"primary":{"used_percent":1.0,"window_minutes":300,"resets_at":1778758532},"secondary":{"used_percent":70.0,"window_minutes":10080,"resets_at":1778751676},"credits":null,"plan_type":"plus","rate_limit_reached_type":null}}})";

    CodexQuotaSnapshot snapshot;
    std::wstring error_message;
    Assert(ParseCodexQuotaSnapshotFromLogEntry(session_line, 0, &snapshot, &error_message), "session token_count rate_limits parsing should succeed");
    Assert(snapshot.has_data, "session quota snapshot should contain data");
    Assert(snapshot.plan_type == L"plus", "session plan type mismatch");
    Assert(snapshot.source_timestamp_unix == 1778740662, "session timestamp should be parsed from JSONL timestamp");
    Assert(snapshot.five_hour.used_percent == 1, "session five-hour used percent mismatch");
    Assert(snapshot.five_hour.remaining_percent == 99, "session five-hour remaining percent mismatch");
    Assert(snapshot.weekly.used_percent == 70, "session weekly used percent mismatch");
    Assert(snapshot.weekly.remaining_percent == 30, "session weekly remaining percent mismatch");
}

void TestCodexQuotaSessionScanUsesLatestSnapshot()
{
    const std::filesystem::path root = std::filesystem::temp_directory_path() / L"TokenMonitorCodexSessionTest";
    std::filesystem::remove_all(root);
    const std::filesystem::path session_dir = root / L"sessions" / L"2026" / L"05" / L"14";
    std::filesystem::create_directories(session_dir);
    const std::filesystem::path session_file = session_dir / L"rollout-test.jsonl";

    std::ofstream output(session_file);
    output << R"({"timestamp":"2026-05-14T06:35:41.948Z","type":"event_msg","payload":{"type":"token_count","rate_limits":{"primary":{"used_percent":1.0,"window_minutes":300,"resets_at":1778758532},"secondary":{"used_percent":70.0,"window_minutes":10080,"resets_at":1778751676},"plan_type":"plus"}}})" << "\n";
    output << R"({"timestamp":"2026-05-14T06:37:42.496Z","type":"event_msg","payload":{"type":"token_count","rate_limits":{"primary":{"used_percent":2.0,"window_minutes":300,"resets_at":1778758532},"secondary":{"used_percent":71.0,"window_minutes":10080,"resets_at":1778751676},"plan_type":"plus"}}})" << "\n";
    output.close();

    CodexQuotaSnapshot snapshot;
    std::wstring error_message;
    Assert(TryReadLatestCodexSessionQuotaSnapshot(root.wstring(), &snapshot, &error_message), "latest session quota scan should succeed");
    Assert(snapshot.source_timestamp_unix == 1778740662, "session scan should use the latest quota line");
    Assert(snapshot.five_hour.remaining_percent == 98, "session scan five-hour remaining percent mismatch");
    Assert(snapshot.weekly.remaining_percent == 29, "session scan weekly remaining percent mismatch");

    std::filesystem::remove_all(root);
}

void TestCodexUsageResponseParsing()
{
    const std::string usage_response =
        R"({"plan_type":"plus","rate_limit":{"allowed":true,"limit_reached":false,"primary_window":{"used_percent":26,"limit_window_seconds":18000,"reset_after_seconds":15236,"reset_at":1778758558},"secondary_window":{"used_percent":74,"limit_window_seconds":604800,"reset_after_seconds":8354,"reset_at":1778751676}},"credits":{"object":"credit_summary"}})";

    CodexQuotaSnapshot snapshot;
    std::wstring error_message;
    Assert(ParseCodexUsageResponse(usage_response, 1778743322, &snapshot, &error_message), "official Codex usage response parsing should succeed");
    Assert(snapshot.has_data, "official usage snapshot should contain data");
    Assert(snapshot.plan_type == L"plus", "official usage plan type mismatch");
    Assert(snapshot.five_hour.used_percent == 26, "official usage five-hour used percent mismatch");
    Assert(snapshot.five_hour.remaining_percent == 74, "official usage five-hour remaining percent mismatch");
    Assert(snapshot.five_hour.window_minutes == 300, "official usage five-hour window mismatch");
    Assert(snapshot.five_hour.reset_after_seconds == 15236, "official usage five-hour reset-after mismatch");
    Assert(snapshot.five_hour.reset_at_unix == 1778758558, "official usage five-hour reset-at mismatch");
    Assert(snapshot.weekly.used_percent == 74, "official usage weekly used percent mismatch");
    Assert(snapshot.weekly.remaining_percent == 26, "official usage weekly remaining percent mismatch");
    Assert(snapshot.weekly.window_minutes == 10080, "official usage weekly window mismatch");
    Assert(snapshot.weekly.reset_after_seconds == 8354, "official usage weekly reset-after mismatch");
    Assert(snapshot.weekly.reset_at_unix == 1778751676, "official usage weekly reset-at mismatch");
    Assert(snapshot.source_timestamp_unix == 1778743322, "official usage source timestamp mismatch");
}

void TestCodexQuotaIgnoresFunctionCallNoise()
{
    const std::string noisy_log =
        R"(websocket event: {"type":"response.output_item.done","item":{"arguments":"{\"command\":\"sqlite3 \\\"$env:USERPROFILE\\\\.codex\\\\logs_2.sqlite\\\" \\\"SELECT * FROM logs WHERE feedback_log_body LIKE '%codex.rate_limits%'\\\"\"}"}})";

    CodexQuotaSnapshot snapshot;
    std::wstring error_message;
    Assert(!ParseCodexQuotaSnapshotFromLogEntry(noisy_log, 1778400454, &snapshot, &error_message), "non-quota websocket logs should not parse as quota snapshots");
}

void TestCodexQuotaIgnoresHeaderNoise()
{
    const std::string noisy_log =
        R"(Received message {"type":"response.output_item.done","item":{"id":"fc_noise","type":"function_call","status":"completed","arguments":"{\"command\":\"sqlite3 \\\"$env:USERPROFILE\\\\.codex\\\\logs_2.sqlite\\\" \\\"SELECT * FROM logs WHERE feedback_log_body LIKE '%Request completed method=POST url=https://chatgpt.com/backend-api/codex/responses status=200 OK headers={\\\"x-codex-primary-used-percent\\\": \\\"19\\\", \\\"x-codex-secondary-used-percent\\\": \\\"42\\\"}%\\\"\\\"\"}"}})";

    CodexQuotaSnapshot snapshot;
    std::wstring error_message;
    Assert(!ParseCodexQuotaSnapshotFromLogEntry(noisy_log, 1778400454, &snapshot, &error_message), "embedded header snippets inside tool-call logs should not parse as quota snapshots");
}

void TestCodexQuotaFreshnessRejectsStaleSnapshot()
{
    CodexQuotaSnapshot stale_snapshot;
    stale_snapshot.has_data = true;
    stale_snapshot.plan_type = L"plus";
    stale_snapshot.source_timestamp_unix = 1778559582;
    stale_snapshot.source_timestamp = L"2026-05-12 12:19:42";
    stale_snapshot.five_hour.used_percent = 1;
    stale_snapshot.five_hour.remaining_percent = 99;
    stale_snapshot.five_hour.window_minutes = 300;
    stale_snapshot.five_hour.reset_at_unix = 1778577573;
    stale_snapshot.five_hour.reset_after_seconds = 0;
    stale_snapshot.weekly.used_percent = 45;
    stale_snapshot.weekly.remaining_percent = 55;
    stale_snapshot.weekly.window_minutes = 10080;
    stale_snapshot.weekly.reset_at_unix = 1778751676;
    stale_snapshot.weekly.reset_after_seconds = 0;

    Assert(IsCodexQuotaSnapshotFresh(stale_snapshot, stale_snapshot.source_timestamp_unix + 60, 15 * 60), "recent Codex quota snapshot should be fresh");
    Assert(!IsCodexQuotaSnapshotFresh(stale_snapshot, stale_snapshot.source_timestamp_unix + 4 * 60 * 60, 15 * 60), "old Codex quota snapshot should not be treated as current");

    const CodexQuotaSnapshot normalized = NormalizeCodexQuotaSnapshotForTime(stale_snapshot, 1778577930);
    Assert(normalized.five_hour.used_percent == 1, "expired five-hour window should keep the last observed used percent");
    Assert(normalized.five_hour.remaining_percent == 99, "expired five-hour window should keep the last observed remaining percent");
    Assert(normalized.five_hour.reset_at_unix == 1778577573, "expired five-hour window should keep the observed reset time");
    Assert(normalized.weekly.used_percent == 45, "weekly window should stay unchanged before its reset time");
    Assert(normalized.weekly.remaining_percent == 55, "weekly remaining percent should stay unchanged before its reset time");
}

void TestUsageMonitorServiceRetainsLastSuccess()
{
    struct SharedState
    {
        std::mutex mutex;
        int poll_count = 0;
    };

    auto shared_state = std::make_shared<SharedState>();
    ProviderFactory factory = [shared_state](const PluginSettings&, std::wstring*) {
        return std::make_unique<FakeProvider>([shared_state]() {
            std::lock_guard<std::mutex> lock(shared_state->mutex);
            ++shared_state->poll_count;
            if (shared_state->poll_count == 1)
            {
                ProviderPollResult success_result;
                success_result.success = true;
                success_result.snapshot.currency = L"CNY";
                success_result.snapshot.total_balance = 100.0;
                success_result.snapshot.granted_balance = 10.0;
                success_result.snapshot.topped_up_balance = 90.0;
                success_result.snapshot.is_available = true;
                success_result.snapshot.fetched_at = L"2026-05-09 10:00:00";
                return success_result;
            }

            ProviderPollResult failure_result;
            failure_result.error_message = L"timeout";
            return failure_result;
        });
    };

    UsageMonitorService service(factory);
    LoadedConfiguration configuration;
    service.ApplyConfiguration(configuration);
    service.Start();

    WaitUntil([&service]() { return service.GetSnapshot().has_success; }, 2000, "service did not produce first success");

    service.RequestImmediateRefresh();
    WaitUntil([&service]() { return service.GetSnapshot().last_request_failed; }, 2000, "service did not produce failure snapshot");

    const RuntimeSnapshot snapshot = service.GetSnapshot();
    Assert(snapshot.has_success, "last success should be retained after failure");
    Assert(snapshot.balance.total_balance == 100.0, "balance should keep the last success value");
    Assert(snapshot.last_error == L"timeout", "last error should reflect the failure");

    service.Stop();
}

void TestUsageMonitorServiceNonBlockingRead()
{
    ProviderFactory factory = [](const PluginSettings&, std::wstring*) {
        return std::make_unique<FakeProvider>([]() {
            std::this_thread::sleep_for(std::chrono::milliseconds(300));
            ProviderPollResult result;
            result.success = true;
            result.snapshot.currency = L"CNY";
            result.snapshot.total_balance = 50.0;
            result.snapshot.granted_balance = 0.0;
            result.snapshot.topped_up_balance = 50.0;
            result.snapshot.is_available = true;
            result.snapshot.fetched_at = L"2026-05-09 10:00:00";
            return result;
        });
    };

    UsageMonitorService service(factory);
    service.ApplyConfiguration({});
    service.Start();

    const auto begin = std::chrono::steady_clock::now();
    const RuntimeSnapshot snapshot = service.GetSnapshot();
    const auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - begin);

    Assert(!snapshot.has_success, "snapshot should still be empty before the delayed poll completes");
    Assert(elapsed.count() < 50, "GetSnapshot should not block on background polling");

    service.Stop();
}

void TestUsageMonitorServicePollsBalanceWhenOptionsProviderIsCodex()
{
    std::wstring observed_provider;
    ProviderFactory factory = [&observed_provider](const PluginSettings& settings, std::wstring*) {
        observed_provider = settings.provider;
        return std::make_unique<FakeProvider>([]() {
            ProviderPollResult result;
            result.success = true;
            result.snapshot.currency = L"CNY";
            result.snapshot.total_balance = 88.0;
            result.snapshot.granted_balance = 0.0;
            result.snapshot.topped_up_balance = 88.0;
            result.snapshot.is_available = true;
            result.snapshot.fetched_at = L"2026-05-13 10:00:00";
            return result;
        });
    };

    UsageMonitorService service(factory);
    LoadedConfiguration configuration;
    configuration.settings.provider = L"codex";
    configuration.settings.enabled_items.balance = true;
    configuration.settings.enabled_items.today_spend = true;
    service.ApplyConfiguration(configuration);
    service.Start();

    WaitUntil([&service]() { return service.GetSnapshot().has_success; }, 2000, "service should keep polling balance while Codex settings page is selected");
    const RuntimeSnapshot snapshot = service.GetSnapshot();
    Assert(snapshot.balance.total_balance == 88.0, "balance polling should still update runtime snapshot");
    Assert(observed_provider == L"deepseek", "balance polling should use the DeepSeek provider while Codex settings are selected");

    service.Stop();
}
}

int main()
{
    try
    {
        TestDailySpendCalculator();
        TestConfigStoreRoundTrip();
        TestConfigStoreNormalizesCodexQuotaMode();
        TestConfigStoreNormalizesCodexOfficialRefreshSeconds();
        TestDeepSeekResponseParsing();
        TestProviderCatalog();
        TestCodexQuotaHeaderParsing();
        TestCodexQuotaWebsocketParsing();
        TestCodexQuotaReceivedMessageParsing();
        TestCodexQuotaSessionJsonParsing();
        TestCodexQuotaSessionScanUsesLatestSnapshot();
        TestCodexUsageResponseParsing();
        TestCodexQuotaIgnoresFunctionCallNoise();
        TestCodexQuotaIgnoresHeaderNoise();
        TestCodexQuotaFreshnessRejectsStaleSnapshot();
        TestUsageMonitorServiceRetainsLastSuccess();
        TestUsageMonitorServiceNonBlockingRead();
        TestUsageMonitorServicePollsBalanceWhenOptionsProviderIsCodex();
        std::cout << "All TokenMonitor tests passed.\n";
        return 0;
    }
    catch (const std::exception& exception)
    {
        std::cerr << "Test failure: " << exception.what() << '\n';
        return 1;
    }
}
