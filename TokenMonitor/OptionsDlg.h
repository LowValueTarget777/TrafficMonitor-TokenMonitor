#pragma once

#include "framework.h"
#include "core/PluginSettings.h"

bool ShowPluginOptionsDialog(HWND parent_window, HINSTANCE instance_handle, OptionsDialogData* data);
std::wstring ResolveOptionsProviderId(const std::wstring& provider_id);
