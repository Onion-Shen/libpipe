#include "net/Platform.h"

#include <cerrno>
#include <mutex>
#include <system_error>

#ifdef _WIN32
#include <windows.h>
#else
#include <fcntl.h>
#endif

namespace net
{
#ifdef _WIN32
namespace
{
std::once_flag gStartupFlag;
bool gStartupOk = false;
}

bool startup()
{
    std::call_once(gStartupFlag, []() {
        WSADATA data{};
        gStartupOk = WSAStartup(MAKEWORD(2, 2), &data) == 0;
    });
    return gStartupOk;
}

void cleanup()
{
}

int lastError()
{
    return WSAGetLastError();
}

std::string errorString(int errorCode)
{
    return std::system_category().message(errorCode);
}

bool isWouldBlock(int errorCode)
{
    return errorCode == WSAEWOULDBLOCK;
}

bool isInterrupted(int errorCode)
{
    return errorCode == WSAEINTR;
}

bool isValid(SocketHandle handle) noexcept
{
    return handle != INVALID_SOCKET;
}

void closeSocket(SocketHandle handle) noexcept
{
    if (isValid(handle))
    {
        closesocket(handle);
    }
}

bool setNonBlocking(SocketHandle handle, bool nonBlocking)
{
    u_long mode = nonBlocking ? 1UL : 0UL;
    return ioctlsocket(handle, FIONBIO, &mode) == 0;
}

void shutdownWrite(SocketHandle handle) noexcept
{
    if (isValid(handle))
    {
        ::shutdown(handle, SD_SEND);
    }
}

bool suppressSigpipe(SocketHandle) noexcept
{
    return true;
}
#else
bool startup()
{
    return true;
}

void cleanup()
{
}

int lastError()
{
    return errno;
}

std::string errorString(int errorCode)
{
    return std::system_category().message(errorCode);
}

bool isWouldBlock(int errorCode)
{
    return errorCode == EAGAIN || errorCode == EWOULDBLOCK;
}

bool isInterrupted(int errorCode)
{
    return errorCode == EINTR;
}

bool isValid(SocketHandle handle) noexcept
{
    return handle >= 0;
}

void closeSocket(SocketHandle handle) noexcept
{
    if (isValid(handle))
    {
        ::close(handle);
    }
}

bool setNonBlocking(SocketHandle handle, bool nonBlocking)
{
    auto flags = ::fcntl(handle, F_GETFL, 0);
    if (flags == -1)
    {
        return false;
    }

    flags = nonBlocking ? (flags | O_NONBLOCK) : (flags & ~O_NONBLOCK);
    return ::fcntl(handle, F_SETFL, flags) == 0;
}

void shutdownWrite(SocketHandle handle) noexcept
{
    if (isValid(handle))
    {
        ::shutdown(handle, SHUT_WR);
    }
}

bool suppressSigpipe(SocketHandle handle) noexcept
{
#ifdef SO_NOSIGPIPE
    int yes = 1;
    return ::setsockopt(handle, SOL_SOCKET, SO_NOSIGPIPE, &yes, sizeof(yes)) == 0;
#else
    (void)handle;
    return true;
#endif
}
#endif
} // namespace net
