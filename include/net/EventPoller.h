#ifndef LIBPIPE_NET_EVENT_POLLER_H
#define LIBPIPE_NET_EVENT_POLLER_H

#include "net/Multiplexer.h"

#include <cstdint>
#include <vector>

namespace net
{
struct IoEvent
{
    SocketHandle handle = kInvalidSocket;
    uint32_t flags = EventNone;
};

/**
 * Socket-typed convenience facade over Multiplexer.
 *
 * The multiplexing layer itself is generic (see Multiplexer.h); this wrapper
 * keeps the historical socket-centric API for the TCP server and tests. New
 * code that also watches pipes, timers or other sources should use Multiplexer
 * directly.
 */
class EventPoller
{
  public:
    using Backend = Multiplexer::Backend;

    explicit EventPoller(PollerPreference preference = PollerPreference::Auto);
    ~EventPoller() = default;

    EventPoller(const EventPoller &) = delete;
    EventPoller &operator=(const EventPoller &) = delete;

    bool valid() const noexcept;
    Backend backend() const noexcept;
    const char *backendName() const noexcept;

    bool add(SocketHandle handle, uint32_t flags);
    bool modify(SocketHandle handle, uint32_t flags);
    bool remove(SocketHandle handle);

    /// Thread-safe interrupt for a concurrent wait().
    bool wake();

    /// Returns the number of ready events appended to `events`, or -1 on fatal error.
    int wait(std::vector<IoEvent> &events, int timeoutMs);

  private:
    static PollId idFor(SocketHandle handle) noexcept;

    Multiplexer multiplexer_;
};
} // namespace net

#endif
