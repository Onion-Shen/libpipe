#include "net/EventPoller.h"

namespace net
{
EventPoller::EventPoller(PollerPreference preference) : multiplexer_(preference)
{
}

bool EventPoller::valid() const noexcept
{
    return multiplexer_.valid();
}

EventPoller::Backend EventPoller::backend() const noexcept
{
    return multiplexer_.backend();
}

const char *EventPoller::backendName() const noexcept
{
    return multiplexer_.backendName();
}

PollId EventPoller::idFor(SocketHandle handle) noexcept
{
    return static_cast<PollId>(handle);
}

bool EventPoller::add(SocketHandle handle, uint32_t flags)
{
    if (!isValid(handle))
    {
        return false;
    }
    return multiplexer_.add(idFor(handle), static_cast<PollHandle>(handle), flags);
}

bool EventPoller::modify(SocketHandle handle, uint32_t flags)
{
    if (!isValid(handle))
    {
        return false;
    }

    if (multiplexer_.modify(idFor(handle), flags))
    {
        return true;
    }

    if (flags == EventNone)
    {
        return true;
    }

    return multiplexer_.add(idFor(handle), static_cast<PollHandle>(handle), flags);
}

bool EventPoller::remove(SocketHandle handle)
{
    if (!isValid(handle))
    {
        return true;
    }
    return multiplexer_.remove(idFor(handle));
}

bool EventPoller::wake()
{
    return multiplexer_.wake();
}

int EventPoller::wait(std::vector<IoEvent> &events, int timeoutMs)
{
    std::vector<PollEvent> pollEvents;
    auto result = multiplexer_.wait(pollEvents, timeoutMs);
    if (result < 0)
    {
        events.clear();
        return result;
    }

    events.clear();
    events.reserve(pollEvents.size());
    for (const auto &pollEvent : pollEvents)
    {
        if (pollEvent.timer || pollEvent.fileWatch)
        {
            continue;
        }
        IoEvent event;
        event.handle = static_cast<SocketHandle>(pollEvent.handle);
        event.flags = pollEvent.flags;
        events.push_back(event);
    }
    return static_cast<int>(events.size());
}
} // namespace net
