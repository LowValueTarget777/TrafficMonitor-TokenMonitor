#pragma once

#include "PluginInterface.h"
#include "TextDisplayItem.h"
#include "core/UsageMonitorService.h"
#include "util/CodexQuotaReader.h"

#include <chrono>
#include <mutex>
#include <thread>

class CTokenMonitorPlugin : public ITMPlugin
{
private:
    CTokenMonitorPlugin();
    ~CTokenMonitorPlugin();

public:
    static CTokenMonitorPlugin& Instance();

    IPluginItem* GetItem(int index) override;
    const wchar_t* GetTooltipInfo() override;
    void DataRequired() override;
    OptionReturn ShowOptionsDialog(void* hParent) override;
    const wchar_t* GetInfo(PluginInfoIndex index) override;
    void OnExtenedInfo(ExtendedInfoIndex index, const wchar_t* data) override;
    void OnInitialize(ITrafficMonitor* pApp) override;

private:
    void LoadConfigurationFromDisk();
    void RefreshCodexQuotaIfNeeded(const PluginSettings& settings);
    void UpdateDisplayFromSnapshot(const RuntimeSnapshot& snapshot, const PluginSettings& settings);
    std::wstring BuildTooltip(const RuntimeSnapshot& snapshot, const PluginSettings& settings) const;
    std::wstring BuildCodexFiveHourText(const PluginSettings& settings) const;
    std::wstring BuildCodexWeeklyText(const PluginSettings& settings) const;
    bool HasFreshCodexQuotaSnapshot() const;
    bool IsCodexQuotaSnapshotStale() const;

private:
    static CTokenMonitorPlugin m_instance;

    CTextDisplayItem m_balance_item;
    CTextDisplayItem m_today_spend_item;
    CTextDisplayItem m_codex_five_hour_item;
    CTextDisplayItem m_codex_weekly_item;
    UsageMonitorService m_service;
    CodexQuotaSnapshot m_codex_quota_snapshot;
    bool m_codex_quota_last_request_failed = false;
    std::wstring m_codex_quota_error;
    std::chrono::steady_clock::time_point m_last_codex_quota_refresh{};
    bool m_codex_quota_refresh_in_progress = false;
    mutable std::mutex m_codex_quota_mutex;
    std::thread m_codex_quota_thread;
    std::wstring m_tooltip_info;
    std::wstring m_config_path;
    ITrafficMonitor* m_app = nullptr;
};

#ifdef __cplusplus
extern "C" {
#endif
    __declspec(dllexport) ITMPlugin* TMPluginGetInstance();
#ifdef __cplusplus
}
#endif
