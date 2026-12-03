#ifndef LIBPIPE_NET_REACTOR_H
#define LIBPIPE_NET_REACTOR_H

#include "net/Multiplexer.h"

#include <atomic>
#include <chrono>
#include <cstdint>
#include <functional>
#include <mutex>
#include <string>
#include <unordered_map>
#include <vector>

namespace net
{
/**
 * Callback-driven loop built on Multiplexer.
 *
 * Multiplexer answers "what is ready"; Reactor maps that to user callbacks:
 *   - any pollable source (socket, pipe, tty, device fd, ...) with an IoCallback;
 *   - one-shot or repeating timers;
 *   - file and directory changes with a WatchCallback;
 *   - thread-safe task posting, so other threads can run work on the loop thread.
 *
 * Registration (add/modify/remove/addTimer/removeTimer/addPathWatch/
 * removePathWatch) is loop-thread only. post() and stop() are safe from any
 * thread. A stopped Reactor cannot be restarted; create a new one instead.
 */
class Reactor
{
  public:
    using IoCallback = std::function<void(std::uint32_t flags)>;
    using TimerCallback = std::function<void()>;
    using WatchCallback = std::function<void(std::uint32_t flags, const std::string &path)>;
    using Task = std::function<void()>;
    using TimerId = std::uint64_t;
    using WatchId = std::uint64_t;

    inline static constexpr TimerId kInvalidTimerId = 0;
    inline static constexpr WatchId kInvalidWatchId = 0;

    explicit Reactor(PollerPreference preference = PollerPreference::Auto);
    ~Reactor();

    Reactor(const Reactor &) = delete;
    Reactor &operator=(const Reactor &) = delete;

    bool valid() const noexcept;
    const char *backendName() const noexcept;

    /// Watches `handle` for readiness. A handle can only be registered once;
    /// call modify() to change flags. Returns false for invalid handles or
    /// duplicates.
    bool add(PollHandle handle, std::uint32_t flags, IoCallback callback);
    bool modify(PollHandle handle, std::uint32_t flags);
    /// Idempotent: removing an unknown handle succeeds.
    bool remove(PollHandle handle);

    /// Adds a timer and returns its id, or kInvalidTimerId on failure.
    TimerId addTimer(std::chrono::milliseconds delay, bool repeating, TimerCallback callback);
    /// Idempotent: removing an unknown timer succeeds.
    bool removeTimer(TimerId id);

    /// Watches a file or directory for changes. See Multiplexer::addPathWatch
    /// for backend support and flag semantics. Returns kInvalidWatchId on
    /// failure. The path is loop-thread only, like add()/addTimer().
    WatchId addPathWatch(const std::string &path, std::uint32_t flags, WatchCallback callback);
    /// Idempotent: removing an unknown watch succeeds.
    bool removePathWatch(WatchId id);
    bool supportsPathWatch() const noexcept;

    /// Queues `task` to run on the loop thread and wakes the loop.
    void post(Task task);

    /// Thread-safe: makes run()/pollOnce() return once the current dispatch ends.
    void stop();

    /// Runs until stop() (or a fatal wait error). Returns false on fatal error.
    bool run();

    /// Waits once and dispatches ready sources/timers plus queued tasks.
    /// Returns the number of dispatched events, or -1 on fatal error.
    int pollOnce(int timeoutMs);

    /// True while run() is executing on the calling thread.
    bool running() const noexcept;

  private:
    struct Source
    {
        PollHandle handle = kInvalidPollHandle;
        std::uint32_t flags = EventNone;
        IoCallback callback;
    };

    struct Timer
    {
        TimerCallback callback;
        bool repeating = false;
    };

    struct Watch
    {
        std::string path;
        std::uint32_t flags = FileEventAll;
        WatchCallback callback;
    };

    PollId allocateId();
    void drainTasks();
    int dispatch(const std::vector<PollEvent> &events);

    Multiplexer multiplexer_;
    std::unordered_map<PollId, Source> sources_;
    std::unordered_map<PollHandle, PollId> handleToId_;
    std::unordered_map<PollId, Timer> timers_;
    std::unordered_map<PollId, Watch> watches_;
    PollId nextId_ = 1;

    std::mutex taskMutex_;
    std::vector<Task> tasks_;

    std::atomic<bool> stopped_{false};
    std::atomic<bool> running_{false};
};
} // namespace net

#endif
