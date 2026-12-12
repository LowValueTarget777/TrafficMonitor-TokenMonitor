#include "../TokenMonitor/PluginPresentation.h"
#include "../TokenMonitor/core/ConfigStore.h"
#include "../TokenMonitor/core/JsonUtils.h"
#include "../TokenMonitor/OptionsDlg.h"

#include <filesystem>
#include <fstream>
#include <iterator>
#include <stdexcept>
#include <string>

namespace
{
void AssertConfigurationPresentation(bool condition, const char* message)
{
    if (!condition)
    {
        throw std::runtime_error(message);
    }
}

std::string ReadFile(const std::filesystem::path& path)
{
    std::ifstream input(path, std::ios::binary);
    return {std::istreambuf_iterator<char>(input), std::istreambuf_iterator<char>()};
}

void TestSchemaV2RoundTrip()
{
    LoadedConfiguration configuration;
    configuration.settings.selected_provider = L"codex";

    ProviderSettingsEntry& deepseek = configuration.settings.EnsureProviderSettingsEntry(L"deepseek");
    deepseek.api_key_encrypted = L"dpapi-ciphertext";
    deepseek.refresh_seconds = 45;
    deepseek.currency_preference = L"USD";
    deepseek.SetItemEnabled(kDeepSeekBalanceItemId, true);
    deepseek.SetItemEnabled(kDeepSeekTodaySpendItemId, false);

    ProviderSettingsEntry& codex = configuration.settings.EnsureProviderSettingsEntry(L"codex");
    codex.refresh_seconds = 180;
    codex.source_mode = kCodexSourceModeLocal;
    codex.SetItemEnabled(kCodexFiveHourItemId, true);
    codex.SetItemEnabled(kCodexWeeklyItemId, true);

    PersistedProviderState& state = configuration.persisted_state.provider_states[L"deepseek"];
    state.currency = L"USD";
    state.last_day_key = L"2026-07-14";
    state.opening_balance = 100.0;
    state.last_balance_snapshot = 97.5;
    state.last_balance_increase_at = L"2026-07-14 09:30:00";

    const std::filesystem::path path = std::filesystem::current_path() / L"configuration_v2_round_trip.json";
    std::wstring error;
    AssertConfigurationPresentation(SaveConfiguration(path.wstring(), configuration, &error), "schema v2 configuration should save");

    const std::string json = ReadFile(path);
    AssertConfigurationPresentation(json.find("\"schema_version\":2") != std::string::npos, "schema version must be exactly 2");
    AssertConfigurationPresentation(json.find("\"id\":\"deepseek\"") != std::string::npos, "DeepSeek entry must use id");
    AssertConfigurationPresentation(json.find("\"enabled_item_ids\":[\"DeepSeekBalance\"]") != std::string::npos, "enabled items must use stable IDs");
    AssertConfigurationPresentation(json.find("\"source_mode\":\"local\"") != std::string::npos, "Codex source mode must be persisted");
    AssertConfigurationPresentation(json.find("\"state\":{") != std::string::npos, "provider state object must be persisted");
    AssertConfigurationPresentation(json.find("\"provider\":") == std::string::npos, "flat provider compatibility field must not be saved");
    AssertConfigurationPresentation(json.find("codex_quota_mode") == std::string::npos, "retired Codex mode must not be saved");
    AssertConfigurationPresentation(json.find("month_spend") == std::string::npos, "retired month item must not be saved");

    const LoadedConfiguration loaded = LoadConfiguration(path.wstring(), &error);
    AssertConfigurationPresentation(loaded.persisted_state.provider_states.at(L"deepseek").currency == L"USD", "state currency should round trip");
    const ProviderSettingsEntry* loaded_deepseek = loaded.settings.FindProviderSettingsEntry(L"deepseek");
    const ProviderSettingsEntry* loaded_codex = loaded.settings.FindProviderSettingsEntry(L"codex");
    AssertConfigurationPresentation(loaded.settings.selected_provider == L"codex", "selected provider should round trip");
    AssertConfigurationPresentation(loaded_deepseek != nullptr && loaded_deepseek->api_key_encrypted == L"dpapi-ciphertext", "DeepSeek ciphertext should round trip");
    AssertConfigurationPresentation(loaded_deepseek != nullptr && loaded_deepseek->IsItemEnabled(kDeepSeekBalanceItemId), "DeepSeek balance item should round trip");
    AssertConfigurationPresentation(loaded_deepseek != nullptr && !loaded_deepseek->IsItemEnabled(kDeepSeekTodaySpendItemId), "disabled DeepSeek item should round trip");
    AssertConfigurationPresentation(loaded_codex != nullptr && loaded_codex->source_mode == kCodexSourceModeLocal, "Codex source mode should round trip");
    AssertConfigurationPresentation(loaded.persisted_state.provider_states.at(L"deepseek").last_balance_increase_at == L"2026-07-14 09:30:00", "daily state should round trip");
    std::filesystem::remove(path);
}

void TestLegacyFlatMigration()
{
    const std::filesystem::path path = std::filesystem::current_path() / L"configuration_legacy_flat.json";
    {
        std::ofstream output(path, std::ios::binary | std::ios::trunc);
        output << R"({
  "provider":"codex",
  "api_key_encrypted":"legacy-dpapi",
  "refresh_seconds":42,
  "currency_preference":"USD",
  "codex_quota_mode":"official",
  "codex_official_refresh_seconds":240,
  "enabled_items":{"balance":false,"today_spend":true,"month_spend":true,"codex_five_hour":true,"codex_weekly":false},
  "last_day_key":"2026-07-13",
  "opening_balance":"50.5",
  "last_balance_snapshot":"48.0"
})";
    }

    std::wstring error;
    const LoadedConfiguration loaded = LoadConfiguration(path.wstring(), &error);
    const ProviderSettingsEntry* deepseek = loaded.settings.FindProviderSettingsEntry(L"deepseek");
    const ProviderSettingsEntry* codex = loaded.settings.FindProviderSettingsEntry(L"codex");
    AssertConfigurationPresentation(deepseek != nullptr && deepseek->api_key_encrypted == L"legacy-dpapi", "legacy DPAPI ciphertext should migrate");
    AssertConfigurationPresentation(deepseek != nullptr && deepseek->refresh_seconds == 42, "legacy DeepSeek refresh should migrate");
    AssertConfigurationPresentation(deepseek != nullptr && !deepseek->IsItemEnabled(kDeepSeekBalanceItemId), "legacy balance flag should map to stable ID");
    AssertConfigurationPresentation(deepseek != nullptr && deepseek->IsItemEnabled(kDeepSeekTodaySpendItemId), "legacy today flag should map to stable ID");
    AssertConfigurationPresentation(codex != nullptr && codex->source_mode == kCodexSourceModeAuto, "legacy official mode should map to auto");
    AssertConfigurationPresentation(codex != nullptr && codex->refresh_seconds == 240, "legacy official interval should become Codex refresh");
    AssertConfigurationPresentation(codex != nullptr && codex->IsItemEnabled(kCodexFiveHourItemId), "legacy CX5 flag should map to stable ID");
    AssertConfigurationPresentation(loaded.persisted_state.provider_states.at(L"deepseek").last_day_key == L"2026-07-13", "legacy daily state should migrate");
    std::filesystem::remove(path);
}

void TestProviderArrayMigrationDropsUnsupportedProviders()
{
    const std::filesystem::path path = std::filesystem::current_path() / L"configuration_provider_array.json";
    {
        std::ofstream output(path, std::ios::binary | std::ios::trunc);
        output << R"({
  "selected_provider":"future-provider",
  "providers":[
    {"provider":"deepseek","api_key_encrypted":"deepseek-dpapi","refresh_seconds":15,"enabled_items":{"balance":true,"today_spend":false}},
    {"provider":"codex","codex_quota_mode":"rpc","codex_official_refresh_seconds":300,"enabled_item_ids":["CodexFiveHourQuota","CodexWeeklyQuota"]},
    {"provider":"openrouter","api_key_encrypted":"retired-secret","refresh_seconds":10,"enabled_items":{"balance":true}}
  ],
  "provider_states":[{"provider":"deepseek","last_day_key":"2026-07-12","opening_balance":"20","last_balance_snapshot":"18"}]
})";
    }

    std::wstring error;
    LoadedConfiguration loaded = LoadConfiguration(path.wstring(), &error);
    AssertConfigurationPresentation(loaded.settings.selected_provider == L"future-provider", "unknown selected provider should be preserved in storage model");
    AssertConfigurationPresentation(ResolveOptionsProviderId(loaded.settings.selected_provider) == L"deepseek", "unknown selected provider should fall back only for UI selection");
    AssertConfigurationPresentation(loaded.settings.FindProviderSettingsEntry(L"openrouter") == nullptr, "unsupported provider entry should be ignored");
    AssertConfigurationPresentation(loaded.settings.FindProviderSettingsEntry(L"codex")->source_mode == kCodexSourceModeAuto, "legacy rpc mode should map to auto");
    AssertConfigurationPresentation(loaded.settings.FindProviderSettingsEntry(L"codex")->refresh_seconds == 300, "provider-array official interval should migrate");
    AssertConfigurationPresentation(loaded.settings.FindProviderSettingsEntry(L"codex")->IsItemEnabled(kCodexFiveHourItemId), "legacy CX5 Quota ID should migrate to the stable ID");
    AssertConfigurationPresentation(loaded.settings.FindProviderSettingsEntry(L"codex")->IsItemEnabled(kCodexWeeklyItemId), "legacy weekly Quota ID should migrate to the stable ID");

    AssertConfigurationPresentation(SaveConfiguration(path.wstring(), loaded, &error), "migrated provider-array configuration should save");
    const std::string json = ReadFile(path);
    AssertConfigurationPresentation(json.find("openrouter") == std::string::npos, "unsupported provider should disappear on v2 save");
    AssertConfigurationPresentation(json.find("retired-secret") == std::string::npos, "unsupported provider credential should disappear on v2 save");
    AssertConfigurationPresentation(json.find("future-provider") != std::string::npos, "unknown selection should not be rewritten as DeepSeek");
    AssertConfigurationPresentation(json.find("CodexFiveHourQuota") == std::string::npos, "v2 save must drop the legacy CX5 Quota ID");
    AssertConfigurationPresentation(json.find("CodexWeeklyQuota") == std::string::npos, "v2 save must drop the legacy weekly Quota ID");
    AssertConfigurationPresentation(json.find("CodexFiveHour") != std::string::npos, "v2 save must persist the stable CX5 ID");
    AssertConfigurationPresentation(json.find("CodexWeekly") != std::string::npos, "v2 save must persist the stable weekly ID");
    std::filesystem::remove(path);
}

void TestCorruptConfigurationIsRejectedWithoutModification()
{
    const std::filesystem::path path = std::filesystem::current_path() / L"configuration_corrupt.json";
    {
        std::ofstream output(path, std::ios::binary | std::ios::trunc);
        output << R"({"schema_version":2,"providers":[{"id":"deepseek","api_key_encrypted":"dpapi-ciphertext"})";
    }

    const std::string original = ReadFile(path);
    std::wstring error;
    (void)LoadConfiguration(path.wstring(), &error);
    const std::string after_load = ReadFile(path);
    std::filesystem::remove(path);
    AssertConfigurationPresentation(!error.empty(), "corrupt configuration must report a load error");
    AssertConfigurationPresentation(after_load == original, "loading a corrupt configuration must not modify it");
}

void TestConfigurationJsonValidation()
{
    AssertConfigurationPresentation(JsonUtils::IsValidObject(R"({"schema_version":2,"providers":[],"enabled":true})"),
        "valid configuration JSON should be accepted");
    AssertConfigurationPresentation(JsonUtils::IsValidObject(std::string("\xEF\xBB\xBF") + R"({"schema_version":2})"),
        "UTF-8 BOM should be accepted");
    AssertConfigurationPresentation(!JsonUtils::IsValidObject(R"([])"), "configuration root must be an object");
    AssertConfigurationPresentation(!JsonUtils::IsValidObject(R"({"providers":[],})"), "trailing object comma must be rejected");
    AssertConfigurationPresentation(!JsonUtils::IsValidObject(R"({"value":"bad\q"})"), "invalid string escape must be rejected");
    AssertConfigurationPresentation(!JsonUtils::IsValidObject(R"({"value":01})"), "invalid JSON number must be rejected");
}

void TestInvalidSchemaV2ShapeIsRejected()
{
    const std::filesystem::path path = std::filesystem::current_path() / L"configuration_invalid_schema.json";
    for (const char* json : {
        R"({"schema_version":2,"providers":{}})",
        R"({"schema_version":2,"providers":[1]})",
        R"({"schema_version":2,"providers":[{"id":"deepseek","api_key_encrypted":42}]})",
        R"({"schema_version":2.5,"providers":[{"id":"deepseek"}]})",
        R"({"schema_version":2,"providers":[{"id":"deepseek"},{"id":"deepseek","api_key_encrypted":"ciphertext"}]})"})
    {
        {
            std::ofstream output(path, std::ios::binary | std::ios::trunc);
            output << json;
        }
        const std::string original = ReadFile(path);
        std::wstring error;
        (void)LoadConfiguration(path.wstring(), &error);
        const std::string after_load = ReadFile(path);
        AssertConfigurationPresentation(!error.empty(), "invalid schema v2 shape must report a load error");
        AssertConfigurationPresentation(after_load == original, "invalid schema v2 shape must not be modified");
    }
    std::filesystem::remove(path);
}

void TestProviderDraftSwitchingPreservesBothPages()
{
    OptionsDialogData data;
    data.selected_provider = L"deepseek";
    OptionsDialogProviderDraft& deepseek = data.SelectProviderDraft(L"deepseek");
    deepseek.api_key_plaintext = L"unsaved-key";
    deepseek.refresh_seconds = 55;
    deepseek.SetItemEnabled(kDeepSeekTodaySpendItemId, false);

    OptionsDialogProviderDraft& codex = data.SelectProviderDraft(L"codex");
    codex.source_mode = kCodexSourceModeOff;
    codex.refresh_seconds = 600;
    codex.SetItemEnabled(kCodexWeeklyItemId, true);

    const OptionsDialogProviderDraft& restored = data.SelectProviderDraft(L"deepseek");
    AssertConfigurationPresentation(restored.api_key_plaintext == L"unsaved-key", "switching pages should preserve unsaved DeepSeek key");
    AssertConfigurationPresentation(restored.refresh_seconds == 55, "switching pages should preserve unsaved DeepSeek refresh");
    AssertConfigurationPresentation(!restored.IsItemEnabled(kDeepSeekTodaySpendItemId), "switching pages should preserve DeepSeek toggles");
    AssertConfigurationPresentation(data.FindProviderDraft(L"codex")->source_mode == kCodexSourceModeOff, "switching back should preserve Codex mode");
    AssertConfigurationPresentation(data.FindProviderDraft(L"codex")->IsItemEnabled(kCodexWeeklyItemId), "switching back should preserve Codex toggles");

    OptionsDialogProviderDraft& mutable_deepseek = data.SelectProviderDraft(L"deepseek");
    mutable_deepseek.api_key_plaintext.clear();
    mutable_deepseek.original_api_key_encrypted = L"existing-dpapi-ciphertext";
    mutable_deepseek.api_key_decryption_failed = true;
    AssertConfigurationPresentation(ShouldPreserveEncryptedApiKey(mutable_deepseek), "failed DPAPI decryption must preserve the existing ciphertext");
    mutable_deepseek.api_key_plaintext = L"replacement-key";
    AssertConfigurationPresentation(!ShouldPreserveEncryptedApiKey(mutable_deepseek), "an explicit replacement key must be allowed after decryption failure");
}

PluginSettings BuildPresentationSettings()
{
    PluginSettings settings;
    settings.selected_provider = L"deepseek";
    ProviderSettingsEntry& deepseek = settings.EnsureProviderSettingsEntry(L"deepseek");
    deepseek.SetItemEnabled(kDeepSeekBalanceItemId, true);
    deepseek.SetItemEnabled(kDeepSeekTodaySpendItemId, false);
    ProviderSettingsEntry& codex = settings.EnsureProviderSettingsEntry(L"codex");
    codex.source_mode = kCodexSourceModeAuto;
    codex.SetItemEnabled(kCodexFiveHourItemId, true);
    codex.SetItemEnabled(kCodexWeeklyItemId, true);
    return settings;
}

void TestItemEnablingAndCodexFormatting()
{
    PluginSettings settings = BuildPresentationSettings();
    RuntimeSnapshot snapshot;
    ProviderRuntimeSnapshot& deepseek = snapshot.providers[L"deepseek"];
    deepseek.has_success = true;
    deepseek.is_stale = false;
    deepseek.latest_result.balance = ProviderBalanceSnapshot{};
    deepseek.latest_result.balance->total_balance = 12.5;
    deepseek.daily_spend.today_spend = 1.25;

    ProviderRuntimeSnapshot& codex = snapshot.providers[L"codex"];
    codex.has_success = true;
    codex.is_stale = false;
    codex.latest_result.source_name = L"local-session";
    codex.last_success_at_unix = 1784048400;
    codex.latest_result.weekly.availability = MetricAvailability::Available;
    codex.latest_result.weekly.remaining_percent = 64;

    PluginPresentation presentation = BuildPluginPresentation(snapshot, settings);
    AssertConfigurationPresentation(presentation.balance.enabled, "DeepSeek balance should stay enabled while DeepSeek page is selected");
    AssertConfigurationPresentation(!presentation.today_spend.enabled, "DeepSeek today toggle should be independent");
    AssertConfigurationPresentation(presentation.codex_five_hour.enabled && presentation.codex_weekly.enabled, "Codex items should remain enabled independent of selected page");
    AssertConfigurationPresentation(presentation.balance.value == L":12.50", "taskbar balance value should carry its separator");
    AssertConfigurationPresentation(presentation.codex_five_hour.value == L":--", "fresh unavailable CX5 should retain its taskbar separator");
    AssertConfigurationPresentation(presentation.codex_weekly.value == L":64%", "fresh weekly quota should retain its taskbar separator");
    AssertConfigurationPresentation(presentation.tooltip.find(L"\u5F53\u524D\u8D26\u6237\u672A\u542F\u7528\u6216\u672A\u8FD4\u56DE 5 \u5C0F\u65F6\u9650\u5236") != std::wstring::npos, "unavailable CX5 tooltip explanation missing");
    AssertConfigurationPresentation(presentation.tooltip.find(L"\u6765\u6E90") != std::wstring::npos, "tooltip should report source");
    AssertConfigurationPresentation(presentation.tooltip.find(L"\u65B0\u9C9C\u5EA6") != std::wstring::npos, "tooltip should report freshness");

    codex.last_request_failed = true;
    codex.last_error = L"temporary failure";
    presentation = BuildPluginPresentation(snapshot, settings);
    AssertConfigurationPresentation(presentation.codex_weekly.value == L":64%", "a short-term failed refresh should retain the separated cached value");
    AssertConfigurationPresentation(presentation.tooltip.find(L"\u7F13\u5B58\uFF08\u5237\u65B0\u5931\u8D25\uFF09") != std::wstring::npos, "failed refresh cache must not be labelled fresh");
    codex.last_request_failed = false;
    codex.last_error.clear();

    codex.latest_result.five_hour.availability = MetricAvailability::Available;
    codex.latest_result.five_hour.duration_minutes = 300;
    codex.latest_result.five_hour.remaining_percent = 73;
    codex.latest_result.five_hour.reset_at_unix = 1784052000;
    presentation = BuildPluginPresentation(snapshot, settings);
    AssertConfigurationPresentation(presentation.codex_five_hour.value == L":73%", "future 300-minute CX5 window should render automatically with a separator");
    AssertConfigurationPresentation(presentation.tooltip.find(L"\u91CD\u7F6E\u65F6\u95F4") != std::wstring::npos, "available window tooltip should report reset time");

    codex.is_stale = true;
    codex.last_request_failed = true;
    codex.last_error = L"safe failure\r\ninjected line";
    presentation = BuildPluginPresentation(snapshot, settings);
    AssertConfigurationPresentation(presentation.codex_five_hour.value == L":--" && presentation.codex_weekly.value == L":--", "stale Codex values should retain their taskbar separators");
    AssertConfigurationPresentation(presentation.tooltip.find(L"safe failure injected line") != std::wstring::npos, "tooltip should sanitize error line breaks");
}

void TestStableTrafficMonitorItemMetadata()
{
    AssertConfigurationPresentation(std::wstring(kBalanceTrafficMonitorItemId) == L"DeepSeekBalance", "balance TrafficMonitor item ID changed");
    AssertConfigurationPresentation(std::wstring(kTodaySpendTrafficMonitorItemId) == L"DeepSeekTodaySpend", "today TrafficMonitor item ID changed");
    AssertConfigurationPresentation(std::wstring(kCodexFiveHourTrafficMonitorItemId) == L"CodexFiveHour", "CX5 TrafficMonitor item ID changed");
    AssertConfigurationPresentation(std::wstring(kCodexWeeklyTrafficMonitorItemId) == L"CodexWeekly", "weekly TrafficMonitor item ID changed");
    AssertConfigurationPresentation(std::wstring(kBalanceItemName) == L"DS\u4F59\u989D", "balance item name changed");
    AssertConfigurationPresentation(std::wstring(kTodaySpendItemName) == L"DS\u65E5", "today item name changed");
    AssertConfigurationPresentation(std::wstring(kCodexFiveHourItemName) == L"CX5", "CX5 item name changed");
    AssertConfigurationPresentation(std::wstring(kCodexWeeklyItemName) == L"CX\u5468", "weekly item name changed");
    AssertConfigurationPresentation(std::wstring(kBalanceItemLabel) == L"DS\u4F59\u989D", "balance taskbar label mismatch");
    AssertConfigurationPresentation(std::wstring(kTodaySpendItemLabel) == L"DS\u65E5", "today taskbar label mismatch");
    AssertConfigurationPresentation(std::wstring(kCodexFiveHourItemLabel) == L"CX5", "CX5 taskbar label mismatch");
    AssertConfigurationPresentation(std::wstring(kCodexWeeklyItemLabel) == L"CX\u5468", "weekly taskbar label mismatch");
}

void TestPersistenceWarningPresentation()
{
    RuntimeSnapshot snapshot;
    snapshot.persistence_error = L"disk full\nretry later";
    const auto presentation = BuildPluginPresentation(snapshot, PluginSettings{});
    AssertConfigurationPresentation(presentation.tooltip.find(L"disk full retry later") != std::wstring::npos,
        "persistence warning must appear even with no active providers and must sanitize line breaks");
    snapshot.persistence_error.clear();
    AssertConfigurationPresentation(BuildPluginPresentation(snapshot, PluginSettings{}).tooltip.find(L"disk full") == std::wstring::npos,
        "recovered persistence must not show an old warning");
}
}

void RunConfigurationPresentationTests()
{
    TestSchemaV2RoundTrip();
    TestLegacyFlatMigration();
    TestProviderArrayMigrationDropsUnsupportedProviders();
    TestCorruptConfigurationIsRejectedWithoutModification();
    TestConfigurationJsonValidation();
    TestInvalidSchemaV2ShapeIsRejected();
    TestProviderDraftSwitchingPreservesBothPages();
    TestItemEnablingAndCodexFormatting();
    TestStableTrafficMonitorItemMetadata();
    TestPersistenceWarningPresentation();
}
