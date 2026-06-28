---
id: error-policy
layer: 0
title: Error Policy
status: v0
group: infrastructure
cmake_targets: []
depends_on: [core]
standards:
  layer-discipline: implements
  result-error-handling: implements
  stable-guid-identity: n/a
  versioned-persistent-format: n/a
  components-pure-data: n/a
---

# Error Policy — 统一错误处理、断言与日志策略

## 职责

定义 Duct Engine 全模块统一的错误严重级别、Result 类型、致命错误处理、断言宏、日志集成和构建变体行为。**所有模块的错误处理必须遵循本文档**——模块级架构文档的"设计决策"章节应引用本文档而非自行定义错误策略。

## 依赖

- `02-core-foundation.md` — Logging 系统、Memory Allocator OOM 策略、CVar 系统
- `30-debugging.md` — Assert 宏、Crash Reporter、Minidump

## 被依赖

- **所有模块** — 错误处理合约的权威来源

---

## 1. 错误严重级别 (Error Severity Levels)

全引擎统一使用 4 级严重度。每个模块遇到错误时，必须先判断属于哪一级，再执行对应动作。

### Level 0 — Fatal（引擎无法继续运行）

引擎核心基础设施崩溃，继续运行将导致未定义行为或数据损坏。

**触发场景**：
- GPU Device Loss 不可恢复（`VK_ERROR_DEVICE_LOST`，重试失败）
- 关键路径内存分配失败（引擎初始化、帧分配器耗尽）
- Vulkan Device 创建失败
- SDL 初始化失败（无窗口 = 无渲染）
- ECS World 内部数据结构损坏（组件存储元数据不一致）

**动作**：
1. `duct::Fatal("Module", "message")` — 永不返回
2. 调用 logging emergency flush 同步刷新 Sink（确保最后一条 Fatal 写入磁盘；不得只依赖 async worker）
3. 捕获符号化调用栈
4. 生成 Minidump (Windows) / Core Dump (Linux)
5. 若平台允许，弹出错误对话框（SDL MessageBox）
6. `abort()`

**原则**：Fatal 极少触发。任何可通过降级恢复的错误都不应是 Fatal。

### Level 1 — Error（功能降级，引擎继续）

某子系统或资源不可用，但引擎整体仍可运行。用户会感知到功能缺失，但不会崩溃。

**触发场景**：
- 资源加载失败（文件缺失、数据损坏）→ 返回 `Result<T>::Err`（引擎核心不自动回退）；上层可通过 `UnwrapOr(默认值)` 显式选择占位
- Shader 编译失败 → 回退到默认 Shader
- Jolt 物理步进失败 → 跳过本帧物理
- 音频设备初始化失败 → 无音频运行
- 网络连接断开 → 本地模式继续
- Lua 脚本运行时错误 → pcall 捕获，记录错误，跳过该脚本

**动作**：
1. `DUCT_LOG_ERROR` 记录错误码、模块、上下文信息
2. 返回 `Result<T>::Err(code, message)` 或 `Result<void>::Err(code, message)`
3. 调用方使用 `UnwrapOr(fallback)` 或 `UnwrapOrElse(fallbackFn)` 提供降级值
4. 引擎以降级模式继续运行

### Level 2 — Warning（数据异常，引擎可恢复）

输入数据或运行时状态不符合预期，但引擎可自动修正或安全忽略。

**触发场景**：
- 序列化中组件类型不匹配 → 跳过该组件
- 网络丢包 → 依赖预测/插值
- Descriptor Pool 耗尽 → 触发碎片整理
- ActionMap JSON 解析失败 → 使用默认绑定
- 事件队列溢出 → 丢弃最旧事件
- CVar 值超出范围 → 钳位到合法范围

**动作**：
1. `DUCT_LOG_WARN` 记录异常详情
2. 自动恢复（使用默认值、跳过、钳位等）
3. 不返回错误——调用方无需处理

### Level 3 — Info/Debug（可观测性）

正常运行信息，用于开发调试和性能分析。

**触发场景**：
- 资源加载成功（可选，受 CVar 控制）
- Frame Graph 编译完成
- 子系统初始化完成
- 热重载成功

**动作**：
1. `DUCT_LOG_INFO`（verbosity=0 默认可见）
2. `DUCT_LOG_DEBUG`（verbosity=1+ 可见）
3. Tracy 标记（可选）

---

## 2. Result 类型 (Unified Result Type)

所有可能失败的操作必须返回 `Result<T>`，禁止使用 `bool` 返回值或 `nullptr` 表示错误。

```
namespace duct {

// 核心 Result 类型 — 所有模块的可失败操作统一使用
template<typename T>
class [[nodiscard]] Result {
public:
    // 构造
    static auto Ok(T value) -> Result<T>;
    static auto Err(ErrorCode code, std::string_view message) -> Result<T>;

    // 查询
    auto IsOk() const -> bool;
    auto IsErr() const -> bool;
    explicit operator bool() const;

    // 取值 — 调用方必须先检查 IsOk()
    auto Unwrap() -> T&&;                          // IsErr 时 Fatal
    auto UnwrapOr(T defaultVal) -> T;              // IsErr 时返回 defaultVal
    auto UnwrapOrElse(Function<T()> fallback) -> T; // IsErr 时调用 fallback

    // 错误信息
    auto GetError() const -> ErrorCode;
    auto GetMessage() const -> std::string_view;
};

// void 特化 — 无返回值的可失败操作
template<>
class Result<void> {
    static auto Ok() -> Result<void>;
    static auto Err(ErrorCode, std::string_view) -> Result<void>;

    auto IsOk() const -> bool;
    auto IsErr() const -> bool;
    auto GetError() const -> ErrorCode;
    auto GetMessage() const -> std::string_view;
};

// 错误码 — 全引擎共享，禁止模块自定义错误码
//
// ⚠️ Phase 2 注意：engine/core/error/error_code.h 当前包含 Phase 0 已用到的子集
// （I/O、GPU、Memory、以及 InvalidPath/AlreadyExists）和已落地的 ECS/Serialization/Resource v0 错误码。
// 下方为全引擎规划枚举；各 Phase 实现对应模块时同步添加对应错误码。
enum class ErrorCode : uint32_t {
    Unknown = 0,             // 例: Result::Err(Unknown, "Uncategorized failure in module") — 仅用作兜底

    // I/O（Phase 0 已实现）
    FileNotFound,            // 例: vfs->Open(path) 文件不存在 → Result::Err(FileNotFound, path)
    FileCorrupted,           // 例: 配置文件 JSON 解析失败 → Result::Err(FileCorrupted, "Invalid JSON at line 12")
    PermissionDenied,        // 例: 尝试写入只读目录 → Result::Err(PermissionDenied, dir)
    DiskFull,                // 例: SaveFile 写入时磁盘空间不足 → Result::Err(DiskFull, savePath)
    InvalidPath,             // 例: 路径包含非法字符或超出长度限制 → Result::Err(InvalidPath, rawInput)
    AlreadyExists,           // 例: 创建已存在资源时拒绝覆盖 → Result::Err(AlreadyExists, guid)

    // GPU（Phase 0 已实现）
    DeviceLost,              // 例: VK_ERROR_DEVICE_LOST 重试失败 → Fatal("RHI", "GPU device lost unrecoverable")
    OutOfGPUMemory,          // 例: vkAllocateMemory 失败 → Result::Err(OutOfGPUMemory, "Texture allocation 4096x4096")
    ShaderCompilationFailed, // 例: glslangValidator 返回错误 → Result::Err(ShaderCompilationFailed, "vertex.vert: line 42")
    PipelineCreationFailed,  // 例: vkCreateGraphicsPipeline 失败 → Result::Err(PipelineCreationFailed, "GBuffer pass")
    SwapchainCreationFailed, // 例: vkCreateSwapchain 返回 VK_ERROR_OUT_OF_DATE_KHR → 重建 Swapchain
    DescriptorPoolExhausted, // 例: 分配 N 个 DescriptorSet 后池耗尽 → 触发碎片整理 + LOG_WARN

    // Memory（Phase 0 已实现）
    OutOfMemory,             // 例: TLSF 通用分配器 OOM → Result::Err(OutOfMemory, "Requested 256MB block")
    PoolExhausted,           // 例: ECS 组件池无空闲槽位 → DUCT_ASSERT（容量规划有误）
    FrameAllocatorExhausted, // 例: 单帧临时分配 > 预设帧缓冲区 → Fatal("Memory", "Frame allocator exhausted")

    // 通用（Phase 0 已实现）
    InvalidData,             // 例: CVar 设置超出合法范围 → DUCT_VERIFY + 钳位到边界值

    // Asset（Phase 1+）
    AssetNotFound,           // 例: Resource::Load(guid) 无匹配资源 → Result::Err(AssetNotFound, guid)
    AssetCorrupted,          // 例: 纹理文件头校验和失败 → Result::Err(AssetCorrupted, "Mip level 3 CRC mismatch")
    AssetVersionMismatch,    // 例: Bundle 版本 v5 但引擎期望 v4 → Result::Err(AssetVersionMismatch, "Expected v4, got v5")
    BundleCorrupted,         // 例: Bundle 索引表损坏 → Result::Err(BundleCorrupted, "Index entry count overflow")

    // Resource（Phase 2 Resource v0 已实现）
    ResourceNotFound,        // 例: ResourceHandle 指向空/过期槽位，或 VFS 文件缺失映射为资源缺失
    ResourceTypeMismatch,    // 例: 同一路径已按 RawData 加载，再按 Texture 读取
    ResourceNotLoaded,       // 例: handle 对应槽位未处于 Ready 状态，不能 Get/Unload

    // Network（Phase 7+）
    ConnectionLost,          // 例: TCP 套接字关闭/超时 → Result::Err(ConnectionLost) + 切换本地模式
    Timeout,                 // 例: RPC 调用 5s 无响应 → Result::Err(Timeout, "RPC:GetWorldState")
    DeserializationFailed,   // 例: 网络流反序列化类型不匹配 → Result::Err(DeserializationFailed) + 断连
    PacketCorrupted,         // 例: UDP 包校验和失败 → 丢弃该包 + DUCT_LOG_WARN
    DesyncDetected,          // 例: 服务端/客户端状态哈希不一致 → DUCT_LOG_WARN + 请求全量同步

    // Serialization（Phase 2+）
    ComponentTypeNotFound,   // 例: 序列化数据引用未注册的组件类型 → 跳过该组件 + LOG_WARN
    SchemaVersionMismatch,   // 例: 存档 Schema v3 但代码期望 v4 → Result::Err + 尝试迁移

    // ECS（Phase 2+）
    EntityNotFound,          // 例: entt::entity 句柄失效（已销毁） → DUCT_ASSERT（开发期）
    EntityVersionMismatch,   // 例: Generation 计数不匹配（悬垂引用） → DUCT_ASSERT
    ComponentRequired,       // 例: System 期望 Transform 组件但实体无此组件 → DUCT_ASSERT
    ComponentTypeMismatch,   // 例: 反射层传递了错误的组件类型 ID → DUCT_ASSERT

    // Physics（Phase 3+）
    PhysicsStepFailed,       // 例: Jolt Physics Simulation::Update 返回错误 → 跳过本帧物理 + LOG_ERROR
    CollisionDataOverflow,   // 例: 单帧碰撞对数量超出 ContactListener 缓冲区 → DUCT_VERIFY + 截断

    // Audio（Phase 3+）
    AudioDeviceFailed,       // 例: SDL_OpenAudioDevice 返回 0 → Result::Err(AudioDeviceFailed) + 无音频运行
    AudioStreamCorrupted,    // 例: OGG 流式解码在中间帧失败 → LOG_ERROR + 静音该流 + 继续播放

    // Script（Phase 4+）
    LuaError,                // 例: Lua runtime error in OnUpdate → pcall 捕获 → Result::Err(LuaError, lua_tostring)
    ScriptNotFound,          // 例: ScriptComponent 引用的 .lua 不存在 → Result::Err(ScriptNotFound, path)
    HotReloadFailed,         // 例: 热重载脚本编译失败 → Result::Err(HotReloadFailed) + 保留旧脚本
};

} // namespace duct
```

### Result 使用规则

| 规则 | 说明 |
|------|------|
| `[[nodiscard]]` | 编译器警告未检查的 Result |
| 禁止 `bool` 返回值 | `bool Init()` → `Result<void> Init()` |
| 禁止 `nullptr` 表示错误 | `Texture* Load()` → `Result<Texture> Load()` |
| 禁止异常 | 引擎不使用 C++ 异常，`try/catch` 仅用于与第三方库交互 |
| `Unwrap()` 仅在逻辑上不可能失败时使用 | 若调用方已通过其他方式确认成功，才可 Unwrap |

### 典型使用示例

```cpp
// --- 定义返回 Result<T> 的函数 ---
auto LoadTexture(std::string_view path) -> duct::Result<Texture>
{
    auto file = vfs->Open(path);
    if (!file) {
        return Result<Texture>::Err(ErrorCode::FileNotFound,
            fmt::format("Texture file not found: {}", path));
    }

    if (!ValidateHeader(file->Data())) {
        return Result<Texture>::Err(ErrorCode::AssetCorrupted,
            fmt::format("Invalid texture header: {}", path));
    }

    Texture tex = Decode(file->Data());
    return Result<Texture>::Ok(std::move(tex));
}

// --- 调用方：检查并处理 ---
void OnLoadComplete()
{
    auto res = LoadTexture("assets/brick_albedo.tex");
    if (!res) {
        DUCT_LOG_ERROR("Texture", "Failed to load brick_albedo: {}",
            res.GetMessage());
        // 降级到占位纹理（品红棋盘格）
        material.albedo = defaultCheckerTexture;
        return;
    }
    material.albedo = res.Unwrap();
}

// --- 调用方：使用 UnwrapOr 简化 ---
void LoadWithDefault()
{
    auto res = LoadTexture("assets/optional_decal.tex");
    // 加载失败时自动使用默认值，无需手动 if (!res)
    material.decal = res.UnwrapOr(defaultWhiteTexture);
}
```

### Result 链式处理 (Monadic Operations)

引擎提供轻量级单子链式 API，避免深层嵌套的 `if (!res) return ...`。

```cpp
namespace duct {

template<typename T>
class [[nodiscard]] Result {
public:
    // ... (构造/查询/取值方法同上) ...

    // ── 单子操作 ──

    // AndThen: 若 Ok，将值传递给下一函数，该函数返回新的 Result<U>
    // 若 Err，短路传播错误
    template<typename F>
    auto AndThen(F&& func) -> decltype(func(std::declval<T>()));
    // 例: auto res = LoadFile(path)
    //              .AndThen([](RawData d){ return ParseHeader(d); })
    //              .AndThen([](Header h){ return CreateTexture(h); });

    // Map: 若 Ok，对值执行变换并返回 Result<NewT>
    // 若 Err，短路传播错误
    template<typename F>
    auto Map(F&& func) -> Result<decltype(func(std::declval<T>()))>;
    // 例: auto name = LoadConfig(path).Map([](Config c){ return c.appName; });

    // OrElse: 若 Err，调用 fallback 返回替代的 Result<T>
    // 若 Ok，保持原值不变
    template<typename F>
    auto OrElse(F&& fallback) -> Result<T>;
    // 例: auto tex = LoadTexture(path)
    //              .OrElse([](ErrorCode, auto msg){
    //                  DUCT_LOG_WARN("Texture", "Falling back: {}", msg);
    //                  return LoadBuiltinTexture("default.tex");
    //              });

    // Propagate: 传播错误到调用方（等价于 if (!res) return res.Err();）
    // 通常在函数返回语句中使用
    auto Propagate() -> void; // 仅用于 return 语句
    // 例: auto res = SomeOperation(); if (!res) return res.Propagate();
};

} // namespace duct
```

#### 链式使用示例

```cpp
// 场景：先打开配置文件，再解析 JSON，最后提取设置值
auto ApplyDisplaySettings(std::string_view configPath) -> Result<void>
{
    auto settings = LoadConfig(configPath)
        .AndThen([](RawData data) -> Result<Config> {
            return ParseJson(data);
        })
        .AndThen([](Config cfg) -> Result<DisplaySettings> {
            return ExtractDisplaySettings(cfg);
        })
        .Map([](DisplaySettings ds) {
            g_gpu->SetVSync(ds.vsync);
            g_window->SetResolution(ds.width, ds.height);
        });

    if (!settings) {
        DUCT_LOG_ERROR("Config", "Failed to apply display settings: {}",
            settings.GetMessage());
        return settings.Propagate();
    }
    return Result<void>::Ok();
}

// 场景：加载纹理，失败时回退到内置默认纹理
auto GetTexture(std::string_view path) -> Texture
{
    return LoadTexture(path)
        .OrElse([](ErrorCode code, auto msg) {
            DUCT_LOG_WARN("Resource", "Texture '{}' missing (code={}), using default",
                msg, static_cast<uint32_t>(code));
            return LoadBuiltinTexture("checkerboard_default.tex");
        })
        .Unwrap(); // OrElse 保证此时必为 Ok
}
```

---

## 3. 致命错误处理 (Fatal Handling)

```
namespace duct {

// Fatal — 永不返回。引擎无法继续时调用。
[[noreturn]] void Fatal(std::string_view module, std::string_view message);

// Assert — 仅 Debug/Development 生效，Release 移除
// 必须使用 DUCT_ASSERT，禁止裸 assert()
#if DUCT_DEBUG || DUCT_DEVELOPMENT
    #define DUCT_ASSERT(cond, msg) \
        if (!(cond)) { ::duct::AssertFailed(#cond, msg, __FILE__, __LINE__); }
#else
    #define DUCT_ASSERT(cond, msg) ((void)0)
#endif

void AssertFailed(const char* condition, const char* message,
                  const char* file, int line);

// Verify — 全模式生效（含 Release），失败时记录 Warning 但不崩溃
#define DUCT_VERIFY(cond, msg) \
    if (!(cond)) { ::duct::log::Write(duct::log::Level::Warn, \
        duct::log::Category{"Verify"}, \
        "Verify failed: %s. %s", #cond, msg); }

} // namespace duct
```

### Fatal 行为按构建变体

| 变体 | DUCT_ASSERT | Fatal() |
|------|-------------|---------|
| `DUCT_DEBUG` | 触发断点 → abort | 触发断点 → Minidump → abort |
| `DUCT_DEVELOPMENT` | 记录 → 触发断点 | Minidump → 错误对话框 → abort |
| `DUCT_RELEASE` | 移除（no-op） | Minidump → 错误对话框 → abort |

### Assert vs Verify 选择指南

| 场景 | 使用 | 理由 |
|------|------|------|
| 前置条件检查（参数非空、索引合法） | `DUCT_ASSERT` | Release 中这些条件应始终成立，否则是 bug |
| 运行时不变量（entity 容量未溢出） | `DUCT_ASSERT` | 开发期捕获，Release 信任逻辑正确性 |
| 外部系统可能失败（文件存在、网络可达） | `DUCT_VERIFY` | Release 中也可能失败，需记录但不崩溃 |
| 数据完整性校验（资源校验和） | `DUCT_VERIFY` | 损坏资源在 Release 中也会遇到 |

---

## 4. 日志系统集成 (Logging Integration)

### 错误级别到日志级别映射

| 错误严重级别 | 日志级别 | 宏 |
|-------------|---------|-----|
| Level 0 Fatal | `duct::log::Level::Fatal` | `DUCT_LOG_FATAL` |
| Level 1 Error | `duct::log::Level::Error` | `DUCT_LOG_ERROR` |
| Level 2 Warning | `duct::log::Level::Warn` | `DUCT_LOG_WARN` |
| Level 3 Info | `duct::log::Level::Info` | `DUCT_LOG_INFO` |
| Level 3 Debug | `duct::log::Level::Debug` | `DUCT_LOG_DEBUG` |

### Logging failure contract

Logging is part of the Core error boundary and must not hide its own failures:

- `duct::log::Init`, `AddSink`, `Flush`, `EmergencyFlush`, and `Shutdown` return `Result<void>`.
- `FileSink::Create` returns `Err` on open failure; it must not throw and must not silently switch to
  console-only logging.
- `Write` / `WriteAt` remain `void`, but sink write failures increment observable health counters and
  are returned by the next `Flush` / `Shutdown`.
- A log call before explicit `Init` may use the emergency console-only path so diagnostics are not
  lost, but this state is exposed through `LogHealth::implicitConsoleOnly` and does not attempt file
  sink creation.
- Async queue-full behavior is an explicit policy. `DropNewest` increments lost-count and returns
  `Err` from the sink write; no async sink may silently drop log entries.
- Fatal/crash handling must call `EmergencyFlush()` so queued async entries are drained by the caller
  path instead of relying solely on the async worker.

### 结构化日志

错误码作为结构化字段记录，便于日志过滤和自动化分析：

```
DUCT_LOG_ERROR("Asset", "Asset load failed",
    {{"code", ErrorCode::AssetNotFound}, {"path", path}, {"guid", guid}});
```

### Tracy 错误路径标记

错误路径插入 Tracy 标记，便于在性能分析中识别错误频率：

```
ZoneScopedN("Error:AssetLoad");
```

Release 构建中 Tracy 标记禁用（零开销）。

---

## 5. 模块级错误处理合约 (Per-Module Error Contracts)

每个模块遇到特定错误类别时，**必须**执行下表规定的动作。此表是各模块错误处理的权威规范。

| 模块 | 文件未找到 | GPU 错误 | 内存耗尽 | 资源缺失 | 数据无效 |
|------|-----------|---------|---------|---------|---------|
| **Platform (L0)** | `Result::Err` + `LOG_WARN` | N/A | `Fatal()` | N/A | `DUCT_ASSERT` |
| **RHI (L2a)** | N/A | `Result::Err`（可恢复）或 `Fatal()`（Device Lost） | `Result::Err` | N/A | `DUCT_ASSERT` |
| **GPU Runtime (L2b)** | N/A | `Result::Err` | `Result::Err`（触发淘汰） | N/A | `DUCT_ASSERT` |
| **ECS (L3)** | N/A | N/A | `DUCT_ASSERT`（组件存储分配） | N/A | `DUCT_ASSERT`（类型不匹配） |
| **Serialization (L3)** | `Result::Err` | N/A | `Result::Err` | N/A | `Result::Err` + 跳过 |
| **Resource (L4)** | `Result::Err` + 品红占位纹理 | `Result::Err` | `Result::Err` | `Result::Err` + 占位资源 | `Result::Err` + 跳过 |
| **Scene (L5)** | N/A | N/A | `DUCT_ASSERT` | N/A | `DUCT_ASSERT` |
| **Physics (L6)** | N/A | N/A | `Result::Err` | N/A | `DUCT_VERIFY` |
| **Animation (L6)** | N/A | N/A | `Result::Err` | `Result::Err` + T-Pose | `Result::Err` + 跳过 |
| **Camera (L6)** | N/A | N/A | `DUCT_ASSERT` | N/A | `DUCT_VERIFY` |
| **Audio (L7)** | `Result::Err`（流式） | N/A | `Result::Err` | `Result::Err` + 静音 | `DUCT_VERIFY` |
| **Weather (L7)** | `Result::Err`（WeatherProfile 缺失） | `Result::Err` + 回退到 Billboard 云 | `Result::Err` | `Result::Err` + 默认 ClearSky Profile | `DUCT_VERIFY` + 钳位参数 |
| **Script (L8)** | `Result::Err` | N/A | `Result::Err` | `Result::Err` + no-op | Lua pcall → `Result::Err` |
| **Editor (L11)** | `Result::Err` + 对话框 | `Result::Err` | `Result::Err` + 对话框 | `Result::Err` + 占位图标 | `Result::Err` + 跳过 |
| **Networking** | `Result::Err` | N/A | `Result::Err` | N/A | `Result::Err` + 断连 |

### 合约解读

- **`Result::Err`**：返回错误，由调用方决定降级策略
- **`Fatal()`**：引擎无法继续，崩溃并生成转储
- **`DUCT_ASSERT`**：开发期捕获逻辑错误，Release 中信任正确性
- **`DUCT_VERIFY`**：全模式记录异常，Release 中不崩溃
- **占位资源**：品红棋盘格纹理、默认 Cube、T-Pose 骨骼、静音音频——确保视觉/听觉反馈而非静默失败
- **对话框**：仅 Editor 模式，向开发者明确展示错误

### 模块特定补充

#### Platform (L0)

| 场景 | 处理 |
|------|------|
| SDL_Init 失败 | `Fatal("Platform", "SDL_Init failed")` |
| 窗口创建失败 | `Result<Window>::Err(ErrorCode::Unknown, "Window creation failed")` |
| Gamepad 初始化失败 | `DUCT_LOG_WARN` + 继续运行 |
| ActionMap JSON 解析失败 | `DUCT_LOG_WARN` + 使用默认绑定 |
| 事件队列溢出 | 丢弃最旧事件 + `DUCT_LOG_WARN` |
| 主线程断言 | `DUCT_ASSERT` 在窗口/输入 API 入口 |

#### Core Foundation (L1) — Memory Allocator OOM

| 分配器 | OOM 策略 | 理由 |
|--------|---------|------|
| TLSF (通用) | `Abort`（默认）/ `ReturnNull`（可选）/ `Callback`（可选） | 通用分配器 OOM 通常是致命的；可选策略允许上层处理 |
| Pool (ECS 组件存储) | `DUCT_ASSERT` | 组件存储分配失败意味着 ECS 容量规划有误，开发期应捕获 |
| Linear (帧分配) | `Fatal()` | 帧分配器耗尽意味着单帧临时数据过多，无法安全继续 |
| Tracking (调试) | 委托给底层分配器 | Tracking 层不改变 OOM 策略，仅记录 |

#### Resource (L4)

| 场景 | 处理 |
|------|------|
| 资源文件缺失 | `Result<T>::Err(AssetNotFound)` — **引擎核心不自动回退**。上层（编辑器/运行时 UI）可通过 `UnwrapOr(placeholder)` 显式选择占位资源（品红棋盘格 / 默认 Cube） |
| Bundle 损坏 | `Result<T>::Err(BundleCorrupted)` + `DUCT_LOG_ERROR` |
| 异步加载失败 | 回调传递 `Result<T>::Err`，不静默吞没 |
| 请求取消 | 原子标志检查，已创建的 GPU 资源延迟 2-3 帧回收 |
| GPU 资源创建失败 | `Result<T>::Err(OutOfGPUMemory)` + 触发 LRU 淘汰后重试 |

#### ECS (L3)

| 场景 | 处理 |
|------|------|
| Entity 句柄失效（Generation 不匹配） | `DUCT_ASSERT`（开发期捕获悬垂引用） |
| 组件类型不匹配 | `DUCT_ASSERT`（序列化/反射层应保证类型一致） |
| ECS component storage 满 | `DUCT_ASSERT`（组件存储池应有足够容量） |
| 系统依赖图环路 | `DUCT_ASSERT`（系统声明阶段应检测） |

#### Physics (L6)

| 场景 | 处理 |
|------|------|
| Jolt 物理步进失败 | `Result<void>::Err(PhysicsStepFailed)` + 跳过本帧物理 |
| 碰撞数据溢出 | `DUCT_VERIFY` + 截断碰撞事件 |
| 形状创建失败 | `Result<void>::Err` + 该实体无碰撞体 |

#### Audio (L7)

| 场景 | 处理 |
|------|------|
| 音频设备初始化失败 | `Result<void>::Err(AudioDeviceFailed)` + 无音频运行 |
| 流式解码错误 | `DUCT_LOG_ERROR` + 静音 + 继续播放 |
| 音频资源缺失 | `Result<AudioClip>::Err(AssetNotFound)` + 静音 |

#### Script (L8)

| 场景 | 处理 |
|------|------|
| Lua 运行时错误 | `pcall` 包裹 → `Result<void>::Err(LuaError)` + `DUCT_LOG_ERROR` |
| 脚本文件缺失 | `Result<void>::Err(ScriptNotFound)` + 跳过该 ScriptComponent |
| 热重载失败 | `Result<void>::Err(HotReloadFailed)` + 保留旧脚本继续运行 |
| 脚本状态不保留 | 热重载后 `OnCreate` 重新初始化（非错误，设计决策） |

#### Networking

| 场景 | 处理 |
|------|------|
| 连接断开 | `Result<void>::Err(ConnectionLost)` + 切换本地模式 |
| 数据包损坏 | `Result<void>::Err(PacketCorrupted)` + 丢弃该包 |
| 反序列化失败 | `Result<void>::Err(DeserializationFailed)` + 断连 |
| 状态不同步 | `DUCT_LOG_WARN` + 请求全量同步 |

#### Weather (L7)

| 场景 | 处理 |
|------|------|
| WeatherProfile 配置缺失 | `Result<WeatherProfile>::Err(AssetNotFound)` — 上层使用默认 ClearSky Profile 降级 |
| GPU 资源创建失败（体积云） | `Result::Err(OutOfGPUMemory)` + 回退到 Billboard 云（低成本 CPU 渲染） |
| 气象数据流解码失败 | `Result::Err(AudioStreamCorrupted)` — 类似 Audio 流式处理，跳过当前数据段 |
| 默认 Profile 不存在 | `Result::Err(AssetNotFound)` + `Fatal("Weather", "Default ClearSky profile is required")` — 默认回退不可缺失 |
| 气象参数越界（风速、湿度等） | `DUCT_VERIFY` + 钳位到 [min, max] 范围 — 外部数据可能包含异常值 |
| 大气散射 LUT 生成失败 | `DUCT_LOG_ERROR` + 使用预计算 LUT（精度略降但视觉可接受） |
| 动态云形变内存不足 | `Result::Err(OutOfMemory)` + 减少云分辨率/复杂度层级 |

---

## 6. 构建变体行为 (Build Variant Behavior)

| 行为 | `DUCT_DEBUG` | `DUCT_DEVELOPMENT` | `DUCT_RELEASE` |
|------|-------------|-------------------|----------------|
| `DUCT_ASSERT` | 活跃（断点 → abort） | 活跃（断点 → abort） | 移除（no-op） |
| `DUCT_VERIFY` | 活跃（记录 + 断点） | 活跃（记录 + 断点） | 活跃（仅记录 Warning） |
| `Result` 丢弃检查 | 编译器警告（`[[nodiscard]]`） | 编译器警告 | 编译器警告 |
| `Unwrap()` 失败 | Fatal + 断点 | Fatal + Minidump | Fatal + Minidump |
| Tracy 错误标记 | 启用 | 启用 | 禁用 |
| Crash Reporter | 断点到调试器 | Minidump + 对话框 | Minidump + 对话框 |
| 堆栈追踪（Fatal 时） | 是 | 是 | 是 |
| 日志级别默认 | Verbose | Info | Warn |
| Debug Draw | 启用 | 启用 | 禁用 |
| 内存 Fence 检测 | 启用 | 启用 | 禁用 |
| 线程安全断言 | 启用 | 启用 | 禁用 |

---

## 7. 反模式 (Anti-Patterns)

以下模式在 Duct Engine 中**严格禁止**：

| 反模式 | 正确做法 | 理由 |
|--------|---------|------|
| ❌ `try { risky(); } catch(...) {}` | 使用 `Result<T>` | 静默吞没异常隐藏 bug |
| ❌ `if (!thing) return;` 无日志 | `if (!thing) { DUCT_LOG_WARN(...); return; }` | 无日志的早返回无法诊断 |
| ❌ `assert(ptr != nullptr)` | `DUCT_ASSERT(ptr, "Expected non-null pointer")` | 裸 assert 不受构建变体控制，无消息 |
| ❌ `exit(1)` | `Fatal("Module", "Reason")` | exit 绕过 Crash Reporter 和日志刷新 |
| ❌ 返回 `nullptr` 表示初始化失败 | 返回 `Result<T>::Err(...)` | nullptr 无法携带错误信息 |
| ❌ `bool success` 返回值 | `Result<void>` | bool 无法区分错误类型 |
| ❌ 模块自定义错误码 | 使用共享 `ErrorCode` 枚举 | 分散的错误码无法统一处理和日志过滤 |
| ❌ `DUCT_ASSERT` 检查外部输入 | 使用 `DUCT_VERIFY` 或 `Result::Err` | 外部输入在 Release 中也可能非法 |
| ❌ Fatal 用于可恢复错误 | 降级为 Error + Result | Fatal 意味着引擎终止，滥用会降低可用性 |
| ❌ 日志中仅写 "error" | 包含模块名、错误码、上下文 | 无上下文的日志无法定位问题 |
| ❌ 在 ECS System 中调用 `Fatal()` | 使用 `Result::Err` + `DUCT_LOG_ERROR` | System 失败不应崩溃引擎，应跳过该帧并记录错误，下一帧引擎仍有机会恢复 |

---

## 8. Result 模式参考 (Quick-Reference Patterns)

本节提供常见场景的 Result 处理模式快查，便于各模块快速采用一致的错误处理风格。

### 初始化模式 (Initialization)

```cpp
// 标准初始化链：每个步骤失败时立即传播错误
auto Module::Init(const Config& cfg) -> Result<void>
{
    auto res = subSystemA.Init(cfg.subA);
    if (!res) {
        DUCT_LOG_ERROR("Module", "SubSystemA init failed: {}", res.GetMessage());
        return res.Propagate();
    }

    res = subSystemB.Init(cfg.subB);
    if (!res) {
        DUCT_LOG_ERROR("Module", "SubSystemB init failed: {}", res.GetMessage());
        return res.Propagate();
    }

    initialized_ = true;
    DUCT_LOG_INFO("Module", "Initialization complete");
    return Result<void>::Ok();
}

// 等价简写（使用 TRY 宏，若支持）：
// auto Module::Init(const Config& cfg) -> Result<void>
// {
//     TRY(subSystemA.Init(cfg.subA));
//     TRY(subSystemB.Init(cfg.subB));
//     initialized_ = true;
//     return Result<void>::Ok();
// }
```

### 工厂模式 (Factory)

```cpp
// 工厂创建：失败时返回占位/默认实例
auto CreateTexture(std::string_view path) -> Texture*
{
    auto res = LoadTexture(path);
    if (!res) {
        DUCT_LOG_WARN("Factory", "Using default texture for '{}': {}",
            path, res.GetMessage());
        return defaultCheckerTexture_;
    }
    return res.UnwrapOr(defaultCheckerTexture_);
}

// 带自定义降级的工厂
auto CreateMaterial(std::string_view matPath) -> Material
{
    return LoadMaterial(matPath)
        .OrElse([](ErrorCode code, auto msg) {
            DUCT_LOG_WARN("Factory", "Material '{}' failed (code={}), using PBR default",
                msg, static_cast<uint32_t>(code));
            return Result<Material>::Ok(Material::DefaultPBR());
        })
        .Unwrap(); // OrElse 保证 Ok
}
```

### 批量操作 (Batch Processing)

```cpp
// 批量处理：单个失败不中断整体，汇总错误
auto ProcessAssetBatch(const std::vector<std::string>& paths) -> Result<void>
{
    size_t errorCount = 0;

    for (const auto& path : paths) {
        auto res = LoadAndProcess(path);
        if (!res) {
            DUCT_LOG_ERROR("Batch", "Skipping '{}': {}", path, res.GetMessage());
            ++errorCount;
            continue; // 继续处理后续项
        }
    }

    if (errorCount > 0) {
        return Result<void>::Err(ErrorCode::AssetCorrupted,
            fmt::format("Batch processing: {}/{} assets failed", errorCount, paths.size()));
    }
    return Result<void>::Ok();
}

// 严格模式：任何失败立即中断
auto ProcessCriticalBatch(const std::vector<Command>& commands) -> Result<void>
{
    for (const auto& cmd : commands) {
        auto res = ExecuteCommand(cmd);
        if (!res) return res.Propagate(); // 首个失败立即返回
    }
    return Result<void>::Ok();
}
```

### 析构安全 (Destructor Safety with RAII + Result)

```cpp
// RAII 资源在析构时释放，Result 只影响控制流
class ScopedRenderPass {
public:
    explicit ScopedRenderPass(VkCommandBuffer cmd, VkRenderPass pass)
        : cmd_(cmd), pass_(pass)
    {
        vkCmdBeginRenderPass(cmd_, &beginInfo_, VK_SUBPASS_CONTENTS_INLINE);
    }

    ~ScopedRenderPass()
    {
        vkCmdEndRenderPass(cmd_); // 析构总是执行，无论成功失败
    }

    // 不允许拷贝/移动（RAII 语义）
    ScopedRenderPass(const ScopedRenderPass&) = delete;
    ScopedRenderPass& operator=(const ScopedRenderPass&) = delete;

private:
    VkCommandBuffer cmd_;
    VkRenderPass pass_;
    VkRenderPassBeginInfo beginInfo_;
};

auto RenderFrame(FrameData& frame) -> Result<void>
{
    // RAII 确保 vkCmdEndRenderPass 在函数返回时一定被调用
    ScopedRenderPass pass(frame.cmd, frame.renderPass);

    auto res = BindPipeline(frame.pipeline);
    if (!res) return res.Propagate(); // ScopedRenderPass 析构释放

    res = DrawGeometry(frame.drawList);
    if (!res) return res.Propagate(); // ScopedRenderPass 析构释放

    return Result<void>::Ok(); // ScopedRenderPass 析构释放
}

// GPU 资源延迟清理（配合 Result）
class GpuResourceHandle {
public:
    // 设置待清理资源，n 帧后安全释放
    void MarkForDeletion(VkImage image) {
        pendingDeletions_.push_back({image, kDeletionDelayFrames});
    }

    // 每帧调用：倒计数并释放过期资源
    void TickDeferredCleanup() {
        for (auto& entry : pendingDeletions_) {
            if (--entry.framesRemaining == 0) {
                vkDestroyImage(device_, entry.image, nullptr);
            }
        }
        // 移除已释放的条目...
    }

private:
    static constexpr int kDeletionDelayFrames = 3;
};

// 使用示例：资源创建失败时安全清理
auto CreateGpuResources() -> Result<void>
{
    VkImage image;
    VkResult vkRes = vkCreateImage(device_, &info, nullptr, &image);
    if (vkRes != VK_SUCCESS) {
        return Result<void>::Err(ErrorCode::OutOfGPUMemory,
            "Failed to create image for GBuffer");
    }

    // 设置 deferred cleanup（若后续步骤失败，image 会在 N 帧后释放）
    gpuHandle_.MarkForDeletion(image);

    // ... 后续步骤 ...
    return Result<void>::Ok();
}
```

---

## 设计决策

| 决策 | 理由 |
|------|------|
| 4 级严重度（Fatal / Error / Warning / Info） | 足以覆盖所有场景，又不至于过度细分导致选择困难；与日志级别自然映射 |
| 统一 `Result<T>` 类型 | 消除 bool/nullptr/异常的混乱；`[[nodiscard]]` 强制检查；携带 ErrorCode 和消息 |
| 共享 `ErrorCode` 枚举 | 集中管理便于日志过滤和统计；避免模块间错误码冲突 |
| `DUCT_ASSERT` 仅 Debug/Development | Release 中这些条件应始终成立（否则是 bug）；移除后零开销 |
| `DUCT_VERIFY` 全模式生效 | 外部系统可能失败，Release 中也需记录 |
| Fatal 生成 Minidump | 事后分析崩溃的唯一可靠手段；Release 中也保留 |
| 占位资源而非静默失败 | 品红棋盘格立即可见，开发者能快速定位缺失资源；静默失败则难以发现 |
| Lua pcall 包裹用户回调 | 脚本错误不应崩溃引擎；pcall 捕获后记录错误并跳过 |
| 禁止 C++ 异常 | 游戏引擎性能要求；异常的栈展开开销不可预测；与 C 互操作性差 |
| 模块错误合约表 | 消除当前不一致（Platform 用 Fatal/null/warning，Core OOM 用 abort/null/callback，Resource 静默回退）；每个模块有明确规范 |
