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

    if (!JsonUtils::IsValidObject(response_body))
    {
        result.error_message = L"DeepSeek \u8fd4\u56de\u7684\u6570\u636e\u683c\u5f0f\u65e0\u6548";
        return result;
    }

    const std::optional<bool> is_available = JsonUtils::ExtractBool(response_body, "is_available");
    const std::vector<std::string> balance_objects = JsonUtils::ExtractObjectArray(response_body, "balance_infos");
    if (!is_available.has_value() || balance_objects.empty())
    {
        result.error_message = L"DeepSeek \u8fd4\u56de\u7684\u6570\u636e\u683c\u5f0f\u65e0\u6548";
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
    if (!currency || (*currency != "CNY" && *currency != "USD") || !total_balance.has_value() || !granted_balance.has_value() || !topped_up_balance.has_value())
    {
        result.error_message = L"DeepSeek \u8fd4\u56de\u7684\u4f59\u989d\u5b57\u6bb5\u7f3a\u5931\u6216\u65e0\u6548";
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
        result.error_message = L"DeepSeek \u5bc6\u94a5\u89e3\u5bc6\u5931\u8d25\uff0c\u8bf7\u91cd\u65b0\u586b\u5199";
        return result;
    }

    if (secrets.api_key.empty())
    {
        ProviderPollResult result;
        result.error_message = L"\u8bf7\u586b\u5199 DeepSeek API Key";
        return result;
    }

    if (secrets.api_key.find_first_of(L"\r\n") != std::wstring::npos)
    {
        ProviderPollResult invalid;
        invalid.error_message = L"API Key \u4e0d\u80fd\u5305\u542b\u6362\u884c\u7b26";
        return invalid;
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
        result.error_message = response.error_message.empty() ? L"DeepSeek \u8fde\u63a5\u5931\u8d25" : response.error_message;
        return result;
    }

    if (response.status_code != 200)
    {
        ProviderPollResult result;
        std::wostringstream message;
        message << L"DeepSeek \u8bf7\u6c42\u5931\u8d25\uff0cHTTP " << response.status_code;
        if (response.status_code == 401 || response.status_code == 403)
            message << L"\uff0c\u8bf7\u68c0\u67e5 API Key \u548c\u6743\u9650";
        else if (response.status_code == 429)
            message << L"\uff0c\u8bf7\u964d\u4f4e\u5237\u65b0\u9891\u7387";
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
            *error_message = L"\u8bf7\u5148\u914d\u7f6e DeepSeek API Key";
        }
        return nullptr;
    }

    if (error_message != nullptr)
    {
        error_message->clear();
    }
    return std::make_unique<DeepSeekProvider>(settings.api_key_encrypted, settings.currency_preference);
}
