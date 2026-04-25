# Duct Engine — 宏观架构

## 引擎定位

| 维度 | 选择 |
|------|------|
| 目标平台 | **PC**（Windows / Linux） |
| 目标类型 | **纯 3D** |
| 渲染后端 | **Vulkan 1.3+** |
| 窗口/输入 | **SDL3** |
| 架构风格 | **ECS**（Archetype-based） |
| 工作流 | **引擎 + 编辑器 + 脚本** |

---

## 层栈（Layer Stack）

### Layer Stack (底层 → 高层)

| Layer | Name | Module(s) | Core Responsibility |
|-------|------|-----------|---------------------|
| L0 | Platform | 01-platform | SDL3 window, input, events, timing, clipboard |
| L1 | Core Foundation | 02-core-foundation | Math, memory allocators, JobSystem, VFS, logging, profiler, CVar, TypeRegistry |
| L2a | Rendering RHI | 03a-rendering-rhi | Vulkan 1.3 abstractions, Frame Graph core, shader system |
| L2b | GPU Resource Bridge | 03b-gpu-resource-bridge | GPU resource lifecycle, upload queue, descriptor allocation, bindless table |
| L3 | ECS & Serialization | 04-ecs, 14-serialization | Archetype ECS, component reflection, binary/TOML serialization |
| L4 | Resource & Scene Renderer | 06-resource, 03c-rendering-scene | Asset pipeline, PBR rendering, GPU culling, lighting, post-processing |
| L5 | Scene | 05-scene-world | Transform hierarchy, spatial queries (loose octree), visibility, LOD, streaming |
| L6 | Physics, Animation, Camera, Save | 07-physics, 08-animation, 24-camera, 25-save-system | Jolt physics, skeletal animation, camera system, save/load |
| L7 | Audio, World Building | 09-audio, 17-terrain, 18-ocean, 19-pcg, 23-ai-navigation | 3D spatial audio, terrain, ocean, PCG, AI navmesh |
| L8 | Scripting | 10-scripting | Lua scripting, hot reload, World API |
| L9 | Runtime UI | 13-runtime-ui | ImGui runtime UI, HUD, menus |
| L10 | Blueprint | 21-blueprint | Visual scripting, node graph |
| L11 | Editor Core | 11-editor | ImGui docking editor, panels, undo/redo |
| L12 | Application | 12-application | Game loop, module init/shutdown, build variants |

**层级原则**：
- 上层依赖下层，下层不知上层
- 同层模块松耦合（通过接口通信）
- L0–L3 为**引擎核心**，L4–L12 为**引擎功能**
- L2a RHI 与 L3 ECS/Serialization **互不依赖**——RHI 可独立于 ECS 先行构建
- L2b GPU Bridge 依赖 L2a RHI，但不依赖 L3 ECS
- L4 Scene Renderer 依赖 L2a + L2b + L3 + L4 Resource + L5 Scene

---

## 模块依赖图

```
                           ┌──────────────┐
                           │    Editor    │
                           └──────┬───────┘
            ┌─────────────────────┼─────────────────────┐
     ┌──────┴──────┐ ┌───────────┴───────────┐ ┌───────┴───────┐
     │ Blueprint  │ │ Sequencer · MaterialEd │ │   Debug/CLI   │
     └──────┬─────┘ │ PCG · Terrain · Ocean  │ └───────┬───────┘
     ┌──────┴──────┐ └───────────┬───────────┘ ┌───────┴───────┐
     │ Scripting  │              │              │  Localization │
     └──────┬─────┘              │              └───────┬───────┘
     ┌──────┴──────┐ ┌───────────┴───────────┐ ┌───────┴───────┐
     │    App      │ │    Runtime UI          │ │   Save System │
     └──────┬──────┘ └───────────┬───────────┘ └───────┬───────┘
            │                    │                      │
     ┌──────┴──────┐ ┌───────────┴───────────┐ ┌───────┴───────┐
     │   Physics  │ │     Animation         │ │    Audio      │
     └──────┬─────┘ └───────────┬───────────┘ └───────┬───────┘
     ┌──────┴──────┐ ┌───────────┴───────────┐ ┌───────┴───────┐
     │  AI/Nav     │ │     Camera            │ │  Networking   │
     └──────┬─────┘ └───────────┬───────────┘ └───────┬───────┘
            └───────────────────┼──────────────────────┘
                         ┌──────┴──────┐
                         │   Scene     │
                         └──────┬──────┘
              ┌─────────────────┼─────────────────┐
       ┌──────┴──────┐  ┌──────┴──────┐  ┌───────┴───────┐
       │Scene Renderer│  │  Resource   │  │Serialization  │
       │  (03c) L4   │  │   L4        │  │    L3         │
       └──────┬──────┘  └──────┬──────┘  └───────┬───────┘
              │                │                  │
              │    ┌───────────┼──────────────────┘
              │    │     ┌─────┴─────┐
              │    │     │   ECS     │
              │    │     └─────┬─────┘
       ┌──────┴──────┐        │
       │  GPU Bridge │        │
       │  (03b) L2b  │        │
       └──────┬──────┘        │
       ┌──────┴──────┐  ┌─────┴─────┐
       │    RHI      │  │   Core    │
       │  (03a) L2a  │  │   L1      │
       └──────┬──────┘  └─────┬─────┘
              └───────────┬───┘
                    ┌─────┴─────┐
                    │ Platform  │
                    │    L0     │
                    └───────────┘
```

**关键依赖关系**：
- L2a RHI 仅依赖 L0–L1（不依赖 ECS）
- L2b GPU Bridge 依赖 L2a RHI + L1 Core（不依赖 ECS）
- L3 ECS/Serialization 仅依赖 L1 Core（不依赖 L2）
- L4 Resource 依赖 L2b GPU Bridge + L3 ECS + L3 Serialization
- L4 Scene Renderer 依赖 L2a RHI + L2b GPU Bridge + L3 ECS + L4 Resource + L5 Scene
- L5 Scene 依赖 L3 ECS（用于 transform hierarchy、空间结构）

---

## 开发阶段（Phase Plan）

### Development Phases (revised after rendering split)

| Phase | Scope | Modules | Description |
|-------|-------|---------|-------------|
| **0** | Foundation | Build system, SDL3 window, Vulkan swapchain, RHI Device init, math, logging, tests | Working window with clear-color. NO triangle — use handwritten CameraView struct as placeholder. No ECS yet. |
| **1** | Rendering Core | RHI (full), Frame Graph, GPU Resource Bridge, Shader System | All L2 modules complete. Triangle render via Frame Graph. Shader compilation pipeline. Upload queue working. NO scene concepts. |
| **2** | Engine Core | ECS, Serialization, Resource pipeline, Scene Renderer, PBR, Lighting, Post-Processing, Camera (ECS-based) | Full ECS-driven rendering. MeshRenderer components drive draw calls. Material system. Asset pipeline end-to-end. Scene culling. |
| **3** | Gameplay | Physics, Animation, Audio, Runtime UI, Save System | Jolt integration. Skeletal animation. Spatial audio. ImGui runtime. Save/load. |
| **4** | Editor & Scripting | Editor, Scripting, CLI tools, Debugging | ImGui editor. Lua scripting. Console commands. Debug draw. Crash reporter. |
| **5** | World & AI | Terrain, Ocean, AI/Navigation, Localization | Heightfield terrain. FFT ocean. NavMesh pathfinding. i18n strings. |
| **6** | Advanced Tooling | Material Editor, Blueprint, Sequencer, PCG | Node-based material editor. Visual scripting. Timeline sequencer. Procedural generation. |
| **7** | Networking | Networking | Dedicated server, replication, RPC, prediction |

每个 Phase 可独立开发、测试，通过定义好的接口拼接。

> **Note:** Phase 0 uses a handwritten CameraView struct (not ECS Camera component) as a placeholder to enable triangle rendering before ECS is implemented. In Phase 2, this is replaced with the ECS-based Camera system (see 24-camera.md).

---

## 目录结构

```
docs/architecture/
├── 00-overview.md              ← 本文件
│
├── 01-core/                    ← 引擎核心层 (L0–L3)
│   ├── 01-platform.md           SDL3 平台抽象
│   ├── 02-core-foundation.md    数学/内存/线程/IO/日志
│   ├── 03a-rendering-rhi.md     L2a: RHI + Frame Graph 核心
│   ├── 03b-gpu-resource-bridge.md L2b: GPU 资源生命周期
│   ├── 03c-rendering-scene.md   L4: PBR/光照/场景渲染器
│   ├── 03-rendering.md          ⚠️ DEPRECATED: 已拆分为 03a/03b/03c，保留作参考
│   ├── 04-ecs.md                Archetype ECS 核心
│   └── 14-serialization.md      序列化/反射/版本兼容
│
├── 02-systems/                 ← 功能系统 (L4–L9)
│   ├── 05-scene-world.md        场景/空间/剔除/LOD
│   ├── 06-resource.md           资源管线/异步加载
│   ├── 07-physics.md            Jolt 物理
│   ├── 08-animation.md          骨骼动画
│   ├── 09-audio.md              音频
│   ├── 13-runtime-ui.md         运行时 UI (ImGui)
│   ├── 16-post-processing.md    后处理管线
│   ├── 24-camera.md             相机系统
│   └── 25-save-system.md        存档系统
│
├── 03-world/                   ← 世界构建
│   ├── 17-terrain.md            地形系统
│   ├── 18-ocean.md              FFT 海洋
│   ├── 19-pcg.md               程序化内容生成
│   └── 23-ai-navigation.md      AI/寻路/行为树
│
├── 04-editor/                  ← 编辑器与脚本
│   ├── 10-scripting.md          Lua 脚本
│   ├── 11-editor.md            编辑器架构
│   ├── 20-material-editor.md   材质/Shader 编辑器
│   ├── 21-blueprint.md         可视化蓝图
│   └── 22-sequencer.md         过场 Sequencer
│
└── 05-infrastructure/          ← 基础设施
    ├── 12-application.md       游戏循环/模块系统
    ├── 15-build-system.md       CMake/项目组织
    ├── 26-networking.md        网络架构
    ├── 27-localization.md      本地化
    ├── 28-testing.md           测试策略
    ├── 29-tools-cli.md          CLI 工具链
    └── 30-debugging.md         调试/控制台
```
