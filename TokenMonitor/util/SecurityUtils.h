#pragma once

#include <string>

bool EncryptStringForCurrentUser(const std::wstring& plaintext, std::wstring* encrypted_base64, std::wstring* error_message);
bool DecryptStringForCurrentUser(const std::wstring& encrypted_base64, std::wstring* plaintext, std::wstring* error_message);
bool EncryptedStringsHaveSamePlaintext(const std::wstring& left, const std::wstring& right);
