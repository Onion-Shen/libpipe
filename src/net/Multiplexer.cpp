#include "net/Multiplexer.h"

#include "net/Log.h"

#include <algorithm>
#include <atomic>
#include <cerrno>
#include <climits>
#include <memory>
#include <string>
#include <thread>

#ifdef _WIN32
#include <windows.h>

#include <cwctype>
#endif

#if defined(__linux__)
#define LIBPIPE_MUX_EPOLL 1
#include <fcntl.h>
#include <sys/epoll.h>
#include <sys/inotify.h>
#include <unistd.h>
#elif defined(__APPLE__) || defined(__FreeBSD__) || defined(__NetBSD__) || defined(__OpenBSD__)
#define LIBPIPE_MUX_KQUEUE 1
#include <fcntl.h>
#include <sys/event.h>
#include <sys/time.h>
#include <unistd.h>
#elif !defined(_WIN32)
#define LIBPIPE_MUX_POLL 1
#include <poll.h>
#endif

#ifndef _WIN32
#include <sys/select.h>
#endif

namespace net
{
struct Multiplexer::PathWatch
{
    std::string path;
    uint32_t flags = FileEventAll;
#if defined(_WIN32)
    HANDLE directory = INVALID_HANDLE_VALUE;
    HANDLE stopEvent = nullptr;
    HANDLE ioEvent = nullptr;
    std::wstring filterName;
    std::thread thread;
    std::atomic<bool> stop{false};
#elif defined(__linux__)
    int wd = -1;
#else
    int fd = -1;
#endif
};

namespace
{
#ifdef _WIN32
bool openWakePair(PollHandle &readHandle, PollHandle &writeHandle)
{
    SOCKET reader = ::socket(AF_INET, SOCK_DGRAM, 0);
    SOCKET writer = ::socket(AF_INET, SOCK_DGRAM, 0);

    auto fail = [&]() {
        if (reader != INVALID_SOCKET)
        {
            ::closesocket(reader);
        }
        if (writer != INVALID_SOCKET)
        {
            ::closesocket(writer);
        }
        return false;
    };

    if (reader == INVALID_SOCKET || writer == INVALID_SOCKET)
    {
        return fail();
    }

    sockaddr_in address{};
    address.sin_family = AF_INET;
    address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    address.sin_port = 0;
    if (::bind(reader, reinterpret_cast<sockaddr *>(&address), sizeof(address)) != 0)
    {
        return fail();
    }

    sockaddr_in bound{};
    int boundLength = static_cast<int>(sizeof(bound));
    if (::getsockname(reader, reinterpret_cast<sockaddr *>(&bound), &boundLength) != 0)
    {
        return fail();
    }

    if (::connect(writer, reinterpret_cast<sockaddr *>(&bound), sizeof(bound)) != 0)
    {
        return fail();
    }

    u_long mode = 1;
    ::ioctlsocket(reader, FIONBIO, &mode);
    ::ioctlsocket(writer, FIONBIO, &mode);

    readHandle = static_cast<PollHandle>(reader);
    writeHandle = static_cast<PollHandle>(writer);
    return true;
}

void closeWakeFd(PollHandle handle)
{
    if (handle != kInvalidPollHandle)
    {
        ::closesocket(static_cast<SOCKET>(handle));
    }
}

void drainWakeBytes(PollHandle readHandle)
{
    char buffer[64];
    auto socket = static_cast<SOCKET>(readHandle);
    while (::recv(socket, buffer, static_cast<int>(sizeof(buffer)), 0) > 0)
    {
    }
}

void notifyWakeByte(PollHandle writeHandle)
{
    const char byte = 1;
    auto socket = static_cast<SOCKET>(writeHandle);
    (void)::send(socket, &byte, 1, 0);
}
#else
bool openWakePair(PollHandle &readHandle, PollHandle &writeHandle)
{
    int descriptors[2] = {-1, -1};
    if (::pipe(descriptors) != 0)
    {
        return false;
    }

    // Non-blocking so wake() never stalls and drain cannot wedge the loop.
    net::setNonBlocking(descriptors[0], true);
    net::setNonBlocking(descriptors[1], true);

    readHandle = static_cast<PollHandle>(descriptors[0]);
    writeHandle = static_cast<PollHandle>(descriptors[1]);
    return true;
}

void closeWakeFd(PollHandle handle)
{
    if (handle != kInvalidPollHandle)
    {
        ::close(static_cast<int>(handle));
    }
}

void drainWakeBytes(PollHandle readHandle)
{
    char buffer[64];
    auto descriptor = static_cast<int>(readHandle);
    while (::read(descriptor, buffer, sizeof(buffer)) > 0)
    {
    }
}

void notifyWakeByte(PollHandle writeHandle)
{
    const char byte = 1;
    auto descriptor = static_cast<int>(writeHandle);
    (void)::write(descriptor, &byte, 1);
}
#endif

#ifdef LIBPIPE_MUX_KQUEUE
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

uint32_t vnodeFlagsToFileFlags(uint32_t fflags)
{
    uint32_t flags = FileEventNone;
    if (fflags & (NOTE_WRITE | NOTE_EXTEND))
    {
        flags |= FileEventModify;
    }
    if (fflags & NOTE_DELETE)
    {
        flags |= FileEventDelete;
    }
    if (fflags & NOTE_RENAME)
    {
        flags |= FileEventRename;
    }
    if (fflags & NOTE_ATTRIB)
    {
        flags |= FileEventAttrib;
    }
#ifdef NOTE_LINK
    if (fflags & NOTE_LINK)
    {
        flags |= FileEventAttrib;
    }
#endif
#ifdef NOTE_REVOKE
    if (fflags & NOTE_REVOKE)
    {
        flags |= FileEventDelete;
    }
#endif
    return flags;
}
#endif

#ifdef _WIN32
std::wstring utf8ToWide(const std::string &text)
{
    if (text.empty())
    {
        return {};
    }

    auto length = ::MultiByteToWideChar(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), nullptr, 0);
    if (length <= 0)
    {
        return {};
    }

    std::wstring wide(static_cast<std::size_t>(length), L'\0');
    if (::MultiByteToWideChar(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), wide.data(), length) <= 0)
    {
        return {};
    }
    return wide;
}

std::string wideToUtf8(const std::wstring &text)
{
    if (text.empty())
    {
        return {};
    }

    auto length = ::WideCharToMultiByte(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), nullptr, 0, nullptr,
                                        nullptr);
    if (length <= 0)
    {
        return {};
    }

    std::string utf8(static_cast<std::size_t>(length), '\0');
    if (::WideCharToMultiByte(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), utf8.data(), length, nullptr,
                              nullptr) <= 0)
    {
        return {};
    }
    return utf8;
}

uint32_t notifyActionToFileFlags(DWORD action)
{
    switch (action)
    {
    case FILE_ACTION_ADDED:
        return FileEventCreate;
    case FILE_ACTION_REMOVED:
        return FileEventDelete;
    case FILE_ACTION_MODIFIED:
        return FileEventModify;
    case FILE_ACTION_RENAMED_OLD_NAME:
    case FILE_ACTION_RENAMED_NEW_NAME:
        return FileEventRename;
    default:
        return FileEventNone;
    }
}
#endif

#ifdef LIBPIPE_MUX_POLL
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

std::string describeId(PollId id)
{
    return std::to_string(static_cast<unsigned long long>(id));
}
} // namespace

Multiplexer::Multiplexer(PollerPreference preference)
{
    net::startup();

    if (preference != PollerPreference::Select)
    {
#if defined(LIBPIPE_MUX_EPOLL)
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
#elif defined(LIBPIPE_MUX_KQUEUE)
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
#elif defined(LIBPIPE_MUX_POLL)
        backend_ = Backend::Poll;
#else
        backend_ = Backend::Select;
#endif
    }
    else
    {
        backend_ = Backend::Select;
    }

    if (!registerWakeChannel())
    {
        net::log(LogLevel::Warn, "wake channel unavailable; wake() will be a no-op");
    }

    net::log(LogLevel::Info, std::string("multiplexer backend: ") + backendName() +
                                 (wakeWrite_ == kInvalidPollHandle ? " (no wake channel)" : " (wake enabled)"));
}

Multiplexer::~Multiplexer()
{
    removeAllPathWatches();
    closeInotify();
    closeWakeChannel();
#if defined(LIBPIPE_MUX_EPOLL) || defined(LIBPIPE_MUX_KQUEUE)
    if (backendFd_ >= 0)
    {
        ::close(backendFd_);
        backendFd_ = -1;
    }
#endif
}

bool Multiplexer::valid() const noexcept
{
    return backend_ != Backend::None;
}

Multiplexer::Backend Multiplexer::backend() const noexcept
{
    return backend_;
}

const char *Multiplexer::backendName() const noexcept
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

bool Multiplexer::initWakeChannel()
{
    return openWakePair(wakeRead_, wakeWrite_);
}

void Multiplexer::closeWakeChannel()
{
    closeWakeFd(wakeRead_);
    closeWakeFd(wakeWrite_);
    wakeRead_ = kInvalidPollHandle;
    wakeWrite_ = kInvalidPollHandle;
}

bool Multiplexer::registerWakeChannel()
{
    if (!initWakeChannel())
    {
        return false;
    }

    if (!apply(kWakePollId, wakeRead_, EventNone, EventRead))
    {
        closeWakeChannel();
        return false;
    }

    interests_[kWakePollId] = Interest{wakeRead_, EventRead};
    return true;
}

bool Multiplexer::registerInternal(PollId id, PollHandle handle, uint32_t flags)
{
    if (!apply(id, handle, EventNone, flags))
    {
        return false;
    }
    interests_[id] = Interest{handle, flags};
    return true;
}

bool Multiplexer::initInotify()
{
#if defined(__linux__)
    auto descriptor = ::inotify_init1(IN_NONBLOCK | IN_CLOEXEC);
    if (descriptor < 0)
    {
        net::log(LogLevel::Warn, "inotify_init1 failed: " + net::errorString(net::lastError()));
        return false;
    }

    if (!registerInternal(kPathWatchPollId, static_cast<PollHandle>(descriptor), EventRead))
    {
        ::close(descriptor);
        return false;
    }

    inotifyFd_ = descriptor;
    return true;
#else
    (void)0;
    return false;
#endif
}

void Multiplexer::closeInotify()
{
#if defined(__linux__)
    if (inotifyFd_ >= 0)
    {
        interests_.erase(kPathWatchPollId);
        ::close(inotifyFd_);
        inotifyFd_ = -1;
    }
    inotifyWds_.clear();
#endif
}

void Multiplexer::drainInotifyEvents(std::vector<PollEvent> &events)
{
#if defined(__linux__)
    if (inotifyFd_ < 0)
    {
        return;
    }

    alignas(alignof(struct inotify_event)) char buffer[4096];
    while (true)
    {
        auto length = ::read(inotifyFd_, buffer, sizeof(buffer));
        if (length < 0)
        {
            auto errorCode = net::lastError();
            if (!isReadableError(errorCode))
            {
                net::log(LogLevel::Warn, "inotify read failed: " + net::errorString(errorCode));
            }
            break;
        }
        if (length == 0)
        {
            break;
        }

        for (char *cursor = buffer; cursor < buffer + length;)
        {
            auto remaining = static_cast<std::size_t>(buffer + length - cursor);
            if (remaining < sizeof(struct inotify_event))
            {
                break;
            }

            auto *raw = reinterpret_cast<struct inotify_event *>(cursor);
            auto entrySize = sizeof(struct inotify_event) + raw->len;
            if (entrySize > remaining)
            {
                break;
            }
            cursor += entrySize;

            if (raw->mask & IN_Q_OVERFLOW)
            {
                net::log(LogLevel::Warn, "inotify queue overflow; change events may be lost");
                continue;
            }

            auto mapping = inotifyWds_.find(raw->wd);
            if (mapping == inotifyWds_.end())
            {
                continue;
            }

            auto watch = pathWatches_.find(mapping->second);
            if (watch == pathWatches_.end() || !watch->second)
            {
                continue;
            }

            if (raw->mask & IN_IGNORED)
            {
                inotifyWds_.erase(mapping);
                pathWatches_.erase(watch);
                continue;
            }

            uint32_t flags = FileEventNone;
            if (raw->mask & (IN_MODIFY | IN_CLOSE_WRITE))
            {
                flags |= FileEventModify;
            }
            if (raw->mask & IN_CREATE)
            {
                flags |= FileEventCreate;
            }
            if (raw->mask & (IN_DELETE | IN_DELETE_SELF))
            {
                flags |= FileEventDelete;
            }
            if (raw->mask & (IN_MOVED_FROM | IN_MOVED_TO | IN_MOVE_SELF))
            {
                flags |= FileEventRename;
            }
            if (raw->mask & IN_ATTRIB)
            {
                flags |= FileEventAttrib;
            }

            flags &= watch->second->flags;
            if (flags == FileEventNone)
            {
                continue;
            }

            auto affected = watch->second->path;
            if (raw->len > 0 && raw->name[0] != '\0')
            {
                if (affected.empty() || affected.back() != '/')
                {
                    affected += '/';
                }
                affected += raw->name;
            }
            events.push_back(makeFileEvent(mapping->second, flags, affected));
        }
    }
#else
    (void)events;
#endif
}

void Multiplexer::drainPendingFileEvents(std::vector<PollEvent> &events)
{
    std::vector<PendingFileEvent> pending;
    {
        std::lock_guard<std::mutex> lock(pendingMutex_);
        pending.swap(pendingFileEvents_);
    }

    for (auto &entry : pending)
    {
        auto watch = pathWatches_.find(entry.id);
        if (watch == pathWatches_.end() || !watch->second)
        {
            continue;
        }

        auto flags = entry.flags & watch->second->flags;
        if (flags == FileEventNone)
        {
            continue;
        }
        events.push_back(makeFileEvent(entry.id, flags, entry.path));
    }
}

PollEvent Multiplexer::makeFileEvent(PollId id, uint32_t flags, const std::string &path) const
{
    PollEvent event;
    event.id = id;
    event.fileWatch = true;
    event.fileFlags = flags;
    event.path = path;
    return event;
}

void Multiplexer::drainWakeChannel()
{
    if (wakeRead_ != kInvalidPollHandle)
    {
        drainWakeBytes(wakeRead_);
    }
}

void Multiplexer::notifyWakeChannel()
{
    if (wakeWrite_ != kInvalidPollHandle)
    {
        notifyWakeByte(wakeWrite_);
    }
}

bool Multiplexer::apply(PollId id, PollHandle handle, uint32_t oldFlags, uint32_t newFlags)
{
    if (backend_ == Backend::Select || backend_ == Backend::Poll || backend_ == Backend::None)
    {
        // These backends rebuild their descriptor sets from interests_ on
        // every wait(); registration is pure bookkeeping.
        (void)id;
        (void)handle;
        (void)oldFlags;
        (void)newFlags;
        return true;
    }

#if defined(LIBPIPE_MUX_EPOLL)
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
    event.data.u64 = static_cast<std::uint64_t>(id);

    auto operation = (oldFlags == EventNone) ? EPOLL_CTL_ADD : EPOLL_CTL_MOD;
    return ::epoll_ctl(backendFd_, operation, static_cast<int>(handle), &event) == 0;
#elif defined(LIBPIPE_MUX_KQUEUE)
    auto updateFilter = [this, handle, id](int16_t filter, bool was, bool now) {
        if (was == now)
        {
            return true;
        }

        struct kevent event;
        EV_SET(&event, static_cast<uintptr_t>(handle), filter, now ? (EV_ADD | EV_ENABLE) : EV_DELETE, 0, 0,
               reinterpret_cast<void *>(static_cast<uintptr_t>(id)));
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
    return true;
#endif
}

bool Multiplexer::add(PollId id, PollHandle handle, uint32_t flags)
{
    if (id == kWakePollId || id == kPathWatchPollId)
    {
        net::log(LogLevel::Warn, "multiplexer id collides with a reserved id");
        return false;
    }

    if (handle == kInvalidPollHandle || flags == EventNone)
    {
        return false;
    }

    if (backend_ == Backend::Select)
    {
#ifdef _WIN32
        // Winsock fd_set is a fixed-size array of SOCKET values, so the limit is
        // the number of watched handles, not the numeric handle value.
        if (interests_.size() + 1 > static_cast<size_t>(FD_SETSIZE))
        {
            net::log(LogLevel::Warn, "select backend cannot watch more than " + std::to_string(FD_SETSIZE) +
                                         " sockets");
            return false;
        }
#else
        auto value = static_cast<unsigned long long>(static_cast<std::uintptr_t>(handle));
        if (value >= static_cast<unsigned long long>(FD_SETSIZE))
        {
            net::log(LogLevel::Warn, "select backend cannot monitor handle " + describeId(id) +
                                         ": exceeds FD_SETSIZE");
            return false;
        }
#endif
    }

    auto existing = interests_.find(id);
    if (existing != interests_.end())
    {
        return modify(id, flags);
    }

    if (timers_.find(id) != timers_.end())
    {
        net::log(LogLevel::Warn, "multiplexer id " + describeId(id) + " is already used by a timer");
        return false;
    }

    if (pathWatches_.find(id) != pathWatches_.end())
    {
        net::log(LogLevel::Warn, "multiplexer id " + describeId(id) + " is already used by a path watch");
        return false;
    }

    if (!apply(id, handle, EventNone, flags))
    {
        return false;
    }

    interests_[id] = Interest{handle, flags};
    return true;
}

bool Multiplexer::modify(PollId id, uint32_t flags)
{
    if (id == kWakePollId || id == kPathWatchPollId)
    {
        return false;
    }

    if (flags == EventNone)
    {
        return remove(id);
    }

    auto iter = interests_.find(id);
    if (iter == interests_.end())
    {
        return false;
    }

    if (!apply(id, iter->second.handle, iter->second.flags, flags))
    {
        return false;
    }
    iter->second.flags = flags;
    return true;
}

bool Multiplexer::remove(PollId id)
{
    if (id == kWakePollId || id == kPathWatchPollId)
    {
        return false;
    }

    if (pathWatches_.find(id) != pathWatches_.end())
    {
        return removePathWatch(id);
    }

    auto timer = timers_.find(id);
    if (timer != timers_.end())
    {
        timers_.erase(timer);
        return true;
    }

    auto iter = interests_.find(id);
    if (iter == interests_.end())
    {
        return true;
    }

    auto interest = iter->second;
    interests_.erase(iter);

#if defined(LIBPIPE_MUX_EPOLL)
    ::epoll_ctl(backendFd_, EPOLL_CTL_DEL, static_cast<int>(interest.handle), nullptr);
#elif defined(LIBPIPE_MUX_KQUEUE)
    apply(id, interest.handle, interest.flags, EventNone);
#else
    (void)interest;
#endif
    return true;
}

bool Multiplexer::addTimer(PollId id, std::chrono::milliseconds delay, bool repeating)
{
    if (id == kWakePollId || id == kPathWatchPollId)
    {
        return false;
    }

    if (interests_.find(id) != interests_.end())
    {
        net::log(LogLevel::Warn, "multiplexer id " + describeId(id) + " is already used by a descriptor");
        return false;
    }

    if (pathWatches_.find(id) != pathWatches_.end())
    {
        net::log(LogLevel::Warn, "multiplexer id " + describeId(id) + " is already used by a path watch");
        return false;
    }

    if (delay.count() < 0)
    {
        delay = std::chrono::milliseconds(0);
    }

    TimerEntry entry;
    entry.deadline = std::chrono::steady_clock::now() + delay;
    entry.interval = delay;
    entry.repeating = repeating;
    timers_[id] = entry;
    return true;
}

bool Multiplexer::removeTimer(PollId id)
{
    timers_.erase(id);
    return true;
}

bool Multiplexer::supportsPathWatch() const noexcept
{
#if defined(_WIN32)
    return true;
#elif defined(__linux__)
    return true;
#elif defined(LIBPIPE_MUX_KQUEUE)
    return backend_ == Backend::Kqueue;
#else
    return false;
#endif
}

bool Multiplexer::addPathWatch(PollId id, const std::string &path, uint32_t flags)
{
    if (id == kWakePollId || id == kPathWatchPollId || path.empty())
    {
        return false;
    }

    if (interests_.find(id) != interests_.end() || timers_.find(id) != timers_.end() ||
        pathWatches_.find(id) != pathWatches_.end())
    {
        net::log(LogLevel::Warn, "multiplexer id " + describeId(id) + " is already in use");
        return false;
    }

    if (!supportsPathWatch())
    {
        net::log(LogLevel::Warn, "active backend does not support path watches");
        return false;
    }

    for (const auto &entry : pathWatches_)
    {
        if (entry.second && entry.second->path == path)
        {
            net::log(LogLevel::Warn, "path is already watched: " + path);
            return false;
        }
    }

    flags &= FileEventAll;
    if (flags == FileEventNone)
    {
        flags = FileEventAll;
    }

    return addPlatformPathWatch(id, path, flags);
}

bool Multiplexer::addPlatformPathWatch(PollId id, const std::string &path, uint32_t flags)
{
#if defined(_WIN32)
    auto widePath = utf8ToWide(path);
    if (widePath.empty())
    {
        return false;
    }

    auto attributes = ::GetFileAttributesW(widePath.c_str());
    if (attributes == INVALID_FILE_ATTRIBUTES)
    {
        net::log(LogLevel::Warn, "cannot watch missing path: " + path);
        return false;
    }

    auto watch = std::make_unique<PathWatch>();
    watch->path = path;
    watch->flags = flags;

    auto directoryPath = widePath;
    if ((attributes & FILE_ATTRIBUTE_DIRECTORY) == 0)
    {
        auto slash = widePath.find_last_of(L"\\/");
        if (slash == std::wstring::npos)
        {
            directoryPath = L".";
            watch->filterName = widePath;
        }
        else
        {
            if (slash + 1 >= widePath.size())
            {
                return false;
            }
            directoryPath = widePath.substr(0, slash);
            watch->filterName = widePath.substr(slash + 1);
        }
        std::transform(watch->filterName.begin(), watch->filterName.end(), watch->filterName.begin(),
                       [](wchar_t ch) { return static_cast<wchar_t>(std::towlower(ch)); });
    }

    watch->directory = ::CreateFileW(directoryPath.c_str(), FILE_LIST_DIRECTORY,
                                     FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING,
                                     FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OVERLAPPED, nullptr);
    if (watch->directory == INVALID_HANDLE_VALUE)
    {
        net::log(LogLevel::Warn, "cannot open directory for watching: " + path);
        return false;
    }

    watch->stopEvent = ::CreateEventW(nullptr, TRUE, FALSE, nullptr);
    watch->ioEvent = ::CreateEventW(nullptr, TRUE, FALSE, nullptr);
    if (watch->stopEvent == nullptr || watch->ioEvent == nullptr)
    {
        ::CloseHandle(watch->directory);
        if (watch->stopEvent != nullptr)
        {
            ::CloseHandle(watch->stopEvent);
        }
        if (watch->ioEvent != nullptr)
        {
            ::CloseHandle(watch->ioEvent);
        }
        return false;
    }

    const DWORD notifyFilter = FILE_NOTIFY_CHANGE_FILE_NAME | FILE_NOTIFY_CHANGE_DIR_NAME |
                               FILE_NOTIFY_CHANGE_ATTRIBUTES | FILE_NOTIFY_CHANGE_SIZE |
                               FILE_NOTIFY_CHANGE_LAST_WRITE;

    auto *state = watch.get();
    try
    {
        state->thread = std::thread(
            [this, id, notifyFilter](PathWatch *watched) {
                std::vector<char> buffer(32 * 1024);
                OVERLAPPED overlap{};
                overlap.hEvent = watched->ioEvent;

                while (!watched->stop.load(std::memory_order_relaxed))
                {
                    ::ResetEvent(watched->ioEvent);
                    DWORD returned = 0;
                    auto issued = ::ReadDirectoryChangesW(watched->directory, buffer.data(),
                                                          static_cast<DWORD>(buffer.size()), FALSE, notifyFilter,
                                                          &returned, &overlap, nullptr);
                    if (!issued && ::GetLastError() != ERROR_IO_PENDING)
                    {
                        break;
                    }

                    HANDLE handles[2] = {watched->stopEvent, watched->ioEvent};
                    auto waitResult = ::WaitForMultipleObjects(2, handles, FALSE, INFINITE);
                    if (waitResult == WAIT_OBJECT_0)
                    {
                        ::CancelIoEx(watched->directory, &overlap);
                        ::WaitForSingleObject(watched->ioEvent, INFINITE);
                        break;
                    }
                    if (waitResult != WAIT_OBJECT_0 + 1)
                    {
                        break;
                    }

                    DWORD bytes = 0;
                    if (!::GetOverlappedResult(watched->directory, &overlap, &bytes, FALSE))
                    {
                        break;
                    }
                    if (bytes == 0)
                    {
                        continue;
                    }

                    bool queued = false;
                    for (std::size_t offset = 0;;)
                    {
                        if (offset + sizeof(FILE_NOTIFY_INFORMATION) > bytes)
                        {
                            break;
                        }

                        auto *info = reinterpret_cast<const FILE_NOTIFY_INFORMATION *>(buffer.data() + offset);
                        if (offset + sizeof(FILE_NOTIFY_INFORMATION) + info->FileNameLength > bytes)
                        {
                            break;
                        }
                        std::wstring name(info->FileName, info->FileNameLength / sizeof(WCHAR));

                        auto relevant = watched->filterName.empty() ||
                                        ::_wcsicmp(name.c_str(), watched->filterName.c_str()) == 0;
                        auto fileFlags = notifyActionToFileFlags(info->Action);
                        if (relevant && fileFlags != FileEventNone)
                        {
                            auto affected = watched->path;
                            if (watched->filterName.empty())
                            {
                                if (affected.empty() || (affected.back() != '/' && affected.back() != '\\'))
                                {
                                    affected += '\\';
                                }
                                affected += wideToUtf8(name);
                            }

                            std::lock_guard<std::mutex> lock(pendingMutex_);
                            pendingFileEvents_.push_back(PendingFileEvent{id, fileFlags, std::move(affected)});
                            queued = true;
                        }

                        if (info->NextEntryOffset == 0)
                        {
                            break;
                        }
                        offset += info->NextEntryOffset;
                        if (offset + sizeof(FILE_NOTIFY_INFORMATION) > bytes)
                        {
                            break;
                        }
                    }

                    if (queued)
                    {
                        wake();
                    }
                }
            },
            state);
    }
    catch (...)
    {
        ::CloseHandle(watch->directory);
        ::CloseHandle(watch->stopEvent);
        ::CloseHandle(watch->ioEvent);
        return false;
    }

    pathWatches_.emplace(id, std::move(watch));
    return true;
#elif defined(__linux__)
    if (inotifyFd_ < 0 && !initInotify())
    {
        return false;
    }

    uint32_t mask = IN_ATTRIB | IN_DELETE_SELF | IN_MOVE_SELF;
    if ((flags & FileEventModify) != 0)
    {
        mask |= IN_MODIFY | IN_CLOSE_WRITE;
    }
    if ((flags & (FileEventCreate | FileEventDelete | FileEventRename)) != 0)
    {
        mask |= IN_CREATE | IN_DELETE | IN_MOVED_FROM | IN_MOVED_TO;
    }

    auto wd = ::inotify_add_watch(inotifyFd_, path.c_str(), mask);
    if (wd < 0)
    {
        net::log(LogLevel::Warn, "inotify_add_watch failed for " + path + ": " + net::errorString(net::lastError()));
        return false;
    }

    if (inotifyWds_.find(wd) != inotifyWds_.end())
    {
        net::log(LogLevel::Warn, "path is already watched through another name: " + path);
        return false;
    }

    auto watch = std::make_unique<PathWatch>();
    watch->path = path;
    watch->flags = flags;
    watch->wd = wd;
    pathWatches_.emplace(id, std::move(watch));
    inotifyWds_[wd] = id;
    return true;
#elif defined(LIBPIPE_MUX_KQUEUE)
    if (backend_ != Backend::Kqueue)
    {
        return false;
    }

#ifdef O_EVTONLY
    auto descriptor = ::open(path.c_str(), O_EVTONLY);
#else
    auto descriptor = ::open(path.c_str(), O_RDONLY | O_NONBLOCK);
#endif
    if (descriptor < 0)
    {
        net::log(LogLevel::Warn, "cannot open path for watching: " + path);
        return false;
    }

    struct kevent change;
    uint32_t notes = NOTE_DELETE | NOTE_WRITE | NOTE_EXTEND | NOTE_ATTRIB | NOTE_RENAME;
#ifdef NOTE_LINK
    notes |= NOTE_LINK;
#endif
#ifdef NOTE_REVOKE
    notes |= NOTE_REVOKE;
#endif
    EV_SET(&change, static_cast<uintptr_t>(descriptor), EVFILT_VNODE, EV_ADD | EV_ENABLE | EV_CLEAR, notes, 0,
           reinterpret_cast<void *>(static_cast<uintptr_t>(id)));
    if (::kevent(backendFd_, &change, 1, nullptr, 0, nullptr) != 0)
    {
        net::log(LogLevel::Warn, "kevent EVFILT_VNODE registration failed: " + net::errorString(net::lastError()));
        ::close(descriptor);
        return false;
    }

    auto watch = std::make_unique<PathWatch>();
    watch->path = path;
    watch->flags = flags;
    watch->fd = descriptor;
    pathWatches_.emplace(id, std::move(watch));
    return true;
#else
    (void)id;
    (void)path;
    (void)flags;
    return false;
#endif
}

bool Multiplexer::removePathWatch(PollId id)
{
    auto iter = pathWatches_.find(id);
    if (iter == pathWatches_.end())
    {
        return true;
    }

    auto &watch = iter->second;
#if defined(_WIN32)
    watch->stop.store(true, std::memory_order_relaxed);
    if (watch->stopEvent != nullptr)
    {
        ::SetEvent(watch->stopEvent);
    }
    if (watch->thread.joinable())
    {
        watch->thread.join();
    }
    if (watch->directory != INVALID_HANDLE_VALUE)
    {
        ::CloseHandle(watch->directory);
    }
    if (watch->stopEvent != nullptr)
    {
        ::CloseHandle(watch->stopEvent);
    }
    if (watch->ioEvent != nullptr)
    {
        ::CloseHandle(watch->ioEvent);
    }
#elif defined(__linux__)
    if (watch->wd >= 0 && inotifyFd_ >= 0)
    {
        ::inotify_rm_watch(inotifyFd_, watch->wd);
        inotifyWds_.erase(watch->wd);
    }
#else
    if (watch->fd >= 0)
    {
        ::close(watch->fd);
    }
#endif

    pathWatches_.erase(iter);
    return true;
}

void Multiplexer::removeAllPathWatches()
{
    std::vector<PollId> ids;
    ids.reserve(pathWatches_.size());
    for (const auto &entry : pathWatches_)
    {
        ids.push_back(entry.first);
    }
    for (auto id : ids)
    {
        removePathWatch(id);
    }
}

int Multiplexer::effectiveTimeout(int timeoutMs) const
{
    if (timers_.empty())
    {
        return timeoutMs;
    }

    auto now = std::chrono::steady_clock::now();
    auto best = std::chrono::milliseconds::max();
    for (const auto &[id, timer] : timers_)
    {
        (void)id;
        // Round up so the backend never returns just before the deadline.
        auto remaining = std::chrono::ceil<std::chrono::milliseconds>(timer.deadline - now);
        if (remaining < std::chrono::milliseconds(0))
        {
            remaining = std::chrono::milliseconds(0);
        }
        if (remaining < best)
        {
            best = remaining;
        }
    }

    auto bestMs = best.count();
    if (bestMs > INT_MAX)
    {
        bestMs = INT_MAX;
    }

    if (timeoutMs < 0 || bestMs < timeoutMs)
    {
        return static_cast<int>(bestMs);
    }
    return timeoutMs;
}

void Multiplexer::fireExpiredTimers(std::vector<PollEvent> &events)
{
    auto now = std::chrono::steady_clock::now();
    for (auto iter = timers_.begin(); iter != timers_.end();)
    {
        if (now < iter->second.deadline)
        {
            ++iter;
            continue;
        }

        PollEvent event;
        event.id = iter->first;
        event.timer = true;

        if (iter->second.repeating && iter->second.interval.count() > 0)
        {
            events.push_back(event);
            iter->second.deadline += iter->second.interval;
            // Skip missed ticks instead of firing a burst after a stall.
            if (iter->second.deadline <= now)
            {
                auto late = std::chrono::duration_cast<std::chrono::milliseconds>(now - iter->second.deadline)
                                .count();
                auto ticks = late / iter->second.interval.count() + 1;
                iter->second.deadline += iter->second.interval * ticks;
            }
            ++iter;
        }
        else
        {
            events.push_back(event);
            iter = timers_.erase(iter);
        }
    }
}

int Multiplexer::wait(std::vector<PollEvent> &events, int timeoutMs)
{
    events.clear();

    if (backend_ == Backend::None)
    {
        return -1;
    }

    std::vector<PollEvent> raw;
    auto timeout = effectiveTimeout(timeoutMs);
    auto result = (backend_ == Backend::Select) ? waitSelect(raw, timeout) : waitNative(raw, timeout);
    if (result < 0)
    {
        return -1;
    }

    for (auto &event : raw)
    {
        if (!event.fileWatch && event.handle == wakeRead_)
        {
            drainWakeChannel();
            continue;
        }
        if (!event.fileWatch && event.id == kPathWatchPollId)
        {
            continue;
        }
        if (event.fileWatch)
        {
            auto watch = pathWatches_.find(event.id);
            if (watch == pathWatches_.end() || !watch->second)
            {
                continue;
            }

            event.fileFlags &= watch->second->flags;
            if (event.fileFlags == FileEventNone)
            {
                continue;
            }
            event.path = watch->second->path;
            event.handle = kInvalidPollHandle;
            event.flags = EventNone;
        }
        events.push_back(std::move(event));
    }

    drainInotifyEvents(events);
    drainPendingFileEvents(events);
    fireExpiredTimers(events);
    return static_cast<int>(events.size());
}

bool Multiplexer::wake()
{
    if (wakeWrite_ == kInvalidPollHandle)
    {
        return false;
    }
    notifyWakeChannel();
    return true;
}

int Multiplexer::waitNative(std::vector<PollEvent> &raw, int timeoutMs)
{
#if defined(LIBPIPE_MUX_EPOLL)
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

    raw.reserve(static_cast<size_t>(count));
    for (int i = 0; i < count; ++i)
    {
        PollEvent event;
        event.id = static_cast<PollId>(ready[i].data.u64);

        auto interest = interests_.find(event.id);
        if (interest == interests_.end())
        {
            continue;
        }
        event.handle = interest->second.handle;

        auto mask = ready[i].events;
        if (mask & EPOLLIN)
        {
            event.flags |= EventRead;
        }
        if (mask & EPOLLOUT)
        {
            event.flags |= EventWrite;
        }
        if (mask & EPOLLERR)
        {
            event.flags |= EventError;
        }
        if (mask & (EPOLLHUP | EPOLLRDHUP))
        {
            event.flags |= EventHangUp;
        }
        raw.push_back(event);
    }
    return static_cast<int>(raw.size());
#elif defined(LIBPIPE_MUX_KQUEUE)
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

    raw.reserve(static_cast<size_t>(count));
    for (int i = 0; i < count; ++i)
    {
        PollEvent event;
        event.id = static_cast<PollId>(reinterpret_cast<std::uintptr_t>(ready[i].udata));

        if (ready[i].filter == EVFILT_VNODE)
        {
            event.fileWatch = true;
            event.fileFlags = vnodeFlagsToFileFlags(ready[i].fflags);
            raw.push_back(event);
            continue;
        }

        event.handle = static_cast<PollHandle>(ready[i].ident);
        event.flags = filterToFlag(ready[i].filter);

        if (ready[i].flags & EV_EOF)
        {
            event.flags |= EventHangUp | EventRead;
        }
        if (ready[i].flags & EV_ERROR)
        {
            event.flags |= EventError;
        }
        raw.push_back(event);
    }
    return static_cast<int>(raw.size());
#elif defined(LIBPIPE_MUX_POLL)
    struct PollEntry
    {
        PollId id;
        PollHandle handle;
    };

    std::vector<pollfd> pollFds;
    std::vector<PollEntry> entries;
    pollFds.reserve(interests_.size());
    entries.reserve(interests_.size());

    for (const auto &[id, interest] : interests_)
    {
        pollfd entry{};
        entry.fd = static_cast<int>(interest.handle);
        if (interest.flags & EventRead)
        {
            entry.events |= POLLIN;
        }
        if (interest.flags & EventWrite)
        {
            entry.events |= POLLOUT;
        }
        pollFds.push_back(entry);
        entries.push_back(PollEntry{id, interest.handle});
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

    raw.reserve(static_cast<size_t>(count));
    for (size_t i = 0; i < pollFds.size(); ++i)
    {
        if (pollFds[i].revents == 0)
        {
            continue;
        }
        PollEvent event;
        event.id = entries[i].id;
        event.handle = entries[i].handle;
        event.flags = pollEventsToFlags(pollFds[i].revents);
        raw.push_back(event);
    }
    return static_cast<int>(raw.size());
#else
    (void)raw;
    (void)timeoutMs;
    return -1;
#endif
}

int Multiplexer::waitSelect(std::vector<PollEvent> &raw, int timeoutMs)
{
    // Winsock select rejects calls with no sockets in any set, so honour the
    // timeout directly when nothing is registered (e.g. wake channel unavailable).
    if (interests_.empty())
    {
        if (timeoutMs > 0)
        {
            std::this_thread::sleep_for(std::chrono::milliseconds(timeoutMs));
        }
        return 0;
    }

    fd_set readFds;
    fd_set writeFds;
    fd_set exceptFds;
    FD_ZERO(&readFds);
    FD_ZERO(&writeFds);
    FD_ZERO(&exceptFds);

    PollHandle maxHandle = kInvalidPollHandle;
    (void)maxHandle;
    for (const auto &[id, interest] : interests_)
    {
        (void)id;
        auto handle = static_cast<SocketHandle>(interest.handle);
        if (interest.flags & EventRead)
        {
            FD_SET(handle, &readFds);
        }
        if (interest.flags & EventWrite)
        {
            FD_SET(handle, &writeFds);
        }
        FD_SET(handle, &exceptFds);
#ifndef _WIN32
        if (interest.handle > maxHandle)
        {
            maxHandle = interest.handle;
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
    auto count = ::select(static_cast<int>(maxHandle) + 1, &readFds, &writeFds, &exceptFds, timeoutPtr);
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

    raw.reserve(static_cast<size_t>(count));
    for (const auto &[id, interest] : interests_)
    {
        auto handle = static_cast<SocketHandle>(interest.handle);
        PollEvent event;
        event.id = id;
        event.handle = interest.handle;
        if (isValid(handle) && FD_ISSET(handle, &readFds))
        {
            event.flags |= EventRead;
        }
        if (isValid(handle) && FD_ISSET(handle, &writeFds))
        {
            event.flags |= EventWrite;
        }
        if (isValid(handle) && FD_ISSET(handle, &exceptFds))
        {
            event.flags |= EventError;
        }
        if (event.flags != EventNone)
        {
            raw.push_back(event);
        }
    }
    return static_cast<int>(raw.size());
}
} // namespace net
