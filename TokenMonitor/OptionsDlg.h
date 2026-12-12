#pragma once

#include "framework.h"
#include "core/PluginSettings.h"

class ProviderMonitorService;
bool ShowPluginOptionsDialog(HWND parent_window, HINSTANCE instance_handle, OptionsDialogData* data, ProviderMonitorService& service);
bool BuildDraftSettings(const OptionsDialogProviderDraft& draft, ProviderSettingsEntry* entry, std::wstring* error);
std::wstring ResolveOptionsProviderId(const std::wstring& provider_id);
