# 构建变体与对外发布

本文说明 libpipe 的本地调试构建与对外发布流程。Debug 构建只用于本地调试；对外交付统一使用
Release 构建，提供两种形式：

1. **二进制包（主要）**：静态库 + 公共头文件 + CMake package config + pkg-config 文件 + 文档/许可证。
2. **源码包（补充）**：完整源码 + 构建脚本，使用者自行配置编译。

两种包都由同一套 CMake 规则生成（`install` + `CPack`），不会出现"安装树"与"发布包"内容不一致的问题。

## 构建变体

| 预设 | 构建类型 | 产物目录 | 用途 |
| --- | --- | --- | --- |
| `dev` | Debug | `build/dev` | 本地调试（默认，含测试与示例） |
| `debug` | Debug | `build/debug` | 本地调试别名 |
| `release` | Release | `build/release` | 本地测试 + 对外发布（含测试与示例） |
| `werror` | Debug + `-Werror` | `build/werror` | 提交前检查 |
| `asan` | Debug + ASan/UBSan | `build/asan` | 内存/UB 检查 |
| `multi` | Ninja Multi-Config | `build/multi` | 一棵树切换 Debug/Release |
| `ios` | RelWithDebInfo | `build/ios` | iOS arm64 静态库（关闭测试/示例） |
| `android-arm64` | RelWithDebInfo | `build/android-arm64` | Android arm64-v8a（关闭测试/示例） |

```bash
cmake --preset release && cmake --build --preset release && ctest --preset release
```

对外发布统一使用 `release` 构建树（Release），Debug 归档不作为交付物。包文件名包含配置、
库类型与系统名：

```
libpipe-0.3.0-Release-static-Darwin.tar.gz
libpipe-0.3.0-src.tar.gz
```

`-static`/`-shared` 取决于 `LIBPIPE_BUILD_SHARED`；`Darwin`/`Linux`/`Windows` 等取自 `CMAKE_SYSTEM_NAME`。

## 生成交付物

### 1. 二进制 + 头文件

```bash
cmake --preset release
cmake --build --preset release
ctest --preset release
cd build/release
cpack --config CPackConfig.cmake          # 二进制包（主要交付物）
```

归档内容（以静态 Release 为例）：

```
include/                    全部公共头文件（FILE_SET HEADERS）
lib/libpipe.a               静态库（OUTPUT_NAME 为 pipe）
lib/cmake/libpipe/          libpipeConfig.cmake、libpipeConfigVersion.cmake、
                            libpipeTargets.cmake、libpipeTargets-<config>.cmake
lib/pkgconfig/libpipe.pc    pkg-config 元数据（可随目录整体搬迁）
share/doc/libpipe/          README、LICENSE、docs/*.md
```

解压到任意目录即可使用：CMake 与 pkg-config 元数据都基于相对位置定位，不依赖配置时的
`CMAKE_INSTALL_PREFIX`。

### 2. 源码包

```bash
cd build/release
cpack --config CPackSourceConfig.cmake
```

源码包只包含构建所需文件：根 `CMakeLists.txt`、`cmake/`、`include/`、`src/`、`examples/`、
`test/`、`docs/`、`CMakePresets.json`、`.clang-format`、`.editorconfig`、`.gitignore`、`AGENTS.md`、
`README.md`、`LICENSE`。`build/`、`.git/`、`.vscode/`、`.idea/`、`.DS_Store` 与备份文件被排除。

## 安装到本地前缀

需要把库装进系统或自定义前缀时，直接使用 `install` 规则，而不必先打包：

```bash
cmake --preset release
cmake --build --preset release
cmake --install build/release --prefix /path/to/prefix
```

安装树与二进制包内容一致，`libpipeConfig.cmake` 中的依赖（OpenSSL、zlib、Threads、可选 iconv）
会由 `find_dependency` 自动解析。

## 使用二进制包

### CMake

```cmake
find_package(libpipe CONFIG REQUIRED)
target_link_libraries(app PRIVATE libpipe::libpipe)
```

```bash
cmake -S . -B build -DCMAKE_PREFIX_PATH=/path/to/prefix
```

### pkg-config（不使用 CMake）

```bash
export PKG_CONFIG_PATH=/path/to/prefix/lib/pkgconfig
c++ -std=c++20 $(pkg-config --cflags libpipe) app.cpp $(pkg-config --static --libs libpipe)
```

静态链接时使用 `--static`，它会带上 `Libs.private` 中的 OpenSSL、zlib、pthread 与可选 iconv。
消费端若把系统依赖装在某些专有路径（例如 Homebrew 的 OpenSSL），仍按常规方式通过
`PKG_CONFIG_PATH`/`-L` 或环境变量补充，库本身不会写入构建机的绝对路径。

### 直接手工链接

```bash
c++ -std=c++20 -I/path/to/prefix/include app.cpp \
    -L/path/to/prefix/lib -lpipe -lssl -lcrypto -lz -pthread
```

## 构建共享库

默认产物是静态库。需要动态库时：

```bash
cmake -S . -B build/shared -DCMAKE_BUILD_TYPE=Release \
      -DLIBPIPE_BUILD_SHARED=ON -DLIBPIPE_BUILD_TESTS=OFF -DLIBPIPE_BUILD_EXAMPLES=OFF
cmake --build build/shared
cmake --install build/shared --prefix /path/to/prefix
```

输出文件名仍为 `libpipe`（macOS/Linux 为 `libpipe.dylib`/`libpipe.so`，Windows 为 `pipe.dll` +
导入库 `pipe.lib`）。共享库设置了 `VERSION`/`SOVERSION`；Windows 使用
`WINDOWS_EXPORT_ALL_SYMBOLS` 导出符号，因为公共头文件没有 `__declspec` 标注。

包文件名中的库类型会变为 `-shared`，不会覆盖同版本的静态包。

## 跨平台注意事项

- **iOS/Android**：预设关闭测试与示例，只产出静态库，适合嵌入 App。OpenSSL 需按目标平台交叉
  编译并通过 `LIBPIPE_OPENSSL_IOS` / `LIBPIPE_OPENSSL_ANDROID` 指定；Android 无 iconv，
  `.pc` 中也不会出现 `-liconv`。本仓库未在实机上验证移动端运行时，发布包需在对应工具链重新生成。
- **Windows**：需要 Ninja + MSVC/LLVM；`cpack` 生成的是 `.zip`（`CPACK_GENERATOR` 含 TGZ/ZIP，
  TGZ 在无 tar 的环境可改用 zip）。Readyness 后端为 `select`，仅支持 socket；IOCP 路径已实现但
  需在 Windows 实机上验证。
- **macOS/Linux**：本机构建、测试与打包均已验证。Linux 分支代码路径完整，建议在 CI 或实机再跑
  一遍 `werror`/`asan` 测试。

## 清理构建与验证产物

构建产物默认写在 `build/<preset>/`，已被 `.gitignore` 忽略；CPack 归档也在对应构建树内。
提交或发布前清理一次性目录，避免把验证用的构建树、解压目录与临时包留在仓库周围：

```bash
# 只清理发布/验证用的构建树
cmake -E rm -rf build/release build/shared-pkg

# 彻底清理全部本地构建（下次重新 configure）
cmake -E rm -rf build

# 查看当前被忽略的产物（仅预览，不删除）
git status --ignored --short
```

- 不要用 `git add -f build/...` 强制加入构建产物；提交前 `git status --short` 应只出现源码与文档。
- 若发现历史遗留的构建文件被跟踪，用 `git rm --cached <path>` 移出索引后再提交。
- 解压验证用的临时目录（如 `/tmp/libpipe-smoke`）和收包日志不属于交付物，验证完即删。

## 发布检查清单

0. 清理本次验证产生的构建树与临时目录，`git status --short` 确认没有 `build/` 产物。
1. `cmake --preset werror && cmake --build --preset werror && ctest --preset werror`
2. `cmake --preset asan && cmake --build --preset asan && ctest --preset asan --output-on-failure`
3. `cmake --preset release && cmake --build --preset release && ctest --preset release`
4. `cd build/release && cpack --config CPackConfig.cmake && cpack --config CPackSourceConfig.cmake`
5. 解压二进制包，在临时目录用 `find_package(libpipe CONFIG REQUIRED)` 与
   `pkg-config --static --libs libpipe` 各编译一个最小程序。
6. 确认包内 `lib/` 下是 `libpipe` 而不是 `liblibpipe`，且 `.pc`、`*Targets.cmake` 指向同一文件。
