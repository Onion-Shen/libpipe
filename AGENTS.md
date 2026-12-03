# AGENTS.md

本文件给在此仓库工作的智能体/协作者使用。目标：在保持改动可推送到 `origin/master` 的前提下，持续现代化这个跨平台网络库。

## 项目定位

- C++20、CMake（>= 3.23）、跨平台（macOS / iOS / Linux / Android / Windows）。
- 异步 IO 是通用抽象，目前唯一使用者是 TCP server；不要把它写死成 socket 专用接口。
- 原生后端：macOS/iOS `kqueue`、Linux/Android `epoll`、Windows `IOCP`；readiness 层不可用时按 `kqueue/epoll → poll → select` 回落。
- HTTP/1.1、WebSocket、JSON/XML 解析均提供公共头文件，保持 API 简单、值语义优先。

## 构建与测试

```bash
cmake --preset dev
cmake --build --preset dev
ctest --preset dev --output-on-failure
```

- 新增源文件必须加入根 [CMakeLists.txt](CMakeLists.txt) 的 `libpipe` 源列表。
- 新增测试文件必须加入 [test/CMakeLists.txt](test/CMakeLists.txt)，并保证 `ctest` 全绿。
- 公共头文件放入 `include/` 即由 `FILE_SET HEADERS` 自动收录和安装；源文件不做 glob，必须显式列出。
- 预设：`dev`、`debug`、`release`、`werror`（库目标 `-Werror`）、`asan`（ASan/UBSan）、
  `multi`（Ninja Multi-Config）、`ios`、`android-arm64`；见 `cmake --list-presets`。
  Debug 预设（`dev`/`debug`/`werror`/`asan`）仅用于本地调试与检查；`release` 用于测试与对外发布。
- 移动端交叉编译需要目标平台的 OpenSSL；iOS 通过 `LIBPIPE_OPENSSL_IOS` 指定，Android 通过
  `ANDROID_NDK_HOME` + `LIBPIPE_OPENSSL_ANDROID`。Android 无 iconv，使用 `LIBPIPE_WITH_ICONV=OFF`
  （`StringEncoder` 退化为不可用，`convert()` 返回空串）。
- 测试需要至少覆盖：正常路径、边界条件、错误路径、跨平台可编译。
- 新增协议/内容解析模块时，除单元测试外至少补一条与网络层的组合路径（HTTP 请求/响应、
  `AsyncTcpServer` 字节流或 `UDPSocket`），参考 `test/test_protocol_integration.cpp` 与 `examples/`。
- 涉及 Windows/iOS/Android 的改动在本机无法运行测试时，至少要保证条件编译分支可编译，并在说明中标注未实机验证。
- 代码风格以 `.clang-format` / `.editorconfig` 为准；不要顺手做与任务无关的批量重排。
- 安装与 package config 由 `cmake/libpipeConfig.cmake.in` 生成；改动公开依赖或可见性时同步更新。
- 发布交付物（以“二进制 + 头文件”为主）：在 `build/release` 下执行
  `cpack --config CPackConfig.cmake`；源码包（补充形式）用 `cpack --config CPackSourceConfig.cmake`。
  产物名格式为 `libpipe-<version>-Release-<static|shared>-<system>` 与 `libpipe-<version>-src`。
- 库目标文件名固定为 `libpipe`（`OUTPUT_NAME pipe`），新增公开依赖时同步更新
  `cmake/libpipe.pc.in` 的 `Libs.private` 与 `cmake/libpipeConfig.cmake.in` 的 `find_dependency`；
  改动打包/安装规则后同步更新 [docs/PACKAGING.md](docs/PACKAGING.md)。

## 代码约定

- 使用 C++20（`std::string_view`、`std::filesystem`、`std::optional`、`std::from_chars` 等），不要引入第三方依赖（OpenSSL、zlib、GTest 除外）。
- 所有权：优先值语义与 `std::shared_ptr` 表示共享对象；避免裸 `new/delete` 与全局可变状态。
- 错误处理：解析器在输入错误时抛出 `std::runtime_error`；系统调用失败返回 `bool`/`-1`；网络循环内不向调用者抛异常。
- 网络线程模型：`AsyncTcpServer` 单线程事件循环，回调、`send`、`close` 必须在循环线程调用。
- 关键路径必须记日志（backend 选择、监听/连接、协议错误、fatal error）；不要在每个字节路径上打印日志。
- 公共头文件保持自包含，不泄漏平台私有类型；平台差异用 `include/net/Platform.h` 收敛。
- 避免过度设计：只为当前需求加抽象，不为假想的扩展预留接口。

## 异步 IO 约束

- `Multiplexer` 是通用 readiness 抽象：事件源用调用方自选的 `PollId` 标识，句柄是 `PollHandle`（POSIX fd / Windows SOCKET），支持描述符、一次性/重复定时器与线程安全 `wake()`。
- `EventPoller` 是 `Multiplexer` 之上的 socket 门面（`add/modify/remove/wait`，事件标志 `EventRead/EventWrite/EventError/EventHangUp`）；新增通用事件源请直接用 `Multiplexer`，不要往门面里塞 socket 假设。
- `Reactor` 在 `Multiplexer` 之上提供回调派发与 `post()`：注册类操作只在循环线程，`post()/stop()` 线程安全；派发前拷贝回调，允许回调内增删事件源。
- 路径监听统一走 `addPathWatch`/`removePathWatch`：Linux/Android 共享一个 inotify fd，macOS/iOS 每个路径一个 vnode fd，Windows 每个监听一个工作线程 + `wake()`；不支持的后端返回 false，不要在每个后端里重写事件解析。
- `PollerPreference::Select` 必须强制使用 `select`，用于测试兜底路径；`apply()` 在 select 后端只更新 `interests_`，不得调用 kqueue/epoll 系统调用。
- 定时器超时按最近 deadline 计算并向上取整到毫秒；重复定时器需跳过已错过的 tick，不得连发。
- Windows async 路径使用 `IocpProactor`；IOCP 初始化失败时 `AsyncTcpServer::loop()` 自动回落 readiness 循环。
- 关闭连接时要保证 `Connection::handle()` 在回调期间仍然可识别（已保留 `handleValue`），派生类的 `onConnectionClose` 依赖该稳定的键清理状态。

## 协议与解析器约定

- HTTP 解析器是增量的：`addToCache()` 后反复 `parse()`；只有 `Complete` 后才能消费消息。
- `HTTPReqMsgParser::takeRemaining()` 返回当前消息之后的字节（协议切换/流水线），不要返回整个缓存。
- HTTP 消息序列化必须自动补 `Content-Length`，但不得覆盖调用方显式设置的值，也必须拒绝 CR/LF 注入。
- JSON 字符串输出必须转义（含控制字符）；XML 输出必须转义文本与属性。
- WebSocket 客户端帧必须带 mask；控制帧不可分片且 payload <= 125；close code 必须校验。
- 所有解析器/服务器都有大小上限配置，新增路径不得绕过限制。
- 网络/文本协议解析器（`src/protocol/`：行分帧、IRC、RESP、MIME、DNS、Syslog、NTP、MQTT、
  MediaType、表单、CSV）面向增量与不可信输入，
  返回状态/布尔并可选 error 字符串，不在数据路径抛异常；行长、名称、嵌套、元素数量都必须有上限。
- 新解析器头文件放 `include/`，源文件放 `src/protocol/`，源文件显式加入根 `CMakeLists.txt`，
  测试文件加入 `test/CMakeLists.txt`。

## 文档

- 用户向文档：README.md、docs/ARCHITECTURE.md、docs/PROTOCOLS.md、docs/PACKAGING.md。
- 改动公共 API、构建方式、平台支持时同步更新上述文档；改动打包/安装规则时更新 PACKAGING.md。
- 提交信息使用英文、祈使句，聚焦“为什么”，不要提交构建产物或 IDE 数据库文件。

## 提交与推送

- 不要改写已推送历史，不 force push `master`。
- 提交前运行 `cmake --build --preset dev && ctest --preset dev`，确认工作区只包含预期文件。
- 构建产物统一在 `build/` 下并已被 `.gitignore` 忽略：提交前用 `git status --short` 检查，
  不得 `git add -f build/...`；发现历史遗留的构建文件被跟踪时用 `git rm --cached <path>` 移出索引。
- 发布/验证结束后清理一次性构建树与临时目录（`cmake -E rm -rf build/<preset>`、解压目录、收包日志），
  完整流程见 [docs/PACKAGING.md](docs/PACKAGING.md#清理构建与验证产物)。
- 推送前再次确认目标为 `origin/master`。
