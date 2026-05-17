#pragma once

#include "../../core/ProviderTypes.h"

ProviderPollResult ParseDeepSeekBalanceResponse(const std::string& response_body, const std::wstring& currency_preference);

class DeepSeekProvider : public IProviderAdapter
{
public:
    DeepSeekProvider(std::wstring api_key_plaintext, std::wstring currency_preference);

    bool SupportsExactUsage() const override;
    ProviderPollResult PollBalance() override;

private:
    std::wstring api_key_plaintext_;
    std::wstring currency_preference_;
};
