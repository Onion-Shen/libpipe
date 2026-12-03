#include "net/Reactor.h"

#include <utility>

namespace net
{
Reactor::Reactor(PollerPreference preference) : multiplexer_(preference)
{
}

Reactor::~Reactor() = default;

bool Reactor::valid() const noexcept
{
    return multiplexer_.valid();
}

const char *Reactor::backendName() const noexcept
{
    return multiplexer_.backendName();
}

PollId Reactor::allocateId()
{
    while (true)
    {
        auto id = nextId_++;
        if (id == 0 || id == kWakePollId)
        {
            continue;
        }
        if (sources_.find(id) == sources_.end() && timers_.find(id) == timers_.end() &&
            watches_.find(id) == watches_.end())
        {
            return id;
        }
    }
}

bool Reactor::add(PollHandle handle, std::uint32_t flags, IoCallback callback)
{
    if (handle == kInvalidPollHandle || flags == EventNone || !callback)
    {
        return false;
    }
    if (handleToId_.find(handle) != handleToId_.end())
    {
        return false;
    }

    auto id = allocateId();
    if (!multiplexer_.add(id, handle, flags))
    {
        return false;
    }

    sources_.emplace(id, Source{handle, flags, std::move(callback)});
    handleToId_.emplace(handle, id);
    return true;
}

bool Reactor::modify(PollHandle handle, std::uint32_t flags)
{
    auto mapping = handleToId_.find(handle);
    if (mapping == handleToId_.end())
    {
        return false;
    }
    if (flags == EventNone)
    {
        return remove(handle);
    }

    auto id = mapping->second;
    if (!multiplexer_.modify(id, flags))
    {
        return false;
    }
    sources_.find(id)->second.flags = flags;
    return true;
}

bool Reactor::remove(PollHandle handle)
{
    auto mapping = handleToId_.find(handle);
    if (mapping == handleToId_.end())
    {
        return true;
    }

    auto id = mapping->second;
    multiplexer_.remove(id);
    sources_.erase(id);
    handleToId_.erase(mapping);
    return true;
}

Reactor::TimerId Reactor::addTimer(std::chrono::milliseconds delay, bool repeating, TimerCallback callback)
{
    if (!callback)
    {
        return kInvalidTimerId;
    }

    auto id = allocateId();
    if (!multiplexer_.addTimer(id, delay, repeating))
    {
        return kInvalidTimerId;
    }

    timers_.emplace(id, Timer{std::move(callback), repeating});
    return static_cast<TimerId>(id);
}

bool Reactor::removeTimer(TimerId id)
{
    multiplexer_.removeTimer(static_cast<PollId>(id));
    timers_.erase(static_cast<PollId>(id));
    return true;
}

Reactor::WatchId Reactor::addPathWatch(const std::string &path, std::uint32_t flags, WatchCallback callback)
{
    if (path.empty() || !callback)
    {
        return kInvalidWatchId;
    }

    auto id = allocateId();
    if (!multiplexer_.addPathWatch(id, path, flags))
    {
        return kInvalidWatchId;
    }

    watches_.emplace(id, Watch{path, flags, std::move(callback)});
    return static_cast<WatchId>(id);
}

bool Reactor::removePathWatch(WatchId id)
{
    multiplexer_.removePathWatch(static_cast<PollId>(id));
    watches_.erase(static_cast<PollId>(id));
    return true;
}

bool Reactor::supportsPathWatch() const noexcept
{
    return multiplexer_.supportsPathWatch();
}

void Reactor::post(Task task)
{
    if (!task)
    {
        return;
    }

    {
        std::lock_guard<std::mutex> lock(taskMutex_);
        tasks_.push_back(std::move(task));
    }
    multiplexer_.wake();
}

void Reactor::stop()
{
    stopped_.store(true, std::memory_order_relaxed);
    multiplexer_.wake();
}

bool Reactor::running() const noexcept
{
    return running_.load(std::memory_order_relaxed);
}

void Reactor::drainTasks()
{
    std::vector<Task> pending;
    {
        std::lock_guard<std::mutex> lock(taskMutex_);
        pending.swap(tasks_);
    }

    for (auto &task : pending)
    {
        if (stopped_.load(std::memory_order_relaxed))
        {
            break;
        }
        task();
    }
}

int Reactor::dispatch(const std::vector<PollEvent> &events)
{
    int dispatched = 0;
    for (const auto &event : events)
    {
        if (stopped_.load(std::memory_order_relaxed))
        {
            break;
        }

        if (event.timer)
        {
            auto entry = timers_.find(event.id);
            if (entry == timers_.end())
            {
                continue;
            }

            // Copy first: the callback may remove or re-add timers.
            auto timer = entry->second;
            if (!timer.repeating)
            {
                timers_.erase(entry);
            }
            if (timer.callback)
            {
                timer.callback();
            }
        }
        else if (event.fileWatch)
        {
            auto entry = watches_.find(event.id);
            if (entry == watches_.end())
            {
                continue;
            }

            // Copy first: the callback may remove this watch.
            auto callback = entry->second.callback;
            if (callback)
            {
                callback(event.fileFlags, event.path);
            }
        }
        else
        {
            auto entry = sources_.find(event.id);
            if (entry == sources_.end())
            {
                continue;
            }

            // Copy first: the callback may remove this source.
            auto callback = entry->second.callback;
            if (callback)
            {
                callback(event.flags);
            }
        }
        ++dispatched;
    }
    return dispatched;
}

int Reactor::pollOnce(int timeoutMs)
{
    if (stopped_.load(std::memory_order_relaxed))
    {
        return 0;
    }

    std::vector<PollEvent> events;
    if (multiplexer_.wait(events, timeoutMs) < 0)
    {
        stopped_.store(true, std::memory_order_relaxed);
        return -1;
    }

    drainTasks();
    return dispatch(events);
}

bool Reactor::run()
{
    running_.store(true, std::memory_order_relaxed);

    bool ok = true;
    while (!stopped_.load(std::memory_order_relaxed))
    {
        if (pollOnce(-1) < 0)
        {
            ok = false;
            break;
        }
    }

    running_.store(false, std::memory_order_relaxed);
    return ok;
}
} // namespace net
