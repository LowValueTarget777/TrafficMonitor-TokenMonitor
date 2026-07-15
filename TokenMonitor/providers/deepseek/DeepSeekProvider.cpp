#include "DeepSeekProvider.h"

#include "../../core/JsonUtils.h"
#include "../../core/PluginSettings.h"
#include "../../util/SecurityUtils.h"
#include "../../util/StringUtils.h"
#include "../../util/TimeUtils.h"
#include "../../util/WinHttpClient.h"

#include <chrono>
#include <cwchar>
#include <sstream>
#include <vector>

#include <Windows.h>

namespace
{
std::wstring NormalizeCurrency(const std::wstring& currency)
{
    return ToUpperCopy(currency);
}

void SecureErase(std::wstring* value) noexcept
{
    if (value == nullptr || value->empty())
    {
        return;
    }

    SecureZeroMemory(value->data(), value->size() * sizeof(wchar_t));
    value->clear();
}

struct DeepSeekPollSecrets
{
    std::wstring api_key;
    std::vector<std::wstring> headers;

    ~DeepSeekPollSecrets()
    {
        SecureErase(&api_key);
        for (std::wstring& header : headers)
        {
            SecureErase(&header);
        }
    }
};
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
    result.source_name = L"deepseek-api";
    result.fetched_at_unix = std::chrono::duration_cast<std::chrono::seconds>(Now().time_since_epoch()).count();
    result.balance = ProviderBalanceSnapshot{};
    result.balance->currency = Utf8ToWide(*currency);
    result.balance->total_balance = *total_balance;
    result.balance->granted_balance = *granted_balance;
    result.balance->topped_up_balance = *topped_up_balance;
    result.balance->is_available = *is_available;
    result.balance->fetched_at = CurrentLocalTimestamp();
    return result;
}

DeepSeekProvider::DeepSeekProvider(std::wstring api_key_encrypted, std::wstring currency_preference)
    : api_key_encrypted_(std::move(api_key_encrypted))
    , currency_preference_(std::move(currency_preference))
{
}

ProviderPollResult DeepSeekProvider::Poll()
{
    DeepSeekPollSecrets secrets;
    std::wstring decrypt_error;
    if (!DecryptStringForCurrentUser(api_key_encrypted_, &secrets.api_key, &decrypt_error))
    {
        ProviderPollResult result;
        result.error_message = decrypt_error.empty() ? L"Failed to decrypt the DeepSeek API key." : decrypt_error;
        return result;
    }

    if (secrets.api_key.empty())
    {
        ProviderPollResult result;
        result.error_message = L"The DeepSeek API key is empty.";
        return result;
    }

    secrets.headers.emplace_back(L"Accept: application/json");
    secrets.headers.emplace_back(L"Authorization: Bearer " + secrets.api_key);

    const HttpResponse response = HttpGet(
        L"api.deepseek.com",
        L"/user/balance",
        secrets.headers,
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

std::unique_ptr<IProviderAdapter> CreateDeepSeekProviderAdapter(const ProviderSettingsEntry& settings, std::wstring* error_message)
{
    if (settings.api_key_encrypted.empty())
    {
        if (error_message != nullptr)
        {
            *error_message = L"Please configure a DeepSeek API key first.";
        }
        return nullptr;
    }

    if (error_message != nullptr)
    {
        error_message->clear();
    }
    return std::make_unique<DeepSeekProvider>(settings.api_key_encrypted, settings.currency_preference);
}
