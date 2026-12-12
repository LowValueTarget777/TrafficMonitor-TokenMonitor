#include "WinHttpClient.h"

#include <Windows.h>
#include <winhttp.h>

#include <vector>

namespace
{
std::wstring FormatWindowsError(DWORD error_code)
{
    if (error_code == ERROR_WINHTTP_TIMEOUT)
        return L"\u8bf7\u6c42\u8d85\u65f6\uff0c\u8bf7\u68c0\u67e5\u7f51\u7edc\u6216\u4ee3\u7406";
    if (error_code == ERROR_WINHTTP_SECURE_FAILURE)
        return L"\u670d\u52a1\u5668\u8bc1\u4e66\u9a8c\u8bc1\u5931\u8d25";
    return L"\u7f51\u7edc\u8fde\u63a5\u5931\u8d25\uff0cWindows \u9519\u8bef\u7801 " + std::to_wstring(error_code);
}

class WinHttpHandle
{
public:
    explicit WinHttpHandle(HINTERNET handle = nullptr) : handle_(handle) {}
    ~WinHttpHandle()
    {
        if (handle_ != nullptr)
        {
            WinHttpCloseHandle(handle_);
        }
    }

    WinHttpHandle(const WinHttpHandle&) = delete;
    WinHttpHandle& operator=(const WinHttpHandle&) = delete;

    WinHttpHandle(WinHttpHandle&& other) noexcept : handle_(other.handle_)
    {
        other.handle_ = nullptr;
    }

    WinHttpHandle& operator=(WinHttpHandle&& other) noexcept
    {
        if (this != &other)
        {
            if (handle_ != nullptr)
            {
                WinHttpCloseHandle(handle_);
            }
            handle_ = other.handle_;
            other.handle_ = nullptr;
        }
        return *this;
    }

    HINTERNET get() const { return handle_; }
    explicit operator bool() const { return handle_ != nullptr; }

private:
    HINTERNET handle_ = nullptr;
};

class SensitiveWideBuffer
{
public:
    ~SensitiveWideBuffer()
    {
        if (!value.empty())
        {
            SecureZeroMemory(value.data(), value.size() * sizeof(wchar_t));
        }
    }

    std::wstring value;
};
}

HttpResponse HttpGet(
    const std::wstring& host,
    const std::wstring& path,
    const std::vector<std::wstring>& headers,
    int timeout_ms)
{
    HttpResponse response;

    const auto deadline = GetTickCount64() + static_cast<ULONGLONG>(timeout_ms);
    WinHttpHandle session(WinHttpOpen(
        L"TokenMonitor/1.3.0",
        WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY,
        WINHTTP_NO_PROXY_NAME,
        WINHTTP_NO_PROXY_BYPASS,
        0));
    if (!session)
    {
        response.error_message = FormatWindowsError(GetLastError());
        return response;
    }

    WinHttpSetTimeouts(session.get(), timeout_ms, timeout_ms, timeout_ms, timeout_ms);

    WinHttpHandle connection(WinHttpConnect(session.get(), host.c_str(), INTERNET_DEFAULT_HTTPS_PORT, 0));
    if (!connection)
    {
        response.error_message = FormatWindowsError(GetLastError());
        return response;
    }

    WinHttpHandle request(WinHttpOpenRequest(
        connection.get(),
        L"GET",
        path.c_str(),
        nullptr,
        WINHTTP_NO_REFERER,
        WINHTTP_DEFAULT_ACCEPT_TYPES,
        WINHTTP_FLAG_SECURE));
    if (!request)
    {
        response.error_message = FormatWindowsError(GetLastError());
        return response;
    }

    DWORD redirect_policy = WINHTTP_OPTION_REDIRECT_POLICY_NEVER;
    if (!WinHttpSetOption(request.get(), WINHTTP_OPTION_REDIRECT_POLICY, &redirect_policy, sizeof(redirect_policy)))
    {
        response.error_message = L"\u65e0\u6cd5\u8bbe\u7f6e\u8bf7\u6c42\u91cd\u5b9a\u5411\u7b56\u7565";
        return response;
    }
    SensitiveWideBuffer sensitive_header_block;
    std::wstring& header_block = sensitive_header_block.value;
    for (const std::wstring& header : headers)
    {
        header_block += header;
        header_block += L"\r\n";
    }

    if (!WinHttpSendRequest(
        request.get(),
        header_block.empty() ? WINHTTP_NO_ADDITIONAL_HEADERS : header_block.c_str(),
        header_block.empty() ? 0 : static_cast<DWORD>(header_block.size()),
        WINHTTP_NO_REQUEST_DATA,
        0,
        0,
        0))
    {
        response.error_message = FormatWindowsError(GetLastError());
        return response;
    }

    if (!WinHttpReceiveResponse(request.get(), nullptr))
    {
        response.error_message = FormatWindowsError(GetLastError());
        return response;
    }

    DWORD status_code = 0;
    DWORD status_code_size = sizeof(status_code);
    if (!WinHttpQueryHeaders(
        request.get(),
        WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
        WINHTTP_HEADER_NAME_BY_INDEX,
        &status_code,
        &status_code_size,
        WINHTTP_NO_HEADER_INDEX))
    {
        response.error_message = FormatWindowsError(GetLastError());
        return response;
    }

    std::string response_body;
    for (;;)
    {
        if (GetTickCount64() >= deadline)
        {
            response.error_message = L"\u8bfb\u53d6\u54cd\u5e94\u8d85\u65f6";
            return response;
        }
        DWORD available_size = 0;
        if (!WinHttpQueryDataAvailable(request.get(), &available_size))
        {
            response.error_message = FormatWindowsError(GetLastError());
            return response;
        }

        if (available_size == 0)
        {
            break;
        }

        if (available_size > 1024 * 1024 - response_body.size())
        {
            response.error_message = L"\u54cd\u5e94\u8d85\u8fc7 1 MiB\uff0c\u5df2\u505c\u6b62\u8bfb\u53d6";
            return response;
        }
        std::vector<char> buffer(available_size);
        DWORD downloaded_size = 0;
        if (!WinHttpReadData(request.get(), buffer.data(), available_size, &downloaded_size))
        {
            response.error_message = FormatWindowsError(GetLastError());
            return response;
        }

        if (downloaded_size == 0)
            break;
        response_body.append(buffer.data(), buffer.data() + downloaded_size);
    }

    response.success = true;
    response.status_code = static_cast<int>(status_code);
    response.body = std::move(response_body);
    return response;
}
