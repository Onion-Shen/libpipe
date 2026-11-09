#ifndef STRINGS_H
#define STRINGS_H

#include <cctype>
#include <string>
#include <string_view>
#include <vector>

class Strings
{
  public:
    static std::vector<std::string> split(std::string_view source, std::string_view delimiter)
    {
        std::vector<std::string> result;

        if (source.empty())
        {
            return result;
        }

        if (delimiter.empty())
        {
            result.emplace_back(source);
            return result;
        }

        std::size_t start = 0;
        while (start <= source.size())
        {
            auto end = source.find(delimiter, start);
            if (end == std::string_view::npos)
            {
                result.emplace_back(source.substr(start));
                break;
            }

            result.emplace_back(source.substr(start, end - start));
            start = end + delimiter.size();
        }

        return result;
    }

    static std::string join(const std::vector<std::string> &parts, std::string_view delimiter)
    {
        std::string result;
        for (std::size_t index = 0; index < parts.size(); ++index)
        {
            if (index != 0)
            {
                result += delimiter;
            }
            result += parts[index];
        }
        return result;
    }

    static std::string join(const std::vector<std::string_view> &parts, std::string_view delimiter)
    {
        std::string result;
        for (std::size_t index = 0; index < parts.size(); ++index)
        {
            if (index != 0)
            {
                result += delimiter;
            }
            result += parts[index];
        }
        return result;
    }

    static std::string toLowerCase(std::string_view text)
    {
        std::string result(text);
        for (auto &ch : result)
        {
            ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
        }
        return result;
    }

    static std::string toUpperCase(std::string_view text)
    {
        std::string result(text);
        for (auto &ch : result)
        {
            ch = static_cast<char>(std::toupper(static_cast<unsigned char>(ch)));
        }
        return result;
    }

    static bool isPrefix(std::string_view text, std::string_view prefix)
    {
        return text.size() >= prefix.size() && text.compare(0, prefix.size(), prefix) == 0;
    }

    static bool isSuffix(std::string_view text, std::string_view suffix)
    {
        return text.size() >= suffix.size() &&
               text.compare(text.size() - suffix.size(), suffix.size(), suffix) == 0;
    }

    static std::string trimLeft(std::string_view text, char ch = ' ')
    {
        while (!text.empty() && text.front() == ch)
        {
            text.remove_prefix(1);
        }
        return std::string(text);
    }

    static std::string trimRight(std::string_view text, char ch = ' ')
    {
        while (!text.empty() && text.back() == ch)
        {
            text.remove_suffix(1);
        }
        return std::string(text);
    }
};

#endif
