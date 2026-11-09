#include "net/Log.h"

#include <atomic>
#include <cstdio>

namespace net
{
namespace
{
std::atomic<LogLevel> gLevel{LogLevel::Info};
std::atomic<LogSink> gSink{nullptr};

const char *levelName(LogLevel level) noexcept
{
    switch (level)
    {
    case LogLevel::Debug:
        return "DEBUG";
    case LogLevel::Info:
        return "INFO";
    case LogLevel::Warn:
        return "WARN";
    case LogLevel::Error:
        return "ERROR";
    }
    return "?";
}

void stderrSink(LogLevel level, std::string_view message)
{
    std::fprintf(stderr, "[libpipe][%s] %.*s\n", levelName(level), static_cast<int>(message.size()), message.data());
    std::fflush(stderr);
}
} // namespace

void setLogSink(LogSink sink)
{
    gSink.store(sink, std::memory_order_release);
}

void setLogLevel(LogLevel level) noexcept
{
    gLevel.store(level, std::memory_order_relaxed);
}

LogLevel logLevel() noexcept
{
    return gLevel.load(std::memory_order_relaxed);
}

bool logEnabled(LogLevel level) noexcept
{
    return static_cast<int>(level) >= static_cast<int>(logLevel());
}

void log(LogLevel level, std::string_view message)
{
    if (!logEnabled(level))
    {
        return;
    }

    auto sink = gSink.load(std::memory_order_acquire);
    if (sink == nullptr)
    {
        stderrSink(level, message);
        return;
    }
    sink(level, message);
}
} // namespace net
