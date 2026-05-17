#include "JsonUtils.h"

#include <cctype>

namespace
{
size_t SkipWhitespace(const std::string& text, size_t position)
{
    while (position < text.size() && std::isspace(static_cast<unsigned char>(text[position])) != 0)
    {
        ++position;
    }
    return position;
}

size_t FindValueStart(const std::string& json, const std::string& key)
{
    const std::string pattern = "\"" + key + "\"";
    const size_t key_position = json.find(pattern);
    if (key_position == std::string::npos)
    {
        return std::string::npos;
    }

    const size_t colon_position = json.find(':', key_position + pattern.size());
    if (colon_position == std::string::npos)
    {
        return std::string::npos;
    }

    return SkipWhitespace(json, colon_position + 1);
}

std::optional<std::string> ParseJsonString(const std::string& json, size_t start_position)
{
    if (start_position >= json.size() || json[start_position] != '"')
    {
        return std::nullopt;
    }

    std::string result;
    bool escaping = false;
    for (size_t index = start_position + 1; index < json.size(); ++index)
    {
        const char current = json[index];
        if (escaping)
        {
            switch (current)
            {
            case '"':
            case '\\':
            case '/':
                result.push_back(current);
                break;
            case 'b':
                result.push_back('\b');
                break;
            case 'f':
                result.push_back('\f');
                break;
            case 'n':
                result.push_back('\n');
                break;
            case 'r':
                result.push_back('\r');
                break;
            case 't':
                result.push_back('\t');
                break;
            default:
                result.push_back(current);
                break;
            }
            escaping = false;
            continue;
        }

        if (current == '\\')
        {
            escaping = true;
            continue;
        }

        if (current == '"')
        {
            return result;
        }

        result.push_back(current);
    }

    return std::nullopt;
}

std::optional<std::string> CaptureBlock(const std::string& json, size_t start_position, char open_char, char close_char)
{
    if (start_position >= json.size() || json[start_position] != open_char)
    {
        return std::nullopt;
    }

    int depth = 0;
    bool in_string = false;
    bool escaping = false;
    for (size_t index = start_position; index < json.size(); ++index)
    {
        const char current = json[index];
        if (in_string)
        {
            if (escaping)
            {
                escaping = false;
            }
            else if (current == '\\')
            {
                escaping = true;
            }
            else if (current == '"')
            {
                in_string = false;
            }
            continue;
        }

        if (current == '"')
        {
            in_string = true;
            continue;
        }

        if (current == open_char)
        {
            ++depth;
        }
        else if (current == close_char)
        {
            --depth;
            if (depth == 0)
            {
                return json.substr(start_position, index - start_position + 1);
            }
        }
    }

    return std::nullopt;
}
}

std::optional<std::string> JsonUtils::ExtractString(const std::string& json, const std::string& key)
{
    const size_t start = FindValueStart(json, key);
    if (start == std::string::npos)
    {
        return std::nullopt;
    }
    return ParseJsonString(json, start);
}

std::optional<int> JsonUtils::ExtractInt(const std::string& json, const std::string& key)
{
    const size_t start = FindValueStart(json, key);
    if (start == std::string::npos)
    {
        return std::nullopt;
    }

    size_t end = start;
    while (end < json.size() && (std::isdigit(static_cast<unsigned char>(json[end])) != 0 || json[end] == '-'))
    {
        ++end;
    }

    if (end == start)
    {
        return std::nullopt;
    }

    try
    {
        return std::stoi(json.substr(start, end - start));
    }
    catch (...)
    {
        return std::nullopt;
    }
}

std::optional<bool> JsonUtils::ExtractBool(const std::string& json, const std::string& key)
{
    const size_t start = FindValueStart(json, key);
    if (start == std::string::npos)
    {
        return std::nullopt;
    }

    if (json.compare(start, 4, "true") == 0)
    {
        return true;
    }
    if (json.compare(start, 5, "false") == 0)
    {
        return false;
    }
    return std::nullopt;
}

std::optional<double> JsonUtils::ExtractDoubleFromString(const std::string& json, const std::string& key)
{
    const std::optional<std::string> value = ExtractString(json, key);
    if (!value.has_value())
    {
        return std::nullopt;
    }

    try
    {
        return std::stod(*value);
    }
    catch (...)
    {
        return std::nullopt;
    }
}

std::optional<std::string> JsonUtils::ExtractObject(const std::string& json, const std::string& key)
{
    const size_t start = FindValueStart(json, key);
    if (start == std::string::npos)
    {
        return std::nullopt;
    }
    return CaptureBlock(json, start, '{', '}');
}

std::vector<std::string> JsonUtils::ExtractObjectArray(const std::string& json, const std::string& key)
{
    std::vector<std::string> objects;
    const size_t start = FindValueStart(json, key);
    if (start == std::string::npos || start >= json.size() || json[start] != '[')
    {
        return objects;
    }

    const std::optional<std::string> array_text = CaptureBlock(json, start, '[', ']');
    if (!array_text.has_value() || array_text->size() < 2)
    {
        return objects;
    }

    const std::string& array_json = *array_text;
    for (size_t index = 1; index + 1 < array_json.size(); ++index)
    {
        index = SkipWhitespace(array_json, index);
        if (index >= array_json.size() - 1)
        {
            break;
        }

        if (array_json[index] != '{')
        {
            continue;
        }

        const std::optional<std::string> object_text = CaptureBlock(array_json, index, '{', '}');
        if (!object_text.has_value())
        {
            break;
        }

        objects.push_back(*object_text);
        index += object_text->size() - 1;
    }

    return objects;
}
