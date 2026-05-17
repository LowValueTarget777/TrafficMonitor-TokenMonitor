#include "TimeUtils.h"

#include <ctime>
#include <iomanip>
#include <sstream>

namespace
{
std::tm ToLocalTime(const std::chrono::system_clock::time_point& time_point)
{
    const std::time_t time_value = std::chrono::system_clock::to_time_t(time_point);
    std::tm local_time{};
    localtime_s(&local_time, &time_value);
    return local_time;
}
}

std::chrono::system_clock::time_point Now()
{
    return std::chrono::system_clock::now();
}

std::wstring CurrentLocalTimestamp()
{
    const std::tm local_time = ToLocalTime(Now());
    std::wostringstream stream;
    stream << std::put_time(&local_time, L"%Y-%m-%d %H:%M:%S");
    return stream.str();
}

std::wstring CurrentLocalDayKey()
{
    const std::tm local_time = ToLocalTime(Now());
    std::wostringstream stream;
    stream << std::put_time(&local_time, L"%Y-%m-%d");
    return stream.str();
}

std::wstring CurrentLocalMonthKey()
{
    const std::tm local_time = ToLocalTime(Now());
    std::wostringstream stream;
    stream << std::put_time(&local_time, L"%Y-%m");
    return stream.str();
}

std::wstring FormatLocalTimestampFromUnix(long long unix_timestamp)
{
    if (unix_timestamp <= 0)
    {
        return {};
    }

    const auto time_point = std::chrono::system_clock::from_time_t(static_cast<std::time_t>(unix_timestamp));
    const std::tm local_time = ToLocalTime(time_point);
    std::wostringstream stream;
    stream << std::put_time(&local_time, L"%Y-%m-%d %H:%M:%S");
    return stream.str();
}

bool IsStale(const std::chrono::system_clock::time_point& last_success_time, int refresh_seconds)
{
    if (last_success_time.time_since_epoch().count() == 0)
    {
        return true;
    }

    const auto stale_after = std::chrono::seconds(std::max(10, refresh_seconds * 2));
    return (Now() - last_success_time) > stale_after;
}
