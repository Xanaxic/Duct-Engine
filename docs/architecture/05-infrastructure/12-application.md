# L11: Application Layer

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

与标准循环的区别：

- 不运行游戏逻辑 System（物理、动画等）
- 额外运行编辑器 System（相机控制、选择、Gizmo）
- 渲染编辑器和 ImGui
- Play Mode 时切换到游戏循环

---

## 引擎生命周期

### 初始化流程

```
Engine::Init(configPath):
  ├─ 1. Log::Init()                         // L1: 日志系统
  ├─ 2. Config::Load(configPath)            // L1: 配置加载
  ├─ 3. Platform::Init(WindowDesc)           // L0: 创建窗口
  ├─ 4. JobSystem::Init(workerCount)        // L1: 线程池
  ├─ 5. VFS::Init()                         // L1: 虚拟文件系统
  ├─ 6. AssetRegistry::Load()               // L4: 资源注册表
  ├─ 7. Renderer::Init(window, config)      // L2: Vulkan 初始化
  ├─ 8. ECS::Init()                         // L3: ECS 框架
  ├─ 9. Resources::Init()                   // L4: 资源管理器
  ├─ 10. Physics::Init()                    // L7: 物理世界
  ├─ 11. Audio::Init()                      // L9: 音频引擎
  ├─ 12. Script::Init()                     // L10: Lua VM
  ├─ 13. (可选) Editor::Init()              // L11: 编辑器
  └─ 14. LoadInitialScene()                 // 加载起始场景
```

### 关闭流程

```
Engine::Shutdown():
  ├─ 1. Resources::Flush()              // 等待所有异步加载完成
  ├─ 2. Script::Shutdown()              // Lua GC + VM 关闭
  ├─ 3. Physics::Shutdown()
  ├─ 4. Audio::Shutdown()
  ├─ 5. Renderer::WaitIdle()            // GPU 完成所有工作
  ├─ 6. Renderer::Shutdown()            // Vulkan 资源释放
  ├─ 7. ECS::Shutdown()
  ├─ 8. Resources::Shutdown()
  ├─ 9. JobSystem::Shutdown()
  ├─ 10. Platform::Shutdown()
  └─ 11. Log::Shutdown()
```

**关闭顺序原则**：依赖的上层先关，被依赖的下层后关（与初始化相反）。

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
Engine.RegisterModule("Rendering",   ["Platform"],  InitRendering,   ShutdownRendering)
Engine.RegisterModule("ECS",         ["Core"],      InitECS,         ShutdownECS)
Engine.RegisterModule("Resources",   ["ECS", "Core"], InitResources, ShutdownResources)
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

### 条件编译

```
#ifdef DUCT_EDITOR
    Engine.RegisterModule("Editor", ...);
#endif
```

编辑器模块可在纯 Runtime 构建中完全移除。

---

## 插件系统（后续扩展）

- 动态加载 .dll/.so 插件
- 插件可注册新 Module、新 ECS System、新资源类型
- 版本兼容性检查（引擎版本号 vs 插件声明的目标版本）

---

## 被依赖

- 无（最顶层）
