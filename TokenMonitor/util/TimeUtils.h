#pragma once

#include <chrono>
#include <string>

std::chrono::system_clock::time_point Now();
std::wstring CurrentLocalTimestamp();
std::wstring CurrentLocalDayKey();
std::wstring CurrentLocalMonthKey();
std::wstring FormatLocalTimestampFromUnix(long long unix_timestamp);
bool IsStale(const std::chrono::system_clock::time_point& last_success_time, int refresh_seconds);
