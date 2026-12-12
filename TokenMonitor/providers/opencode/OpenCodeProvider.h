#pragma once

#include "../../core/ProviderTypes.h"

#include <memory>

struct ProviderSettingsEntry;

ProviderPollResult ParseOpenCodeUsageResponse(const std::string& response_body, long long now_unix = 0);

class OpenCodeProvider : public IProviderAdapter
{
public:
    OpenCodeProvider(std::wstring api_key_encrypted, int refresh_seconds);

    ProviderPollResult Poll() override;

private:
    std::wstring api_key_encrypted_;
    int refresh_seconds_;
};

std::unique_ptr<IProviderAdapter> CreateOpenCodeProviderAdapter(const ProviderSettingsEntry& settings, std::wstring* error_message);
int ResolveOpenCodeProviderRefreshSeconds(const ProviderSettingsEntry& settings);
