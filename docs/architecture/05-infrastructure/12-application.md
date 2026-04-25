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
  ├─ 1. LogSystem::Init()                   // L1: No dependencies
  ├─ 2. ConfigManager::Init()               // L1: Depends on Log
  ├─ 3. Platform::Init(WindowDesc)          // L0: Depends on Log, Config
  ├─ 4. JobSystem::Init(workerCount)        // L1: Depends on Log
  ├─ 5. VFS::Init()                         // L1: Depends on Log, Platform (paths)
  ├─ 6. AssetRegistry::Init()               // L4: Depends on VFS (asset catalog path)
  ├─ 7. Renderer::Init(window, config)      // L2: Depends on Platform (window surface), JobSystem, VFS (shader files)
  ├─ 8. GPUResourceBridge::Init()           // L2b: Depends on Renderer (RHI Device), JobSystem (async upload)
  ├─ 9. ECS::Init()                         // L3: Depends on Core Foundation (TypeRegistry), JobSystem
  ├─ 10. Resources::Init()                  // L4: Depends on AssetRegistry, Renderer (RHI Device), GPUResourceBridge (upload), ECS (component types)
  ├─ 11. Physics::Init()                    // L7: Depends on JobSystem
  ├─ 12. Audio::Init()                      // L9: Depends on Platform
  ├─ 13. Scripting::Init()                  // L10: Depends on ECS
  ├─ 14. Editor::Init()                     // L11: (duct_editor only) Depends on Renderer (viewport), ECS (editor world), Resources
  └─ 15. LoadScene()                        // Depends on Physics, Audio, Scripting, Editor
```

### 关闭流程

```
Engine::Shutdown():
  ├─ 1. Editor::Shutdown()                    // (DUCT_EDITOR only)
  ├─ 2. Scripting::Shutdown()                 // Lua GC + VM shutdown
  ├─ 3. Audio::Shutdown()
  ├─ 4. Physics::Shutdown()
  ├─ 5. Resources::Flush()                    // Wait for all async loads to complete
  ├─ 6. Resources::Shutdown()                 // Release GPU assets (depends on bridge being alive for final uploads)
  ├─ 7. ECS::Shutdown()
  ├─ 8. GPUResourceBridge::Shutdown()          // Stop upload queue, free descriptors (no longer needed after Resources/ECS)
  ├─ 9. Renderer::WaitIdle()                   // GPU complete all work
  ├─ 10. Renderer::Shutdown()                  // Vulkan resource release
  ├─ 11. AssetRegistry::Shutdown()
  ├─ 12. VFS::Shutdown()
  ├─ 13. JobSystem::Shutdown()
  ├─ 14. Platform::Shutdown()
  ├─ 15. ConfigManager::Shutdown()
  └─ 16. LogSystem::Shutdown()
```

**关闭顺序原则**：依赖的上层先关，被依赖的下层后关（与初始化相反）。

> **GPUResourceBridge** sits between RHI (L2) and Resource (L4) in the dependency stack. It must initialize after the RHI Device is ready (step 7) but before Resource tries to create GPU-side assets (step 10). It provides the upload queue, descriptor allocator, and bindless table that both the renderer and the resource system use.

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
  ├─ 6.  ECS::Init()
  ├─ 7.  Serialization::Init()
  ├─ 8.  Resources::Init()              // Asset loading still works (CPU-side only, no GPU resources)
  ├─ 9.  Physics::Init()               // Physics runs headless (server-side simulation)
  ├─ 10. Scripting::Init()
  ├─ 11. Networking::Init()             // For dedicated server
  └─ 12. Scene::Init()
```

### headless-render 初始化流程 (CI 测试/离线渲染)

```
Engine::InitHeadlessRender(configPath):  // DUCT_HEADLESS + --headless-render / DUCT_HEADLESS_RENDER
  ├─ 1.  LogSystem::Init()
  ├─ 2.  ConfigManager::Init()
  ├─ 3.  Platform::InitHeadless()       // No SDL window, no Vulkan surface
  ├─ 4.  JobSystem::Init()
  ├─ 5.  VFS::Init()
  ├─ 6.  AssetRegistry::Init()
  ├─ 7.  Renderer::Init(headless, config)  // Vulkan via SwiftShader or real GPU, no Swapchain
  ├─ 8.  GPUResourceBridge::Init()
  ├─ 9.  ECS::Init()
  ├─ 10. Serialization::Init()
  ├─ 11. Resources::Init()              // Can now create GPU resources via GPU Bridge
  ├─ 12. SceneRenderer::Init()          // Render to offscreen framebuffer
  ├─ 13. Scene::Init()
  └─ 14. Testing::InitGoldenImage()     // Setup for screenshot comparison
```

### headless-norender 关闭流程

```
Engine::ShutdownHeadless():
  ├─ 1.  Scene::Shutdown()
  ├─ 2.  Networking::Shutdown()
  ├─ 3.  Scripting::Shutdown()
  ├─ 4.  Physics::Shutdown()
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
  ├─ 2.  Scene::Shutdown()
  ├─ 3.  SceneRenderer::Shutdown()
  ├─ 4.  Resources::Flush()
  ├─ 5.  Resources::Shutdown()
  ├─ 6.  Serialization::Shutdown()
  ├─ 7.  ECS::Shutdown()
  ├─ 8.  GPUResourceBridge::Shutdown()
  ├─ 9.  Renderer::WaitIdle()
  ├─ 10. Renderer::Shutdown()
  ├─ 11. AssetRegistry::Shutdown()
  ├─ 12. VFS::Shutdown()
  ├─ 13. JobSystem::Shutdown()
  ├─ 14. Platform::Shutdown()
  ├─ 15. ConfigManager::Shutdown()
  └─ 16. LogSystem::Shutdown()
```

---

## 模块系统（Module System）

**目标**：各子系统作为模块注册，声明依赖关系，统一生命周期管理，支持条件编译（编辑器模块可裁剪）。

### 模块接口

```
Module:
  name: string
  dependencies: string[]           // 依赖的模块名
  Init() → bool
  Shutdown()
  Reload() → bool                  // 可选：Hot Reload 支持
```

### 模块注册

```
Engine.RegisterModule("Core",        [],            InitCore,        ShutdownCore)
Engine.RegisterModule("Platform",    ["Core"],      InitPlatform,    ShutdownPlatform)
Engine.RegisterModule("Rendering",        ["Platform"],             InitRendering,        ShutdownRendering)
Engine.RegisterModule("GPUResourceBridge", ["Rendering", "Core"],    InitGPUResBridge,     ShutdownGPUResBridge)
Engine.RegisterModule("ECS",              ["Core"],                  InitECS,              ShutdownECS)
Engine.RegisterModule("Resources",        ["ECS", "Core", "Rendering", "GPUResourceBridge"], InitResources,      ShutdownResources)
Engine.RegisterModule("Physics",     ["ECS"],       InitPhysics,     ShutdownPhysics)
Engine.RegisterModule("Animation",   ["ECS"],       InitAnimation,   ShutdownAnimation)
Engine.RegisterModule("Audio",       ["ECS"],       InitAudio,       ShutdownAudio)
Engine.RegisterModule("Scripting",   ["ECS"],       InitScripting,   ShutdownScripting)
Engine.RegisterModule("Editor",      ["Rendering", "ECS", "Resources"], InitEditor, ShutdownEditor)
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
