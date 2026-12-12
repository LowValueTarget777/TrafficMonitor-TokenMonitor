#pragma once

#include "PluginInterface.h"
#include "PluginPresentation.h"
#include "TextDisplayItem.h"
#include "core/ProviderMonitorService.h"

class CTokenMonitorPlugin : public ITMPlugin
{
private:
    CTokenMonitorPlugin();
    ~CTokenMonitorPlugin() = delete;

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
    void ApplyPresentation(const PluginPresentation& presentation);

private:
    CTextDisplayItem m_balance_item;
    CTextDisplayItem m_today_spend_item;
    CTextDisplayItem m_codex_five_hour_item;
    CTextDisplayItem m_codex_weekly_item;
    CTextDisplayItem m_opencode_five_hour_item;
    CTextDisplayItem m_opencode_weekly_item;
    CTextDisplayItem m_opencode_monthly_item;
    ProviderMonitorService m_service;
    unsigned long long m_presentation_revision = 0;
    std::wstring m_tooltip_info;
    std::wstring m_config_path;
    std::wstring m_config_load_error;
    ITrafficMonitor* m_app = nullptr;
};

#ifdef __cplusplus
extern "C" {
#endif
    __declspec(dllexport) ITMPlugin* TMPluginGetInstance();
#ifdef __cplusplus
}
#endif
