#include "TimeUtils.h"

#include <ctime>
#include <cctype>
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

std::optional<long long> ParseIso8601UtcTimestamp(const std::string& timestamp)
{
    if (timestamp.size() < 19)
        return std::nullopt;

    std::tm parsed{};
    std::istringstream stream(timestamp.substr(0, 19));
    stream >> std::get_time(&parsed, "%Y-%m-%dT%H:%M:%S");
    if (stream.fail())
        return std::nullopt;
    size_t pos = 19;
    const auto digit = [&](size_t i) {
        return i < timestamp.size() && std::isdigit(static_cast<unsigned char>(timestamp[i]));
    };
    if (pos < timestamp.size() && timestamp[pos] == '.')
    {
        if (!digit(++pos))
            return std::nullopt;
        while (digit(pos))
            ++pos;
    }
    int offset = 0;
    if (pos == timestamp.size() || timestamp.substr(pos) == "Z")
    {
        // Older sessions sometimes omit the UTC suffix.
    }
    else if (timestamp.size() == pos + 6 && (timestamp[pos] == '+' || timestamp[pos] == '-') &&
        digit(pos + 1) && digit(pos + 2) && timestamp[pos + 3] == ':' && digit(pos + 4) && digit(pos + 5))
    {
        const int hours = std::stoi(timestamp.substr(pos + 1, 2));
        const int minutes = std::stoi(timestamp.substr(pos + 4, 2));
        if (hours > 23 || minutes > 59)
            return std::nullopt;
        offset = (timestamp[pos] == '-' ? -1 : 1) * (hours * 60 + minutes) * 60;
    }
    else
        return std::nullopt;
    const int day = parsed.tm_mday;
    const long long utc = _mkgmtime64(&parsed);
    if (utc <= 0 || parsed.tm_mday != day)
        return std::nullopt;
    return utc - offset;
}
