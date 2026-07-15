#pragma once

#include "../../core/ProviderTypes.h"

#include <memory>

struct ProviderSettingsEntry;

class CodexProvider : public IProviderAdapter
{
public:
    CodexProvider(std::wstring mode, std::wstring codex_home_path, int refresh_seconds = 30);

    ProviderPollResult Poll() override;

private:
    std::wstring mode_;
    std::wstring codex_home_path_;
    int refresh_seconds_ = 30;
};

std::unique_ptr<IProviderAdapter> CreateCodexProviderAdapter(const ProviderSettingsEntry& settings, std::wstring* error_message);
int ResolveCodexProviderRefreshSeconds(const ProviderSettingsEntry& settings);
