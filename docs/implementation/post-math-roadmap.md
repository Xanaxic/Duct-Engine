# 数学库完成后的实施路线图

> 文档性质：可分发给次级模型执行的任务计划。
> 当前基线：数学库已完成，`engine/core/math` 已具备长期支撑能力。
> 核心目标：先把 Phase 0 做成一个可运行闭环：初始化核心系统 -> 创建 SDL3 窗口 -> 初始化 Vulkan -> swapchain 清屏 -> 稳定关闭。
> 约束来源：`.github/copilot-instructions.md`、`docs/engineering/agent-coding-guidelines.md`、`docs/engineering/project-coding-overrides.md`、`docs/architecture/`。

---

## 复审补强摘要

本计划经过复审后，额外强调以下点，因为这些正是次级模型最容易漏掉或自作主张的地方：

- 任何模型都不能擅自改变 CMake target 依赖方向，尤其是 `duct_core` 与 `duct_platform` 当前实现和部分架构文档存在潜在表述冲突，必须先提出来。
- Vulkan Phase 0 只要求能清屏，不要提前要求 Mesh Shader、Bindless、GPU Resource Bridge、Frame Graph、Shader System。
- 引入第三方依赖必须单独成任务，不能在 Platform/RHI 任务里顺手改 `vcpkg.json`。
- 每个任务包必须交付“变更清单 + API 清单 + 验证命令 + 未完成项”，否则不允许合并给下一个模型继续。
- RHI/Platform/Application 属于强生命周期链路，不能多模型并行抢改。

---

## 0. 总方向

数学库完成后，不要立刻进入 ECS、Scene、Resource、PBR 或 Editor。下一步应该继续把底层运行闭环补齐：

1. 补齐 L1 Core Foundation 中还只是骨架的基础设施。
2. 补齐 L0 Platform 的 SDL3 窗口、事件、输入、计时。
3. 补齐 L2a RHI 的 Vulkan instance/device/surface/swapchain 最小路径。
4. 补齐 Application 最小生命周期，让 runtime app 真正跑一个窗口和清屏循环。
5. 用测试和 CI 固化这个闭环。

推荐大阶段顺序：

```text
R0 当前状态复核
  -> R1 L1 Core 剩余基础设施
  -> R2 L0 Platform 窗口与事件
  -> R3 L2a Vulkan 最小 RHI
  -> R4 Application 运行闭环
  -> R5 测试、CI、文档收口
  -> R6 Phase 1 渲染核心准备
```

当前最重要的判断：**下一块主攻区域是 Platform，不是 ECS。** 但 Platform 前需要先把 VFS、Profiler、TypeRegistry 这几个低风险 L1 任务做掉，避免后续窗口、RHI、Application 都带着占位代码往前走。

---

## 1. 给次级模型的统一执行协议

每个任务交给模型前，都必须附上这一段规则，防止不同模型输出风格漂移。

### 1.1 必读文件

每个任务开始前必须阅读：

- `.github/copilot-instructions.md`
- `docs/engineering/agent-coding-guidelines.md`
- `docs/engineering/project-coding-overrides.md`
- `docs/architecture/05-infrastructure/error-policy.md`
- `docs/architecture/05-infrastructure/module-registry.md`
- 本任务相关的 `docs/architecture/...` 文档
- 本任务涉及目录下的 `CMakeLists.txt`
- 本任务已有测试文件

按任务额外阅读：

- Platform 任务额外读 `docs/architecture/05-infrastructure/threading-model.md`
- RHI/Vulkan 任务额外读 `docs/architecture/05-infrastructure/gpu-feature-profile.md`
- Application 任务额外读 `docs/architecture/05-infrastructure/12-application.md`

### 1.2 禁止事项

- 不要实现不在任务内的系统。
- 不要跨层反向依赖。
- 不要改数学库公共语义，除非任务明确要求。
- 不要把 ECS、Scene、Resource、Editor 概念塞进 Platform 或 RHI。
- 不要用 `bool`、`nullptr`、静默 fallback 表达可失败初始化。
- 不要为了通过编译注释掉测试、禁用警告、绕过错误处理。
- 不要重排无关文件或做大面积格式化。
- 不要擅自新增第三方依赖；确实需要时单独开 build/dependency 任务。
- 不要擅自改变 `target_link_libraries` 方向；发现文档和当前代码冲突时先记录并停止。
- 不要新增全局单例，除非任务明确要求生命周期由全局拥有。
- 不要把“Phase 0 临时 API”伪装成长期稳定 API，必须在注释和文档中标明。

### 1.3 每个任务的 Definition of Done

每个任务结束前必须满足：

- Public 头文件自包含。
- 文件命名、命名空间、函数命名符合项目规范。
- CMake target 更新完整。
- 新增 public API 有单元测试或集成测试。
- 可失败操作返回 `duct::Result<T>` 或 `duct::Result<void>`。
- 至少运行：

```powershell
cmake --preset debug-vcpkg
cmake --build --preset debug-vcpkg
ctest --preset debug --output-on-failure
```

如果因为本机依赖、GPU、Vulkan SDK 等原因不能运行，必须在交付说明中写清楚原因。

### 1.4 模型分包原则

每个模型一次只负责一个清晰包：

- 同一时间不要让两个模型修改同一批文件。
- Platform、RHI、Application 不能并行改同一条初始化链。
- Core 小模块可以并行，但必须保证写入目录不重叠。
- 测试文件由对应功能任务负责，不要单独丢给一个模型补测试。

推荐分包粒度：一个任务包控制在 5-15 个文件以内。

### 1.5 每个任务的交付清单

次级模型交付时必须包含：

- 修改文件列表：按模块分组。
- 新增/修改 API 列表：列出函数、类、配置项、CMake target。
- 依赖变化：说明是否改了 `target_link_libraries`、`vcpkg.json`、include 路径。
- 验证命令：粘贴实际运行的命令和结果。
- 未完成项：如果有环境限制、GPU 限制、窗口测试无法跑，必须明确。
- 后续风险：列出下一个任务可能踩到的接口或生命周期点。

### 1.6 必须升级给上级模型的情况

遇到以下情况，次级模型不要继续硬做：

- 需要改变模块依赖方向。
- 需要引入新第三方库。
- 需要重命名或重塑现有公共 API。
- 需要修改数学库稳定 API。
- Vulkan required feature 与 `gpu-feature-profile.md`、当前机器能力或 Phase 0 目标冲突。
- 同一文件已有未解释的大量改动，且影响本任务。
- 任务需要跨越两个大阶段，例如同时改 Platform、RHI、Application。

---

## 2. 当前代码状态判断

已完成或基本完成：

- 构建骨架：`duct_core`、`duct_platform`、`duct_rhi`、`duct_runtime`、`duct_editor`
- 错误处理：`Result<T>`、`ErrorCode`、assert/verify
- 日志系统
- 内存分配器：default / pool / linear
- CVar 基础系统
- 数学库、数学测试、数学 benchmark

仍是明显骨架或占位：

- `engine/core/profiler/profiler.h`
- `engine/core/io/vfs.h`
- `engine/core/reflection/type_registry.h`
- `engine/platform/platform.h/.cpp`
- `engine/platform/sdl3/sdl3_platform.h`
- `engine/rendering/rhi/rhi_device.h`
- `engine/rendering/rhi/rhi.cpp`
- `engine/rendering/vulkan/vk_device.h`
- `runtime-app/main.cpp`
- `editor-app/main.cpp`

下一步路线要围绕这些占位点展开。

---

## 2.5 架构边界复核

这部分是给执行模型的硬边界，优先级高于单个任务里的建议 API。

### 2.5.1 CMake 依赖方向

当前仓库中 `duct_platform` 已经链接 `duct_core`，因为 Platform 需要 `Result<T>`、日志、错误处理等基础工具。部分架构文档中存在“Core 依赖 Platform”的描述，这与当前实现方向可能冲突。

执行规则：

- 不要在普通任务里反转 `duct_core` / `duct_platform` 的链接方向。
- Phase 0 暂按当前代码执行：`duct_platform -> duct_core`，`duct_rhi -> duct_core`，后续 `duct_application -> duct_platform + duct_rhi`。
- 如果某任务认为必须调整方向，必须单独提出“依赖方向决策任务”，同时更新 `module-registry.md` 和相关 CMake。

### 2.5.2 Public Header 污染控制

- `engine/platform/*.h` 不应该暴露 SDL3 类型。
- `engine/rendering/rhi/*.h` 不应该暴露 Vulkan 类型。
- Vulkan 类型可以出现在 `engine/rendering/vulkan/*`。
- 如果 Platform 必须创建 `VkSurfaceKHR`，优先用窄桥接头文件隔离，不要让普通 `platform.h` include Vulkan。

### 2.5.3 生命周期所有权

所有拥有外部资源的对象必须 move-only：

- SDL window owner
- Vulkan instance/device/swapchain owner
- Application owner
- File handle owner

析构函数必须可安全处理“部分初始化失败后清理”的状态。初始化中途失败时，已经创建的资源必须释放。

### 2.5.4 Phase 0 Vulkan 特性边界

Phase 0 清屏只需要：

- Vulkan loader 和 headers 可用。
- Instance 创建。
- Surface 创建。
- Physical device 支持 Vulkan 1.3 或项目明确接受的最低版本。
- Logical device 支持 graphics + present queue。
- `VK_KHR_swapchain`。

Phase 0 不要求：

- Mesh Shader。
- Bindless / descriptor indexing。
- GPU Resource Bridge。
- Shader compilation。
- Frame Graph。
- Timeline semaphore 的完整抽象。
- VMA 接入。

如果为了清屏必须临时使用某个 Vulkan 机制，必须选择最小实现，并在 R6 中安排替换或扩展。

---

## 3. R0：当前状态复核与基线固定

目标：让后续模型基于同一个真实状态执行，先确认数学库完成后的仓库能稳定构建。

### R0.T1 构建与测试基线复核

负责范围：

- 不修改代码，除非发现文档中的命令已失效。

执行步骤：

1. 运行 `cmake --preset debug-vcpkg`。
2. 运行 `cmake --build --preset debug-vcpkg`。
3. 运行 `ctest --preset debug --output-on-failure`。
4. 记录测试数量、失败项、失败原因。
5. 如失败来自环境缺失，记录缺什么，不要改代码绕过。

验收：

- 有一份明确的基线结果。
- 如果失败，能明确分辨是环境问题还是代码问题。

建议交付：

- 更新 `docs/implementation/phase-0-plan.md` 的“最新验证”小节，或新增一条变更追踪。

### R0.T2 依赖与占位 API 审计

负责范围：

- 不修改实现代码。
- 可修改本计划或 `phase-0-plan.md` 里的状态记录。

执行步骤：

1. 列出所有当前 CMake target 和链接关系。
2. 列出 public header 中仍然只有占位函数的模块。
3. 对比 `module-registry.md`，标出与当前 CMake 不一致的地方。
4. 标出每个后续任务会触碰的 CMake 文件。

验收：

- 后续模型知道哪些 target 已存在、哪些 target 还不存在。
- 明确 `duct_core` / `duct_platform` 依赖方向暂按当前代码，不在实现任务中擅自翻转。

---

## 4. R1：L1 Core 剩余基础设施

目标：在进入 Platform/RHI 之前，先把低层基础工具从占位变成可用。这个阶段不涉及 SDL3、不涉及 Vulkan。

### R1.T1 Profiler 封装

架构参考：

- `docs/architecture/01-core/02-core-foundation.md`

负责文件：

- `engine/core/profiler/profiler.h`
- 可选新增 `engine/core/profiler/profiler.cpp`
- `engine/core/CMakeLists.txt`
- `tests/unit/core/test_profiler.cpp`
- `tests/unit/core/CMakeLists.txt`

目标：

- 提供 Tracy 可选封装，但在不开 Tracy 或无 Tracy 时必须零成本/低成本可编译。
- Phase 0 只做宏和轻量 API，不做 GUI、不做远程 profiler 配置。

建议 API：

```cpp
namespace duct::profiler {
void Init();
void Shutdown();
void FrameMark();
bool IsEnabled() noexcept;
}

#define DUCT_PROFILE_SCOPE(name)
#define DUCT_PROFILE_FUNCTION()
#define DUCT_PROFILE_FRAME()
```

实现要求：

- `DUCT_ENABLE_PROFILING` 关闭时宏为空。
- `DUCT_ENABLE_PROFILING` 开启时再包含 Tracy 头。
- 不让 Tracy 头污染所有公共 include，能前置就前置。
- 不引入对 Platform/RHI 的依赖。
- 不要默认启用 Tracy server 或后台线程；Phase 0 只提供编译期封装。
- 如果当前 `vcpkg.json` 已有 Tracy，仍不要在本任务里调整包版本。

测试：

- profiling 关闭时，包含 `profiler.h` 的测试能编译运行。
- `Init()` / `Shutdown()` 可重复安全调用或明确禁止重复并测试。

验收：

- `duct_core` 不需要上层模块即可编译。
- `DUCT_PROFILE_SCOPE("x")` 能在普通函数中使用。

### R1.T2 Physical VFS 第一版

架构参考：

- `docs/architecture/01-core/02-core-foundation.md`
- `docs/architecture/05-infrastructure/28-testing.md`

负责文件：

- `engine/core/io/vfs.h`
- 新增 `engine/core/io/vfs.cpp`
- 可选新增 `engine/core/io/file_handle.h`
- 可选新增 `engine/core/io/file_handle.cpp`
- `engine/core/CMakeLists.txt`
- `tests/unit/core/test_vfs.cpp`
- `tests/unit/core/CMakeLists.txt`

目标：

- Phase 0 只实现 physical directory mount，不实现 pak、压缩、异步 I/O。
- 给 Shader、Config、后续 Resource 提供统一路径入口。

建议 API：

```cpp
namespace duct::io {

struct MountDesc {
    std::string virtualRoot;
    std::filesystem::path physicalRoot;
    int priority = 0;
};

class VFS {
public:
    auto Mount(const MountDesc& desc) -> Result<void>;
    auto Resolve(std::string_view virtualPath) const -> Result<std::filesystem::path>;
    auto Exists(std::string_view virtualPath) const -> bool;
    auto ReadText(std::string_view virtualPath) const -> Result<std::string>;
    auto ReadBinary(std::string_view virtualPath) const -> Result<std::vector<std::byte>>;
};

} // namespace duct::io
```

实现要求：

- 虚拟路径统一使用 `/`。
- 禁止 `..` 逃逸 mount root。
- mount 优先级明确：高 priority 优先，priority 相同后挂载优先或先挂载优先，必须测试。
- 文件读取失败返回 `Result`，不能 silent fallback。
- 不依赖 Platform，先用 C++20 `std::filesystem`。
- `Resolve()` 返回的物理路径必须经过 canonical/weakly_canonical 或等价校验，确保仍在 mount root 下。
- 读取二进制时不要把 `char` 缓冲直接 reinterpret 成结构体；VFS 只负责字节，不负责反序列化。
- 不实现异步 I/O、pak、zstd 解压、文件监听；这些属于后续 Resource/Tools 阶段。

测试：

- mount 后读取文本文件。
- 不存在文件返回 `FileNotFound`。
- `..` 越界路径返回错误。
- 多 mount 优先级覆盖。
- Windows 反斜杠输入能规范化。

验收：

- 可用 `VFS` 读取 `config/engine.toml`。
- 未来 RHI Shader System 能复用，不需要改接口。

### R1.T3 TypeRegistry 骨架落地

架构参考：

- `docs/architecture/01-core/02-core-foundation.md`
- `docs/architecture/01-core/04-ecs.md`
- `docs/architecture/01-core/14-serialization.md`

负责文件：

- `engine/core/reflection/type_registry.h`
- 新增 `engine/core/reflection/type_registry.cpp`
- `engine/core/CMakeLists.txt`
- `tests/unit/core/test_type_registry.cpp`
- `tests/unit/core/CMakeLists.txt`

目标：

- 只实现 L1 元数据注册表，不实现 ECS 和 Serialization。
- 为 Phase 2 的 ECS/Serialization 解循环依赖。

建议类型：

```cpp
namespace duct::core {

struct PropertyInfo {
    std::string name;
    std::size_t offset = 0;
    std::size_t size = 0;
    std::uint64_t typeHash = 0;
};

struct ComponentTypeDesc {
    std::uint64_t typeHash = 0;
    std::string typeName;
    std::size_t size = 0;
    std::size_t alignment = 0;
    std::vector<PropertyInfo> properties;
};

class TypeRegistry {
public:
    auto RegisterComponent(ComponentTypeDesc desc) -> Result<void>;
    auto GetComponentType(std::uint64_t typeHash) const -> const ComponentTypeDesc*;
    auto GetComponentType(std::string_view typeName) const -> const ComponentTypeDesc*;
    auto Clear() -> void;
};

} // namespace duct::core
```

实现要求：

- 重复 type hash 或重复 name 返回错误。
- `ComponentTypeDesc` 必须校验 size/alignment 非零。
- 不依赖 EnTT。
- 不依赖 Serialization。
- 不使用全局单例也可以，优先实例化对象，后续 Application 再决定生命周期。
- 不要添加宏反射系统；Phase 2 ECS 任务再决定注册宏。
- 不要存储指向临时字符串的 `string_view`，注册表内部必须拥有 name 字符串。
- 不要在 TypeRegistry 里执行构造、析构、序列化逻辑；这里只存元数据。

测试：

- 注册并按 hash/name 查询。
- 重复注册失败。
- 空 name、size=0、alignment=0 失败。
- `Clear()` 后查询为空。

验收：

- ECS 未来只需调用这个注册表，不需要迁移接口。

### R1.T4 CVar 与 Config 文件读取衔接

架构参考：

- `docs/architecture/01-core/02-core-foundation.md`

负责文件：

- `engine/core/config/cvar.h`
- `engine/core/config/cvar.cpp`
- 可选新增 `engine/core/config/config_loader.h`
- 可选新增 `engine/core/config/config_loader.cpp`
- `tests/unit/core/test_cvar_simple.cpp`

目标：

- 当前 CVar 已有基础能力。此任务只补“从 config/engine.toml 加载 Phase 0 配置”的最小路径。
- 不实现完整热重载、不实现复杂 TOML 写回。

建议配置项：

```toml
[window]
title = "Duct Engine"
width = 1280
height = 720
resizable = true
high_dpi = true

[rendering]
clear_color = [0.05, 0.08, 0.12, 1.0]
validation = true
vsync = "mailbox"
```

实现要求：

- 如果项目目前没有 TOML parser，可先做极小 parser 或 key-value loader，但必须写清限制。
- 更推荐引入 `toml11` 或 vcpkg TOML 包时单独做 build 变更任务，不要混在 Platform/RHI 里。
- 配置读取失败返回 `Result`，runtime 决定是否使用默认值。
- 如果做极小 parser，只允许覆盖 `config/engine.toml` 当前需要的键，不要伪装成完整 TOML 支持。
- 配置层只能生成 plain config struct，不要让 CVar 系统直接知道 Window 或 RHI 类型。

验收：

- runtime app 后续可以从 config 得到窗口尺寸和 clear color。

---

## 5. R2：L0 Platform 窗口、事件、输入、计时

目标：实现可关闭的 SDL3 主窗口和帧级事件/输入快照。这个阶段只打开窗口，不初始化 Vulkan。

### R2.T1 Platform 模块重构为真实生命周期

架构参考：

- `docs/architecture/01-core/01-platform.md`
- `docs/architecture/05-infrastructure/12-application.md`

负责文件：

- `engine/platform/platform.h`
- `engine/platform/platform.cpp`
- 新增 `engine/platform/window.h`
- 新增 `engine/platform/event.h`
- 新增 `engine/platform/timer.h`
- `engine/platform/CMakeLists.txt`
- `tests/unit/platform/test_platform_types.cpp`

目标：

- 建立 Platform public API 和核心数据类型。
- 还不直接写完整 SDL3 实现，先把边界定住。
- 明确 Platform 的主线程约束。

建议 public API：

```cpp
namespace duct::platform {

struct PlatformInitDesc {
    const char* appName = "Duct Engine";
    bool enableGamepad = false;
};

class Platform {
public:
    static auto Create(const PlatformInitDesc& desc) -> Result<Platform>;
    Platform(Platform&&) noexcept;
    auto operator=(Platform&&) noexcept -> Platform&;
    ~Platform();

    auto CreateWindow(const WindowDesc& desc) -> Result<Window>;
    void PollEvents();
    bool ShouldQuit() const noexcept;
    Timer& GetTimer() noexcept;
};

} // namespace duct::platform
```

实现要求：

- public API 不暴露 `SDL_Window*`。
- RAII 生命周期清晰。
- move-only，禁止 copy。
- 不依赖 RHI。
- Platform 可以依赖 `duct_core`，但不能依赖 `duct_rhi`。
- `PollEvents()`、Window 操作、Input 更新都标注主线程调用约束。
- 不要在 public API 中使用裸拥有指针；如需 PIMPL，用 `std::unique_ptr`。

验收：

- `platform.h` 可被 runtime include。
- 空实现不允许长期存在，本任务如果先做 API，必须紧跟 R2.T2。

### R2.T2 SDL3 初始化与主窗口

架构参考：

- `docs/architecture/01-core/01-platform.md`

负责文件：

- `engine/platform/platform.cpp`
- 新增 `engine/platform/window.cpp`
- 新增 `engine/platform/sdl3/sdl3_window.h`
- 新增 `engine/platform/sdl3/sdl3_window.cpp`
- `engine/platform/CMakeLists.txt`
- `vcpkg.json` 如 SDL3 target 配置不完整

目标：

- `duct_runtime` 能创建一个 SDL3 窗口，显示出来，点击关闭可退出。

实现要求：

- 使用 SDL3 API，不使用 SDL2 写法。
- `WindowDesc` 至少支持 title、width、height、resizable、highDpi、vsync。
- 保存 logical size 与 framebuffer size。
- window destroy 与 `SDL_Quit` 顺序正确。
- 失败返回 `Result`。
- 如果 SDL3 CMake target 名称在本地不同，先查 vcpkg 生成的 config，不要猜 target。
- 窗口大小为 0 或最小化时必须有可查询状态，供 RHI 跳过渲染。
- 不要在 Platform 层创建 renderer、SDL_Renderer、SDL_GPU 或 Vulkan swapchain。

验收：

- runtime 能打开窗口并关闭。
- SDL 初始化失败、窗口创建失败有明确错误。

### R2.T3 Event Queue 与窗口事件转换

架构参考：

- `docs/architecture/01-core/01-platform.md`

负责文件：

- `engine/platform/event.h`
- 新增 `engine/platform/event.cpp`
- 新增 `engine/platform/sdl3/sdl3_event_converter.h`
- 新增 `engine/platform/sdl3/sdl3_event_converter.cpp`
- `tests/unit/platform/test_event_queue.cpp`

目标：

- 将 SDL event 转成引擎 event。
- Phase 0 只需要窗口、键盘、鼠标、quit 事件。

建议事件：

```cpp
enum class EventType {
    Quit,
    WindowClose,
    WindowResize,
    WindowFramebufferResize,
    WindowFocus,
    KeyDown,
    KeyUp,
    MouseMove,
    MouseButtonDown,
    MouseButtonUp,
    MouseWheel,
};
```

实现要求：

- 固定容量 ring buffer 或 `std::vector` 帧内队列均可。Phase 0 优先简单可靠。
- `PollEvents()` 每帧清空上一帧事件。
- 不做 callback 系统，先让 Application 主循环消费。
- DPI / framebuffer resize 必须保留事件，RHI swapchain 依赖它。
- Event 必须是值类型，不持有 SDL event 指针。
- TextInput 可以先不实现，但 KeyDown/KeyUp 和窗口关闭必须完整。
- 每个 Event 必须带 window id，哪怕 Phase 0 只有主窗口。

测试：

- 可手动 push 测试事件，验证队列顺序。
- 队列满时行为明确：返回错误、丢弃旧事件或扩容，必须测试。

验收：

- Application 能通过事件知道窗口是否关闭、是否 resize。

### R2.T4 Timer 与帧时间统计

架构参考：

- `docs/architecture/01-core/01-platform.md`
- `docs/architecture/05-infrastructure/12-application.md`

负责文件：

- `engine/platform/timer.h`
- 新增 `engine/platform/timer.cpp`
- `tests/unit/platform/test_timer.cpp`

目标：

- 提供可变 dt、总时间、帧计数、平滑 fps。

建议 API：

```cpp
class Timer {
public:
    void Reset();
    float Tick();
    float GetDeltaTime() const noexcept;
    float GetSmoothDeltaTime() const noexcept;
    double GetTotalTime() const noexcept;
    std::uint64_t GetFrameCount() const noexcept;
};
```

实现要求：

- 使用 `std::chrono::steady_clock` 即可。
- delta clamp 上限建议 0.25s，避免断点后物理累积爆炸。
- 不要依赖 SDL 计时，保持可测试。

验收：

- 单元测试验证 Reset、Tick、frame count 单调递增。

### R2.T5 Keyboard/Mouse 原始输入快照

架构参考：

- `docs/architecture/01-core/01-platform.md`

负责文件：

- 新增 `engine/platform/input.h`
- 新增 `engine/platform/input.cpp`
- `engine/platform/event.*`
- `tests/unit/platform/test_input_snapshot.cpp`

目标：

- Phase 0 只做 raw input，不做 ActionMap。
- runtime 可用 Escape 退出，后续 editor camera 可复用。

建议 API：

```cpp
class Input {
public:
    void BeginFrame();
    void ApplyEvent(const Event& event);

    bool IsKeyDown(KeyCode key) const;
    bool WasKeyPressed(KeyCode key) const;
    bool WasKeyReleased(KeyCode key) const;

    math::float2 GetMousePosition() const;
    math::float2 GetMouseDelta() const;
    bool IsMouseButtonDown(MouseButton button) const;
};
```

实现要求：

- `BeginFrame()` 清空 pressed/released/delta。
- SDL keycode 不要直接泄漏到上层 public API，除非明确用别名封装。
- 鼠标坐标用逻辑像素。
- 输入状态只由事件更新，不要每个查询临时调用 SDL 全局状态，避免同一帧内状态不一致。
- 不做 ActionMap、context stack、gamepad、文本输入法；这些后续再补。

验收：

- 单元测试通过手工事件验证 pressed/down/released 三态。

---

## 6. R3：L2a Vulkan 最小 RHI

目标：只做 Vulkan 最小可用链路。不要做 Frame Graph，不要做 Shader，不要做 GPU Resource Bridge。

### R3.T1 RHI 类型与错误边界

架构参考：

- `docs/architecture/01-core/03a-rendering-rhi.md`

负责文件：

- `engine/rendering/rhi/rhi_device.h`
- 新增 `engine/rendering/rhi/rhi_config.h`
- 新增 `engine/rendering/rhi/rhi_types.h`
- 新增 `engine/rendering/rhi/rhi_swapchain.h`
- `engine/rendering/rhi/CMakeLists.txt`
- `tests/unit/rendering/test_rhi_types.cpp`

目标：

- 先定 public RHI 边界，不暴露 Vulkan headers 给普通调用方。

建议 API：

```cpp
namespace duct::rhi {

struct RHIConfig {
    bool enableValidation = true;
    std::uint32_t maxFramesInFlight = 2;
};

struct ClearColor {
    float r = 0.05f;
    float g = 0.08f;
    float b = 0.12f;
    float a = 1.0f;
};

class RHIDevice {
public:
    virtual ~RHIDevice() = default;
    virtual Backend GetBackend() const noexcept = 0;
    virtual auto BeginFrame() -> Result<void> = 0;
    virtual auto ClearAndPresent(const ClearColor& color) -> Result<void> = 0;
    virtual void WaitIdle() noexcept = 0;
};

} // namespace duct::rhi
```

实现要求：

- RHI public header 尽量不 include `<vulkan/vulkan.h>`。
- Vulkan 细节放 `engine/rendering/vulkan/`。
- `ClearAndPresent` 是 Phase 0 临时 API，文档注明 Phase 1 会被 Frame Graph 替换。
- 不要把 `VkDevice`、`VkImage`、`VkSwapchainKHR` 暴露给 `runtime-app` 或 `application`。
- 不要设计完整 Buffer/Texture/Pipeline API；R6 再做。
- RHI 初始化需要接收 Platform window/surface 能力，但不能让 Platform 依赖 RHI target。

验收：

- runtime 可只依赖 RHI interface。

### R3.T2 Vulkan Instance 与 Debug Messenger

架构参考：

- `docs/architecture/01-core/03a-rendering-rhi.md`

负责文件：

- 新增 `engine/rendering/vulkan/vk_common.h`
- 新增 `engine/rendering/vulkan/vk_instance.h`
- 新增 `engine/rendering/vulkan/vk_instance.cpp`
- 新增 `engine/rendering/vulkan/vk_debug.h`
- 新增 `engine/rendering/vulkan/vk_debug.cpp`
- `engine/rendering/rhi/CMakeLists.txt`

目标：

- 创建 Vulkan 1.3 instance。
- Debug 构建启用 validation layer 和 debug utils。

实现要求：

- instance extensions 必须合并 Platform 提供的 surface extensions。
- validation layer 不可用时返回清晰错误，或在非 Debug 下关闭。
- debug callback 写入 `duct::log`。
- 支持 `VK_KHR_surface` 和平台 surface extension。
- Debug/Development 默认开启 validation，Release 默认关闭。
- 如果 validation layer 缺失，在 Debug 下可以返回错误；如果选择降级，必须记录明确 warning 并在交付说明解释。
- 所有 Vulkan 调用失败必须附带 `VkResult` 数值和调用上下文。

验收：

- 无窗口时可创建 headless instance 的话可以测试；如果必须 surface extensions，则在集成测试验证。

### R3.T3 Physical Device 与 Logical Device

架构参考：

- `docs/architecture/01-core/03a-rendering-rhi.md`

负责文件：

- 新增 `engine/rendering/vulkan/vk_physical_device.h`
- 新增 `engine/rendering/vulkan/vk_physical_device.cpp`
- 新增 `engine/rendering/vulkan/vk_device.cpp`
- 更新 `engine/rendering/vulkan/vk_device.h`

目标：

- 选择支持 Vulkan 1.3、graphics queue、present queue 的 GPU。
- 创建 logical device 和 queue。

实现要求：

- 检查必需扩展：`VK_KHR_swapchain`。
- 优先离散 GPU，其次集成 GPU。
- 对不满足条件的设备记录原因。
- `WaitIdle()` 正确调用。
- Phase 0 不要因为缺 Mesh Shader、descriptor indexing、fragment shading rate 而拒绝设备。
- 如果使用 dynamic rendering，需要检查对应 Vulkan 1.3 feature；如果采用传统 render pass 清屏，则不要强制开启不使用的 feature。
- Queue family 选择必须分别记录 graphics family 和 present family，二者可能不同。

验收：

- 本地有 Vulkan SDK/GPU 时能初始化 device。
- 无 GPU/驱动不满足时错误信息可读。

### R3.T4 SDL3 Surface 桥接

架构参考：

- `docs/architecture/01-core/01-platform.md`
- `docs/architecture/01-core/03a-rendering-rhi.md`

负责文件：

- `engine/platform/window.h`
- `engine/platform/sdl3/sdl3_window.*`
- `engine/rendering/vulkan/vk_instance.*`

目标：

- Platform 提供创建 Vulkan surface 所需能力，但 Platform 不依赖 RHI。

推荐边界：

- `platform::Window` 可提供 `GetRequiredVulkanExtensions()`。
- `platform::Window` 可提供 `CreateVulkanSurface(void* vkInstance)` 或放一个窄接口文件。
- 如果必须 include Vulkan 类型，应隔离在 `platform/vulkan_surface.h`，避免污染普通 Platform。

实现要求：

- Platform 可以依赖 Vulkan headers 吗？可以谨慎接受，因为 surface 创建属于窗口平台能力；但不能依赖 RHI target。
- CMake 不能形成 `duct_platform -> duct_rhi`。
- 如果使用 `void*` 传递 Vulkan instance，必须在实现文件内立刻转换并校验，不要让 `void*` 扩散到 RHI public API。
- 更推荐 `platform/vulkan_surface.h` 暴露最小 Vulkan surface 函数，普通 `platform.h` 不 include 它。

验收：

- Vulkan 能拿到 `VkSurfaceKHR`。
- 依赖图仍然是 RHI 依赖 Platform，Platform 不依赖 RHI。

### R3.T5 Swapchain 与清屏 Present

架构参考：

- `docs/architecture/01-core/03a-rendering-rhi.md`

负责文件：

- 新增 `engine/rendering/vulkan/vk_swapchain.h`
- 新增 `engine/rendering/vulkan/vk_swapchain.cpp`
- 新增 `engine/rendering/vulkan/vk_frame.h`
- 新增 `engine/rendering/vulkan/vk_frame.cpp`
- `engine/rendering/vulkan/vk_device.*`
- `tests/integration/rendering/test_vulkan_clear.cpp`

目标：

- 创建 swapchain。
- 每帧 acquire image -> command buffer clear color -> present。

实现要求：

- 使用 Vulkan 1.3 dynamic rendering 或最小 render pass 均可；Phase 0 推荐最简单稳定方案。
- 支持 `VK_ERROR_OUT_OF_DATE_KHR` 和 `VK_SUBOPTIMAL_KHR`。
- 窗口最小化或 framebuffer size 为 0 时跳过渲染。
- max frames in flight 先用 2。
- 所有 Vulkan 对象有销毁顺序。
- swapchain 重建必须先停止使用旧 framebuffer/image view；必要时 `vkDeviceWaitIdle`，Phase 0 优先稳定。
- acquire、submit、present 的 semaphore/fence 生命周期必须按 frame-in-flight 管理，不能每帧泄漏创建。
- 清屏颜色必须来自参数或 config，不要写死在 Vulkan 层。

验收：

- `duct_runtime` 窗口显示 clear color。
- 关闭窗口无验证层错误。
- 调整窗口大小不会崩溃。

---

## 7. R4：Application 最小运行闭环

目标：把 Core、Platform、RHI 串成一个可维护的生命周期，不让 `main.cpp` 直接堆初始化细节。

### R4.T1 Application 模块骨架

架构参考：

- `docs/architecture/05-infrastructure/12-application.md`

负责文件：

- 新增 `engine/application/CMakeLists.txt`
- 新增 `engine/application/application.h`
- 新增 `engine/application/application.cpp`
- `engine/CMakeLists.txt`
- `runtime-app/CMakeLists.txt`
- `editor-app/CMakeLists.txt`
- `runtime-app/main.cpp`

目标：

- 新增 `duct_application` target，负责顶层生命周期。

建议 API：

```cpp
namespace duct::app {

struct ApplicationDesc {
    const char* configPath = "config/engine.toml";
    bool enableRendering = true;
};

class Application {
public:
    static auto Create(const ApplicationDesc& desc) -> Result<Application>;
    Application(Application&&) noexcept;
    auto operator=(Application&&) noexcept -> Application&;
    ~Application();

    auto Run() -> Result<void>;
    void RequestQuit();
};

} // namespace duct::app
```

实现要求：

- 初始化顺序：log/config -> platform -> rhi。
- 关闭顺序反过来：rhi wait idle/shutdown -> platform -> log。
- `main.cpp` 只负责调用 `Application::Create()` 和 `Run()`。
- Application 是第一个可以拥有多个子系统实例的地方；下层模块不要自己创建全局生命周期。
- `Create()` 失败必须清理已经初始化的子系统。
- `Run()` 返回错误时，`main.cpp` 必须转成非零退出码。

验收：

- runtime app 可运行窗口和清屏循环。
- editor app 暂时可复用同一 Application 或保持最小输出，但不要实现 Editor。

### R4.T2 Game Loop 与事件驱动退出

架构参考：

- `docs/architecture/05-infrastructure/12-application.md`

负责文件：

- 新增 `engine/application/game_loop.h`
- 新增 `engine/application/game_loop.cpp`
- `engine/application/application.cpp`

目标：

- 形成稳定主循环。

循环结构：

```cpp
while (!quit) {
    platform.PollEvents();
    input.BeginFrame();
    for (const Event& event : platform.GetEvents()) {
        input.ApplyEvent(event);
        if (event.type == Quit || event.type == WindowClose) quit = true;
    }

    timer.Tick();
    rhi.BeginFrame();
    rhi.ClearAndPresent(clearColor);
}
```

实现要求：

- Escape 可退出。
- resize 事件通知 RHI 需要重建 swapchain。
- dt 暂时只记录，不驱动 ECS。
- 主循环中必须先 pump events，再 tick timer，再 render。
- framebuffer size 为 0 时不要 busy spin；可以等待事件或 sleep 一小段时间。
- 不要加入 fixed physics timestep；没有 Physics/ECS 时只保留结构注释或后续 TODO。

验收：

- 连续运行 60 秒无内存泄漏或 Vulkan 验证层错误。

### R4.T3 Runtime 配置接入

架构参考：

- `docs/architecture/01-core/02-core-foundation.md`
- `docs/architecture/05-infrastructure/12-application.md`

负责文件：

- `config/engine.toml`
- `engine/application/application.cpp`
- `engine/core/config/*`

目标：

- 用 config 控制窗口标题、大小、clear color、validation。

实现要求：

- config 读取失败时记录 warning 并使用默认配置，除非文件格式错误严重到无法继续。
- 默认值集中定义，不能散落魔法数字。

验收：

- 修改 `config/engine.toml` 的 clear color 后重启能看到颜色变化。

---

## 8. R5：测试、CI、文档收口

目标：让 Phase 0 闭环可持续维护，不依赖人工手测。

### R5.T1 Platform 单元测试整理

负责文件：

- `tests/unit/platform/CMakeLists.txt`
- `tests/unit/platform/test_event_queue.cpp`
- `tests/unit/platform/test_input_snapshot.cpp`
- `tests/unit/platform/test_timer.cpp`
- `tests/CMakeLists.txt`

目标：

- 将纯 CPU、无窗口测试归入 CTest。

验收：

- 无 SDL window 环境也能跑 Platform 纯逻辑测试。

### R5.T2 RHI 集成测试分层

负责文件：

- `tests/integration/rendering/CMakeLists.txt`
- `tests/integration/rendering/test_vulkan_device.cpp`
- `tests/integration/rendering/test_vulkan_clear.cpp`
- `tests/CMakeLists.txt`

目标：

- RHI 测试按是否需要 GPU/window 分标签。

建议标签：

- `unit`
- `platform`
- `rhi`
- `gpu`
- `window`
- `integration`

验收：

- CI 默认跑 CPU unit。
- 本地完整测试可跑 GPU/window 集成测试。

### R5.T3 GitHub Actions 更新

负责文件：

- `.github/workflows/ci.yml`

目标：

- Windows + Linux 构建。
- CPU 单元测试。
- 不在普通 hosted runner 上强制跑 Vulkan window 测试。

验收：

- PR 至少验证 build + CPU unit tests。

### R5.T4 Phase 0 状态文档更新

负责文件：

- `docs/implementation/phase-0-plan.md`
- `README.md` 如运行方式变化

目标：

- 把已完成任务和下一步状态写清。

验收：

- 新人只看 README + phase plan 就能配置、构建、运行 runtime。

### R5.T5 依赖边界自动检查

负责文件：

- 可选新增 `tools/check_include_boundaries.py`
- 可选新增 `tests/unit` 或 CI 中的脚本调用
- `.github/workflows/ci.yml`

目标：

- 防止后续模型把 SDL/Vulkan/ECS include 泄漏到错误层。

最低检查：

- `engine/core/**` 不 include SDL、Vulkan、EnTT。
- `engine/platform/**` 不 include RHI 头。
- `engine/rendering/rhi/**` public headers 不 include SDL。
- `runtime-app/**` 不 include `engine/rendering/vulkan/**`。

验收：

- CI 或本地脚本能发现明显的反向 include。
- 脚本失败信息能指出违规文件。

---

## 9. R6：Phase 1 渲染核心准备

这个阶段在 Phase 0 清屏闭环稳定后再开始。

### R6.T1 RHI 资源类型补全

范围：

- `RHIBuffer`
- `RHITexture`
- `RHISampler`
- resource usage enum
- memory usage enum
- debug name

不包含：

- Resource system
- Material
- Mesh
- ECS

前置条件：

- M3 Vulkan 清屏完成。
- RHI public header 没有 Vulkan 类型泄漏。
- Swapchain resize 稳定。

### R6.T2 Command List 与同步抽象

范围：

- command pool
- command buffer
- fence
- semaphore
- queue submit
- timeline semaphore 如时间允许

目标：

- 为 triangle 和 Frame Graph 做准备。

### R6.T3 Shader System 第一版

范围：

- shader source path
- compile GLSL/HLSL to SPIR-V
- reflection 可先延期
- shader module cache

### R6.T4 Frame Graph 第一版

范围：

- pass declaration
- read/write resource declaration
- topological sort
- transient resource 简化版

### R6.T5 GPU Resource Bridge 第一版

范围：

- upload staging buffer
- descriptor allocator
- texture/buffer upload

---

## 10. 推荐执行批次

如果要把任务发给多个次级模型，建议按以下批次执行。

### 批次进入门禁

不要只看“代码能编译”就进入下一批。每批开始前先检查上一批门禁：

| 下一批 | 进入前必须满足 |
|--------|----------------|
| Batch A | R0.T1/R0.T2 完成，当前构建基线和 target 依赖关系已记录 |
| Batch B | Profiler/VFS/TypeRegistry 任务无未解决编译失败；`duct_core` 单元测试通过 |
| Batch C | Runtime 能打开和关闭 SDL3 窗口；Platform 生命周期 API 已稳定 |
| Batch D | Event/Input/Timer 测试通过；Platform 不依赖 RHI；窗口能提供 framebuffer size |
| Batch E | Vulkan instance/device/surface/swapchain 清屏可运行；resize/close 不崩溃 |
| Batch F | Application 接管 main loop；runtime app 不直接操作 SDL/Vulkan 细节 |
| R6 | Phase 0 作为整体可交付：README/phase plan/CI 同步 |

如果某个门禁不满足，不要让下一个模型“顺手修”。先回到对应批次修完，否则后续模型会在错误基础上继续堆代码。

### Batch A：低风险 Core 收口

可以并行，但每个模型负责独立目录。

1. R1.T1 Profiler
2. R1.T2 VFS
3. R1.T3 TypeRegistry

Batch A 完成后必须跑完整 build/test。

合并顺序建议：

1. TypeRegistry。
2. Profiler。
3. VFS。
4. Config loader 如需要单独合并。

原因：TypeRegistry 和 Profiler 几乎不影响运行路径，VFS/Config 更容易触碰 CMake、filesystem 和测试临时文件。

### Batch B：Platform API 与 SDL3 窗口

不要并行拆太碎，建议一个模型顺序做：

1. R2.T1 Platform 生命周期 API
2. R2.T2 SDL3 初始化与主窗口
3. R2.T4 Timer

Batch B 验收：runtime 能打开空窗口并关闭。

### Batch C：Platform 事件与输入

可以交给另一个模型，但要在 Batch B 后执行：

1. R2.T3 Event Queue
2. R2.T5 Keyboard/Mouse input snapshot

Batch C 验收：关闭事件和 Escape 退出可用，事件/输入单元测试通过。

### Batch D：Vulkan 最小链路

不要同时让多个模型改 Vulkan 初始化。建议一个模型顺序做：

1. R3.T1 RHI 类型与错误边界
2. R3.T2 Vulkan Instance 与 Debug Messenger
3. R3.T3 Physical/Logical Device
4. R3.T4 SDL3 Surface 桥接
5. R3.T5 Swapchain 与清屏 Present

Batch D 验收：runtime 显示 clear color，无 validation error。

执行要求：

- 这个 Batch 最好交给更强模型，不建议拆给多个便宜模型并行。
- 每完成一个子任务都要提交中间验证记录，特别是 instance/device/surface/swapchain 四个边界。

### Batch E：Application 闭环

建议一个模型负责：

1. R4.T1 Application target
2. R4.T2 Game loop
3. R4.T3 config 接入

Batch E 验收：`main.cpp` 极简，配置可控制窗口与清屏。

### Batch F：测试与 CI

在 A-E 完成后执行：

1. R5.T1 Platform 单元测试整理
2. R5.T2 RHI 集成测试分层
3. R5.T3 GitHub Actions
4. R5.T4 文档更新

---

## 10.5 小模型任务卡片建议

以下是最适合交给非顶级模型的任务，原因是边界窄、测试明确、不会碰 GPU 生命周期。

### 卡片 A1：TypeRegistry

只允许修改：

- `engine/core/reflection/type_registry.h`
- `engine/core/reflection/type_registry.cpp`
- `engine/core/CMakeLists.txt`
- `tests/unit/core/test_type_registry.cpp`
- `tests/unit/core/CMakeLists.txt`

禁止：

- 不要引入 EnTT。
- 不要做序列化。
- 不要做宏反射。
- 不要添加全局单例。

验收重点：

- 重复注册失败。
- name/hash 双查询正确。
- 注册表内部拥有字符串。

### 卡片 A2：Profiler

只允许修改：

- `engine/core/profiler/profiler.h`
- 可选 `engine/core/profiler/profiler.cpp`
- `engine/core/CMakeLists.txt`
- `tests/unit/core/test_profiler.cpp`
- `tests/unit/core/CMakeLists.txt`

禁止：

- 不要启动 Tracy server。
- 不要添加 Platform/RHI 依赖。
- 不要改 `vcpkg.json`。

验收重点：

- profiling 关闭时宏为空且可编译。
- `DUCT_PROFILE_SCOPE` 可安全放在普通函数里。

### 卡片 A3：VFS

只允许修改：

- `engine/core/io/vfs.h`
- `engine/core/io/vfs.cpp`
- 可选 `engine/core/io/file_handle.h`
- 可选 `engine/core/io/file_handle.cpp`
- `engine/core/CMakeLists.txt`
- `tests/unit/core/test_vfs.cpp`
- `tests/unit/core/CMakeLists.txt`

禁止：

- 不要做 pak。
- 不要做异步 I/O。
- 不要做 zstd 解压。
- 不要引入文件监听。

验收重点：

- `..` 不能逃逸 mount root。
- mount priority 行为有测试。
- `config/engine.toml` 可通过 VFS 读取。

### 卡片 B1：Timer

只允许修改：

- `engine/platform/timer.h`
- `engine/platform/timer.cpp`
- `engine/platform/CMakeLists.txt`
- `tests/unit/platform/test_timer.cpp`

禁止：

- 不要接 SDL。
- 不要接 Application。
- 不要实现 fixed physics timestep。

验收重点：

- 使用 `std::chrono::steady_clock`。
- frame count 单调递增。
- delta 有 clamp。

这些卡片可以较安全地下发给便宜模型。SDL3 window、Vulkan device、swapchain、Application 生命周期不建议给弱模型独立做。

---

## 11. 不同模型的任务提示词模板

把下面模板发给次级模型，然后把具体任务段落粘进去。

```text
你在 Duct Engine 仓库中执行一个严格限定的任务。

必须先阅读：
- .github/copilot-instructions.md
- docs/engineering/agent-coding-guidelines.md
- docs/engineering/project-coding-overrides.md
- [本任务列出的架构文档]
- [本任务负责文件附近的现有代码与 CMakeLists.txt]

只实现以下任务，不要扩展范围：
[粘贴任务 ID、目标、负责文件、实现要求、测试、验收]

硬约束：
- 不要改无关文件。
- 不要引入反向依赖。
- 可失败操作用 duct::Result<T> / Result<void>。
- public header 必须自包含。
- 新增 public API 必须有测试。
- 不要实现 ECS/Scene/Resource/Editor，除非任务明确要求。

完成前运行：
cmake --preset debug-vcpkg
cmake --build --preset debug-vcpkg
ctest --preset debug --output-on-failure

交付说明必须包含：
- 修改了哪些文件。
- 实现了哪些 API。
- 是否改了 CMake target 或第三方依赖。
- 运行了哪些验证命令，结果如何。
- 如果有未完成项或环境限制，明确说明。
- 下一个模型继续时需要注意什么。
```

---

## 12. 关键依赖图

```text
R0 基线复核
  |
  v
R1 Core 剩余基础设施
  |-- Profiler
  |-- VFS
  |-- TypeRegistry
  v
R2 Platform
  |-- 生命周期 API
  |-- SDL3 Window
  |-- Event Queue
  |-- Timer
  |-- Raw Input
  v
R3 Vulkan RHI
  |-- RHI public boundary
  |-- Instance + validation
  |-- Device + queue
  |-- Surface
  |-- Swapchain clear
  v
R4 Application
  |-- Application target
  |-- Game loop
  |-- Config
  v
R5 Tests + CI + Docs
  v
R6 Phase 1 Rendering Core
```

---

## 13. 里程碑验收

### M1：Core Foundation 收口

完成条件：

- Profiler/VFS/TypeRegistry 不再是空占位。
- Core 单元测试全部通过。
- `duct_core` 仍不依赖 Platform/RHI/ECS。

### M2：Platform 可用

完成条件：

- Runtime 能打开 SDL3 窗口。
- 点击关闭和 Escape 都能退出。
- Timer、Event、Input 单元测试通过。
- Platform 不依赖 RHI。

### M3：Vulkan 清屏

完成条件：

- Runtime 窗口显示配置指定 clear color。
- validation layer 无错误。
- resize 不崩溃。
- shutdown 顺序正确，无 Vulkan 对象泄漏。

### M4：Application 闭环

完成条件：

- `runtime-app/main.cpp` 极简。
- Application 管理 init/run/shutdown。
- `config/engine.toml` 控制窗口和渲染基础配置。

### M5：Phase 0 可交付

完成条件：

- Windows/Linux CI 构建通过。
- CPU unit tests 默认通过。
- 本地 GPU/window 集成测试有明确运行方式。
- README 和 Phase 0 文档同步。

---

## 14. 为什么这个顺序最稳

1. L1 剩余基础设施没有 GPU 和窗口依赖，最适合先并行补齐。
2. Platform 是 RHI 的前置条件，因为 Vulkan surface 来自窗口。
3. RHI 最小路径只做清屏，避免过早引入 Frame Graph 和 Shader 复杂度。
4. Application 最后串生命周期，避免在 `main.cpp` 中形成临时胶水代码。
5. 测试和 CI 收口放在每个里程碑之后，最终再统一整理标签和文档。

---

## 15. 下一步立即执行建议

最建议现在发出去的第一批任务：

1. 一个模型做 R1.T2 VFS。
2. 一个模型做 R1.T3 TypeRegistry。
3. 一个模型做 R1.T1 Profiler。

这三个任务互相独立，风险低，能快速把 L1 占位补实。等它们合并并通过 build/test 后，再让更强一点的模型顺序做 Platform SDL3 窗口。Platform 和 Vulkan 初始化不要一开始就分给多个模型并行，否则很容易在生命周期和 CMake 依赖上互相打架。
