#pragma once

#include <string>
#include <vector>

struct HttpResponse
{
    bool success = false;
    int status_code = 0;
    std::string body;
    std::wstring error_message;
};

HttpResponse HttpGet(
    const std::wstring& host,
    const std::wstring& path,
    const std::vector<std::wstring>& headers,
    int timeout_ms);
