# 架构说明

本文描述 libpipe 的分层、异步 IO 后端、协议实现和测试策略。目标是让读者在不翻遍源码的情况下理解数据流和扩展点。

## 总览

```
                    +----------------------+
                    |  HTTPServer          |
                    |  WSServer            |
                    +----------+-----------+
                               |
                    +----------v-----------+
                    |  AsyncTcpServer      |  单线程事件循环
                    |  Connection 管理     |
                    +----------+-----------+
                               |
              +----------------+----------------+
              |                                 |
     +--------v---------+              +--------v---------+
     | EventPoller      |              | IocpProactor     |
     | (socket 门面)     |              | Windows IOCP     |
     +--------+---------+              +--------+---------+
              |                                 |
     +--------v---------+              +--------v---------+
     | Multiplexer      |              | Winsock + overlapped |
     | desc/timer/wake  |              +----------------------+
     +--------+---------+
              |
     +--------v-------------------+
     | kqueue / epoll / poll / select |
     +------------------------------+
```

- 公共协议层只依赖 `AsyncTcpServer` 的回调接口，不感知具体事件后端。
- 通用回调层 `net::Reactor` 与 socket 门面 `EventPoller` 都建立在 `Multiplexer` 之上。
- socket 平台差异集中在 [include/net/Platform.h](../include/net/Platform.h)：
  `SocketHandle`、`SockLen`、`IoSize`、`kInvalidSocket`、错误码判断等。
- 日志接口在 [include/net/Log.h](../include/net/Log.h)，关键路径（后端选择、监听、连接、协议错误、fatal）
  必定记录；数据面不逐字节打印。

## 异步 IO 层

### Multiplexer（通用多路复用）

[include/net/Multiplexer.h](../include/net/Multiplexer.h) 是通用抽象：描述符就绪 + 定时器 + 路径变更 + 唤醒通道。

```cpp
mux.add(id, handle, EventRead | EventWrite);       // 任意可轮询描述符
mux.addTimer(id, std::chrono::seconds(1), true);   // 重复定时器
mux.addPathWatch(id, "/var/log");                  // 文件/目录变更
mux.wait(events, timeoutMs);                       // 最近定时器限定超时
mux.wake();                                        // 线程安全打断
```

- 描述符：POSIX 上是任意可轮询 fd（socket、pipe、tty……），socket 只是其中一种。
- 定时器：统一由 `wait()` 的截止时间实现，一次性/重复；重复定时器跳过错过周期，避免补发风暴。
- 路径监听：`addPathWatch()` 监听文件或目录，事件以 `PollEvent{ fileWatch, fileFlags, path }` 返回；
  后端分别是 inotify（Linux/Android）、`EVFILT_VNODE`（macOS/iOS）与 `ReadDirectoryChangesW`（Windows）。
- 唤醒：POSIX 非阻塞 `pipe`，Windows 回环 UDP socket 对；`wake()` 从任意线程可调用。
- 事件 id 由调用方选择；原生后端把 id 放进 epoll `data.u64` / kqueue `udata`，无需 fd→id 反查。

后端在构造时按编译目标选择：

| 平台 | 后端 | 说明 |
| --- | --- | --- |
| macOS/BSD | `kqueue` | `EVFILT_READ/EVFILT_WRITE`，`udata` 携带 id |
| iOS | `kqueue` | 与 macOS 相同的 Darwin 路径 |
| Linux | `epoll` | `data.u64` 携带 id，`EPOLLERR/EPOLLHUP/EPOLLRDHUP` 映射为错误/挂断 |
| Android | `epoll` | 与 Linux 相同的路径（`epoll_create1` 需 API 21+） |
| 其他 POSIX | `poll(2)` | 无原生事件队列时使用 |
| Windows | `select(2)` | readiness 路径的兜底，仅支持 socket |
| 显式请求 | `select(2)` | `PollerPreference::Select`，用于测试兜底路径 |

设计约束：

- `apply()` 在 select 后端必须是纯记账：select 每次 `wait()` 根据 `interests_` 重建 fd_set，
  不能调用 kqueue/epoll 的系统调用。
- select 受 `FD_SETSIZE` 限制，超过上限的句柄会被拒绝注册并记录日志。
- 所有后端都把事件归一化为 `EventRead/EventWrite/EventError/EventHangUp`。
- 定时器超时向上取整，保证后端不会在 deadline 之前返回。
- 路径监听在 kqueue 上为每个路径持有一个描述符，打开失败或后端为 select 时 `addPathWatch()` 返回 false。

完整设计见 [MULTIPLEXER.md](MULTIPLEXER.md)。

### Reactor（回调层）

[include/net/Reactor.h](../include/net/Reactor.h) 在 `Multiplexer` 之上提供回调派发：
`add(handle, flags, callback)` 注册任意可轮询句柄，`addTimer()` 注册一次性/重复定时器，
`addPathWatch(path, flags, callback)` 监听文件/目录变化，`post()` 从任意线程投递任务，
`run()/stop()` 驱动循环。它不包含任何 socket 假设，
socket、pipe、tty、设备 fd 都走同一个接口；注册在循环线程进行，`post()/stop()` 线程安全。
回调派发前拷贝回调对象，因此回调内可安全移除自身或其它事件源。

### EventPoller（socket 门面）

[include/net/EventPoller.h](../include/net/EventPoller.h) 保留历史 socket API，内部转发到 `Multiplexer`：
`SocketHandle` 直接映射为事件 id，定时器事件被过滤。`AsyncTcpServer` 与既有测试使用该门面；
需要 pipe、定时器或跨线程唤醒时直接使用 `Multiplexer`，或使用 `Reactor` 获得回调派发。

### IocpProactor（Windows proactor）

[include/net/IocpProactor.h](../include/net/IocpProactor.h) 是低层完成端口封装：

- `postAccept` 使用 `AcceptEx`，`getAcceptAddresses` 解析对端地址。
- `postRead/postWrite` 投递 `WSARecv/WSASend`，调用方负责缓冲生命周期。
- `wait()` 返回一次完成事件；`wake()` 用于跨线程唤醒。
- `AsyncTcpServer::loop()` 优先初始化 IOCP；失败时记录警告并回落到 readiness 循环
  （Windows 上即 select）。

### AsyncTcpServer 事件循环

[include/net/AsyncTcpServer.h](../include/net/AsyncTcpServer.h) 负责：

1. 监听 socket 注册到 poller，`acceptConnections()` 循环接受直到 would-block。
2. 每个连接保存输入/输出缓冲、偏移、关闭标志和最后活跃时间。
3. 读就绪：`recv` 到 would-block/EAGAIN，追加到 `input` 后调用派生类 `onData()`。
4. 写就绪：从 `output` 按偏移发送，处理短写；发送完成后按需关闭。
5. 空闲检查：超过 `idleTimeout` 的连接被关闭。
6. `stop()` 只设置原子标志，循环在 `pollInterval` 内退出并关闭所有连接。

连接生命周期：

```
accept -> onConnectionOpen -> onData* -> (send/backpressure) -> requestClose -> flush -> onConnectionClose
```

`Connection::handleValue` 保留原始描述符，socket 关闭后 `handle()` 仍返回稳定值，
派生类在 `onConnectionClose` 中仍可按句柄清理协议状态。

## HTTP/1.1

### 请求解析（server）

[include/HTTPReqMsgParser.h](../include/HTTPReqMsgParser.h) 是增量解析器：

- 先找 `\r\n\r\n`（兼容 `\n\n`），按行解析请求行与 header。
- 拒绝重复 `Content-Length`、非法 header 名、负数/非数字长度。
- 支持 `Transfer-Encoding: chunked`：增量解析 chunk size/扩展/data/trailer，累计 body 上限；
  同时出现 `Content-Length` 按请求走私拒绝（400），其他 transfer coding 返回 501。
- `parse()` 返回 `Incomplete/Complete/Error`；`msg2req()` 只在 Complete 后消费。
- `takeRemaining()` 返回当前消息之后的数据（chunked 使用记录的消息尾偏移），供流水线或协议切换使用。

`HTTPServer` 在 [src/HTTP/HTTPServer.cpp](../src/HTTP/HTTPServer.cpp) 中：

- 连接状态保存 parser 与 `100-continue` 标记。
- 循环消费可能流水线的多个请求。
- 根据 HTTP 版本与 `Connection` header 决定 keep-alive。
- handler 抛异常时返回 500，不终止事件循环。

### 响应解析（client）

[include/HTTPRecvMsgParser.h](../include/HTTPRecvMsgParser.h) 支持：

- `Content-Length` 定长 body；
- `Transfer-Encoding: chunked`（含扩展和 trailer）；
- 无长度时由调用方 `markEof()` 定界；
- HEAD/1xx/204/304 无 body；
- gzip/x-gzip 响应自动解压（zlib）。

`HTTPClient` 在 [src/HTTP/HTTPClient.cpp](../src/HTTP/HTTPClient.cpp) 中负责建连
（HTTPS 使用 OpenSSL BIO）、设置超时、发送请求、流式读取并解析响应。
默认请求头为 `Connection: close`，调用方可显式改为 keep-alive。

### 消息序列化

[include/HTTPRequest.h](../include/HTTPRequest.h) 与
[include/HTTPResponse.h](../include/HTTPResponse.h)：

- body 方法或非空 body 自动补 `Content-Length`，已显式设置时不重复。
- HEAD 响应序列化时抑制 body，但保留 `Content-Length`。
- 204/304 不输出 body 与自动长度。
- header 写入会拒绝含 CR/LF 的键值，防止响应拆分注入。

### 常用 HTTP 工具

[include/HTTPCommon.h](../include/HTTPCommon.h) 提供大小写无关 header 查找、token 判断与状态短语，以及：

- `parseCookieHeader()`：把 `Cookie` 请求头解析为有序键值对，跳过畸形项；
- `formatSetCookie()`：生成 `Set-Cookie`，拒绝 CR/LF 注入、非法 name/value 与含分号的值。

## WebSocket

[include/WebSocketFrame.h](../include/WebSocketFrame.h) 提供无状态帧编解码：

- 3 种长度编码（7 位、16 位、64 位扩展）；
- 客户端 mask 校验与 XOR 解掩码；
- 控制帧不可分片、payload <= 125；
- 未知 opcode、保留位、超限 payload 均返回错误；
- UTF-8 与 close code 校验。

`WSServer` 在 [src/WebSocket/WSServer.cpp](../src/WebSocket/WSServer.cpp)：

1. 用 `HTTPReqMsgParser` 增量完成握手（校验 GET、Upgrade、Connection、版本 13、key）。
2. 计算 `Sec-WebSocket-Accept` 并返回 101；握手失败返回 4xx/426。
3. 用 `takeRemaining()` 取出握手后紧随的帧数据。
4. 处理分片消息、ping/pong、close，调用 `onOpen/onMessage/onClose/onError`。
5. 协议错误发送 1002/1007/1009 等 close frame 后关闭连接。

## JSON 与 XML

### JSON

- `LexerReader` 一次性载入输入，`JSONLexer` 负责字符串转义、代理对、数字语法与标点。
- `JSONParser` 递归下降构建 `JSObject/JSArray/JSMap/JSString/JSNumber`。
- 严格拒绝前导零、尾随逗号、尾随内容、孤立代理项、控制字符。
- 输出使用 `JSString::escape`，控制字符转 `\u00XX`。

### XML

- `XMLLex` 扫描注释、CDATA、DOCTYPE、处理指令、开始/结束标签与文本。
- `XMLTok` 负责属性解析与实体解码/转义。
- `XMLParser` 用栈构建 `XMLDocument` 树：校验单一根、标签匹配、自闭合；
  HTML 模式允许未闭合标签（无法匹配结束标签时按自闭合处理）。
- `XMLDocument` 提供按 id/标签/class 查询与 pretty print；输出会转义文本和属性。

## 文本与网络协议解析

[src/protocol/](../src/protocol) 收敛与具体应用无关的协议解析，公共头文件位于 `include/` 顶层。
这些解析器面向增量投喂与不可信输入，返回状态/布尔并可选输出错误字符串，不在数据路径抛异常，
行长、名称、嵌套深度、元素数量与缓冲大小均可配置上限。

这些模块与传输解耦：既可直接调用，也可在 `HTTPRequest`/`HTTPResponse` 解析完成后组合
（先按 MediaType 校验，再交给表单/CSV/JSON），或直接驱动 `AsyncTcpServer` 与 `UDPSocket`。
每个模块的语法、限制表、错误规则、组合方式与可运行示例见 [PROTOCOLS.md](PROTOCOLS.md)。

- [TextLineParser.h](../include/TextLineParser.h)：按 CRLF/LF 增量取行；未终止的最后一行在
  `markEof()` 后返回一次，之后为 `End`。
- [IrcMessage.h](../include/IrcMessage.h)：`parseMessage()`/`formatMessage()` 处理可选 prefix、
  命令、middle 参数与 `:trailing`，并拒绝缺命令、非法命令字符等畸形行。
- [RespParser.h](../include/RespParser.h)：Redis RESP2/RESP3 增量解析，覆盖
  `+ - : $ * _ # , ( = ! % ~ >`；只有 `Complete` 后才消费字节，bulk 支持二进制与 `-1` 空值，
  map/set/push 与嵌套聚合共用深度和元素上限。
- [MultipartParser.h](../include/MultipartParser.h)：从 `Content-Type` 提取 boundary，按 RFC 2046
  拆分 part；忽略 preamble/epilogue，展开折行头，保留二进制 body，同时接受 CRLF 与裸 LF。
- [DnsMessage.h](../include/DnsMessage.h)：解析不含 TCP 长度前缀的 DNS 报文；名称解压带越界与
  指针循环校验，解析 A/AAAA/CNAME/NS/PTR/MX/TXT/SOA/SRV，未知类型保留原始 RDATA。
- [SyslogMessage.h](../include/SyslogMessage.h)：解析 RFC 5424（PRI、version、NILVALUE、结构化数据
  的 `\"`/`\\`/`\]` 转义）并回落 RFC 3164（时间戳、host、`TAG[pid]:`）；`format()` 生成两种格式。
- [NtpPacket.h](../include/NtpPacket.h)：48 字节 NTPv3/v4 头编解码（大端/网络序），
  Unix ↔ NTP 1900 纪元换算；校验版本与 mode，短包返回错误。
- [MqttPacket.h](../include/MqttPacket.h)：MQTT 3.1.1 单包编解码；remaining length 变长整数
  （拒绝非最短编码与超过 4 字节）、CONNECT 标志组合校验、PUBLISH topic 与 QoS 规则、
  SUBSCRIBE/UNSUBSCRIBE 主题过滤器通配符校验、UTF-8 校验、未完整时返回 `NeedMore`。
- [MediaType.h](../include/MediaType.h)：解析 `type/subtype; name=value`，支持 quoted-string
  转义与重复参数后者覆盖；`formatMediaType()` 在必要时加引号。
- [FormUrlEncoded.h](../include/FormUrlEncoded.h)：`application/x-www-form-urlencoded` 编解码，
  `+` 与 `%XX`（大写输出）、无序字段列表与数量/大小上限，畸形转义报错。
- [Csv.h](../include/Csv.h)：RFC 4180 CSV，支持引号字段、`""` 转义、字段内换行、UTF-8 BOM
  与 CRLF/LF/CR 记录分隔；输出统一 CRLF 并按需加引号。

## 测试策略

[test/](../test) 使用 GoogleTest，覆盖：

- 纯函数与解析器：字符串、URL、Crypto、JSON、XML、HTTP 消息/解析器（含 chunked）、Cookie、zlib、
  文本行/IRC/RESP/MIME/DNS、Syslog/NTP/MQTT、MediaType/表单/CSV（含二进制、压缩指针与上限路径）。
- 网络：`Multiplexer` 的描述符/pipe/定时器/路径监听/唤醒与 id 映射、`Reactor` 的回调/任务/停止语义、`EventPoller` 门面与强制 select、日志、平台错误辅助。
- 回环集成：HTTP（含 chunked 请求体）、`WSServer + 手写 WebSocket 客户端`
  （握手、文本/二进制回显、ping/pong、close、错误握手）。

运行：

```bash
cmake --build --preset dev
ctest --preset dev --output-on-failure
```

`werror`（库目标 `-Werror`）与 `asan`（ASan/UBSan）预设用于更严格的自检；
安装后可通过 `find_package(libpipe CONFIG REQUIRED)` 消费 `libpipe::libpipe`。

## 已知取舍

- 只实现 HTTP/1.1 与 RFC 6455 核心；无 HTTP/2、WebSocket 扩展/压缩。
- server 不内置 TLS；HTTPS 由 client 通过 OpenSSL 提供。
- 多路复用层在 POSIX 支持任意可轮询 fd；Windows readiness 基于 `select`，仅支持 socket，
  通用 HANDLE 等待尚未接入 IOCP。
- 路径监听：Linux/Android 用 inotify（可报告文件名），macOS/iOS 用 kqueue vnode（只有变更掩码，
  不报告文件名，也不递归监听子目录），Windows 用 `ReadDirectoryChangesW`（非递归）。
  强制 `select` 的 macOS 构建不支持路径监听。
- 定时器为毫秒级，统一由 `wait()` 超时实现（未使用 `timerfd`/`EVFILT_TIMER`）。
- Windows IOCP 路径需要在 Windows 实机做一次运行验证（当前开发环境为 macOS）。
- iOS 使用 Darwin `kqueue`，Android 使用 `epoll`；两条路径与 macOS/Linux 共用实现，
  但需在 Xcode 模拟器/设备与 NDK 模拟器/设备上各跑一遍测试（当前开发环境未安装对应 SDK/NDK）。
- 移动端 OpenSSL 必须交叉编译；Android 没有 iconv，`LIBPIPE_WITH_ICONV=OFF` 时
  `StringEncoder` 始终无效，`convert()` 返回空串。
- `select` 兜底不适合高并发；生产环境使用平台原生后端。
