#ifndef LIBPIPE_NET_IOCP_PROACTOR_H
#define LIBPIPE_NET_IOCP_PROACTOR_H

#include "net/Platform.h"

#ifdef _WIN32

#include <cstddef>
#include <memory>
#include <unordered_map>

namespace net
{
/**
 * Minimal low-level IOCP proactor.
 *
 * COM-style completion semantics: each post* call enqueues one overlapped
 * operation; wait() returns its completion. Buffers passed to postRead/
 * postWrite/postAccept must stay alive until the completion is returned.
 * The token is an opaque pointer handed back to the caller.
 *
 * This is the Windows async I/O backend used by AsyncTcpServer. POSIX uses
 * EventPoller (kqueue/epoll) instead.
 */
class IocpProactor
{
  public:
    enum class OpType
    {
        Accept = 0,
        Read,
        Write,
        Wake
    };

    struct Completion
    {
        OpType type = OpType::Wake;
        SocketHandle handle = kInvalidSocket;
        void *token = nullptr;
        std::size_t bytes = 0;
        int error = 0;
    };

    IocpProactor();
    ~IocpProactor();

    IocpProactor(const IocpProactor &) = delete;
    IocpProactor &operator=(const IocpProactor &) = delete;

    bool valid() const noexcept;
    bool associate(SocketHandle socket);

    bool postRead(SocketHandle socket, void *buffer, std::size_t length, void *token);
    bool postWrite(SocketHandle socket, const void *buffer, std::size_t length, void *token);
    bool postAccept(SocketHandle listenSocket, SocketHandle acceptSocket, void *buffer, std::size_t length,
                    void *token);

    /// Extracts local/remote addresses from an AcceptEx buffer.
    bool getAcceptAddresses(void *buffer, std::size_t length, sockaddr_storage &local,
                            sockaddr_storage &remote) const;

    /// >0: completion filled, 0: timeout, -1: fatal error.
    int wait(Completion &completion, int timeoutMs);

    void wake();
    void cancel(SocketHandle socket);

  private:
    struct Operation;

    bool ensureAcceptEx(SocketHandle listenSocket);

    HANDLE iocp_ = nullptr;
    LPFN_ACCEPTEX acceptEx_ = nullptr;
    std::unordered_map<OVERLAPPED *, std::unique_ptr<Operation>> pending_;
};
} // namespace net

#endif // _WIN32
#endif
