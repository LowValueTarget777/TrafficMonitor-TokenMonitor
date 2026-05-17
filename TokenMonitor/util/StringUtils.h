#pragma once

#include <string>

std::string WideToUtf8(const std::wstring& value);
std::wstring Utf8ToWide(const std::string& value);
std::string EscapeJsonString(const std::string& value);
std::wstring FormatAmount(double amount);
std::wstring FormatCurrency(const std::wstring& currency, double amount);
std::wstring ToUpperCopy(const std::wstring& value);
