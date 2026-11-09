#include "net/EventPoller.h"

#include "net/Log.h"

#include <cerrno>
#include <string>

#if defined(__linux__)
#define LIBPIPE_POLLER_EPOLL 1
#include <sys/epoll.h>
#include <unistd.h>
#elif defined(__APPLE__) || defined(__FreeBSD__) || defined(__NetBSD__) || defined(__OpenBSD__)
#define LIBPIPE_POLLER_KQUEUE 1
#include <sys/event.h>
#include <sys/time.h>
#include <unistd.h>
#elif !defined(_WIN32)
#define LIBPIPE_POLLER_POLL 1
#include <poll.h>
#endif

#ifndef _WIN32
#include <sys/select.h>
#endif

namespace net
{
namespace
{
#ifdef LIBPIPE_POLLER_KQUEUE
uint32_t filterToFlag(int16_t filter)
{
    if (filter == EVFILT_READ)
    {
        return EventRead;
    }
    if (filter == EVFILT_WRITE)
    {
        return EventWrite;
    }
    return EventNone;
}
#endif

#ifdef LIBPIPE_POLLER_POLL
uint32_t pollEventsToFlags(short revents)
{
    uint32_t flags = EventNone;
    if (revents & POLLIN)
    {
        flags |= EventRead;
    }
    if (revents & POLLOUT)
    {
        flags |= EventWrite;
    }
    if (revents & POLLERR)
    {
        flags |= EventError;
    }
    if (revents & (POLLHUP | POLLNVAL))
    {
        flags |= EventHangUp | EventRead;
    }
    return flags;
}
#endif

std::string describeHandle(SocketHandle handle)
{
    return std::to_string(static_cast<unsigned long long>(handle));
}
} // namespace

EventPoller::EventPoller(PollerPreference preference)
{
    net::startup();

    if (preference == PollerPreference::Select)
    {
        backend_ = Backend::Select;
        net::log(LogLevel::Info, "event poller backend: select (requested)");
        return;
    }

#if defined(LIBPIPE_POLLER_EPOLL)
    backendFd_ = ::epoll_create1(EPOLL_CLOEXEC);
    if (backendFd_ >= 0)
    {
        backend_ = Backend::Epoll;
    }
    else
    {
        net::log(LogLevel::Warn, "epoll_create1 failed: " + net::errorString(net::lastError()) +
                                     "; falling back to select");
        backend_ = Backend::Select;
    }
#elif defined(LIBPIPE_POLLER_KQUEUE)
    backendFd_ = ::kqueue();
    if (backendFd_ >= 0)
    {
        backend_ = Backend::Kqueue;
    }
    else
    {
        net::log(LogLevel::Warn,
                 "kqueue failed: " + net::errorString(net::lastError()) + "; falling back to select");
        backend_ = Backend::Select;
    }
#elif defined(LIBPIPE_POLLER_POLL)
    backend_ = Backend::Poll;
#else
    // Windows: Winsock select is the portable readiness fallback.
    backend_ = Backend::Select;
#endif

    net::log(LogLevel::Info, std::string("event poller backend: ") + backendName());
}

EventPoller::~EventPoller()
{
#if defined(LIBPIPE_POLLER_EPOLL) || defined(LIBPIPE_POLLER_KQUEUE)
    if (backendFd_ >= 0)
    {
        ::close(backendFd_);
        backendFd_ = -1;
    }
#endif
}

bool EventPoller::valid() const noexcept
{
    return backend_ != Backend::None;
}

EventPoller::Backend EventPoller::backend() const noexcept
{
    return backend_;
}

const char *EventPoller::backendName() const noexcept
{
    switch (backend_)
    {
    case Backend::Kqueue:
        return "kqueue";
    case Backend::Epoll:
        return "epoll";
    case Backend::Poll:
        return "poll";
    case Backend::Select:
        return "select";
    default:
        return "none";
    }
}

bool EventPoller::apply(SocketHandle handle, uint32_t oldFlags, uint32_t newFlags)
{
    if (backend_ == Backend::Select)
    {
        // select() rebuilds its fd_sets from interests_ on every wait().
        (void)handle;
        (void)oldFlags;
        (void)newFlags;
        return true;
    }

#if defined(LIBPIPE_POLLER_EPOLL)
    epoll_event event{};
    event.events = EPOLLERR | EPOLLHUP | EPOLLRDHUP;
    if (newFlags & EventRead)
    {
        event.events |= EPOLLIN;
    }
    if (newFlags & EventWrite)
    {
        event.events |= EPOLLOUT;
    }
    event.data.fd = handle;

    auto operation = (oldFlags == EventNone) ? EPOLL_CTL_ADD : EPOLL_CTL_MOD;
    return ::epoll_ctl(backendFd_, operation, handle, &event) == 0;
#elif defined(LIBPIPE_POLLER_KQUEUE)
    auto updateFilter = [this, handle](int16_t filter, bool was, bool now) {
        if (was == now)
        {
            return true;
        }

        struct kevent event;
        EV_SET(&event, handle, filter, now ? (EV_ADD | EV_ENABLE) : EV_DELETE, 0, 0, nullptr);
        if (::kevent(backendFd_, &event, 1, nullptr, 0, nullptr) == -1)
        {
            return !now && errno == ENOENT;
        }
        return true;
    };

    auto okRead = updateFilter(EVFILT_READ, (oldFlags & EventRead) != 0, (newFlags & EventRead) != 0);
    auto okWrite = updateFilter(EVFILT_WRITE, (oldFlags & EventWrite) != 0, (newFlags & EventWrite) != 0);
    return okRead && okWrite;
#else
    (void)handle;
    (void)oldFlags;
    (void)newFlags;
    return true;
#endif
}

bool EventPoller::add(SocketHandle handle, uint32_t flags)
{
    if (!net::isValid(handle) || flags == EventNone)
    {
        return false;
    }

    if (backend_ == Backend::Select &&
        static_cast<unsigned long long>(handle) >= static_cast<unsigned long long>(FD_SETSIZE))
    {
        net::log(LogLevel::Warn, "select backend cannot monitor handle " + describeHandle(handle) +
                                     ": exceeds FD_SETSIZE");
        return false;
    }

    auto iter = interests_.find(handle);
    if (iter != interests_.end())
    {
        return modify(handle, flags);
    }

    if (!apply(handle, EventNone, flags))
    {
        return false;
    }
    interests_[handle] = flags;
    return true;
}

bool EventPoller::modify(SocketHandle handle, uint32_t flags)
{
    if (!net::isValid(handle))
    {
        return false;
    }

    auto iter = interests_.find(handle);
    if (iter == interests_.end())
    {
        return add(handle, flags);
    }

    if (flags == EventNone)
    {
        return remove(handle);
    }

    if (!apply(handle, iter->second, flags))
    {
        return false;
    }
    iter->second = flags;
    return true;
}

bool EventPoller::remove(SocketHandle handle)
{
    auto iter = interests_.find(handle);
    if (iter == interests_.end())
    {
        return true;
    }

    auto flags = iter->second;
    interests_.erase(iter);

#if defined(LIBPIPE_POLLER_EPOLL)
    ::epoll_ctl(backendFd_, EPOLL_CTL_DEL, handle, nullptr);
#elif defined(LIBPIPE_POLLER_KQUEUE)
    apply(handle, flags, EventNone);
#else
    (void)flags;
#endif
    return true;
}

int EventPoller::wait(std::vector<IoEvent> &events, int timeoutMs)
{
    events.clear();

    if (backend_ == Backend::Select)
    {
        return waitSelect(events, timeoutMs);
    }

#if defined(LIBPIPE_POLLER_EPOLL)
    constexpr int kMaxEvents = 128;
    epoll_event ready[kMaxEvents];

    auto count = ::epoll_wait(backendFd_, ready, kMaxEvents, timeoutMs);
    if (count < 0)
    {
        auto errorCode = net::lastError();
        if (net::isInterrupted(errorCode))
        {
            return 0;
        }
        net::log(LogLevel::Error, "epoll_wait failed: " + net::errorString(errorCode));
        return -1;
    }

    events.reserve(static_cast<size_t>(count));
    for (int i = 0; i < count; ++i)
    {
        IoEvent ioEvent;
        ioEvent.handle = ready[i].data.fd;
        auto mask = ready[i].events;
        if (mask & EPOLLIN)
        {
            ioEvent.flags |= EventRead;
        }
        if (mask & EPOLLOUT)
        {
            ioEvent.flags |= EventWrite;
        }
        if (mask & EPOLLERR)
        {
            ioEvent.flags |= EventError;
        }
        if (mask & (EPOLLHUP | EPOLLRDHUP))
        {
            ioEvent.flags |= EventHangUp;
        }
        events.push_back(ioEvent);
    }
    return count;
#elif defined(LIBPIPE_POLLER_KQUEUE)
    struct timespec timeout{};
    struct timespec *timeoutPtr = nullptr;
    if (timeoutMs >= 0)
    {
        timeout.tv_sec = timeoutMs / 1000;
        timeout.tv_nsec = static_cast<long>(timeoutMs % 1000) * 1000000L;
        timeoutPtr = &timeout;
    }

    constexpr int kMaxEvents = 128;
    struct kevent ready[kMaxEvents];
    auto count = ::kevent(backendFd_, nullptr, 0, ready, kMaxEvents, timeoutPtr);
    if (count < 0)
    {
        auto errorCode = net::lastError();
        if (net::isInterrupted(errorCode))
        {
            return 0;
        }
        net::log(LogLevel::Error, "kevent failed: " + net::errorString(errorCode));
        return -1;
    }

    events.reserve(static_cast<size_t>(count));
    for (int i = 0; i < count; ++i)
    {
        IoEvent ioEvent;
        ioEvent.handle = static_cast<SocketHandle>(ready[i].ident);
        ioEvent.flags = filterToFlag(ready[i].filter);

        if (ready[i].flags & EV_EOF)
        {
            ioEvent.flags |= EventHangUp | EventRead;
        }
        if (ready[i].flags & EV_ERROR)
        {
            ioEvent.flags |= EventError;
        }
        events.push_back(ioEvent);
    }
    return count;
#elif defined(LIBPIPE_POLLER_POLL)
    std::vector<pollfd> pollFds;
    pollFds.reserve(interests_.size());
    std::vector<SocketHandle> handles;
    handles.reserve(interests_.size());

    for (const auto &[handle, flags] : interests_)
    {
        pollfd entry{};
        entry.fd = handle;
        entry.events = 0;
        if (flags & EventRead)
        {
            entry.events |= POLLIN;
        }
        if (flags & EventWrite)
        {
            entry.events |= POLLOUT;
        }
        pollFds.push_back(entry);
        handles.push_back(handle);
    }

    auto count = ::poll(pollFds.data(), static_cast<nfds_t>(pollFds.size()), timeoutMs);
    if (count < 0)
    {
        auto errorCode = net::lastError();
        if (net::isInterrupted(errorCode))
        {
            return 0;
        }
        net::log(LogLevel::Error, "poll failed: " + net::errorString(errorCode));
        return -1;
    }

    events.reserve(static_cast<size_t>(count));
    for (size_t i = 0; i < pollFds.size(); ++i)
    {
        if (pollFds[i].revents == 0)
        {
            continue;
        }
        IoEvent ioEvent;
        ioEvent.handle = handles[i];
        ioEvent.flags = pollEventsToFlags(pollFds[i].revents);
        events.push_back(ioEvent);
    }
    return count;
#else
    return waitSelect(events, timeoutMs);
#endif
}

int EventPoller::waitSelect(std::vector<IoEvent> &events, int timeoutMs)
{
    fd_set readFds;
    fd_set writeFds;
    fd_set exceptFds;
    FD_ZERO(&readFds);
    FD_ZERO(&writeFds);
    FD_ZERO(&exceptFds);

    SocketHandle maxHandle = kInvalidSocket;
    for (const auto &[handle, flags] : interests_)
    {
        if (flags & EventRead)
        {
            FD_SET(handle, &readFds);
        }
        if (flags & EventWrite)
        {
            FD_SET(handle, &writeFds);
        }
        FD_SET(handle, &exceptFds);
#ifndef _WIN32
        if (handle > maxHandle)
        {
            maxHandle = handle;
        }
#endif
    }

    timeval timeout{};
    timeval *timeoutPtr = nullptr;
    if (timeoutMs >= 0)
    {
        timeout.tv_sec = timeoutMs / 1000;
        timeout.tv_usec = static_cast<decltype(timeout.tv_usec)>(timeoutMs % 1000) * 1000;
        timeoutPtr = &timeout;
    }

#ifdef _WIN32
    auto count = ::select(0, &readFds, &writeFds, &exceptFds, timeoutPtr);
#else
    auto count = ::select(maxHandle + 1, &readFds, &writeFds, &exceptFds, timeoutPtr);
#endif
    if (count < 0)
    {
        auto errorCode = net::lastError();
        if (net::isInterrupted(errorCode))
        {
            return 0;
        }
        net::log(LogLevel::Error, "select failed: " + net::errorString(errorCode));
        return -1;
    }
    if (count == 0)
    {
        return 0;
    }

    events.reserve(static_cast<size_t>(count));
    for (const auto &[handle, flags] : interests_)
    {
        (void)flags;
        IoEvent ioEvent;
        ioEvent.handle = handle;
        if (FD_ISSET(handle, &readFds))
        {
            ioEvent.flags |= EventRead;
        }
        if (FD_ISSET(handle, &writeFds))
        {
            ioEvent.flags |= EventWrite;
        }
        if (FD_ISSET(handle, &exceptFds))
        {
            ioEvent.flags |= EventError;
        }
        if (ioEvent.flags != EventNone)
        {
            events.push_back(ioEvent);
        }
    }
    return static_cast<int>(events.size());
}
} // namespace net
