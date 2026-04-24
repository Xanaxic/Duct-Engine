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

```
┌──────────────────────────────────────────────────────────────────┐
│                    L12: APPLICATION                              │
│        Game Loop · Lifecycle · Module Registry                   │
├──────────────────────────────────────────────────────────────────┤
│  L11: EDITOR      │ L10: SCRIPTING  │ L10b: BLUEPRINT           │
│  ImGui Viewport   │ Lua VM + sol2   │ Visual Script VM           │
│  Inspector · Asset│ Hot Reload      │ Event Graph · ECS Bind     │
├──────────────────────────────────────────────────────────────────┤
│  SEQUENCER · MATERIAL EDITOR · PCG · DEBUG · CLI TOOLS           │
├──────────────────────────────────────────────────────────────────┤
│  L9: RUNTIME UI  │ L8: AUDIO       │ L7: AI/NAV                 │
│  Canvas · Flex   │ Spatial Audio   │ NavMesh · Behavior Tree     │
│  Data Binding    │ Streaming       │ Perception · Pathfinding    │
├──────────────────────────────────────────────────────────────────┤
│  L6: PHYSICS (Jolt)  │  ANIMATION  │  CAMERA  │  SAVE SYSTEM    │
├──────────────────────────────────────────────────────────────────┤
│  WORLD BUILDING:  Terrain · Ocean · PCG                          │
├──────────────────────────────────────────────────────────────────┤
│                 L5: SCENE & WORLD                                │
│   Transform Hierarchy · Spatial (Octree) · Culling · LOD         │
├──────────────────────────────────────────────────────────────────┤
│                 L4: RESOURCE MANAGEMENT                          │
│   Asset Pipeline · Async Load · Cache · GUID · VFS · Bundle      │
├──────────────────────────────────────────────────────────────────┤
│  SERIALIZATION  │              L3: ECS CORE                      │
│  Reflection     │   Archetype Storage · System Graph · Query     │
│  Versioning     │   World Management · Prefab                    │
├──────────────────────────────────────────────────────────────────┤
│                 L2: RENDERING (Vulkan)                           │
│   RHI · Frame Graph · PBR · Lighting · PostProcess · Shader      │
├──────────────────────────────────────────────────────────────────┤
│                 L1: CORE FOUNDATION                              │
│   Math · Memory · Threading/JobSystem · I/O · Log · Profiler     │
├──────────────────────────────────────────────────────────────────┤
│                 L0: PLATFORM (SDL3)                              │
│   Window · Input(ActionMap) · Events · Timing                    │
└──────────────────────────────────────────────────────────────────┘
```

**层级原则**：
- 上层依赖下层，下层不知上层
- 同层模块松耦合（通过接口通信）
- L0–L3 为**引擎核心**，L4–L11 为**引擎功能**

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
                  ┌─────────────┼─────────────┐
           ┌──────┴──────┐             ┌──────┴──────┐
           │  Resource   │             │Serialization│
           └──────┬──────┘             └──────┬──────┘
                  └─────────────┬─────────────┘
                         ┌──────┴──────┐
                         │     ECS     │
                         └──────┬──────┘
                  ┌─────────────┼─────────────┐
           ┌──────┴──────┐             ┌──────┴──────┐
           │  Rendering  │             │    Core     │
           └──────┬──────┘             └──────┬──────┘
                  └─────────────┬─────────────┘
                         ┌──────┴──────┐
                         │  Platform   │
                         └─────────────┘
```

---

## 开发阶段（Phase Plan）

| Phase | 名称 | 产出 | 核心文档 |
|-------|------|------|----------|
| **0** | 地基 | 构建系统 + SDL3窗口 + Vulkan三角形 + 日志 + 数学库 + 测试 | `15-build-system.md` `01-platform.md` `02-core-foundation.md` `28-testing.md` |
| **1** | 渲染核心 | RHI + Frame Graph + PBR + 光照 + 后处理 + 相机 | `03-rendering.md` `16-post-processing.md` `24-camera.md` |
| **2** | ECS + 场景 | Archetype ECS + 序列化 + 场景/剔除 + 资源管线 | `04-ecs.md` `14-serialization.md` `05-scene-world.md` `06-resource.md` |
| **3** | 功能系统 | 物理 + 动画 + 音频 + 运行时UI + 存档 | `07-physics.md` `08-animation.md` `09-audio.md` `13-runtime-ui.md` `25-save-system.md` |
| **4** | 工具链 | 编辑器 + 脚本 + CLI工具 + 调试 | `11-editor.md` `10-scripting.md` `29-tools-cli.md` `30-debugging.md` |
| **5** | 高级系统 | 地形 + 海洋 + AI + 本地化 | `17-terrain.md` `18-ocean.md` `23-ai-navigation.md` `27-localization.md` |
| **6** | 编辑器进阶 | 材质编辑器 + 蓝图 + Sequencer + PCG | `20-material-editor.md` `21-blueprint.md` `22-sequencer.md` `19-pcg.md` |
| **7** | 网络 | 多人联机 | `26-networking.md` |

每个 Phase 可独立开发、测试，通过定义好的接口拼接。

---

## 目录结构

```
docs/architecture/
├── 00-overview.md              ← 本文件
│
├── 01-core/                    ← 引擎核心层 (L0–L3)
│   ├── 01-platform.md           SDL3 平台抽象
│   ├── 02-core-foundation.md    数学/内存/线程/IO/日志
│   ├── 03-rendering.md          Vulkan RHI/Frame Graph/PBR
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
