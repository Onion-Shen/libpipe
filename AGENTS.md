# AGENTS.md

本文件给在此仓库工作的智能体/协作者使用。目标：在保持改动可推送到 `origin/master` 的前提下，持续现代化这个跨平台网络库。

## 项目定位

- C++20、CMake（>= 3.20）、跨平台（macOS / Linux / Windows）。
- 异步 IO 是通用抽象，目前唯一使用者是 TCP server；不要把它写死成 socket 专用接口。
- 原生后端：macOS `kqueue`、Linux `epoll`、Windows `IOCP`；任何异步后端不可用时必须能回落 `select`。
- HTTP/1.1、WebSocket、JSON/XML 解析均提供公共头文件，保持 API 简单、值语义优先。

## 构建与测试

```bash
cmake --preset dev
cmake --build --preset dev
ctest --preset dev --output-on-failure
```

- 新增源文件必须加入根 [CMakeLists.txt](CMakeLists.txt) 的 `libpipe` 源列表。
- 新增测试文件必须加入 [test/CMakeLists.txt](test/CMakeLists.txt)，并保证 `ctest` 全绿。
- 测试需要至少覆盖：正常路径、边界条件、错误路径、跨平台可编译。
- 涉及 Windows 的改动在本机无法运行测试时，至少要保证条件编译分支可编译，并在说明中标注未实机验证。

## 代码约定

- 使用 C++20（`std::string_view`、`std::filesystem`、`std::optional`、`std::from_chars` 等），不要引入第三方依赖（OpenSSL、zlib、GTest 除外）。
- 所有权：优先值语义与 `std::shared_ptr` 表示共享对象；避免裸 `new/delete` 与全局可变状态。
- 错误处理：解析器在输入错误时抛出 `std::runtime_error`；系统调用失败返回 `bool`/`-1`；网络循环内不向调用者抛异常。
- 网络线程模型：`AsyncTcpServer` 单线程事件循环，回调、`send`、`close` 必须在循环线程调用。
- 关键路径必须记日志（backend 选择、监听/连接、协议错误、fatal error）；不要在每个字节路径上打印日志。
- 公共头文件保持自包含，不泄漏平台私有类型；平台差异用 `include/net/Platform.h` 收敛。
- 避免过度设计：只为当前需求加抽象，不为假想的扩展预留接口。

## 异步 IO 约束

- `EventPoller` 是 readiness 抽象：`add/modify/remove/wait`，事件标志 `EventRead/EventWrite/EventError/EventHangUp`。
- `PollerPreference::Select` 必须强制使用 `select`，用于测试兜底路径；`apply()` 在 select 后端只更新 `interests_`，不得调用 kqueue/epoll 系统调用。
- Windows async 路径使用 `IocpProactor`；IOCP 初始化失败时 `AsyncTcpServer::loop()` 自动回落 readiness 循环。
- 关闭连接时要保证 `Connection::handle()` 在回调期间仍然可识别（已保留 `handleValue`），派生类的 `onConnectionClose` 依赖该稳定的键清理状态。

## 协议与解析器约定

- HTTP 解析器是增量的：`addToCache()` 后反复 `parse()`；只有 `Complete` 后才能消费消息。
- `HTTPReqMsgParser::takeRemaining()` 返回当前消息之后的字节（协议切换/流水线），不要返回整个缓存。
- HTTP 消息序列化必须自动补 `Content-Length`，但不得覆盖调用方显式设置的值，也必须拒绝 CR/LF 注入。
- JSON 字符串输出必须转义（含控制字符）；XML 输出必须转义文本与属性。
- WebSocket 客户端帧必须带 mask；控制帧不可分片且 payload <= 125；close code 必须校验。
- 所有解析器/服务器都有大小上限配置，新增路径不得绕过限制。

## 文档

- 用户向文档：README.md、docs/ARCHITECTURE.md。
- 改动公共 API、构建方式、平台支持时同步更新上述文档。
- 提交信息使用英文、祈使句，聚焦“为什么”，不要提交构建产物或 IDE 数据库文件。

## 提交与推送

- 不要改写已推送历史，不 force push `master`。
- 提交前运行 `cmake --build --preset dev && ctest --preset dev`，确认工作区只包含预期文件。
- 推送前再次确认目标为 `origin/master`。
