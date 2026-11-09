#include "JSObject.h"

#include <charconv>
#include <cstdlib>
#include <iomanip>
#include <limits>
#include <sstream>
#include <stdexcept>
#include <utility>

namespace
{
std::string formatDouble(double value)
{
    std::ostringstream stream;
    stream << std::setprecision(std::numeric_limits<double>::max_digits10) << value;
    return stream.str();
}
} // namespace

JSObject::JSObject(TokenType type) : objectType(type)
{
}

std::string JSObject::toString() const
{
    return "null";
}

JSNumber::JSNumber(std::string_view text, TokenType type)
{
    if (type == TokenType::Boolean)
    {
        objectType = TokenType::Boolean;
        numberVal.intVal = text == "true" ? 1 : 0;
        return;
    }

    if (type == TokenType::Integer)
    {
        std::int64_t value = 0;
        auto result = std::from_chars(text.data(), text.data() + text.size(), value);
        if (result.ec == std::errc() && result.ptr == text.data() + text.size())
        {
            objectType = TokenType::Integer;
            numberVal.intVal = value;
            return;
        }
    }

    if (type != TokenType::Integer && type != TokenType::Float)
    {
        throw std::invalid_argument("unsupported JSNumber token type");
    }

    auto textValue = std::string(text);
    char *end = nullptr;
    auto value = std::strtod(textValue.c_str(), &end);
    if (end != textValue.c_str() + textValue.size())
    {
        throw std::invalid_argument("invalid number in JSON input");
    }

    objectType = TokenType::Float;
    numberVal.floatVal = value;
}

JSNumber::JSNumber(std::int64_t value)
{
    objectType = TokenType::Integer;
    numberVal.intVal = value;
}

JSNumber::JSNumber(double value)
{
    objectType = TokenType::Float;
    numberVal.floatVal = value;
}

JSNumber::JSNumber(bool value)
{
    objectType = TokenType::Boolean;
    numberVal.intVal = value ? 1 : 0;
}

std::int64_t JSNumber::integerValue() const
{
    switch (objectType)
    {
    case TokenType::Integer:
    case TokenType::Boolean:
        return numberVal.intVal;
    case TokenType::Float:
        return static_cast<std::int64_t>(numberVal.floatVal);
    default:
        return 0;
    }
}

double JSNumber::floatValue() const
{
    switch (objectType)
    {
    case TokenType::Float:
        return numberVal.floatVal;
    case TokenType::Integer:
    case TokenType::Boolean:
        return static_cast<double>(numberVal.intVal);
    default:
        return 0.0;
    }
}

bool JSNumber::booleanValue() const
{
    return integerValue() != 0;
}

std::string JSNumber::toString() const
{
    switch (objectType)
    {
    case TokenType::Integer:
        return std::to_string(numberVal.intVal);
    case TokenType::Float:
        return formatDouble(numberVal.floatVal);
    case TokenType::Boolean:
        return numberVal.intVal != 0 ? "true" : "false";
    default:
        return "null";
    }
}

JSString::JSString(std::string value) : value_(std::move(value))
{
    objectType = TokenType::String;
}

std::string JSString::escape(std::string_view value)
{
    std::string output;
    output.reserve(value.size() + 2);
    output.push_back('"');

    for (auto ch : value)
    {
        switch (ch)
        {
        case '"':
            output += "\\\"";
            break;
        case '\\':
            output += "\\\\";
            break;
        case '\b':
            output += "\\b";
            break;
        case '\f':
            output += "\\f";
            break;
        case '\n':
            output += "\\n";
            break;
        case '\r':
            output += "\\r";
            break;
        case '\t':
            output += "\\t";
            break;
        default:
            if (static_cast<unsigned char>(ch) < 0x20)
            {
                static constexpr char hex[] = "0123456789abcdef";
                output += "\\u00";
                output.push_back(hex[(static_cast<unsigned char>(ch) >> 4) & 0x0F]);
                output.push_back(hex[static_cast<unsigned char>(ch) & 0x0F]);
            }
            else
            {
                output.push_back(ch);
            }
            break;
        }
    }

    output.push_back('"');
    return output;
}

std::string JSString::toString() const
{
    return escape(value_);
}

JSArray::JSArray()
{
    objectType = TokenType::Array;
}

void JSArray::addObject(std::shared_ptr<JSObject> object)
{
    if (object)
    {
        objects_.push_back(std::move(object));
    }
}

std::string JSArray::toString() const
{
    std::string output = "[";
    bool first = true;

    for (const auto &object : objects_)
    {
        if (!first)
        {
            output.push_back(',');
        }
        first = false;
        output += object ? object->toString() : "null";
    }

    output.push_back(']');
    return output;
}

JSMap::JSMap()
{
    objectType = TokenType::Map;
}

void JSMap::setObjectAndKey(std::string key, std::shared_ptr<JSObject> value)
{
    if (key.empty() || !value)
    {
        return;
    }

    auto iterator = entries_.find(key);
    if (iterator == entries_.end())
    {
        entries_.emplace(std::move(key), std::move(value));
    }
    else
    {
        iterator->second = std::move(value);
    }
}

std::shared_ptr<JSObject> JSMap::objectForKey(std::string_view key) const
{
    auto iterator = entries_.find(std::string(key));
    return iterator == entries_.end() ? nullptr : iterator->second;
}

std::string JSMap::toString() const
{
    std::string output = "{";
    bool first = true;

    for (const auto &[key, value] : entries_)
    {
        if (!first)
        {
            output.push_back(',');
        }
        first = false;
        output += JSString::escape(key);
        output.push_back(':');
        output += value ? value->toString() : "null";
    }

    output.push_back('}');
    return output;
}

std::ostream &operator<<(std::ostream &os, const JSObject &object)
{
    os << object.toString();
    return os;
}

std::ostream &operator<<(std::ostream &os, const JSObject *object)
{
    if (object)
    {
        os << *object;
    }
    return os;
}
