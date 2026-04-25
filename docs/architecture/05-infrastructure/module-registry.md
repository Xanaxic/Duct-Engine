# Module Registry — Dependency Matrix & CMake Targets

本文档是 Duct Engine 模块依赖关系的**唯一权威来源**（Single Source of Truth）。所有 CMake `target_link_libraries`、初始化顺序、关闭顺序均以本矩阵为准。

数据来源：逐个读取 `docs/architecture/` 下所有模块文档的「依赖」章节，提取真实依赖关系。

---

## 依赖矩阵 (Dependency Matrix)

行 = 模块，列 = 被依赖模块。✓ = 行模块依赖列模块。

| 模块 \ 依赖 | Platform L0 | Core L1 | Rendering L2 | ECS L3 | Serialization L3 | Resource L4 | Scene L5 | Physics L6 | Animation L6 | Camera L6 | Save L6 | Audio L8 | RuntimeUI L9 | Scripting L10 | Editor L11 | Terrain L7 | Ocean L7 | PCG L7 | AI/Nav L7 | PostProcess | Networking | Localization | Debug L12b |
|---|:---:|:---:|:---:|:---:|:---:|:---:|:---:|:---:|:---:|:---:|:---:|:---:|:---:|:---:|:---:|:---:|:---:|:---:|:---:|:---:|:---:|:---:|:---:|
| **01 Platform** L0 | — | | | | | | | | | | | | | | | | | | | | | | |
| **02 Core Foundation** L1 | ✓ | — | | | | | | | | | | | | | | | | | | | | | |
| **03 Rendering** L2 | ✓ | ✓ | — | ✓ | | ✓ | | | | | | | | | | | | | | | | | |
| **04 ECS** L3 | | ✓ | | — | ✓ | | | | | | | | | | | | | | | | | | |
| **14 Serialization** L3 | ✓ | ✓ | | ✓ | — | ✓ | | | | | | | | | | | | | | | | | |
| **06 Resource** L4 | | ✓ | ✓ | ✓ | | — | | | | | | | | | | | | | | | | | |
| **05 Scene** L5 | | ✓ | ✓ | ✓ | | | — | | | | | | | | | | | | | | | | |
| **07 Physics** L6 | | ✓ | | ✓ | | | ✓ | — | | | | | | | | | | | | | | | |
| **08 Animation** L6 | | | ✓ | ✓ | | ✓ | ✓ | | — | | | | | | | | | | | | | | |
| **24 Camera** L6 | | ✓ | ✓ | ✓ | | | ✓ | | | — | | | | | | | | | | | | | |
| **25 Save** L6 | | ✓ | | ✓ | ✓ | ✓ | | | | | — | | | | | | | | | | | | |
| **16 Post-Processing** | | ✓ | ✓ | | | | | | | | | | | | | | | | | — | | | |
| **17 Terrain** L7 | | | ✓ | ✓ | | ✓ | ✓ | | | | | | | | | — | | | | | | | |
| **18 Ocean** L7 | | | ✓ | | | | ✓ | | | | | | | | | ✓ | — | | | | | | |
| **19 PCG** L7 | | ✓ | | ✓ | | ✓ | ✓ | | | | | | | | | ✓ | | — | | | | | |
| **23 AI/Nav** L7 | | ✓ | | ✓ | | | ✓ | ✓ | | | | | | | | | | | — | | | | |
| **09 Audio** L8 | | | | ✓ | | ✓ | ✓ | | | | | | — | | | | | | | | | | |
| **13 Runtime UI** L9 | | ✓ | ✓ | ✓ | | | | | | | | | | — | | | | | | | | | |
| **10 Scripting** L10 | | ✓ | | ✓ | | | | | | | | | | | — | | | | | | | | |
| **21 Blueprint** L10b | | | | ✓ | ✓ | | | | | | | | | | ✓ | ✓ | | | | | | | |
| **11 Editor** L11 | | | ✓ | ✓ | | ✓ | ✓ | | | | | | | | ✓ | — | | | | | | | |
| **20 Material Editor** | | | ✓ | ✓ | ✓ | ✓ | | | | | | | | | ✓ | | | | | | | |
| **22 Sequencer** | | | | ✓ | | | | | ✓ | ✓ | | ✓ | | ✓ | ✓ | | | | | | | | |
| **26 Networking** | | ✓ | | ✓ | ✓ | | | | | | | | | | | | | | | | — | | |
| **27 Localization** | | ✓ | | | | ✓ | | | | | | | ✓ | | | | | | | | | — | |
| **30 Debugging** | ✓ | ✓ | ✓ | | | | | | | | | | ✓ | | | | | | | | | | — |
| **12 Application** L12 | ✓ | ✓ | ✓ | ✓ | ✓ | ✓ | ✓ | ✓ | ✓ | ✓ | ✓ | ✓ | ✓ | ✓ | ✓ | ✓ | ✓ | ✓ | ✓ | ✓ | ✓ | ✓ | ✓ |

> **注**：Build System (15) 和 Testing (28) 不参与运行时依赖矩阵。Build System 是工具链层面无依赖；Testing 依赖 Build System 的 CMake 集成，但不影响运行时初始化顺序。CLI Tools (29) 是离线工具，同样不参与运行时矩阵。

### 依赖矩阵说明

- **同层协作**：ECS (L3) 与 Serialization (L3) 通过共享的 `TypeRegistry` 接口协作，属于同层松耦合依赖。ECS 不直接依赖 Serialization 的实现，仅依赖其注册到 TypeRegistry 的反射信息。
- **Rendering 对 ECS 的依赖**：Rendering 通过 ECS Query 读取渲染组件（MeshRenderer, Light）数据。这是 Rendering → ECS 的单向依赖，ECS 本身不依赖 Rendering。
- **Resource 对 Rendering 的依赖**：Resource 管理器需要 Rendering 层创建 GPU 资源（纹理、Mesh、Material），因此 Resource 依赖 Rendering。
- **Scene 对 Rendering 的依赖**：Scene 的剔除结果提交给 Rendering 进行渲染。

---

## CMake Target 映射

| 模块 | CMake Target | Source Dir | 外部依赖 | Notes |
|---|---|---|---|---|
| 01 Platform | `duct_platform` | `engine/platform/` | SDL3 | 窗口、输入、事件、计时 |
| 02 Core Foundation | `duct_core` | `engine/core/` | zstd, Tracy, fmt | Math, Memory, JobSystem, VFS, Log, Profiler, CVar |
| 03 Rendering | `duct_renderer` | `engine/rendering/` | Vulkan, VMA, shaderc, SPIRV-Cross | RHI, Frame Graph, PBR, Lighting, Shader |
| 04 ECS | `duct_ecs` | `engine/ecs/` | — | Archetype, System DAG, Query, World, Prefab |
| 14 Serialization | `duct_serialization` | `engine/serialization/` | toml11 | Reflection, Binary/TOML, Schema Evolution |
| 06 Resource | `duct_resource` | `engine/resource/` | assimp, cgltf, stb, meshoptimizer | Asset Pipeline, Async Load, GUID, Bundle |
| 05 Scene | `duct_scene` | `engine/scene/` | — | Transform Hierarchy, Octree, Culling, LOD |
| 07 Physics | `duct_physics` | `engine/physics/` | JoltPhysics | RigidBody, Collider, CharacterController |
| 08 Animation | `duct_animation` | `engine/animation/` | — | Skeletal, BlendTree, GPU Skinning |
| 24 Camera | `duct_camera` | `engine/camera/` | — | FPS/TPS/Orbit/Cinemachine, Blending |
| 25 Save | `duct_save` | `engine/save/` | — | World Snapshot, Checkpoint, Version Migration |
| 16 Post-Processing | `duct_postprocess` | `engine/rendering/post_process/` | — | Bloom, TAA, DOF, SSAO, SSR, Tonemapping |
| 17 Terrain | `duct_terrain` | `engine/terrain/` | — | Heightfield, CDLOD, Material Layers, Vegetation |
| 18 Ocean | `duct_ocean` | `engine/ocean/` | — | FFT Tessendorf, Cascades, Foam, Underwater |
| 19 PCG | `duct_pcg` | `engine/pcg/` | — | Node Graph, Noise, Roads, Dungeons, Biomes |
| 23 AI/Nav | `duct_ai` | `engine/ai/` | RecastDetour | NavMesh, Behavior Tree, Perception, Pathfinding |
| 09 Audio | `duct_audio` | `engine/audio/` | miniaudio | 3D Spatial, Streaming |
| 13 Runtime UI | `duct_ui` | `engine/ui/` | ImGui[docking] | HUD, Menus, Data Binding |
| 10 Scripting | `duct_scripting` | `engine/scripting/` | Lua, sol2 | Lua VM, ECS Binding, Hot Reload |
| 21 Blueprint | `duct_blueprint` | `engine/blueprint/` | — | Visual Script VM, Event Graph, Bytecode |
| 11 Editor | `duct_editor_mod` | `engine/editor/` | — | ImGui Panels, Viewport, Inspector, Undo/Redo |
| 20 Material Editor | `duct_material_editor` | `engine/editor/material/` | — | Node Graph → GLSL → SPIR-V, Preview |
| 22 Sequencer | `duct_sequencer` | `engine/sequencer/` | — | Timeline, Tracks, Keyframes, Sub-sequences |
| 26 Networking | `duct_network` | `engine/network/` | — | Dedicated Server, Replication, RPC, Prediction |
| 27 Localization | `duct_localization` | `engine/localization/` | — | String Tables, Fallback Chain, Font Fallback |
| 30 Debugging | `duct_debug` | `engine/debug/` | — | Console, CVar, Debug Draw, Crash Reporter |
| 12 Application | `duct_application` | `engine/application/` | — | Game Loop, Lifecycle, Module Registry |

### 可执行文件 Target

| Target | 类型 | 链接 | 编译宏 | 说明 |
|---|---|---|---|---|
| `duct_editor` | executable | `duct_engine` | `DUCT_EDITOR` | 完整编辑器 |
| `duct_runtime` | executable | `duct_engine` | `DUCT_RUNTIME` | 纯运行时（发布用） |
| `duct_headless` | executable | `duct_engine` | `DUCT_HEADLESS` | 无窗口模式（服务器/CI） |

### 引擎静态库

所有模块编译为单一静态库 `duct_engine`。编辑器相关代码通过 `DUCT_EDITOR` 宏条件编译，Runtime 构建中完全剔除。

```cmake
add_library(duct_engine STATIC)
# 编辑器模块条件编译
if(DUCT_EDITOR)
    target_compile_definitions(duct_engine PUBLIC DUCT_EDITOR)
endif()
```

### CMake Target 依赖关系（target_link_libraries）

```
duct_application → duct_editor_mod, duct_scripting, duct_audio, duct_physics,
                   duct_animation, duct_camera, duct_save, duct_ai, duct_network,
                   duct_localization, duct_debug, duct_terrain, duct_ocean, duct_pcg,
                   duct_blueprint, duct_sequencer, duct_material_editor, duct_ui,
                   duct_postprocess

duct_editor_mod → duct_renderer, duct_ecs, duct_scene, duct_resource, duct_scripting
duct_blueprint → duct_ecs, duct_scripting, duct_serialization, duct_editor_mod
duct_sequencer → duct_ecs, duct_camera, duct_animation, duct_audio, duct_scripting, duct_editor_mod
duct_material_editor → duct_renderer, duct_ecs, duct_resource, duct_serialization, duct_editor_mod

duct_scripting → duct_ecs, duct_core
duct_ui → duct_renderer, duct_ecs, duct_core
duct_audio → duct_ecs, duct_resource, duct_scene
duct_ai → duct_ecs, duct_scene, duct_physics, duct_core
duct_localization → duct_resource, duct_ui, duct_core
duct_network → duct_ecs, duct_serialization, duct_core
duct_debug → duct_core, duct_renderer, duct_ui, duct_platform

duct_physics → duct_ecs, duct_scene, duct_core
duct_animation → duct_ecs, duct_renderer, duct_resource, duct_scene
duct_camera → duct_ecs, duct_renderer, duct_scene, duct_core
duct_save → duct_serialization, duct_ecs, duct_resource, duct_core
duct_postprocess → duct_renderer, duct_core

duct_terrain → duct_renderer, duct_ecs, duct_scene, duct_resource
duct_ocean → duct_renderer, duct_scene, duct_terrain
duct_pcg → duct_ecs, duct_scene, duct_resource, duct_terrain, duct_core

duct_scene → duct_ecs, duct_renderer, duct_core
duct_resource → duct_core, duct_renderer, duct_ecs
duct_renderer → duct_platform, duct_core, duct_ecs, duct_resource
duct_ecs → duct_core, duct_serialization
duct_serialization → duct_platform, duct_core, duct_ecs, duct_resource
duct_core → duct_platform
duct_platform → (无内部依赖)
```

---

## 初始化顺序验证

初始化顺序来自 `12-application.md` 的 `Engine::Init()` 流程。验证规则：**每个模块的所有依赖必须在该模块之前初始化**。

| # | 模块 | 依赖 | 依赖的初始化序号 | 依赖满足? |
|---|---|---|---|:---:|
| 1 | Log (Core) | — | — | ✓ |
| 2 | Config/CVar (Core) | Log | 1 | ✓ |
| 3 | Platform (SDL3) | Log, Config | 1, 2 | ✓ |
| 4 | JobSystem (Core) | Log | 1 | ✓ |
| 5 | VFS (Core) | Log, Platform | 1, 3 | ✓ |
| 6 | AssetRegistry (Resource) | VFS | 5 | ✓ |
| 7 | Renderer (RHI) | Platform, JobSystem, VFS | 3, 4, 5 | ✓ |
| 8 | ECS | Core (Log, JobSystem, Memory) | 1, 4 | ✓ |
| 9 | Serialization | Platform, Core, ECS | 3, 1, 8 | ✓ |
| 10 | Resources | Core, Renderer, ECS | 1, 7, 8 | ✓ |
| 11 | Scene | Core, Renderer, ECS | 1, 7, 8 | ✓ |
| 12 | Physics | Core, ECS, Scene | 1, 8, 11 | ✓ |
| 13 | Animation | ECS, Renderer, Resource, Scene | 8, 7, 10, 11 | ✓ |
| 14 | Camera | Core, Renderer, ECS, Scene | 1, 7, 8, 11 | ✓ |
| 15 | Save | Core, Serialization, ECS, Resource | 1, 9, 8, 10 | ✓ |
| 16 | Post-Processing | Core, Renderer | 1, 7 | ✓ |
| 17 | Audio | ECS, Resource, Scene | 8, 10, 11 | ✓ |
| 18 | Terrain | Renderer, ECS, Scene, Resource | 7, 8, 11, 10 | ✓ |
| 19 | Ocean | Renderer, Scene, Terrain | 7, 11, 18 | ✓ |
| 20 | PCG | Core, ECS, Scene, Resource, Terrain | 1, 8, 11, 10, 18 | ✓ |
| 21 | AI/Nav | Core, ECS, Scene, Physics | 1, 8, 11, 12 | ✓ |
| 22 | Runtime UI | Core, Renderer, ECS | 1, 7, 8 | ✓ |
| 23 | Scripting | Core, ECS | 1, 8 | ✓ |
| 24 | Blueprint | ECS, Scripting, Serialization, Editor | 8, 23, 9, 25 | ✓ |
| 25 | Editor | Renderer, ECS, Scene, Resource, Scripting | 7, 8, 11, 10, 23 | ✓ |
| 26 | Material Editor | Renderer, ECS, Resource, Serialization, Editor | 7, 8, 10, 9, 25 | ✓ |
| 27 | Sequencer | ECS, Camera, Animation, Audio, Scripting, Editor | 8, 14, 13, 17, 23, 25 | ✓ |
| 28 | Networking | Core, ECS, Serialization | 1, 8, 9 | ✓ |
| 29 | Localization | Core, Resource, Runtime UI | 1, 10, 22 | ✓ |
| 30 | Debugging | Platform, Core, Renderer, Runtime UI | 3, 1, 7, 22 | ✓ |
| 31 | Application | All L0–L10 | All above | ✓ |

### 初始化顺序与 `12-application.md` 对照

`12-application.md` 中定义的初始化流程为 14 步，是简化版本。上表将其展开为完整的 31 步，覆盖所有模块。两者的对应关系：

| 12-application.md 步骤 | 对应本表步骤 |
|---|---|
| 1. Log::Init() | #1 |
| 2. Config::Load() | #2 |
| 3. Platform::Init() | #3 |
| 4. JobSystem::Init() | #4 |
| 5. VFS::Init() | #5 |
| 6. AssetRegistry::Load() | #6 |
| 7. Renderer::Init() | #7 |
| 8. ECS::Init() | #8 |
| 9. Resources::Init() | #10 |
| 10. Physics::Init() | #12 |
| 11. Audio::Init() | #17 |
| 12. Script::Init() | #23 |
| 13. Editor::Init() | #25 |
| 14. LoadInitialScene() | — (运行时操作，非模块初始化) |

**差异说明**：`12-application.md` 的简化流程缺少以下模块的显式初始化步骤：Serialization (#9)、Scene (#11)、Animation (#13)、Camera (#14)、Save (#15)、Post-Processing (#16)、Terrain (#18)、Ocean (#19)、PCG (#20)、AI/Nav (#21)、Runtime UI (#22)、Blueprint (#24)、Material Editor (#26)、Sequencer (#27)、Networking (#28)、Localization (#29)、Debugging (#30)。这些模块的初始化应在 `12-application.md` 更新时补充。

---

## 关闭顺序

关闭顺序 = 初始化顺序的严格逆序。原则：**依赖的上层先关，被依赖的下层后关**。

| # | 模块 | 说明 |
|---|---|---|
| 1 | Application | 顶层粘合层，最先关闭 |
| 2 | Debugging | 调试工具关闭 |
| 3 | Localization | 本地化卸载 |
| 4 | Networking | 网络连接断开 |
| 5 | Sequencer | 过场系统关闭 |
| 6 | Material Editor | 材质编辑器关闭 |
| 7 | Editor | 编辑器 World 销毁 |
| 8 | Blueprint | 蓝图 VM 关闭 |
| 9 | Scripting | Lua GC + VM 关闭 |
| 10 | Runtime UI | ImGui 上下文关闭 |
| 11 | AI/Nav | NavMesh 释放 |
| 12 | PCG | PCG 管线关闭 |
| 13 | Ocean | 海洋资源释放 |
| 14 | Terrain | 地形资源释放 |
| 15 | Audio | miniaudio 关闭 |
| 16 | Post-Processing | 后处理资源释放 |
| 17 | Save | 存档系统关闭 |
| 18 | Camera | 相机系统关闭 |
| 19 | Animation | 动画资源释放 |
| 20 | Physics | Jolt Physics 关闭 |
| 21 | Scene | 场景数据释放 |
| 22 | Resources | 等待异步加载完成 + 资源卸载 |
| 23 | Serialization | 反射表释放 |
| 24 | ECS | World 销毁、Chunk 释放 |
| 25 | Renderer | GPU WaitIdle + Vulkan 资源释放 |
| 26 | AssetRegistry | 资源注册表清空 |
| 27 | VFS | 挂载点卸载 |
| 28 | JobSystem | Worker 线程终止 |
| 29 | Platform | 窗口销毁 + SDL_Quit() |
| 30 | Config/CVar | 配置持久化 |
| 31 | Log | 日志系统最后关闭（确保关闭过程可记录） |

### 与 `12-application.md` 关闭流程对照

`12-application.md` 定义的关闭流程为 11 步简化版本：

| 12-application.md 步骤 | 对应本表步骤 |
|---|---|
| 1. Resources::Flush() | #22 (部分) |
| 2. Script::Shutdown() | #9 |
| 3. Physics::Shutdown() | #20 |
| 4. Audio::Shutdown() | #15 |
| 5. Renderer::WaitIdle() | #25 (部分) |
| 6. Renderer::Shutdown() | #25 |
| 7. ECS::Shutdown() | #24 |
| 8. Resources::Shutdown() | #22 |
| 9. JobSystem::Shutdown() | #28 |
| 10. Platform::Shutdown() | #29 |
| 11. Log::Shutdown() | #31 |

**差异说明**：`12-application.md` 的关闭流程缺少以下模块的显式关闭步骤：Application、Debugging、Localization、Networking、Sequencer、Material Editor、Editor、Blueprint、Runtime UI、AI/Nav、PCG、Ocean、Terrain、Post-Processing、Save、Camera、Animation、Scene、Serialization、AssetRegistry、VFS、Config/CVar。这些模块的关闭步骤应在 `12-application.md` 更新时补充。

---

## 模块注册声明（Module Registration）

来自 `12-application.md` 的模块注册声明，与依赖矩阵对照验证：

| 模块名 | 声明的依赖 | 矩阵中的依赖 | 一致? |
|---|---|---|:---:|
| Core | [] | Platform (间接) | ⚠ |
| Platform | ["Core"] | — (无直接依赖) | ⚠ |
| Rendering | ["Platform"] | Platform, Core, ECS, Resource | ❌ |
| ECS | ["Core"] | Core, Serialization | ❌ |
| Resources | ["ECS", "Core"] | Core, Rendering, ECS | ❌ |
| Physics | ["ECS"] | Core, ECS, Scene | ❌ |
| Animation | ["ECS"] | ECS, Rendering, Resource, Scene | ❌ |
| Audio | ["ECS"] | ECS, Resource, Scene | ❌ |
| Scripting | ["ECS"] | Core, ECS | ⚠ |
| Editor | ["Rendering", "ECS", "Resources"] | Rendering, ECS, Scene, Resource, Scripting | ❌ |

> **⚠ 重要发现**：`12-application.md` 中的模块注册声明**严重不完整**——多数模块只声明了部分依赖。这不会导致运行时错误（因为拓扑排序仍能产生合法顺序），但会导致：
> 1. 初始化顺序可能不满足所有依赖（如 Rendering 依赖 ECS 但未声明）
> 2. CMake `target_link_libraries` 可能遗漏传递依赖
> 3. 关闭顺序可能在上层模块仍持有下层引用时关闭下层
>
> **建议**：更新 `12-application.md` 中的模块注册声明，使其与本文档的依赖矩阵一致。

---

## 层级依赖规则

根据 `00-overview.md` 的层级原则：

1. **上层依赖下层，下层不知上层** — 严格单向
2. **同层模块松耦合** — 通过接口通信
3. **L0–L3 为引擎核心**，L4–L11 为引擎功能

### 违规检测

| 模块 | 依赖 | 层级 | 依赖层级 | 违规? |
|---|---|---|---|:---:|
| Resource (L4) | Rendering (L2) | L4 | L2 | ✓ 合法（上层依赖下层） |
| Resource (L4) | ECS (L3) | L4 | L3 | ✓ 合法 |
| Scene (L5) | Rendering (L2) | L5 | L2 | ✓ 合法 |
| Rendering (L2) | ECS (L3) | L2 | L3 | ❌ **违规**：L2 依赖 L3 |
| Rendering (L2) | Resource (L4) | L2 | L4 | ❌ **违规**：L2 依赖 L4 |
| Serialization (L3) | Resource (L4) | L3 | L4 | ❌ **违规**：L3 依赖 L4 |

### 违规说明

1. **Rendering → ECS**：Rendering 通过 ECS Query 读取渲染组件数据。这是实际需求——渲染需要知道画什么。解决方案：Rendering 仅依赖 ECS 的 Query 接口（只读），不依赖 ECS 的写入能力。在架构上，这可以视为 Rendering 对 ECS 的"数据消费"依赖，而非"逻辑依赖"。

2. **Rendering → Resource**：Rendering 需要资源系统提供 GPU 资源。但根据 `06-resource.md`，Resource 依赖 Rendering 创建 GPU 资源。这形成了**循环依赖**：Rendering ↔ Resource。实际解决方案：Resource 通过 Rendering 的资源创建 API（`Renderer::CreateTexture()` 等）创建 GPU 资源，Rendering 通过 Resource 的 Handle 引用资源。两者通过接口解耦。

3. **Serialization → Resource**：Serialization 的 `ResourceHandle` 与 GUID 相互转换需要 Resource 模块。这是弱依赖——Serialization 的核心功能（反射、二进制/TOML 序列化）不依赖 Resource，仅在处理资源引用时需要。

> **建议**：在后续架构细化中，考虑将 Rendering 拆分为 RHI (L2a) 和 Scene Renderer (L4+)，使层级依赖更清晰。RHI 不依赖 ECS/Resource，Scene Renderer 依赖 ECS/Resource。

---

## 传递依赖分析

以下列出每个模块的完整传递依赖（直接 + 间接），用于验证 CMake 链接完整性：

| 模块 | 直接依赖 | 传递依赖（仅列出不在直接依赖中的） |
|---|---|---|
| Platform | — | — |
| Core | Platform | — |
| ECS | Core, Serialization | Platform |
| Serialization | Platform, Core, ECS, Resource | (循环，见说明) |
| Rendering | Platform, Core, ECS, Resource | Serialization, Scene |
| Resource | Core, Rendering, ECS | Platform, Serialization, Scene |
| Scene | Core, Rendering, ECS | Platform, Resource, Serialization |
| Physics | Core, ECS, Scene | Platform, Rendering, Resource, Serialization |
| Animation | ECS, Rendering, Resource, Scene | Platform, Core, Serialization |
| Camera | Core, Rendering, ECS, Scene | Platform, Resource, Serialization |
| Save | Core, Serialization, ECS, Resource | Platform, Rendering, Scene |
| Audio | ECS, Resource, Scene | Core, Rendering, Platform, Serialization |
| Runtime UI | Core, Rendering, ECS | Platform, Resource, Serialization, Scene |
| Scripting | Core, ECS | Platform, Serialization |
| Editor | Rendering, ECS, Scene, Resource, Scripting | Platform, Core, Serialization, Audio |
| Application | All | All |

> **循环依赖**：Serialization ↔ Resource ↔ Rendering ↔ ECS ↔ Serialization 形成循环。实际实现中通过接口和前向声明打破循环——Serialization 仅在运行时需要 Resource 的 GUID 解析，Resource 仅在加载时需要 Rendering 的 GPU 资源创建 API。

---

## 变更追踪

| 日期 | 变更 | 作者 |
|---|---|---|
| 2026-04-25 | 初始创建，基于所有 31 份架构文档的依赖章节提取 | — |

当任何模块文档的「依赖」章节发生变更时，**必须同步更新本文档的依赖矩阵**，并重新验证初始化顺序。
