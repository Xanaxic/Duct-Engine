<!-- markdownlint-configure-file {"MD024": false, "MD031": false, "MD032": false, "MD036": false, "MD040": false, "MD060": false} -->

# Phase 0 实施计划 — 构建系统 + SDL3窗口 + Vulkan交换链 + 基础库

> **文档性质**：可执行实施计划，非架构文档。每个任务包含精确的文件路径、验收标准和依赖关系。
> **架构参考**：所有设计决策的权威来源是 `docs/architecture/` 下对应文档，本计划仅引用不重复。
> **目标读者**：执行 Phase 0 编码的开发者。

---

## 概述

### Phase 0 目标

一个**可编译、可运行**的 Duct Engine 最小骨架。从 `main()` 到 Vulkan 清屏颜色的完整链路。

### 交付物

| # | 交付物 | 验证方式 |
|---|--------|---------|
| 1 | CMake 构建系统 | `cmake --build build` 成功，生成 `duct_core.lib`/`duct_platform.lib`/`duct_rhi.lib` |
| 2 | 独立静态库文件 | `duct_core`, `duct_platform`, `duct_rhi` 三个 CMake target |
| 3 | SDL3 窗口 | `duct_runtime` 启动后弹出窗口，可处理输入事件，可关闭 |
| 4 | Vulkan 交换链 + 清屏 | 窗口内显示纯色（CVar 可配置），无验证层错误 |
| 5 | 数学库 | `duct::math` 命名空间下 Vec/Mat/Quat/Color 全套，单元测试通过 |
| 6 | 日志系统 | `duct::log` 输出到控制台和文件，级别可过滤 |
| 7 | 单元测试 | doctest 集成，`ctest` 通过所有测试 |
| 8 | CI | GitHub Actions Windows + Linux 绿灯 |

### 不包含（Phase 0 边界）

- ❌ 三角形渲染（Phase 1）
- ❌ Frame Graph（Phase 1）
- ❌ GPU Resource Bridge / Upload Queue（Phase 1）
- ❌ Shader 编译管线（Phase 1）
- ❌ ECS / EnTT（Phase 2）
- ❌ JobSystem / Fiber 调度器（Phase 2，Phase 0 仅用 `std::thread` 占位）
- ❌ VFS / Pak 文件系统（Phase 0 仅实现 PhysicalFileSystem）
- ❌ TLSF 分配器（Phase 0 仅实现 Pool + Linear）
- ❌ 完整 Input ActionMap 系统（Phase 0 仅原始设备状态快照）
- ❌ 多窗口支持（Phase 0 仅主窗口）
- ❌ Gamepad 支持（Phase 0 仅键盘 + 鼠标）

---

## 前置条件与准备工作

### 环境配置 (1-2天)

- [ ] 安装/验证 C++20 编译器
  - Windows: MSVC 2022 (v19.34+) 或 Clang 18+
  - Linux: GCC 13+ 或 Clang 18+
  - 验证命令: `cl /?` / `g++ --version` / `clang++ --version`
- [ ] 安装 CMake 3.21+
  - 验证: `cmake --version`
- [ ] 安装 vcpkg，配置 manifest mode
  - `git clone https://github.com/microsoft/vcpkg`
  - `bootstrap-vcpkg.bat` / `./bootstrap-vcpkg.sh`
  - 设置 `VCPKG_ROOT` 环境变量
- [ ] 验证 Vulkan SDK 1.3+ 安装
  - `vulkaninfo` 输出 `apiVersion = 1.3.x`
  - 确认 `VK_LAYER_KHRONOS_validation` 可用
- [ ] 安装 SDL3 development library
  - vcpkg: `sdl3` 包（或 git submodule `extern/SDL`）
- [ ] 配置 IDE
  - VS Code: CMake Tools 扩展 + C/C++ 扩展
  - Visual Studio: CMake 支持
  - CLion: 原生 CMake 支持

### 架构文档阅读清单

执行 Phase 0 前必须通读以下文档：

| 文档 | 阅读重点 |
|------|---------|
| `00-overview.md` | 层栈模型、Phase 0 定义、依赖方向 |
| `01-platform.md` | WindowDesc、VsyncMode、EventBus、Timer |
| `02-core-foundation.md` | Math API、Memory API、Logging API、CVar、TypeRegistry |
| `03a-rendering-rhi.md` | RHIDevice Init、Swapchain、Dynamic Rendering、Vulkan 1.3 特性 |
| `15-build-system.md` | 目录结构、CMake target、vcpkg manifest、编译变体 |
| `28-testing.md` | doctest 集成、CI pipeline、Golden Image 骨架 |
| `error-policy.md` | Result\<T\>、DUCT_ASSERT/VERIFY、4级严重度 |
| `module-registry.md` | CMake target 依赖树、初始化顺序 |

---

## 任务分解与状态

### 完成状态汇总

| 任务 | 状态 | 完成日期 | 验证 |
|------|------|---------|------|
| Task 0 | ✅ 完成 | 2025-Q1 | `cmake --build` 成功，生成 3 个库 + 2 个应用 |
| Task 1 | ✅ 完成 | 2025-Q1 | Result<T> / Assert / Verify 系统 |
| Task 2 | ✅ 完成 | 2025-Q1 | 日志系统（控制台 + 文件） |
| Task 3 | ✅ 完成 | 2025-Q1 | 数学库（40+ 测试用例，SIMD 支持） |
| Task 4 | ✅ 完成 | 2025-Q1 | 内存分配器（Pool / Linear） |
| Task 5 | ✅ 完成 | 2025-Q1 | CVar 系统（TOML 加载，Registry，20+ 测试） |
| Task 6 | ✅ 完成 | 2026-Q1 | Profiler (Tracy 封装) |
| Task 7 | ✅ 完成 | 2026-Q1 | VFS (PhysicalFileSystem) |
| Task 8 | ✅ 完成 | 2026-Q1 | TypeRegistry 骨架 |
| Task 9 | ✅ 完成 | 2026-Q1 | SDL3 窗口与事件 |
| Task 10 | ✅ 完成 | 2026-Q1 | RHI — Vulkan Device 初始化 |
| Task 11 | ✅ 完成 | 2026-Q1 | RHI — Vulkan 交换链与清屏 |
| Task 12 | ✅ 完成 | 2026-Q1 | Application — 游戏循环 |
| Task 13 | ✅ 完成 | 2026-Q1 | 测试基础设施与 CI |

### 构建验证

**最新验证**（63 个 CTest 条目注册；61 个默认启用测试通过，2 个 GPU/window 集成测试 DISABLED）：
```
cmake --preset debug-vcpkg
cmake --build --preset debug-vcpkg  # Result: code 0, all targets built
ctest --preset debug                # Result: 61/61 enabled tests passed (2 GPU/window integration tests disabled)
ctest --preset debug -L unit        # Result: 51/51 unit tests passed (no GPU required)
python tools/check_include_boundaries.py --root .  # Result: no violations
```

**已知限制**：
- `duct_test_vulkan_clear`（integration/vulkan/gpu 标签）需要 GPU + 显示环境，无 GPU 时 segfault。已标记 `DISABLED TRUE`，CI 仅运行 `-L unit` 测试。
- CI 使用 `python tools/check_include_boundaries.py --root .` 检查依赖边界，并用 `ctest --preset ci -L unit --output-on-failure` 排除 GPU/integration/benchmark 测试。

**测试套件**：
- ✅ duct_test_assert（Task 1）
- ✅ duct_test_result（Task 1）
- ✅ duct_test_log（Task 2）
- ✅ duct_test_vec2/3/4（Task 3）
- ✅ duct_test_mat3/4（Task 3）
- ✅ duct_test_quat（Task 3）
- ✅ duct_test_color（Task 3）
- ✅ duct_test_geometry（Task 3）
- ✅ duct_test_math_utils（Task 3）
- ✅ duct_test_allocator（Task 4）
- ✅ duct_test_cvar（Task 5 — NEW）
- ✅ duct_tests_smoke（smoke test）
- ✅ duct_test_timer / duct_test_platform_types / duct_test_event_queue / duct_test_input_snapshot（Task 9）
- ✅ duct_test_rhi_types（Task 10）
- ⚠️ duct_test_vulkan_clear（Task 11 — DISABLED, requires GPU）

---

## 任务详情

### Task 0: 项目骨架与构建系统

**目标**：`cmake --build` 成功，生成空壳静态库和可执行文件。

**输入**：无（Phase 0 第一个任务）

**预计耗时**：2-3天

#### 文件清单

```
Duct Engine/
├── CMakeLists.txt                              ← 根 CMake
├── vcpkg.json                                  ← vcpkg manifest
├── vcpkg-configuration.json                    ← vcpkg 配置（可选，registry 等）
├── .clang-format                               ← 代码格式化配置
├── .clang-tidy                                 ← 静态分析配置
├── .gitignore                                  ← 忽略 build/, .vs/, etc.
├── cmake/
│   ├── CompilerWarnings.cmake                  ← 编译警告选项
│   └── DuctConfig.cmake.in                     ← find_package 支持（Phase 0 骨架）
├── engine/
│   ├── CMakeLists.txt                          ← engine 子目录 CMake
│   ├── core/
│   │   ├── CMakeLists.txt                      ← duct_core target
│   │   ├── math/
│   │   │   └── math.h                          ← 数学库总头文件（Phase 0 占位）
│   │   ├── memory/
│   │   │   └── allocator.h                     ← 分配器接口（Phase 0 占位）
│   │   ├── log/
│   │   │   └── log.h                           ← 日志系统头文件（Phase 0 占位）
│   │   ├── config/
│   │   │   └── cvar.h                          ← CVar 系统（Phase 0 占位）
│   │   ├── profiler/
│   │   │   └── profiler.h                      ← Tracy 封装（Phase 0 占位）
│   │   ├── io/
│   │   │   └── vfs.h                           ← VFS 接口（Phase 0 占位）
│   │   ├── reflection/
│   │   │   └── type_registry.h                 ← TypeRegistry（Phase 0 占位）
│   │   └── error/
│   │       ├── result.h                        ← Result<T> 类型
│   │       ├── error_code.h                    ← ErrorCode 枚举
│   │       └── assert.h                        ← DUCT_ASSERT / DUCT_VERIFY 宏
│   ├── platform/
│   │   ├── CMakeLists.txt                      ← duct_platform target
│   │   ├── platform.h                          ← Platform 总头文件（Phase 0 占位）
│   │   └── sdl3/
│   │       └── sdl3_platform.h                 ← SDL3 后端（Phase 0 占位）
│   └── rendering/
│       ├── CMakeLists.txt                      ← duct_rhi target
│       ├── rhi/
│       │   └── rhi_device.h                    ← RHIDevice 接口（Phase 0 占位）
│       └── vulkan/
│           └── vk_device.h                     ← Vulkan 实现（Phase 0 占位）
├── runtime-app/
│   ├── CMakeLists.txt                          ← duct_runtime target
│   └── main.cpp                                ← 入口（Phase 0: 空壳）
├── editor-app/
│   ├── CMakeLists.txt                          ← duct_editor target（Phase 0 骨架）
│   └── main.cpp                                ← 入口（Phase 0: 空壳）
├── tests/
│   ├── CMakeLists.txt                          ← 测试 target
│   └── unit/
│       └── CMakeLists.txt                      ← 单元测试 target
├── shaders/                                    ← Shader 目录（Phase 0 空）
├── extern/                                     ← git submodule 目录
│   └── SDL/                                    ← SDL3 submodule（如不用 vcpkg）
└── config/
    └── engine.toml                             ← 引擎默认配置（Phase 0 骨架）
```

#### 详细步骤

**0.1 创建目录结构**

```bash
mkdir -p engine/core/{math,memory,log,config,profiler,io,reflection,error}
mkdir -p engine/platform/sdl3
mkdir -p engine/rendering/{rhi,vulkan}
mkdir -p runtime-app editor-app
mkdir -p tests/unit
mkdir -p shaders cmake config extern
```

**0.2 根 CMakeLists.txt**

```cmake
cmake_minimum_required(VERSION 3.21)
project(DuctEngine VERSION 0.1.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

# 编译变体
set(DUCT_BUILD_TYPE "Debug" CACHE STRING "Build type: Debug, Development, Release")

# vcpkg toolchain
if(DEFINED ENV{VCPKG_ROOT} AND NOT DEFINED CMAKE_TOOLCHAIN_FILE)
    set(CMAKE_TOOLCHAIN_FILE "$ENV{VCPKG_ROOT}/scripts/buildsystems/vcpkg.cmake"
        CACHE FILEPATH "vcpkg toolchain")
endif()

add_subdirectory(engine)
add_subdirectory(runtime-app)
add_subdirectory(editor-app)
add_subdirectory(tests)
```

**0.3 vcpkg.json**

```json
{
  "name": "duct-engine",
  "version": "0.1.0",
  "dependencies": [
    { "name": "sdl3", "version>=": "3.2.0" },
    { "name": "vulkan-headers" },
    { "name": "vulkan-memory-allocator" },
    { "name": "fmt", "version>=": "10.0.0" },
    { "name": "doctest" },
    { "name": "tracy" },
    { "name": "zstd" },
    { "name": "entt" }
  ]
}
```

> **注意**：Phase 0 不需要 `imgui`, `lua`, `sol2`, `joltphysics`, `miniaudio`, `toml11`。按需引入。

**0.4 duct_core CMakeLists.txt**

```cmake
add_library(duct_core STATIC)

target_include_directories(duct_core PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}/..
)

target_sources(duct_core PRIVATE
    core/error/result.h
    core/error/error_code.h
    core/error/assert.h
    # Phase 0 占位头文件...
)

target_compile_definitions(duct_core PUBLIC
    $<$<CONFIG:Debug>:DUCT_DEBUG>
    $<$<CONFIG:RelWithDebInfo>:DUCT_DEVELOPMENT>
    $<$<CONFIG:Release>:DUCT_RELEASE>
)

# 平台检测
if(WIN32)
    target_compile_definitions(duct_core PUBLIC DUCT_PLATFORM_WINDOWS)
elseif(UNIX AND NOT APPLE)
    target_compile_definitions(duct_core PUBLIC DUCT_PLATFORM_LINUX)
endif()

find_package(fmt CONFIG REQUIRED)
target_link_libraries(duct_core PUBLIC fmt::fmt)
```

**0.5 duct_platform CMakeLists.txt**

```cmake
add_library(duct_platform STATIC)

target_include_directories(duct_platform PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}/..
)

target_link_libraries(duct_platform PUBLIC duct_core)

find_package(SDL3 CONFIG REQUIRED)
target_link_libraries(duct_platform PRIVATE SDL3::SDL3)
```

**0.6 duct_rhi CMakeLists.txt**

```cmake
add_library(duct_rhi STATIC)

target_include_directories(duct_rhi PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}/..
)

target_link_libraries(duct_rhi PUBLIC duct_core)

find_package(Vulkan REQUIRED)
target_link_libraries(duct_rhi PRIVATE Vulkan::Vulkan)

find_package(vulkan-memory-allocator CONFIG REQUIRED)
target_link_libraries(duct_rhi PRIVATE GPUOpen::VulkanMemoryAllocator)
```

**0.7 编译变体定义**

| CMake Config | 宏 | 优化 | 调试信息 | ASan |
|-------------|-----|------|---------|------|
| Debug | `DUCT_DEBUG` | -O0 | -g | ✓ |
| RelWithDebInfo | `DUCT_DEVELOPMENT` | -O2 | -g | ✗ |
| Release | `DUCT_RELEASE` | -O3 | 无 | ✗ |

**0.8 .clang-format**

```yaml
BasedOnStyle: LLVM
IndentWidth: 4
ColumnLimit: 100
AllowShortFunctionsOnASingleLine: Inline
BreakBeforeBraces: Attach
PointerAlignment: Left
```

**0.9 .gitignore**

```
build/
out/
.vs/
.vscode/
*.user
*.suo
*.obj
*.lib
*.exe
*.pdb
*.ilk
*.exp
CMakeSettings.json
```

#### 验收标准

1. `cmake -B build -S . -DCMAKE_TOOLCHAIN_FILE=$VCPKG_ROOT/scripts/buildsystems/vcpkg.cmake` 成功配置
2. `cmake --build build --config Debug` 编译无错误无警告
3. `duct_core`, `duct_platform`, `duct_rhi` 三个 `.lib`/`.a` 文件生成
4. `duct_runtime` 和 `duct_editor` 可执行文件生成（运行即退出，无崩溃）
5. `DUCT_DEBUG` / `DUCT_DEVELOPMENT` / `DUCT_RELEASE` 宏在对应配置下正确定义

#### 关键决策

| # | 决策 | 选项 | 推荐 | 理由 |
|---|------|------|------|------|
| D0.1 | SDL3 获取方式 | vcpkg vs git submodule | **vcpkg** | 与其他依赖统一管理，版本锁定，减少维护负担 |
| D0.2 | EnTT 获取方式 | vcpkg vs header-only copy | **vcpkg** | Phase 0 不使用 EnTT，但 vcpkg.json 提前声明避免后续冲突 |
| D0.3 | Tracy 集成方式 | 源码编译 vs vcpkg | **vcpkg** | 统一依赖管理；Phase 0 仅集成宏封装，不启用 Tracy Server |

---

### Task 1: Core Foundation — 错误处理与 Result\<T\>

**目标**：实现全引擎统一的错误处理基础设施——`Result<T>` 类型、`ErrorCode` 枚举、`DUCT_ASSERT`/`DUCT_VERIFY` 宏。

**输入**：Task 0（构建系统就绪）

**预计耗时**：1-2天

#### 文件清单

```
engine/core/error/
├── error_code.h                    ← ErrorCode 枚举定义
├── result.h                        ← Result<T> / Result<void> 模板
├── assert.h                        ← DUCT_ASSERT / DUCT_VERIFY / Fatal
└── error.cpp                       ← Fatal() 实现、AssertFailed() 实现

tests/unit/
├── test_result.cpp                 ← Result<T> 单元测试
└── test_assert.cpp                 ← Assert 宏单元测试
```

#### 详细步骤

**1.1 error_code.h**

定义 `duct::ErrorCode` 枚举，Phase 0 需要的子集：

```cpp
namespace duct {
enum class ErrorCode : uint32_t {
    Unknown = 0,
    FileNotFound,
    FileCorrupted,
    DeviceLost,
    OutOfGPUMemory,
    ShaderCompilationFailed,
    PipelineCreationFailed,
    SwapchainCreationFailed,
    OutOfMemory,
    PoolExhausted,
    FrameAllocatorExhausted,
};
}
```

> 完整枚举见 `error-policy.md` §2。Phase 0 仅实现 GPU/Memory/I/O 相关子集，其余后续 Phase 按需添加。

**1.2 result.h**

实现 `Result<T>` 模板：

- `Ok(value)` / `Err(code, message)` 静态工厂
- `IsOk()` / `IsErr()` / `operator bool()`
- `Unwrap()` — IsErr 时 Fatal
- `UnwrapOr(default)` — IsErr 时返回默认值
- `UnwrapOrElse(fallback)` — IsErr 时调用回调
- `GetError()` / `GetMessage()`
- `[[nodiscard]]` 属性
- `Result<void>` 特化

存储策略：使用 `std::variant<T, ErrorInfo>` 或手动 union + 标志位。推荐手动实现以避免 `std::variant` 的异常依赖。

**1.3 assert.h**

```cpp
namespace duct {
[[noreturn]] void Fatal(std::string_view module, std::string_view message);
void AssertFailed(const char* condition, const char* message,
                  const char* file, int line);
}

// DUCT_ASSERT — 仅 Debug/Development 生效
#if defined(DUCT_DEBUG) || defined(DUCT_DEVELOPMENT)
    #define DUCT_ASSERT(cond, msg) \
        if (!(cond)) { ::duct::AssertFailed(#cond, msg, __FILE__, __LINE__); }
#else
    #define DUCT_ASSERT(cond, msg) ((void)0)
#endif

// DUCT_VERIFY — 全模式生效
#define DUCT_VERIFY(cond, msg) \
    if (!(cond)) { ::duct::log::Write(duct::log::Level::Warn, \
        {"Verify"}, "Verify failed: %s. %s", #cond, msg); }
```

> 注意：`DUCT_VERIFY` 依赖 `duct::log::Write`，需在 Task 2 日志系统完成后才能完整编译。Phase 0 可先声明，Task 2 后链接。

**1.4 error.cpp**

- `Fatal()`: 刷新日志 → 捕获调用栈 → `abort()`
- Phase 0 简化实现：`std::fprintf(stderr, ...)` → `std::abort()`
- Minidump 生成留到 Phase 4（Debugging 模块）

#### 验收标准

1. `Result<int> r = Result<int>::Ok(42); assert(r.Unwrap() == 42);` 编译运行通过
2. `Result<int> r = Result<int>::Err(ErrorCode::OutOfMemory, "OOM"); assert(r.IsErr());` 编译运行通过
3. `DUCT_ASSERT(true, "ok")` 无副作用；`DUCT_ASSERT(false, "fail")` 在 Debug 下触发断点
4. `Result<void>` 特化编译通过
5. `test_result` 和 `test_assert` 单元测试全部通过

#### 关键决策

| # | 决策 | 选项 | 推荐 | 理由 |
|---|------|------|------|------|
| D1.1 | Result\<T\> 存储策略 | std::variant vs 手动 union | **手动 union** | 避免 std::variant 的异常依赖；引擎禁用 C++ 异常 |
| D1.2 | Fatal() Phase 0 实现 | 完整 Minidump vs 简化 abort | **简化 abort** | Minidump 属于 Debugging 模块（Phase 4），Phase 0 仅需可靠崩溃 |

---

### Task 2: Core Foundation — 日志系统

**目标**：实现 `duct::log` 异步日志系统，支持多级别、多 Sink、fmt 格式化。

**输入**：Task 0（构建系统）+ Task 1（Result\<T\>、Assert 宏）

**预计耗时**：2-3天

#### 文件清单

```
engine/core/log/
├── log.h                           ← 日志系统公共 API
├── log_sinks.h                     ← Sink 接口 + ConsoleSink + FileSink
├── log.cpp                         ← Logger 实现
└── log_sinks.cpp                   ← Sink 实现

tests/unit/
└── test_log.cpp                    ← 日志系统单元测试
```

#### 详细步骤

**2.1 log.h**

```cpp
namespace duct::log {
enum class Level { Verbose, Debug, Info, Warn, Error, Fatal };

struct Category {
    const char* name;
    Level minLevel;
};

// 核心写入函数
void Write(Level level, const Category& category, const char* fmt, ...);

// 初始化/关闭
void Init();
void Shutdown();

// 运行时级别控制
void SetLevel(Level level);
void SetCategoryLevel(const char* categoryName, Level level);

// Sink 管理
void AddSink(std::unique_ptr<LogSink> sink);
void Flush();
}
```

**2.2 日志宏**

```cpp
#define DUCT_LOG_VERBOSE(cat, fmt, ...) ::duct::log::Write(duct::log::Level::Verbose, cat, fmt, ##__VA_ARGS__)
#define DUCT_LOG_DEBUG(cat, fmt, ...)   ::duct::log::Write(duct::log::Level::Debug, cat, fmt, ##__VA_ARGS__)
#define DUCT_LOG_INFO(cat, fmt, ...)    ::duct::log::Write(duct::log::Level::Info, cat, fmt, ##__VA_ARGS__)
#define DUCT_LOG_WARN(cat, fmt, ...)    ::duct::log::Write(duct::log::Level::Warn, cat, fmt, ##__VA_ARGS__)
#define DUCT_LOG_ERROR(cat, fmt, ...)   ::duct::log::Write(duct::log::Level::Error, cat, fmt, ##__VA_ARGS__)
#define DUCT_LOG_FATAL(cat, fmt, ...)   ::duct::log::Write(duct::log::Level::Fatal, cat, fmt, ##__VA_ARGS__)
```

**2.3 LogSink 接口**

```cpp
class LogSink {
public:
    virtual ~LogSink() = default;
    virtual void Write(const LogEntry& entry) = 0;
    virtual void Flush() = 0;
};

struct LogEntry {
    Level level;
    const char* category;
    std::string message;
    std::chrono::system_clock::time_point timestamp;
    const char* file;
    int line;
};
```

**2.4 ConsoleSink**

- 输出到 `stdout`（Info 及以下）或 `stderr`（Warn 及以上）
- 彩色输出（Windows: `SetConsoleTextAttribute`; Linux: ANSI escape）
- 格式: `[HH:MM:SS.mmm] [LEVEL] [Category] message`

**2.5 FileSink**

- 输出到 `duct_engine.log`
- 异步写入：日志消息进入 MPSC 队列，后台线程消费写入
- Phase 0 简化：同步写入（异步留到 JobSystem 完成后）

**2.6 fmt 集成**

- 使用 `fmt::format` 或 `fmt::printf` 进行类型安全格式化
- 自定义 `fmt::formatter` 支持 `float3` 等类型（Task 3 后）

**2.7 日志级别默认值**

| 构建变体 | 默认最低级别 |
|---------|------------|
| DUCT_DEBUG | Verbose |
| DUCT_DEVELOPMENT | Info |
| DUCT_RELEASE | Warn |

#### 验收标准

1. `DUCT_LOG_INFO({"Core"}, "Hello {}", "Duct")` 输出 `[HH:MM:SS.mmm] [INFO] [Core] Hello Duct`
2. 日志同时输出到控制台和 `duct_engine.log` 文件
3. `SetLevel(Level::Warn)` 后 Info 级别日志不再输出
4. Fatal 级别日志触发后 `Flush()` 被调用，确保写入磁盘
5. `test_log` 单元测试通过

#### 关键决策

| # | 决策 | 选项 | 推荐 | 理由 |
|---|------|------|------|------|
| D2.1 | Phase 0 日志写入模式 | 同步 vs 异步 | **同步** | Phase 0 无 JobSystem，异步需自建线程池；同步足够满足开发需求 |
| D2.2 | 格式化库 | fmt vs std::format | **fmt** | std::format 编译器支持不完整（MSVC 部分缺失）；fmt 更成熟且性能更优 |

---

### Task 3: Core Foundation — 数学库

**目标**：实现 `duct::math` 命名空间下的完整数学库——向量、矩阵、四元数、颜色、几何基元。

**输入**：Task 0（构建系统）+ Task 1（Result\<T\>）

**预计耗时**：3-4天

#### 文件清单

```
engine/core/math/
├── math.h                          ← 数学库总头文件
├── vec2.h                          ← float2, int2, double2
├── vec3.h                          ← float3, int3, double3
├── vec4.h                          ← float4, int4, double4
├── mat3.h                          ← float3x3
├── mat4.h                          ← float4x4
├── quat.h                          ← Quat
├── color.h                         ← Color (RGBA float)
├── constants.h                     ← 数学常量 (Pi, Deg2Rad, etc.)
├── math_utils.h                    ← 通用数学工具 (lerp, clamp, smoothstep, etc.)
├── geometry.h                      ← Ray, AABB, Sphere, Plane, Frustum
├── simd.h                          ← SIMD 检测与抽象层
├── vec2.cpp                        ← 非模板实现
├── vec3.cpp
├── vec4.cpp
├── mat3.cpp
├── mat4.cpp
├── quat.cpp
├── color.cpp
├── geometry.cpp
└── simd.cpp

tests/unit/
├── test_vec2.cpp
├── test_vec3.cpp
├── test_vec4.cpp
├── test_mat3.cpp
├── test_mat4.cpp
├── test_quat.cpp
├── test_color.cpp
├── test_geometry.cpp
└── test_math_utils.cpp
```

#### 详细步骤

**3.1 基础向量类型**

```cpp
namespace duct::math {

struct float2 {
    float x, y;
    // constexpr 构造、运算符、dot, length, normalize, lerp
};

struct float3 {
    float x, y, z;
    // constexpr 构造、运算符、dot, cross, length, normalize, lerp, reflect
};

struct float4 {
    float x, y, z, w;
    // alignas(16) 可选
    // Swizzle: xy(), xyz(), zzx() 等
};

// int2, int3, int4 — 像素坐标、网格索引
// double2, double3, double4 — 大世界坐标（Phase 0 占位，Phase 2 实现）
}
```

**3.2 矩阵类型**

```cpp
struct float3x3 {
    float m[3][3]; // 列主序
    static float3x3 Identity();
    static float3x3 FromQuat(const Quat& q);
    float3x3 Transposed() const;
    float3x3 Inverse() const;
    float Determinant() const;
};

struct float4x4 {
    float m[4][4]; // 列主序，与 Vulkan/GLSL 一致
    static float4x4 Identity();
    static float4x4 TRS(float3 translation, Quat rotation, float3 scale);
    static float4x4 LookAt(float3 eye, float3 center, float3 up);
    static float4x4 Perspective(float fovY, float aspect, float zNear, float zFar);
    static float4x4 Ortho(float left, float right, float bottom, float top, float zNear, float zFar);
    float4x4 Transposed() const;
    float4x4 Inverse() const;
    float Determinant() const;
    float3 GetTranslation() const;
    Quat GetRotation() const;
    float3 GetScale() const;
};
```

> **关键**：`Perspective` 函数必须适配 Vulkan 的 Y-down + Z 范围 [0,1] 坐标系。GL 的 `glm::perspective` 默认 Z 范围 [-1,1]，需修正。

**3.3 四元数**

```cpp
struct Quat {
    float x, y, z, w; // w 为标量部分
    static Quat Identity();
    static Quat FromAxisAngle(float3 axis, float angle);
    static Quat FromEuler(float pitch, float yaw, float roll);
    static Quat FromMat3(const float3x3& m);
    Quat Normalized() const;
    Quat Conjugate() const;
    Quat Inverse() const;
    static Quat Slerp(const Quat& a, const Quat& b, float t);
    float3 RotateVector(const float3& v) const;
};
```

**3.4 颜色**

```cpp
struct Color {
    float r, g, b, a; // [0,1] 范围，线性空间
    static Color FromSRGB(float r, float g, float b, float a = 1.0f);
    static Color FromHex(uint32_t hex); // 0xRRGGBBAA
    Color ToSRGB() const;
    static float LinearToSRGB(float linear);
    static float SRGBToLinear(float srgb);
};
```

**3.5 几何基元**

```cpp
struct Ray { float3 origin; float3 direction; };
struct AABB { float3 min; float3 max; };
struct Sphere { float3 center; float radius; };
struct Plane { float3 normal; float distance; };
struct Frustum { Plane planes[6]; }; // Near, Far, Left, Right, Top, Bottom

// 相交测试
bool IntersectRayAABB(const Ray& ray, const AABB& aabb, float& tMin, float& tMax);
bool IntersectRaySphere(const Ray& ray, const Sphere& sphere, float& t);
bool IntersectSphereFrustum(const Sphere& sphere, const Frustum& frustum);
bool IntersectAABBFrustum(const AABB& aabb, const Frustum& frustum);
```

**3.6 SIMD 抽象层**

Phase 0 实现 Scalar fallback + SSE4.1 路径：

```cpp
namespace duct::math::simd {
enum class Backend { Scalar, SSE4_1, AVX2, NEON };
Backend DetectBackend();
// 内部使用，不暴露给上层
}
```

- `mat4 * mat4` 乘法：SSE4.1 实现 4 列并行乘法
- `mat4 * vec4` 变换：SSE4.1 实现
- 运行时检测 CPU 特性，自动选择最优路径
- Phase 0 不实现 AVX2 / NEON

**3.7 数学常量**

```cpp
namespace duct::math {
constexpr float kPi = 3.14159265358979323846f;
constexpr float kTwoPi = 2.0f * kPi;
constexpr float kHalfPi = kPi * 0.5f;
constexpr float kDeg2Rad = kPi / 180.0f;
constexpr float kRad2Deg = 180.0f / kPi;
constexpr float kEpsilon = 1e-6f;
}
```

**3.8 单元测试覆盖**

每个类型至少 5 个测试用例：

| 类型 | 测试用例示例 |
|------|------------|
| float3 | 构造、加减乘除、dot/cross、normalize、length、lerp |
| float4x4 | Identity、TRS 分解、LookAt、Perspective、Inverse、乘法结合律 |
| Quat | Identity、FromAxisAngle、Slerp、旋转向量、归一化 |
| Color | LinearToSRGB 往返、FromHex、Alpha 混合 |
| Geometry | Ray-AABB 命中/未命中、Sphere-Frustum 包含/排除 |
| MathUtils | clamp、smoothstep、isPowerOfTwo、nextPowerOfTwo |

#### 验收标准

1. 所有向量/矩阵/四元数运算编译通过，无警告
2. `float4x4::Perspective` 生成 Vulkan 兼容的投影矩阵（Z 范围 [0,1]，Y-down）
3. `Quat::Slerp` 在 t=0/0.5/1.0 时返回正确插值
4. SIMD SSE4.1 路径在支持的 CPU 上自动启用，Scalar fallback 在其他平台工作
5. 所有单元测试通过（每个类型 ≥5 个测试用例，总计 ≥40 个）

#### 关键决策

| # | 决策 | 选项 | 推荐 | 理由 |
|---|------|------|------|------|
| D3.1 | 数学库实现方式 | GLM 依赖 vs 自研 | **自研** | 完全控制内存布局和 SIMD 路径；避免 GLM 的 Vulkan 投影修正问题；学习价值高 |
| D3.2 | 列主序存储 | 行主序 vs 列主序 | **列主序** | 与 Vulkan/GLSL 一致，数据可直接 memcpy 到 GPU uniform |
| D3.3 | SIMD 策略 | 编译时宏 vs 运行时检测 | **运行时检测 + 函数指针** | 单一二进制兼容所有 CPU；函数指针 dispatch 开销极低（每帧仅几次矩阵乘法调用） |

---

### Task 4: Core Foundation — 内存分配器

**目标**：实现 `duct::memory` 命名空间下的基础分配器——Pool、Linear、默认分配器（malloc 封装）。

**输入**：Task 0 + Task 1（Result\<T\>、Assert）

**预计耗时**：2天

#### 文件清单

```
engine/core/memory/
├── allocator.h                     ← Allocator 基接口
├── default_allocator.h             ← malloc/free 封装
├── default_allocator.cpp
├── pool_allocator.h                ← 固定大小块池分配器
├── pool_allocator.cpp
├── linear_allocator.h              ← 线性/帧分配器
├── linear_allocator.cpp
├── memory.h                        ← 总头文件 + DUCT_NEW/DUCT_DELETE 宏
└── memory.cpp                      ← GetDefaultAllocator(), GetFrameAllocator()

tests/unit/
└── test_allocator.cpp              ← 分配器单元测试
```

#### 详细步骤

**4.1 Allocator 基接口**

```cpp
namespace duct::memory {
class Allocator {
public:
    virtual ~Allocator() = default;
    virtual void* Allocate(size_t size, size_t alignment = 16, const char* debugName = nullptr) = 0;
    virtual void Free(void* ptr) = 0;
    virtual size_t GetAllocatedSize(void* ptr) const = 0;
};
}
```

**4.2 DefaultAllocator**

- 封装 `aligned_alloc` / `_aligned_malloc`（Windows）
- Tracy 集成：`TracyAllocN(ptr, size, debugName)` / `TracyFreeN(ptr, debugName)`
- 统计：原子计数器 `totalAllocated_`, `peakAllocated_`, `allocationCount_`

**4.3 PoolAllocator**

- 固定大小块分配（用于 ECS 组件存储）
- 空闲链表管理
- 构造参数：`blockSize`, `maxBlocks`
- Debug: Guard bands (0xDEADBEEF)

**4.4 LinearAllocator**

- 帧分配器：指针递增分配，整体 Reset
- `Reset()` 在帧初调用
- Debug: Guard page 检测溢出（简化版：分配末尾填充 magic number）
- OOM 策略：`Fatal()`（帧分配器耗尽 = 单帧临时数据过多）

**4.5 全局访问**

```cpp
Allocator& GetDefaultAllocator();
Allocator& GetFrameAllocator(); // LinearAllocator, 每帧重置
```

**4.6 DUCT_NEW / DUCT_DELETE 宏**

```cpp
#define DUCT_NEW(allocator, Type, ...) \
    new ((allocator).Allocate(sizeof(Type), alignof(Type), #Type)) Type(__VA_ARGS__)

#define DUCT_DELETE(allocator, ptr) \
    do { if (ptr) { (ptr)->~Type(); (allocator).Free(ptr); } } while(0)
```

#### 验收标准

1. `DefaultAllocator` 分配/释放 1000 次无泄漏（统计计数归零）
2. `PoolAllocator` 分配固定大小块，Free 后可重用
3. `LinearAllocator` Reset 后偏移归零，再次分配从起始位置开始
4. Debug 构建下 Guard bands 检测到越界写入时触发 `DUCT_ASSERT`
5. Tracy 集成：分配/释放在 Tracy 内存图中可见（`DUCT_ENABLE_PROFILING` 开启时）

#### 关键决策

| # | 决策 | 选项 | 推荐 | 理由 |
|---|------|------|------|------|
| D4.1 | TLSF 分配器 | Phase 0 实现 vs 延后 | **延后至 Phase 2** | Phase 0 无 ECS 组件存储需求；DefaultAllocator (malloc) 足够 |
| D4.2 | Frame Allocator OOM | Fatal vs ReturnNull | **Fatal** | 帧分配器耗尽意味着单帧临时数据过多，无法安全继续 |

---

### Task 5: Core Foundation — CVar 系统 ✅ 已完成

**目标**：实现 `duct::config` 命名空间下的 CVar 系统——运行时可配置变量，支持 TOML 读取。

**状态**：✅ **已完成** — CVar 模板系统实现、TOML 解析、Registry 管理、单元测试全部通过

**输入**：Task 0 + Task 2（日志系统）

**实际耗时**：1天

#### 文件清单

```
engine/core/config/
├── cvar.h                          ← CVar<T> 模板 + CVarRegistry
├── cvar.cpp                        ← CVarRegistry 实现
└── cvar_loader.h                   ← TOML 加载接口

config/
└── engine.toml                     ← 引擎默认配置文件

tests/unit/
└── test_cvar.cpp                   ← CVar 单元测试
```

#### 详细步骤

**5.1 CVar\<T\> 模板**

```cpp
namespace duct::config {
enum class Flags : uint32_t { None = 0, Archive = 1, ReadOnly = 2, RequiresRestart = 4 };

template<typename T>
class CVar {
public:
    CVar(const char* name, T defaultValue, const char* description, Flags flags = Flags::None);
    T Get() const;
    Result<void> Set(T value);
    const char* GetName() const;
    Flags GetFlags() const;
};
}
```

**5.2 CVarRegistry**

- 全局单例，存储所有 CVar 的名称→值映射
- `RegisterCVar(name, type, defaultValue, description, flags)`
- `GetCVar(name)` → `CVarBase*`
- `ForEachCVar(callback)` — 遍历所有 CVar（编辑器用）

**5.3 TOML 加载**

- Phase 0 使用简化 TOML 解析（手写或 toml11）
- `LoadConfigFromTOML(path)` 返回 `Result<void>`，加载 `config/engine.toml` 并覆盖已注册 CVar 默认值
- 分层覆盖：`engine.toml` → `project.toml` → `user.toml` → 命令行参数

**5.4 Phase 0 必需 CVar**

| CVar 名 | 类型 | 默认值 | 说明 |
|---------|------|--------|------|
| `r.vsync` | int | 2 (Mailbox) | VSync 模式 |
| `r.clear_color` | float4 | (0.1, 0.1, 0.1, 1.0) | 清屏颜色 |
| `r.vulkan.debug_layers` | bool | true (Debug) / false (Release) | Vulkan 验证层 |
| `r.vulkan.enable_validation` | bool | true (Debug) | GPU-Assisted Validation |
| `app.window_width` | int | 1280 | 窗口宽度 |
| `app.window_height` | int | 720 | 窗口高度 |
| `app.window_title` | string | "Duct Engine" | 窗口标题 |
| `app.fullscreen` | bool | false | 全屏模式 |
| `log.level` | int | 0 (Verbose) | 日志级别 |

**5.5 engine.toml 示例**

```toml
[app]
window_width = 1280
window_height = 720
window_title = "Duct Engine"
fullscreen = false

[r]
vsync = 2  # 0=Off, 1=On, 2=Mailbox, 3=Adaptive
clear_color = [0.1, 0.1, 0.1, 1.0]

[r.vulkan]
debug_layers = true
enable_validation = true

[log]
level = 0  # 0=Verbose, 1=Debug, 2=Info, 3=Warn, 4=Error, 5=Fatal
```

#### 验收标准

1. `CVar<int> cv("test.int", 42, "test"); assert(cv.Get() == 42);` 编译运行通过
2. `assert(cv.Set(100).IsOk()); assert(cv.Get() == 100);` 编译运行通过
3. 从 `engine.toml` 加载后，`r.clear_color` CVar 值与文件一致
4. `CVarRegistry::ForEachCVar` 遍历所有已注册 CVar
5. `test_cvar` 单元测试通过

#### 关键决策

| # | 决策 | 选项 | 推荐 | 理由 |
|---|------|------|------|------|
| D5.1 | TOML 解析库 | toml11 vs 手写简化版 | **手写简化版** | Phase 0 仅需读取简单 key-value；toml11 引入完整依赖过重 |
| D5.2 | CVar 存储 | 模板实例化 vs type-erased 存储 | **type-erased** | CVarRegistry 需要统一存储不同类型的 CVar；使用 `std::any` 或自定义 variant |

---

### Task 6: Core Foundation — Profiler (Tracy 封装)

**目标**：封装 Tracy Profiler 宏，提供零开销的编译期开关。

**输入**：Task 0（构建系统）

**预计耗时**：0.5-1天

#### 文件清单

```
engine/core/profiler/
└── profiler.h                      ← Tracy 宏封装
```

#### 详细步骤

**6.1 profiler.h**

```cpp
#pragma once

#if DUCT_ENABLE_PROFILING
    #include <tracy/Tracy.hpp>

    #define PROFILE_SCOPE(name)       ZoneScopedN(name)
    #define PROFILE_FUNCTION()        ZoneScoped
    #define PROFILE_PLOT(name, val)   TracyPlot(name, val)
    #define PROFILE_ALLOC(ptr, size)  TracyAlloc(ptr, size)
    #define PROFILE_FREE(ptr)         TracyFree(ptr)
    #define PROFILE_FRAME_MARK()      FrameMark
    #define PROFILE_GPU_ZONE(cmd, name) TracyVkZone(g_TracyVkCtx, cmd, name)
#else
    #define PROFILE_SCOPE(name)       ((void)0)
    #define PROFILE_FUNCTION()        ((void)0)
    #define PROFILE_PLOT(name, val)   ((void)0)
    #define PROFILE_ALLOC(ptr, size)  ((void)0)
    #define PROFILE_FREE(ptr)         ((void)0)
    #define PROFILE_FRAME_MARK()      ((void)0)
    #define PROFILE_GPU_ZONE(cmd, name) ((void)0)
#endif
```

**6.2 CMake 集成**

```cmake
option(DUCT_ENABLE_PROFILING "Enable Tracy profiling" ON)

if(DUCT_ENABLE_PROFILING)
    find_package(tracy CONFIG REQUIRED)
    target_link_libraries(duct_core PUBLIC Tracy::TracyClient)
    target_compile_definitions(duct_core PUBLIC DUCT_ENABLE_PROFILING)
endif()
```

> Phase 0 GPU profiling (`PROFILE_GPU_ZONE`) 需要 Vulkan Command Buffer，在 Task 9 后才能使用。宏定义先行，实现后链接。

#### 验收标准

1. `DUCT_ENABLE_PROFILING=ON` 时 Tracy 编译链接成功
2. `DUCT_ENABLE_PROFILING=OFF` 时所有 PROFILE 宏为 no-op，无 Tracy 依赖
3. `PROFILE_SCOPE("Test")` 在 Tracy 中可见（连接 Tracy Server 后）
4. `PROFILE_ALLOC/PROFILE_FREE` 在 Tracy 内存图中可见

#### 关键决策

| # | 决策 | 选项 | 推荐 | 理由 |
|---|------|------|------|------|
| D6.1 | Tracy 默认启用 | ON vs OFF | **ON (Debug/Development), OFF (Release)** | 开发期需要 Profiling；Release 零开销 |

---

### Task 7: Core Foundation — VFS 基础 (PhysicalFileSystem)

**目标**：实现 `duct::vfs` 命名空间下的最小文件系统——仅 PhysicalFileSystem，无 Pak 支持。

**输入**：Task 0 + Task 1（Result\<T\>）

**预计耗时**：1-2天

#### 文件清单

```
engine/core/io/
├── vfs.h                           ← VFS 接口 + PhysicalFileSystem
├── vfs.cpp                         ← VFS 实现
├── file_handle.h                   ← FileHandle 定义
└── file_handle.cpp

tests/unit/
└── test_vfs.cpp                    ← VFS 单元测试
```

#### 详细步骤

**7.1 VFS 接口**

```cpp
namespace duct::vfs {
bool Mount(const char* physicalPath, const char* virtualPath, int priority = 0);
void Unmount(const char* virtualPath);

struct FileHandle {
    bool IsValid() const;
    size_t Read(void* buffer, size_t size);
    size_t Write(const void* buffer, size_t size);
    void Seek(size_t offset);
    size_t Tell() const;
    size_t Size() const;
    void Close();
};

Result<FileHandle> OpenRead(const char* virtualPath);
Result<FileHandle> OpenWrite(const char* virtualPath);
Result<std::string> ReadTextFile(const char* virtualPath);
Result<std::vector<uint8_t>> ReadBinaryFile(const char* virtualPath);
bool FileExists(const char* virtualPath);
}
```

**7.2 PhysicalFileSystem**

- 路径规范化：统一正斜杠 `/`，处理 `.` 和 `..`
- 挂载点管理：`virtualPath` → `physicalPath` 映射
- 逆序查找：后挂载优先级高

**7.3 Phase 0 限制**

- 无 Pak 文件支持
- 无异步 I/O（同步 `fread`/`fwrite`）
- 无文件监控（热重载留到 Phase 1 Shader System）
- 无内存映射（mmap 留到 Phase 2 Resource）

#### 验收标准

1. `vfs::Mount("assets", "/assets")` 后 `vfs::OpenRead("/assets/test.txt")` 成功
2. `vfs::ReadTextFile` 返回文件内容
3. `vfs::FileExists` 对存在/不存在的文件返回正确结果
4. 路径规范化：`/assets/../shaders/test.glsl` → `/shaders/test.glsl`
5. `test_vfs` 单元测试通过

#### 关键决策

| # | 决策 | 选项 | 推荐 | 理由 |
|---|------|------|------|------|
| D7.1 | Phase 0 VFS 范围 | 完整 VFS vs PhysicalFileSystem only | **PhysicalFileSystem only** | Pak/异步/mmap 均依赖后续模块；Phase 0 只需读配置文件和日志 |

---

### Task 8: Core Foundation — TypeRegistry 骨架

**目标**：实现 `duct::core::TypeRegistry` 单例——组件类型元数据注册表，为 ECS/Serialization 解耦提供共享接口。

**输入**：Task 0 + Task 1（Result\<T\>）

**预计耗时**：1天

#### 文件清单

```
engine/core/reflection/
├── type_registry.h                 ← TypeRegistry 类定义
└── type_registry.cpp               ← TypeRegistry 实现

tests/unit/
└── test_type_registry.cpp          ← TypeRegistry 单元测试
```

#### 详细步骤

**8.1 TypeRegistry 接口**

```cpp
namespace duct::core {
struct PropertyInfo {
    std::string_view name;
    size_t offset;
    size_t size;
    uint32_t typeHash;
};

struct ComponentTypeDesc {
    uint64_t typeHash;           // xxHash64 of type name
    std::string_view typeName;
    size_t size;
    size_t alignment;
    std::function<void(void*, void*)> moveConstruct;
    std::function<void(void*)> destruct;
    std::vector<PropertyInfo> properties;
};

class TypeRegistry {
public:
    static auto Instance() -> TypeRegistry&;
    auto RegisterComponent(ComponentTypeDesc desc) -> void;
    auto GetComponentType(uint64_t typeHash) -> const ComponentTypeDesc*;
    auto GetComponentType(std::string_view typeName) -> const ComponentTypeDesc*;
    auto ForEachComponent(std::function<void(const ComponentTypeDesc&)> callback) -> void;
    void Clear(); // 测试用
private:
    std::unordered_map<uint64_t, ComponentTypeDesc> typeMap_;
    std::unordered_map<std::string, uint64_t> nameMap_;
};
}
```

**8.2 Phase 0 限制**

- 无自动注册宏（Phase 2 ECS 实现 `DUCT_COMPONENT_REGISTER` 宏时添加）
- 无序列化回调（Phase 2 Serialization 添加）
- 仅提供注册和查询接口

#### 验收标准

1. `TypeRegistry::Instance()` 返回全局单例
2. 注册 `ComponentTypeDesc` 后可通过 `typeHash` 和 `typeName` 查询
3. `ForEachComponent` 遍历所有已注册类型
4. 重复注册同一 `typeHash` 时 `DUCT_ASSERT` 触发
5. `test_type_registry` 单元测试通过

#### 关键决策

| # | 决策 | 选项 | 推荐 | 理由 |
|---|------|------|------|------|
| D8.1 | TypeHash 算法 | xxHash64 vs FNV-1a vs std::hash | **xxHash64** | 与 Serialization 文档一致；分布均匀；运行时可用 |

---

### Task 9: Platform — SDL3 窗口与事件

**目标**：实现 `duct::platform` 命名空间下的 SDL3 窗口管理、事件总线、输入设备状态、计时器。

**输入**：Task 0 + Task 1 + Task 2（日志）+ Task 5（CVar）

**预计耗时**：2-3天

#### 文件清单

```
engine/platform/
├── platform.h                      ← Platform 总头文件
├── platform_init.h                 ← Platform::Init/Shutdown 接口
├── platform_init.cpp               ← Platform 初始化实现
├── window.h                        ← Window 类定义
├── window.cpp                      ← Window 实现
├── window_desc.h                   ← WindowDesc 结构体
├── display_manager.h               ← DisplayManager
├── display_manager.cpp
├── event_bus.h                     ← EventBus + Event variant
├── event_bus.cpp
├── input.h                         ← Input 系统（键盘/鼠标状态快照）
├── input.cpp
├── timer.h                         ← Timer (高精度计时)
├── timer.cpp
├── clipboard.h                     ← Clipboard 接口
├── clipboard.cpp
├── sdl3/
│   ├── sdl3_window.h               ← SDL3 Window 实现
│   ├── sdl3_window.cpp
│   ├── sdl3_input.h                ← SDL3 Input 实现
│   ├── sdl3_input.cpp
│   ├── sdl3_event_converter.h      ← SDL Event → duct Event 转换
│   └── sdl3_event_converter.cpp
└── native_handle.h                 ← NativeWindowHandle 定义

tests/unit/
├── test_window.cpp                 ← 窗口创建/销毁测试
├── test_event_bus.cpp              ← EventBus 测试
├── test_input.cpp                  ← Input 状态快照测试
└── test_timer.cpp                  ← Timer 精度测试
```

#### 详细步骤

**9.1 Platform::Init / Shutdown**

```cpp
namespace duct::platform {
struct PlatformInitDesc {
    std::string appName = "Duct Engine";
    int appVersionMajor = 0;
    int appVersionMinor = 1;
    int appVersionPatch = 0;
    bool enableAudio = false;
    bool enableGamepad = false; // Phase 0 不启用
};

Result<void> Init(const PlatformInitDesc& desc);
void Shutdown();
bool IsRunning();
}
```

Init 内部流程：
1. `SDL_SetAppMetadata(appName, version, "com.duct.engine")`
2. `SDL_Init(SDL_INIT_VIDEO | SDL_INIT_EVENTS)`
3. 初始化 DisplayManager
4. 创建主窗口
5. 初始化 EventBus (ring buffer)
6. 初始化 Input System
7. 初始化 Timer

**9.2 Window 类**

```cpp
namespace duct::platform {
class Window {
public:
    uint32_t GetID() const;
    int2 GetSize() const;              // 逻辑像素
    int2 GetFramebufferSize() const;   // 物理像素
    float GetDisplayScale() const;
    bool IsMinimized() const;
    bool IsFocused() const;
    void SetTitle(const char* title);
    void SetVSync(VsyncMode mode);

    // Vulkan 关键接口
    NativeWindowHandle GetNativeHandle() const;
    std::vector<const char*> GetRequiredVulkanExtensions() const;
    Result<VkSurfaceKHR> CreateVulkanSurface(VkInstance instance) const;

private:
    SDL_Window* sdlWindow_ = nullptr;
    // ...
};
}
```

**9.3 WindowDesc**

```cpp
struct WindowDesc {
    std::string title = "Duct Engine";
    uint32_t width = 1280;
    uint32_t height = 720;
    bool resizable = true;
    bool fullscreen = false;
    bool highDPI = true;
    VsyncMode vsync = VsyncMode::Mailbox;
};

enum class VsyncMode { Off = 0, On = 1, Mailbox = 2, Adaptive = 3 };
```

**9.4 EventBus**

```cpp
namespace duct::platform {
struct Event {
    // 使用 std::variant
    // Phase 0 事件子集:
    //   WindowResize, WindowClose, WindowFocus, WindowDPIChanged
    //   KeyDown, KeyUp, TextInput
    //   MouseMove, MouseButtonDown, MouseButtonUp, MouseWheel
    //   Quit
};

class EventBus {
public:
    void PushEvent(const Event& event);
    size_t PollEvents(std::span<Event> outBuffer); // 返回本帧事件数
    void Clear(); // 帧末清空
private:
    static constexpr size_t kCapacity = 4096;
    std::array<Event, kCapacity> buffer_;
    std::atomic<uint32_t> writeIndex_{0};
    uint32_t readIndex_ = 0;
};
}
```

**9.5 Input 系统（Phase 0 简化版）**

Phase 0 仅实现原始设备状态快照，不实现 ActionMap：

```cpp
namespace duct::platform {
class Input {
public:
    // 每帧初调用，从 SDL 事件更新状态
    void Update(const Event& event);
    void EndFrame(); // 清除 pressed/released 标志

    // 键盘
    bool GetKeyDown(KeyCode key) const;   // 本帧刚按下
    bool GetKeyUp(KeyCode key) const;     // 本帧刚释放
    bool GetKeyHeld(KeyCode key) const;   // 持续按住

    // 鼠标
    float2 GetMousePosition() const;
    float2 GetMouseDelta() const;
    float2 GetMouseWheel() const;
    bool GetMouseButtonDown(int button) const;
    bool GetMouseButtonUp(int button) const;
    bool GetMouseButtonHeld(int button) const;

private:
    // KeyboardState: bitset for keysDown, keysPressed, keysReleased
    // MouseState: position, delta, wheel, buttons
};
}
```

**9.6 Timer**

```cpp
namespace duct::platform {
class Timer {
public:
    float Tick();                    // 返回 deltaTime（秒）
    float GetDeltaTime() const;
    float GetSmoothDeltaTime() const;
    float GetTotalTime() const;
    float GetFPS() const;
    uint64_t GetFrameCount() const;
    void SetTimeScale(float scale);
    float GetTimeScale() const;
    float GetFixedTimestep() const;
    float GetAccumulator() const;
private:
    uint64_t frequency_ = 0;
    uint64_t lastTime_ = 0;
    float totalTime_ = 0.0f;
    float deltaTime_ = 0.0f;
    float smoothDeltaTime_ = 0.0f;
    float timeScale_ = 1.0f;
    float fixedTimestep_ = 1.0f / 60.0f;
    float accumulator_ = 0.0f;
    uint64_t frameCount_ = 0;
};
}
```

**9.7 SDL3 Event Converter**

将 `SDL_Event` 转换为 `duct::platform::Event`：

| SDL Event | duct Event |
|-----------|-----------|
| `SDL_EVENT_WINDOW_RESIZED` | `WindowResize` |
| `SDL_EVENT_WINDOW_CLOSE_REQUESTED` | `WindowClose` |
| `SDL_EVENT_WINDOW_MOUSE_OVER` / `FOCUS_*` | `WindowFocus` |
| `SDL_EVENT_WINDOW_PIXEL_SIZE_CHANGED` | `WindowDPIChanged` |
| `SDL_EVENT_KEY_DOWN` / `UP` | `KeyDown` / `KeyUp` |
| `SDL_EVENT_MOUSE_MOTION` | `MouseMove` |
| `SDL_EVENT_MOUSE_BUTTON_DOWN` / `UP` | `MouseButtonDown` / `MouseButtonUp` |
| `SDL_EVENT_MOUSE_WHEEL` | `MouseWheel` |
| `SDL_EVENT_QUIT` | `Quit` |

**9.8 NativeWindowHandle**

```cpp
struct NativeWindowHandle {
    void* handle = nullptr; // HWND (Windows) / Window (X11) / wl_surface* (Wayland)
};
```

#### 验收标准

1. `Platform::Init()` 后 SDL3 窗口弹出，标题为 "Duct Engine"
2. 窗口可调整大小，关闭按钮触发 `WindowClose` 事件
3. 键盘/鼠标事件正确转换为 `duct::platform::Event`
4. `Input::GetKeyDown(Key::Escape)` 在按下 Escape 时返回 true
5. `Timer::Tick()` 返回合理的 deltaTime（~16ms @60fps）
6. DPI 变化事件在窗口拖到不同 DPI 显示器时触发
7. `Window::CreateVulkanSurface()` 返回有效的 `VkSurfaceKHR`
8. 所有单元测试通过

#### 关键决策

| # | 决策 | 选项 | 推荐 | 理由 |
|---|------|------|------|------|
| D9.1 | ActionMap 实现 | Phase 0 实现 vs 延后 | **延后至 Phase 2** | ActionMap 需要 JSON 解析 + Context Stack，复杂度高；Phase 0 仅需原始输入 |
| D9.2 | 多窗口支持 | Phase 0 实现 vs 延后 | **延后至 Phase 4** | 编辑器需要多窗口，但 Phase 0 仅需主窗口 |
| D9.3 | Gamepad 支持 | Phase 0 实现 vs 延后 | **延后至 Phase 3** | Phase 0 仅需键盘+鼠标；Gamepad 需要 SDL3 Gamepad 子系统 |

---

### Task 10: RHI — Vulkan Device 初始化

**目标**：实现 `duct::rhi` 命名空间下的 Vulkan 1.3 Device 初始化——Instance、PhysicalDevice 选择、Device 创建、Queue 获取。

**输入**：Task 0 + Task 1 + Task 2 + Task 9（窗口 + Vulkan Surface）

**预计耗时**：3-5天

#### 文件清单

```
engine/rendering/rhi/
├── rhi_device.h                    ← RHIDevice 抽象接口
├── rhi_config.h                    ← RHIConfig 结构体
├── rhi_types.h                     ← RHI 公共类型定义
├── rhi_enums.h                     ← RHI 枚举定义
├── rhi_buffer.h                    ← RHIBuffer 定义（Phase 0 占位）
├── rhi_texture.h                   ← RHITexture 定义（Phase 0 占位）
├── rhi_command_list.h              ← RHICommandList 定义（Phase 0 占位）
├── rhi_swapchain.h                 ← RHISwapchain 定义（Phase 0 占位）
└── rhi_stats.h                     ← RHIStats 统计信息

engine/rendering/vulkan/
├── vk_device.h                     ← VulkanDevice 类声明
├── vk_device.cpp                   ← VulkanDevice 实现
├── vk_instance.h                   ← VulkanInstance 封装
├── vk_instance.cpp
├── vk_physical_device.h            ← PhysicalDevice 选择逻辑
├── vk_physical_device.cpp
├── vk_queue.h                      ← Queue 家族管理
├── vk_queue.cpp
├── vk_swapchain.h                  ← VulkanSwapchain 声明（Phase 0 占位）
├── vk_swapchain.cpp
├── vk_debug.h                      ← Vulkan Debug Utils / Validation Layers
├── vk_debug.cpp
├── vk_common.h                     ← Vulkan 公共工具 (CheckResult, etc.)
└── vk_common.cpp

tests/unit/
└── test_rhi_device.cpp             ← RHI Device 初始化测试
```

#### 详细步骤

**10.1 RHIConfig**

```cpp
namespace duct::rhi {
struct RHIConfig {
    bool enableValidation = true;
    bool enableGPUVSync = true;
    bool enableHDR = false;
    uint32_t maxFramesInFlight = 2;
    VsyncMode vsyncMode = VsyncMode::Mailbox;
};
}
```

**10.2 VulkanInstance 创建**

```cpp
class VulkanInstance {
public:
    Result<void> Init(const RHIConfig& config);
    void Shutdown();
    VkInstance GetHandle() const { return instance_; }

private:
    VkInstance instance_ = VK_NULL_HANDLE;
    VkDebugUtilsMessengerEXT debugMessenger_ = VK_NULL_HANDLE;
};
```

创建流程：
1. 获取 SDL3 所需的 Vulkan Instance 扩展：`SDL_Vulkan_GetInstanceExtensions()`
2. 添加 `VK_EXT_debug_utils` 扩展（Debug 模式）
3. 启用 `VK_KHR_surface` + 平台特定 surface 扩展
4. 启用验证层：`VK_LAYER_KHRONOS_validation`（Debug 模式）
5. 验证层配置：GPU-Assisted Validation（可选，通过 `VK_EXT_validation_features`）
6. `vkCreateInstance()`

**10.3 PhysicalDevice 选择**

```cpp
struct PhysicalDeviceInfo {
    VkPhysicalDevice handle;
    std::string name;
    VkPhysicalDeviceProperties properties;
    VkPhysicalDeviceFeatures features;
    VkPhysicalDeviceMemoryProperties memoryProperties;
    uint32_t graphicsQueueFamily;
    uint32_t computeQueueFamily;
    uint32_t transferQueueFamily;
    bool supportsDynamicRendering;
    bool supportsTimelineSemaphores;
    bool supportsSynchronization2;
};
```

选择策略：
1. 枚举所有 `VkPhysicalDevice`
2. 检查必需特性：Vulkan 1.3、Dynamic Rendering、Timeline Semaphores、Synchronization2
3. 检查 Queue 家族：必须有 Graphics Queue
4. 优先选择独立 GPU（`discreteGPU`）
5. 若无独立 GPU，选择集成 GPU
6. 返回 `Result<PhysicalDeviceInfo>`

**10.4 Vulkan Device 创建**

```cpp
class VulkanDevice {
public:
    Result<void> Init(VkInstance instance, const PhysicalDeviceInfo& physInfo, const RHIConfig& config);
    void Shutdown();
    VkDevice GetHandle() const { return device_; }
    VkQueue GetGraphicsQueue() const { return graphicsQueue_; }
    uint32_t GetGraphicsQueueFamily() const { return graphicsQueueFamily_; }

private:
    VkDevice device_ = VK_NULL_HANDLE;
    VkQueue graphicsQueue_ = VK_NULL_HANDLE;
    uint32_t graphicsQueueFamily_ = UINT32_MAX;
};
```

创建流程：
1. 启用 Vulkan 1.3 特性：
   - `dynamicRendering = VK_TRUE`
   - `timelineSemaphore = VK_TRUE`
   - `synchronization2 = VK_TRUE`
   - `scalarBlockLayout = VK_TRUE`（如支持）
2. 启用设备扩展：
   - `VK_KHR_swapchain`
   - `VK_EXT_descriptor_indexing`（Phase 1 需要，Phase 0 声明）
   - `VK_EXT_debug_utils`（Debug 模式）
3. 创建 Queue：Graphics Queue（必须），Compute Queue（如独立），Transfer Queue（如独立）
4. `vkCreateDevice()`

**10.5 Vulkan Debug Utils**

```cpp
namespace duct::rhi::vulkan {
void SetObjectName(VkDevice device, uint64_t objectHandle,
                   VkObjectType objectType, const char* name);
void BeginCmdLabel(VkCommandBuffer cmd, const char* name, float r, float g, float b);
void EndCmdLabel(VkCommandBuffer cmd);
}
```

**10.6 错误处理**

```cpp
// Vulkan Result 检查
#define VK_CHECK(expr) \
    do { VkResult result = (expr); \
         if (result != VK_SUCCESS) { \
             DUCT_LOG_ERROR({"RHI"}, "Vulkan error: %s (%d)", #expr, result); \
             return Result<void>::Err(ErrorCode::DeviceLost, "Vulkan operation failed"); \
         } \
    } while(0)
```

**10.7 GPUFeatureProfile 检测**

Phase 0 简化版：检测 Vulkan 1.3 支持和必需特性。完整 GPUFeatureProfile（Tier 1/2/3）留到 Phase 1。

```cpp
struct GPUFeatureProfile {
    bool supportsVulkan13;
    bool supportsDynamicRendering;
    bool supportsTimelineSemaphores;
    bool supportsDescriptorIndexing;
    uint64_t vramBudgetBytes;
    std::string deviceName;
};

Result<GPUFeatureProfile> DetectGPUFeatureProfile(VkPhysicalDevice physicalDevice);
```

#### 验收标准

1. `VulkanInstance::Init()` 成功创建 VkInstance，验证层在 Debug 模式下启用
2. `PhysicalDevice` 选择逻辑优先选择独立 GPU
3. `VulkanDevice::Init()` 成功创建 VkDevice，启用 Vulkan 1.3 特性
4. Graphics Queue 获取成功
5. 不支持 Vulkan 1.3 的 GPU 返回 `Result::Err` 而非崩溃
6. Debug 模式下 `VK_LAYER_KHRONOS_validation` 无初始化错误
7. `test_rhi_device` 单元测试通过

#### 关键决策

| # | 决策 | 选项 | 推荐 | 理由 |
|---|------|------|------|------|
| D10.1 | Vulkan 1.3 降级路径 | 支持 1.2 降级 vs 1.3 only | **1.3 only** | Dynamic Rendering / Timeline Semaphores / Synchronization2 是核心特性；2024+ GPU 均支持 1.3 |
| D10.2 | VMA 集成时机 | Phase 0 vs Phase 1 | **Phase 0 声明，Phase 1 使用** | Phase 0 不创建 Buffer/Texture，但 VMA 头文件和链接在构建系统中就绪 |
| D10.3 | Compute/Transfer Queue | Phase 0 获取 vs 延后 | **Phase 0 获取** | Queue 家族选择在 Device 创建时确定，后续无法更改 |

---

### Task 11: RHI — Vulkan 交换链与清屏

**目标**：实现 Vulkan Swapchain 创建/重建、Dynamic Rendering 清屏、帧提交与呈现。

**输入**：Task 10（Vulkan Device）+ Task 9（窗口 + Surface）

**预计耗时**：2-3天

#### 文件清单

```
engine/rendering/vulkan/
├── vk_swapchain.h                  ← VulkanSwapchain 完整实现
├── vk_swapchain.cpp
├── vk_frame.h                      ← FrameContext (per-frame 同步资源)
├── vk_frame.cpp
├── vk_render_pass.h                ← Dynamic Rendering 清屏封装
└── vk_render_pass.cpp

engine/rendering/rhi/
├── rhi_swapchain.h                 ← RHISwapchain 接口更新
└── rhi_command_list.h              ← RHICommandList 接口更新

tests/unit/
└── test_rhi_swapchain.cpp          ← Swapchain 测试
```

#### 详细步骤

**11.1 VulkanSwapchain**

```cpp
class VulkanSwapchain {
public:
    Result<void> Init(VkDevice device, VkPhysicalDevice physicalDevice,
                      VkSurfaceKHR surface, uint32_t width, uint32_t height,
                      VsyncMode vsync);
    void Shutdown();
    Result<void> Resize(uint32_t width, uint32_t height);

    // 帧操作
    Result<uint32_t> AcquireNextImage(VkSemaphore signalSemaphore);
    void Present(VkQueue queue, uint32_t imageIndex, VkSemaphore waitSemaphore);

    // 查询
    VkSwapchainKHR GetHandle() const { return swapchain_; }
    VkFormat GetFormat() const { return surfaceFormat_.format; }
    VkExtent2D GetExtent() const { return extent_; }
    uint32_t GetImageCount() const { return imageCount_; }
    VkImageView GetImageView(uint32_t index) const;

private:
    VkSwapchainKHR swapchain_ = VK_NULL_HANDLE;
    std::vector<VkImage> images_;
    std::vector<VkImageView> imageViews_;
    VkFormat surfaceFormat_;
    VkExtent2D extent_;
    uint32_t imageCount_ = 0;
    VsyncMode vsyncMode_;
};
```

创建流程：
1. 查询 Surface 能力：`vkGetPhysicalDeviceSurfaceCapabilitiesKHR`
2. 选择 Surface Format：优先 `VK_FORMAT_B8G8R8A8_SRGB` + `VK_COLOR_SPACE_SRGB_NONLINEAR_KHR`
3. 选择 Present Mode：Mailbox > FIFO > Immediate
4. 选择 Image Count：minImageCount + 1（三缓冲）
5. 创建 Swapchain：`vkCreateSwapchainKHR`
6. 获取 Swapchain Images：`vkGetSwapchainImagesKHR`
7. 为每个 Image 创建 ImageView

**11.2 Resize 流程**

1. `vkDeviceWaitIdle(device)` — 等待 GPU 完成
2. 销毁旧 ImageView
3. 销毁旧 Swapchain
4. 重新查询 Surface 能力
5. 创建新 Swapchain
6. 创建新 ImageView

> **触发时机**：`WindowResize` 事件或 `WindowDPIChanged` 事件。

**11.3 FrameContext (per-frame 同步)**

```cpp
struct FrameContext {
    VkCommandPool commandPool = VK_NULL_HANDLE;
    VkCommandBuffer commandBuffer = VK_NULL_HANDLE;
    VkSemaphore imageAvailableSemaphore = VK_NULL_HANDLE;
    VkSemaphore renderFinishedSemaphore = VK_NULL_HANDLE;
    VkFence inFlightFence = VK_NULL_HANDLE;
    bool isFirstUse = true;
};

class FrameContextManager {
public:
    Result<void> Init(VkDevice device, uint32_t graphicsQueueFamily, uint32_t maxFramesInFlight);
    void Shutdown();
    FrameContext& GetCurrentFrame();
    void AdvanceFrame();
private:
    std::vector<FrameContext> frames_;
    uint32_t currentFrame_ = 0;
    uint32_t maxFramesInFlight_ = 2;
};
```

**11.4 Dynamic Rendering 清屏**

```cpp
namespace duct::rhi::vulkan {
void ClearScreen(VkCommandBuffer cmd, VkImageView colorAttachment,
                 VkExtent2D extent, const float clearColor[4]);
}
```

实现：
1. 插入 Image Layout 转换屏障：`UNDEFINED` → `COLOR_ATTACHMENT_OPTIMAL`
2. `vkCmdBeginRendering` — 使用 `VkRenderingInfo`：
   - `colorAttachmentCount = 1`
   - `pColorAttachments`: `loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR`, `storeOp = VK_ATTACHMENT_STORE_OP_STORE`
   - `clearValue` = CVar `r.clear_color` 的值
3. `vkCmdEndRendering`
4. 插入 Image Layout 转换屏障：`COLOR_ATTACHMENT_OPTIMAL` → `PRESENT_SRC_KHR`

**11.5 帧提交与呈现**

```
每帧流程:
1. vkWaitForFences(inFlightFence)           ← 等待上一帧完成
2. vkResetFences(inFlightFence)
3. vkAcquireNextImageKHR(signal: imageAvailableSemaphore)
4. vkResetCommandBuffer / vkResetCommandPool
5. vkBeginCommandBuffer
6. ClearScreen(cmd, swapchainImageView, extent, clearColor)
7. vkEndCommandBuffer
8. VkSubmitInfo:
     wait: imageAvailableSemaphore (COLOR_ATTACHMENT_OUTPUT)
     signal: renderFinishedSemaphore (COLOR_ATTACHMENT_OUTPUT)
     fence: inFlightFence
9. vkQueueSubmit(graphicsQueue, submitInfo)
10. VkPresentInfoKHR:
      wait: renderFinishedSemaphore
11. vkQueuePresentKHR(graphicsQueue, presentInfo)
12. AdvanceFrame()
```

**11.6 CVar 集成**

清屏颜色通过 CVar `r.clear_color` 配置：

```cpp
// 在 ClearScreen 中读取
auto& clearColorCVar = config::CVar<float4>::Get("r.clear_color");
float clearColor[4] = {
    clearColorCVar.Get().x,
    clearColorCVar.Get().y,
    clearColorCVar.Get().z,
    clearColorCVar.Get().w
};
```

#### 验收标准

1. Swapchain 创建成功，获取到正确数量的 Image（2 或 3）
2. 窗口内显示纯色（默认深灰色 (0.1, 0.1, 0.1)）
3. 修改 `r.clear_color` CVar 后下一帧颜色变化
4. 窗口大小变化时 Swapchain 正确重建，无验证层错误
5. 窗口最小化时不渲染（跳过 AcquireNextImage），恢复后正常渲染
6. Debug 模式下 `VK_LAYER_KHRONOS_validation` 无任何错误/警告
7. `test_rhi_swapchain` 单元测试通过

#### 关键决策

| # | 决策 | 选项 | 推荐 | 理由 |
|---|------|------|------|------|
| D11.1 | 同步原语 | Fence + Binary Semaphore vs Timeline Semaphore | **Fence + Binary Semaphore (Phase 0)** | Timeline Semaphore 更优但实现复杂；Phase 0 用经典 Fence+Semaphore，Phase 1 迁移到 Timeline |
| D11.2 | Present Mode 降级 | Mailbox only vs 自动降级 | **自动降级** | Mailbox → FIFO → Immediate；不同 GPU 支持不同，必须降级 |
| D11.3 | Surface Format | SRGB only vs HDR 支持 | **SRGB only (Phase 0)** | HDR 需要 R16G16B16A16_SFLOAT + Extended Color Space，Phase 0 不需要 |

---

### Task 12: Application — 游戏循环

**目标**：实现 `duct_runtime` 可执行文件的完整游戏循环——从 `main()` 到清屏的端到端链路。

**输入**：Task 9（Platform）+ Task 10（RHI Device）+ Task 11（Swapchain）

**预计耗时**：1-2天

#### 文件清单

```
engine/application/
├── application.h                   ← Application 类定义
├── application.cpp                 ← Application 实现
├── game_loop.h                     ← GameLoop 定义
└── game_loop.cpp                   ← GameLoop 实现

runtime-app/
├── main.cpp                        ← 入口函数（更新）
└── CMakeLists.txt                  ← 更新链接

config/
└── engine.toml                     ← 更新默认配置
```

#### 详细步骤

**12.1 Application 类**

```cpp
namespace duct::app {
class Application {
public:
    Result<void> Init();
    void Run();
    void Shutdown();
    void RequestExit();

private:
    bool isRunning_ = false;
    platform::Platform platform_;
    rhi::VulkanDevice rhiDevice_;
    rhi::VulkanSwapchain swapchain_;
    platform::Timer timer_;
    platform::Input input_;
    platform::EventBus eventBus_;
};
}
```

**12.2 初始化顺序**

```
Application::Init():
  1. config::CVarRegistry::Init()           ← 加载 engine.toml
  2. log::Init()                             ← 初始化日志系统
  3. platform::Init(desc)                    ← SDL3 初始化 + 窗口创建
  4. rhi::VulkanInstance::Init()             ← Vulkan Instance
  5. window.CreateVulkanSurface(instance)    ← Vulkan Surface
  6. rhi::VulkanDevice::Init()              ← Vulkan Device
  7. rhi::VulkanSwapchain::Init()           ← Swapchain
  8. rhi::FrameContextManager::Init()       ← 帧同步资源
  9. DUCT_LOG_INFO({"App"}, "Duct Engine initialized")
```

**12.3 游戏循环**

```cpp
void Application::Run() {
    isRunning_ = true;
    while (isRunning_) {
        PROFILE_SCOPE("Frame");

        // 1. 事件处理
        PROFILE_SCOPE("PollEvents");
        eventBus_.Clear();
        SDL_Event sdlEvent;
        while (SDL_PollEvent(&sdlEvent)) {
            auto event = ConvertEvent(sdlEvent);
            eventBus_.PushEvent(event);
            input_.Update(event);
        }

        // 2. 处理引擎事件
        ProcessEvents(); // WindowClose → RequestExit, WindowResize → Swapchain Resize

        // 3. 固定更新（Phase 0 无物理，跳过）
        // timer_.Tick();
        // while (timer_.GetAccumulator() >= timer_.GetFixedTimestep()) { ... }

        // 4. 可变更新（Phase 0 无游戏逻辑，跳过）

        // 5. 渲染
        PROFILE_SCOPE("Render");
        RenderFrame();

        // 6. 帧末
        input_.EndFrame();
        timer_.Tick();
        PROFILE_FRAME_MARK();
    }
}
```

**12.4 关闭顺序**

```
Application::Shutdown():
  1. rhi::FrameContextManager::Shutdown()   ← 等待 GPU 完成
  2. vkDeviceWaitIdle()                     ← GPU 安全
  3. rhi::VulkanSwapchain::Shutdown()       ← 销毁 Swapchain
  4. rhi::VulkanDevice::Shutdown()          ← 销毁 Device
  5. vkDestroySurfaceKHR()                  ← 销毁 Surface
  6. rhi::VulkanInstance::Shutdown()        ← 销毁 Instance
  7. platform::Shutdown()                   ← 销毁窗口 + SDL_Quit
  8. log::Shutdown()                        ← 最后关闭日志
```

**12.5 main.cpp**

```cpp
#include "application/application.h"

int main(int argc, char** argv) {
    duct::app::Application app;

    auto initResult = app.Init();
    if (!initResult) {
        DUCT_LOG_FATAL({"App"}, "Initialization failed: %s", initResult.GetMessage().data());
        return 1;
    }

    app.Run();
    app.Shutdown();
    return 0;
}
```

#### 验收标准

1. `duct_runtime` 启动后弹出窗口，显示清屏颜色
2. 窗口关闭按钮正常退出程序，无崩溃
3. 窗口大小变化时 Swapchain 重建，渲染继续
4. 窗口最小化后恢复，渲染正常
5. `DUCT_LOG_INFO` 输出初始化成功消息
6. Tracy 中可见帧标记（连接 Tracy Server 后）
7. 无内存泄漏（Debug 构建下 Allocator 统计归零）

#### 关键决策

| # | 决策 | 选项 | 推荐 | 理由 |
|---|------|------|------|------|
| D12.1 | Game Loop 位置 | Application 类 vs main.cpp | **Application 类** | 封装初始化/关闭顺序；editor-app 和 runtime-app 共享 |
| D12.2 | 固定时间步进 | Phase 0 实现 vs 延后 | **Phase 0 骨架** | Timer 支持累加器，但 Phase 0 无物理系统，仅记录 deltaTime |

---

### Task 13: 测试基础设施与 CI

**目标**：集成 doctest 测试框架，建立 CI pipeline，确保跨平台构建和测试通过。

**输入**：所有前置 Task 完成

**预计耗时**：2-3天

#### 文件清单

```
tests/
├── CMakeLists.txt                  ← 测试总 CMake
├── unit/
│   ├── CMakeLists.txt              ← 单元测试 CMake
│   ├── test_result.cpp             ← (Task 1)
│   ├── test_assert.cpp             ← (Task 1)
│   ├── test_log.cpp                ← (Task 2)
│   ├── test_vec2.cpp               ← (Task 3)
│   ├── test_vec3.cpp               ← (Task 3)
│   ├── test_vec4.cpp               ← (Task 3)
│   ├── test_mat3.cpp               ← (Task 3)
│   ├── test_mat4.cpp               ← (Task 3)
│   ├── test_quat.cpp               ← (Task 3)
│   ├── test_color.cpp              ← (Task 3)
│   ├── test_geometry.cpp           ← (Task 3)
│   ├── test_math_utils.cpp         ← (Task 3)
│   ├── test_allocator.cpp          ← (Task 4)
│   ├── test_cvar.cpp               ← (Task 5)
│   ├── test_vfs.cpp                ← (Task 7)
│   ├── test_type_registry.cpp      ← (Task 8)
│   ├── test_event_bus.cpp          ← (Task 9)
│   ├── test_timer.cpp              ← (Task 9)
│   ├── test_rhi_device.cpp         ← (Task 10)
│   └── test_rhi_swapchain.cpp      ← (Task 11)
├── integration/
│   ├── CMakeLists.txt              ← 集成测试 CMake
│   └── test_full_pipeline.cpp      ← 端到端测试：Init → Window → Vulkan → Clear → Shutdown
└── benchmark/
    └── CMakeLists.txt              ← 性能基准测试（Phase 0 骨架）

.github/
└── workflows/
    └── ci.yml                      ← GitHub Actions CI 配置
```

#### 详细步骤

**13.1 doctest 集成**

```cmake
# tests/CMakeLists.txt
find_package(doctest CONFIG REQUIRED)

# 单元测试可执行文件
add_executable(duct_tests
    unit/test_result.cpp
    unit/test_assert.cpp
    unit/test_log.cpp
    unit/test_vec2.cpp
    # ... 所有测试文件
)
target_link_libraries(duct_tests PRIVATE
    duct_core duct_platform duct_rhi
    doctest::doctest
)

# 注册到 CTest
enable_testing()
add_test(NAME duct_tests COMMAND duct_tests)
```

**13.2 测试分类**

| 类别 | 标签 | 需要 GPU | 需要 Window | 示例 |
|------|------|---------|------------|------|
| Unit | `[unit]` | ✗ | ✗ | math, allocator, cvar, vfs |
| Unit+GPU | `[rhi]` | ✓ | ✗ | rhi_device, rhi_swapchain |
| Integration | `[integration]` | ✓ | ✓ | full_pipeline |

doctest 标签过滤：
```bash
# 仅运行纯 CPU 单元测试（CI 无 GPU 环境）
./duct_tests -tc="unit"

# 运行所有测试（本地开发机）
./duct_tests
```

**13.3 RHI 测试策略**

RHI 测试需要 Vulkan 设备，CI 环境使用 SwiftShader：

```cmake
# SwiftShader 环境变量
set(ENV{VK_ICD_FILENAMES} "$ENV{VULKAN_SDK}/swiftshader/vk_swiftshader_icd.json")
```

> **注意**：SwiftShader 仅用于 RHI 单元测试（Device 创建、Swapchain 创建验证）。Golden Image 测试必须用真实 GPU。

**13.4 集成测试：test_full_pipeline.cpp**

```cpp
TEST_CASE("Full Pipeline: Init → Window → Vulkan → Clear → Shutdown") {
    // 1. 初始化所有子系统
    auto appResult = duct::app::Application::Create();
    REQUIRE(appResult.IsOk());

    // 2. 渲染 10 帧
    auto& app = appResult.Unwrap();
    for (int i = 0; i < 10; ++i) {
        app.RenderFrame();
    }

    // 3. 关闭
    app.Shutdown();
    // 无崩溃 = 通过
}
```

**13.5 GitHub Actions CI**

```yaml
# .github/workflows/ci.yml
name: CI

on: [push, pull_request]

jobs:
  build-windows:
    runs-on: windows-latest
    steps:
      - uses: actions/checkout@v4
      - name: Setup vcpkg
        uses: lukka/run-vcpkg@v11
      - name: Configure
        run: cmake -B build -S . -DCMAKE_TOOLCHAIN_FILE=$VCPKG_ROOT/scripts/buildsystems/vcpkg.cmake
      - name: Build
        run: cmake --build build --config Debug
      - name: Test (CPU only)
        run: ctest --test-dir build -L "unit" --output-on-failure

  build-linux:
    runs-on: ubuntu-latest
    steps:
      - uses: actions/checkout@v4
      - name: Install dependencies
        run: sudo apt-get install -y libx11-dev libxrandr-dev libwayland-dev libxkbcommon-dev
      - name: Setup vcpkg
        uses: lukka/run-vcpkg@v11
      - name: Configure
        run: cmake -B build -S . -DCMAKE_TOOLCHAIN_FILE=$VCPKG_ROOT/scripts/buildsystems/vcpkg.cmake
      - name: Build
        run: cmake --build build --config Debug
      - name: Test (CPU only)
        run: ctest --test-dir build -L "unit" --output-on-failure
```

**13.6 Golden Image 测试骨架**

Phase 0 仅创建目录和接口，不实现内容：

```
tests/regression/
└── golden_images/
    └── .gitkeep                    ← 占位文件
```

**13.7 性能基准测试骨架**

Phase 0 仅创建目录和 CMake target：

```cmake
# tests/benchmark/CMakeLists.txt
add_executable(duct_bench
    # Phase 0 空
)
```

#### 验收标准

1. `ctest` 运行所有单元测试通过
2. `ctest -L unit` 仅运行 CPU 测试（无需 GPU）
3. GitHub Actions CI 在 Windows + Linux 上绿灯
4. SwiftShader 环境下 RHI 单元测试通过
5. 集成测试 `test_full_pipeline` 在本地 GPU 环境通过
6. 测试覆盖率：math (100%), allocator (100%), log (80%), cvar (80%), vfs (80%)

#### 关键决策

| # | 决策 | 选项 | 推荐 | 理由 |
|---|------|------|------|------|
| D13.1 | 测试框架 | Catch2 vs doctest | **doctest** | 编译极快（单头文件），与 Catch2 语法兼容，架构文档指定 |
| D13.2 | CI GPU 测试 | SwiftShader vs self-hosted GPU | **SwiftShader (Phase 0)** | GitHub Actions 无 GPU；SwiftShader 足够验证 Device/Swapchain 创建 |
| D13.3 | Golden Image | Phase 0 实现 vs 骨架 | **骨架** | Phase 0 无渲染内容（仅清屏），Golden Image 无意义 |

---

## 阶段里程碑 (Milestones)

| 里程碑 | 验收标准 | 预计时间 | 依赖 Task |
|--------|---------|---------|-----------|
| **M0: 构建系统** | `cmake --build` 成功，生成 `duct_core.lib` / `duct_platform.lib` / `duct_rhi.lib`，编译无错误无警告 | Week 1 | Task 0 |
| **M1: 数学+日志+内存** | 运行 `duct_tests`，math/log/allocator 测试全部通过；日志输出到控制台和文件 | Week 2 | Task 1–4, 6–8 |
| **M2: 窗口** | SDL3 窗口弹出，可处理键盘/鼠标事件，可关闭，Timer 输出合理 deltaTime | Week 3 | Task 5, 9 |
| **M3: Vulkan 清屏** | 窗口内显示纯色（CVar 可配置颜色），无验证层错误，窗口大小变化时 Swapchain 重建 | Week 4 | Task 10, 11 |
| **M4: 完整骨架** | 从 `main()` 到清屏的完整链路，CI 绿灯，集成测试通过 | Week 5 | Task 12, 13 |

### 里程碑依赖图

```
M0 ──→ M1 ──→ M2 ──→ M3 ──→ M4
 │       │       │       │
Task0  Task1-4  Task5,9  Task10-11  Task12-13
       Task6-8
```

---

## 文件与目录完整清单

### 按模块分组

#### engine/core/ (duct_core)

```
engine/core/
├── CMakeLists.txt
├── error/
│   ├── error_code.h
│   ├── result.h
│   ├── assert.h
│   └── error.cpp
├── math/
│   ├── math.h
│   ├── vec2.h
│   ├── vec3.h
│   ├── vec4.h
│   ├── mat3.h
│   ├── mat4.h
│   ├── quat.h
│   ├── color.h
│   ├── constants.h
│   ├── math_utils.h
│   ├── geometry.h
│   ├── simd.h
│   ├── vec2.cpp
│   ├── vec3.cpp
│   ├── vec4.cpp
│   ├── mat3.cpp
│   ├── mat4.cpp
│   ├── quat.cpp
│   ├── color.cpp
│   ├── geometry.cpp
│   └── simd.cpp
├── memory/
│   ├── allocator.h
│   ├── default_allocator.h
│   ├── default_allocator.cpp
│   ├── pool_allocator.h
│   ├── pool_allocator.cpp
│   ├── linear_allocator.h
│   ├── linear_allocator.cpp
│   ├── memory.h
│   └── memory.cpp
├── log/
│   ├── log.h
│   ├── log_sinks.h
│   ├── log.cpp
│   └── log_sinks.cpp
├── config/
│   ├── cvar.h
│   ├── cvar.cpp
│   └── cvar_loader.h
├── profiler/
│   └── profiler.h
├── io/
│   ├── vfs.h
│   ├── vfs.cpp
│   ├── file_handle.h
│   └── file_handle.cpp
└── reflection/
    ├── type_registry.h
    └── type_registry.cpp
```

#### engine/platform/ (duct_platform)

```
engine/platform/
├── CMakeLists.txt
├── platform.h
├── platform_init.h
├── platform_init.cpp
├── window.h
├── window.cpp
├── window_desc.h
├── display_manager.h
├── display_manager.cpp
├── event_bus.h
├── event_bus.cpp
├── input.h
├── input.cpp
├── timer.h
├── timer.cpp
├── clipboard.h
├── clipboard.cpp
├── native_handle.h
└── sdl3/
    ├── sdl3_window.h
    ├── sdl3_window.cpp
    ├── sdl3_input.h
    ├── sdl3_input.cpp
    ├── sdl3_event_converter.h
    └── sdl3_event_converter.cpp
```

#### engine/rendering/ (duct_rhi)

```
engine/rendering/
├── CMakeLists.txt
├── rhi/
│   ├── rhi_device.h
│   ├── rhi_config.h
│   ├── rhi_types.h
│   ├── rhi_enums.h
│   ├── rhi_buffer.h
│   ├── rhi_texture.h
│   ├── rhi_command_list.h
│   ├── rhi_swapchain.h
│   └── rhi_stats.h
└── vulkan/
    ├── vk_device.h
    ├── vk_device.cpp
    ├── vk_instance.h
    ├── vk_instance.cpp
    ├── vk_physical_device.h
    ├── vk_physical_device.cpp
    ├── vk_queue.h
    ├── vk_queue.cpp
    ├── vk_swapchain.h
    ├── vk_swapchain.cpp
    ├── vk_frame.h
    ├── vk_frame.cpp
    ├── vk_render_pass.h
    ├── vk_render_pass.cpp
    ├── vk_debug.h
    ├── vk_debug.cpp
    ├── vk_common.h
    └── vk_common.cpp
```

#### engine/application/

```
engine/application/
├── application.h
├── application.cpp
├── game_loop.h
└── game_loop.cpp
```

#### runtime-app/

```
runtime-app/
├── CMakeLists.txt
└── main.cpp
```

#### editor-app/

```
editor-app/
├── CMakeLists.txt
└── main.cpp
```

#### tests/

```
tests/
├── CMakeLists.txt
├── unit/
│   ├── CMakeLists.txt
│   ├── test_result.cpp
│   ├── test_assert.cpp
│   ├── test_log.cpp
│   ├── test_vec2.cpp
│   ├── test_vec3.cpp
│   ├── test_vec4.cpp
│   ├── test_mat3.cpp
│   ├── test_mat4.cpp
│   ├── test_quat.cpp
│   ├── test_color.cpp
│   ├── test_geometry.cpp
│   ├── test_math_utils.cpp
│   ├── test_allocator.cpp
│   ├── test_cvar.cpp
│   ├── test_vfs.cpp
│   ├── test_type_registry.cpp
│   ├── test_event_bus.cpp
│   ├── test_timer.cpp
│   ├── test_rhi_device.cpp
│   └── test_rhi_swapchain.cpp
├── integration/
│   ├── CMakeLists.txt
│   └── test_full_pipeline.cpp
├── benchmark/
│   └── CMakeLists.txt
└── regression/
    └── golden_images/
        └── .gitkeep
```

#### 根目录

```
Duct Engine/
├── CMakeLists.txt
├── vcpkg.json
├── vcpkg-configuration.json
├── .clang-format
├── .clang-tidy
├── .gitignore
├── cmake/
│   ├── CompilerWarnings.cmake
│   └── DuctConfig.cmake.in
├── config/
│   └── engine.toml
├── shaders/
└── extern/
```

### 文件统计

| 模块 | 头文件 | 源文件 | 测试文件 | 合计 |
|------|--------|--------|---------|------|
| core/error | 3 | 1 | 2 | 6 |
| core/math | 12 | 10 | 9 | 31 |
| core/memory | 6 | 4 | 1 | 11 |
| core/log | 2 | 2 | 1 | 5 |
| core/config | 2 | 1 | 1 | 4 |
| core/profiler | 1 | 0 | 0 | 1 |
| core/io | 2 | 2 | 1 | 5 |
| core/reflection | 1 | 1 | 1 | 3 |
| platform | 9 | 8 | 4 | 21 |
| platform/sdl3 | 3 | 3 | 0 | 6 |
| rendering/rhi | 9 | 0 | 0 | 9 |
| rendering/vulkan | 8 | 8 | 2 | 18 |
| application | 2 | 2 | 0 | 4 |
| runtime-app | 0 | 1 | 0 | 1 |
| editor-app | 0 | 1 | 0 | 1 |
| tests/infra | 0 | 0 | 3 | 3 |
| 根目录 | 0 | 0 | 0 | 6 |
| **合计** | **60** | **44** | **26** | **135** |

---

## 风险与缓解

| # | 风险 | 影响 | 概率 | 缓解措施 |
|---|------|------|------|---------|
| R1 | **Vulkan 1.3 驱动兼容性** | M3 阻塞——旧 GPU 不支持 Vulkan 1.3 | 中 | GPUFeatureProfile 检测 + 清晰错误提示；列出最低 GPU 型号清单；CI 使用 SwiftShader 验证基本功能 |
| R2 | **vcpkg 包版本冲突** | M0 阻塞——SDL3/vulkan-headers 版本不兼容 | 低 | vcpkg.json 锁定版本号；manifest mode 确保可复现构建；`vcpkg.json` 中使用 `version>=` 约束 |
| R3 | **SDL3 API 不稳定** | M2 重工——SDL3 API 变化导致代码修改 | 中 | 使用 SDL3 最新稳定版（3.2.0+）；不追 pre-release；封装 SDL3 调用到 `sdl3/` 子目录，变更时仅修改封装层 |
| R4 | **跨平台编译差异** | M4 失败——Windows/Linux 编译或行为不一致 | 中 | CI 同时验证 Windows + Linux；`DUCT_PLATFORM_WINDOWS` / `DUCT_PLATFORM_LINUX` 宏隔离平台代码；尽早修复平台差异 |
| R5 | **Vulkan 验证层误报** | M3 延迟——验证层报告假阳性错误 | 低 | 使用最新 `VK_LAYER_KHRONOS_validation`；禁用已知误报的验证特性（通过 `VK_EXT_validation_features`）；记录所有验证层输出 |
| R6 | **数学库精度问题** | M1 延迟——浮点精度导致测试不稳定 | 低 | 使用相对误差比较（`Approx` / `epsilon`）；避免 `==` 比较浮点数；NaN/Inf 检测 |
| R7 | **CMake 配置复杂度** | M0 延迟——vcpkg + Vulkan SDK + SDL3 路径配置 | 中 | 提供详细的构建指南文档；`CMakePresets.json` 预设常见配置；CI 验证配置正确性 |
| R8 | **Swapchain 重建竞态** | M3 延迟——窗口大小变化时 Swapchain 重建与渲染冲突 | 中 | Resize 前调用 `vkDeviceWaitIdle`；使用 `outOfDate` 标志延迟重建到帧初；最小化时跳过渲染 |
| R9 | **Tracy 编译问题** | M0 延迟——Tracy 在某些编译器/平台上编译失败 | 低 | Tracy 可通过 `DUCT_ENABLE_PROFILING=OFF` 完全禁用；Phase 0 Tracy 非必需 |
| R10 | **内存泄漏** | M4 延迟——Vulkan 对象未正确释放 | 中 | Debug 构建下 Allocator 统计归零验证；Vulkan 验证层检测对象泄漏；Shutdown 时显式检查所有 Vk 对象为 VK_NULL_HANDLE |

---

## 依赖关系图（Task 级别）

```
Task 0: 构建系统
  ├──→ Task 1: Result<T> / Assert
  │      ├──→ Task 2: 日志系统
  │      ├──→ Task 4: 内存分配器
  │      ├──→ Task 7: VFS
  │      └──→ Task 8: TypeRegistry
  ├──→ Task 3: 数学库
  ├──→ Task 5: CVar 系统 ←── Task 2
  ├──→ Task 6: Profiler
  └──→ Task 9: Platform ←── Task 1, Task 2, Task 5
         └──→ Task 10: RHI Device ←── Task 1, Task 2, Task 9
                └──→ Task 11: Swapchain ←── Task 9, Task 10
                       └──→ Task 12: Application ←── Task 9, Task 10, Task 11
                              └──→ Task 13: 测试 + CI ←── All Tasks
```

### 可并行执行的 Task 组

| 并行组 | Task | 说明 |
|--------|------|------|
| Group A | Task 1, Task 3, Task 6 | 无相互依赖，可同时开发 |
| Group B | Task 2, Task 4, Task 7, Task 8 | 依赖 Task 1，彼此独立 |
| Group C | Task 5, Task 9 | Task 5 依赖 Task 2；Task 9 依赖 Task 1+2+5 |
| Group D | Task 10 | 依赖 Task 9 |
| Group E | Task 11 | 依赖 Task 10 |
| Group F | Task 12 | 依赖 Task 11 |
| Group G | Task 13 | 依赖所有 |

---

## 时间估算

| Task | 预计耗时 | 累计时间 | 里程碑 |
|------|---------|---------|--------|
| Task 0: 构建系统 | 2-3天 | 3天 | M0 |
| Task 1: Result\<T\> / Assert | 1-2天 | 5天 | |
| Task 2: 日志系统 | 2-3天 | 8天 | |
| Task 3: 数学库 | 3-4天 | 12天 | |
| Task 4: 内存分配器 | 2天 | 14天 | M1 |
| Task 5: CVar 系统 | 1-2天 | 16天 | |
| Task 6: Profiler | 0.5-1天 | 17天 | |
| Task 7: VFS | 1-2天 | 19天 | |
| Task 8: TypeRegistry | 1天 | 20天 | |
| Task 9: Platform | 2-3天 | 23天 | M2 |
| Task 10: RHI Device | 3-5天 | 28天 | |
| Task 11: Swapchain | 2-3天 | 31天 | M3 |
| Task 12: Application | 1-2天 | 33天 | |
| Task 13: 测试 + CI | 2-3天 | 36天 | M4 |

**总计**：约 5-6 周（1 人全职），或 3-4 周（2 人并行）

---

## 编码规范速查

> 完整规范见 `15-build-system.md` 编码规范章节。

| 类型 | 规则 | 示例 |
|------|------|------|
| 命名空间 | `duct::<module>` | `duct::math`, `duct::log`, `duct::rhi` |
| 类/结构体 | PascalCase | `VulkanDevice`, `WindowDesc` |
| 函数/方法 | PascalCase | `CreateBuffer()`, `GetWindowSize()` |
| 私有/受保护状态 | camelCase 后缀 `_` | `swapchain_`, `graphicsQueue_` |
| 公开纯数据字段 | camelCase，无后缀 `_` | `debugName`, `maxFramesInFlight`, `clearColor` |
| 常量 | kPascalCase | `kMaxFramesInFlight`, `kPi` |
| 宏 | ALL_CAPS | `DUCT_ASSERT`, `DUCT_LOG_INFO` |
| 文件名 | snake_case | `vk_device.h`, `vk_device.cpp` |
| 头文件 | 自包含（不依赖隐含 include） | `#include "engine/core/math/vec3.h"` 可独立编译 |

---

## 构建命令速查

```bash
# 配置（Debug）
cmake -B build -S . -DCMAKE_TOOLCHAIN_FILE=%VCPKG_ROOT%/scripts/buildsystems/vcpkg.cmake -DCMAKE_BUILD_TYPE=Debug

# 构建
cmake --build build --config Debug

# 运行测试（仅 CPU 单元测试）
ctest --test-dir build -L unit --output-on-failure

# 运行测试（全部，需要 GPU）
ctest --test-dir build --output-on-failure

# 运行引擎
./build/runtime-app/Debug/duct_runtime

# SwiftShader 环境运行 RHI 测试
set VK_ICD_FILENAMES=%VULKAN_SDK%/swiftshader/vk_swiftshader_icd.json
./build/tests/Debug/duct_tests -tc="rhi"
```

---

## 变更追踪

| 日期 | 变更 | 说明 |
|------|------|------|
| 2026-04-25 | 初始创建 | 基于 7 份架构文档的 Phase 0 实施计划 |
| 2026-04-25 | Task 0 骨架已落地 | 根 CMake、三个静态库 target、runtime/editor 入口、smoke test 已实现并通过 `cmake --preset debug` / `ctest --preset debug` 验证 |
| 2026-04-25 | 本地依赖与 EXE 图标接入 | `extern/vcpkg` 已完成 manifest 安装；Windows 可执行文件接入 SVG 生成的 `.ico` 资源 |
| 2026-04-26 | Task 1 错误处理落地 | `Result<T>`/`Result<void>`、`Fatal`/`Assert`/`Verify` 与 `test_result`、`test_assert` 已实现并通过可执行测试验证 |
| 2026-04-26 | Task 2 日志系统落地（同步版） | `log.cpp`、`log_sinks`（Console/File）、级别过滤与 `test_log` 已实现并通过可执行测试验证 |
| 2026-04-26 | Task 3 基础向量与工具启动 | `vec2/vec3/vec4`、`constants`、`math_utils` 与 `test_vec2/3/4`、`test_math_utils` 已实现并通过可执行测试验证 |
| 2026-04-26 | Task 3 数学库扩展完成（核心功能） | 新增 `mat3/mat4/quat/color/geometry/simd` 与 `test_mat3/mat4/quat/color/geometry`，其中 SIMD 为 backend 检测 + 标量路径，构建与 CTest 验证通过 |
| 2026-04-26 | Task 3 数学库语义增强 | `mat3/mat4` 增加 `TryInverse/TryDecompose`，新增 `Xoshiro256Plus`、`Simplex/Worley`、SIMD detected/selected backend 语义与更稳定的 benchmark 输出，单元测试 31/31 通过 |
| 2026-04-26 | Task 4 内存分配器完成 | 新增 `DefaultAllocator/PoolAllocator/LinearAllocator`、`memory.h/.cpp` 与 `test_allocator`，构建与 CTest 验证通过 |
| 2026-04-27 | Phase 0 全部完成 | Task 6-13 全部落地；后续 Phase 1 基线已扩展到 63 个 CTest 条目注册（61 个默认启用、2 个 GPU/window 集成测试 DISABLED）；CI 运行依赖边界检查与 unit 标签测试 |
