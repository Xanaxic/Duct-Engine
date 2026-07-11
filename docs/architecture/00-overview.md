# Duct Engine — 宏观架构

## 引擎定位

| 维度 | 选择 |
|------|------|
| 目标平台 | **PC**（Windows / Linux） |
| 目标类型 | **纯 3D** |
| 渲染后端 | **Vulkan 1.3+** + **DX12** |
| 窗口/输入 | **SDL3** |
| 架构风格 | **ECS**（EnTT-based） |
| 工作流 | **引擎 + 编辑器 + 脚本** |

---

## 层栈（Layer Stack）

本仓库的模块层级、直接依赖、CMake target 归属和标准声明以各模块文档顶部 YAML
front-matter 为唯一事实源。生成入口：

- `MAP.md`：人类可读依赖图与模块索引
- `architecture.json`：agent / tooling 机读架构索引
- `05-infrastructure/module-registry.md`：生成版模块注册表、初始化顺序、target link tree

状态、依赖、target 或 standards 变化必须同步 front-matter，并通过 ArchMap 重新生成上述索引。

### Layer Stack (底层 → 高层，摘要)

| Layer | Scope | Representative modules |
|-------|-------|------------------------|
| L0 | Core policy and foundation | Core Foundation, Error Policy, Foundation Lifetime, Identity and Handles |
| L1 | Platform and threading boundary | Platform, Threading Model, Job System |
| L2 | Rendering device foundations | Rendering RHI, GPU Runtime, Render Assets, Descriptor/Bindless, Pipeline Cache, GPU Memory, Frame Sync, GPU Feature Profile |
| L3 | Runtime data foundations | ECS, ECS Command Buffer, ECS Scheduler, Serialization |
| L4 | Resource and frame output glue | Resource, Asset DB, Import Graph, Cook/Pack, Runtime Resource Resolution, GPU Upload, Post-Processing |
| L5 | Scene and scene-facing rendering | Scene World, Scene Identity/Prefab, Scene Renderer, VFX |
| L6 | Gameplay-facing runtime systems | Physics, Animation, Camera, Save |
| L7 | World/audio systems | Audio, Terrain, Ocean, PCG, AI Navigation, Weather |
| L8-L11 | Scripting and editor tooling | Scripting, Runtime UI, Blueprint, Material Editor, Editor, Sequencer |
| L12 | Application and infrastructure | Application, Build System, Debugging, Networking, Localization, Testing, Tools CLI |

**层级原则**：
- 上层依赖下层，下层不知上层
- 同层模块松耦合（通过接口通信）
- L0–L3 为**引擎核心数据与设备基础**，L4–L12 为**引擎功能与工具**
- RHI 与 ECS/Serialization **互不依赖**——RHI 可独立于 ECS 先行构建
- Render Core 是 RF-01 起新增的 renderer contract layer，依赖 RHI/FrameGraph 但不依赖 Application、Scene Renderer 或 backend implementation
- Render Assets 是 RF-06 起新增的 renderer-facing asset contract layer，依赖 Resource，不依赖 RHI/backend/Application；material/geometry fallback、schema policy 和 pipeline capability 不允许藏在 GPU cache 里
- GPU Runtime 依赖 RHI，但不依赖 ECS/Resource/Scene
- GPU Upload 是 L4 glue target，允许依赖 Resource 与 GPU Runtime；不要把它并回 L2 GPU Runtime
- L5 Scene Renderer 依赖同层的 L5 Scene——同层单向依赖，类似 L3 的 ECS/Serialization 关系

---

## 模块依赖图

不要在本文件手写依赖图。查看生成版：

- `MAP.md`
- `architecture.json`
- `05-infrastructure/module-registry.md`

---

## 开发阶段（Phase Plan）

### Development Phases (revised after rendering split)

Phase Plan 是路线图，不是跳过当前基础直接执行未来模块的许可。`status: planned`、Phase 5-7
以及 advanced tooling 文档属于 future-line design intent；执行前必须重新校验当前代码、ArchMap
索引、基础身份/生命周期/线程/GPU/资源契约，并先修订文档或写实现计划。

| Phase | Scope | Modules | Description |
|-------|-------|---------|-------------|
| **0** | Foundation | Build system, SDL3 window, Vulkan swapchain, RHI Device init, math, logging, tests | Working window with clear-color. NO triangle — use handwritten CameraView struct as placeholder. No ECS yet. |
| **1** | Rendering Core | RHI (full), Frame Graph, GPU Runtime, Shader System | All L2 modules complete. Triangle render via Frame Graph. Shader compilation pipeline. Upload queue working. NO scene concepts. |
| **2** | Engine Core | ECS, Serialization, Resource pipeline, Scene Renderer, PBR, Lighting, Post-Processing, Camera (ECS-based) | Full ECS-driven rendering. MeshRenderer components drive draw calls. Material system. Asset pipeline end-to-end. Scene culling. |
| **3** | Gameplay | Physics, Animation, Audio, Runtime UI, Save System | Jolt integration. Skeletal animation. Spatial audio. ImGui runtime. Save/load. |
| **4** | Editor & Scripting | Editor, Scripting, CLI tools, Debugging | DGUI editor surface over a private native backend. Lua scripting. Console commands. Debug draw. Crash reporter. |
| **5** | World & AI | Terrain, Ocean, Weather, AI/Navigation, Localization | Heightfield terrain. FFT ocean. Weather/sky/atmosphere. NavMesh pathfinding. i18n strings. |
| **6** | Advanced Tooling | Material Editor, Blueprint, Sequencer, PCG | Node-based material editor. Visual scripting. Timeline sequencer. Procedural generation. |
| **7** | Networking | Networking | Dedicated server, replication, RPC, prediction |

每个 Phase 可独立开发、测试，通过定义好的接口拼接。

> **Note:** Phase 0 uses a handwritten CameraView struct (not ECS Camera component) as a placeholder to enable triangle rendering before ECS is implemented. In Phase 2, this is replaced with the ECS-based Camera system (see 24-camera.md).

> **Phase 2 Batch 1-5 (2026-05-04):** ECS (`duct_ecs`), Serialization (`duct_serialization`), Scene v0 (`duct_scene`), and Resource v0 (`duct_resource`) targets are implemented. Resource Identity (AssetId, ResourceRef) and TextureResource v0 (CPU byte storage; current implemented formats are RGBA8 UNorm/SRGB plus RGBA16F/R16G16F) join the existing MeshResource and MaterialResource. EntityHandle, World, System, ECB, ComponentTraits, reflection macros, BinaryWriter/Reader, schema evolution, Transform/Hierarchy components, MeshRenderer component (using ResourceRef), SceneWorld, ComputeWorldTransforms, SceneSerializer, ResourceHandle, ResourceRef, AssetId, ResourceRegistry, ResourceBase, ResourceTraits, stable type hashing, RawData, MeshResource, MaterialResource, TextureResource, AssetRegistry v0 have unit test coverage. `duct_resource` currently links only `duct_core`; GPU Runtime/Serialization integration for resource assets remains scoped to GPU upload and async loading batches.
>
> **Phase 2 Batch 6 (2026-05-04):** Resource Resolve + GPU Mesh Upload. `AssetRegistry::GetRegisteredTypeHash(AssetId)`, `ResourceRegistry::RegisterLoaded<T>` (programmatic registration), `ResourceRegistry::FindLoaded<T>` (weak lookup, no AddRef), `ResolveRef<T>` free function (cache-first → FindLoaded → Load fallback, declared in `resource_ref_resolve.h`). New `duct_gpu_upload` module (L2b): CPU-resource to GPU buffer upload glue — `GpuMeshBuffers`, `ValidateMeshForUpload`, `UploadMeshBuffers`, `DestroyMeshBuffers`. CTest counts are intentionally not repeated in this historical note; use `CODEBASE_REALITY.md` for the current source/test snapshot.
>
> **Rendering Texture / D3D12 Resource-Draw Update (2026-06-30):** RHI texture descriptions validate HDR-relevant formats, TextureCube square/6-layer/depth contracts, mip bounds, and explicit copy region mip/layer/row-length fields. Vulkan supports Texture2D and TextureCube resource creation/copy, including RGBA16F/R16G16F upload through GPU Runtime. D3D12 now owns D3D12MA-backed buffer/texture/backing resources, blocking setup copy/readback helpers, DXIL shader modules, public bind group descriptors, pipeline layouts/root signatures, graphics PSO creation, command-list recording, barriers, SetBindGroup, draw, submit and present at the RHI integration level. Product Forward consumption and golden parity are tracked by RF-11 follow-up batches; unsupported D3D12 gaps must fail explicitly.
>
> **Phase 2 Resource Identity Update (2026-05-13):** persistent resource identity now uses `duct::core::Guid`/`AssetId` canonical UUIDs. Tool-side `duct_asset_database` owns stable generated-asset GUID allocation for importer outputs using project-relative `(sourcePath, kind, slot, outputPath)` keys, and `.ductmanifest` v2 carries canonical UUID strings. The old imported-output path-hash route is historical only.

---

## 目录结构

```
docs/architecture/
├── 00-overview.md              ← 本文件
├── MAP.md                      ← 【生成】架构依赖图与模块索引
├── architecture.json           ← 【生成】agent / tooling 机读索引
├── ARCHITECTURE_GAP_AUDIT.md   ← 基础骨架缺口审计与后续拆分清单
│
├── 01-core/                    ← 引擎核心/渲染基础设计 (L0–L5 split)
│   ├── 01-platform.md           SDL3 平台抽象
│   ├── 02-core-foundation.md    数学/内存/线程/IO/日志
│   ├── error-policy.md          L0: 统一错误处理规范
│   ├── foundation-lifetime.md   L0: ownership / borrowed view / shutdown contract
│   ├── identity-handles.md      L0: persistent IDs vs runtime handles
│   ├── job-system.md            L1: worker/job execution foundation
│   ├── threading-model.md       L1: 多线程模型与所有权矩阵
│   ├── 03a-rendering-rhi.md     L2a: RHI + Frame Graph 核心
│   ├── 03b-gpu-runtime.md L2b: GPU 资源生命周期
│   ├── 03d-gpu-upload.md        L4: CPU resource → GPU buffer upload glue
│   ├── 03e-descriptor-bindless.md L2: descriptor pools / bindless slots
│   ├── 03f-pipeline-cache.md    L2: pipeline layout/cache contract
│   ├── 03g-gpu-memory.md        L2: allocation / budget / residency contract
│   ├── 03h-frame-resources-sync.md L2: frame resources / fence retirement
│   ├── 03i-render-core.md     L2: render setup / lifecycle / pipeline contract
│   ├── 03l-render-assets.md   L2: renderer-facing material/geometry asset contracts
│   ├── 03c-rendering-scene.md   L5: PBR/光照/场景渲染器
│   ├── 04-ecs.md                EnTT ECS 核心
│   ├── ecs-command-buffer.md    L3: structural mutation queue contract
│   ├── ecs-scheduler.md         L3: planned system DAG / sync points
│   └── 14-serialization.md      序列化/反射/版本兼容
│
├── 02-systems/                 ← 功能系统 (L4–L9)
│   ├── 05-scene-world.md        场景/空间/剔除/LOD
│   ├── scene-identity-prefab.md 场景持久身份 / Prefab 边界
│   ├── 06-resource.md           资源管线/异步加载
│   ├── 06a-asset-identity-database.md 项目资产身份数据库
│   ├── 06b-import-graph.md      Import dependency graph / reimport contract
│   ├── 06c-cook-pack-pipeline.md Cook cache / pack bundle / platform profile
│   ├── 06d-runtime-resource-resolution.md Runtime mount / resolve / hot reload
│   ├── gpu-feature-profile.md   L2: GPU 能力分级
│   ├── 07-physics.md            Jolt 物理
│   ├── 08-animation.md          骨骼动画
│   ├── 09-audio.md              音频
│   ├── vfx-particles.md         GPU Compute 粒子系统
│   ├── 13-runtime-ui.md         运行时 UI (ImGui)
│   ├── 16-post-processing.md    后处理管线
│   ├── 24-camera.md             相机系统
│   └── 25-save-system.md        存档系统
│
├── 03-world/                   ← 世界构建
│   ├── 17-terrain.md            地形系统
│   ├── 18-ocean.md              FFT 海洋
│   ├── 19-pcg.md                程序化内容生成
│   ├── 23-ai-navigation.md      AI/寻路/行为树
│   └── 31-weather.md            天气/天空/大气
│
├── 04-editor/                  ← 编辑器与脚本
│   ├── 10-scripting.md          Lua 脚本
│   ├── 11-editor.md            编辑器架构
│   ├── imgui-backend.md         native UI backend 接入
│   ├── editor-widgets.md        编辑器控件层
│   ├── ui-theme.md              preview-derived 编辑器主题
│   ├── editor-framework.md      编辑器框架服务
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
    ├── 30-debugging.md         调试/控制台
    ├── editor-app.md           编辑器可执行入口
    ├── testing-gates.md        当前/计划验证门槛
    └── module-registry.md      【生成】模块/target/初始化注册表
```
