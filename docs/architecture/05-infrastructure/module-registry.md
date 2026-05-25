# Module Registry — 模块注册表与 CMake Target 清单

本文档是 Duct Engine 架构模块依赖关系与 CMake target 命名的注册表。当前已经落地的 target 必须与仓库 CMake 保持一致；尚未落地的 target 是 Phase 2+ 的规划契约，创建时必须按本文档校准。

数据来源：逐个读取 `docs/architecture/` 下所有模块文档的「依赖」章节，结合 `00-overview.md` 层级模型校正。

当前已实现并与 CMake 对齐的库/可执行文件 target：`duct_core`、`duct_platform`、`duct_rhi`、`duct_rhi_vulkan`、`duct_frame_graph`、`duct_gpu_bridge`、`duct_gpu_upload`、`duct_ecs`、`duct_serialization`、`duct_resource`、`duct_scene`、`duct_scene_renderer`、`duct_postprocess`、`duct_camera`、`duct_application`、`duct_runtime`、`duct_editor`、`duct_asset_database`、`duct_asset_manifest_io`、`duct_asset_importer_core`。

> **⚠ 关键变更**：原单体 `duct_renderer` 已拆分为 `duct_rhi` + `duct_frame_graph` + `duct_gpu_bridge` + `duct_scene_renderer` + `duct_postprocess`。旧引用均无效。见 §7 废弃模块。

---

## 1. 模块清单

| # | 模块 | Layer | 文档 | CMake Target | 依赖模块 | 说明 |
|---|------|-------|------|-------------|---------|------|
| 1 | Platform | L0 | `01-core/01-platform.md` | `duct_platform` | `duct_core` | SDL3 窗口、输入、事件、计时；代码层复用 Result/Log/Assert 基础类型 |
| 2 | Core Foundation | L1 | `01-core/02-core-foundation.md` | `duct_core` | — | Math、Memory、JobSystem、VFS、Log、Profiler、CVar、TypeRegistry |
| 3 | Rendering RHI | L2a | `01-core/03a-rendering-rhi.md` | `duct_rhi`, `duct_rhi_vulkan`, `duct_frame_graph` | `duct_rhi` 依赖 `duct_core`；`duct_rhi_vulkan` 依赖 `duct_rhi`, `duct_platform`, `Vulkan::Vulkan`；`duct_frame_graph` 依赖 `duct_rhi` | Backend-neutral RHI API、Vulkan backend target、Frame Graph 核心、Shader 系统 |
| 4 | GPU Resource Bridge | L2b | `01-core/03b-gpu-resource-bridge.md` | `duct_gpu_bridge` | `duct_core`, `duct_rhi` | GPU 资源生命周期、Upload Queue、Bindless、Pipeline Cache |
| 5 | GPU Upload | L2b | `01-core/03b-gpu-resource-bridge.md` | `duct_gpu_upload` | `duct_core`, `duct_resource`, `duct_gpu_bridge`, `duct_rhi` | CPU-resource to GPU buffer upload glue（MeshResource → GpuMeshBuffers）：`GpuMeshBuffers`、`ValidateMeshForUpload`、`UploadMeshBuffers`、`DestroyMeshBuffers` |
| 6 | ECS (EnTT) | L3 | `01-core/04-ecs.md` | `duct_ecs` | `duct_core` | ECS (EnTT)、System DAG、Query、World、Prefab |
| 7 | Serialization | L3 | `01-core/14-serialization.md` | `duct_serialization` | `duct_core` | 反射、Binary/TOML 序列化、Schema Evolution |
| 8 | Resource | L4 | `02-systems/06-resource.md` | `duct_resource` | **v0 当前：** `duct_core`<br>**完整规划：** `duct_core`, `duct_ecs`, `duct_gpu_bridge`, `duct_serialization` | 资产管线、异步加载、GUID、Bundle。v0 已落地 CPU-only ResourceHandle/ResourceRef/ResourceRegistry/RawData/MeshResource/MaterialResource/TextureResource 核心 + AssetRegistry v0；尚未接入 ECS/GPU Bridge/Serialization |
| 9 | Post-Processing | L4 | `02-systems/16-post-processing.md` | `duct_postprocess` | `duct_core`, `duct_rhi`, `duct_frame_graph` | Tonemapping v0（texture-backed HDR SceneColor -> swapchain fullscreen pass）；Bloom、TAA、DOF、SSAO、SSR planned |
| 10 | Scene | L5 | `02-systems/05-scene-world.md` | `duct_scene` | `duct_ecs`, `duct_serialization`, `duct_resource` | Transform 层级、SceneWorld、Transform/MeshRenderer/DirectionalLight 序列化；通过依赖项传递获得 Core |
| 11 | VFX | L5 | `02-systems/vfx-particles.md` | `duct_vfx` | `duct_rhi`, `duct_gpu_bridge`, `duct_ecs`, `duct_resource`, `duct_scene` | GPU Compute 粒子、Emitter ECS、CPU 回退 |
| 12 | Scene Renderer | L5 | `01-core/03c-rendering-scene.md` | `duct_scene_renderer` | **v0 当前：** `duct_core`, `duct_rhi`, `duct_frame_graph`, `duct_gpu_bridge`, `duct_gpu_upload`, `duct_ecs`, `duct_resource`, `duct_scene`<br>**完整规划：** `duct_rhi`, `duct_gpu_bridge`, `duct_ecs`, `duct_serialization`, `duct_resource`, `duct_scene` | PBR、GPU Culling、Lighting、Visibility Buffer。v1 已落地 RenderCameraSystem + RenderLightingSystem + SceneFrameUniforms + opaque direct-light PBR shader + GpuMeshCache/GpuTextureCache/GpuMaterialCache + SceneRenderer；application-owned `ScenePreviewRenderPath` 承担 sample scene wiring，并将 scene pass 输出到 HDR SceneColor 后调用 `duct_postprocess` tonemap 到 swapchain。Scene Renderer 不拥有 app/bootstrap/postprocess 状态 |
| 13 | Physics | L6 | `02-systems/07-physics.md` | `duct_physics` | `duct_ecs`, `duct_scene`, `duct_core` | Jolt Physics、RigidBody、Collider |
| 14 | Animation | L6 | `02-systems/08-animation.md` | `duct_animation` | `duct_ecs`, `duct_rhi`, `duct_resource` | 骨骼动画、BlendTree、GPU Skinning |
| 15 | Camera | L6 | `02-systems/24-camera.md` | `duct_camera` | `duct_core`, `duct_ecs`, `duct_scene` | FPS/TPS/Orbit/Cinemachine、Blending；当前 v0 写入 `scene::SceneCameraView`，不依赖 Scene Renderer |
| 16 | Save | L6 | `02-systems/25-save-system.md` | `duct_save` | `duct_ecs`, `duct_serialization`, `duct_resource` | World 快照、Checkpoint、版本迁移 |
| 17 | Audio | L7 | `02-systems/09-audio.md` | `duct_audio` | `duct_ecs`, `duct_resource`, `duct_scene` | miniaudio 3D Spatial、Streaming |
| 18 | Weather | L7 | `03-world/31-weather.md` | `duct_weather` | `duct_core`, `duct_rhi`, `duct_ecs`, `duct_resource` | Sky/atmosphere, volumetric clouds, precipitation, wind, weather transitions |
| 19 | Terrain | L7 | `03-world/17-terrain.md` | `duct_terrain` | `duct_rhi`, `duct_ecs`, `duct_scene`, `duct_resource` | Heightfield、CDLOD、材质层、植被；天气为运行时集成输入，不是硬 target 依赖 |
| 20 | Ocean | L7 | `03-world/18-ocean.md` | `duct_ocean` | `duct_rhi`, `duct_scene`, `duct_terrain` | FFT Tessendorf、Cascades、Foam；天气为运行时集成输入，不是硬 target 依赖 |
| 21 | PCG | L7 | `03-world/19-pcg.md` | `duct_pcg` | `duct_ecs`, `duct_scene`, `duct_resource`, `duct_terrain` | Node Graph、Noise、Roads、Dungeons |
| 22 | AI/Navigation | L7 | `03-world/23-ai-navigation.md` | `duct_ai` | `duct_ecs`, `duct_scene`, `duct_physics` | NavMesh、Behavior Tree、Perception |
| 23 | Scripting | L8 | `04-editor/10-scripting.md` | `duct_scripting` | `duct_ecs`, `duct_core` | Lua + sol2、ECS Binding、Hot Reload |
| 24 | Runtime UI | L9 | `02-systems/13-runtime-ui.md` | `duct_runtime_ui` | `duct_rhi`, `duct_ecs` | ImGui Runtime UI、HUD、Menus |
| 25 | Blueprint | L10 | `04-editor/21-blueprint.md` | `duct_blueprint` | `duct_ecs`, `duct_scripting`, `duct_serialization` | Visual Scripting VM、Event Graph |
| 26 | Material Editor | L10 | `04-editor/20-material-editor.md` | `duct_material_editor` | `duct_scene_renderer`, `duct_rhi`, `duct_ecs`, `duct_resource`, `duct_serialization` | Node Graph → GLSL → SPIR-V |
| 27 | Editor | L11 | `04-editor/11-editor.md` | `duct_editor_core` (planned library) | `duct_scene_renderer`, `duct_ecs`, `duct_scene`, `duct_resource`, `duct_scripting` | ImGui Docking、Panels、Undo/Redo |
| 28 | Sequencer | L11 | `04-editor/22-sequencer.md` | `duct_sequencer` | `duct_ecs`, `duct_camera`, `duct_animation`, `duct_audio`, `duct_scripting` | Timeline、Tracks、Keyframes |
| 29 | Networking | L12 | `05-infrastructure/26-networking.md` | `duct_networking` | `duct_ecs`, `duct_serialization` | Dedicated Server、Replication、RPC |
| 30 | Localization | L12 | `05-infrastructure/27-localization.md` | `duct_localization` | `duct_resource`, `duct_runtime_ui` | String Tables、Fallback Chain |
| 31 | Debugging | L12 | `05-infrastructure/30-debugging.md` | `duct_debug` | `duct_core`, `duct_rhi`, `duct_runtime_ui`, `duct_platform` | Console、CVar、Debug Draw、Crash Reporter |
| 32 | Application | L12 | `05-infrastructure/12-application.md` | `duct_application` | All L0–L11 | Game Loop、Lifecycle、Module Registry |

### 仅文档模块（无 CMake Target）

| 模块 | 文档 | 说明 |
|------|------|------|
| Error Policy | `05-infrastructure/error-policy.md` | 统一 Result\<T\>/Fatal/Assert 错误处理规范，所有模块遵循但不产生编译目标 |
| Threading Model | `05-infrastructure/threading-model.md` | 全局线程/所有权矩阵、同步原语、Game Loop 时序，规范文档 |
| GPU Feature Profile | `05-infrastructure/gpu-feature-profile.md` | 最低 GPU 要求、Vulkan 必需特性、VRAM 预算，规范文档 |

### 可执行文件 Target

| Target | 编译宏 | 当前链接 | Phase 2+ 链接契约 | 说明 |
|--------|--------|----------|-------------------|------|
| `duct_runtime` | `DUCT_RUNTIME` | `duct_application` | `duct_application`（运行时模块，不包含 `duct_editor_core`, `duct_material_editor`, `duct_sequencer`, `duct_blueprint`） | 纯运行时（发布用） |
| `duct_editor` | `DUCT_EDITOR` | `duct_core`, `duct_platform`, `duct_rhi` | `duct_application` + `duct_editor_core` + editor-only modules | 当前是最小 shell；完整编辑器入口后续接入 Application |
| `duct_headless` | `DUCT_HEADLESS` | Planned | `duct_application`；运行时根据 `DUCT_HEADLESS_RENDER` 选择是否初始化渲染栈 | 无窗口模式，用于服务器、CLI 和 CI 黄金图像测试 |

## 2. 直接依赖清单

下表列出每个模块的**直接**依赖。传递依赖不重复标记；未实现 target 保持规划契约，落地时必须按此清单创建 CMake 依赖。

| 模块 | 直接依赖 |
|------|----------|
| Platform (L0) | Core（仅基础类型/错误处理/日志）、SDL3 |
| Core Foundation (L1) | 外部库（按功能可选：Tracy、zstd、fmt 等）；无内部 engine target |
| Rendering RHI (L2a) | `duct_rhi`: Core；`duct_rhi_vulkan`: RHI、Platform、Vulkan；`duct_frame_graph`: RHI |
| GPU Resource Bridge (L2b) | Core、RHI |
| GPU Upload (L2b) | Core、Resource、GPU Bridge、RHI |
| ECS (L3) | Core |
| Serialization (L3) | Core |
| Resource (L4) | **v0 当前：** Core<br>**完整规划：** Core、ECS、GPU Bridge、Serialization |
| Post-Processing (L4) | Core、RHI、Frame Graph |
| Scene (L5) | ECS、Serialization、Resource |
| VFX (L5) | RHI、GPU Bridge、ECS、Resource、Scene |
| Scene Renderer (L5) | **v0 当前：** Core、RHI、Frame Graph、GPU Bridge、GPU Upload、ECS、Resource、Scene<br>**完整规划：** RHI、GPU Bridge、ECS、Serialization、Resource、Scene |
| Physics (L6) | Core、ECS、Scene |
| Animation (L6) | ECS、RHI、Resource |
| Camera (L6) | Core、ECS、Scene |
| Save (L6) | ECS、Serialization、Resource |
| Audio (L7) | ECS、Resource、Scene |
| Weather (L7) | Core、RHI、ECS、Resource |
| Terrain (L7) | RHI、ECS、Scene、Resource |
| Ocean (L7) | RHI、Scene、Terrain |
| PCG (L7) | ECS、Scene、Resource、Terrain |
| AI/Navigation (L7) | ECS、Scene、Physics |
| Scripting (L8) | Core、ECS |
| Runtime UI (L9) | RHI、ECS |
| Blueprint (L10) | ECS、Scripting、Serialization |
| Material Editor (L10) | Scene Renderer、RHI、ECS、Resource、Serialization |
| Editor (L11) | Scene Renderer、ECS、Scene、Resource、Scripting |
| Sequencer (L11) | ECS、Camera、Animation、Audio、Scripting |
| Networking (L12) | ECS、Serialization |
| Localization (L12) | Resource、Runtime UI |
| Debugging (L12) | Core、RHI、Runtime UI、Platform |
| Application (L12) | 当前：Core、Platform、RHI、RHI Vulkan backend、Frame Graph、GPU Bridge、GPU Upload、ECS、Resource、Scene、Camera、Scene Renderer、Post-Processing。Phase 2+：All L0–L11 modules |

### 依赖关键规则

| 规则 | 说明 |
|------|------|
| **Scene ↛ Scene Renderer** | Scene (L5) 不依赖 Scene Renderer (L5)。两者同层，单向依赖：Scene 写入 VisibilityState，Renderer 通过 ECS Query 只读消费。数据流单向：Scene → Renderer。与 L3 的 ECS/Serialization 同层关系一致 |
| **ECS ↛ Serialization** | ECS (L3) 不依赖 Serialization (L3)。两者通过 Core Foundation 的 TypeRegistry 解耦——ECS 注册 Component 类型信息，Serialization 读取类型信息实现序列化。同层松耦合 |
| **Serialization ↛ Resource** | Serialization (L3) 不直接依赖 Resource (L4)。`AssetId` 下沉到 Core；`ResourceRef<T>` 的反射映射由 Scene 层桥接，不引入 Serialization→Resource 编译期依赖 |
| **RHI 不依赖 ECS/Resource/Scene** | `duct_rhi` (L2a) 只依赖 Core，不依赖 ECS、Resource、Scene 或 concrete backend；`duct_rhi_vulkan` 作为 backend target 依赖 Platform 和 Vulkan。 |
| **GPU Bridge 不依赖 ECS** | GPU Bridge (L2b) 依赖 Core + RHI，不依赖 ECS/Resource/Scene。L2 层完全独立于 L3 |
| **Platform/Core 启动边界** | 当前 CMake 中 `duct_platform` 依赖 `duct_core` 以复用 Result/Log/Assert。该例外只允许基础类型复用，不允许 Platform 调用 RHI、ECS、Resource 或更高层功能 |
| **无功能层 L(n) → L(n+1) 依赖** | 除上述 Platform/Core 启动边界外，任何功能模块不依赖更高层模块。上层依赖下层，严格单向 |
| **PostProcess 不依赖 Scene Renderer** | Post-Processing (L4) 依赖 RHI + Frame Graph，不耦合 Scene Renderer。作为独立 Frame Graph Pass 组实现，由上层 render path 组合 SceneColor 输入与 swapchain 输出 |
| **Weather 消费关系不是 target 依赖** | Weather 写入天气/环境状态；Terrain、Ocean、VFX、Scene Renderer 等读取这些数据或由上层调度接收参数。除非共享类型被下沉到 ECS/Scene/Resource，否则消费者不得为了读取天气参数直接反向扩大 `duct_weather` 的硬依赖面 |

---

## 3. CMake target_link_libraries 树

```cmake
# ═══════════════════════════════════════════
# L0–L1: Foundation
# ═══════════════════════════════════════════
# duct_core: 无内部 engine target 依赖
target_link_libraries(duct_platform PUBLIC duct_core SDL3::SDL3)

# ═══════════════════════════════════════════
# L2: Rendering Infrastructure
# ═══════════════════════════════════════════
target_link_libraries(duct_rhi PUBLIC duct_core)
target_link_libraries(duct_rhi_vulkan PUBLIC duct_rhi duct_platform Vulkan::Vulkan)
target_link_libraries(duct_frame_graph PUBLIC duct_core duct_rhi)
target_link_libraries(duct_gpu_bridge PUBLIC duct_core duct_rhi)
target_link_libraries(duct_gpu_upload PUBLIC duct_core duct_resource duct_gpu_bridge duct_rhi)

# ═══════════════════════════════════════════
# L3: ECS & Serialization (互不依赖)
# ═══════════════════════════════════════════
target_link_libraries(duct_ecs PUBLIC duct_core)
target_link_libraries(duct_serialization PUBLIC duct_core)

# ═══════════════════════════════════════════
# L4: Resource & Post-Processing
# ═══════════════════════════════════════════
target_link_libraries(duct_resource PUBLIC duct_core)  # v0: CPU-only core; Phase 3+ 扩展: duct_ecs duct_gpu_bridge duct_serialization
target_link_libraries(duct_postprocess PUBLIC duct_core duct_rhi duct_frame_graph)

# ═══════════════════════════════════════════
# L5: Scene, VFX & Scene Renderer
# ═══════════════════════════════════════════
target_link_libraries(duct_scene PUBLIC duct_ecs duct_serialization duct_resource)
target_link_libraries(duct_vfx PUBLIC duct_rhi duct_gpu_bridge duct_ecs duct_resource duct_scene)
target_link_libraries(duct_scene_renderer PUBLIC
    duct_core duct_rhi duct_frame_graph duct_gpu_bridge duct_gpu_upload
    duct_ecs duct_resource duct_scene
)

# ═══════════════════════════════════════════
# L6: Physics, Animation, Camera, Save
# ═══════════════════════════════════════════
target_link_libraries(duct_physics PUBLIC duct_ecs duct_scene duct_core)
target_link_libraries(duct_animation PUBLIC duct_ecs duct_rhi duct_resource)
target_link_libraries(duct_camera PUBLIC duct_core duct_ecs duct_scene)
target_link_libraries(duct_save PUBLIC duct_ecs duct_serialization duct_resource)

# ═══════════════════════════════════════════
# L7: Audio, World Building
# ═══════════════════════════════════════════
target_link_libraries(duct_audio PUBLIC duct_ecs duct_resource duct_scene)
target_link_libraries(duct_weather PUBLIC duct_core duct_rhi duct_ecs duct_resource)
target_link_libraries(duct_terrain PUBLIC duct_rhi duct_ecs duct_scene duct_resource)
target_link_libraries(duct_ocean PUBLIC duct_rhi duct_scene duct_terrain)
target_link_libraries(duct_pcg PUBLIC duct_ecs duct_scene duct_resource duct_terrain)
target_link_libraries(duct_ai PUBLIC duct_ecs duct_scene duct_physics)

# ═══════════════════════════════════════════
# L8–L9: Scripting & Runtime UI
# ═══════════════════════════════════════════
target_link_libraries(duct_scripting PUBLIC duct_ecs duct_core)
target_link_libraries(duct_runtime_ui PUBLIC duct_rhi duct_ecs)

# ═══════════════════════════════════════════
# L10: Blueprint & Material Editor
# ═══════════════════════════════════════════
target_link_libraries(duct_blueprint PUBLIC duct_ecs duct_scripting duct_serialization)
target_link_libraries(duct_material_editor PUBLIC duct_scene_renderer duct_rhi duct_ecs duct_resource duct_serialization)

# ═══════════════════════════════════════════
# L11: Editor & Sequencer
# ═══════════════════════════════════════════
target_link_libraries(duct_editor_core PUBLIC duct_scene_renderer duct_ecs duct_scene duct_resource duct_scripting)
target_link_libraries(duct_sequencer PUBLIC duct_ecs duct_camera duct_animation duct_audio duct_scripting)

# ═══════════════════════════════════════════
# L12: Infrastructure
# ═══════════════════════════════════════════
target_link_libraries(duct_networking PUBLIC duct_ecs duct_serialization)
target_link_libraries(duct_localization PUBLIC duct_resource duct_runtime_ui)
target_link_libraries(duct_debug PUBLIC duct_core duct_rhi duct_runtime_ui duct_platform)
target_link_libraries(duct_application PUBLIC
    duct_core duct_platform duct_rhi duct_rhi_vulkan duct_frame_graph
    duct_gpu_bridge duct_gpu_upload duct_ecs duct_resource duct_scene
    duct_camera duct_scene_renderer
)

# ═══════════════════════════════════════════
# Executable Targets
# ═══════════════════════════════════════════
target_link_libraries(duct_runtime PRIVATE duct_application)       # DUCT_RUNTIME
target_link_libraries(duct_editor PRIVATE duct_application duct_editor_core) # DUCT_EDITOR (Phase 2+)
target_link_libraries(duct_headless PRIVATE duct_application)      # DUCT_HEADLESS (planned)
```

### 传递依赖验证

| 模块 | 直接依赖 | 传递获得（无需显式声明） |
|------|---------|----------------------|
| `duct_platform` | `duct_core`, `SDL3::SDL3` | — |
| `duct_rhi` | `duct_core` | — |
| `duct_rhi_vulkan` | `duct_rhi`, `duct_platform`, `Vulkan::Vulkan` | `duct_core`, `SDL3::SDL3` |
| `duct_frame_graph` | `duct_core`, `duct_rhi` | — |
| `duct_gpu_bridge` | `duct_core`, `duct_rhi` | — |
| `duct_ecs` | `duct_core` | — |
| `duct_serialization` | `duct_core` | — |
| `duct_resource` | **v0:** `duct_core`<br>**完整规划:** `duct_core`, `duct_ecs`, `duct_gpu_bridge`, `duct_serialization` | —（v0 仅 Core 传递，无额外传递） |
| `duct_scene_renderer` | **v0:** `duct_core`, `duct_rhi`, `duct_frame_graph`, `duct_gpu_bridge`, `duct_gpu_upload`, `duct_ecs`, `duct_resource`, `duct_scene`<br>**完整规划:** `duct_rhi`, `duct_gpu_bridge`, `duct_ecs`, `duct_serialization`, `duct_resource`, `duct_scene` | **v0:** `duct_serialization`（经当前 `duct_scene` 传递） |
| `duct_scene` | `duct_ecs`, `duct_serialization`, `duct_resource` | `duct_core` |
| `duct_vfx` | `duct_rhi`, `duct_gpu_bridge`, `duct_ecs`, `duct_resource`, `duct_scene` | `duct_core`, `duct_platform`, `duct_serialization` |

---

## 4. 初始化顺序验证

初始化顺序来自 `12-application.md` 的 `Engine::Init()` 流程。验证规则：**每个模块的所有直接依赖必须在该模块之前初始化**。

| # | 模块 | 直接依赖 | 依赖的初始化序号 | 满足? |
|---|------|---------|----------------|:-----:|
| 1 | Log (Core) | — | — | ✓ |
| 2 | Config/CVar (Core) | Log | 1 | ✓ |
| 3 | Platform | Log, Config | 1, 2 | ✓ |
| 4 | JobSystem (Core) | Log | 1 | ✓ |
| 5 | VFS (Core) | Log, Platform | 1, 3 | ✓ |
| 6 | TypeRegistry (Core) | Log | 1 | ✓ |
| 7 | RHI | Core, Platform | 1-6, 3 | ✓ |
| 8 | GPU Resource Bridge | Core, RHI | 1-7 | ✓ |
| 9 | ECS | Core (TypeRegistry, JobSystem, Memory) | 4, 6 | ✓ |
| 10 | Serialization | Core (TypeRegistry, VFS) | 5, 6 | ✓ |
| 11 | Resource | **v0:** Core (VFS)<br>**完整规划:** Core、ECS、GPU Bridge、Serialization | **v0:** 5<br>**完整规划:** 5, 9, 8, 10 | ✓（v0 仅需 VFS 就绪） |
| 12 | GPU Upload | Core, Resource, GPU Bridge, RHI | 1-6, 11, 8, 7 | ✓ |
| 13 | Scene | ECS, Serialization, Resource | 9, 10, 11 | ✓ |
| 14 | Scene Renderer | RHI, GPU Bridge, ECS, Serialization, Resource, Scene | 7, 8, 9, 10, 11, 13 | ✓ |
| 15 | Post-Processing | RHI | 7 | ✓ |
| 16 | VFX | RHI, GPU Bridge, ECS, Resource, Scene | 7, 8, 9, 11, 13 | ✓ |
| 17 | Physics | Core, ECS, Scene | 5, 9, 13 | ✓ |
| 18 | Animation | ECS, RHI, Resource | 9, 7, 11 | ✓ |
| 19 | Camera | ECS, Scene, RHI | 9, 13, 7 | ✓ |
| 20 | Save | ECS, Serialization, Resource | 9, 10, 11 | ✓ |
| 21 | Audio | ECS, Resource, Scene | 9, 11, 13 | ✓ |
| 22 | Weather | Core, RHI, ECS, Resource | 5, 7, 9, 11 | ✓ |
| 23 | Terrain | RHI, ECS, Scene, Resource | 7, 9, 13, 11 | ✓ |
| 24 | Ocean | RHI, Scene, Terrain | 7, 13, 23 | ✓ |
| 25 | PCG | ECS, Scene, Resource, Terrain | 9, 13, 11, 23 | ✓ |
| 26 | AI/Nav | ECS, Scene, Physics | 9, 13, 17 | ✓ |
| 27 | Scripting | ECS, Core | 9, 5 | ✓ |
| 28 | Runtime UI | RHI, ECS | 7, 9 | ✓ |
| 29 | Blueprint | ECS, Scripting, Serialization | 9, 27, 10 | ✓ |
| 30 | Material Editor | Scene Renderer, RHI, ECS, Resource, Serialization | 14, 7, 9, 11, 10 | ✓ |
| 31 | Editor | Scene Renderer, ECS, Scene, Resource, Scripting | 14, 9, 13, 11, 27 | ✓ |
| 32 | Sequencer | ECS, Camera, Animation, Audio, Scripting | 9, 19, 18, 21, 27 | ✓ |
| 33 | Networking | ECS, Serialization | 9, 10 | ✓ |
| 34 | Localization | Resource, Runtime UI | 11, 28 | ✓ |
| 35 | Debugging | Core, RHI, Runtime UI, Platform | 5, 7, 28, 3 | ✓ |
| 36 | Application | All L0–L11 | All above | ✓ |

### 关键初始化约束验证

| 约束 | 要求 | 实际序号 | 满足? |
|------|------|---------|:-----:|
| RHI before GPU Bridge | RHI < GPUB | #7 < #8 | ✓ |
| ECS before Resource | ECS < Res | #9 < #11 | ✓ |
| ECS before Scene Renderer | ECS < ScnR | #9 < #14 | ✓ |
| Scene before Scene Renderer | Scene < ScnR | #13 < #14 | ✓ |
| RHI ∥ ECS (互不依赖) | 顺序无关 | #7, #9 | ✓ |
| GPU Bridge before Resource | GPUB < Res | #8 < #11 | ✓ |
| GPU Upload after Resource + GPU Bridge + RHI | Res, GPUB, RHI < GpuUp | #11, #8, #7 < #12 | ✓ |
| Weather state before consumer update phases | Runtime scheduling constraint | Weather update must run before Terrain/Ocean/VFX passes that consume weather state | ✓ |
| Scene Renderer after ECS + Resource + Scene | ECS, Res, Scene < ScnR | #9, #11, #13 < #14 | ✓ |
| PostProcess after RHI only | RHI < PP | #7 < #15 | ✓ |
| VFX after RHI + ECS + Resource + Scene | All < VFX | #7, #9, #11, #13 < #16 | ✓ |

---

## 5. 关闭顺序

关闭顺序 = 初始化顺序的严格逆序，加上 GPU 安全协议。原则：**依赖的上层先关，被依赖的下层后关**。

### GPU 安全关闭协议

关闭渲染相关模块时必须遵守以下顺序，确保 GPU 不会访问已释放的资源：

```
1. 停止接受新帧（Application::StopFrameLoop）
2. SceneRenderer::Shutdown()          ← 释放渲染 Pass、GPU 场景数据
3. 释放 GpuMeshBuffers 持有者          ← 调用 DestroyMeshBuffers() 销毁 RHI Buffer
4. Resources::Flush()                 ← 等待所有异步加载完成
5. RHI::WaitIdle()                    ← GPU Fence，确保 GPU 完成
6. Resources 释放 GPU handles         ← 纹理、Buffer 归还
7. GPUResourceBridge::Drain() + Shutdown()  ← 延迟删除队列排空
8. RHI::Shutdown()                    ← Vulkan Device 销毁
```

### 完整关闭顺序

| # | 模块 | 说明 |
|---|------|------|
| 1 | Application | 顶层粘合层，停止帧循环 |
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
| 13 | Ocean | 海洋 GPU 资源释放 |
| 14 | Terrain | 地形 GPU 资源释放 |
| 15 | Audio | miniaudio 关闭 |
| 16 | Weather | ECS 单例 WeatherState 释放（CPU，无 GPU 资源） |
| 17 | Save | 存档系统关闭 |
| 18 | Camera | 相机系统关闭 |
| 19 | Animation | 动画 GPU 资源释放 |
| 20 | Physics | Jolt Physics 关闭 |
| 21 | VFX | 粒子 GPU 缓冲区释放 |
| 22 | **Scene Renderer** | **渲染 Pass 销毁、GPU 场景数据释放** |
| 23 | Post-Processing | 后处理资源释放 |
| 24 | **GPU mesh buffer owners** | **调用 `DestroyMeshBuffers()` 释放 `GpuMeshBuffers` 中的 RHI Buffer；`duct_gpu_upload` 本身无全局 Shutdown** |
| 25 | **Resources::Flush()** | **等待所有异步加载完成** |
| 26 | **RHI::WaitIdle()** | **GPU Fence — 确保 GPU 完成所有工作** |
| 27 | **Resources 释放 GPU handles** | **纹理、Buffer 归还 GPU Bridge** |
| 28 | **GPUResourceBridge::Drain() + Shutdown()** | **延迟删除队列排空 → 描述符回收 → Bindless 表销毁** |
| 29 | **RHI::Shutdown()** | **Vulkan Device 销毁、Swapchain 销毁** |
| 30 | Scene | 场景数据释放（纯 CPU，GPU 已关） |
| 31 | Resource | 资源注册表清空 |
| 32 | Serialization | 反射表释放 |
| 33 | ECS | World 销毁、Storage 释放 |
| 34 | VFS | 挂载点卸载 |
| 35 | JobSystem | Worker 线程终止 |
| 36 | Platform | 窗口销毁 + SDL_Quit() |
| 37 | Config/CVar | 配置持久化 |
| 38 | Log | 日志系统最后关闭（确保关闭过程可记录） |

> **GPU 安全要点**：步骤 22–29 是 GPU 安全关闭的核心区间。Scene Renderer 以及任何持有 `GpuMeshBuffers` 的 renderer/cache 必须在 RHI::WaitIdle() 之前释放 GPU Buffer；`duct_gpu_upload` 只提供显式销毁函数，不拥有全局生命周期。GPUResourceBridge 必须在 RHI::Shutdown() 之前排空延迟删除队列（否则 Vulkan 对象泄漏）。Resources 释放 GPU handles 必须在 GPUResourceBridge::Drain() 之前（否则 Bridge 持有已释放资源的描述符）。

---

## 6. 新增模块注册（自上次 audit）

| 模块 | 文档 | CMake Target | Layer | 原因 |
|------|------|-------------|-------|------|
| GPU Upload | `01-core/03b-gpu-resource-bridge.md` | `duct_gpu_upload` | L2b | CPU-resource to GPU buffer upload glue 已落地；当前支持 `MeshResource` 上传为 `GpuMeshBuffers`，依赖 `duct_resource`、`duct_gpu_bridge`、`duct_rhi`，但不把 Resource 依赖引入 `duct_gpu_bridge` |
| Scene | `02-systems/05-scene-world.md` | `duct_scene` | L5 | Scene v0 代码 target 已落地，提供 Transform/Hierarchy/Name/Tag 组件、SceneWorld 门面、ComputeWorldTransforms、SceneSerializer；当前直接依赖 `duct_ecs` + `duct_serialization`（用于 Transform 反射/二进制场景序列化），通过传递依赖获得 `duct_core` |
| VFX | `02-systems/vfx-particles.md` | `duct_vfx` | L5 | GPU Compute 粒子系统，填补特效能力空白。独立 target，依赖 RHI + GPU Bridge + ECS + Resource + Scene |
| Post-Processing | `02-systems/16-post-processing.md` | `duct_postprocess` | L4 | 独立 target（依赖 RHI + Frame Graph），不耦合 Scene Renderer。后处理 Pass 作为 Frame Graph 独立 Pass 组 |
| Weather | `03-world/31-weather.md` | `duct_weather` | L7 | 天气/天空/风场数据生产者，依赖 Core/RHI/ECS/Resource；Terrain/Ocean 等通过运行时集成数据消费，不强制形成 target 依赖 |
| Asset Database | `02-systems/06-resource.md` | `duct_asset_database` | Tool | 工具侧项目资产数据库 JSON parse/write 与稳定 AssetId 分配，按项目相对 `(sourcePath, kind, slot, outputPath)` 复用 GUID，避免机器绝对路径和不同输出工件共享同一 AssetId。依赖 `duct_resource` + `nlohmann_json::nlohmann_json` (PRIVATE)。runtime 不链接此 target |
| Asset Importer (core) | `02-systems/06-resource.md` | `duct_asset_importer_core` | Tool | 离线 mesh/material/texture 导入器核心（Assimp + importer-private stb 后端），ImportMesh() → MeshResource + material/texture sidecar bytes，并通过 `duct_asset_database` 获取 project-stable AssetId。依赖 `duct_core` + `duct_resource` + `duct_asset_database` + `assimp::assimp` (PRIVATE) + `Stb_INCLUDE_DIR` (PRIVATE)。Assimp/stb/nlohmann-json 仅限离线工具，不链接运行时 |
| Asset Importer (CLI) | `02-systems/06-resource.md` | `duct_asset_importer` | Tool | 离线 CLI 工具，`.gltf`/`.glb` + `--asset-db` → `.ductmesh` + `.ductmaterial` + external albedo `.ducttexture` sidecars + `.ductmanifest` v2。依赖 `duct_asset_importer_core` + `duct_asset_manifest_io` |
| Asset Manifest IO | `02-systems/06-resource.md` | `duct_asset_manifest_io` | Tool | 工具侧 `.ductmanifest` JSON parse/write/load-and-mount convenience（`ParseManifestFromJson` / `WriteManifestToJson` / `LoadAndMountManifest`），依赖 `duct_resource` + `nlohmann_json::nlohmann_json` (PRIVATE)。nlohmann-json 仅限此 target，不泄露到 engine/ 或 importer core；runtime 不链接此 target |

### 新增仅文档模块

| 模块 | 文档 | 原因 |
|------|------|------|
| Error Policy | `05-infrastructure/error-policy.md` | 统一错误处理规范，所有模块遵循但不产生编译目标 |
| Threading Model | `05-infrastructure/threading-model.md` | 全局线程/所有权矩阵，规范文档 |
| GPU Feature Profile | `05-infrastructure/gpu-feature-profile.md` | 最低 GPU 要求、Vulkan 必需特性，规范文档 |
| Module Registry | `05-infrastructure/module-registry.md` | 模块/target/初始化顺序注册表，规范文档 |

---

## 7. 废弃模块

| 旧名称 | 旧 Layer | 新名称 | 新 Layer | 原因 |
|--------|---------|--------|---------|------|
| `duct_renderer` | L2 (单体) | `duct_rhi` + `duct_rhi_vulkan` + `duct_frame_graph` + `duct_gpu_bridge` + `duct_scene_renderer` + `duct_postprocess` | L2a + backend + L2a + L2b + L5 + L4 | **依赖环修复**：原单体 Renderer 依赖 ECS (L3) 和 Resource (L4)，违反 L2→L3/L4 层级规则。拆分后 `duct_rhi` 只依赖 Core，`duct_rhi_vulkan` 持有 Platform/Vulkan backend 实现，Frame Graph 依赖 RHI，GPU Bridge 依赖 Core+RHI，Scene Renderer 正确依赖 L2a+L2b+L3+L4，PostProcess 仅依赖 RHI + Frame Graph |

### 拆分对照表

| 原 `duct_renderer` 子系统 | 新归属 | CMake Target | 说明 |
|--------------------------|--------|-------------|------|
| RHI (RHIDevice, RHIBuffer, RHITexture, ...) | L2a Rendering RHI | `duct_rhi` | Vulkan 抽象层，不依赖 ECS |
| Frame Graph (编译、执行、别名) | L2a Rendering RHI | `duct_frame_graph` | 帧编排核心，不依赖 ECS |
| Shader System (编译、反射、热重载) | L2a Rendering RHI | `duct_rhi` | Shader 管线，不依赖 ECS |
| Descriptor Allocator | L2b GPU Resource Bridge | `duct_gpu_bridge` | 池化描述符分配 |
| Pipeline Cache | L2b GPU Resource Bridge | `duct_gpu_bridge` | PSO 缓存持久化 |
| Upload Ring Buffer | L2b GPU Resource Bridge | `duct_gpu_bridge` | 异步 Staging 传输 |
| Bindless Manager | L2b GPU Resource Bridge | `duct_gpu_bridge` | 全局纹理索引表 |
| GPU Memory Tracker | L2b GPU Resource Bridge | `duct_gpu_bridge` | VMA 预算管理 |
| PBR Material System | L5 Scene Renderer | `duct_scene_renderer` | 材质模板、实例管理 |
| GPU-Driven Pipeline (VisBuffer, Mesh Shading) | L5 Scene Renderer | `duct_scene_renderer` | GPU Culling、间接绘制 |
| Lighting (CSM, IBL, Probes, Atmosphere) | L5 Scene Renderer | `duct_scene_renderer` | 光照计算 |
| Shadow Atlas | L5 Scene Renderer | `duct_scene_renderer` | 阴影贴图打包 |
| Bloom, TAA, DOF, SSAO, SSR, Tonemapping | L4 Post-Processing | `duct_postprocess` | 独立 target，依赖 RHI + Frame Graph |

---

## 变更追踪

| 日期 | 变更 | 说明 |
|------|------|------|
| 2026-05-07 | Batch 12 Resource Manifest Consumption/Loading v0 落地 | `duct_resource` 新增 `ManifestMountDesc`/`ManifestMountedAsset`/`ManifestMountedDependency`/`ManifestMountResult`、`MountAssetManifest()`、`resource_load_request.h`（`ResourceLoadRequest` + `LoadResourceNow<T>()`）；`duct_asset_manifest_io` 新增 tool/editor/dev-only `LoadAndMountManifest()`，runtime 仍不链接 JSON manifest IO |
| 2026-05-13 | Resource identity corrected to project-stable GUID route | `duct_core` 新增 `Guid` parse/format/v4 generation，`AssetId` 成为 GUID 语义别名；新增 `duct_asset_database` 工具 target；`duct_asset_importer` 改为必须传入 `--asset-db` 并输出 `.ductmanifest` v2 canonical UUID，删除 imported-output path-hash ID 路线 |
| 2026-05-06 | Batch 11 Asset Manifest v0 落地 | `duct_resource` 新增 `AssetManifest`（`ManifestEntry`/`ManifestDependency`）+ `ValidateAssetManifest()` + `RegisterManifestAssets()`；`duct_asset_manifest_io` 新增（`ParseManifestFromJson`/`WriteManifestToJson`，PRIVATE `nlohmann_json`）；`duct_asset_importer` 自动输出 `.ductmanifest` JSON 文件（AssetId/kind/slot/dependencies），复用 preflight/temp-file/finalize 写入流程；include boundary checker 强制执行 nlohmann-json 仅限工具侧 manifest/database implementation，不允许进入 engine/runtime/editor/tests |
| 2026-05-25 | Batch 24 Scene Renderer PBR Lighting v1 落地 | `duct_scene` 新增 `DirectionalLight` 纯数据组件与 SceneSerializer v3；`duct_scene_renderer` 新增 `RenderLightingSystem`、`RenderLightingData`、`SceneFrameUniforms`，shader 升级为 opaque direct-light PBR v1（albedo/normal/ORM/emissive + 单 directional light）。当前明确不包含 IBL、阴影、HDR/tonemapping、post-processing、bindless 或 alpha |
| 2026-05-06 | Batch 10BC Texture/Material Asset Pipeline v0 落地 | `duct_resource` 新增 `.ducttexture` / `.ductmaterial` v0 二进制读写；`duct_asset_importer_core` 增加 importer-private stb 解码、material/texture sidecar 输出；CLI 使用多文件 preflight + `.tmp` finalize/cleanup |
| 2026-05-05 | Batch 10 Scene Textured Material v0 落地 | `duct_scene_renderer` 接入 frame UBO、material UBO、albedo combined image sampler、`GpuTextureCache`、`GpuMaterialCache` 和 per-draw material descriptor set；shader 从硬编码颜色改为 `baseColorFactor * albedoTexture`。当前仍为 opaque v0，不新增 `.ducttexture`/`.ductmaterial` 格式，不接入 serialization 或 bindless |
| 2026-05-10 | Application/rendering boundary closure | `SceneRenderPath` 从 `duct_scene_renderer` 移出并由 `engine/application/scene_preview_render_path.*` 接管；`duct_application` 拥有 EngineContext、GPUResourceBridge、ResourceRegistry、World、SceneWorld、CameraSystem 与 app-level RenderPath；`duct_rhi_vulkan` 从 `duct_rhi` 拆出 concrete Vulkan backend target。 |
| 2026-05-04 | Batch 7 Scene Renderer v0 落地 | 新增 `duct_scene_renderer`（当时包含 SceneRenderPath、RenderCameraSystem、GpuMeshCache、SceneRenderer），接入 RHI indexed draw / push constants、programmatic mesh scene、`rendering.mode = "scene"`、默认禁用的 scene renderer GPU/window integration test。2026-05-10 起 SceneRenderPath 已迁出到 application。 |
| 2026-05-04 | Batch 8 Asset Importer v0 落地 | 新增 `duct_asset_importer_core`（STATIC，Assimp 后端 Private Link，ImportMesh() → MeshResource）和 `duct_asset_importer`（CLI executable）。`.ductmesh` v0 二进制格式落地（WriteMeshToBytes/LoadFromBytes），`.gltf`/`.glb` import → `.ductmesh` write → LoadFromBytes roundtrip 已验证。当前 `ctest --preset debug-nmake -N` 注册 127 个 CTest entries，120 个默认启用，7 个 GPU/window integration 测试默认 disabled |
| 2026-05-04 | GPU Upload v0 落地 | `duct_gpu_upload` 新增，Layer L2b：CPU-resource to GPU buffer upload glue（MeshResource → GpuMeshBuffers）。依赖 `duct_core`、`duct_resource`、`duct_gpu_bridge`、`duct_rhi`。提供 `GpuMeshBuffers`、`ValidateMeshForUpload`、`UploadMeshBuffers`、`DestroyMeshBuffers` |
| 2026-05-03 | Scene 新增 Resource 依赖 | `duct_scene` 新增 `duct_resource` 依赖，支持 MeshRenderer component 持有 ResourceHandle\<MeshResource\> 和 ResourceHandle\<MaterialResource\> |
| 2026-05-03 | Resource v0 落地 | `duct_resource` 从规划 target 变为当前已实现 target，v0 为 CPU-only ResourceHandle/ResourceRegistry/RawData 核心，当前仅链接 `duct_core`；完整 ECS/GPU Bridge/Serialization 依赖留待后续 Mesh/Texture/GPU upload 批次扩展 |
| 2026-05-02 | Scene v0 落地 | `duct_scene` 从规划 target 变为当前已实现 target；补齐 Scene v0 组件、SceneWorld、Transform 系统、场景序列化和单元测试注册状态 |
| 2026-04-28 | 校准 | 区分当前已实现 target 与 Phase 2+ 规划 target；同步 `duct_platform`/`duct_rhi`/`duct_frame_graph`/`duct_gpu_bridge` 的真实依赖；补全 Weather 注册；将计划中的编辑器库命名为 `duct_editor_core`，避免与 `duct_editor` 可执行文件冲突；明确 Terrain/Ocean 读取 Weather 数据属于运行时集成点而非硬 target 依赖 |
| 2026-04-25 | 完全重写 | 拆分单体 `duct_renderer` → `duct_rhi` + `duct_frame_graph` + `duct_gpu_bridge` + `duct_scene_renderer` + `duct_postprocess`；修正 ECS↔Serialization 循环依赖；修正 Scene↛Scene Renderer；新增 VFX/PostProcess 独立 target；新增 docs-only 模块 |
| 2026-04-25 | 初始创建 | 基于所有架构文档的依赖章节提取（已废弃，见上方重写） |

当任何模块文档的「依赖」章节发生变更时，**必须同步更新本文档的依赖矩阵**，并重新验证初始化顺序。
