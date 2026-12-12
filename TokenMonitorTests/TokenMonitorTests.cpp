#include "../TokenMonitor/core/ConfigStore.h"
#include "../TokenMonitor/util/TimeUtils.h"
#include "../TokenMonitor/PluginInterface.h"
#include <iomanip>
#include <limits>
#include "../TokenMonitor/core/DailySpendCalculator.h"
#include "../TokenMonitor/core/ProviderCatalog.h"
#include "../TokenMonitor/core/ProviderMonitorService.h"
#include "../TokenMonitor/ProviderDialogLayout.h"
#include "../TokenMonitor/OptionsDlg.cpp"
#include "../TokenMonitor/providers/deepseek/DeepSeekProvider.h"
#include "../TokenMonitor/providers/codex/CodexProvider.h"
#include "../TokenMonitor/providers/opencode/OpenCodeProvider.h"
#include "../TokenMonitor/util/CodexAppServerClient.h"
#include "../TokenMonitor/util/CodexQuotaReader.h"
#include "../TokenMonitor/util/SecurityUtils.h"

#include <algorithm>
#include <chrono>
#include <atomic>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iostream>
#include <memory>
#include <map>
#include <mutex>
#include <stdexcept>
#include <thread>
#include <type_traits>
#include <vector>

void RunConfigurationPresentationTests();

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

void AssertSourceOrderEquals(
    const std::vector<CodexQuotaReadSource>& actual,
    const std::vector<CodexQuotaReadSource>& expected,
    const std::string& message)
{
    if (actual.size() != expected.size())
    {
        throw std::runtime_error(message);
    }

    for (size_t index = 0; index < actual.size(); ++index)
    {
        if (actual[index] != expected[index])
        {
            throw std::runtime_error(message);
        }
    }
}

class FakeProvider : public IProviderAdapter
{
public:
    explicit FakeProvider(std::function<ProviderPollResult()> callback)
        : callback_(std::move(callback))
    {
    }

    ProviderPollResult Poll() override
    {
        return callback_();
    }

private:
    std::function<ProviderPollResult()> callback_;
};

struct MonitorFakeState
{
    std::mutex mutex;
    std::map<std::wstring, int> construct_counts;
    std::map<std::wstring, int> poll_counts;
    std::map<std::wstring, std::function<ProviderPollResult()>> callbacks;
};

MonitorFakeState* g_monitor_fake_state = nullptr;

std::unique_ptr<IProviderAdapter> CreateMonitorFakeProvider(const std::wstring& provider_id)
{
    {
        std::lock_guard<std::mutex> lock(g_monitor_fake_state->mutex);
        ++g_monitor_fake_state->construct_counts[provider_id];
    }

    return std::make_unique<FakeProvider>([provider_id]() {
        std::function<ProviderPollResult()> callback;
        {
            std::lock_guard<std::mutex> lock(g_monitor_fake_state->mutex);
            ++g_monitor_fake_state->poll_counts[provider_id];
            callback = g_monitor_fake_state->callbacks[provider_id];
        }
        return callback();
    });
}

std::unique_ptr<IProviderAdapter> CreateDeepSeekMonitorFake(const ProviderSettingsEntry&, std::wstring*)
{
    return CreateMonitorFakeProvider(L"deepseek");
}

std::unique_ptr<IProviderAdapter> CreateCodexMonitorFake(const ProviderSettingsEntry&, std::wstring*)
{
    return CreateMonitorFakeProvider(L"codex");
}

std::vector<ProviderDefinition> BuildMonitorFakeDefinitions()
{
    ProviderDefinition deepseek;
    deepseek.id = L"deepseek";
    deepseek.display_name = L"DeepSeek";
    deepseek.supported_item_ids = {kDeepSeekBalanceItemId, kDeepSeekTodaySpendItemId};
    deepseek.settings_fields = {L"api_key_encrypted", L"currency_preference", L"refresh_seconds"};
    deepseek.factory = CreateDeepSeekMonitorFake;

    ProviderDefinition codex;
    codex.id = L"codex";
    codex.display_name = L"Codex";
    codex.supported_item_ids = {kCodexFiveHourItemId, kCodexWeeklyItemId};
    codex.settings_fields = {L"source_mode", L"refresh_seconds"};
    codex.factory = CreateCodexMonitorFake;
    return {deepseek, codex};
}

long long TestCurrentUnixTime()
{
    return std::chrono::duration_cast<std::chrono::seconds>(std::chrono::system_clock::now().time_since_epoch()).count();
}

ProviderPollResult MakeBalanceSuccess(double balance, long long fetched_at_unix = TestCurrentUnixTime())
{
    ProviderPollResult result;
    result.success = true;
    result.source_name = L"fake-balance";
    result.fetched_at_unix = fetched_at_unix;
    result.balance = ProviderBalanceSnapshot{};
    result.balance->currency = L"CNY";
    result.balance->total_balance = balance;
    result.balance->topped_up_balance = balance;
    result.balance->is_available = true;
    result.balance->fetched_at = L"2026-05-09 10:00:00";
    return result;
}

ProviderPollResult MakeCodexSuccess(bool has_five_hour, bool has_weekly, long long fetched_at_unix = TestCurrentUnixTime())
{
    ProviderPollResult result;
    result.success = true;
    result.source_name = L"fake-codex";
    result.fetched_at_unix = fetched_at_unix;
    if (has_five_hour)
    {
        result.five_hour.availability = MetricAvailability::Available;
        result.five_hour.used_percent = 25;
        result.five_hour.remaining_percent = 75;
        result.five_hour.duration_minutes = 300;
    }
    if (has_weekly)
    {
        result.weekly.availability = MetricAvailability::Available;
        result.weekly.used_percent = 60;
        result.weekly.remaining_percent = 40;
        result.weekly.duration_minutes = 10080;
    }
    return result;
}

LoadedConfiguration BuildMonitorConfiguration(
    const std::wstring& selected_provider,
    bool deepseek_enabled,
    bool codex_enabled,
    int deepseek_refresh_seconds = 30,
    int codex_refresh_seconds = 30)
{
    LoadedConfiguration configuration;
    configuration.settings.selected_provider = selected_provider;

    ProviderSettingsEntry& deepseek = configuration.settings.EnsureProviderSettingsEntry(L"deepseek");
    deepseek.enabled_item_ids.clear();
    deepseek.SetItemEnabled(kDeepSeekBalanceItemId, deepseek_enabled);
    deepseek.SetItemEnabled(kDeepSeekTodaySpendItemId, deepseek_enabled);
    deepseek.refresh_seconds = deepseek_refresh_seconds;

    ProviderSettingsEntry& codex = configuration.settings.EnsureProviderSettingsEntry(L"codex");
    codex.enabled_item_ids.clear();
    codex.SetItemEnabled(kCodexFiveHourItemId, codex_enabled);
    codex.SetItemEnabled(kCodexWeeklyItemId, codex_enabled);
    codex.refresh_seconds = codex_refresh_seconds;
    return configuration;
}

int ReadCount(const std::map<std::wstring, int>& counts, const std::wstring& provider_id, MonitorFakeState* state)
{
    std::lock_guard<std::mutex> lock(state->mutex);
    const auto found = counts.find(provider_id);
    return found == counts.end() ? 0 : found->second;
}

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

    ProviderBalanceSnapshot unchanged_snapshot = second_snapshot;
    unchanged_snapshot.fetched_at = L"2026-05-09 11:30:00";
    const DailySpendUpdateResult unchanged_result = UpdateDailySpendState(second_result.persisted_state, unchanged_snapshot, L"2026-05-09", unchanged_snapshot.fetched_at);
    Assert(!unchanged_result.balance_increased, "unchanged balance should not be treated as a top-up");
    Assert(unchanged_result.state.today_spend == 2.5, "unchanged balance should preserve accumulated daily spend");
    Assert(unchanged_result.state.opening_balance == 100.0, "unchanged balance should preserve the daily baseline");

    ProviderBalanceSnapshot increased_snapshot = first_snapshot;
    increased_snapshot.total_balance = 102.0;
    increased_snapshot.fetched_at = L"2026-05-09 12:00:00";
    const DailySpendUpdateResult increased_result = UpdateDailySpendState(second_result.persisted_state, increased_snapshot, L"2026-05-09", increased_snapshot.fetched_at);
    Assert(increased_result.balance_increased, "balance increase should be detected");
    Assert(increased_result.state.today_spend == 2.5, "top-up must preserve prior spending");
    Assert(increased_result.state.opening_balance == 104.5, "top-up should shift the baseline");

    ProviderBalanceSnapshot partial_topup = second_snapshot;
    partial_topup.total_balance = 99.0;
    const auto partial_result = UpdateDailySpendState(second_result.persisted_state, partial_topup, L"2026-05-09", L"12:00");
    Assert(partial_result.balance_increased && partial_result.state.today_spend == 2.5,
        "top-up below the opening balance must be detected without losing spending");
    partial_topup.total_balance = 98.0;
    const auto after_topup = UpdateDailySpendState(partial_result.persisted_state, partial_topup, L"2026-05-09", L"12:30");
    Assert(after_topup.state.today_spend == 3.5, "spending must continue after a top-up and state restore");
    partial_topup.currency = L"USD";
    partial_topup.total_balance = 12.0;
    const auto currency_change = UpdateDailySpendState(after_topup.persisted_state, partial_topup, L"2026-05-09", L"13:00");
    Assert(currency_change.state.today_spend == 0 && currency_change.persisted_state.currency == L"USD",
        "different currencies must never share a baseline");

    ProviderBalanceSnapshot next_day_snapshot = first_snapshot;
    next_day_snapshot.total_balance = 101.0;
    next_day_snapshot.fetched_at = L"2026-05-10 08:00:00";
    const DailySpendUpdateResult next_day_result = UpdateDailySpendState(increased_result.persisted_state, next_day_snapshot, L"2026-05-10", next_day_snapshot.fetched_at);
    Assert(next_day_result.state.today_spend == 0.0, "new day should reset today spend");
    Assert(next_day_result.state.opening_balance == 101.0, "new day opening balance mismatch");

}

void TestDeepSeekResponseParsing()
{
    const std::string valid_json =
        R"({"is_available":true,"balance_infos":[{"currency":"USD","total_balance":"10.00","granted_balance":"1.00","topped_up_balance":"9.00"},{"currency":"CNY","total_balance":"80.50","granted_balance":"5.00","topped_up_balance":"75.50"}]})";
    const ProviderPollResult valid_result = ParseDeepSeekBalanceResponse(valid_json, L"CNY");
    Assert(valid_result.success, "valid DeepSeek response should parse");
    Assert(valid_result.balance.has_value(), "valid DeepSeek response should include a balance");
    Assert(valid_result.balance->currency == L"CNY", "currency preference should select CNY");
    Assert(valid_result.balance->total_balance == 80.50, "total balance parse mismatch");
    Assert(valid_result.five_hour.availability == MetricAvailability::NotProvided, "DeepSeek should not return a five-hour quota");
    Assert(valid_result.weekly.availability == MetricAvailability::NotProvided, "DeepSeek should not return a weekly quota");

    const std::string invalid_json =
        R"({"is_available":true,"balance_infos":[{"currency":"CNY","granted_balance":"5.00","topped_up_balance":"75.50"}]})";
    const ProviderPollResult invalid_result = ParseDeepSeekBalanceResponse(invalid_json, L"CNY");
    Assert(!invalid_result.success, "missing total_balance should fail parsing");
}

void TestOpenCodeResponseParsing()
{
    const std::string nested_json =
        R"({"usage":{"rolling":{"status":"ok","percent":32,"resetsAt":"2026-08-14T19:08:19.283Z"},"weekly":{"status":"ok","percent":38,"resetsAt":"2026-08-17T00:00:00.283Z"},"monthly":{"status":"ok","percent":39,"resetsAt":"2026-09-07T09:32:47.283Z"}}})";
    const ProviderPollResult nested_result = ParseOpenCodeUsageResponse(nested_json, 1786734400);
    Assert(nested_result.success, "valid OpenCode response should parse");
    Assert(nested_result.five_hour.availability == MetricAvailability::Available, "rolling window should map to five-hour");
    Assert(nested_result.five_hour.used_percent == 32, "rolling used percent mismatch");
    Assert(nested_result.five_hour.remaining_percent == 68, "rolling remaining percent mismatch");
    Assert(nested_result.five_hour.duration_minutes == 300, "rolling duration mismatch");
    Assert(nested_result.five_hour.reset_at_unix == 1786734499, "rolling reset timestamp mismatch");
    Assert(nested_result.weekly.availability == MetricAvailability::Available, "weekly window should parse");
    Assert(nested_result.weekly.used_percent == 38, "weekly used percent mismatch");
    Assert(nested_result.weekly.reset_at_unix == 1786924800, "weekly reset timestamp mismatch");
    Assert(nested_result.monthly.availability == MetricAvailability::Available, "monthly window should parse");
    Assert(nested_result.monthly.used_percent == 39, "monthly used percent mismatch");
    Assert(nested_result.monthly.duration_minutes == 43200, "monthly duration mismatch");
    Assert(nested_result.monthly.reset_at_unix == 1788773567, "monthly reset timestamp mismatch");

    const auto expired = ParseOpenCodeUsageResponse(nested_json, 1786924800);
    Assert(expired.five_hour.remaining_percent == -1 && expired.weekly.remaining_percent == -1 &&
        expired.monthly.remaining_percent == 61, "expired OpenCode windows should disappear independently");
    const std::string flat_json = R"({"rolling":5,"weekly":27,"monthly":34})";
    const ProviderPollResult flat_result = ParseOpenCodeUsageResponse(flat_json);
    Assert(flat_result.success, "flat OpenCode response should parse");
    Assert(flat_result.five_hour.used_percent == 5, "flat rolling percent mismatch");
    Assert(flat_result.weekly.used_percent == 27, "flat weekly percent mismatch");
    Assert(flat_result.monthly.used_percent == 34, "flat monthly percent mismatch");

    const std::string invalid_json = R"({"unexpected":true})";
    const ProviderPollResult invalid_result = ParseOpenCodeUsageResponse(invalid_json);
    Assert(!invalid_result.success, "response without quota windows should fail parsing");
}

void TestOpenCodeConfigPersistsApiKey()
{
    LoadedConfiguration configuration;
    configuration.settings.EnsureProviderSettingsEntry(kDeepSeekProviderId);
    configuration.settings.EnsureProviderSettingsEntry(kCodexProviderId);
    ProviderSettingsEntry& opencode = configuration.settings.EnsureProviderSettingsEntry(kOpenCodeProviderId);
    opencode.api_key_encrypted = L"test-encrypted-open-code-key";
    opencode.refresh_seconds = 300;
    opencode.enabled_item_ids = {kOpenCodeFiveHourItemId, kOpenCodeWeeklyItemId, kOpenCodeMonthlyItemId};

    const std::filesystem::path temp_path = std::filesystem::temp_directory_path() / L"tokenmonitor_opencode_roundtrip.json";
    std::error_code remove_error;
    std::filesystem::remove(temp_path, remove_error);

    std::wstring error_message;
    Assert(SaveConfiguration(temp_path.wstring(), configuration, &error_message), "configuration should save");

    const LoadedConfiguration loaded = LoadConfiguration(temp_path.wstring(), &error_message);
    Assert(error_message.empty(), "configuration should load without error");
    const ProviderSettingsEntry* loaded_opencode = loaded.settings.FindProviderSettingsEntry(kOpenCodeProviderId);
    Assert(loaded_opencode != nullptr, "opencode entry should load");
    Assert(loaded_opencode->api_key_encrypted == L"test-encrypted-open-code-key", "opencode api key should persist across save/load");
    Assert(loaded_opencode->refresh_seconds == 300, "opencode refresh seconds should persist");
    Assert(loaded_opencode->IsItemEnabled(kOpenCodeFiveHourItemId), "opencode five-hour item should persist");
    Assert(loaded_opencode->IsItemEnabled(kOpenCodeWeeklyItemId), "opencode weekly item should persist");
    Assert(loaded_opencode->IsItemEnabled(kOpenCodeMonthlyItemId), "opencode monthly item should persist");

    std::filesystem::remove(temp_path, remove_error);
}

void TestDeepSeekAdapterRetainsEncryptedSecretUntilPoll()
{
    ProviderSettingsEntry settings;
    settings.api_key_encrypted = L"not-valid-dpapi-ciphertext";
    settings.currency_preference = L"CNY";

    std::wstring error_message;
    const std::unique_ptr<IProviderAdapter> adapter = CreateDeepSeekProviderAdapter(settings, &error_message);

    Assert(adapter != nullptr, "DeepSeek adapter construction must not decrypt or retain a plaintext API key");
    Assert(error_message.empty(), "retaining an encrypted DeepSeek secret should not report a construction error");
}

void TestProviderAdaptersSharePollContract()
{
    static_assert(std::is_same_v<decltype(&DeepSeekProvider::Poll), ProviderPollResult (DeepSeekProvider::*)()>);
    static_assert(std::is_same_v<decltype(&CodexProvider::Poll), ProviderPollResult (CodexProvider::*)()>);
    static_assert(std::is_base_of_v<IProviderAdapter, DeepSeekProvider>);
    static_assert(std::is_base_of_v<IProviderAdapter, CodexProvider>);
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
    Assert(deepseek->factory != nullptr, "deepseek should own its adapter factory");
    Assert(std::find(deepseek->supported_item_ids.begin(), deepseek->supported_item_ids.end(), kDeepSeekBalanceItemId) != deepseek->supported_item_ids.end(), "deepseek should declare balance support");

    const ProviderDefinition* codex = FindProviderDefinition(L"codex");
    Assert(codex != nullptr, "codex provider should be registered");
    Assert(codex->factory != nullptr, "codex should own its adapter factory");
    Assert(std::find(codex->supported_item_ids.begin(), codex->supported_item_ids.end(), kCodexWeeklyItemId) != codex->supported_item_ids.end(), "codex should declare weekly quota support");
    Assert(codex->display_name == L"Codex", "codex display name mismatch");
    Assert(codex->taskbar_prefix == L"CX", "codex taskbar prefix mismatch");
    Assert(!codex->supports_remote_balance, "codex should not use remote balance polling");
    Assert(codex->supports_codex_quotas, "codex should expose local quota settings");
    PluginSettings default_settings;
    default_settings.EnsureProviderSettingsEntry(kDeepSeekProviderId);
    Assert(ResolveBalanceProviderId(default_settings) == L"deepseek", "default balance provider should be deepseek");

    PluginSettings codex_page_settings;
    codex_page_settings.selected_provider = L"codex";
    codex_page_settings.EnsureProviderSettingsEntry(kDeepSeekProviderId);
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

void TestCodexCatalogUsesConfiguredRefreshInterval()
{
    const ProviderDefinition* codex = FindProviderDefinition(L"codex");
    Assert(codex != nullptr, "codex provider should be registered for refresh normalization");

    ProviderSettingsEntry settings;
    settings.id = kCodexProviderId;
    settings.source_mode = kCodexSourceModeAuto;
    settings.refresh_seconds = 240;
    Assert(ResolveProviderRefreshSeconds(*codex, settings) == 240, "Codex scheduling should use its configured interval");

    settings.refresh_seconds = 30;
    Assert(ResolveProviderRefreshSeconds(*codex, settings) == 60, "Codex scheduling should clamp to the safe minimum");
}

void TestProviderDialogLayoutMetadata()
{
    const ProviderDialogLayout& deepseek = GetProviderDialogLayout(L"deepseek");
    Assert(deepseek.connection_fields.size() == 3, "DeepSeek should expose three connection fields");
    Assert(deepseek.connection_fields[0] == ProviderConnectionField::ApiKey, "DeepSeek field order should start with API key");
    Assert(deepseek.connection_fields[1] == ProviderConnectionField::RefreshSeconds, "DeepSeek should expose refresh seconds");
    Assert(deepseek.connection_fields[2] == ProviderConnectionField::CurrencyPreference, "DeepSeek should expose currency preference");
    Assert(deepseek.display_items.size() == 2, "DeepSeek should expose two display items");
    Assert(deepseek.display_items[0] == ProviderDisplayItem::Balance, "DeepSeek should expose balance toggle");
    Assert(deepseek.display_items[1] == ProviderDisplayItem::TodaySpend, "DeepSeek should expose today spend toggle");
    Assert(deepseek.hint_text.empty(), "DeepSeek should not show a provider hint");

    const ProviderDialogLayout& codex = GetProviderDialogLayout(L"codex");
    Assert(codex.connection_fields.size() == 3 && codex.connection_fields[2] == ProviderConnectionField::CodexCliPath, "Codex CLI path field missing");
    Assert(codex.connection_fields[0] == ProviderConnectionField::CodexSourceMode, "Codex should expose quota mode");
    Assert(codex.connection_fields[1] == ProviderConnectionField::CodexRefreshSeconds, "Codex should expose refresh seconds");
    Assert(codex.display_items.size() == 2, "Codex should expose two display items");
    Assert(codex.display_items[0] == ProviderDisplayItem::CodexFiveHour, "Codex should expose CX5 toggle");
    Assert(codex.display_items[1] == ProviderDisplayItem::CodexWeekly, "Codex should expose weekly toggle");
    Assert(codex.hint_text.empty(), "Codex v2 page should not show a legacy RPC hint");
}

void TestProviderDialogLayoutPlacements()
{
    const ProviderDialogLayout& deepseek = GetProviderDialogLayout(L"deepseek");
    const std::vector<ConnectionFieldPlacement> deepseek_fields = BuildConnectionFieldPlacements(deepseek);
    Assert(deepseek_fields.size() == 3, "DeepSeek should expose three field placements");
    Assert(deepseek_fields[0].field == ProviderConnectionField::ApiKey, "DeepSeek placement should start with API key");
    Assert(deepseek_fields[0].row == 0, "DeepSeek API key should be on row 0");
    Assert(deepseek_fields[0].column == 0, "DeepSeek API key should start in column 0");
    Assert(deepseek_fields[0].full_width, "DeepSeek API key should span the full row");
    Assert(deepseek_fields[1].field == ProviderConnectionField::RefreshSeconds, "DeepSeek second placement should be refresh seconds");
    Assert(deepseek_fields[1].row == 1, "DeepSeek refresh seconds should be on row 1");
    Assert(deepseek_fields[1].column == 0, "DeepSeek refresh seconds should be in column 0");
    Assert(!deepseek_fields[1].full_width, "DeepSeek refresh seconds should use a half-width slot");
    Assert(deepseek_fields[2].field == ProviderConnectionField::CurrencyPreference, "DeepSeek third placement should be currency preference");
    Assert(deepseek_fields[2].row == 1, "DeepSeek currency preference should be on row 1");
    Assert(deepseek_fields[2].column == 1, "DeepSeek currency preference should be in column 1");
    Assert(!deepseek_fields[2].full_width, "DeepSeek currency preference should use a half-width slot");
    Assert(CountConnectionRows(deepseek) == 2, "DeepSeek should use two connection rows");

    const ProviderDialogLayout& codex = GetProviderDialogLayout(L"codex");
    const std::vector<ConnectionFieldPlacement> codex_fields = BuildConnectionFieldPlacements(codex);
    Assert(codex_fields.size() == 3, "Codex requires a separate CLI path row");
    Assert(codex_fields[0].field == ProviderConnectionField::CodexSourceMode, "Codex placement should start with quota mode");
    Assert(codex_fields[0].row == 0, "Codex quota mode should be on row 0");
    Assert(codex_fields[0].column == 0, "Codex quota mode should start in column 0");
    Assert(!codex_fields[0].full_width && codex_fields[1].row == 0 && codex_fields[1].column == 1, "Codex mode and interval share a row");
    Assert(codex_fields[2].row == 1 && codex_fields[2].full_width, "Codex path requires full width");
    Assert(CountConnectionRows(codex) == 2, "Codex should use two connection rows");

    const std::vector<DisplayItemPlacement> codex_display_items = BuildDisplayItemPlacements(codex);
    Assert(codex_display_items.size() == 2, "Codex should expose two display item placements");
    Assert(codex_display_items[0].item == ProviderDisplayItem::CodexFiveHour, "Codex display placement should start with five-hour");
    Assert(codex_display_items[0].row == 0, "Codex five-hour should be on row 0");
    Assert(codex_display_items[0].column == 0, "Codex five-hour should be in column 0");
    Assert(codex_display_items[1].item == ProviderDisplayItem::CodexWeekly, "Codex display placement second item should be weekly");
    Assert(codex_display_items[1].row == 0, "Codex weekly should be on row 0");
    Assert(codex_display_items[1].column == 1, "Codex weekly should be in column 1");
    Assert(CountDisplayRows(codex) == 1, "Codex should use one display row");

    ProviderDialogLayout half_then_full_layout;
    half_then_full_layout.connection_fields = {
        ProviderConnectionField::RefreshSeconds,
        ProviderConnectionField::ApiKey};
    const std::vector<ConnectionFieldPlacement> half_then_full_fields =
        BuildConnectionFieldPlacements(half_then_full_layout);
    Assert(half_then_full_fields.size() == 2, "Synthetic half-then-full layout should produce two placements");
    Assert(half_then_full_fields[0].field == ProviderConnectionField::RefreshSeconds, "Synthetic half-then-full layout should start with the half-width field");

    Assert(half_then_full_fields[0].row == 0, "Synthetic half-width field should remain on row 0");
    Assert(half_then_full_fields[0].column == 0, "Synthetic half-width field should occupy the left slot");
    Assert(!half_then_full_fields[0].full_width, "Synthetic half-width field should not span the row");
    Assert(half_then_full_fields[1].field == ProviderConnectionField::ApiKey, "Synthetic full-width field should follow the half-width field");
    Assert(half_then_full_fields[1].row == 1, "Synthetic full-width field should flush onto the next row");
    Assert(half_then_full_fields[1].column == 0, "Synthetic full-width field should start in column 0");
    Assert(half_then_full_fields[1].full_width, "Synthetic full-width field should span the row");
    Assert(CountConnectionRows(half_then_full_layout) == 2, "Synthetic half-then-full layout should report two rows");

    ProviderDialogLayout odd_half_layout;
    odd_half_layout.connection_fields = {
        ProviderConnectionField::RefreshSeconds,
        ProviderConnectionField::CurrencyPreference,
        ProviderConnectionField::RefreshSeconds};
    const std::vector<ConnectionFieldPlacement> odd_half_fields = BuildConnectionFieldPlacements(odd_half_layout);
    Assert(odd_half_fields.size() == 3, "Synthetic odd-half layout should produce three placements");
    Assert(odd_half_fields[0].row == 0 && odd_half_fields[0].column == 0 && !odd_half_fields[0].full_width, "Synthetic odd-half first field should occupy row 0 column 0");
    Assert(odd_half_fields[1].row == 0 && odd_half_fields[1].column == 1 && !odd_half_fields[1].full_width, "Synthetic odd-half second field should occupy row 0 column 1");
    Assert(odd_half_fields[2].row == 1, "Synthetic odd-half trailing field should move to the next row");
    Assert(odd_half_fields[2].column == 0, "Synthetic odd-half trailing field should remain in the left slot");
    Assert(!odd_half_fields[2].full_width, "Synthetic odd-half trailing field should remain half-width");
    Assert(CountConnectionRows(odd_half_layout) == 2, "Synthetic odd-half layout should report two rows");

    const ProviderDialogLayout empty_layout;
    Assert(BuildConnectionFieldPlacements(empty_layout).empty(), "Empty layout should not produce connection placements");
    Assert(BuildDisplayItemPlacements(empty_layout).empty(), "Empty layout should not produce display placements");
    Assert(CountConnectionRows(empty_layout) == 0, "Empty layout should report zero connection rows");
    Assert(CountDisplayRows(empty_layout) == 0, "Empty layout should report zero display rows");
}

void TestProviderDialogTextCatalog()
{
    Assert(GetConnectionFieldLabel(ProviderConnectionField::ApiKey, L"DeepSeek API Key") == L"DeepSeek API Key", "API key label should preserve provider text");
    Assert(GetConnectionFieldLabel(ProviderConnectionField::RefreshSeconds, L"") == L"\u5237\u65B0\u95F4\u9694\uFF08\u79D2\uFF09", "Refresh label mismatch");
    Assert(GetConnectionFieldLabel(ProviderConnectionField::CurrencyPreference, L"") == L"\u8D27\u5E01\u663E\u793A", "Currency label mismatch");
    Assert(GetConnectionFieldLabel(ProviderConnectionField::CodexSourceMode, L"") == L"\u6765\u6E90\u6A21\u5F0F", "Quota mode label mismatch");
    Assert(GetConnectionFieldLabel(ProviderConnectionField::CodexRefreshSeconds, L"") == L"\u5237\u65B0\u95F4\u9694\uFF08\u79D2\uFF09", "Codex refresh label mismatch");
    Assert(GetDisplayItemLabel(ProviderDisplayItem::Balance, L"DS") == L"\u4F59\u989D\uFF08DS\u4F59\u989D\uFF09", "Balance display label mismatch");
    Assert(GetDisplayItemLabel(ProviderDisplayItem::TodaySpend, L"DS") == L"\u65E5\u6D88\u8017\uFF08DS\u65E5\uFF09", "Today spend display label mismatch");
    Assert(GetDisplayItemLabel(ProviderDisplayItem::CodexFiveHour, L"CX") == L"5 \u5C0F\u65F6\u989D\u5EA6\uFF08CX5\uFF09", "CX5 display label mismatch");
    Assert(GetDisplayItemLabel(ProviderDisplayItem::CodexWeekly, L"CX") == L"\u5468\u989D\u5EA6\uFF08CX\u5468\uFF09", "Weekly display label mismatch");
}

void TestCodexSourceModeIndexMapping()
{
    Assert(SourceModeFromIndex(0) == kCodexSourceModeAuto, "mode index 0 should map to auto");
    Assert(SourceModeFromIndex(1) == kCodexSourceModeLocal, "mode index 1 should map to local");
    Assert(SourceModeFromIndex(2) == kCodexSourceModeOff, "mode index 2 should map to off");
    Assert(SourceModeFromIndex(99) == kCodexSourceModeAuto, "unexpected mode indices should fall back to auto");

    Assert(SourceModeIndex(kCodexSourceModeAuto) == 0, "auto mode should map to index 0");
    Assert(SourceModeIndex(kCodexSourceModeLocal) == 1, "local mode should map to index 1");
    Assert(SourceModeIndex(kCodexSourceModeOff) == 2, "off mode should map to index 2");
    Assert(SourceModeIndex(L"unexpected") == 0, "unexpected modes should fall back to auto index");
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

void TestCodexQuotaSessionJsonAcceptsOneWindow()
{
    const std::string session_line =
        R"({"timestamp":"2026-05-14T06:37:42.496Z","type":"event_msg","payload":{"type":"token_count","rate_limits":{"primary":{"used_percent":7.0,"window_minutes":300,"resets_at":1778758532},"plan_type":"plus"}}})";

    CodexQuotaSnapshot snapshot;
    std::wstring error_message;
    Assert(ParseCodexQuotaSnapshotFromLogEntry(session_line, 0, &snapshot, &error_message), "session token_count with one window should parse");
    Assert(snapshot.five_hour.remaining_percent == 93, "one-window session five-hour remaining percent mismatch");
    Assert(snapshot.weekly.remaining_percent == -1, "one-window session should leave weekly unavailable");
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

void TestCodexQuotaSessionScanUsesNewestEventAcrossFiles()
{
    const std::filesystem::path root = std::filesystem::temp_directory_path() / L"TokenMonitorCodexSessionTimestampTest";
    std::filesystem::remove_all(root);
    const std::filesystem::path session_dir = root / L"sessions" / L"2026" / L"05" / L"14";
    std::filesystem::create_directories(session_dir);
    const std::filesystem::path newer_file = session_dir / L"newer-file.jsonl";
    const std::filesystem::path older_file = session_dir / L"older-file.jsonl";

    {
        std::ofstream output(newer_file);
        output << R"({"timestamp":"2026-05-14T06:35:41.948Z","type":"event_msg","payload":{"type":"token_count","rate_limits":{"primary":{"used_percent":9.0,"window_minutes":300,"resets_at":1778758532},"plan_type":"plus"}}})" << "\n";
    }
    {
        std::ofstream output(older_file);
        output << R"({"timestamp":"2026-05-14T06:37:42.496Z","type":"event_msg","payload":{"type":"token_count","rate_limits":{"primary":{"used_percent":2.0,"window_minutes":300,"resets_at":1778758532},"plan_type":"plus"}}})" << "\n";
    }
    std::filesystem::last_write_time(newer_file, std::filesystem::file_time_type::clock::now());
    std::filesystem::last_write_time(older_file, std::filesystem::file_time_type::clock::now() - std::chrono::hours(1));

    CodexQuotaSnapshot snapshot;
    std::wstring error_message;
    Assert(TryReadLatestCodexSessionQuotaSnapshot(root.wstring(), &snapshot, &error_message), "session scan should find a valid event across files");
    Assert(snapshot.source_timestamp_unix == 1778740662, "session scan should choose the newest event timestamp rather than file modification order");
    Assert(snapshot.five_hour.remaining_percent == 98, "session scan should return the newest event quota");

    std::filesystem::remove_all(root);
}

void TestCodexQuotaLocalScanFallsBackToArchivedSessions()
{
    const std::filesystem::path root = std::filesystem::temp_directory_path() / L"TokenMonitorCodexArchivedSessionTest";
    std::filesystem::remove_all(root);
    const std::filesystem::path archived_dir = root / L"archived_sessions";
    std::filesystem::create_directories(archived_dir);
    const std::filesystem::path archived_file = archived_dir / L"archived-rollout.jsonl";

    std::ofstream output(archived_file);
    output << R"({"timestamp":"2026-05-14T06:37:42.496Z","type":"event_msg","payload":{"type":"token_count","rate_limits":{"primary":{"used_percent":3.0,"window_minutes":300,"resets_at":1778758532},"secondary":{"used_percent":72.0,"window_minutes":10080,"resets_at":1778751676},"plan_type":"plus"}}})" << "\n";
    output.close();

    CodexQuotaSnapshot snapshot;
    std::wstring error_message;
    Assert(TryReadLocalCodexQuotaSnapshot(root.wstring(), &snapshot, &error_message), "local quota scan should fall back to archived_sessions");
    Assert(snapshot.source_name == L"local-archived-session", "archived session scan should identify the archived source");
    Assert(snapshot.five_hour.remaining_percent == 97, "archived session five-hour remaining percent mismatch");
    Assert(snapshot.weekly.remaining_percent == 28, "archived session weekly remaining percent mismatch");

    std::filesystem::remove_all(root);
}

void TestCodexQuotaModeAwareEntryFallsBackToArchivedSessions()
{
    const std::filesystem::path root = std::filesystem::temp_directory_path() / L"TokenMonitorCodexModeAwareArchivedSessionTest";
    std::filesystem::remove_all(root);
    const std::filesystem::path archived_dir = root / L"archived_sessions";
    std::filesystem::create_directories(archived_dir);
    const std::filesystem::path archived_file = archived_dir / L"archived-rollout.jsonl";

    std::ofstream output(archived_file);
    output << R"({"timestamp":"2026-05-14T06:37:42.496Z","type":"event_msg","payload":{"type":"token_count","rate_limits":{"primary":{"used_percent":4.0,"window_minutes":300,"resets_at":1778758532},"secondary":{"used_percent":73.0,"window_minutes":10080,"resets_at":1778751676},"plan_type":"plus"}}})" << "\n";
    output.close();

    CodexQuotaSnapshot snapshot;
    std::wstring error_message;
    Assert(TryReadCodexQuotaSnapshotForMode(L"local", root.wstring(), &snapshot, &error_message), "mode-aware local quota entry should fall back to archived_sessions");
    Assert(snapshot.source_name == L"local-archived-session", "mode-aware local quota entry should keep the archived session source");
    Assert(snapshot.five_hour.remaining_percent == 96, "mode-aware local quota entry five-hour remaining percent mismatch");
    Assert(snapshot.weekly.remaining_percent == 27, "mode-aware local quota entry weekly remaining percent mismatch");

    std::filesystem::remove_all(root);
}

void TestCodexLocalReaderChoosesNewestCompleteEventAcrossDirectories()
{
    const auto root = std::filesystem::temp_directory_path() /
        (L"TokenMonitorLatestEvent-" + std::to_wstring(std::chrono::steady_clock::now().time_since_epoch().count()));
    std::filesystem::create_directories(root / L"sessions");
    std::filesystem::create_directories(root / L"archived_sessions");
    {
        std::ofstream session(root / L"sessions" / L"old.jsonl");
        session << R"({"timestamp":"2026-09-13T10:00:00Z","type":"event_msg","payload":{"type":"token_count","rate_limits":{"primary":{"used_percent":10,"window_minutes":300,"resets_at":2000000000},"secondary":{"used_percent":10,"window_minutes":10080,"resets_at":2000000000}}}})" << '\n';
        std::ofstream archived(root / L"archived_sessions" / L"new.jsonl");
        archived << R"({"timestamp":"2026-09-15T10:00:00Z","type":"event_msg","payload":{"type":"token_count","rate_limits":{"secondary":{"used_percent":75,"window_minutes":10080,"resets_at":2000000000}}}})" << '\n';
    }
    CodexQuotaSnapshot snapshot;
    std::wstring error;
    Assert(TryReadLocalCodexQuotaSnapshot(root.wstring(), &snapshot, &error), "local reader should find an event");
    Assert(snapshot.weekly.remaining_percent == 25 && snapshot.five_hour.remaining_percent < 0,
        "new archive must replace the whole older session snapshot");
    Assert(TryReadCodexQuotaSnapshotForMode(L"local", root.wstring(), &snapshot, &error) &&
        snapshot.source_name == L"local-archived-session", "mode entry must use the newest local event");
    {
        std::ofstream session(root / L"sessions" / L"newer.jsonl");
        session << R"({"timestamp":"2026-09-16T10:00:00Z","type":"event_msg","payload":{"type":"token_count","rate_limits":{"primary":{"used_percent":30,"window_minutes":300,"resets_at":2000000000}}}})" << '\n';
    }
    Assert(TryReadCodexQuotaSnapshotForMode(L"local", root.wstring(), &snapshot, &error) &&
        snapshot.five_hour.remaining_percent == 70 && snapshot.weekly.remaining_percent < 0,
        "a newer ordinary session must replace the archive without merging windows");
    std::filesystem::remove_all(root);
}

void TestCodexProviderRejectsRepeatedStaleLocalSessionEvent()
{
    const std::filesystem::path root = std::filesystem::temp_directory_path() / L"TokenMonitorCodexStaleProviderTest";
    std::filesystem::remove_all(root);
    const std::filesystem::path session_dir = root / L"sessions" / L"2026" / L"05" / L"14";
    std::filesystem::create_directories(session_dir);
    const std::filesystem::path session_file = session_dir / L"stale-rollout.jsonl";

    std::ofstream output(session_file);
    output << R"({"timestamp":"2026-05-14T06:37:42.496Z","type":"event_msg","payload":{"type":"token_count","rate_limits":{"primary":{"used_percent":4.0,"window_minutes":300,"resets_at":1778758532},"secondary":{"used_percent":73.0,"window_minutes":10080,"resets_at":1778751676},"plan_type":"plus"}}})" << "\n";
    output.close();

    CodexProvider provider(L"local", root.wstring());
    const ProviderPollResult first = provider.Poll();
    const ProviderPollResult second = provider.Poll();
    Assert(!first.success, "Codex provider should reject a local event older than its cache threshold");
    Assert(!second.success, "rereading the same stale local event must not refresh its age");
    Assert(first.error_message.find(L"\u8fc7\u671f") != std::wstring::npos, "stale local event should return a safe summary error");

    std::filesystem::remove_all(root);
}

void TestCodexProviderRejectsOldLocalSnapshotWithActiveWindow()
{
    const std::filesystem::path root = std::filesystem::temp_directory_path() / L"TokenMonitorCodexActiveWindowTest";
    std::filesystem::remove_all(root);
    const std::filesystem::path session_dir = root / L"sessions" / L"2026" / L"05" / L"14";
    std::filesystem::create_directories(session_dir);
    const std::filesystem::path session_file = session_dir / L"active-window-rollout.jsonl";

    std::ofstream output(session_file);
    output << R"({"timestamp":"2026-05-14T06:37:42.496Z","type":"event_msg","payload":{"type":"token_count","rate_limits":{"primary":{"used_percent":5.0,"window_minutes":10080,"resets_at":2000000000},"plan_type":"plus"}}})" << "\n";
    output.close();

    CodexProvider provider(L"local", root.wstring());
    const ProviderPollResult result = provider.Poll();
    Assert(!result.success, "future quota reset must not make an old event fresh");
    Assert(result.weekly.availability == MetricAvailability::NotProvided, "stale quota must be unavailable");

    std::filesystem::remove_all(root);
}

void TestCodexQuotaReadSourceOrderHonorsMode()
{
    AssertSourceOrderEquals(
        BuildCodexQuotaReadSourceOrder(L"auto"),
        {CodexQuotaReadSource::Rpc, CodexQuotaReadSource::LocalSession, CodexQuotaReadSource::LocalArchivedSession},
        "auto mode should read RPC, active sessions, then archived sessions");

    AssertSourceOrderEquals(
        BuildCodexQuotaReadSourceOrder(L"local"),
        {CodexQuotaReadSource::LocalSession, CodexQuotaReadSource::LocalArchivedSession},
        "local mode should read active sessions then archived sessions");

    AssertSourceOrderEquals(
        BuildCodexQuotaReadSourceOrder(L"off"),
        {},
        "off mode should not read any source");
}

void TestCodexRpcTranscriptParsesBothWindows()
{
    const std::vector<std::string> stdout_lines = {
        R"({"id":"initialize_1","result":{}})",
        R"({"id":"rate_limits_read_1","result":{"planType":"plus","rateLimits":{"primary":{"usedPercent":27,"windowDurationMins":300,"resetsAt":1778758558},"secondary":{"usedPercent":61,"windowDurationMins":10080,"resetsAt":1778751676}}}})"
    };

    CodexQuotaSnapshot snapshot;
    std::wstring error_message;
    Assert(ParseCodexRpcTranscript(stdout_lines, 1778743322, &snapshot, &error_message), "RPC response with both quota windows should parse");
    Assert(snapshot.plan_type == L"plus", "RPC plan type mismatch");
    Assert(snapshot.five_hour.remaining_percent == 73, "RPC five-hour remaining percent mismatch");
    Assert(snapshot.weekly.remaining_percent == 39, "RPC weekly remaining percent mismatch");
}

void TestCodexRpcTranscriptAcceptsWeeklyPrimaryWithoutSecondary()
{
    const std::vector<std::string> stdout_lines = {
        R"({"id":"rate_limits_read_1","result":{"rateLimits":{"primary":{"usedPercent":61,"windowDurationMins":10080,"resetsAt":1778751676},"secondary":null}}})"
    };

    CodexQuotaSnapshot snapshot;
    std::wstring error_message;
    Assert(ParseCodexRpcTranscript(stdout_lines, 1778743322, &snapshot, &error_message), "RPC response with only the weekly primary window should parse");
    Assert(snapshot.five_hour.remaining_percent == -1, "weekly-only RPC response must leave five-hour unavailable");
    Assert(snapshot.weekly.remaining_percent == 39, "weekly-only RPC response weekly remaining percent mismatch");
}

void TestCodexRpcTranscriptAcceptsFiveHourPrimaryWithoutSecondary()
{
    const std::vector<std::string> stdout_lines = {
        R"({"id":"rate_limits_read_1","result":{"rateLimits":{"primary":{"usedPercent":27,"windowDurationMins":300,"resetsAt":1778758558}}}})"
    };

    CodexQuotaSnapshot snapshot;
    std::wstring error_message;
    Assert(ParseCodexRpcTranscript(stdout_lines, 1778743322, &snapshot, &error_message), "RPC response with only the five-hour primary window should parse");
    Assert(snapshot.five_hour.remaining_percent == 73, "five-hour-only RPC response remaining percent mismatch");
    Assert(snapshot.weekly.remaining_percent == -1, "five-hour-only RPC response must leave weekly unavailable");
}

void TestCodexRpcLimitIdCodexTakesPrecedence()
{
    const std::vector<std::string> stdout_lines = {
        R"({"id":"rate_limits_read_1","result":{"rateLimitsByLimitId":{"codex":{"primary":{"usedPercent":27,"windowDurationMins":300,"resetsAt":1778758558},"secondary":{"usedPercent":61,"windowDurationMins":10080,"resetsAt":1778751676}}},"rateLimits":{"primary":{"usedPercent":99,"windowDurationMins":300,"resetsAt":1778758558},"secondary":{"usedPercent":99,"windowDurationMins":10080,"resetsAt":1778751676}}}})"
    };

    CodexQuotaSnapshot snapshot;
    std::wstring error_message;
    Assert(ParseCodexRpcTranscript(stdout_lines, 1778743322, &snapshot, &error_message), "RPC response with codex limit id should parse");
    Assert(snapshot.five_hour.remaining_percent == 73, "rateLimitsByLimitId.codex should override compatibility rateLimits");
    Assert(snapshot.weekly.remaining_percent == 39, "rateLimitsByLimitId.codex weekly window should override compatibility rateLimits");
}

void TestCodexRpcDoesNotMixDifferentLimitGroups()
{
    CodexQuotaSnapshot other;
    Assert(!ParseCodexRpcTranscript({
        R"({"id":"rate_limits_read_1","result":{"rateLimits":{"limitId":"other","primary":{"usedPercent":50,"windowDurationMins":300}}}})" },
        1778743322, &other, nullptr), "foreign compatibility group ignored");
    Assert(ParseCodexRpcTranscript({
        R"({"id":"rate_limits_read_1","result":{"rateLimits":{"primary":null,"secondary":null}}})" },
        1778743322, &other, nullptr) && other.explicit_empty, "empty compatibility group clears previous windows");
    const std::vector<std::string> stdout_lines = {
        R"({"id":"rate_limits_read_1","result":{"rateLimitsByLimitId":{"codex":{"primary":{"usedPercent":99,"windowDurationMins":60,"resetsAt":1778758558}}},"rateLimits":{"primary":{"usedPercent":27,"windowDurationMins":300,"resetsAt":1778758558},"secondary":{"usedPercent":61,"windowDurationMins":10080,"resetsAt":1778751676}}}})"
    };

    CodexQuotaSnapshot snapshot;
    std::wstring error_message;
    Assert(ParseCodexRpcTranscript(stdout_lines, 1778743322, &snapshot, &error_message) &&
        snapshot.explicit_empty && !snapshot.has_data, "authoritative group must suppress generic windows");
}

void TestCodexRpcTranscriptIgnoresUnknownDurations()
{
    const std::vector<std::string> stdout_lines = {
        R"({"id":"rate_limits_read_1","result":{"rateLimits":{"primary":{"usedPercent":27,"windowDurationMins":60,"resetsAt":1778758558},"secondary":{"usedPercent":61,"windowDurationMins":1440,"resetsAt":1778751676}}}})"
    };

    CodexQuotaSnapshot snapshot;
    std::wstring error_message;
    Assert(!ParseCodexRpcTranscript(stdout_lines, 1778743322, &snapshot, &error_message), "unknown RPC window durations should not produce a snapshot");
    Assert(snapshot.five_hour.remaining_percent == -1, "unknown durations must not become five-hour quota");
    Assert(snapshot.weekly.remaining_percent == -1, "unknown durations must not become weekly quota");
}

void TestCodexRpcRequestSequenceUsesStatefulInitialization()
{
    const std::vector<std::string> request_lines = BuildCodexRpcRequestLines();
    Assert(request_lines.size() == 3, "rpc request sequence should contain initialize, initialized, and rate-limits requests");
    Assert(request_lines[0].find("\"method\":\"initialize\"") != std::string::npos, "first rpc request should initialize");
    Assert(request_lines[0].find("protocolVersion") == std::string::npos, "initialize request should not send protocolVersion");
    Assert(request_lines[1].find("\"method\":\"initialized\"") != std::string::npos, "second rpc request should send initialized");
    Assert(request_lines[1].find("notifications/initialized") == std::string::npos, "initialized request should not use the old notification method");
    Assert(request_lines[2].find("\"method\":\"account/rateLimits/read\"") != std::string::npos, "third rpc request should read rate limits");
}

void TestCodexRpcSequencerWithholdsRequestsUntilInitializeSucceeds()
{
    CodexRpcRequestSequencer sequencer;
    const std::optional<std::string> initialize_request = sequencer.TakeNextRequest();
    Assert(initialize_request.has_value() && initialize_request->find("\"method\":\"initialize\"") != std::string::npos, "sequencer should send initialize first");
    Assert(!sequencer.TakeNextRequest().has_value(), "sequencer must withhold initialized before initialize succeeds");

    sequencer.ObserveResponse(R"({"id":"initialize_1","error":{"code":-1}})");
    Assert(!sequencer.TakeNextRequest().has_value(), "sequencer must keep requests withheld after initialize failure");

    sequencer.ObserveResponse(R"({"id":"initialize_1","result":{}})");
    const std::optional<std::string> initialized_request = sequencer.TakeNextRequest();
    Assert(initialized_request.has_value() && initialized_request->find("\"method\":\"initialized\"") != std::string::npos, "sequencer should release initialized after successful initialize");
    const std::optional<std::string> rate_limits_request = sequencer.TakeNextRequest();
    Assert(rate_limits_request.has_value() && rate_limits_request->find("\"method\":\"account/rateLimits/read\"") != std::string::npos, "sequencer should release rate-limits read only after initialized");
    Assert(!sequencer.TakeNextRequest().has_value(), "sequencer must wait for the rate-limits response before emitting more requests");
}

void TestCodexRpcDeadlineBoundsCleanupWait()
{
    Assert(GetCodexRpcRemainingTimeoutMs(1000, 8000, 8750) == 250, "deadline remaining time mismatch");
    Assert(BoundCodexRpcWaitToDeadline(1000, 8000, 8750, 2000) == 250, "cleanup wait must not exceed the remaining deadline");
    Assert(BoundCodexRpcWaitToDeadline(1000, 8000, 9000, 250) == 0, "cleanup wait must be zero after the deadline");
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
    Assert(normalized.five_hour.used_percent == -1, "expired five-hour window should become unavailable");
    Assert(normalized.five_hour.remaining_percent == -1, "expired five-hour remaining percent should become unavailable");
    Assert(normalized.five_hour.reset_at_unix == 1778577573, "expired five-hour window should keep the observed reset time");
    Assert(normalized.weekly.used_percent == 45, "weekly window should stay unchanged before its reset time");
    Assert(normalized.weekly.remaining_percent == 55, "weekly remaining percent should stay unchanged before its reset time");
}

void TestProviderMonitorPollsAllEnabledProvidersRegardlessOfSelection()
{
    for (const std::wstring& selected_provider : {L"deepseek", L"codex"})
    {
        MonitorFakeState state;
        state.callbacks[L"deepseek"] = []() { return MakeBalanceSuccess(88.0); };
        state.callbacks[L"codex"] = []() { return MakeCodexSuccess(true, true); };
        g_monitor_fake_state = &state;

        ProviderMonitorService service(BuildMonitorFakeDefinitions());
        service.ApplyConfiguration(BuildMonitorConfiguration(selected_provider, true, true));
        service.Start();

        WaitUntil([&service]() {
            const RuntimeSnapshot snapshot = service.GetSnapshot();
            const ProviderRuntimeSnapshot* deepseek = FindProviderRuntimeSnapshot(snapshot, L"deepseek");
            const ProviderRuntimeSnapshot* codex = FindProviderRuntimeSnapshot(snapshot, L"codex");
            return deepseek != nullptr && deepseek->has_success && codex != nullptr && codex->has_success;
        }, 2000, "all enabled providers should be polled regardless of settings-page selection");

        const RuntimeSnapshot snapshot = service.GetSnapshot();
        Assert(FindProviderRuntimeSnapshot(snapshot, L"deepseek") != nullptr, "deepseek runtime snapshot should exist");
        Assert(FindProviderRuntimeSnapshot(snapshot, L"codex") != nullptr, "codex runtime snapshot should exist");
        service.Stop();
        g_monitor_fake_state = nullptr;
    }
}

void TestProviderMonitorHonorsIndependentRefreshIntervals()
{
    MonitorFakeState state;
    state.callbacks[L"deepseek"] = []() { return MakeBalanceSuccess(50.0); };
    state.callbacks[L"codex"] = []() { return MakeCodexSuccess(true, true); };
    g_monitor_fake_state = &state;

    ProviderMonitorService service(BuildMonitorFakeDefinitions());
    service.ApplyConfiguration(BuildMonitorConfiguration(L"deepseek", true, true, 1, 2));
    service.Start();

    WaitUntil([&state]() {
        return ReadCount(state.poll_counts, L"deepseek", &state) >= 3 &&
            ReadCount(state.poll_counts, L"codex", &state) >= 2;
    }, 4000, "different refresh intervals should not suppress either provider");

    service.Stop();
    g_monitor_fake_state = nullptr;
}

void TestProviderMonitorGetSnapshotDoesNotBlockDuringPoll()
{
    MonitorFakeState state;
    std::atomic<bool> poll_started = false;
    state.callbacks[L"deepseek"] = [&poll_started]() {
        poll_started = true;
        std::this_thread::sleep_for(std::chrono::milliseconds(300));
        return MakeBalanceSuccess(50.0);
    };
    state.callbacks[L"codex"] = []() { return MakeCodexSuccess(true, true); };
    g_monitor_fake_state = &state;

    ProviderMonitorService service(BuildMonitorFakeDefinitions());
    service.ApplyConfiguration(BuildMonitorConfiguration(L"deepseek", true, false));
    service.Start();
    WaitUntil([&poll_started]() { return poll_started.load(); }, 1000, "blocking provider poll did not start");

    const auto begin = std::chrono::steady_clock::now();
    const RuntimeSnapshot snapshot = service.GetSnapshot();
    const auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - begin);

    Assert(FindProviderRuntimeSnapshot(snapshot, L"deepseek") == nullptr, "snapshot should still be empty while the first poll blocks");

    Assert(elapsed.count() < 50, "GetSnapshot should not block on provider I/O");
    service.Stop();
    g_monitor_fake_state = nullptr;
}

void TestProviderMonitorKeepsOtherProvidersRefreshingWhileOnePollBlocks()
{
    MonitorFakeState state;
    std::atomic<bool> deepseek_poll_started = false;
    state.callbacks[L"deepseek"] = [&deepseek_poll_started]() {
        deepseek_poll_started = true;
        std::this_thread::sleep_for(std::chrono::milliseconds(3000));
        return MakeBalanceSuccess(50.0);
    };
    state.callbacks[L"codex"] = []() { return MakeCodexSuccess(true, true); };
    g_monitor_fake_state = &state;

    ProviderMonitorService service(BuildMonitorFakeDefinitions());
    service.ApplyConfiguration(BuildMonitorConfiguration(L"deepseek", true, true, 30, 1));
    service.Start();
    WaitUntil([&deepseek_poll_started]() { return deepseek_poll_started.load(); }, 1000, "blocking DeepSeek poll did not start");
    WaitUntil([&state]() {
        return ReadCount(state.poll_counts, L"codex", &state) >= 2;
    }, 1800, "Codex should refresh while DeepSeek polling remains blocked");

    service.Stop();
    g_monitor_fake_state = nullptr;
}

void TestProviderMonitorPartialSuccessReplacesPriorSnapshot()
{
    MonitorFakeState state;
    state.callbacks[L"deepseek"] = []() { return MakeBalanceSuccess(50.0); };
    state.callbacks[L"codex"] = []() { return MakeCodexSuccess(true, true); };
    g_monitor_fake_state = &state;

    ProviderMonitorService service(BuildMonitorFakeDefinitions(), []() { return 1010LL; });
    service.ApplyConfiguration(BuildMonitorConfiguration(L"codex", false, true));
    service.Start();
    WaitUntil([&service]() {
        const RuntimeSnapshot snapshot = service.GetSnapshot();
        const ProviderRuntimeSnapshot* codex = FindProviderRuntimeSnapshot(snapshot, L"codex");
        return codex != nullptr && codex->latest_result.five_hour.availability == MetricAvailability::Available;
    }, 2000, "first Codex poll did not publish both windows");

    {
        std::lock_guard<std::mutex> lock(state.mutex);
        state.callbacks[L"codex"] = []() { return MakeCodexSuccess(false, true, 1010); };
    }
    service.RequestImmediateRefresh();
    WaitUntil([&service]() {
        const RuntimeSnapshot snapshot = service.GetSnapshot();
        const ProviderRuntimeSnapshot* codex = FindProviderRuntimeSnapshot(snapshot, L"codex");
        return codex != nullptr && codex->latest_result.fetched_at_unix == 1010 &&
            codex->latest_result.five_hour.availability == MetricAvailability::NotProvided;
    }, 2000, "second Codex poll did not publish the partial replacement");

    const RuntimeSnapshot snapshot = service.GetSnapshot();
    const ProviderRuntimeSnapshot* codex = FindProviderRuntimeSnapshot(snapshot, L"codex");
    Assert(codex != nullptr, "Codex runtime snapshot should exist after success");
    Assert(codex->latest_result.five_hour.availability == MetricAvailability::NotProvided, "partial Codex success must clear an older five-hour value");
    Assert(codex->latest_result.weekly.availability == MetricAvailability::Available, "partial Codex success should keep its current weekly value");
    service.Stop();
    g_monitor_fake_state = nullptr;
}

void TestProviderMonitorFailureRetainsFreshCacheThenExpiresIt()
{
    MonitorFakeState state;
    std::atomic<long long> now_unix = 1000;
    state.callbacks[L"deepseek"] = []() { return MakeBalanceSuccess(100.0, 1000); };
    state.callbacks[L"codex"] = []() { return MakeCodexSuccess(true, true); };
    g_monitor_fake_state = &state;

    ProviderMonitorService service(BuildMonitorFakeDefinitions(), [&now_unix]() { return now_unix.load(); });
    service.ApplyConfiguration(BuildMonitorConfiguration(L"deepseek", true, false, 30, 30));
    service.Start();
    WaitUntil([&service]() {
        const RuntimeSnapshot snapshot = service.GetSnapshot();
        const ProviderRuntimeSnapshot* deepseek = FindProviderRuntimeSnapshot(snapshot, L"deepseek");
        return deepseek != nullptr && deepseek->has_success;
    }, 2000, "initial DeepSeek poll did not publish a success");

    {
        std::lock_guard<std::mutex> lock(state.mutex);
        state.callbacks[L"deepseek"] = []() {
            ProviderPollResult failure;
            failure.error_message = L"timeout";
            return failure;
        };
    }
    now_unix = 1300;
    service.RequestImmediateRefresh();
    WaitUntil([&service]() {
        const RuntimeSnapshot snapshot = service.GetSnapshot();
        const ProviderRuntimeSnapshot* deepseek = FindProviderRuntimeSnapshot(snapshot, L"deepseek");
        return deepseek != nullptr && deepseek->last_request_failed && !deepseek->is_stale;
    }, 2000, "fresh-cache failure was not published");

    const RuntimeSnapshot fresh_snapshot = service.GetSnapshot();
    const ProviderRuntimeSnapshot* fresh_failure = FindProviderRuntimeSnapshot(fresh_snapshot, L"deepseek");
    Assert(fresh_failure != nullptr && fresh_failure->last_request_failed, "provider failure should be recorded");
    Assert(!fresh_failure->is_stale, "cache age equal to the stale threshold should remain fresh");
    Assert(fresh_failure->latest_result.balance.has_value(), "fresh failure should retain the last successful balance");

    now_unix = 1301;
    service.RequestImmediateRefresh();
    WaitUntil([&service]() {
        const RuntimeSnapshot snapshot = service.GetSnapshot();
        const ProviderRuntimeSnapshot* deepseek = FindProviderRuntimeSnapshot(snapshot, L"deepseek");
        return deepseek != nullptr && deepseek->is_stale;
    }, 2000, "stale-cache failure was not published");

    const RuntimeSnapshot stale_snapshot = service.GetSnapshot();
    const ProviderRuntimeSnapshot* stale_failure = FindProviderRuntimeSnapshot(stale_snapshot, L"deepseek");
    Assert(stale_failure != nullptr && stale_failure->is_stale, "cache older than the stale threshold should be stale");
    Assert(!stale_failure->latest_result.balance.has_value(), "stale provider balance must become unavailable");
    service.Stop();
    g_monitor_fake_state = nullptr;
}

void TestProviderMonitorExpiresCodexCacheFromSourceEventTime()
{
    MonitorFakeState state;
    std::atomic<long long> now_unix = 1299;
    state.callbacks[L"codex"] = []() { return MakeCodexSuccess(true, true, 1000); };
    g_monitor_fake_state = &state;

    ProviderMonitorService service(BuildMonitorFakeDefinitions(), [&now_unix]() { return now_unix.load(); });
    service.ApplyConfiguration(BuildMonitorConfiguration(L"codex", false, true, 30, 30));
    service.Start();
    WaitUntil([&service]() {
        const RuntimeSnapshot snapshot = service.GetSnapshot();
        const ProviderRuntimeSnapshot* codex = FindProviderRuntimeSnapshot(snapshot, L"codex");
        return codex != nullptr && codex->has_success;
    }, 2000, "near-expiry Codex source event was not published");

    {
        std::lock_guard<std::mutex> lock(state.mutex);
        state.callbacks[L"codex"] = []() {
            ProviderPollResult failure;
            failure.error_message = L"refresh failed";
            return failure;
        };
    }
    now_unix = 1301;
    service.RequestImmediateRefresh();
    WaitUntil([&service]() {
        const RuntimeSnapshot snapshot = service.GetSnapshot();
        const ProviderRuntimeSnapshot* codex = FindProviderRuntimeSnapshot(snapshot, L"codex");
        return codex != nullptr && codex->last_request_failed;
    }, 2000, "failed Codex refresh was not published");

    const RuntimeSnapshot snapshot = service.GetSnapshot();
    const ProviderRuntimeSnapshot* codex = FindProviderRuntimeSnapshot(snapshot, L"codex");
    Assert(codex != nullptr && codex->is_stale, "Codex cache must expire from source event time rather than poll receipt time");
    Assert(!codex->has_success, "expired Codex source data must no longer be UI-visible as successful");
    Assert(codex->latest_result.five_hour.availability == MetricAvailability::NotProvided, "expired five-hour data must become unavailable immediately");
    Assert(codex->latest_result.weekly.availability == MetricAvailability::NotProvided, "expired weekly data must become unavailable immediately");

    service.Stop();
    g_monitor_fake_state = nullptr;
}

void TestProviderMonitorExpiresWithoutAnotherPollAndRecovers()
{
    MonitorFakeState state;
    std::atomic<long long> now = 1000;
    state.callbacks[L"codex"] = []() {
        auto result = MakeCodexSuccess(true, true, 1000);
        result.monthly = result.weekly;
        return result;
    };
    g_monitor_fake_state = &state;
    ProviderMonitorService service(BuildMonitorFakeDefinitions(), [&]() { return now.load(); });
    service.ApplyConfiguration(BuildMonitorConfiguration(L"codex", false, true, 30, 120));
    service.Start();
    WaitUntil([&]() {
        const auto snapshot = service.GetSnapshot();
        const auto* value = FindProviderRuntimeSnapshot(snapshot, L"codex");
        return value && value->has_success;
    }, 2000, "initial snapshot missing");
    now = 1360;
    Assert(!service.GetSnapshot().providers.at(L"codex").is_stale, "threshold equality should remain fresh");
    now = 1361;
    const auto expired = service.GetSnapshot().providers.at(L"codex");
    Assert(expired.is_stale && !expired.has_success && expired.last_success_at_unix == 1000,
        "elapsed time alone must expire the cache and retain its timestamp");
    Assert(expired.latest_result.five_hour.availability == MetricAvailability::NotProvided &&
        expired.latest_result.weekly.availability == MetricAvailability::NotProvided &&
        expired.latest_result.monthly.availability == MetricAvailability::NotProvided,
        "all expired quota windows must be hidden");
    {
        std::lock_guard<std::mutex> lock(state.mutex);
        state.callbacks[L"codex"] = []() { return MakeCodexSuccess(false, true, 1361); };
    }
    service.RequestImmediateRefresh();
    WaitUntil([&]() {
        const auto value = service.GetSnapshot().providers.at(L"codex");
        return value.has_success && !value.is_stale && value.last_success_at_unix == 1361;
    }, 2000, "new success must restore fresh values");
    service.Stop();
    g_monitor_fake_state = nullptr;
}

void TestProviderMonitorIdentityChangesAndSaveFailures()
{
    const auto root = std::filesystem::temp_directory_path() /
        (L"TokenMonitorSaveTest-" + std::to_wstring(std::chrono::steady_clock::now().time_since_epoch().count()));
    std::filesystem::create_directories(root);
    LoadedConfiguration configuration = BuildMonitorConfiguration(L"deepseek", true, false);
    std::wstring first_key, same_key, other_key, error;
    Assert(EncryptStringForCurrentUser(L"test-account-a", &first_key, &error) &&
        EncryptStringForCurrentUser(L"test-account-a", &same_key, &error) &&
        EncryptStringForCurrentUser(L"test-account-b", &other_key, &error), "test encryption failed");
    configuration.settings.EnsureProviderSettingsEntry(L"deepseek").api_key_encrypted = first_key;
    auto& daily = configuration.persisted_state.provider_states[L"deepseek"];
    daily.currency = L"CNY";
    daily.last_day_key = L"2026-09-15";
    daily.opening_balance = 110;
    daily.last_balance_snapshot = 90;
    ProviderMonitorService service(BuildMonitorFakeDefinitions());
    service.SetConfigPath((root / L"settings.json").wstring());
    Assert(service.ApplyConfiguration(configuration, &error), "initial configuration should save");
    auto same_account = configuration;
    same_account.settings.EnsureProviderSettingsEntry(L"deepseek").api_key_encrypted = same_key;
    same_account.settings.selected_provider = L"codex";
    same_account.persisted_state.provider_states.clear();
    Assert(service.ApplyConfiguration(same_account, &error), "same-account settings should save");
    Assert(service.GetConfiguration().persisted_state.provider_states.at(L"deepseek").opening_balance == 110,
        "reencryption and page selection must preserve the daily baseline");
    const auto saved = LoadConfiguration((root / L"settings.json").wstring(), &error);
    ProviderBalanceSnapshot balance;
    balance.currency = L"CNY";
    balance.total_balance = 89;
    Assert(UpdateDailySpendState(saved.persisted_state.provider_states.at(L"deepseek"), balance,
        L"2026-09-15", L"12:00").state.today_spend == 21, "top-up-adjusted baseline must survive disk round trip");

    auto changed = service.GetConfiguration();
    changed.settings.EnsureProviderSettingsEntry(L"deepseek").currency_preference = L"USD";
    Assert(service.ApplyConfiguration(changed, &error), "currency change should save");
    Assert(service.GetConfiguration().persisted_state.provider_states.count(L"deepseek") == 0,
        "currency preference changes must discard incompatible state");
    ProviderMonitorService account_service(BuildMonitorFakeDefinitions());
    account_service.SetConfigPath((root / L"account-settings.json").wstring());
    Assert(account_service.ApplyConfiguration(configuration), "account-change test must start with persisted state");
    auto changed_key = configuration;
    changed_key.settings.EnsureProviderSettingsEntry(L"deepseek").api_key_encrypted = other_key;
    account_service.ApplyConfiguration(changed_key);
    Assert(account_service.GetConfiguration().persisted_state.provider_states.count(L"deepseek") == 0,
        "different API keys must not inherit another account's baseline");

    const auto blocked = root / L"not-a-directory";
    { std::ofstream file(blocked); file << "fixture"; }
    service.SetConfigPath((blocked / L"settings.json").wstring());
    Assert(!service.ApplyConfiguration(configuration, &error) && !error.empty(), "save failure must reach the caller");
    Assert(!service.GetSnapshot().persistence_error.empty(), "save failure must remain visible to presentation");
    service.SetConfigPath((root / L"settings.json").wstring());
    Assert(service.ApplyConfiguration(configuration, &error) && error.empty() &&
        service.GetSnapshot().persistence_error.empty(), "successful retry must clear the warning");
    std::filesystem::remove_all(root);
}

void TestProviderMonitorDoesNotConstructDisabledProviders()
{
    MonitorFakeState state;
    state.callbacks[L"deepseek"] = []() { return MakeBalanceSuccess(50.0); };
    state.callbacks[L"codex"] = []() { return MakeCodexSuccess(true, true); };
    g_monitor_fake_state = &state;

    ProviderMonitorService service(BuildMonitorFakeDefinitions());
    service.ApplyConfiguration(BuildMonitorConfiguration(L"deepseek", false, false));
    service.Start();
    std::this_thread::sleep_for(std::chrono::milliseconds(150));

    Assert(ReadCount(state.construct_counts, L"deepseek", &state) == 0, "disabled DeepSeek provider must not be constructed");
    Assert(ReadCount(state.construct_counts, L"codex", &state) == 0, "disabled Codex provider must not be constructed");
    service.Stop();
    g_monitor_fake_state = nullptr;
}

void TestProviderMonitorKeepsUnchangedAdapters()
{
    MonitorFakeState state;
    state.callbacks[L"deepseek"] = []() { return MakeBalanceSuccess(50.0); };
    state.callbacks[L"codex"] = []() { return MakeCodexSuccess(true, true); };
    g_monitor_fake_state = &state;

    ProviderMonitorService service(BuildMonitorFakeDefinitions());
    service.ApplyConfiguration(BuildMonitorConfiguration(L"codex", false, true));
    service.Start();
    WaitUntil([&state]() {
        return ReadCount(state.construct_counts, L"codex", &state) >= 1 &&
            ReadCount(state.poll_counts, L"codex", &state) >= 1;
    }, 2000, "Codex adapter was not initially constructed and polled");
    const int initial_codex_poll_count = ReadCount(state.poll_counts, L"codex", &state);

    service.ApplyConfiguration(BuildMonitorConfiguration(L"deepseek", true, true));
    WaitUntil([&state]() {
        return ReadCount(state.construct_counts, L"deepseek", &state) >= 1 &&
            ReadCount(state.poll_counts, L"deepseek", &state) >= 1;
    }, 2000, "newly enabled provider should poll immediately");

    service.Stop();
    Assert(ReadCount(state.construct_counts, L"codex", &state) == 1 &&
        ReadCount(state.poll_counts, L"codex", &state) == initial_codex_poll_count,
        "unrelated settings should not restart the CLI");
    g_monitor_fake_state = nullptr;
}

void TestProviderMonitorMergesNewPersistedStateIntoStaleOptionsConfiguration()
{
    const std::filesystem::path test_path = std::filesystem::current_path() / L"trafficmonitor_stale_options_state_test_config.json";
    MonitorFakeState state;
    state.callbacks[L"deepseek"] = []() { return MakeBalanceSuccess(100.0); };
    state.callbacks[L"codex"] = []() { return MakeCodexSuccess(true, true); };
    g_monitor_fake_state = &state;

    LoadedConfiguration stale_options = BuildMonitorConfiguration(L"deepseek", true, false);
    ProviderMonitorService service(BuildMonitorFakeDefinitions());
    service.SetConfigPath(test_path.wstring());
    service.ApplyConfiguration(stale_options);
    service.Start();
    WaitUntil([&service]() {
        const LoadedConfiguration current = service.GetConfiguration();
        return current.persisted_state.provider_states.find(L"deepseek") != current.persisted_state.provider_states.end();
    }, 2000, "DeepSeek poll did not publish provider persisted state");

    stale_options.settings.selected_provider = L"codex";
    service.ApplyConfiguration(stale_options);

    const LoadedConfiguration merged = service.GetConfiguration();
    const auto merged_state = merged.persisted_state.provider_states.find(L"deepseek");
    Assert(merged_state != merged.persisted_state.provider_states.end(), "stale options must not erase newer monitor state");
    Assert(!merged_state->second.last_day_key.empty(), "merged provider state should retain the latest daily baseline");
    service.Stop();

    const LoadedConfiguration reloaded = LoadConfiguration(test_path.wstring());
    Assert(reloaded.persisted_state.provider_states.find(L"deepseek") != reloaded.persisted_state.provider_states.end(), "merged provider state should persist to disk");
    std::filesystem::remove(test_path);
    g_monitor_fake_state = nullptr;
}
#include "ProviderRegressionTests.inl"
}

int wmain(int argc, wchar_t** argv)
{
    try
    {
        if (argc > 1 && std::wstring(argv[1]) == L"app-server")
            return RunMockCli();
        if (argc == 4 && std::wstring(argv[1]) == L"--smoke")
        {
            SmokeTestPlugin(argv[2], argv[3]);
            std::cout << "DLL and options smoke tests passed." << std::endl;
            return 0;
        }
        TestCliDiscoveryAndReuse();
        TestIncrementalSessions();
        TestConfigurationBoundaries();
        TestRefreshAndReset();
        TestUnchangedBalanceDoesNotWrite();
        RunConfigurationPresentationTests();
        TestDailySpendCalculator();
        TestDeepSeekResponseParsing();
        TestOpenCodeResponseParsing();
        TestOpenCodeConfigPersistsApiKey();
        TestDeepSeekAdapterRetainsEncryptedSecretUntilPoll();
        TestProviderAdaptersSharePollContract();
        TestProviderCatalog();
        TestCodexCatalogUsesConfiguredRefreshInterval();
        TestProviderDialogLayoutMetadata();
        TestProviderDialogLayoutPlacements();
        TestProviderDialogTextCatalog();
        TestCodexSourceModeIndexMapping();
        TestCodexQuotaSessionJsonParsing();
        TestCodexQuotaSessionJsonAcceptsOneWindow();
        TestCodexQuotaSessionScanUsesLatestSnapshot();
        TestCodexQuotaSessionScanUsesNewestEventAcrossFiles();
        TestCodexQuotaLocalScanFallsBackToArchivedSessions();
        TestCodexQuotaModeAwareEntryFallsBackToArchivedSessions();
        TestCodexLocalReaderChoosesNewestCompleteEventAcrossDirectories();
        TestCodexProviderRejectsRepeatedStaleLocalSessionEvent();
        TestCodexProviderRejectsOldLocalSnapshotWithActiveWindow();
        TestCodexQuotaReadSourceOrderHonorsMode();
        TestCodexRpcTranscriptParsesBothWindows();
        TestCodexRpcTranscriptAcceptsWeeklyPrimaryWithoutSecondary();
        TestCodexRpcTranscriptAcceptsFiveHourPrimaryWithoutSecondary();
        TestCodexRpcLimitIdCodexTakesPrecedence();
        TestCodexRpcDoesNotMixDifferentLimitGroups();
        TestCodexRpcTranscriptIgnoresUnknownDurations();
        TestCodexRpcRequestSequenceUsesStatefulInitialization();
        TestCodexRpcSequencerWithholdsRequestsUntilInitializeSucceeds();
        TestCodexRpcDeadlineBoundsCleanupWait();
        TestCodexQuotaFreshnessRejectsStaleSnapshot();
        TestProviderMonitorPollsAllEnabledProvidersRegardlessOfSelection();
        TestProviderMonitorHonorsIndependentRefreshIntervals();
        TestProviderMonitorGetSnapshotDoesNotBlockDuringPoll();
        TestProviderMonitorKeepsOtherProvidersRefreshingWhileOnePollBlocks();
        TestProviderMonitorPartialSuccessReplacesPriorSnapshot();
        TestProviderMonitorFailureRetainsFreshCacheThenExpiresIt();
        TestProviderMonitorExpiresCodexCacheFromSourceEventTime();
        TestProviderMonitorExpiresWithoutAnotherPollAndRecovers();
        TestProviderMonitorIdentityChangesAndSaveFailures();
        TestProviderMonitorDoesNotConstructDisabledProviders();
        TestProviderMonitorKeepsUnchangedAdapters();
        TestProviderMonitorMergesNewPersistedStateIntoStaleOptionsConfiguration();
        std::cout << "All TokenMonitor tests passed.\n";
        return 0;
    }
    catch (const std::exception& exception)
    {
        std::cerr << "Test failure: " << exception.what() << '\n';
        return 1;
    }
}
