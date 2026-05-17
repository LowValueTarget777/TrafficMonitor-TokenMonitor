#pragma once

#include <optional>
#include <string>
#include <vector>

namespace JsonUtils
{
std::optional<std::string> ExtractString(const std::string& json, const std::string& key);
std::optional<int> ExtractInt(const std::string& json, const std::string& key);
std::optional<bool> ExtractBool(const std::string& json, const std::string& key);
std::optional<double> ExtractDoubleFromString(const std::string& json, const std::string& key);
std::optional<std::string> ExtractObject(const std::string& json, const std::string& key);
std::vector<std::string> ExtractObjectArray(const std::string& json, const std::string& key);
}
