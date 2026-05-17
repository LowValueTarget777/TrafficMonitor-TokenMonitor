#include "StringUtils.h"

#include <Windows.h>

#include <algorithm>
#include <cwctype>
#include <iomanip>
#include <sstream>

std::string WideToUtf8(const std::wstring& value)
{
    if (value.empty())
    {
        return {};
    }

    const int size = WideCharToMultiByte(CP_UTF8, 0, value.c_str(), static_cast<int>(value.size()), nullptr, 0, nullptr, nullptr);
    std::string result(size, '\0');
    WideCharToMultiByte(CP_UTF8, 0, value.c_str(), static_cast<int>(value.size()), result.data(), size, nullptr, nullptr);
    return result;
}

std::wstring Utf8ToWide(const std::string& value)
{
    if (value.empty())
    {
        return {};
    }

    const int size = MultiByteToWideChar(CP_UTF8, 0, value.c_str(), static_cast<int>(value.size()), nullptr, 0);
    std::wstring result(size, L'\0');
    MultiByteToWideChar(CP_UTF8, 0, value.c_str(), static_cast<int>(value.size()), result.data(), size);
    return result;
}

std::string EscapeJsonString(const std::string& value)
{
    std::string escaped;
    escaped.reserve(value.size());
    for (const char current : value)
    {
        switch (current)
        {
        case '\\':
            escaped += "\\\\";
            break;
        case '"':
            escaped += "\\\"";
            break;
        case '\n':
            escaped += "\\n";
            break;
        case '\r':
            escaped += "\\r";
            break;
        case '\t':
            escaped += "\\t";
            break;
        default:
            escaped.push_back(current);
            break;
        }
    }
    return escaped;
}

std::wstring FormatAmount(double amount)
{
    std::wostringstream stream;
    stream << std::fixed << std::setprecision(2) << amount;
    return stream.str();
}

std::wstring FormatCurrency(const std::wstring& currency, double amount)
{
    const std::wstring normalized_currency = ToUpperCopy(currency);
    const wchar_t* prefix = normalized_currency == L"USD" ? L"USD " : L"CNY ";

    std::wostringstream stream;
    stream << prefix << std::fixed << std::setprecision(2) << amount;
    return stream.str();
}

std::wstring ToUpperCopy(const std::wstring& value)
{
    std::wstring normalized = value;
    std::transform(
        normalized.begin(),
        normalized.end(),
        normalized.begin(),
        [](wchar_t current) { return static_cast<wchar_t>(std::towupper(current)); });
    return normalized;
}
