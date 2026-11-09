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
     | kqueue/epoll/    |              | Windows IOCP     |
     | poll/select      |              | AcceptEx/WSARecv |
     +--------+---------+              +--------+---------+
              |                                 |
     +--------v---------+              +--------v---------+
     | 非阻塞 socket 原语 |              | Winsock + overlapped |
     +------------------+              +----------------------+
```

- 公共协议层只依赖 `AsyncTcpServer` 的回调接口，不感知具体事件后端。
- socket 平台差异集中在 [include/net/Platform.h](../include/net/Platform.h)：
  `SocketHandle`、`SockLen`、`IoSize`、`kInvalidSocket`、错误码判断等。
- 日志接口在 [include/net/Log.h](../include/net/Log.h)，关键路径（后端选择、监听、连接、协议错误、fatal）
  必定记录；数据面不逐字节打印。

## 异步 IO 层

### EventPoller（readiness）

[include/net/EventPoller.h](../include/net/EventPoller.h) 是通用的就绪事件抽象：

```cpp
poller.add(handle, EventRead | EventWrite);
poller.modify(handle, EventRead);
poller.remove(handle);
poller.wait(events, timeoutMs);
```

后端在构造时按编译目标选择：

| 平台 | 后端 | 说明 |
| --- | --- | --- |
| macOS/BSD | `kqueue` | `EVFILT_READ/EVFILT_WRITE` |
| Linux | `epoll` | 边注册边更新，`EPOLLERR/EPOLLHUP/EPOLLRDHUP` 映射为错误/挂断 |
| 其他 POSIX | `poll(2)` | 无原生事件队列时使用 |
| Windows | `select(2)` | readiness 路径的兜底 |
| 显式请求 | `select(2)` | `PollerPreference::Select`，用于测试兜底路径 |

设计约束：

- `apply()` 在 select 后端必须是纯记账：select 每次 `wait()` 根据 `interests_` 重建 fd_set，
  不能调用 kqueue/epoll 的系统调用。
- select 受 `FD_SETSIZE` 限制，超过上限的句柄会被拒绝注册并记录日志。
- 所有后端都把事件归一化为 `EventRead/EventWrite/EventError/EventHangUp`。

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
- 只接受 `Transfer-Encoding: identity`；chunked 请求返回 501。
- `parse()` 返回 `Incomplete/Complete/Error`；`msg2req()` 只在 Complete 后消费。
- `takeRemaining()` 返回当前消息之后的数据，供流水线或协议切换使用。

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

## 测试策略

[test/](../test) 使用 GoogleTest，覆盖：

- 纯函数与解析器：字符串、URL、Crypto、JSON、XML、HTTP 消息/解析器、zlib。
- 网络：EventPoller 原生与强制 select 两条路径、日志、平台错误辅助。
- 回环集成：`HTTPServer + HTTPClient`、`WSServer + 手写 WebSocket 客户端`
  （握手、文本/二进制回显、ping/pong、close、错误握手）。

运行：

```bash
cmake --build --preset dev
ctest --preset dev --output-on-failure
```

## 已知取舍

- 只实现 HTTP/1.1 与 RFC 6455 核心；无 HTTP/2、WebSocket 扩展/压缩。
- server 不内置 TLS；HTTPS 由 client 通过 OpenSSL 提供。
- Windows IOCP 路径需要在 Windows 实机做一次运行验证（当前开发环境为 macOS）。
- `select` 兜底不适合高并发；生产环境使用平台原生后端。
