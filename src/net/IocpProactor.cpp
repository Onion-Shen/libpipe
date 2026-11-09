#include "net/IocpProactor.h"

#ifdef _WIN32

#include <mswsock.h>

#include <algorithm>
#include <cstring>
#include <limits>

namespace net
{
namespace
{
constexpr DWORD kAcceptAddressLength = sizeof(sockaddr_storage) + 16;
constexpr ULONG_PTR kWakeCompletionKey = 0x57534B57; // 'WSKW'
} // namespace

struct IocpProactor::Operation
{
    OVERLAPPED overlapped{};
    OpType type = OpType::Wake;
    SocketHandle socket = kInvalidSocket;
    void *token = nullptr;
};

IocpProactor::IocpProactor()
{
    net::startup();
    iocp_ = ::CreateIoCompletionPort(INVALID_HANDLE_VALUE, nullptr, 0, 0);
}

IocpProactor::~IocpProactor()
{
    if (iocp_)
    {
        ::CloseHandle(iocp_);
        iocp_ = nullptr;
    }
}

bool IocpProactor::valid() const noexcept
{
    return iocp_ != nullptr;
}

bool IocpProactor::associate(SocketHandle socket)
{
    if (!valid() || !net::isValid(socket))
    {
        return false;
    }
    auto result = ::CreateIoCompletionPort(reinterpret_cast<HANDLE>(socket), iocp_, 0, 0);
    return result != nullptr;
}

bool IocpProactor::ensureAcceptEx(SocketHandle listenSocket)
{
    if (acceptEx_)
    {
        return true;
    }

    GUID guid = WSAID_ACCEPTEX;
    DWORD bytes = 0;
    auto result = ::WSAIoctl(listenSocket, SIO_GET_EXTENSION_FUNCTION_POINTER, &guid, sizeof(guid), &acceptEx_,
                             sizeof(acceptEx_), &bytes, nullptr, nullptr);
    return result == 0 && acceptEx_ != nullptr;
}

bool IocpProactor::postRead(SocketHandle socket, void *buffer, std::size_t length, void *token)
{
    if (!valid() || !net::isValid(socket) || (!buffer && length > 0))
    {
        return false;
    }

    auto operation = std::make_unique<Operation>();
    operation->type = OpType::Read;
    operation->socket = socket;
    operation->token = token;

    WSABUF wsabuf;
    wsabuf.buf = static_cast<char *>(buffer);
    wsabuf.len = static_cast<ULONG>(std::min<std::size_t>(length, std::numeric_limits<ULONG>::max()));

    DWORD flags = 0;
    DWORD received = 0;
    auto result = ::WSARecv(socket, &wsabuf, 1, &received, &flags, &operation->overlapped, nullptr);
    if (result == SOCKET_ERROR)
    {
        auto errorCode = ::WSAGetLastError();
        if (errorCode != WSA_IO_PENDING && errorCode != ERROR_IO_PENDING)
        {
            return false;
        }
    }

    pending_[&operation->overlapped] = std::move(operation);
    return true;
}

bool IocpProactor::postWrite(SocketHandle socket, const void *buffer, std::size_t length, void *token)
{
    if (!valid() || !net::isValid(socket) || (!buffer && length > 0))
    {
        return false;
    }

    auto operation = std::make_unique<Operation>();
    operation->type = OpType::Write;
    operation->socket = socket;
    operation->token = token;

    WSABUF wsabuf;
    wsabuf.buf = const_cast<char *>(static_cast<const char *>(buffer));
    wsabuf.len = static_cast<ULONG>(std::min<std::size_t>(length, std::numeric_limits<ULONG>::max()));

    DWORD sent = 0;
    auto result = ::WSASend(socket, &wsabuf, 1, &sent, 0, &operation->overlapped, nullptr);
    if (result == SOCKET_ERROR)
    {
        auto errorCode = ::WSAGetLastError();
        if (errorCode != WSA_IO_PENDING && errorCode != ERROR_IO_PENDING)
        {
            return false;
        }
    }

    pending_[&operation->overlapped] = std::move(operation);
    return true;
}

bool IocpProactor::postAccept(SocketHandle listenSocket, SocketHandle acceptSocket, void *buffer, std::size_t length,
                              void *token)
{
    if (!valid() || !net::isValid(listenSocket) || !net::isValid(acceptSocket) || !buffer ||
        length < 2 * kAcceptAddressLength || !ensureAcceptEx(listenSocket))
    {
        return false;
    }

    auto operation = std::make_unique<Operation>();
    operation->type = OpType::Accept;
    operation->socket = listenSocket;
    operation->token = token;

    DWORD received = 0;
    auto ok = acceptEx_(listenSocket, acceptSocket, buffer, 0, kAcceptAddressLength, kAcceptAddressLength, &received,
                        &operation->overlapped);
    if (!ok)
    {
        auto errorCode = ::WSAGetLastError();
        if (errorCode != ERROR_IO_PENDING)
        {
            return false;
        }
    }

    pending_[&operation->overlapped] = std::move(operation);
    return true;
}

bool IocpProactor::getAcceptAddresses(void *buffer, std::size_t length, sockaddr_storage &local,
                                      sockaddr_storage &remote) const
{
    if (!buffer || length < 2 * kAcceptAddressLength)
    {
        return false;
    }

    sockaddr *localAddress = nullptr;
    sockaddr *remoteAddress = nullptr;
    int localLength = 0;
    int remoteLength = 0;

    ::GetAcceptExSockaddrs(buffer, 0, kAcceptAddressLength, kAcceptAddressLength, &localAddress, &localLength,
                           &remoteAddress, &remoteLength);

    if (!localAddress || !remoteAddress || localLength <= 0 || remoteLength <= 0 ||
        static_cast<std::size_t>(localLength) > sizeof(sockaddr_storage) ||
        static_cast<std::size_t>(remoteLength) > sizeof(sockaddr_storage))
    {
        return false;
    }

    std::memset(&local, 0, sizeof(local));
    std::memset(&remote, 0, sizeof(remote));
    std::memcpy(&local, localAddress, static_cast<std::size_t>(localLength));
    std::memcpy(&remote, remoteAddress, static_cast<std::size_t>(remoteLength));
    return true;
}

int IocpProactor::wait(Completion &completion, int timeoutMs)
{
    completion = Completion{};

    DWORD bytes = 0;
    ULONG_PTR completionKey = 0;
    OVERLAPPED *overlapped = nullptr;

    auto ok = ::GetQueuedCompletionStatus(iocp_, &bytes, &completionKey, &overlapped,
                                          timeoutMs < 0 ? INFINITE : static_cast<DWORD>(timeoutMs));

    if (!overlapped)
    {
        if (ok && completionKey == kWakeCompletionKey)
        {
            completion.type = OpType::Wake;
            return 1;
        }
        auto errorCode = ::GetLastError();
        if (!ok && errorCode == WAIT_TIMEOUT)
        {
            return 0;
        }
        return -1;
    }

    auto errorCode = ok ? 0 : static_cast<int>(::GetLastError());

    auto iter = pending_.find(overlapped);
    if (iter == pending_.end())
    {
        return 1;
    }

    auto operation = std::move(iter->second);
    pending_.erase(iter);

    completion.type = operation->type;
    completion.handle = operation->socket;
    completion.token = operation->token;
    completion.bytes = bytes;
    completion.error = errorCode;
    return 1;
}

void IocpProactor::wake()
{
    if (iocp_)
    {
        ::PostQueuedCompletionStatus(iocp_, 0, kWakeCompletionKey, nullptr);
    }
}

void IocpProactor::cancel(SocketHandle socket)
{
    if (net::isValid(socket))
    {
        ::CancelIoEx(reinterpret_cast<HANDLE>(socket), nullptr);
    }
}
} // namespace net

#endif // _WIN32
