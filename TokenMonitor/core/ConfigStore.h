#pragma once

#include "PluginSettings.h"

LoadedConfiguration LoadConfiguration(const std::wstring& file_path, std::wstring* error_message = nullptr);
bool SaveConfiguration(const std::wstring& file_path, const LoadedConfiguration& configuration, std::wstring* error_message = nullptr);
