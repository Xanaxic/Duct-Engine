# L12: Application Layer

## 职责

Application 层是引擎的顶层生命周期管理器。它负责：

1. **启动流程编排**：按依赖顺序创建 Platform、Window、RHI Device，加载引擎配置
2. **游戏循环驱动**：每帧执行事件轮询、输入处理、帧计时、渲染提交
3. **关闭流程编排**：按初始化的逆序安全销毁所有子系统
4. **生命周期所有权**：持有 Platform、Window、RHI Device 的实例，控制其生存期

> 当前实现补充（2026-05-10）：Phase 2 runtime preview wiring 已收口到 Application。
> `duct_application` 现在还拥有 ResourceRegistry、ECS World、SceneWorld、CameraSystem、
> GPUResourceBridge 和 app-level `IRenderPath`。Scene preview sample wiring 位于
> `engine/application/scene_preview_render_path.*`，不再由 `duct_scene_renderer` 持有。

在 Phase 2 当前实现中，Application 是粘合 L0（Platform）、L1（Core/Config/Profiler）、
L2 渲染基础设施以及当前 Engine Core runtime preview 系统的最外层。它可以依赖下层
engine 模块并编排它们，但下层模块不得 include application 头文件或反向持有 Application 状态。

## 依赖

### Phase 0 实际依赖

```
Application
├── duct_core        → config (EngineConfig 加载), log (日志), error (Result<T>), profiler (帧标记)
├── duct_platform    → Platform (创建/轮询), Window (渲染表面), Input (输入快照), Timer (帧计时), Event (事件类型)
├── duct_rhi         → RHIDevice / RHIConfig / RHICommandList backend-neutral API
├── duct_rhi_vulkan  → concrete Vulkan RHIDevice factory implementation
├── duct_frame_graph → app render-path frame graph execution
├── duct_gpu_bridge  → app-owned upload bridge shared by render paths
├── duct_resource    → app-owned ResourceRegistry / AssetRegistry
├── duct_ecs         → app-owned World
├── duct_scene       → app-owned SceneWorld / transform systems / SceneCameraView
├── duct_camera      → app-owned CameraSystem
└── duct_scene_renderer → renderer core consumed by app-owned scene preview path
```

### Phase 1+ 规划依赖

Application 最终将依赖所有 L0-L11 模块（见下方模块系统章节），但 Phase 0 仅包含上述最小集合。

此外，Application 的游戏循环设计遵循以下权威规范文档：
- `threading-model.md` — 游戏循环的双线程架构（Main + Render）、帧边界同步点、Triple Buffering 协议
- `error-policy.md` — 模块初始化/关闭的 Fatal/Error 处理合约

---

## 模块划分

### Phase 0 实际存在的文件

| 文件 | 命名空间 | 职责 |
|------|---------|------|
| `engine/application/application.h` | `duct::app` | `Application` 类声明 + `ApplicationDesc` + `game_loop` 命名空间 |
| `engine/application/application.cpp` | `duct::app` | `Application::Create()` 工厂、析构函数、`Run()`/`RequestQuit()` |
| `engine/application/application_internal.h` | `duct::app` | `Application::Impl` 结构体（PIMPL，仅在 .cpp 和 game_loop.cpp 间共享） |
| `engine/application/game_loop.h` | `duct::app::game_loop` | `Run(Application&)` 声明 |
| `engine/application/game_loop.cpp` | `duct::app::game_loop` | 实际的 while 循环实现 |

### Phase 2+ 规划（尚未实现）

以下内容属于架构规划，Phase 0 代码中**不存在**：

- 模块注册系统（`Engine.RegisterModule(...)`）
- 拓扑排序初始化
- 循环依赖检测
- Headless 模式初始化路径
- 编辑器模式循环
- 插件系统

所有规划内容在下方标注了 `[Phase 2+]`，与 Phase 0 实际代码区分。

---

## 接口

### ApplicationDesc

```cpp
struct ApplicationDesc {
    const char* configPath = "config/engine.toml";  // 引擎配置文件路径
    bool enableRendering = true;                     // false = 无窗口/无渲染模式（headless 预留）
};
```

`ApplicationDesc` 是 Application 创建的参数结构体。Phase 0 仅支持两个字段：

- `configPath`：指向 TOML 格式的引擎配置文件（默认 `config/engine.toml`）。文件不存在时使用 `EngineConfig` 默认值；文件格式错误时 `Create()` 返回 `Err`。
- `enableRendering`：设为 `false` 时跳过 RHI Device 创建。当前用于无渲染测试场景；未来扩展为 headless 模式的基础。

### Application

```cpp
class Application {
public:
    // 静态工厂：加载配置、创建 Platform、Window、RHI Device，返回完整的 Application 实例
    static auto Create(const ApplicationDesc& desc) -> Result<Application>;

    // 移动语义（move-only，禁止拷贝）
    Application(Application&& other) noexcept;
    auto operator=(Application&& other) noexcept -> Application&;
    Application(const Application&) = delete;
    auto operator=(const Application&) -> Application& = delete;

    ~Application();   // 按初始化逆序销毁所有子系统

    // 启动主循环，阻塞直到 RequestQuit() 被调用或窗口关闭
    auto Run() -> Result<void>;

    // 请求下一帧结束后退出循环（线程安全由调用方保证）
    void RequestQuit();

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
    explicit Application(std::unique_ptr<Impl> impl);

    friend auto game_loop::Run(Application& app) -> Result<void>;
};
```

**关键设计点**：

1. **静态工厂 Create()**：Application 的构造可能失败（配置解析失败、Platform 初始化失败、RHI 设备创建失败），使用静态工厂返回 `Result<Application>` 而非抛出异常。构造函数为私有，强制通过 `Create()` 获取有效实例。

2. **Move-Only**：Application 持有独占资源（Platform、Window、RHI Device），拷贝无意义且危险。移动构造/赋值允许按值返回（配合工厂方法）。

3. **PIMPL**：`struct Impl` 定义在 `application_internal.h` 中，仅在 `application.cpp` 和 `game_loop.cpp` 之间共享。外部代码通过 `Application` 的公有接口交互，完全看不到实现细节。

4. **RequestQuit() 而非 Quit()**：quit 是异步请求，当前帧正常完成后再退出。不会中断正在执行的帧逻辑。

### Application::Impl

```cpp
struct Application::Impl {
    config::EngineConfig config;               // 引擎配置（窗口、渲染参数）
    platform::Platform platform;               // SDL3 平台抽象
    platform::Window window;                   // 渲染窗口
    platform::Input input;                     // 每帧输入快照
    platform::Timer timer;                     // 帧计时器（delta time）
    std::unique_ptr<rhi::RHIDevice> rhiDevice; // Vulkan 设备；仅 renderingEnabled=true 时访问
    bool shouldQuit = false;                   // quit 请求标志
    bool renderingEnabled = true;              // 是否启用渲染
};
```

`Impl` 是胶水层 —— 将 Platform、Window、Input、Timer、RHIDevice 聚合成一个运行时上下文。`game_loop::Run()` 和 `Application` 的方法通过 `Impl` 访问所有子系统。

### game_loop::Run()

```cpp
namespace duct::app::game_loop {
auto Run(Application& app) -> Result<void>;
}
```

- 位于独立命名空间和翻译单元中
- 通过 `friend` 声明访问 `Application::impl_`
- 包含完整的 while 循环逻辑
- 返回 `Ok` 表示正常退出，`Err` 表示不可恢复的运行期错误

**分离理由**：
- 可测试性：循环逻辑可独立编译和测试，不依赖 Application 的其他部分
- 关注点分离：Application 负责生命周期（创建/销毁），game_loop 负责每帧执行
- 可替换性：未来可插入不同的循环策略（编辑器循环、录制回放循环）而不修改 Application

---

## Application 生命周期

### Phase 0 实际初始化流程

以下是 `Application::Create()` 实际执行的步骤（对应 `engine/application/application.cpp` 第 44-127 行）：

```
Application::Create(desc):
  ├─ 1. 加载引擎配置
  │      config::LoadEngineConfig(desc.configPath)
  │      ├── 文件存在且格式正确 → 返回解析后的 EngineConfig
  │      ├── 文件不存在 → 返回默认 EngineConfig（窗口 1280x720, 标题 "Duct Engine", vsync=mailbox, 清屏色深蓝灰）
  │      └── 文件存在但格式错误 → 返回 Err，Create() 失败
  │
  ├─ 2. 初始化 Profiler
  │      profiler::Init()
  │      ├── DUCT_ENABLE_PROFILING 定义 → 启动 Tracy 后端
  │      ├── DUCT_ENABLE_PROFILING 未定义 → 无操作
  │      └── 失败 → 仅输出警告，继续执行（Profiler 非关键路径）
  │
  ├─ 3. 创建 Platform
  │      platform::Platform::Create({appName = config.window.title})
  │      ├── 内部调用 SDL_Init(SDL_INIT_VIDEO | SDL_INIT_EVENTS)
  │      └── 失败 → Create() 返回 Err
  │
  ├─ 4. 创建 Window
  │      plat.CreateWindow(WindowDesc{...})
  │      ├── 从 config 读取 title, width, height, resizable, highDpi
  │      ├── vsync 模式通过 ToPlatformVsync() 转换（off/on/mailbox/adaptive）
  │      └── 失败 → Create() 返回 Err
  │
  ├─ 5. 创建 RHI Device（条件：desc.enableRendering == true）
  │      rhi::CreateRHIDevice(rhiConfig, window)
  │      ├── 创建 Vulkan 实例、设备、Swapchain
  │      ├── rhiConfig.enableValidation ← config.rendering.validation
  │      ├── rhiConfig.preferredPresentMode ← ToRhiPresentMode(config.rendering.vsync)
  │      └── 失败 → Create() 返回 Err
  │
  └─ 6. 组装 Application::Impl
         Application(std::move(impl)) → 返回 Result<Application>::Ok(...)
```

### Phase 0 实际关闭流程

以下是 `Application::~Application()` 实际执行的步骤（对应 `application.cpp` 第 146-166 行）：

```
~Application():
  ├─ 0. 检查 impl_ 非空（已移动的 Application 跳过析构）
  │
  ├─ 1. RHI 设备销毁
  │      if (impl_->rhiDevice) {
  │          impl_->rhiDevice->WaitIdle();     // 等待所有 GPU 工作完成
  │          impl_->rhiDevice.reset();         // 销毁 Vulkan 设备 → 隐式释放 Swapchain 等资源
  │      }
  │
  ├─ 2. Window + Platform 销毁（通过 unique_ptr 自动调用析构函数）
  │      platform::Window::~Window()  → 销毁 SDL_Window
  │      platform::Platform::~Platform() → SDL_Quit()
  │
  └─ 3. Profiler 关闭
         profiler::Shutdown()
```

**关闭顺序原则**：
- RHI 设备先关（`WaitIdle` 确保 GPU 不再引用任何资源）
- Platform/Window 后关（它们的析构通过 `unique_ptr` 成员自动触发，C++ 析构顺序 = 声明逆序）
- Profiler 最后关（日志输出可能在析构过程中发生）

### Phase 2+ 规划：完整初始化/关闭流程

以下流程保留自原始架构文档，是未来所有模块就位后的目标状态。Phase 0 仅实现了 L0-L2a 部分。

#### 完整初始化流程 `[Phase 2+]`

```
Engine::Init(configPath):
  ├─ 1.  LogSystem::Init()
  ├─ 2.  ConfigManager::Init()
  ├─ 3.  Platform::Init(WindowDesc)
  ├─ 4.  JobSystem::Init(workerCount)
  ├─ 5.  VFS::Init()
  ├─ 6.  AssetRegistry::Init()
  ├─ 7.  Renderer::Init(window, config)
  ├─ 8.  GPUResourceBridge::Init()
  ├─ 9.  ECS::Init()
  ├─ 10. Serialization::Init()
  ├─ 11. Resources::Init(Full)
  ├─ 12. Scene::Init()
  ├─ 13. SceneRenderer::Init()
  ├─ 14. PostProcess::Init()
  ├─ 15. VFX::Init()
  ├─ 16. Physics::Init()
  ├─ 17. Animation::Init()
  ├─ 18. Camera::Init()
  ├─ 19. Save::Init()
  ├─ 20. Audio::Init()
  ├─ 21. Scripting::Init()
  ├─ 22. Editor::Init()              // duct_editor 构建变体 only
  └─ 23. LoadScene()
```

#### 完整关闭流程 `[Phase 2+]`

```
Engine::Shutdown():
  ├─ 1.  Editor::Shutdown()                     // duct_editor only
  ├─ 2.  Scripting::Shutdown()                  // Lua GC + VM shutdown
  ├─ 3.  Audio::Shutdown()
  ├─ 4.  Physics::Shutdown()
  ├─ 5.  Scene::Shutdown()
  ├─ 6.  VFX::Shutdown()
  ├─ 7.  SceneRenderer::Shutdown()
  ├─ 8.  PostProcess::Shutdown()
  ├─ 9.  Renderer::Flush()
  ├─ 10. Renderer::WaitIdle()                   // GPU idle —— 所有 in-flight 工作完成
  ├─ 11. Resources::Flush()
  ├─ 12. Resources::Shutdown()                  // 安全：GPU 不再引用资源
  ├─ 13. Serialization::Shutdown()
  ├─ 14. ECS::Shutdown()
  ├─ 15. GPUResourceBridge::Shutdown()
  ├─ 16. Renderer::Shutdown()
  ├─ 17. AssetRegistry::Shutdown()
  ├─ 18. VFS::Shutdown()
  ├─ 19. JobSystem::Shutdown()
  ├─ 20. Platform::Shutdown()
  ├─ 21. ConfigManager::Shutdown()
  └─ 22. LogSystem::Shutdown()
```

**关闭顺序原则**：依赖的上层先关，被依赖的下层后关（与初始化相反）。**关键约束**：所有 GPU 资源的释放必须在 `Renderer::WaitIdle()` 之后，确保 in-flight 命令不再引用这些对象。

> **GPUResourceBridge** sits between RHI (L2a) and Resource (L4) in the dependency stack. It must initialize after the RHI Device is ready (step 7) but before Resource tries to create GPU-side assets (step 10). It provides the upload queue, descriptor allocator, and bindless table that both the renderer and the resource system use. 关闭时必须 WaitIdle 之后再释放 —— in-flight GPU 命令可能引用 Bridge 分配的 descriptor 和 upload buffer，提前释放会导致 use-after-free。

---

## 游戏循环

### Phase 0 实际循环（逐帧详解）

当前 `game_loop::Run()` 实现位于 `engine/application/game_loop.cpp`，每帧执行以下步骤：

```
while (!impl->shouldQuit) {
    DUCT_PROFILE_SCOPE("Frame");               // Tracy 帧作用域

    // ═══════════════════════════════════════════
    // 阶段 1：事件处理
    // ═══════════════════════════════════════════
    impl->platform.PollEvents();                // SDL_PollEvent 循环 → 填充内部事件队列
    impl->input.BeginFrame();                   // 清除上一帧的按下/释放/delta 状态

    for (const platform::Event& event : impl->platform.GetEvents()) {
        impl->input.ApplyEvent(event);          // 更新键盘/鼠标快照

        // 退出条件检测
        if (event.type == EventType::Quit ||    // SDL_QUIT（窗口关闭按钮、系统关闭）
            event.type == EventType::WindowClose) {
            impl->shouldQuit = true;
        }

        if (event.type == EventType::KeyDown &&
            event.data.key.key == KeyCode::Escape) {
            impl->shouldQuit = true;            // Escape 键退出
        }

        // 窗口大小变更 → 通知 RHI 重建 Swapchain
        if (event.type == EventType::WindowFramebufferResize && impl->rhiDevice) {
            if (w > 0 && h > 0) {
                impl->rhiDevice->OnFramebufferResize(w, h);
            }
        }
    }

    if (impl->shouldQuit) break;

    // ═══════════════════════════════════════════
    // 阶段 2：帧计时
    // ═══════════════════════════════════════════
    impl->timer.Tick();                         // 计算 deltaTime，更新 smoothDeltaTime，累加 totalTime

    // ═══════════════════════════════════════════
    // 阶段 3：最小化休眠
    // ═══════════════════════════════════════════
    if (impl->window.IsMinimized()) {
        sleep(16ms);                            // 窗口最小化时不渲染，节省 CPU/GPU
        continue;
    }

    // ═══════════════════════════════════════════
    // 阶段 4：渲染（Phase 0 清屏路径）
    // ═══════════════════════════════════════════
    if (impl->rhiDevice) {
        impl->rhiDevice->BeginFrame();           // 获取下一张 Swapchain 图像
        impl->rhiDevice->ClearAndPresent(color); // 用 config.rendering.clearColor 清屏并提交
    }

    DUCT_PROFILE_FRAME();                       // Tracy FrameMark
}
```

**Phase 0 没有的内容**（将在后续 Phase 添加）：

- 无 ECS World 更新（无 System 执行、无 Component 数据流）
- 无固定物理步进（无累加器、无 Physics::Step）
- 无场景渲染（无 Frame Graph、无 Mesh/材质/光照）
- 无资源加载回调（无异步加载完成处理）
- 无 ImGui 界面
- 无编辑器/Play Mode 切换

### 帧计时详解（Timer）

`platform::Timer` 提供每帧的时间信息：

| 方法 | 返回类型 | 说明 |
|------|---------|------|
| `Tick()` | `float` | 标记帧边界，返回 deltaTime（秒） |
| `GetDeltaTime()` | `float` | 上一帧的真实时间间隔，clamped to `[0, 0.25]` 避免尖峰 |
| `GetSmoothDeltaTime()` | `float` | EMA 平滑后的 deltaTime（`alpha = 0.05`），减少抖动 |
| `GetTotalTime()` | `double` | 自第一次 `Tick()` 以来的累计时间（秒） |
| `GetFrameCount()` | `uint64_t` | 已完成的帧数 |

- `kMaxDeltaTime = 0.25f`：单帧最大 delta time 为 250ms，防止调试断点、窗口拖动等导致的巨大时间步
- `kSmoothAlpha = 0.05f`：指数移动平均系数，smoothDeltaTime 为动画/相机提供稳定的时间基准
- 第一帧的 deltaTime 从 `Reset()` 或构造时开始计算

### 输入处理流程

```
SDL3 原始事件
    │
    ▼
Platform::PollEvents()        调用 SDL_PollEvent 循环，将 SDL 事件转换为 duct::Event 存入内部队列
    │
    ▼
Input::BeginFrame()           清除上一帧的瞬态状态（pressed/released/delta）
    │
    ▼
Input::ApplyEvent(event) × N  对每个事件更新内部数组：
                              - KeyDown/KeyUp → keysDown_[index], keysPressed_[index], keysReleased_[index]
                              - MouseMotion → mouseX_, mouseY_, mouseDeltaX_, mouseDeltaY_
                              - MouseButtonDown/Up → mouseButtonsDown_[index]
    │
    ▼
Input 状态可查询               游戏逻辑通过 IsKeyDown() / WasKeyPressed() / GetMouseDelta() 读取输入
```

> **设计原则**：Input 仅通过事件驱动更新，**不使用** SDL 全局状态轮询（`SDL_GetKeyboardState` 等）。这确保输入可重放、可模拟，且不依赖 SDL 内部状态。

### 渲染流程（Phase 0 清屏路径）

```
RHIDevice::BeginFrame()
    │
    ├── 检查 Swapchain 是否需要重建（窗口大小变更、最小化恢复）
    │       └── 重建 Swapchain（vkCreateSwapchainKHR + 新的 Image Views）
    ├── vkAcquireNextImageKHR()             等待可用的 Swapchain 图像
    ├── 信号量同步保证图像可用
    │
    ▼
RHIDevice::ClearAndPresent(clearColor)
    │
    ├── vkCmdPipelineBarrier                Image: UNDEFINED → COLOR_ATTACHMENT_OPTIMAL
    ├── vkCmdClearColorImage                用 clearColor 清屏
    ├── vkCmdPipelineBarrier                Image: COLOR_ATTACHMENT_OPTIMAL → PRESENT_SRC_KHR
    ├── vkQueueSubmit                        提交命令缓冲
    ├── vkQueuePresentKHR                    提交 Swapchain 图像到展示引擎
    │
    ▼
下一帧 BeginFrame()                         继续循环
```

> Phase 0 清屏路径是**临时实现**。Phase 1 将替换为完整的 Frame Graph 执行流程（见 `01-core/03a-rendering-rhi.md`）。

### Phase 2+ 规划：标准游戏循环（双线程架构）

Phase 2+ 采用 **Main Thread + Render Thread 双线程架构**，详见 `threading-model.md` §11。以下为主线程逻辑——渲染线程独立运行，通过 PreRender sync point 同步。

```
// ═══════════════════════════════════════════════
// Main Thread（每帧执行）
// ═══════════════════════════════════════════════
while (running) {
    // ── 帧开始 ──                                [Phase 2+]
    Platform.PollEvents();
    if (ShouldQuit()) break;

    BeginFrame();                     // CVar snapshot apply, Frame Allocator reset
    float dt = Timer.Tick();

    // ── 固定物理步进 ──                          [Phase 3+]
    while (accumulator >= fixedTimestep) {
        World.Tick(fixedTimestep, Stage::PrePhysics);
        Physics.Step(fixedTimestep);    // inline 模式；dedicated 模式下为 async
        World.Tick(fixedTimestep, Stage::PostPhysics);
        accumulator -= fixedTimestep;
    }

    // ── ECS 系统更新（并行 via Job Workers） ──   [Phase 2+]
    World.Tick(dt, Stage::PreUpdate);
    World.Tick(dt, Stage::Update);
    World.Tick(dt, Stage::PostUpdate);

    // ── PreRender Sync Point ──                  [Phase 2+]
    // 刷新 ECB（所有延迟的 Entity 创建/销毁/组件变更在此生效）
    World.Tick(dt, Stage::PreRender);
    FlushECB();                        // 统一 Playback ECB → ECS 快照一致
    SignalPreRenderComplete();         // → Render Thread 读取 ECS 只读快照

    // Main Thread 不等待 Render Thread —— 继续下一帧
    // Render Thread 在独立线程执行（见 threading-model.md §11）:
    //   Read ECS snapshot → Build Frame Graph → Record cmd buffers → Submit + Present

    // ── 帧结束 ──                                [Phase 2+]
    EndFrame();                        // GPU fence check（非阻塞），Swapchain present 由 Render Thread 处理

    // ── 资源加载回调（每帧最多 32 个） ──        [Phase 2+]
    Resources.ProcessCallbacks();
}

// ═══════════════════════════════════════════════
// Render Thread（独立线程，与 Main 并行）
// ═══════════════════════════════════════════════
// 详见 threading-model.md §4 和 §11
//   - 等待 PreRender sync point
//   - 读取 ECS 一致性快照（只读）
//   - FrameGraph::Compile() → 拓扑排序、资源别名化
//   - 多线程录制 Secondary Command Buffers（via Job Workers）
//   - vkQueueSubmit → vkQueuePresentKHR
//   - Triple buffering: Main 最多领先 GPU 2 帧
```

### Timestep 详解 `[Phase 2+]`

| 概念 | 说明 |
|------|------|
| **可变更新 timestep** | 渲染帧率 = 逻辑帧率（简单，适合大多数场景） |
| **固定物理步进** | 1/60s 步长，确保物理模拟确定性 |
| **累加器模式** | 物理步进次数 = accumulator / fixedStep，处理帧率波动 |
| **渲染插值** | 物理状态插值到渲染时间，消除抖动 |

### Development Loop vs Runtime Loop

#### Development Loop（duct_editor）`[Phase 2+]`

编辑器循环运行在 `duct_editor` 独立可执行文件中，与 `duct_runtime` 是不同的可执行文件：

- 不运行游戏逻辑 System（物理、动画等）
- 额外运行编辑器 System（相机控制、选择、Gizmo）
- 渲染编辑器和 ImGui
- Play Mode 时切换到游戏循环

#### Runtime Loop（duct_runtime）

Phase 0 中 `duct_runtime` 和 `duct_editor` 的循环**完全相同**（都是清屏渲染）。区别仅在编译时通过 CMake target 控制链接哪些模块。Phase 1+ 将分化：

| 特性 | duct_runtime | duct_editor `[Phase 2+]` |
|------|-------------|--------------------------|
| 游戏循环 | 标准游戏循环 | 编辑器循环 |
| ImGui | 可选（调试 UI） | 必须（编辑器面板） |
| Editor System | 不存在 | 存在 |
| Play Mode | 不存在 | 支持 |
| 场景编辑 | 不存在 | 支持 |

---

## PIMPL 架构

Application 是本引擎中第一个采用 PIMPL 模式的类。理解这个模式对后续扩展至关重要。

### 结构

```
┌────────────────────────────┐     ┌──────────────────────────────┐
│  application.h             │     │  application_internal.h      │
│  (公有接口)                │     │  (内部实现共享)              │
│                            │     │                              │
│  class Application {       │     │  struct Application::Impl {  │
│    unique_ptr<Impl> impl_; │────→│    EngineConfig config;      │
│    Create()                │     │    Platform platform;        │
│    Run()                   │     │    Window window;            │
│    RequestQuit()           │     │    Input input;              │
│  };                        │     │    Timer timer;              │
│                            │     │    RHIDevice* rhiDevice;     │
│  namespace game_loop {     │     │    bool shouldQuit;          │
│    Run(Application&)       │     │    bool renderingEnabled;    │
│  }                         │     │  };                          │
└────────────────────────────┘     └──────────────────────────────┘
         ↑                                  ↑
         │ 包含                             │ 包含
         │                                  │
  ┌──────┴──────┐                   ┌───────┴───────┐
  │ 外部使用者   │                   │ application.cpp│
  │ (main.cpp)  │                   │ game_loop.cpp  │
  └─────────────┘                   └───────────────┘
```

### 为什么用 PIMPL

1. **编译隔离**：`application.h` 不包含 Platform、Window、RHIDevice 的头文件，外部使用方编译更快，不受内部实现变更影响。
2. **ABI 稳定**：`Impl` 的布局变更不影响 `Application` 的大小和布局（始终为一个指针大小）。
3. **生命周期清晰**：`unique_ptr<Impl>` 确保所有自系统按声明逆序自动析构。
4. **内部共享**：`application_internal.h` 仅在 `.cpp` 文件间共享，不暴露给外部。

### friend 声明与 game_loop 的关系

`game_loop::Run()` 通过 `friend` 声明获得对 `app.impl_` 的访问权：

```cpp
friend auto game_loop::Run(Application& app) -> Result<void>;
```

这允许 `game_loop.cpp` 直接操作 `Impl` 结构体的所有字段，同时保持公有接口的最小化。`Application::Run()` 仅做空指针检查后委托给 `game_loop::Run()`。

---

## 错误处理流程

### Create() 的失败传播

```
Create(desc)
  │
  ├─ config::LoadEngineConfig() 失败
  │   └─ 返回 Err(errorCode, "Failed to load engine config: ...")
  │       └─ 调用方（main.cpp）收到 Err → 输出错误 → return EXIT_FAILURE
  │
  ├─ profiler::Init() 失败
  │   └─ 仅输出 WARN → 继续执行（profiler 非关键路径）
  │
  ├─ platform::Platform::Create() 失败
  │   └─ 返回 Err(errorCode, "Failed to create platform")
  │       └─ 此前已创建的资源（config）自动析构（栈展开）
  │
  ├─ plat.CreateWindow() 失败
  │   └─ 返回 Err(errorCode, "Failed to create window")
  │       └─ Platform 自动析构 → SDL_Quit() 被调用
  │
  └─ rhi::CreateRHIDevice() 失败
      └─ 返回 Err(errorCode, "Failed to create RHI device: ...")
          └─ Window + Platform 自动析构
```

**关键设计**：每个步骤失败时，之前步骤创建的资源通过 C++ RAII 自动清理。不需要手动回滚。

### Run() 的失败处理

```cpp
auto Application::Run() -> Result<void> {
    if (!impl_) {
        return Result<void>::Err(ErrorCode::Unknown, "Application not initialized");
    }
    return game_loop::Run(*this);
}
```

- `impl_` 为空（已移动的 Application 上调用 Run）→ 立即返回 Err
- `game_loop::Run()` 当前实现永远不会返回 Err（所有错误都被降级为 WARN 并 continue）
- Phase 1+ 中，Frame Graph 执行或 System 更新可能返回不可恢复的错误

### Phase 0 降级策略

当前代码中，以下错误被降级（不会导致退出）：

| 场景 | 处理方式 |
|------|---------|
| `BeginFrame()` 失败 | WARN + `continue`（跳过本帧渲染） |
| `ClearAndPresent()` 失败 | WARN（继续循环，下帧重试） |
| `Profiler::Init()` 失败 | WARN + 继续执行 |
| 窗口最小化 | sleep 16ms + `continue`（不尝试渲染） |

---

## Platform -> RHI -> Application 接线

### 数据流向

```
config/engine.toml
    │
    ▼
LoadEngineConfig()                    // engine/core/config/engine_config.h
    │ EngineConfig { WindowConfig, RenderingConfig }
    ▼
Application::Create()
    │
    ├─ Platform::Create({appName})     // SDL_Init
    │   └─ Platform 实例（持有 SDL 状态）
    │
    ├─ Platform.CreateWindow(desc)     // SDL_CreateWindow
    │   └─ Window 实例（持有 SDL_Window*）
    │
    └─ CreateRHIDevice(config, window) // 通过 Window 获取原生表面句柄
        └─ RHIDevice 实例（持有 VkInstance, VkDevice, VkSwapchainKHR）
```

### 所有权关系

```
Application (owner)
  ├── Impl
  │   ├── config::EngineConfig       [值类型，直接持有]
  │   ├── platform::Platform          [值类型，直接持有（PIMPL internally）]
  │   ├── platform::Window            [值类型，直接持有]
  │   ├── platform::Input             [值类型，直接持有]
  │   ├── platform::Timer             [值类型，直接持有]
  │   └── rhi::RHIDevice*             [unique_ptr，独占所有权]
```

### Inter-layer Reference Passing

- `Window` 以 const 引用传递给 `CreateRHIDevice()` —— RHI 需要原生窗口句柄来创建 Vulkan Surface
- `Window` 不拥有 RHI 的任何部分，RHI 不拥有 Window —— 所有权始终在 Application
- `game_loop::Run()` 通过 `Application&` 访问所有子系统，无所有权转移

---

## Headless 模式 `[Phase 2+ 规划]`

> **注意**：Headless 模式在当前 Phase 0 代码中**尚未实现**。`ApplicationDesc::enableRendering = false` 是预留的参数，仅跳过 RHI 设备创建，但不包含下方的完整 headless 初始化路径。以下内容为架构规划。

### headless-norender 初始化流程 (专用服务器/CLI工具) `[Phase 2+]`

```
Engine::InitHeadless(configPath):
  ├─ 1.  LogSystem::Init()
  ├─ 2.  ConfigManager::Init()
  ├─ 3.  Platform::InitHeadless()       // 无 SDL window, 无 Vulkan surface
  ├─ 4.  JobSystem::Init()
  ├─ 5.  VFS::Init()
  ├─ 6.  AssetRegistry::Init()
  ├─ 7.  ECS::Init()
  ├─ 8.  Serialization::Init()
  ├─ 9.  Resources::Init(CpuOnly)        // CPU-only：无 GPU 资源创建
  ├─ 10. Scene::Init()
  ├─ 11. Physics::Init()                // 服务器端物理模拟
  ├─ 12. Scripting::Init()
  └─ 13. Networking::Init()             // 专用服务器
```

### headless-render 初始化流程 (CI 测试/离线渲染) `[Phase 2+]`

```
Engine::InitHeadlessRender(configPath):
  ├─ 1.  LogSystem::Init()
  ├─ 2.  ConfigManager::Init()
  ├─ 3.  Platform::InitHeadless()       // 无窗口
  ├─ 4.  JobSystem::Init()
  ├─ 5.  VFS::Init()
  ├─ 6.  AssetRegistry::Init()
  ├─ 7.  Renderer::Init(headless, config) // Vulkan via real GPU, 无 Swapchain
  ├─ 8.  GPUResourceBridge::Init()
  ├─ 9.  ECS::Init()
  ├─ 10. Serialization::Init()
  ├─ 11. Resources::Init(Full)
  ├─ 12. Scene::Init()
  ├─ 13. SceneRenderer::Init()          // 渲染到离屏 Framebuffer
  ├─ 14. PostProcess::Init()
  ├─ 15. VFX::Init()
  ├─ 16. Camera::Init()
  └─ 17. Testing::InitGoldenImage()     // 截图对比
```

### Headless 关闭流程 `[Phase 2+]`

与标准关闭流程同理，上层先关、下层后关。headless-render 需要 WaitIdle 后再释放 GPU 资源。

---

## 模块系统（Module System）`[Phase 2+ 规划]`

> **重要**：模块系统在当前 Phase 0 代码中**完全不存在**。`Application::Create()` 中硬编码了 6 步初始化序列，没有模块注册、拓扑排序、循环依赖检测等功能。以下为架构规划，是 Phase 2+ 的扩展方向。

### 模块接口 `[Phase 2+]`

```
Module:
  name: string
  dependencies: string[]           // 依赖的模块名（由 module-registry.md 定义）
  Init() → Result<void>           // 返回 Result<T>，遵循 error-policy.md
  Shutdown()
  Reload() → Result<void>         // 可选：Hot Reload 支持
```

### 模块注册 `[Phase 2+]`

引擎模块由 CMake `target_link_libraries` 树定义，运行时初始化顺序由 Application 的 `Engine::Init()` 控制——不对模块关系做二次建模。以下为概念性映射：

```
Engine.RegisterModule("Core",              [],                            InitCore,            ShutdownCore)
Engine.RegisterModule("Platform",          ["Core"],                      InitPlatform,        ShutdownPlatform)
Engine.RegisterModule("RHI",               ["Core"],                      InitRHI,             ShutdownRHI)
Engine.RegisterModule("GPUResourceBridge", ["RHI", "Core"],              InitGPUBridge,       ShutdownGPUBridge)
Engine.RegisterModule("ECS",               ["Core"],                      InitECS,             ShutdownECS)
Engine.RegisterModule("Serialization",     ["Core"],                      InitSerialization,   ShutdownSerialization)
Engine.RegisterModule("Resources",         ["Core", "ECS", "Serialization", "GPUResourceBridge"], ...)
Engine.RegisterModule("SceneRenderer",     ["RHI", "GPUResourceBridge", "ECS", "Resources", "Scene"], ...)
Engine.RegisterModule("Scene",             ["Core", "ECS"],              InitScene,           ShutdownScene)
Engine.RegisterModule("PostProcess",       ["RHI"],                       InitPostProcess,     ShutdownPostProcess)
Engine.RegisterModule("VFX",              ["RHI", "GPUResourceBridge", "ECS", "Resources", "Scene"], ...)
Engine.RegisterModule("Physics",          ["ECS", "Scene"],              InitPhysics,         ShutdownPhysics)
Engine.RegisterModule("Animation",        ["ECS", "RHI", "Resources"],   InitAnimation,       ShutdownAnimation)
Engine.RegisterModule("Audio",            ["ECS", "Resources"],          InitAudio,           ShutdownAudio)
Engine.RegisterModule("Scripting",        ["ECS", "Core"],               InitScripting,       ShutdownScripting)
Engine.RegisterModule("Editor",           ["SceneRenderer", "ECS", "Resources", "Scripting"], ...)
```

### 依赖解析 `[Phase 2+]`

- 拓扑排序确定初始化顺序
- 循环依赖检测（报错禁止）
- 缺少依赖模块 → 报错

### 构建变体

引擎支持三种构建变体，通过 CMake 选项控制：

| 构建变体 | 定义 | 窗口 | 渲染 | 用途 |
|----------|------|------|------|------|
| `duct_editor` | `DUCT_EDITOR` | 有 | 有 | 编辑器交互 |
| `duct_runtime` | `DUCT_RUNTIME` | 有 | 有 | 游戏运行 |
| `duct_headless` | `DUCT_HEADLESS` | 无 | 可选 | 服务器 / CLI工具 / CI测试 |

`duct_headless` 有两个子模式，通过启动参数或编译宏控制：

**headless-norender（默认）** `[Phase 2+]`：无渲染后端。用于专用服务器、CLI资产烘焙。

**headless-render** `[Phase 2+]`：有渲染但没有窗口。用于 CI 黄金图像测试、离线渲染。

**Phase 0 实际情况**：三个构建变体的 CMake target 存在（`duct_editor`, `duct_runtime`, `duct_headless` 或等效目标），但它们的 main.cpp 和循环逻辑完全相同。差异仅在链接的库不同。

**实现方式**：
- 三个变体是**独立的可执行文件**（`editor-app/main.cpp`、`runtime-app/main.cpp`、`server-app/main.cpp`）
- 共享同一个 `duct_engine` 静态库
- 通过 CMake target 控制链接哪些模块
- 编辑器相关代码通过 `DUCT_EDITOR` 宏条件编译，Runtime 构建中完全剔除

```
if constexpr (DUCT_EDITOR) {
    Engine.RegisterModule("Editor", ...);
}
```

## 插件系统 `[Phase 2+ 规划]`

- 动态加载 .dll/.so 插件
- 插件可注册新 Module、新 ECS System、新资源类型
- 版本兼容性检查（引擎版本号 vs 插件声明的目标版本）

---

## 设计决策

| 决策 | 理由 |
|------|------|
| **PIMPL + move-only** | 编译隔离，ABI 稳定；独占资源不可拷贝；外部仅依赖公有头文件 |
| **静态工厂 Create()** | 构造函数可能失败 → 返回 `Result<Application>`；符合项目无异常策略 |
| **game_loop 独立命名空间/翻译单元** | 可测试性：循环逻辑可独立编译测试；关注点分离：生命周期 vs 每帧执行；可替换性：未来可插入不同循环策略 |
| **RequestQuit() 异步退出** | 当前帧正常完成后再退出，不中断执行中的帧逻辑 |
| **事件驱动输入（非状态轮询）** | 不依赖 SDL 全局状态；输入可重放、可模拟；保证 Input 快照与事件流一致 |
| **最小化时 Sleep 16ms** | 避免窗口最小化时空转渲染（BeginFrame 会超时等待不可见的 Swapchain 图像） |
| **所有初始化失败必须返回 Err** | 不允许静默降级或回退到"半初始化"状态；调用方必须明确处理失败 |
| **Profiler 失败仅 WARN** | 非关键路径；无 profiler 引擎仍可正常运行 |
| **固定物理步进 + 可变逻辑帧率** `[Phase 2+]` | 物理确定性（1/60s 步长），逻辑帧率匹配渲染帧率（流畅） |
| **Module 系统 + 拓扑排序初始化** `[Phase 2+]` | 声明式依赖管理；自动检测循环依赖；支持条件编译裁剪 |
| **关闭顺序 = 初始化逆序** `[Phase 2+]` | 上层先关、下层后关，确保依赖资源的正确释放顺序 |
| **编辑器作为可选 Module** `[Phase 2+]` | 通过 `DUCT_EDITOR` 条件编译；纯 Runtime 构建零编辑器开销 |
| **插件系统预留但 Phase 0 不实现** `[Phase 2+]` | 架构上预留接口，避免后期大规模重构 |
| **EventBus + ActionMap 输入架构** `[Phase 2+]` | 解耦输入源和消费者；多输入上下文堆栈支持 UI/Gameplay 模式切换 |
| **分离的可执行文件架构** | `duct_editor` 和 `duct_runtime` 共享 `duct_engine` 静态库；编辑器为独立进程，不增加 Runtime 体积 |

---

## 被依赖

- 无（最顶层）

## CMake 目标

```
duct_application (STATIC)
  ├── PUBLIC: duct_core
  └── PRIVATE: duct_platform, duct_rhi
```

链接 `duct_application` 自动获得 `duct_core` 的头文件路径（PUBLIC），但 Platform 和 RHI 依赖为 PRIVATE（外部不直接访问）。

## 当前限制与 Phase 计划

| 限制 | Phase 0 状态 | 解决 Phase |
|------|-------------|-----------|
| 无 ECS 系统 | 仅有 Platform + RHI | Phase 1 (ECS + Scene) |
| 无物理模拟 | 仅清屏 | Phase 2 (Physics) |
| 无资源管理 | 仅清屏颜色来自 config | Phase 1 (VFS + Resource) |
| 无脚本系统 | 无 Lua 集成 | Phase 3+ |
| 无编辑器 UI | Editor 可执行文件同 Runtime 逻辑 | Phase 3+ |
| 无 headless 完整路径 | `enableRendering=false` 存在但未实现完整 headless init | Phase 2+ |
| 无模块注册系统 | 硬编码 6 步 init | Phase 2+ |
| BeginFrame/ClearAndPresent 临时路径 | 直接操作 Swapchain | Phase 1 (Frame Graph) |
| 无多线程 | 单线程循环 | Phase 2 (JobSystem) |
