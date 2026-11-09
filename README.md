# libpipe

跨平台的 C++20 网络与协议练习库：异步 TCP server、HTTP/1.1、WebSocket、JSON/XML 解析、压缩与常用工具。

## 特性

- 异步 TCP server：事件循环 + 非阻塞 socket，支持输出缓冲、背压、空闲超时与优雅关闭。
- 多后端事件驱动：
  - macOS/BSD：`kqueue`
  - Linux：`epoll`
  - Windows：`IOCP`（AcceptEx / WSARecv / WSASend），初始化失败时回落到 `select`
  - 其他 POSIX：`poll(2)`
  - 全平台兜底：`select(2)`
- HTTP/1.1：
  - server：keep-alive、流水线请求、`Expect: 100-continue`、HEAD、请求大小限制、错误状态码。
  - client：GET/POST/HEAD、HTTPS（OpenSSL）、gzip 响应解压、chunked 响应。
  - 增量请求/响应解析器，支持流式投喂。
- WebSocket server：RFC 6455 握手、mask 校验、分片、ping/pong、close code、UTF-8 校验、消息大小限制。
- 解析器：JSON（转义、UTF-16 代理对、数字语法校验）与 XML（注释、CDATA、DOCTYPE、实体、属性、查询、打印）。
- 工具：URL 解析、SHA-1/Base64、gzip/zlib、文件系统、编码转换、日志。

## 环境要求

- CMake >= 3.20
- C++20 编译器（Apple Clang / GCC / MSVC 2019+）
- OpenSSL（TLS 与 SHA-1/Base64）
- zlib
- 可选：iconv（非 Windows 编码转换）
- 测试使用 GoogleTest，首次配置时由 CMake `FetchContent` 自动下载

## 构建与测试

```bash
cmake --preset dev          # Debug + Ninja，输出到 build/dev
cmake --build --preset dev
ctest --preset dev          # 109 个单元/集成测试
```

Release：

```bash
cmake --preset release
cmake --build --preset release
ctest --preset release
```

不使用 preset 时：

```bash
cmake -S . -B build -DCMAKE_BUILD_TYPE=Debug
cmake --build build
ctest --test-dir build --output-on-failure
```

Windows 需要安装 Ninja 与 MSVC/LLVM；也可以自行用 Visual Studio generator 配置根目录
[CMakeLists.txt](CMakeLists.txt)。

## 运行示例

```bash
./build/dev/examples/http_server 8080
curl -v http://127.0.0.1:8080/hello

./build/dev/examples/ws_server 9002
# 用任意 WebSocket 客户端连接 ws://127.0.0.1:9002/，发送文本会原样回显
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
include/            公共头文件（net/ 为异步 IO 抽象）
src/net/            socket、事件轮询、IOCP、server 基类、日志
src/HTTP/           HTTPServer、HTTPClient、URL
src/HTTPMsgParser/  请求/响应增量解析与消息序列化
src/WebSocket/      帧编解码与 WSServer
src/json/ src/xml/  JSON/XML lexer、parser、文档模型
src/util/           Crypto、zlib、文件、LexerReader
examples/           http_server、ws_server
test/               GoogleTest 单元测试与回环集成测试
docs/ARCHITECTURE.md 架构与后端说明
```

## 平台与限制

| 平台 | 异步后端 | 兜底 | 状态 |
| --- | --- | --- | --- |
| macOS | kqueue | select | 本机构建、测试通过 |
| Linux | epoll | select / poll | 代码路径完整，建议在 CI/实机跑一遍测试 |
| Windows | IOCP | select | 代码路径完整，需在 Windows 实机验证 |

- 协议聚焦 HTTP/1.1 与 RFC 6455，不包含 HTTP/2、WebSocket 扩展/压缩。
- server 端不支持 chunked 请求体（会返回 501），也不内置 TLS；HTTPS 目前用于 client。
- `select` 兜底受 `FD_SETSIZE` 限制，海量连接请依赖原生后端。
- 解析器会统一设置大小上限，避免不受限的内存增长。

## 文档

- [架构说明](docs/ARCHITECTURE.md)
- [Agent 开发约定](AGENTS.md)

## License

见 [LICENSE](LICENSE)。
