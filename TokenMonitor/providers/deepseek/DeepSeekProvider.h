#pragma once

#include "../../core/ProviderTypes.h"

#include <memory>

struct ProviderSettingsEntry;

ProviderPollResult ParseDeepSeekBalanceResponse(const std::string& response_body, const std::wstring& currency_preference);

class DeepSeekProvider : public IProviderAdapter
{
public:
    DeepSeekProvider(std::wstring api_key_encrypted, std::wstring currency_preference);

    ProviderPollResult Poll() override;

private:
    std::wstring api_key_encrypted_;
    std::wstring currency_preference_;
};

std::unique_ptr<IProviderAdapter> CreateDeepSeekProviderAdapter(const ProviderSettingsEntry& settings, std::wstring* error_message);
