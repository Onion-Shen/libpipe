#ifndef FILE_SYSTEM_H
#define FILE_SYSTEM_H

#include <memory>
#include <string>
#include <vector>

class FileSystem
{
  public:
    FileSystem() = default;
    ~FileSystem() = default;

    static std::shared_ptr<FileSystem> system();

    bool isDir(const std::string &path) const;
    std::string getCWD() const;
    std::vector<std::string> currentDirectoryFiles(const std::string &path) const;
    std::vector<char> readFile(const std::string &filePath) const;
};

#endif
