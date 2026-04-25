# L12: Application Layer

## 职责

定义引擎的顶层生命周期：启动/关闭流程、游戏循环编排、模块系统注册与依赖管理。这是所有下层模块的粘合层。

## 依赖

- 所有 L0–L10 模块

---

## 游戏循环（Game Loop）

### 标准循环

```
while (running) {
    // ── 帧开始 ──
    Platform.PollEvents();        // L0: SDL 事件 → 引擎事件
    if (ShouldQuit()) break;
    
    BeginFrame();                 // Frame Allocator reset, Profiler start
    
    // ── 更新阶段 ──
    float dt = Timer.Tick();      // L0: 计算 delta time
    
    // 固定物理步进
    while (accumulator >= fixedTimestep) {
        World.Tick(fixedTimestep, Stage::PrePhysics);
        Physics.Step(fixedTimestep);    // L7: Jolt 步进
        World.Tick(fixedTimestep, Stage::PostPhysics);
        accumulator -= fixedTimestep;
    }
    
    // 可变更新
    World.Tick(dt, Stage::PreUpdate);   // L3: 输入处理
    World.Tick(dt, Stage::Update);      // L3: 游戏逻辑、动画、脚本
    
    // ── 渲染前准备 ──
    World.Tick(dt, Stage::PostUpdate);   // L5: Transform 传播、LOD
    World.Tick(dt, Stage::PreRender);    // L5: 剔除
    
    // ── 渲染阶段 ──
    Renderer.Render(cameraView);        // L2: Frame Graph 执行
    
    // ── 帧结束 ──
    EndFrame();                 // GPU 帧结束清理, Profiler end
    
    // ── 资源加载回调 ──
    Resources.ProcessCallbacks();       // L4: 异步加载完成回调
}
```

### Timestep 详解

| 概念 | 说明 |
|------|------|
| **可变更新 timestep** | 渲染帧率 = 逻辑帧率（简单，适合大多数场景） |
| **固定物理步进** | 1/60s 步长，确保物理模拟确定性 |
| **累加器模式** | 物理步进次数 = accumulator / fixedStep，处理帧率波动 |
| **渲染插值** | 物理状态插值到渲染时间，消除抖动 |

### 编辑器模式循环

编辑器循环运行在 `duct_editor` 独立可执行文件中，与 `duct_runtime` 是不同的可执行文件：

- 不运行游戏逻辑 System（物理、动画等）
- 额外运行编辑器 System（相机控制、选择、Gizmo）
- 渲染编辑器和 ImGui
- Play Mode 时切换到游戏循环

---

## 引擎生命周期

### 初始化流程

```
Engine::Init(configPath):
  ├─ 1.  LogSystem::Init()                   // L1: No dependencies
  ├─ 2.  ConfigManager::Init()               // L1: Depends on Log
  ├─ 3.  Platform::Init(WindowDesc)          // L0: Depends on Log, Config
  ├─ 4.  JobSystem::Init(workerCount)        // L1: Depends on Log
  ├─ 5.  VFS::Init()                         // L1: Depends on Log, Platform (paths)
  ├─ 6.  AssetRegistry::Init()               // L4: Depends on VFS (asset catalog path)
  ├─ 7.  Renderer::Init(window, config)      // L2a: Depends on Platform (surface), JobSystem, VFS (shader files)
  ├─ 8.  GPUResourceBridge::Init()           // L2b: Depends on Renderer (RHI Device), JobSystem (async upload)
  ├─ 9.  ECS::Init()                         // L3: Depends on Core Foundation (TypeRegistry), JobSystem
  ├─ 10. Serialization::Init()               // L3: Depends on Core Foundation (TypeRegistry), VFS
  ├─ 11. Resources::Init(Full)               // L4: Depends on AssetRegistry, Renderer, GPUResourceBridge, ECS, Serialization
  ├─ 12. Scene::Init()                       // L5: Depends on Core Foundation, ECS
  ├─ 13. SceneRenderer::Init()               // L4: Depends on RHI, GPU Bridge, ECS, Serialization, Resource, Scene
  ├─ 14. PostProcess::Init()                 // L4: Depends on RHI
  ├─ 15. VFX::Init()                         // L5: Depends on RHI, GPU Bridge, ECS, Resource, Scene
  ├─ 16. Physics::Init()                     // L6: Depends on Core (JobSystem), ECS, Scene
  ├─ 17. Animation::Init()                   // L6: Depends on ECS, RHI, Resource
  ├─ 18. Camera::Init()                      // L6: Depends on ECS, Scene, RHI
  ├─ 19. Save::Init()                        // L6: Depends on ECS, Serialization, Resource
  ├─ 20. Audio::Init()                       // L7: Depends on ECS, Resource
  ├─ 21. Scripting::Init()                   // L8: Depends on ECS
  ├─ 22. Editor::Init()                      // L11: (duct_editor only) Depends on SceneRenderer, ECS, Resources, Scripting
  └─ 23. LoadScene()                         // Depends on Physics, Audio, Scripting, Editor
```

### 关闭流程

```
Engine::Shutdown():
  ├─ 1. Editor::Shutdown()                    // (DUCT_EDITOR only)
  ├─ 2. Scripting::Shutdown()                 // Lua GC + VM shutdown
  ├─ 3. Audio::Shutdown()
  ├─ 4. Physics::Shutdown()
  ├─ 5. Scene::Shutdown()                     // Stop spatial/LOD/culling systems
  ├─ 6. VFX::Shutdown()                       // Stop particle emitters, GPU sim
  ├─ 7. SceneRenderer::Shutdown()             // Stop accepting new draw submissions
  ├─ 8. PostProcess::Shutdown()               // Stop post-processing pipeline
  ├─ 9. Renderer::Flush()                     // Flush all pending command buffers
  ├─ 10. Renderer::WaitIdle()                 // ✅ GPU idle — all in-flight work complete
  ├─ 11. Resources::Flush()                   // Wait for all async loads to complete
  ├─ 12. Resources::Shutdown()                // Now safe: GPU no longer references assets
  ├─ 13. Serialization::Shutdown()
  ├─ 14. ECS::Shutdown()
  ├─ 15. GPUResourceBridge::Shutdown()        // Now safe: descriptors/upload buffers no longer in use
  ├─ 16. Renderer::Shutdown()                 // Vulkan resource release (pipelines, etc.)
  ├─ 17. AssetRegistry::Shutdown()
  ├─ 18. VFS::Shutdown()
  ├─ 19. JobSystem::Shutdown()
  ├─ 20. Platform::Shutdown()
  ├─ 21. ConfigManager::Shutdown()
  └─ 22. LogSystem::Shutdown()
```

**关闭顺序原则**：依赖的上层先关，被依赖的下层后关（与初始化相反）。**关键约束**：所有 GPU 资源（纹理、Buffer、Descriptor）的释放必须在 `Renderer::WaitIdle()` 之后，确保 in-flight 命令不再引用这些对象。

> **GPUResourceBridge** sits between RHI (L2) and Resource (L4) in the dependency stack. It must initialize after the RHI Device is ready (step 7) but before Resource tries to create GPU-side assets (step 10). It provides the upload queue, descriptor allocator, and bindless table that both the renderer and the resource system use. **关闭时必须 WaitIdle 之后再释放** — in-flight GPU 命令可能引用 Bridge 分配的 descriptor 和 upload buffer，提前释放会导致 use-after-free。

---

## Headless 模式初始化

### headless-norender 初始化流程 (专用服务器/CLI工具)

```
Engine::InitHeadless(configPath):  // DUCT_HEADLESS, no --headless-render
  ├─ 1.  LogSystem::Init()
  ├─ 2.  ConfigManager::Init()
  ├─ 3.  Platform::InitHeadless()       // No SDL window, no Vulkan surface
  ├─ 4.  JobSystem::Init()
  ├─ 5.  VFS::Init()
  ├─ 6.  AssetRegistry::Init()          // Asset catalog still needed (no GPU, but asset paths/GUIDs)
  ├─ 7.  ECS::Init()
  ├─ 8.  Serialization::Init()
  ├─ 9.  Resources::Init(CpuOnly)       // CPU-only mode: loads to CPU memory, no GPU resource creation
  │                                       // GPU-side operations (texture upload, buffer creation) are no-op
  ├─ 10. Scene::Init()                   // Must init before Physics (Physics depends on Scene via ECS spatial queries)
  ├─ 11. Physics::Init()               // Physics runs headless (server-side simulation)
  ├─ 12. Scripting::Init()
  └─ 13. Networking::Init()             // For dedicated server
```

> **Resources::Init(CpuOnly)**：headless-norender 模式下，Resource 系统仅执行 CPU 端操作（GUID 解析、Bundle 解压、CPU 数据反序列化）。所有 GPU 资源创建（Texture/Buffer 上传、Descriptor 分配）均为 no-op。`Resources::Init(Full)` 是完整模式，需要 GPU Bridge > Renderer 已初始化。

### headless-render 初始化流程 (CI 测试/离线渲染)

```
Engine::InitHeadlessRender(configPath):  // DUCT_HEADLESS + --headless-render / DUCT_HEADLESS_RENDER
  ├─ 1.  LogSystem::Init()
  ├─ 2.  ConfigManager::Init()
  ├─ 3.  Platform::InitHeadless()       // No SDL window, no Vulkan surface
  ├─ 4.  JobSystem::Init()
  ├─ 5.  VFS::Init()
  ├─ 6.  AssetRegistry::Init()
  ├─ 7.  Renderer::Init(headless, config)  // Vulkan via real GPU, no Swapchain
  ├─ 8.  GPUResourceBridge::Init()
  ├─ 9.  ECS::Init()
  ├─ 10. Serialization::Init()
  ├─ 11. Resources::Init(Full)           // Full mode: GPU-side texture/buffer creation via GPU Bridge
  ├─ 12. Scene::Init()                   // Must init before SceneRenderer (SceneRenderer depends on Scene)
  ├─ 13. SceneRenderer::Init()           // Render to offscreen framebuffer
  ├─ 14. PostProcess::Init()             // Golden images include post-processing
  ├─ 15. VFX::Init()                     // Particle rendering needed for golden image scenes with VFX
  ├─ 16. Camera::Init()                  // Required for view/projection
  └─ 17. Testing::InitGoldenImage()      // Setup for screenshot comparison
```

### headless-norender 关闭流程

```
Engine::ShutdownHeadless():
  ├─ 1.  Networking::Shutdown()
  ├─ 2.  Scripting::Shutdown()
  ├─ 3.  Physics::Shutdown()
  ├─ 4.  Scene::Shutdown()
  ├─ 5.  Resources::Flush()
  ├─ 6.  Resources::Shutdown()
  ├─ 7.  Serialization::Shutdown()
  ├─ 8.  ECS::Shutdown()
  ├─ 9.  VFS::Shutdown()
  ├─ 10. JobSystem::Shutdown()
  ├─ 11. Platform::Shutdown()
  ├─ 12. ConfigManager::Shutdown()
  └─ 13. LogSystem::Shutdown()
```

### headless-render 关闭流程

```
Engine::ShutdownHeadlessRender():
  ├─ 1.  Testing::ShutdownGoldenImage()
  ├─ 2.  Camera::Shutdown()
  ├─ 3.  Scene::Shutdown()
  ├─ 4.  VFX::Shutdown()
  ├─ 5.  SceneRenderer::Shutdown()        // Stop draw submissions
  ├─ 6.  PostProcess::Shutdown()
  ├─ 7.  Renderer::Flush()                // Flush pending command buffers
  ├─ 8.  Renderer::WaitIdle()             // ✅ GPU idle
  ├─ 9.  Resources::Flush()
  ├─ 10. Resources::Shutdown()            // Now safe: free GPU assets
  ├─ 11. Serialization::Shutdown()
  ├─ 12. ECS::Shutdown()
  ├─ 13. GPUResourceBridge::Shutdown()    // Now safe: free descriptors/upload queue
  ├─ 14. Renderer::Shutdown()             // Vulkan resource release
  ├─ 15. AssetRegistry::Shutdown()
  ├─ 16. VFS::Shutdown()
  ├─ 17. JobSystem::Shutdown()
  ├─ 18. Platform::Shutdown()
  ├─ 19. ConfigManager::Shutdown()
  └─ 20. LogSystem::Shutdown()
```

---

## 模块系统（Module System）

> **模块依赖的权威定义在 `module-registry.md`。** 以下为概念性说明，实现时必须与 module-registry.md 的 CMake 目标和依赖矩阵对齐。

### 模块接口

```
Module:
  name: string
  dependencies: string[]           // 依赖的模块名（由 module-registry.md 定义）
  Init() → Result<void>            // 返回 Result<T>，遵循 error-policy.md
  Shutdown()
  Reload() → Result<void>          // 可选：Hot Reload 支持
```

### 模块注册

引擎模块由 `module-registry.md` 的 CMake `target_link_libraries` 树定义，运行时初始化顺序由 Application 模块的 `Engine::Init()` 控制——不对模块关系做二次建模。以下为概念性映射（同步自 `module-registry.md` §4）：

```
Engine.RegisterModule("Core",              [],                              InitCore,             ShutdownCore)
Engine.RegisterModule("Platform",          ["Core"],                        InitPlatform,         ShutdownPlatform)
Engine.RegisterModule("RHI",               ["Core"],                        InitRHI,              ShutdownRHI)
Engine.RegisterModule("GPUResourceBridge", ["RHI", "Core"],                 InitGPUBridge,        ShutdownGPUBridge)
Engine.RegisterModule("ECS",               ["Core"],                        InitECS,              ShutdownECS)
Engine.RegisterModule("Serialization",     ["Core"],                        InitSerialization,    ShutdownSerialization)
Engine.RegisterModule("Resources",         ["Core", "ECS", "Serialization", "GPUResourceBridge"], InitResources,      ShutdownResources)
Engine.RegisterModule("SceneRenderer",     ["RHI", "GPUResourceBridge", "ECS", "Resources", "Scene"], InitSceneRenderer,   ShutdownSceneRenderer)
Engine.RegisterModule("Scene",             ["Core", "ECS"],                  InitScene,            ShutdownScene)
Engine.RegisterModule("PostProcess",       ["RHI"],                         InitPostProcess,      ShutdownPostProcess)
Engine.RegisterModule("VFX",              ["RHI", "GPUResourceBridge", "ECS", "Resources", "Scene"], InitVFX, ShutdownVFX)
Engine.RegisterModule("Physics",          ["ECS", "Scene"],                  InitPhysics,          ShutdownPhysics)
Engine.RegisterModule("Animation",        ["ECS", "RHI", "Resources"],        InitAnimation,        ShutdownAnimation)
Engine.RegisterModule("Audio",            ["ECS", "Resources"],               InitAudio,            ShutdownAudio)
Engine.RegisterModule("Scripting",        ["ECS", "Core"],                   InitScripting,        ShutdownScripting)
Engine.RegisterModule("Editor",           ["SceneRenderer", "ECS", "Resources", "Scripting"], InitEditor, ShutdownEditor)
```

### 依赖解析

- 拓扑排序确定初始化顺序
- 循环依赖检测（报错禁止）
- 缺少依赖模块 → 报错

### 构建变体

引擎支持三种构建变体，通过 CMake 选项控制：

| 构建变体 | 定义 | 窗口 | 渲染 | 用途 |
|----------|------|------|------|------|
| `duct_editor` | `DUCT_EDITOR` | ✅ 有 | ✅ 有 | 编辑器交互 |
| `duct_runtime` | `DUCT_RUNTIME` | ✅ 有 | ✅ 有 | 游戏运行 |
| `duct_headless` | `DUCT_HEADLESS` | ❌ 无 | 可选 | 服务器 / CLI工具 / CI测试 |

`duct_headless` 有两个子模式，通过启动参数或编译宏控制：

**headless-norender（默认）**：无渲染后端。用于专用服务器、CLI资产烘焙。
- 不初始化 RHI、GPU Resource Bridge、Scene Renderer
- 不创建 Swapchain
- 仅初始化：Platform（Headless模式）、Core Foundation、VFS、ECS、Resource、Physics、Scripting、Networking

**headless-render**：有渲染但没有窗口。用于 CI 黄金图像测试、离线渲染、自动化截图。
- 初始化 RHI（Vulkan via SwiftShader 或真实 GPU）、GPU Resource Bridge、Scene Renderer
- 渲染到离屏 Framebuffer（不创建 Swapchain）
- 支持 `TakeScreenshot()` API 用于黄金图像对比
- 通过命令行标志 `--headless-render` 或编译宏 `DUCT_HEADLESS_RENDER` 启用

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

---

## 插件系统（后续扩展）

- 动态加载 .dll/.so 插件
- 插件可注册新 Module、新 ECS System、新资源类型
- 版本兼容性检查（引擎版本号 vs 插件声明的目标版本）

---

## 设计决策

| 决策 | 理由 |
|------|------|
| 固定物理步进 + 可变逻辑帧率 | 物理确定性（1/60s 步长），逻辑帧率匹配渲染帧率（流畅） |
| Module 系统 + 拓扑排序初始化 | 声明式依赖管理；自动检测循环依赖；支持条件编译裁剪 |
| 关闭顺序 = 初始化逆序 | 上层先关、下层后关，确保依赖资源的正确释放顺序 |
| 编辑器作为可选 Module | 通过 `DUCT_EDITOR` 条件编译；纯 Runtime 构建零编辑器开销 |
| 插件系统预留但 Phase 0 不实现 | 架构上预留接口，避免后期大规模重构 |
| EventBus + ActionMap 输入架构 | 解耦输入源和消费者；多输入上下文堆栈支持 UI/Gameplay 模式切换 |
| 分离的可执行文件架构 | `duct_editor`（开发用）和 `duct_runtime`（发布用）共享 `duct_engine` 静态库；编辑器为独立进程，不增加 Runtime 体积 |

---

## 被依赖

- 无（最顶层）
