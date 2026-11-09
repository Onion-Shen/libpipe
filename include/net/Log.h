#ifndef LIBPIPE_NET_LOG_H
#define LIBPIPE_NET_LOG_H

#include <string_view>

namespace net
{
enum class LogLevel
{
    Debug = 0,
    Info,
    Warn,
    Error
};

using LogSink = void (*)(LogLevel level, std::string_view message);

/// Replaces the output sink. Passing nullptr restores the default stderr sink.
void setLogSink(LogSink sink);
void setLogLevel(LogLevel level) noexcept;
LogLevel logLevel() noexcept;
bool logEnabled(LogLevel level) noexcept;
void log(LogLevel level, std::string_view message);
} // namespace net

#endif
