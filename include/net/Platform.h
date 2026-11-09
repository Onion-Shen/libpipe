#ifndef LIBPIPE_NET_PLATFORM_H
#define LIBPIPE_NET_PLATFORM_H

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <winsock2.h>
#include <ws2tcpip.h>
#else
#include <arpa/inet.h>
#include <netdb.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <sys/types.h>
#include <unistd.h>
#endif

#include <cstddef>
#include <cstdint>
#include <string>

namespace net
{
#ifdef _WIN32
using SocketHandle = SOCKET;
using SockLen = int;
using IoSize = int;
inline constexpr SocketHandle kInvalidSocket = INVALID_SOCKET;
#else
using SocketHandle = int;
using SockLen = socklen_t;
using IoSize = ssize_t;
inline constexpr SocketHandle kInvalidSocket = -1;
#endif

/// Idempotent process-wide socket subsystem initialization (WSAStartup on Windows).
bool startup();
void cleanup();

int lastError();
std::string errorString(int errorCode);

bool isWouldBlock(int errorCode);
bool isInterrupted(int errorCode);

bool isValid(SocketHandle handle) noexcept;
void closeSocket(SocketHandle handle) noexcept;
bool setNonBlocking(SocketHandle handle, bool nonBlocking = true);
void shutdownWrite(SocketHandle handle) noexcept;

/// Prevent SIGPIPE on platforms that require a socket option (macOS/BSD).
bool suppressSigpipe(SocketHandle handle) noexcept;

#ifdef __APPLE__
inline constexpr int kSendFlags = 0;
#elif defined(MSG_NOSIGNAL)
inline constexpr int kSendFlags = MSG_NOSIGNAL;
#else
inline constexpr int kSendFlags = 0;
#endif

inline bool isReadableError(int errorCode)
{
    return isWouldBlock(errorCode) || isInterrupted(errorCode);
}
} // namespace net

#endif
