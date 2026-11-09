#include "FileSystem.h"

#include <filesystem>
#include <fstream>
#include <mutex>
#include <system_error>

namespace
{
std::shared_ptr<FileSystem> defaultSystem;
std::once_flag flag;
} // namespace

std::shared_ptr<FileSystem> FileSystem::system()
{
    std::call_once(flag, []() { defaultSystem = std::make_shared<FileSystem>(); });
    return defaultSystem;
}

bool FileSystem::isDir(const std::string &path) const
{
    std::error_code error;
    return std::filesystem::is_directory(path, error);
}

std::string FileSystem::getCWD() const
{
    std::error_code error;
    auto path = std::filesystem::current_path(error);
    return error ? std::string() : path.string();
}

std::vector<std::string> FileSystem::currentDirectoryFiles(const std::string &path) const
{
    std::vector<std::string> files;

    std::error_code error;
    std::filesystem::directory_iterator iterator(path, error);
    if (error)
    {
        return files;
    }

    for (const auto &entry : iterator)
    {
        auto name = entry.path().filename().string();
        if (name != "." && name != "..")
        {
            files.push_back(std::move(name));
        }
    }

    return files;
}

std::vector<char> FileSystem::readFile(const std::string &filePath) const
{
    std::error_code error;
    auto size = std::filesystem::file_size(filePath, error);
    if (error)
    {
        return {};
    }

    std::ifstream input(filePath, std::ios::binary);
    if (!input)
    {
        return {};
    }

    std::vector<char> bytes(static_cast<std::size_t>(size));
    if (!bytes.empty())
    {
        input.read(bytes.data(), static_cast<std::streamsize>(bytes.size()));
        if (!input)
        {
            return {};
        }
    }

    return bytes;
}
