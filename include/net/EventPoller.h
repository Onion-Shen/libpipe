#ifndef LIBPIPE_NET_EVENT_POLLER_H
#define LIBPIPE_NET_EVENT_POLLER_H

#include "net/Platform.h"

#include <cstdint>
#include <unordered_map>
#include <vector>

namespace net
{
enum EventFlag : uint32_t
{
    EventNone = 0,
    EventRead = 1u << 0,
    EventWrite = 1u << 1,
    EventError = 1u << 2,
    EventHangUp = 1u << 3,
};

struct IoEvent
{
    SocketHandle handle = kInvalidSocket;
    uint32_t flags = EventNone;
};

/// Allows tests and embedders to request the portable fallback explicitly.
enum class PollerPreference
{
    Auto = 0,
    Select
};

/**
 * Level-triggered readiness poller for the async I/O layer.
 *
 * This is a generic readiness abstraction over OS handles; the networking
 * stack is its only user today. Backends: kqueue (macOS/BSD), epoll (Linux),
 * poll(2) (other POSIX), and select(2) as the portable fallback. select is
 * also used on Windows because it works with Winsock sockets everywhere.
 */
class EventPoller
{
  public:
    enum class Backend
    {
        None = 0,
        Kqueue,
        Epoll,
        Poll,
        Select
    };

    explicit EventPoller(PollerPreference preference = PollerPreference::Auto);
    ~EventPoller();

    EventPoller(const EventPoller &) = delete;
    EventPoller &operator=(const EventPoller &) = delete;

    bool valid() const noexcept;
    Backend backend() const noexcept;
    const char *backendName() const noexcept;

    bool add(SocketHandle handle, uint32_t flags);
    bool modify(SocketHandle handle, uint32_t flags);
    bool remove(SocketHandle handle);

    /// Returns the number of ready events appended to `events`, or -1 on fatal error.
    int wait(std::vector<IoEvent> &events, int timeoutMs);

  private:
    bool apply(SocketHandle handle, uint32_t oldFlags, uint32_t newFlags);
    int waitSelect(std::vector<IoEvent> &events, int timeoutMs);

    Backend backend_ = Backend::None;
    int backendFd_ = -1;
    std::unordered_map<SocketHandle, uint32_t> interests_;
};
} // namespace net

#endif
