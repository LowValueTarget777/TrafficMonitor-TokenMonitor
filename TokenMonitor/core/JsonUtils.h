#pragma once

#include <optional>
#include <string>
#include <vector>

namespace JsonUtils
{
enum class ValueType
{
    Missing,
    String,
    Number,
    Boolean,
    Object,
    Array,
    Null,
    Invalid
};

bool IsValidObject(const std::string& json);
ValueType GetValueType(const std::string& json, const std::string& key);
bool IsArrayOfObjects(const std::string& json, const std::string& key);
bool IsArrayOfStrings(const std::string& json, const std::string& key);
std::optional<std::string> ExtractString(const std::string& json, const std::string& key);
std::optional<int> ExtractInt(const std::string& json, const std::string& key);
std::optional<bool> ExtractBool(const std::string& json, const std::string& key);
std::optional<double> ExtractDouble(const std::string& json, const std::string& key);
std::optional<double> ExtractDoubleFromString(const std::string& json, const std::string& key);
std::optional<std::string> ExtractObject(const std::string& json, const std::string& key);
std::vector<std::string> ExtractObjectArray(const std::string& json, const std::string& key);
std::vector<std::string> ExtractStringArray(const std::string& json, const std::string& key);
}
