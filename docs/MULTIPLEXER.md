# 多路复用层设计

`net::Multiplexer` 是 libpipe 的通用事件多路复用层。它不把「网络」写死在接口里：
socket 只是一种可轮询描述符，pipe、tty、文件描述符、定时器、文件/目录变更和线程唤醒通道
走同一套 API。

## 目标

- **统一事件源**：描述符就绪、定时器到期、文件/目录变更、跨线程唤醒都通过 `wait()` 返回。
- **后端无关**：调用方不感知 kqueue/epoll/poll/select。
- **可回落**：任何原生后端不可用时回落到 `select`。
- **平台收敛**：平台差异集中在 `include/net/Platform.h` 与 `src/net/Multiplexer.cpp`。

```
                 +-----------------------------+
                 | 协议层 / 业务代码            |
                 | HTTPServer / WSServer / ... |
                 +--------------+--------------+
                                |
                 +--------------v--------------+
                 | AsyncTcpServer              |
                 | (socket 语义)                |
                 +--------------+--------------+
                                |
                 +--------------v--------------+
                 | EventPoller                 |   socket 风格兼容门面
                 | add(handle, flags) / wait() |
                 +--------------+--------------+
                                |
                 +--------------v--------------+
                 | Multiplexer                 |   通用层
                 | 描述符 + 定时器 + 唤醒通道   |
                 +--------------+--------------+
                                |
      +------------+------------+------------+------------+
      |            |            |            |            |
  kqueue       epoll        poll(2)      select(2)     IOCP(独立)
```

`IocpProactor` 是 Windows 上的独立 proactor，不经过 `Multiplexer`；`AsyncTcpServer`
优先使用 IOCP，初始化失败时才回落到 `Multiplexer`（Windows 上为 `select`）。

## 公共 API

```cpp
#include "net/Multiplexer.h"

net::Multiplexer mux;  // PollerPreference::Auto | Select

// 注册描述符：id 由调用方决定，只需唯一
mux.add(42, handle, net::EventRead | net::EventWrite);
mux.modify(42, net::EventRead);
mux.remove(42);

// 定时器
mux.addTimer(7, std::chrono::milliseconds(100));          // 一次性
mux.addTimer(8, std::chrono::seconds(1), true);           // 重复
mux.removeTimer(8);

// 文件/目录变更
mux.addPathWatch(9, "/var/log");                          // 全部变更
mux.addPathWatch(10, "config.ini", net::FileEventModify); // 只看内容修改
mux.removePathWatch(10);

// 等待
std::vector<net::PollEvent> events;
int count = mux.wait(events, 500);  // 超时毫秒；负值表示由最近定时器界定
if (count < 0) { /* fatal */ }

// 跨线程唤醒
mux.wake();
```

### 类型

| 类型 | 含义 |
| --- | --- |
| `PollId` | 调用方选择的事件 id（`uintptr_t`），不要求是 fd |
| `PollHandle` | 原生句柄：POSIX 为 fd，Windows 为 `SOCKET` |
| `PollEvent` | `{ id, handle, flags, timer, fileWatch, fileFlags, path }` |
| `EventFlag` | `EventRead` / `EventWrite` / `EventError` / `EventHangUp` |
| `FileEventFlag` | `FileEventModify` / `Create` / `Delete` / `Rename` / `Attrib`，`FileEventAll` 表示全部 |

`kWakePollId` 保留给内部唤醒通道，调用方不得使用。

## 事件源

### 1. 可轮询描述符

`add(id, handle, flags)` 注册任意可轮询句柄：

- socket（TCP/UDP）；
- pipe / FIFO；
- tty、`/dev` 下的可轮询设备；
- epoll/kqueue 支持的其他 fd（如 Linux `timerfd`、`signalfd`）。

在 POSIX 上，`kqueue`/`epoll`/`poll`/`select` 都以 fd 为单位，因此天然通用。
Windows 的 readiness 后端使用 Winsock `select`，只接受 `SOCKET`；非 socket 的
Windows `HANDLE` 需要 IOCP 或 `WaitForMultipleObjects`，当前未接入（见「限制」）。

### 2. 定时器

定时器不依赖平台原语，统一由 `wait()` 的截止时间计算实现：

- `addTimer(id, delay, repeating)` 记录 `deadline = now + delay`；
- `wait()` 用最近 deadline 限定超时（向上取整，避免提前返回）；
- 到期后返回 `PollEvent{ id, timer = true, flags = EventNone }`；
- 重复定时器从上一个 deadline 推进；若线程被长时间阻塞，会跳过错过的周期而不是补发风暴；
- `removeTimer(id)` 或 `remove(id)` 均可移除。

实现选择统一的 deadline 计算而不是 `EVFILT_TIMER`/`timerfd`，是为了让四个后端在
定时器语义上完全一致，且易于测试。

### 3. 唤醒通道

`wake()` 可被任意线程调用，用来打断 `wait()`：

- POSIX：非阻塞 `pipe()`，写端由 `wake()` 写入，读端在 `wait()` 中排空；
- Windows：回环 UDP socket 对（`select` 不监控非 socket 句柄），写端 `send`，读端 `recv` 排空。

唤醒事件不会出现在返回的 `events` 中；`wait()` 返回 0 表示「被唤醒但没有业务事件」。
`AsyncTcpServer::stop()` 利用该机制立即退出事件循环，而不用等待 `pollInterval`。

### 4. 文件与目录变更

`addPathWatch(id, path, flags)` 把文件或目录注册为事件源，变更以
`PollEvent{ id, fileWatch = true, fileFlags, path }` 返回（`handle` 无效、`flags` 为 `EventNone`）：

- `flags` 是 `FileEventFlag` 掩码；传 `FileEventNone` 等价于 `FileEventAll`。
- 每个路径最多一个监听；`removePathWatch(id)` 或 `remove(id)` 注销。
- 注册与注销是循环线程操作，与 `add()/addTimer()` 一致。
- 目录监听不递归：只报告该目录自身的变化，不包含子目录内容。
- `event.path`：inotify / Windows 报告「监听路径 + 发生变化的相对名字」，kqueue 只能报告
  监听路径本身（vnode 不携带名字）。

后端实现：

| 平台 | 机制 | 说明 |
| --- | --- | --- |
| Linux/Android | `inotify` | 单个 inotify fd 注册到 epoll/select，`wd → PollId` 映射；报告文件名 |
| macOS/iOS | `kqueue EVFILT_VNODE` | 每个路径持有 `O_EVTONLY` 描述符，监听 `NOTE_WRITE/EXTEND/ATTRIB/DELETE/RENAME`，不报告文件名 |
| Windows | `ReadDirectoryChangesW` | 每个监听一个工作线程 + overlapped 事件；结果入队后 `wake()` 唤醒循环 |

`supportsPathWatch()` 在构造后可查询当前后端是否支持：Linux/Android 与 Windows 恒为 true；
macOS/iOS 仅在 `kqueue` 后端为 true（强制 `select` 时为 false）；其他 POSIX 为 false。

## 后端

| 平台 | 后端 | 注册方式 | 返回 id |
| --- | --- | --- | --- |
| macOS/BSD | `kqueue` | `EVFILT_READ/WRITE` | `udata` 携带 `PollId` |
| iOS | `kqueue` | 同 macOS | 同上 |
| Linux | `epoll` | `EPOLL_CTL_ADD/MOD/DEL` | `data.u64` 携带 `PollId` |
| Android | `epoll` | 同 Linux（`epoll_create1` 需 API 21+） | 同上 |
| 其他 POSIX | `poll(2)` | 每次 `wait()` 重建 `pollfd` | 平行数组 |
| 全平台兜底 | `select(2)` | 每次 `wait()` 重建 `fd_set` | 遍历 `interests_` |
| 显式请求 | `select(2)` | `PollerPreference::Select` | 同上 |

约束：

- `select` 后端在 `add/modify` 时只记录兴趣，不调用任何系统调用；`wait()` 时重建集合。
- `select` 受 `FD_SETSIZE` 限制：POSIX 上限是 fd 数值，Windows 上限是同时监控的 socket 数量；超限会被拒绝并记录日志。
- 所有后端都把事件归一化为 `EventRead/EventWrite/EventError/EventHangUp`。
- 原生后端用 `PollId` 作为用户数据，避免 fd→id 反查；`PollId` 需能放进 `uintptr_t`。
- `kWakePollId` 与 `kPathWatchPollId` 是内部保留 id，调用方不得使用。

## 与 TCP server 的关系

`AsyncTcpServer` 继续使用 socket 语义的门面 `EventPoller`：

```cpp
class EventPoller {  // 内部持有 Multiplexer
    bool add(SocketHandle, uint32_t flags);
    bool modify(SocketHandle, uint32_t flags);
    bool remove(SocketHandle);
    int wait(std::vector<IoEvent>&, int timeoutMs);
    bool wake();
};
```

`EventPoller` 把 `SocketHandle` 直接映射为 `PollId`，过滤掉定时器事件。这样：

- 旧代码与测试无需改动；
- 新的通用能力（定时器、pipe、唤醒）通过 `Multiplexer` 直接暴露；
- 协议层不需要感知事件后端。

## Reactor（回调层）

`net::Reactor`（[include/net/Reactor.h](../include/net/Reactor.h)）把 `Multiplexer` 的
「就绪列表」变成用户回调，是 socket、pipe、tty、设备等所有事件源共用的循环：

```cpp
net::Reactor reactor;

// 任意可轮询句柄：socket、pipe、tty……
reactor.add(handle, net::EventRead, [](std::uint32_t flags) { /* 就绪 */ });

// 定时器：一次性或重复
auto timer = reactor.addTimer(std::chrono::seconds(1), true, []() { /* tick */ });

// 文件/目录变更
auto watch = reactor.addPathWatch("/var/log", net::FileEventAll,
                                  [](std::uint32_t flags, const std::string &path) { /* changed */ });

// 任意线程投递任务到循环线程
reactor.post([]() { /* 在循环线程执行 */ });

reactor.run();  // 直到 stop()
```

约定：

- 注册类操作（`add/modify/remove/addTimer/removeTimer/addPathWatch/removePathWatch`）只在循环线程调用；
  `post()`/`stop()` 线程安全，内部通过 `wake()` 打断等待。
- 派发前拷贝回调对象，回调内可安全移除自身或其它事件源；同一批次里后续事件若已注销会被跳过。
- 描述符、定时器与路径监听共享内部 id 命名空间；`addTimer` 返回 `TimerId`，
  一次性定时器触发后自动注销；`addPathWatch` 返回 `WatchId`，持续有效直到显式移除。
- `run()` 在 `stop()` 或致命等待错误后返回；停止后不可重启，需新建实例（与 `AsyncTcpServer` 一致）。

`examples/reactor_demo.cpp` 用同一个循环驱动 500ms 心跳、一次性定时器、POSIX pipe 与
worker 线程投递的任务，可作为非 socket 用法的参考。

## 测试

`test/test_multiplexer.cpp` 覆盖：

- 后端选择与 `PollerPreference::Select` 强制兜底；
- 非法参数、保留 id、描述符/定时器 id 冲突；
- socket 就绪与 `PollId` 映射；
- 非 socket 的 `pipe` 就绪（POSIX）；
- 一次性 / 重复 / 无限等待下的定时器；
- 文件修改、目录变化、移除监听后不再上报、非法/冲突 id；
- macOS 强制 `select` 时拒绝路径监听；
- 跨线程 `wake()`、唤醒在 `wait()` 之前到达；
- `EventPoller` 门面的 `wake()`。

`test/test_reactor.cpp` 覆盖：

- 定时器的回调派发：一次性只触发一次、重复定时器注销、回调内自移除；
- pipe 读/写就绪（POSIX）与 socket 就绪；
- 路径监听回调（文件修改）与 `removePathWatch`；
- `post()` 在循环线程执行、`stop()` 从任意线程或回调内结束 `run()`。

## 限制

- Windows readiness 仅支持 socket（`select`）；通用 HANDLE 等待未接入 IOCP。
- 路径监听不递归；kqueue 后端不报告变化文件名，inotify/Windows 会报告。
- kqueue 后端每个路径持有一个描述符；inotify 后端共用一个 fd；Windows 每个监听一个工作线程。
- 定时器精度为毫秒级，受调度与后端超时粒度影响。
- `PollId` 由调用方保证唯一，描述符、定时器与路径监听共用 id 命名空间。
- `select` 后端不适合海量连接，生产环境请使用原生后端。
