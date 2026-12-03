# 协议与内容格式解析

本页说明 `src/protocol/` 下的通用解析模块：它们与具体应用解耦，只负责字节 ↔ 结构体转换，
供 HTTP/WebSocket/自定义服务端在处理不可信输入时复用。

| 模块 | 头文件 | 源文件 | 方向 |
| --- | --- | --- | --- |
| 文本行分帧 | [TextLineParser.h](../include/TextLineParser.h) | `src/protocol/TextLineParser.cpp` | 解析 |
| IRC 消息 | [IrcMessage.h](../include/IrcMessage.h) | `src/protocol/IrcMessage.cpp` | 解析/输出 |
| Redis RESP2/RESP3 | [RespParser.h](../include/RespParser.h) | `src/protocol/RespParser.cpp` | 增量解析 |
| MIME multipart | [MultipartParser.h](../include/MultipartParser.h) | `src/protocol/MultipartParser.cpp` | 解析 |
| DNS | [DnsMessage.h](../include/DnsMessage.h) | `src/protocol/DnsMessage.cpp` | 解析 |
| Syslog | [SyslogMessage.h](../include/SyslogMessage.h) | `src/protocol/SyslogMessage.cpp` | 解析/输出 |
| NTP | [NtpPacket.h](../include/NtpPacket.h) | `src/protocol/NtpPacket.cpp` | 编解码 |
| MQTT 3.1.1 | [MqttPacket.h](../include/MqttPacket.h) | `src/protocol/MqttPacket.cpp` | 增量解析/输出 |
| MediaType | [MediaType.h](../include/MediaType.h) | `src/protocol/MediaType.cpp` | 解析/输出 |
| 表单 | [FormUrlEncoded.h](../include/FormUrlEncoded.h) | `src/protocol/FormUrlEncoded.cpp` | 编解码 |
| CSV | [Csv.h](../include/Csv.h) | `src/protocol/Csv.cpp` | 解析/输出 |

## 通用约定

- **不抛异常**：解析失败返回 `false`（或 `Status::Error`），并通过可选的 `std::string *error`
  输出简短原因；数据路径不依赖异常。
- **显式上限**：每个模块都有 `Limits` 结构，默认值面向公网输入；新增路径不得绕过限制。
- **失败不返回半成品**：`parse*` 出错时会清空输出容器，调用方无需判断部分结果。
- **二进制安全**：表单值、MQTT payload/password、MIME body 等按字节保存，只有协议声明为
  UTF-8 的字段才做编码校验。
- **字节序**：网络协议统一在编解码层处理大端序，结构体字段始终是主机字节序。

---

## MediaType（`mime`）

解析 HTTP 的 `Content-Type` / `Content-Disposition` 值：

```
type "/" subtype *( OWS ";" OWS name "=" ( token / quoted-string ) )
```

- `type`、`subtype` 与参数名统一转小写（RFC 7231 大小写不敏感）；参数值保留原始大小写，
  因为 boundary、filename 等可能区分大小写。
- 支持 quoted-string 的反斜杠转义与 HTAB；CR/LF 等控制字符被拒绝（防头注入）。
- 重复参数采用 **后者覆盖**，与常见 HTTP 栈一致。
- 非法输入：缺少 `/`、空 token、参数缺少 `=`、未闭合引号、尾随多余字符。

```cpp
mime::MediaType media;
if (mime::parseMediaType("Text/HTML; charset=\"utf-8\"; boundary=abc", media))
{
    media.type;                 // "text"
    media.parameter("CHARSET"); // "utf-8"（查找不区分大小写）
}
auto header = mime::formatMediaType(media); // 必要时自动加引号
```

| 限制 | 默认值 | 含义 |
| --- | --- | --- |
| `maxLength` | 8192 | 整个输入长度 |
| `maxParameters` | 64 | 去重后的参数数量 |
| `maxTokenBytes` | 512 | 单个 type/subtype/参数名/值 |

## 表单（`wwwform`）

`application/x-www-form-urlencoded` 编解码，遵循 WHATWG 语义：

- `+` 解码为空格，`%XX` 解码为单个字节；`%` 后不是两位十六进制时**报错**，不静默保留。
- 编码时字母数字与 `*-._` 原样输出，其余字节输出大写 `%XX`；空格可编码为 `+` 或 `%20`。
- `parse()` 按 `&` 分对、按第一个 `=` 分名值；没有 `=` 表示空值；完全空的对（`&&`、末尾 `&`）
  被跳过；`a=`、`=b` 分别产生空值、空名。顺序与重复名保留。
- 解码按字节处理，不校验 UTF-8，适合任意二进制字段。

```cpp
std::vector<wwwform::Field> fields;
wwwform::parse("name=Alice+Smith&tag=a%26b", fields);
auto body = wwwform::encode(fields); // "name=Alice+Smith&tag=a%26b"
```

| 限制 | 默认值 | 作用位置 |
| --- | --- | --- |
| `maxPairs` | 1024 | 字段数量 |
| `maxNameBytes` | 4096 | 解码后的名字 |
| `maxValueBytes` | 1 MiB | 解码后的值 |
| `maxBodyBytes` | 16 MiB | 原始输入 |

## CSV（`csv`）

RFC 4180 风格的实用子集：

- 逗号分隔，CRLF / LF / 单独 CR 都可作为记录结束；引号字段可包含逗号与换行，`""` 表示字面引号。
- 文档开头的 UTF-8 BOM 被跳过；完全空行被忽略；末尾换行不会多产生一行。
- 闭合引号后只允许分隔符或记录结束，否则报错；未加引号字段中出现 `"` 视为损坏输入。
- 行可以不等宽，解析与输出都不做补齐。
- `format()` 仅在字段包含 `,`、`"`、CR 或 LF 时加引号，记录分隔符固定为 CRLF。

```cpp
std::vector<std::vector<std::string>> rows;
csv::parse("name,note\r\nAlice,\"a,b\"\r\n", rows); // {{"name","note"},{"Alice","a,b"}}
auto text = csv::format(rows);                       // 可被 parse 还原
```

| 限制 | 默认值 |
| --- | --- |
| `maxRows` | 100000 |
| `maxColumns` | 4096 |
| `maxFieldBytes` | 1 MiB（解码后） |
| `maxTextBytes` | 64 MiB |

## Syslog（`syslog`）

同一结构体承载两种格式，`Message::rfc5424` 区分来源：

- **RFC 5424**：`<PRI>1 SP TIMESTAMP SP HOSTNAME SP APP-NAME SP PROCID SP MSGID SP SD [SP MSG]`。
  NILVALUE `-` 解析为空字符串；结构化数据支持 `\"`、`\\`、`\]` 三种转义，其他转义视为错误。
- **RFC 3164**：`<PRI>Mmm dd hh:mm:ss HOST TAG[pid]: MSG`。`TAG` 填入 `appName`，`[pid]` 填入
  `procId`；该格式没有结构化数据。
- 格式判定：`<PRI>` 之后若为 `1 ` 则按 RFC 5424，否则要求固定的 15 字节时间戳。
- `PRI` 必须为 0..191，`facility = PRI / 8`，`severity = PRI % 8`。

```cpp
syslog::Message message;
syslog::parse("<165>1 2003-10-11T22:14:15Z host evntslog - ID47 "
              "[exampleSDID@32473 iut=\"3\"] started",
              message);
auto line = syslog::format(message); // rfc5424 == true 时输出 RFC 5424
```

`format()` 对 RFC 5424 的空字段输出 `-`；`facility`/`severity` 未设置时默认 facility 1
（user）、severity 5（notice）。RFC 3164 没有转义机制，字段内的 CR/LF 由调用方负责。

| 限制 | 默认值 | 含义 |
| --- | --- | --- |
| `maxBytes` | 64 KiB | 单条消息 |
| `maxFields` | 64 | 头字段数 / 结构化数据元素数 |
| `maxFieldBytes` | 4096 | 每个字段、SD-ID、参数名/值 |
| `maxSdParams` | 64 | 单个 SD 元素的参数数 |

## NTP（`ntp`）

固定 48 字节头（RFC 5905），扩展字段/MAC 不解析：

| 偏移 | 字段 |
| --- | --- |
| 0 | LI（2 bit）/ VN（3 bit）/ Mode（3 bit） |
| 1 | stratum |
| 2 | poll（有符号） |
| 3 | precision（有符号） |
| 4–7 | root delay（16.16 定点，保留原值） |
| 8–11 | root dispersion（16.16 定点） |
| 12–15 | reference id |
| 16–23 | reference timestamp |
| 24–31 | origin timestamp |
| 32–39 | receive timestamp |
| 40–47 | transmit timestamp |

- `parse()` 要求至少 48 字节，版本 1..4，mode 非 0；多余尾随字节忽略。
- 时间戳为 64 位：32 位 1900 纪元秒 + 32 位二进制小数。
- `fromUnixTime()` 对纪元前/超出范围的时间做钳制而不是回绕；纳秒 ≥ 1e9 时钳制。
- `toUnixTime()` 以截断方式把小数部分换算为纳秒。

```cpp
ntp::Packet packet;
ntp::parse(payload, ntp::kPacketSize, packet);

auto stamp = ntp::fromUnixTime(1577836800, 500000000); // 2020-01-01 00:00:00.5 UTC
std::int64_t seconds;
std::uint32_t nanos;
ntp::toUnixTime(stamp, seconds, nanos);
```

## MQTT 3.1.1（`mqtt`）

单包编解码，不包含连接管理、会话与重传：

- **固定头**：第 1 字节为 `type << 4 | flags`；remaining length 为 base-128 变长整数，
  最多 4 字节且必须最短编码（`0x80 0x00` 等非最短形式被拒绝）。
- **增量解析**：`parse()` 在字节不足时返回 `NeedMore` 且 `consumed` 保持 0；
  `Complete` 时 `consumed` 为整包大小，可直接用于流水线：
  ```cpp
  std::size_t offset = 0;
  while (offset < buffer.size())
  {
      mqtt::Packet packet;
      std::size_t consumed = 0;
      auto status = mqtt::parse(std::string_view(buffer).substr(offset), packet, consumed);
      if (status == mqtt::Status::NeedMore) break;
      if (status == mqtt::Status::Error) break;
      offset += consumed;
  }
  ```
- **字段映射**：CONNECT（协议名/级别、连接标志、keepAlive、clientId、will、用户名密码）、
  CONNACK（sessionPresent、returnCode）、PUBLISH（dup/qos/retain、topic、packetId、payload）、
  PUBACK/PUBREC/PUBREL/PUBCOMP（packetId）、SUBSCRIBE（packetId + 过滤器/QoS）、
  SUBACK（returnCodes）、UNSUBSCRIBE（packetId + 过滤器）、UNSUBACK（packetId）、
  PINGREQ/PINGRESP/DISCONNECT（无负载）。
- **校验规则**：
  - 每种包的固定头 flags 必须匹配（如 PUBREL/SUBSCRIBE/UNSUBSCRIBE 为 0x2）；
  - CONNECT 保留位必须为 0；will QoS 合法且与 will flag 一致；password 需要 username；
    clientId 为空时要求 clean session；协议必须是 `MQTT` + level 4；
  - PUBLISH QoS ≠ 3，QoS 0 不能带 DUP，topic 不得包含 `+`/`#`，QoS > 0 时 packetId 非 0；
  - 主题过滤器中 `+` 必须占满一层，`#` 只能在末尾；
  - 字符串必须是合法 UTF-8 且不含 U+0000；password、will payload 按二进制处理。
- **序列化**：`serialize()` 自动补固定头与 remaining length；CONNECT 未填协议名/级别时
  默认 `MQTT`/4；语义检查与解析一致，失败返回 `false`。

| 限制 | 默认值 | 含义 |
| --- | --- | --- |
| `maxRemainingLength` | 268435455 | 协议自身上限 |
| `maxPacketBytes` | 16 MiB | 整包（含固定头） |
| `maxStringBytes` | 65535 | 单个 MQTT 字符串 |
| `maxPayloadBytes` | 16 MiB | PUBLISH / will payload |
| `maxTopics` | 1024 | 过滤器与 SUBACK 返回码数量 |

## 与网络层组合

这些模块是**传输无关**的：只做字节 ↔ 结构体转换，不绑定 HTTP、TCP 或 UDP。因此每个模块都可以
单独使用，也可以在 `HTTPRequest`/`HTTPResponse`、`AsyncTcpServer::Connection`、`WSServer::WSMessage`
或 `UDPSocket` 拿到完整数据之后调用。核心 HTTP/WebSocket 解析器不反向依赖这些模块，组合发生在
业务回调里（与现有的 JSON 用法一致：HTTP 响应解析完成后再交给 `JSONParser`）。

| 模块 | 单独使用 | 常见组合位置 |
| --- | --- | --- |
| MediaType | `parseMediaType` / `formatMediaType` | `Content-Type`、`Content-Disposition`、`Accept`；MIME part 头 |
| 表单 | `wwwform::parse` / `encode` | HTTP 表单请求体/响应体、`multipart/form-data` 的 part body |
| CSV | `csv::parse` / `format` | HTTP 上传/下载、附件导出、批处理文件 |
| Syslog | `syslog::parse` / `format` | `net::setLogSink` 输出、UDP/TCP 采集端 |
| NTP | `ntp::parse` / `serialize` | `UDPSocket` 客户端/服务端 |
| MQTT | `mqtt::parse` / `serialize` | `AsyncTcpServer` 的字节流、`WSServer` 的二进制消息 |

### HTTP：请求体解析与响应体生成

服务端处理表单提交，并把结果作为 CSV 返回；`Content-Type` 先经过 MediaType 校验，避免把任意
body 当表单解析：

```cpp
const std::string *contentType = request.headerValue("Content-Type");
mime::MediaType media;
if (contentType != nullptr && mime::parseMediaType(*contentType, media) && media.type == "application" &&
    media.subtype == "x-www-form-urlencoded")
{
    std::vector<wwwform::Field> fields;
    if (wwwform::parse(request.body, fields))
    {
        std::vector<std::vector<std::string>> rows{{"name", "value"}};
        for (const auto &field : fields)
        {
            rows.push_back({field.name, field.value});
        }
        response.setContentType(mime::formatMediaType({"text", "csv", {{"charset", "utf-8"}}}));
        response.setBody(csv::format(rows));
    }
}
```

### HTTP：响应解析完成后再解析 body

客户端拿到的是已经解码完的 `HTTPResponse`（chunked/gzip 由 `HTTPClient` 处理），此时再按媒体类型
分派给 JSON、CSV 或表单解析器；不要把内容格式解析塞进 HTTP 消息解析器：

```cpp
auto response = client.request();
const std::string *contentType = response ? response->headerValue("Content-Type") : nullptr;
mime::MediaType media;
if (contentType != nullptr && mime::parseMediaType(*contentType, media))
{
    if (media.type == "application" && media.subtype == "json")
    {
        std::vector<Util::byte> bytes(response->body.begin(), response->body.end());
        JSONParser parser(std::move(bytes));
        auto root = parser.tokenToJSObject();
    }
    else if (media.type == "text" && media.subtype == "csv")
    {
        std::vector<std::vector<std::string>> rows;
        csv::parse(response->body, rows);
    }
}
```

### TCP：MQTT 字节流

`AsyncTcpServer::Connection::input` 是累积缓冲区；循环调用 `mqtt::parse` 取出完整包并推进缓冲区：

```cpp
void onData(Connection &connection) override
{
    while (!connection.input.empty())
    {
        mqtt::Packet packet;
        std::size_t consumed = 0;
        auto status = mqtt::parse(connection.input, packet, consumed);
        if (status == mqtt::Status::NeedMore)
        {
            return;
        }
        if (status == mqtt::Status::Error)
        {
            closeNow(connection);
            return;
        }
        connection.input.erase(0, consumed);

        std::string encoded;
        mqtt::serialize(reply(packet), encoded);
        send(connection, encoded);
    }
}
```

WebSocket 传输时把每个 `WSMessageType::Binary` 消息交给同一个解析入口即可：

```cpp
server.onMessage = [](WSServer::Connection &, WSMessage &message) {
    mqtt::Packet packet;
    std::size_t consumed = 0;
    if (message.type == WSMessageType::Binary &&
        mqtt::parse(message.data, packet, consumed) == mqtt::Status::Complete)
    {
        // 处理 packet
    }
};
```

### UDP：NTP 与 Syslog

UDP 没有连接与分帧，收到一个 datagram 就是一个完整报文：

```cpp
UDPSocket socket;
auto [payload, peer] = socket.recvFrom();

ntp::Packet request;
if (ntp::parse(payload.data(), payload.size(), request))
{
    ntp::Packet response = request;
    response.mode = 4;
    auto encoded = ntp::serialize(response);
    socket.sendto(encoded.data(), encoded.size(), peer);
}
```

Syslog 可作为网络层日志的输出端。注意 `net::LogSink` 是**函数指针**（不捕获状态），需要把 socket
或发送函数放在静态/单例对象里：

```cpp
void syslogSink(net::LogLevel level, std::string_view text)
{
    syslog::Message message;
    message.rfc5424 = true;
    message.severity = level == net::LogLevel::Error ? 3 : 6;
    message.message = std::string(text);
    // 发送 syslog::format(message) 到采集端
}
net::setLogSink(&syslogSink);
```

### 可运行示例

`examples/` 下的程序覆盖了上述组合，可直接构建运行：

| 示例 | 组合方式 |
| --- | --- |
| `http_protocol_server` | `HTTPServer` + MediaType + 表单 + CSV + JSON |
| `http_client_demo` | `HTTPClient` → MediaType → `JSONParser`/CSV/表单 |
| `ntp_client` | `UDPSocket` + NTP 请求/应答与偏差计算 |
| `mqtt_tcp_server` | `AsyncTcpServer` + MQTT 增量解析（CONNECT/SUBSCRIBE/PUBLISH/PING） |
| `syslog_demo` | `UDPSocket` + Syslog 格式化发送 |

## 测试

各模块的测试位于 `test/`，与实现一一对应；`test_protocol_integration.cpp` 额外覆盖与网络层的组合：

| 测试文件 | 覆盖点 |
| --- | --- |
| [test_content_formats.cpp](../test/test_content_formats.cpp) | MediaType 引号/重复参数/控制字符/上限；表单 `%`/`+`/UTF-8/空名/上限；CSV 引号/换行/BOM/空行/CR/上限/round-trip |
| [test_syslog.cpp](../test/test_syslog.cpp) | RFC 5424/3164、PRI 边界、NILVALUE、SD 转义与多元素、格式错误、字段/元素上限、输出 round-trip |
| [test_ntp.cpp](../test/test_ntp.cpp) | 字节布局、版本/mode 校验、尾随字节、序列化 round-trip、纪元换算/钳制 |
| [test_mqtt.cpp](../test/test_mqtt.cpp) | 增量与流水线解析、变长 remaining length、各包类型 round-trip、CONNECT 标志组合、UTF-8/主题过滤器校验、上限 |
| [test_protocol_integration.cpp](../test/test_protocol_integration.cpp) | HTTP 表单→CSV 响应、HTTP 响应后 JSON 解析、UDP+NTP 往返、TCP+MQTT 最小 broker（CONNECT/SUBSCRIBE/PUBLISH/PING） |

测试同时跑在 `werror`、`asan`（ASan/UBSan）与 `noiconv` 配置下：

```bash
cmake --build --preset werror && ctest --preset werror --output-on-failure
cmake --build --preset asan && ctest --preset asan --output-on-failure
```

## 限制

- NTP 只处理 48 字节头，不解析认证扩展或 MAC。
- Syslog 按单条消息解析，UDP/TCP 分帧（如 octet-counting）由传输层负责。
- MQTT 只实现 3.1.1 报文编解码，不包含客户端状态机、QoS 重传与保留消息。
- CSV 不做类型推断，也不强制列数一致。