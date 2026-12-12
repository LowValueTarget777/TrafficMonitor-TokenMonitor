#include "SecurityUtils.h"

#include "StringUtils.h"

#include <Windows.h>
#include <wincrypt.h>

#include <vector>

bool EncryptedStringsHaveSamePlaintext(const std::wstring& left, const std::wstring& right)
{
    if (left == right)
    {
        return true;
    }
    std::wstring left_plaintext;
    std::wstring right_plaintext;
    const bool equal = DecryptStringForCurrentUser(left, &left_plaintext, nullptr) &&
        DecryptStringForCurrentUser(right, &right_plaintext, nullptr) && left_plaintext == right_plaintext;
    if (!left_plaintext.empty())
    {
        SecureZeroMemory(left_plaintext.data(), left_plaintext.size() * sizeof(wchar_t));
    }
    if (!right_plaintext.empty())
    {
        SecureZeroMemory(right_plaintext.data(), right_plaintext.size() * sizeof(wchar_t));
    }
    return equal;
}

namespace
{
std::wstring FormatWindowsError(DWORD error_code)
{
    LPWSTR message_buffer = nullptr;
    const DWORD length = FormatMessageW(
        FORMAT_MESSAGE_ALLOCATE_BUFFER | FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_IGNORE_INSERTS,
        nullptr,
        error_code,
        0,
        reinterpret_cast<LPWSTR>(&message_buffer),
        0,
        nullptr);

    std::wstring message = length != 0 && message_buffer != nullptr ? std::wstring(message_buffer, length) : L"Unknown error";
    if (message_buffer != nullptr)
    {
        LocalFree(message_buffer);
    }
    return message;
}

bool EncodeBase64(const BYTE* bytes, DWORD size, std::wstring* output, std::wstring* error_message)
{
    DWORD required_length = 0;
    if (!CryptBinaryToStringW(bytes, size, CRYPT_STRING_BASE64 | CRYPT_STRING_NOCRLF, nullptr, &required_length))
    {
        if (error_message != nullptr)
        {
            *error_message = FormatWindowsError(GetLastError());
        }
        return false;
    }

    std::wstring encoded(required_length, L'\0');
    if (!CryptBinaryToStringW(bytes, size, CRYPT_STRING_BASE64 | CRYPT_STRING_NOCRLF, encoded.data(), &required_length))
    {
        if (error_message != nullptr)
        {
            *error_message = FormatWindowsError(GetLastError());
        }
        return false;
    }

    while (!encoded.empty() && encoded.back() == L'\0')
    {
        encoded.pop_back();
    }

    *output = encoded;
    return true;
}

bool DecodeBase64(const std::wstring& input, std::vector<BYTE>* output, std::wstring* error_message)
{
    DWORD required_size = 0;
    if (!CryptStringToBinaryW(input.c_str(), 0, CRYPT_STRING_BASE64, nullptr, &required_size, nullptr, nullptr))
    {
        if (error_message != nullptr)
        {
            *error_message = FormatWindowsError(GetLastError());
        }
        return false;
    }

    output->assign(required_size, 0);
    if (!CryptStringToBinaryW(input.c_str(), 0, CRYPT_STRING_BASE64, output->data(), &required_size, nullptr, nullptr))
    {
        if (error_message != nullptr)
        {
            *error_message = FormatWindowsError(GetLastError());
        }
        return false;
    }

    output->resize(required_size);
    return true;
}

class SensitiveNarrowBuffer
{
public:
    ~SensitiveNarrowBuffer()
    {
        if (!value.empty())
        {
            SecureZeroMemory(value.data(), value.size());
        }
    }

    std::string value;
};

class SensitiveLocalBlob
{
public:
    ~SensitiveLocalBlob()
    {
        if (value.pbData != nullptr)
        {
            SecureZeroMemory(value.pbData, value.cbData);
            LocalFree(value.pbData);
        }
    }

    DATA_BLOB value{};
};
}

bool EncryptStringForCurrentUser(const std::wstring& plaintext, std::wstring* encrypted_base64, std::wstring* error_message)
{
    if (encrypted_base64 == nullptr)
    {
        return false;
    }

    if (plaintext.empty())
    {
        encrypted_base64->clear();
        return true;
    }

    SensitiveNarrowBuffer utf8_plaintext;
    utf8_plaintext.value = WideToUtf8(plaintext);
    DATA_BLOB input_blob{};
    input_blob.pbData = reinterpret_cast<BYTE*>(utf8_plaintext.value.data());
    input_blob.cbData = static_cast<DWORD>(utf8_plaintext.value.size());

    DATA_BLOB output_blob{};
    if (!CryptProtectData(&input_blob, L"TokenMonitor", nullptr, nullptr, nullptr, 0, &output_blob))
    {
        if (error_message != nullptr)
        {
            *error_message = FormatWindowsError(GetLastError());
        }
        return false;
    }

    const bool success = EncodeBase64(output_blob.pbData, output_blob.cbData, encrypted_base64, error_message);
    LocalFree(output_blob.pbData);
    return success;
}

bool DecryptStringForCurrentUser(const std::wstring& encrypted_base64, std::wstring* plaintext, std::wstring* error_message)
{
    if (plaintext == nullptr)
    {
        return false;
    }

    if (encrypted_base64.empty())
    {
        plaintext->clear();
        return true;
    }

    std::vector<BYTE> encrypted_bytes;
    if (!DecodeBase64(encrypted_base64, &encrypted_bytes, error_message))
    {
        return false;
    }

    DATA_BLOB input_blob{};
    input_blob.pbData = encrypted_bytes.data();
    input_blob.cbData = static_cast<DWORD>(encrypted_bytes.size());

    DATA_BLOB output_blob{};
    if (!CryptUnprotectData(&input_blob, nullptr, nullptr, nullptr, nullptr, 0, &output_blob))
    {
        if (error_message != nullptr)
        {
            *error_message = FormatWindowsError(GetLastError());
        }
        return false;
    }

    SensitiveLocalBlob sensitive_output;
    sensitive_output.value = output_blob;
    SensitiveNarrowBuffer utf8_plaintext;
    utf8_plaintext.value.assign(reinterpret_cast<const char*>(output_blob.pbData), output_blob.cbData);
    *plaintext = Utf8ToWide(utf8_plaintext.value);
    return true;
}
