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
2. 刷新所有日志 Sink（确保最后一条 Fatal 写入磁盘）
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
// ⚠️ Phase 0 注意：engine/core/error/error_code.h 当前仅包含 Phase 0 已用到的子集
// （I/O、GPU、Memory、以及 InvalidPath/AlreadyExists）。
// 下方为全引擎规划枚举；各 Phase 实现对应模块时同步添加对应错误码。
enum class ErrorCode : uint32_t {
    Unknown = 0,

    // I/O（Phase 0 已实现）
    FileNotFound,
    FileCorrupted,   // 也用于配置文件格式错误
    PermissionDenied,
    DiskFull,
    InvalidPath,     // Phase 0: 路径格式非法
    AlreadyExists,   // Phase 0: 文件/资源已存在

    // GPU（Phase 0 已实现）
    DeviceLost,
    OutOfGPUMemory,
    ShaderCompilationFailed,
    PipelineCreationFailed,
    SwapchainCreationFailed,
    DescriptorPoolExhausted, // Phase 1+

    // Memory（Phase 0 已实现）
    OutOfMemory,
    PoolExhausted,
    FrameAllocatorExhausted,

    // 通用（Phase 0 已实现）
    InvalidData,

    // Asset（Phase 1+）
    AssetNotFound,
    AssetCorrupted,
    AssetVersionMismatch,
    BundleCorrupted,

    // Network（Phase 7+）
    ConnectionLost,
    Timeout,
    DeserializationFailed,
    PacketCorrupted,
    DesyncDetected,

    // Serialization（Phase 2+）
    ComponentTypeNotFound,
    SchemaVersionMismatch,

    // ECS（Phase 2+）
    EntityNotFound,
    EntityVersionMismatch,
    ComponentRequired,
    ComponentTypeMismatch,

    // Physics（Phase 3+）
    PhysicsStepFailed,
    CollisionDataOverflow,

    // Audio（Phase 3+）
    AudioDeviceFailed,
    AudioStreamCorrupted,

    // Script（Phase 4+）
    LuaError,
    ScriptNotFound,
    HotReloadFailed,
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
| **GPU Bridge (L2b)** | N/A | `Result::Err` | `Result::Err`（触发淘汰） | N/A | `DUCT_ASSERT` |
| **ECS (L3)** | N/A | N/A | `DUCT_ASSERT`（组件存储分配） | N/A | `DUCT_ASSERT`（类型不匹配） |
| **Serialization (L3)** | `Result::Err` | N/A | `Result::Err` | N/A | `Result::Err` + 跳过 |
| **Resource (L4)** | `Result::Err` + 品红占位纹理 | `Result::Err` | `Result::Err` | `Result::Err` + 占位资源 | `Result::Err` + 跳过 |
| **Scene (L5)** | N/A | N/A | `DUCT_ASSERT` | N/A | `DUCT_ASSERT` |
| **Physics (L6)** | N/A | N/A | `Result::Err` | N/A | `DUCT_VERIFY` |
| **Animation (L6)** | N/A | N/A | `Result::Err` | `Result::Err` + T-Pose | `Result::Err` + 跳过 |
| **Camera (L6)** | N/A | N/A | `DUCT_ASSERT` | N/A | `DUCT_VERIFY` |
| **Audio (L7)** | `Result::Err`（流式） | N/A | `Result::Err` | `Result::Err` + 静音 | `DUCT_VERIFY` |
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
