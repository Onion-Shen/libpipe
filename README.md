# libpipe

跨平台的 C++20 网络与协议练习库：异步 TCP server、HTTP/1.1、WebSocket、JSON/XML 解析、压缩与常用工具。

## 特性

- 通用多路复用层（`net::Multiplexer`）：统一监控任意可轮询描述符（socket、pipe、tty 等）、
  一次性/重复定时器、文件与目录变更，并内置跨线程唤醒通道；socket 只是其中一种事件源。
  `net::EventPoller` 保留为 socket 风格的兼容门面。
- 文件/目录变更监听：Linux/Android `inotify`、macOS/iOS `kqueue EVFILT_VNODE`、
  Windows `ReadDirectoryChangesW`；通过 `Multiplexer::addPathWatch` 或
  `Reactor::addPathWatch` 注册，事件与定时器、描述符一起从同一个循环返回。
- 回调式 `net::Reactor`：在 `Multiplexer` 之上把描述符就绪、定时器、路径变更与跨线程任务派发为回调，
  同一套循环可驱动 socket、pipe、tty、文件监听等任意事件源，而不局限于网络。
- 异步 TCP server：事件循环 + 非阻塞 socket，支持输出缓冲、背压、空闲超时与即时优雅关闭（唤醒等待）。
- 多后端事件驱动：
  - macOS/BSD：`kqueue`
  - iOS：`kqueue`（Darwin 路径），失败时回落 `select`
  - Linux：`epoll`
  - Android：`epoll`（Linux 路径），失败时回落 `select`
  - Windows：`IOCP`（AcceptEx / WSARecv / WSASend），初始化失败时回落到 `select`
  - 其他 POSIX：`poll(2)`
  - 全平台兜底：`select(2)`
- HTTP/1.1：
  - server：keep-alive、流水线请求、`Expect: 100-continue`、HEAD、请求大小限制、错误状态码、
    **chunked 请求体**（含扩展与 trailer，拒绝 `Content-Length` 与 `Transfer-Encoding` 同时出现）。
  - client：GET/POST/HEAD、HTTPS（OpenSSL）、gzip 响应解压、chunked 响应。
  - 增量请求/响应解析器，支持流式投喂。
- WebSocket server：RFC 6455 握手、mask 校验、分片、ping/pong、close code、UTF-8 校验、消息大小限制。
- 解析器：JSON（转义、UTF-16 代理对、数字语法校验）与 XML（注释、CDATA、DOCTYPE、实体、属性、查询、打印）。
- 文本/网络协议解析（`src/protocol/`）：
  - 通用按行分帧（CRLF/LF、增量投喂、EOF 收尾、行长与缓冲上限）；
  - IRC 消息解析与格式化；
  - Redis RESP2/RESP3 增量解析（简单/错误/整数/bulk/数组/映射/集合/推送等，二进制安全）；
  - MIME multipart 边界提取与 part 拆解（头字段、二进制 body、数量/大小上限）；
  - DNS 报文解析（名称压缩、A/AAAA/CNAME/NS/PTR/MX/TXT/SOA/SRV，未知类型保留原始 RDATA）；
  - Syslog RFC 5424 / 3164 解析与格式化（PRI、结构化数据转义、NILVALUE）；
  - NTPv3/v4 48 字节报文编解码与 Unix/NTP 纪元换算；
  - MQTT 3.1.1 报文编解码（CONNECT/CONNACK/PUBLISH/ACK/SUBSCRIBE/SUBACK/PING/DISCONNECT，
    remaining length 变长编码、主题过滤器校验、增量解析）；
  - 内容格式：MediaType（参数、引号转义）、`application/x-www-form-urlencoded` 表单编解码、
    RFC 4180 CSV 解析与输出。
- 工具：URL 解析、HTTP Cookie 解析/生成、SHA-1/Base64、gzip/zlib、文件系统、编码转换、日志。

## 环境要求

- CMake >= 3.23（支持 CMakePresets v3、`FILE_SET HEADERS` 与可安装的 package config）
- C++20 编译器（Apple Clang / GCC / MSVC 2019+）
- OpenSSL（TLS 与 SHA-1/Base64）；移动端需按目标平台自行交叉编译
- zlib（iOS SDK 与 Android NDK 均已提供）
- 可选：iconv（非 Windows 编码转换；Android 无 iconv 时 `StringEncoder` 自动退化为不可用）
- iOS：Xcode 15+、iOS 13+ SDK；Android：NDK r26+、API 24+
- 测试使用 GoogleTest，首次配置时由 CMake `FetchContent` 自动下载

## 构建与测试

```bash
cmake --preset dev          # Debug + Ninja，输出到 build/dev
cmake --build --preset dev
ctest --preset dev          # 全部单元/集成测试
```

其他预设：

| 预设 | 用途 |
| --- | --- |
| `dev` | Debug（本地调试，默认） |
| `debug` | Debug 别名（本地调试，输出到 `build/debug`） |
| `release` | Release（本地测试 + 对外发布，含测试与示例） |
| `werror` | Debug + `-Werror`（库目标） |
| `asan` | Debug + AddressSanitizer / UndefinedBehaviorSanitizer |
| `multi` | Ninja Multi-Config，一个构建树切换 Debug/Release |
| `ios` | iOS arm64 静态库（设备 SDK，关闭测试/示例） |
| `android-arm64` | Android arm64-v8a（NDK，关闭测试/示例） |

```bash
cmake --preset werror && cmake --build --preset werror && ctest --preset werror
cmake --preset asan   && cmake --build --preset asan   && ctest --preset asan
cmake --preset multi  && cmake --build --preset multi-debug && ctest --preset multi-debug
```

构建产物统一在 `build/<preset>/` 下，已被 `.gitignore` 忽略；提交前用 `git status --short` 确认没有
`build/` 内容。发布或验证结束后可用 `cmake -E rm -rf build/<preset>` 清理不再需要的构建树。

### iOS 与 Android

移动端需要为目标平台准备的 OpenSSL：

```bash
# iOS：需要 Xcode 与 iOS 版 OpenSSL
export LIBPIPE_OPENSSL_IOS=/path/to/openssl-ios
cmake --preset ios
cmake --build --preset ios

# Android：需要 NDK 与对应 ABI 的 OpenSSL
export ANDROID_NDK_HOME=$HOME/Library/Android/sdk/ndk/26.1.10909125
export LIBPIPE_OPENSSL_ANDROID=/path/to/openssl-android
cmake --preset android-arm64
cmake --build --preset android-arm64
```

- 预设默认关闭 `LIBPIPE_BUILD_TESTS` / `LIBPIPE_BUILD_EXAMPLES`；测试需在模拟器/设备环境单独构建。
- iOS 模拟器可用 `-DCMAKE_OSX_SYSROOT=iphonesimulator -DCMAKE_OSX_ARCHITECTURES=x86_64`（Apple Silicon 用 `arm64`）。
- Android 其他 ABI：改用 `-DANDROID_ABI=armeabi-v7a` / `x86_64`；`ANDROID_PLATFORM` 最低 24。
- Android 没有 iconv，预设设置 `LIBPIPE_WITH_ICONV=OFF`，`StringEncoder::valid()` 返回 false。

不使用 preset 时：

```bash
cmake -S . -B build -DCMAKE_BUILD_TYPE=Debug
cmake --build build
ctest --test-dir build --output-on-failure
```

Windows 需要安装 Ninja 与 MSVC/LLVM；也可以自行用 Visual Studio generator 配置根目录
[CMakeLists.txt](CMakeLists.txt)。

## 安装与消费

```bash
cmake --install build/dev --prefix /path/to/prefix
```

```cmake
find_package(libpipe CONFIG REQUIRED)
target_link_libraries(app PRIVATE libpipe::libpipe)
```

安装规则导出 `libpipe::libpipe`、公共头文件（`FILE_SET HEADERS`）、
`libpipeConfig.cmake` / `libpipeConfigVersion.cmake` 与 pkg-config 文件；`find_dependency`
会自动解析 OpenSSL、zlib、Threads 与可选 iconv。库文件名固定为 `libpipe`（而非 `liblibpipe`），
与 `.pc` 中的 `-lpipe` 一致。

不使用 CMake 时：

```bash
export PKG_CONFIG_PATH=/path/to/prefix/lib/pkgconfig
c++ -std=c++20 $(pkg-config --cflags libpipe) app.cpp $(pkg-config --static --libs libpipe)
```

## 对外发布（二进制 + 头文件 / 源码）

`release` 环境同时用于跑测试和生成交付物；对外发布以**二进制 + 头文件**为主，源码包作为
可从零构建的补充形式。两者都基于同一棵安装树：

```bash
cmake --preset release
cmake --build --preset release
ctest --preset release

# 主要交付物：二进制 + 头文件（另含 CMake package config、pkg-config、文档与许可证）
cd build/release && cpack --config CPackConfig.cmake

# 可选：完整源码包（排除 build/、.git/ 等）
cpack --config CPackSourceConfig.cmake
```

产物：

```
libpipe-0.3.0-Release-static-Darwin.tar.gz   # include/ + lib/ + CMake/pc 元数据 + 文档
libpipe-0.3.0-src.tar.gz                     # 可独立构建的源码
```

Debug 构建（`dev` / `debug` / `werror` / `asan`）只用于本地调试与检查，不作为对外交付物。

解压二进制包后 `libpipeConfig.cmake` 与 `libpipe.pc` 都基于相对路径定位，可直接
`-DCMAKE_PREFIX_PATH` 或 `PKG_CONFIG_PATH` 指向解压目录使用。默认构建静态库，需要动态库时加
`-DLIBPIPE_BUILD_SHARED=ON`，包名中的 `static` 会变为 `shared`。详细流程、共享库导出与跨平台
说明见 [打包与发布](docs/PACKAGING.md)。

## IDE 与编辑器

- VS Code：推荐 CMake Tools + C/C++ + CodeLLDB，`.vscode/` 已配置预设、任务与调试目标；
  IntelliSense 直接读取 `build/dev/compile_commands.json`。
- `.editorconfig`：统一 UTF-8 / LF / 4 空格 / 去尾随空格。
- `.clang-format`：Allman 大括号、4 空格、120 列，与现有代码风格一致。

## 运行示例

```bash
./build/dev/examples/http_server 8080
curl -v http://127.0.0.1:8080/hello

./build/dev/examples/ws_server 9002
# 用任意 WebSocket 客户端连接 ws://127.0.0.1:9002/，发送文本会原样回显

./build/dev/examples/reactor_demo
# 演示 pipe + 定时器 + 跨线程任务共享同一个事件循环

./build/dev/examples/http_protocol_server 8080
curl -s http://127.0.0.1:8080/report                          # text/csv
curl -s -H 'Accept: application/json' http://127.0.0.1:8080/report
curl -s -X POST -H 'Content-Type: application/x-www-form-urlencoded' \
     --data 'name=Alice+Smith&city=New+York' http://127.0.0.1:8080/submit
./build/dev/examples/http_client_demo http://127.0.0.1:8080/report application/json

./build/dev/examples/ntp_client pool.ntp.org                  # UDP + NTP 偏差/时延
./build/dev/examples/mqtt_tcp_server 1883                     # TCP + MQTT 最小 broker
./build/dev/examples/syslog_demo 127.0.0.1 514                # UDP + Syslog
```

## 快速上手

### HTTP server

```cpp
#include "HTTPServer.h"

net::ServerOptions options;
options.bindAddress = "0.0.0.0";

HTTPServer server(8080, options);
server.loop([](HTTPRequest &request, HTTPResponse &response) {
    response.setContentType("text/plain; charset=utf-8");
    response.setBody("hello " + request.path);
});
```

### HTTP client

```cpp
#include "HTTPClient.h"

HTTPClient client("https://example.com/api", HTTPMethod::POST);
client.setRequestBody(R"({"name":"libpipe"})");
client.setRequestHeader("Content-Type", "application/json");

if (auto response = client.request()) {
    // response->statusCode / response->body / response->header
}
```

### WebSocket server

```cpp
#include "WSServer.h"

WSServer server(9002);
server.onMessage = [&server](WSServer::Connection &connection, WSMessage &message) {
    server.sendText(connection, message.data);
};
server.loop();
```

### 通用多路复用

```cpp
#include "net/Multiplexer.h"

net::Multiplexer mux;                            // 自动选择 epoll/kqueue/poll/select
mux.add(1, descriptor, net::EventRead);          // 任意可轮询描述符：socket、pipe……
mux.addTimer(2, std::chrono::seconds(1), true);  // 1s 重复定时器

std::vector<net::PollEvent> events;
while (running) {
    if (mux.wait(events, -1) < 0) break;         // 最近定时器会自动限定等待时长
    for (const auto &event : events) {
        if (event.timer) { /* 定时器到期 */ }
        else if (event.id == 1) { /* descriptor 可读 */ }
    }
}
// 另一线程可调用 mux.wake() 立即打断 wait()
```

### 回调式事件循环（Reactor）

```cpp
#include "net/Reactor.h"

net::Reactor reactor;

// socket、pipe、tty 等任何可轮询句柄都走同一个接口
reactor.add(readEnd, net::EventRead, [](std::uint32_t flags) {
    // flags 含 EventRead / EventWrite / EventError / EventHangUp
});

auto timer = reactor.addTimer(std::chrono::seconds(1), true, []() {
    // 每秒钟执行一次
});

auto watch = reactor.addPathWatch("/var/log", net::FileEventAll,
                                  [](std::uint32_t flags, const std::string &path) {
                                      // flags 含 FileEventModify/Create/Delete/Rename/Attrib
                                  });

// 任意线程都可把任务投递到循环线程执行
std::thread([&reactor]() {
    reactor.post([]() { /* 在事件循环线程执行 */ });
}).detach();

reactor.run();        // 直到 stop()；定时器、pipe、socket、任务统一调度
```

### 协议解析

```cpp
#include "Csv.h"
#include "DnsMessage.h"
#include "FormUrlEncoded.h"
#include "IrcMessage.h"
#include "MediaType.h"
#include "MqttPacket.h"
#include "MultipartParser.h"
#include "NtpPacket.h"
#include "RespParser.h"
#include "SyslogMessage.h"
#include "TextLineParser.h"

textproto::LineParser lines;                 // 任意分块投喂，按 CRLF/LF 取行
lines.addToCache("PING :hello\r\n");

irc::Message ircMessage;                     // 解析单行 IRC 消息
irc::parseMessage(":nick PRIVMSG #c :hi", ircMessage);

resp::Parser redis;                          // RESP2/RESP3 增量解析
redis.addToCache("*1\r\n$4\r\nPING\r\n");

std::vector<mime::Part> parts;               // MIME multipart 拆解
mime::parseMultipartContent("multipart/form-data; boundary=b", body, parts);

dns::Message dnsMessage;                     // DNS 报文（不含 TCP 长度前缀）
dns::parseMessage(payload, dnsMessage);

syslog::Message syslogMessage;               // RFC 5424，或回落 RFC 3164
syslog::parse("<34>1 - host app - - - hello", syslogMessage);

mqtt::Packet mqttPacket;                     // MQTT 3.1.1 单包解析
std::size_t consumed = 0;
mqtt::parse(bytes, mqttPacket, consumed);    // NeedMore 时继续追加字节

ntp::Packet ntpPacket;                       // NTP 48 字节头
ntp::parse(payload, ntp::kPacketSize, ntpPacket);

mime::MediaType media;                       // Content-Type / Content-Disposition 值
mime::parseMediaType("text/html; charset=utf-8", media);

std::vector<wwwform::Field> form;            // x-www-form-urlencoded
wwwform::parse("name=Alice+Smith&city=Paris", form);

std::vector<std::vector<std::string>> rows;  // RFC 4180 CSV
csv::parse("name,age\r\nAlice,30\r\n", rows);
```

所有解析器都接受不可信输入：失败的输入返回错误状态/`false`，并通过 `error` 输出原因。
MQTT、NTP、Syslog 只提供报文编解码，不包含连接管理、时钟同步或 UDP 传输。

这些模块既可单独调用，也能挂到现有网络层：HTTP 请求体先按 `Content-Type`（MediaType）校验再交给
表单/CSV 解析，HTTP 响应在 `HTTPClient` 返回后按媒体类型分派给 JSON/CSV，MQTT 基于
`AsyncTcpServer::Connection::input` 增量解析，NTP/Syslog 通过 `UDPSocket` 收发。可运行示例与代码片段见
[与网络层组合](docs/PROTOCOLS.md#与网络层组合)。

### 日志

```cpp
#include "net/Log.h"

net::setLogLevel(net::LogLevel::Debug);
net::setLogSink([](net::LogLevel level, std::string_view message) {
    // 接入自己的日志系统
});
```

## 目录结构

```
include/            公共头文件（net/ 为异步 IO 抽象：Multiplexer/EventPoller/IOCP）
src/net/            socket、通用多路复用、Reactor、事件轮询、IOCP、server 基类、日志
src/HTTP/           HTTPServer、HTTPClient、URL
src/HTTPMsgParser/  请求/响应增量解析与消息序列化
src/WebSocket/      帧编解码与 WSServer
src/json/ src/xml/  JSON/XML lexer、parser、文档模型
src/protocol/       文本/网络协议解析（行分帧、IRC、RESP、MIME、DNS、Syslog、NTP、MQTT、MediaType、表单、CSV）
src/util/           Crypto、zlib、文件、LexerReader
cmake/              安装用 package config 模板
examples/           http_server、ws_server、reactor_demo、http_protocol_server、
                    http_client_demo、ntp_client、mqtt_tcp_server、syslog_demo
test/               GoogleTest 单元测试与回环集成测试
docs/ARCHITECTURE.md 架构与后端说明
docs/PROTOCOLS.md    协议与内容格式解析说明
docs/PACKAGING.md    构建变体与源码/二进制发布说明
.vscode/            CMake 预设驱动的构建/测试/调试配置
```

## 平台与限制

| 平台 | 异步后端 | 兜底 | 状态 |
| --- | --- | --- | --- |
| macOS | kqueue | select | 本机构建、测试通过 |
| Linux | epoll | select | 代码路径完整，建议在 CI/实机跑一遍测试 |
| iOS | kqueue | select | 代码路径完整，需在 Xcode/模拟器/设备验证 |
| Android | epoll | select | 代码路径完整，需在 NDK/模拟器/设备验证 |
| Windows | IOCP | select | 代码路径完整，需在 Windows 实机验证 |

- 协议聚焦 HTTP/1.1 与 RFC 6455，不包含 HTTP/2、WebSocket 扩展/压缩。
- server 端支持 `Transfer-Encoding: chunked` 请求体；其他 transfer coding 返回 501，
  `Content-Length` 与 `Transfer-Encoding` 同时出现按请求走私拒绝（400）。server 不内置 TLS；HTTPS 目前用于 client。
- 多路复用层：POSIX 后端（epoll/kqueue/poll/select）可监控任意可轮询 fd（socket、pipe、tty 等）；
  iOS 走 Darwin `kqueue`，Android 走 Linux `epoll`。Windows 的 readiness 后端基于 `select`，仅支持 socket。
  定时器与唤醒通道在所有平台可用，Windows 通用 HANDLE 等待尚未接入 IOCP。
- 路径监听：Linux/Android 使用 inotify，macOS/iOS 使用 kqueue vnode，Windows 使用
  `ReadDirectoryChangesW`；均不递归监听子目录。kqueue 只报告变更掩码、不报告文件名；
  macOS 强制 `select` 后端（`PollerPreference::Select`）不支持路径监听。
- iOS/Android 的 OpenSSL 需交叉编译；Android 无 iconv，编码转换不可用（`StringEncoder::valid() == false`）。
- `select` 兜底受 `FD_SETSIZE` 限制，海量连接请依赖原生后端。
- 解析器会统一设置大小上限，避免不受限的内存增长。

## 文档

- [架构说明](docs/ARCHITECTURE.md)
- [多路复用层设计](docs/MULTIPLEXER.md)
- [协议与内容格式解析](docs/PROTOCOLS.md)
- [构建与发布](docs/PACKAGING.md)
- [Agent 开发约定](AGENTS.md)

## License

见 [LICENSE](LICENSE)。
