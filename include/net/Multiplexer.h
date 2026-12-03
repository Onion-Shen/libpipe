#ifndef LIBPIPE_NET_MULTIPLEXER_H
#define LIBPIPE_NET_MULTIPLEXER_H

#include "net/Platform.h"

#include <chrono>
#include <cstdint>
#include <limits>
#include <memory>
#include <mutex>
#include <string>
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

/// Identifies one monitored source inside a Multiplexer. Ids are chosen by the
/// caller and only need to be unique; they are not necessarily file descriptors.
using PollId = std::uintptr_t;

/// Native pollable handle: a file descriptor on POSIX, a SOCKET on Windows.
/// Sockets are just one kind of pollable; pipes, ttys and other descriptors work
/// equally well where the platform backend supports them.
using PollHandle = std::intptr_t;

inline constexpr PollHandle kInvalidPollHandle = static_cast<PollHandle>(-1);
/// Reserved for the internal wake channel; callers must not reuse this id.
inline constexpr PollId kWakePollId = std::numeric_limits<PollId>::max();
/// Reserved for the backend's file-watch channel; callers must not reuse this id.
inline constexpr PollId kPathWatchPollId = std::numeric_limits<PollId>::max() - 1;

/// Kinds of change reported by path watches. The set a watch actually observes
/// depends on the platform backend; use FileEventAll to observe everything the
/// backend can report.
enum FileEventFlag : uint32_t
{
    FileEventNone = 0,
    FileEventModify = 1u << 0,
    FileEventCreate = 1u << 1,
    FileEventDelete = 1u << 2,
    FileEventRename = 1u << 3,
    FileEventAttrib = 1u << 4,
    FileEventAll = FileEventModify | FileEventCreate | FileEventDelete | FileEventRename | FileEventAttrib,
};

struct PollEvent
{
    PollId id = 0;
    PollHandle handle = kInvalidPollHandle;
    uint32_t flags = EventNone;
    /// True for timer expirations; `flags` is EventNone and `handle` is invalid.
    bool timer = false;
    /// True for path watch notifications; `fileFlags` carries FileEventFlag bits
    /// and `path` the affected path.
    bool fileWatch = false;
    uint32_t fileFlags = FileEventNone;
    std::string path;
};

/// Allows tests and embedders to request the portable fallback explicitly.
enum class PollerPreference
{
    Auto = 0,
    Select
};

/**
 * Generic level-triggered readiness multiplexer plus portable timers and path
 * watches.
 *
 * The layer is intentionally not socket specific:
 *   - descriptor sources: any pollable handle (sockets, pipes, ttys, device
 *     descriptors). On Windows the readiness backend is select(), which only
 *     accepts sockets;
 *   - timer sources: one-shot or repeating deadlines resolved by the wait loop;
 *   - path sources: file and directory change notifications backed by inotify
 *     (Linux/Android), kqueue EVFILT_VNODE (macOS/iOS) or
 *     ReadDirectoryChangesW (Windows);
 *   - a built-in wake channel (pipe on POSIX, loopback UDP pair on Windows) so
 *     another thread can interrupt wait().
 *
 * Backends: kqueue (macOS/BSD), epoll (Linux), poll(2) (other POSIX), and
 * select(2) as the portable fallback used on Windows.
 */
class Multiplexer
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

    explicit Multiplexer(PollerPreference preference = PollerPreference::Auto);
    ~Multiplexer();

    Multiplexer(const Multiplexer &) = delete;
    Multiplexer &operator=(const Multiplexer &) = delete;

    bool valid() const noexcept;
    Backend backend() const noexcept;
    const char *backendName() const noexcept;

    /// Registers `handle` under `id` for readiness events. Flags must include
    /// EventRead or EventWrite. Re-registering an existing id updates it.
    bool add(PollId id, PollHandle handle, uint32_t flags);
    bool modify(PollId id, uint32_t flags);
    bool remove(PollId id);

    /// Adds (or updates) a timer. A zero delay fires on the next wait().
    /// Repeating timers reschedule from the previous deadline.
    bool addTimer(PollId id, std::chrono::milliseconds delay, bool repeating = false);
    bool removeTimer(PollId id);

    /// Watches a file or a directory for changes. `flags` is a FileEventFlag
    /// mask; FileEventNone is treated as FileEventAll. At most one watch per
    /// path may be active. Like add()/addTimer(), registration is loop-thread
    /// only. Returns false when the path cannot be watched or the active
    /// backend has no path-watch support (see supportsPathWatch()).
    bool addPathWatch(PollId id, const std::string &path, uint32_t flags = FileEventAll);
    /// Idempotent: removing an unknown watch succeeds.
    bool removePathWatch(PollId id);
    bool supportsPathWatch() const noexcept;

    /// Blocks until readiness, a timer expires, the timeout elapses, or wake()
    /// is called. A negative timeout waits indefinitely (bounded by the nearest
    /// timer). Returns the number of events appended, or -1 on fatal error.
    int wait(std::vector<PollEvent> &events, int timeoutMs);

    /// Thread-safe: interrupts a concurrent or future wait() once.
    bool wake();

  private:
    struct Interest
    {
        PollHandle handle = kInvalidPollHandle;
        uint32_t flags = EventNone;
    };

    struct TimerEntry
    {
        std::chrono::steady_clock::time_point deadline;
        std::chrono::milliseconds interval{0};
        bool repeating = false;
    };

    struct PathWatch;
    struct PendingFileEvent
    {
        PollId id = 0;
        uint32_t flags = FileEventNone;
        std::string path;
    };

    bool apply(PollId id, PollHandle handle, uint32_t oldFlags, uint32_t newFlags);
    bool registerInternal(PollId id, PollHandle handle, uint32_t flags);
    int waitNative(std::vector<PollEvent> &raw, int timeoutMs);
    int waitSelect(std::vector<PollEvent> &raw, int timeoutMs);
    int effectiveTimeout(int timeoutMs) const;
    void fireExpiredTimers(std::vector<PollEvent> &events);

    bool initInotify();
    void closeInotify();
    void drainInotifyEvents(std::vector<PollEvent> &events);
    void drainPendingFileEvents(std::vector<PollEvent> &events);
    void removeAllPathWatches();
    bool addPlatformPathWatch(PollId id, const std::string &path, uint32_t flags);
    PollEvent makeFileEvent(PollId id, uint32_t flags, const std::string &path) const;

    bool initWakeChannel();
    void closeWakeChannel();
    void drainWakeChannel();
    void notifyWakeChannel();
    bool registerWakeChannel();

    Backend backend_ = Backend::None;
    int backendFd_ = -1;
    std::unordered_map<PollId, Interest> interests_;
    std::unordered_map<PollId, TimerEntry> timers_;
    std::unordered_map<PollId, std::unique_ptr<PathWatch>> pathWatches_;
    std::unordered_map<int, PollId> inotifyWds_;
    [[maybe_unused]] int inotifyFd_ = -1;
    std::mutex pendingMutex_;
    std::vector<PendingFileEvent> pendingFileEvents_;
    PollHandle wakeRead_ = kInvalidPollHandle;
    PollHandle wakeWrite_ = kInvalidPollHandle;
};
} // namespace net

#endif
