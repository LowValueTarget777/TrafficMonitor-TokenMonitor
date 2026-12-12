#include "JsonUtils.h"

#include <cctype>
#include <charconv>
#include <cmath>
#include <limits>
#include <string_view>

namespace
{
class JsonValidator
{
public:
    explicit JsonValidator(const std::string& text)
        : text_(text)
    {
    }

    bool ParseRootObject()
    {
        if (text_.size() >= 3 && static_cast<unsigned char>(text_[0]) == 0xEF &&
            static_cast<unsigned char>(text_[1]) == 0xBB && static_cast<unsigned char>(text_[2]) == 0xBF)
        {
            position_ = 3;
        }
        SkipWhitespace();
        if (!ParseObject())
        {
            return false;
        }
        SkipWhitespace();
        return position_ == text_.size();
    }

private:
    void SkipWhitespace()
    {
        while (position_ < text_.size() && std::isspace(static_cast<unsigned char>(text_[position_])) != 0)
        {
            ++position_;
        }
    }

    bool Consume(char expected)
    {
        if (position_ >= text_.size() || text_[position_] != expected)
        {
            return false;
        }
        ++position_;
        return true;
    }

    bool ParseValue()
    {
        SkipWhitespace();
        if (position_ >= text_.size())
        {
            return false;
        }

        switch (text_[position_])
        {
        case '{':
            return ParseObject();
        case '[':
            return ParseArray();
        case '"':
            return ParseString();
        case 't':
            return ParseLiteral("true");
        case 'f':
            return ParseLiteral("false");
        case 'n':
            return ParseLiteral("null");
        default:
            return ParseNumber();
        }
    }

    bool ParseObject()
    {
        if (!Consume('{'))
        {
            return false;
        }
        SkipWhitespace();
        if (Consume('}'))
        {
            return true;
        }

        while (true)
        {
            if (!ParseString())
            {
                return false;
            }
            SkipWhitespace();
            if (!Consume(':') || !ParseValue())
            {
                return false;
            }
            SkipWhitespace();
            if (Consume('}'))
            {
                return true;
            }
            if (!Consume(','))
            {
                return false;
            }
            SkipWhitespace();
        }
    }

    bool ParseArray()
    {
        if (!Consume('['))
        {
            return false;
        }
        SkipWhitespace();
        if (Consume(']'))
        {
            return true;
        }

        while (true)
        {
            if (!ParseValue())
            {
                return false;
            }
            SkipWhitespace();
            if (Consume(']'))
            {
                return true;
            }
            if (!Consume(','))
            {
                return false;
            }
            SkipWhitespace();
        }
    }

    bool ParseString()
    {
        if (!Consume('"'))
        {
            return false;
        }
        while (position_ < text_.size())
        {
            const unsigned char current = static_cast<unsigned char>(text_[position_++]);
            if (current == '"')
            {
                return true;
            }
            if (current < 0x20)
            {
                return false;
            }
            if (current != '\\')
            {
                continue;
            }
            if (position_ >= text_.size())
            {
                return false;
            }
            const char escaped = text_[position_++];
            if (escaped == 'u')
            {
                for (int index = 0; index < 4; ++index)
                {
                    if (position_ >= text_.size() || std::isxdigit(static_cast<unsigned char>(text_[position_++])) == 0)
                    {
                        return false;
                    }
                }
            }
            else if (escaped != '"' && escaped != '\\' && escaped != '/' && escaped != 'b' &&
                escaped != 'f' && escaped != 'n' && escaped != 'r' && escaped != 't')
            {
                return false;
            }
        }
        return false;
    }

    bool ParseLiteral(const char* literal)
    {
        const size_t length = std::char_traits<char>::length(literal);
        if (text_.compare(position_, length, literal) != 0)
        {
            return false;
        }
        position_ += length;
        return true;
    }

    bool ParseNumber()
    {
        const size_t start = position_;
        if (position_ < text_.size() && text_[position_] == '-')
        {
            ++position_;
        }
        if (position_ >= text_.size())
        {
            return false;
        }
        if (text_[position_] == '0')
        {
            ++position_;
        }
        else if (text_[position_] >= '1' && text_[position_] <= '9')
        {
            while (position_ < text_.size() && std::isdigit(static_cast<unsigned char>(text_[position_])) != 0)
            {
                ++position_;
            }
        }
        else
        {
            return false;
        }

        if (position_ < text_.size() && text_[position_] == '.')
        {
            ++position_;
            const size_t fraction_start = position_;
            while (position_ < text_.size() && std::isdigit(static_cast<unsigned char>(text_[position_])) != 0)
            {
                ++position_;
            }
            if (position_ == fraction_start)
            {
                return false;
            }
        }

        if (position_ < text_.size() && (text_[position_] == 'e' || text_[position_] == 'E'))
        {
            ++position_;
            if (position_ < text_.size() && (text_[position_] == '+' || text_[position_] == '-'))
            {
                ++position_;
            }
            const size_t exponent_start = position_;
            while (position_ < text_.size() && std::isdigit(static_cast<unsigned char>(text_[position_])) != 0)
            {
                ++position_;
            }
            if (position_ == exponent_start)
            {
                return false;
            }
        }
        return position_ > start;
    }

private:
    const std::string& text_;
    size_t position_ = 0;
};

size_t SkipWhitespace(const std::string& text, size_t position)
{
    while (position < text.size() && std::isspace(static_cast<unsigned char>(text[position])) != 0)
    {
        ++position;
    }
    return position;
}

size_t SkipStringValue(const std::string& json, size_t position);

// Match direct object members only. Nested provider settings and RPC IDs are independent.
size_t FindValueStart(const std::string& json, const std::string& key)
{
    int depth = 0;
    for (size_t pos = 0; pos < json.size(); ++pos)
    {
        const char c = json[pos];
        if (c == '{' || c == '[')
        {
            ++depth;
        }
        else if (c == '}' || c == ']')
        {
            --depth;
        }
        else if (c == '"')
        {
            const size_t end = SkipStringValue(json, pos);
            if (end == std::string::npos)
                return end;
            if (depth == 1 && end - pos == key.size() + 2 && json.compare(pos + 1, key.size(), key) == 0)
            {
                const size_t colon = SkipWhitespace(json, end);
                if (colon < json.size() && json[colon] == ':')
                    return SkipWhitespace(json, colon + 1);
            }
            pos = end - 1;
        }
    }
    return std::string::npos;
}

std::optional<double> FiniteNumber(std::string_view text)
{
    if (text.empty())
        return std::nullopt;
    double value = 0;
    const auto end = text.data() + text.size();
    const auto parsed = std::from_chars(text.data(), end, value);
    if (parsed.ec != std::errc{} || parsed.ptr != end || !std::isfinite(value))
        return std::nullopt;
    return value;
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

size_t SkipStringValue(const std::string& json, size_t position)
{
    if (position >= json.size() || json[position] != '"')
    {
        return std::string::npos;
    }
    bool escaping = false;
    for (++position; position < json.size(); ++position)
    {
        const char current = json[position];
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
            return position + 1;
        }
    }
    return std::string::npos;
}

bool IsArrayOf(const std::string& json, const std::string& key, char expected_start)
{
    const size_t start = FindValueStart(json, key);
    const std::optional<std::string> captured = CaptureBlock(json, start, '[', ']');
    if (!captured.has_value())
    {
        return false;
    }

    size_t position = SkipWhitespace(*captured, 1);
    if (position < captured->size() && (*captured)[position] == ']')
    {
        return true;
    }
    while (position + 1 < captured->size())
    {
        if ((*captured)[position] == ']')
        {
            return true;
        }
        if ((*captured)[position] != expected_start)
        {
            return false;
        }

        if (expected_start == '{')
        {
            const std::optional<std::string> value = CaptureBlock(*captured, position, '{', '}');
            if (!value.has_value())
            {
                return false;
            }
            position += value->size();
        }
        else
        {
            position = SkipStringValue(*captured, position);
            if (position == std::string::npos)
            {
                return false;
            }
        }

        position = SkipWhitespace(*captured, position);
        if (position >= captured->size() || (*captured)[position] == ']')
        {
            return position < captured->size();
        }
        if ((*captured)[position] != ',')
        {
            return false;
        }
        position = SkipWhitespace(*captured, position + 1);
    }
    return false;
}
}

bool JsonUtils::IsValidObject(const std::string& json)
{
    return JsonValidator(json).ParseRootObject();
}

JsonUtils::ValueType JsonUtils::GetValueType(const std::string& json, const std::string& key)
{
    const size_t start = FindValueStart(json, key);
    if (start == std::string::npos || start >= json.size())
    {
        return ValueType::Missing;
    }
    switch (json[start])
    {
    case '"':
        return ValueType::String;
    case '{':
        return ValueType::Object;
    case '[':
        return ValueType::Array;
    case 't':
    case 'f':
        return ValueType::Boolean;
    case 'n':
        return ValueType::Null;
    default:
        return json[start] == '-' || std::isdigit(static_cast<unsigned char>(json[start])) != 0
            ? ValueType::Number
            : ValueType::Invalid;
    }
}

bool JsonUtils::IsArrayOfObjects(const std::string& json, const std::string& key)
{
    return IsArrayOf(json, key, '{');
}

bool JsonUtils::IsArrayOfStrings(const std::string& json, const std::string& key)
{
    return IsArrayOf(json, key, '"');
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
    const auto value = ExtractDouble(json, key);
    if (!value || std::trunc(*value) != *value || *value < (std::numeric_limits<int>::min)() ||
        *value > (std::numeric_limits<int>::max)())
        return std::nullopt;
    return static_cast<int>(*value);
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
    const auto text = ExtractString(json, key);
    return text ? FiniteNumber(*text) : std::nullopt;
}

std::optional<double> JsonUtils::ExtractDouble(const std::string& json, const std::string& key)
{
    const size_t start = FindValueStart(json, key);
    if (start == std::string::npos || start >= json.size())
        return std::nullopt;
    if (json[start] == '"')
        return ExtractDoubleFromString(json, key);
    const size_t end = json.find_first_of(",}] \t\r\n", start);
    return FiniteNumber(std::string_view(json).substr(start, end - start));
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

std::vector<std::string> JsonUtils::ExtractStringArray(const std::string& json, const std::string& key)
{
    std::vector<std::string> values;
    const size_t start = FindValueStart(json, key);
    if (start == std::string::npos || start >= json.size() || json[start] != '[')
    {
        return values;
    }

    const std::optional<std::string> array_text = CaptureBlock(json, start, '[', ']');
    if (!array_text.has_value())
    {
        return values;
    }

    for (size_t index = 1; index + 1 < array_text->size(); ++index)
    {
        index = SkipWhitespace(*array_text, index);
        if (index >= array_text->size() - 1)
        {
            break;
        }
        if ((*array_text)[index] != '"')
        {
            continue;
        }

        if (const std::optional<std::string> value = ParseJsonString(*array_text, index); value.has_value())
        {
            values.push_back(*value);
        }

        bool escaping = false;
        for (++index; index < array_text->size(); ++index)
        {
            const char current = (*array_text)[index];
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
                break;
            }
        }
    }
    return values;
}
