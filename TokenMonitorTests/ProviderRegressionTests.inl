// Uses the test runner's fake providers, dialog procedure and assertion helpers.
namespace fs = std::filesystem;

struct TemporaryDirectory
{
    fs::path path = fs::temp_directory_path() /
        (L"TokenMonitor-test-" + std::to_wstring(GetCurrentProcessId()) + L"-" + std::to_wstring(GetTickCount64()));

    TemporaryDirectory() { Assert(fs::create_directory(path), "create isolated test folder"); }
    ~TemporaryDirectory()
    {
        std::error_code ec;
        fs::remove_all(path, ec);
    }
};

struct ScopedEnvironment
{
    const wchar_t* key;
    std::wstring old;
    ScopedEnvironment(const wchar_t* name, const fs::path& value) : key(name)
    {
        old.resize(32768);
        old.resize(GetEnvironmentVariableW(key, old.data(), static_cast<DWORD>(old.size())));
        Assert(SetEnvironmentVariableW(key, value.c_str()) != FALSE, "set test environment");
    }
    ~ScopedEnvironment() { SetEnvironmentVariableW(key, old.empty() ? nullptr : old.c_str()); }
};

int RunMockCli()
{
    std::string line;
    if (!std::getline(std::cin, line) || line.find("initialize_1") == std::string::npos)
        return 1;
    std::cout << R"({"id":"initialize_1","result":{}})" << std::endl;
    if (!std::getline(std::cin, line) || line.find("\"initialized\"") == std::string::npos)
        return 2;
    for (int index = 1; index <= 2; ++index)
    {
        const auto id = "rate_limits_read_" + std::to_string(index);
        if (!std::getline(std::cin, line) || line.find(id) == std::string::npos)
            return 3;
        std::cout << R"({"method":"notification"})" << std::endl;
        std::cout << "{\"id\":\"" << id << R"(","result":{"rateLimitsByLimitId":{"codex":{"primary":{"usedPercent":)"
            << index * 10 << R"(,"windowDurationMins":300}}}}})" << std::endl;
    }
    std::getline(std::cin, line); // Drop the third request to simulate a lost transport.
    return 0;
}

void TestCliDiscoveryAndReuse()
{
    CodexRetryPolicy policy;
    const auto now = CodexRetryPolicy::Clock::now();
    using namespace std::chrono_literals;
    policy.Record(false, 120, now);
    Assert(!policy.Ready(now + 239s) && policy.Ready(now + 240s), "first CLI failure doubles delay");
    policy.Record(false, 120, now + 240s);
    Assert(!policy.Ready(now + 719s) && policy.Ready(now + 720s), "consecutive failures back off");
    policy.Record(false, 3600, now + 720s);
    Assert(policy.Ready(now + 4320s), "retry delay capped at an hour");
    policy.Record(true, 120, now);
    Assert(!policy.Ready(now + 14s) && policy.Ready(now + 15s), "success clears backoff and throttles clicks");

    TemporaryDirectory root;
    const auto bin = root.path / L"test cli";
    fs::create_directory(bin);
    const auto exe = bin / L"codex.exe";
    wchar_t self[MAX_PATH]{};
    Assert(GetModuleFileNameW(nullptr, self, MAX_PATH) > 0, "resolve test executable");
    fs::copy_file(self, exe);
    Assert(ResolveCodexExecutable(L"codex.exe").empty() && ResolveCodexExecutable((bin / L"codex.cmd").wstring()).empty(),
        "explicit relative paths and scripts must be rejected without fallback");
    {
        ScopedEnvironment path(L"PATH", bin);
        Assert(ResolveCodexExecutable() == exe.wstring(), "native CLI in PATH");
    }
    {
        ScopedEnvironment path(L"PATH", root.path);
        ScopedEnvironment appdata(L"APPDATA", root.path);
        ScopedEnvironment profile(L"USERPROFILE", root.path);
        SYSTEM_INFO info{};
        GetNativeSystemInfo(&info);
        const bool arm = info.wProcessorArchitecture == PROCESSOR_ARCHITECTURE_ARM64;
        const auto vendor = root.path / L"npm/node_modules/@openai/codex/node_modules/@openai" /
            (arm ? L"codex-win32-arm64" : L"codex-win32-x64") / L"vendor" /
            (arm ? L"aarch64-pc-windows-msvc" : L"x86_64-pc-windows-msvc") / L"bin";
        fs::create_directories(vendor);
        std::ofstream(vendor / L"codex.exe") << "discovery fixture";
        Assert(fs::equivalent(ResolveCodexExecutable(), vendor / L"codex.exe"), "nested npm CLI fallback");
    }
    CodexRpcReadOptions options;
    options.cli_path = exe.wstring();
    options.timeout_ms = 4000;
    CodexRpcClient client;
    CodexQuotaSnapshot value;
    std::wstring error;
    Assert(client.Read(options, &value, &error) && value.five_hour.remaining_percent == 90, "mock CLI handshake");
    Assert(client.Read(options, &value, &error) && value.five_hour.remaining_percent == 80, "second read reuses CLI");
    Assert(!client.Read(options, &value, &error) && !error.empty(), "transport loss reported");
    Assert(client.Read(options, &value, &error) && value.five_hour.remaining_percent == 90, "restart after lost transport");
}

std::string SessionEvent(const std::string& time, int used, const std::string& group = "codex")
{
    return R"({"timestamp":")" + time + R"(","type":"event_msg","payload":{"type":"token_count","rate_limits":{"limit_id":")"
        + group + R"(","secondary":{"window_minutes":10080,"used_percent":)" + std::to_string(used) + "}}}}\n";
}

void TestIncrementalSessions()
{
    TemporaryDirectory root;
    const auto dir = root.path / L"sessions";
    fs::create_directory(dir);
    auto file = dir / L"quota.jsonl";
    std::ofstream(file) << SessionEvent("2025-09-15T10:00:00Z", 10) << SessionEvent("2025-09-15T11:00:00Z", 99, "other");
    fs::last_write_time(file, fs::file_time_type::clock::now() - std::chrono::hours(2));
    for (int i = 0; i < 25; ++i)
        std::ofstream(dir / (std::to_wstring(i) + L".jsonl")) << "{}\n";
    CodexSessionIndex index;
    CodexQuotaSnapshot snapshot;
    auto read = [&]() { return index.Read(root.path.wstring(), &snapshot, nullptr); };
    Assert(read() && snapshot.weekly.remaining_percent == 90, "read beyond 20 files, skip foreign limit groups");
    Assert(read() && index.LastReadBytes() == 0, "unchanged logs should not be read twice");
    const auto event = SessionEvent("2025-09-15T19:00:00.123+08:00", 27);
    std::ofstream(file, std::ios::app) << event.substr(0, 72);
    Assert(read() && snapshot.weekly.remaining_percent == 90, "ignore incomplete line");
    std::ofstream(file, std::ios::app) << event.substr(72);
    Assert(read() && snapshot.weekly.remaining_percent == 73 && index.LastReadBytes() < fs::file_size(file), "resume split line");
    Assert(snapshot.source_timestamp_unix == ParseIso8601UtcTimestamp("2025-09-15T11:00:00Z") &&
        !ParseIso8601UtcTimestamp("2025-09-15T11:00:00+24:00"), "time zone offsets");
    std::ofstream(file) << SessionEvent("2025-09-14T09:00:00Z", 75);
    Assert(read() && snapshot.weekly.remaining_percent == 25, "truncation drops cached data");
    const auto unchanged_time = fs::last_write_time(dir);
    const auto extra = dir / L"nested";
    fs::create_directory(extra);
    std::ofstream(extra / L"later.jsonl") << SessionEvent("2025-10-02T00:00:00Z", 60);
    fs::last_write_time(dir, unchanged_time);
    Assert(read() && snapshot.weekly.remaining_percent == 40, "discover new logs despite identical directory timestamps");
    Assert(read() && index.LastReadBytes() == 0, "directory enumeration must not reread unchanged content");
    fs::remove(extra / L"later.jsonl");
    fs::create_directory(root.path / L"archived_sessions");
    fs::rename(file, root.path / L"archived_sessions/moved.jsonl");
    Assert(read() && snapshot.source_name == L"local-archived-session", "file moved to archive");
    Assert(!index.Read(root.path.wstring(), &snapshot, nullptr, false), "archive opt out invalidates cached paths");
}

void TestConfigurationBoundaries()
{
    for (auto amount : {"9.20ABC", "NaN", "inf", "1e999"})
    {
        const std::string json = std::string(R"({"is_available":true,"balance_infos":[{"currency":"CNY","total_balance":")")
            + amount + R"(","granted_balance":"0","topped_up_balance":"9.20"}]})";
        Assert(!ParseDeepSeekBalanceResponse(json, L"CNY").success, "reject invalid balance");
    }
    TemporaryDirectory root;
    const auto path = (root.path / L"TokenMonitor.json").wstring();
    std::ofstream(fs::path(path)) << R"({"provider":"foreign","api_key_encrypted":"unrelated","last_day_key":"2026-01-01","opening_balance":100,"last_balance_snapshot":95})";
    auto config = LoadConfiguration(path);
    Assert(config.settings.EnsureProviderSettingsEntry(L"deepseek").api_key_encrypted.empty() &&
        config.persisted_state.provider_states[L"deepseek"].last_day_key.empty(), "foreign secrets and state never migrate");
    std::ofstream(fs::path(path)) << R"({"provider":"deepseek","last_day_key":"2026-01-01","opening_balance":100})";
    config = LoadConfiguration(path);
    Assert(config.persisted_state.provider_states[L"deepseek"].last_day_key.empty(), "incomplete baseline must be discarded");
    const auto cli = (root.path / L"CLI path/codex.exe").wstring();
    config.settings.EnsureProviderSettingsEntry(L"codex").cli_path = cli;
    Assert(SaveConfiguration(path, config), "save CLI path");
    config.persisted_state.provider_states[L"deepseek"].opening_balance = std::numeric_limits<double>::infinity();
    Assert(!SaveConfiguration(path, config) &&
        LoadConfiguration(path).settings.EnsureProviderSettingsEntry(L"codex").cli_path == cli,
        "reject non-finite state without replacing prior file");
}

void TestUnchangedBalanceDoesNotWrite()
{
    TemporaryDirectory root;
    const auto path = root.path / L"settings.json";
    MonitorFakeState state;
    g_monitor_fake_state = &state;
    state.callbacks[L"deepseek"] = [] { return MakeBalanceSuccess(100); };
    ProviderMonitorService service(BuildMonitorFakeDefinitions());
    service.SetConfigPath(path.wstring());
    auto config = BuildMonitorConfiguration(L"deepseek", true, false);
    auto& baseline = config.persisted_state.provider_states[L"deepseek"];
    baseline.currency = L"CNY";
    baseline.last_day_key = CurrentLocalDayKey();
    baseline.last_balance_snapshot = baseline.opening_balance = 100;
    Assert(service.ApplyConfiguration(config), "save baseline");
    fs::last_write_time(path, fs::file_time_type::clock::now() - std::chrono::hours(1));
    const auto saved = fs::last_write_time(path);
    service.Start();
    WaitUntil([&]() { return service.GetSnapshot().providers[L"deepseek"].has_success; }, 2000, "unchanged balance poll");
    service.Stop();
    Assert(fs::last_write_time(path) == saved, "no disk writes on unchanged balance");
    g_monitor_fake_state = nullptr;
}

void TestRefreshAndReset()
{
    MonitorFakeState state;
    g_monitor_fake_state = &state;
    std::atomic<long long> now{1000};
    std::atomic<int> polls{0};
    state.callbacks[L"codex"] = [&]() {
        int n = ++polls;
        if (n > 2)
            return ProviderPollResult{};
        auto result = MakeCodexSuccess(true, true, 1000);
        result.five_hour.reset_at_unix = 1010;
        result.weekly.remaining_percent = n == 1 ? 40 : 2;
        return result;
    };
    ProviderMonitorService service(BuildMonitorFakeDefinitions(), [&]() { return now.load(); });
    auto config = BuildMonitorConfiguration(L"codex", false, true, 30, 120);
    auto& entry = config.settings.EnsureProviderSettingsEntry(L"codex");
    service.ApplyConfiguration(config);
    service.Start();
    WaitUntil([&]() { return service.GetSnapshot().providers.count(L"codex") != 0; }, 2000, "missing first result");
    unsigned long long revision = 0;
    RuntimeSnapshot snapshot;
    PluginSettings settings;
    auto changed = [&]() { return service.ReadPresentationIfChanged(&revision, &snapshot, &settings); };
    Assert(changed() && !changed(), "unchanged UI should reuse cached strings");
    Assert(service.TestConnection(entry).get().weekly.remaining_percent == 2 && !changed(), "probe must not publish");
    now = 1010;
    Assert(changed() && snapshot.providers.at(L"codex").latest_result.five_hour.remaining_percent < 0 &&
        snapshot.providers.at(L"codex").latest_result.weekly.remaining_percent == 40, "only the expired window resets");
    entry.source_mode = kCodexSourceModeLocal;
    service.ApplyConfiguration(config);
    WaitUntil([&]() { return service.GetSnapshot().providers[L"codex"].last_request_failed; }, 2000, "local fallback failure");
    Assert(!service.GetSnapshot().providers.at(L"codex").has_success, "mode switch must not show RPC cache");
    entry.source_mode = kCodexSourceModeOff;
    service.ApplyConfiguration(config);
    service.RequestImmediateRefresh(L"codex");
    Assert(!service.TestConnection(entry).get().success && service.GetSnapshot().providers.empty(), "off clears values");
    service.Stop();
    Assert(polls == 3, "off prevents probes and immediate refresh");
    g_monitor_fake_state = nullptr;
}

void SmokeTestPlugin(const wchar_t* dll_path, const wchar_t* version)
{
    TemporaryDirectory root;
    ScopedEnvironment home(L"CODEX_HOME", root.path);
    fs::create_directory(root.path / L"sessions");
    const auto now = std::time(nullptr);
    std::tm utc{};
    gmtime_s(&utc, &now);
    std::ostringstream stamp;
    stamp << std::put_time(&utc, "%Y-%m-%dT%H:%M:%SZ");
    std::ofstream(root.path / L"sessions/sample.jsonl") << SessionEvent(stamp.str(), 75);
    auto config = BuildMonitorConfiguration(L"codex", false, true, 30, 120);
    config.settings.EnsureProviderSettingsEntry(L"codex").source_mode = kCodexSourceModeLocal;
    config.settings.EnsureProviderSettingsEntry(L"opencode").enabled_item_ids.clear();
    Assert(SaveConfiguration((root.path / L"TokenMonitor.json").wstring(), config), "isolated plugin settings");
    HMODULE dll = LoadLibraryW(dll_path);
    Assert(dll != nullptr, "load packaged DLL");
    auto factory = reinterpret_cast<ITMPlugin* (*)()>(GetProcAddress(dll, "TMPluginGetInstance"));
    Assert(factory != nullptr, "plugin entry point");
    ITMPlugin* plugin = factory();
    Assert(plugin && std::wstring(plugin->GetInfo(ITMPlugin::TMI_VERSION)) == version, "plugin version");
    plugin->OnExtenedInfo(ITMPlugin::EI_CONFIG_DIR, root.path.c_str());
    plugin->OnInitialize(nullptr);
    int index = 0;
    for (auto id : {kDeepSeekBalanceItemId, kDeepSeekTodaySpendItemId, kCodexFiveHourItemId, kCodexWeeklyItemId,
        kOpenCodeFiveHourItemId, kOpenCodeWeeklyItemId, kOpenCodeMonthlyItemId})
        Assert(plugin->GetItem(index) && std::wstring(plugin->GetItem(index++)->GetItemId()) == id, "stable taskbar IDs");
    Assert(!plugin->GetItem(index), "seven taskbar items");
    WaitUntil([&]() {
        plugin->DataRequired();
        return std::wstring(plugin->GetItem(2)->GetItemValueText()) == L":--" &&
            std::wstring(plugin->GetItem(3)->GetItemValueText()) == L":25%";
    }, 3000, "weekly only DLL display");

    ProviderMonitorService service;
    OptionsDialogData data;
    DialogState state;
    state.data = &data;
    state.service = &service;
    HWND dialog = CreateDialogParamW(dll, MAKEINTRESOURCEW(IDD_OPTIONS_DIALOG), nullptr, DialogProc, reinterpret_cast<LPARAM>(&state));
    Assert(dialog != nullptr, "load dialog resource");
    auto visible = [&](int id) { return (GetWindowLongPtrW(GetDlgItem(dialog, id), GWL_STYLE) & WS_VISIBLE) != 0; };
    Assert(SendDlgItemMessageW(dialog, IDC_COMBO_PROVIDER, CB_GETCOUNT, 0, 0) == 3, "provider list");
    for (int i : {1, 2, 0})
    {
        SendDlgItemMessageW(dialog, IDC_COMBO_PROVIDER, CB_SETCURSEL, i, 0);
        SendMessageW(dialog, WM_COMMAND, MAKEWPARAM(IDC_COMBO_PROVIDER, CBN_SELCHANGE), 0);
        Assert(visible(IDC_EDIT_CLI_PATH) == (i == 1) && visible(IDC_EDIT_API_KEY) == (i != 1) &&
            visible(IDC_CHECK_OPENCODE_MONTHLY) == (i == 2) && visible(IDC_CHECK_TODAY_SPEND) == (i == 0) &&
            visible(IDC_BUTTON_TEST) && visible(IDC_BUTTON_REFRESH), "provider-specific controls");
    }
    DestroyWindow(dialog);
}
