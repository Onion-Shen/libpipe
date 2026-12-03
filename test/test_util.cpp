#include "FileSystem.h"
#include "LexerReader.h"
#include "StringEncoder.h"
#include "U8String.h"
#include "test_helpers.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <stdexcept>
#include <string>

#ifdef _WIN32
#include <process.h>
#else
#include <unistd.h>
#endif

namespace
{
struct TempDirectory
{
    TempDirectory()
    {
        auto base = std::filesystem::temp_directory_path();
#ifdef _WIN32
        auto pid = _getpid();
#else
        auto pid = ::getpid();
#endif
        for (int attempt = 0; attempt < 100; ++attempt)
        {
            path = base / ("libpipe_test_" + std::to_string(pid) + "_" + std::to_string(attempt));
            if (std::filesystem::create_directory(path))
            {
                return;
            }
        }
    }

    ~TempDirectory()
    {
        std::error_code error;
        std::filesystem::remove_all(path, error);
    }

    std::filesystem::path path;
};
} // namespace

TEST(LexerReader, ReadsBinaryData)
{
    auto bytes = toBytes("hello world");
    LexerReader reader(bytes);

    EXPECT_EQ(reader.size(), bytes.size());
    EXPECT_FALSE(reader.eof());
    EXPECT_EQ(reader.remaining(), "hello world");

    reader.consume(6);
    EXPECT_EQ(reader.remaining(), "world");
    EXPECT_FALSE(reader.eof());

    reader.consume(100);
    EXPECT_TRUE(reader.eof());
    EXPECT_TRUE(reader.remaining().empty());
}

TEST(LexerReader, ReadsFile)
{
    TempDirectory directory;
    auto file = directory.path / "data.txt";
    {
        std::ofstream output(file, std::ios::binary);
        output << "file contents";
    }

    LexerReader reader(file.string());
    EXPECT_EQ(reader.remaining(), "file contents");
}

TEST(LexerReader, MissingFileThrows)
{
    TempDirectory directory;
    EXPECT_THROW(LexerReader((directory.path / "missing.txt").string()), std::runtime_error);
}

TEST(FileSystem, QueriesDirectoriesAndFiles)
{
    TempDirectory directory;
    {
        std::ofstream(directory.path / "a.txt") << "A";
        std::ofstream(directory.path / "b.txt") << "B";
        std::filesystem::create_directory(directory.path / "sub");
    }

    auto system = FileSystem::system();
    ASSERT_NE(system, nullptr);

    EXPECT_TRUE(system->isDir(directory.path.string()));
    EXPECT_FALSE(system->isDir((directory.path / "a.txt").string()));
    EXPECT_FALSE(system->isDir((directory.path / "missing").string()));
    EXPECT_FALSE(system->getCWD().empty());

    auto entries = system->currentDirectoryFiles(directory.path.string());
    EXPECT_EQ(entries.size(), 3u);
    EXPECT_NE(std::find(entries.begin(), entries.end(), "a.txt"), entries.end());
    EXPECT_NE(std::find(entries.begin(), entries.end(), "sub"), entries.end());

    EXPECT_TRUE(system->currentDirectoryFiles((directory.path / "missing").string()).empty());
}

TEST(FileSystem, ReadsBinaryFile)
{
    TempDirectory directory;
    auto file = directory.path / "binary.bin";
    const std::string data("hello\0world", 11);
    {
        std::ofstream output(file, std::ios::binary);
        output.write(data.data(), static_cast<std::streamsize>(data.size()));
    }

    auto bytes = FileSystem::system()->readFile(file.string());
    EXPECT_EQ(std::string(bytes.begin(), bytes.end()), data);

    std::ofstream(directory.path / "empty.bin", std::ios::binary).close();
    EXPECT_TRUE(FileSystem::system()->readFile((directory.path / "empty.bin").string()).empty());

    EXPECT_TRUE(FileSystem::system()->readFile((directory.path / "missing.bin").string()).empty());
}

#ifdef LIBPIPE_TEST_HAVE_STRING_ENCODER
TEST(StringEncoder, ConvertsUTF8ToUTF8)
{
    StringEncoder encoder("UTF-8", "UTF-8");
    ASSERT_TRUE(encoder.valid());

    const std::string text = "h\xC3\xA9llo";
    EXPECT_EQ(encoder.convert(text), text);
    EXPECT_EQ(encoder.convert(std::string()), "");
}

TEST(StringEncoder, RejectsUnknownEncoding)
{
    StringEncoder encoder("definitely-not-an-encoding", "UTF-8");
    EXPECT_FALSE(encoder.valid());
    EXPECT_EQ(encoder.convert("abc"), "");
}
#else
TEST(StringEncoder, UnavailableWithoutIconv)
{
    StringEncoder encoder("UTF-8", "UTF-8");
    EXPECT_FALSE(encoder.valid());
    EXPECT_EQ(encoder.convert("abc"), "");
}
#endif

TEST(U8String, Lengths)
{
    U8String text("h\xC3\xA9llo");
    EXPECT_EQ(text.length(), 6u);
    EXPECT_EQ(text.unicodeLength(), 5u);

    U8String emoji("a\xF0\x9F\x98\x80");
    EXPECT_EQ(emoji.length(), 5u);
    EXPECT_EQ(emoji.unicodeLength(), 2u);

    EXPECT_EQ(U8String().length(), 0u);
    EXPECT_EQ(U8String().unicodeLength(), 0u);
}

TEST(U8String, ConstructionAndConcatenation)
{
    const char *raw = "abcdef";
    U8String part(raw, 3);
    EXPECT_EQ(part.value(), "abc");

    U8String left("foo");
    U8String right("bar");
    U8String joined = left + right;
    EXPECT_EQ(joined.value(), "foobar");
    EXPECT_STREQ(joined.c_str(), "foobar");

    U8String empty;
    EXPECT_EQ((empty + left).value(), "foo");
}

TEST(U8String, StreamOutput)
{
    U8String text("streamed");
    std::ostringstream stream;
    stream << text;
    EXPECT_EQ(stream.str(), "streamed");
}
