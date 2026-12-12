#pragma once

#include <chrono>
#include <optional>
#include <string>

std::chrono::system_clock::time_point Now();
std::wstring CurrentLocalTimestamp();
std::wstring CurrentLocalDayKey();
std::wstring CurrentLocalMonthKey();
std::wstring FormatLocalTimestampFromUnix(long long unix_timestamp);

std::optional<long long> ParseIso8601UtcTimestamp(const std::string& timestamp);
