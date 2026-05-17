#include "DeepSeekProvider.h"

#include "../../core/JsonUtils.h"
#include "../../util/StringUtils.h"
#include "../../util/TimeUtils.h"
#include "../../util/WinHttpClient.h"

#include <cwchar>
#include <sstream>
#include <vector>

namespace
{
std::wstring NormalizeCurrency(const std::wstring& currency)
{
    return ToUpperCopy(currency);
}
}

ProviderPollResult ParseDeepSeekBalanceResponse(const std::string& response_body, const std::wstring& currency_preference)
{
    ProviderPollResult result;

    const std::optional<bool> is_available = JsonUtils::ExtractBool(response_body, "is_available");
    const std::vector<std::string> balance_objects = JsonUtils::ExtractObjectArray(response_body, "balance_infos");
    if (!is_available.has_value() || balance_objects.empty())
    {
        result.error_message = L"DeepSeek returned an unexpected payload.";
        return result;
    }

    std::string selected_object = balance_objects.front();
    const std::wstring preferred_currency = NormalizeCurrency(currency_preference);
    for (const std::string& balance_object : balance_objects)
    {
        const std::optional<std::string> currency = JsonUtils::ExtractString(balance_object, "currency");
        if (!currency.has_value())
        {
            continue;
        }

        if (NormalizeCurrency(Utf8ToWide(*currency)) == preferred_currency)
        {
            selected_object = balance_object;
            break;
        }
    }

    const std::optional<std::string> currency = JsonUtils::ExtractString(selected_object, "currency");
    const std::optional<double> total_balance = JsonUtils::ExtractDoubleFromString(selected_object, "total_balance");
    const std::optional<double> granted_balance = JsonUtils::ExtractDoubleFromString(selected_object, "granted_balance");
    const std::optional<double> topped_up_balance = JsonUtils::ExtractDoubleFromString(selected_object, "topped_up_balance");
    if (!currency.has_value() || !total_balance.has_value() || !granted_balance.has_value() || !topped_up_balance.has_value())
    {
        result.error_message = L"DeepSeek returned incomplete balance fields.";
        return result;
    }

    result.success = true;
    result.snapshot.currency = Utf8ToWide(*currency);
    result.snapshot.total_balance = *total_balance;
    result.snapshot.granted_balance = *granted_balance;
    result.snapshot.topped_up_balance = *topped_up_balance;
    result.snapshot.is_available = *is_available;
    result.snapshot.fetched_at = CurrentLocalTimestamp();
    return result;
}

DeepSeekProvider::DeepSeekProvider(std::wstring api_key_plaintext, std::wstring currency_preference)
    : api_key_plaintext_(std::move(api_key_plaintext))
    , currency_preference_(std::move(currency_preference))
{
}

bool DeepSeekProvider::SupportsExactUsage() const
{
    return false;
}

ProviderPollResult DeepSeekProvider::PollBalance()
{
    if (api_key_plaintext_.empty())
    {
        ProviderPollResult result;
        result.error_message = L"The DeepSeek API key is empty.";
        return result;
    }

    std::vector<std::wstring> headers;
    headers.emplace_back(L"Accept: application/json");
    headers.emplace_back(L"Authorization: Bearer " + api_key_plaintext_);

    const HttpResponse response = HttpGet(
        L"api.deepseek.com",
        L"/user/balance",
        headers,
        10000);

    if (!response.success)
    {
        ProviderPollResult result;
        result.error_message = response.error_message.empty() ? L"Failed to call the DeepSeek API." : response.error_message;
        return result;
    }

    if (response.status_code != 200)
    {
        ProviderPollResult result;
        std::wostringstream message;
        message << L"DeepSeek returned HTTP " << response.status_code << L".";
        result.error_message = message.str();
        return result;
    }

    return ParseDeepSeekBalanceResponse(response.body, currency_preference_);
}
