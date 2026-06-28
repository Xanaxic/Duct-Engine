# Implementation Status Matrix

> 更新日期：2026-06-28
> 本文件是"设计意图 ↔ 当前实现 ↔ 已知偏差"的中央登记处。
> 各架构文档的正文保持不变（设计意图 / 未来方向）；当前实现状态和偏差统一在此维护。

## 状态图例

| 符号 | 含义 |
|------|------|
| ✅ | 已实现，与设计基本一致 |
| 🟡 | 部分实现 / v0 骨架，有已知限制 |
| 🔵 | 纯设计，尚未实现 |
| ⚪ | as-built 与设计存在明显偏差 |

---

## 子系统状态矩阵

| 子系统 | 设计文档 | 状态 | 主要 as-built 偏差 / 已知限制 |
|--------|----------|------|-------------------------------|
| Frame Graph | `docs/architecture/01-core/03a-rendering-rhi.md` | 🟡 v0 compile plan | Builder-only pass 注册已落地，`AddPass(PassDesc)` legacy path 已删除。`Compile()` 构建 backend-neutral `FrameGraphCompilePlan`，`GetCompilePlan()` 提供 compile 后查询并在 mutation 后失效；builder mutation API 返回显式 `Result<void>`，不再 silent no-op。plan 记录 transient/backbuffer/imported texture、canonical `uses` 向量、accessor 派生的 read/write/color/depth attachment 视图和 first/last use 元数据。仍按声明顺序执行，无自动 barrier 插入、无资源 aliasing、无 pass 剔除。 |
| Resource Loading | `docs/architecture/02-systems/06-resource.md` | 🟡 部分 | 同步加载为主；`ResourceLoadState` 状态机已实现（`engine/resource/resource_load_status.h:12`），但 `WaitingForGpuUpload` 状态尚未真正异步化。`.ducttexture` 当前是 CPU-side runtime resource format，支持 RGBA8、RGBA16F、R16G16F（`engine/resource/resource_types/texture_resource.h:14-19`）；`.ductenv`/`EnvironmentResource` 已保存 RGBA16F environment cubemap、irradiance、prefilter payload，并通过 manifest kind/typeName 注册。无热重载、无依赖卸载追踪（`engine/resource/resource_load_queue.h:25-27` 注释已说明）。 |
| Vulkan 同步 | `docs/architecture/01-core/03a-rendering-rhi.md` | 🟡 部分 | Dynamic Rendering 已用（`engine/rendering/vulkan/vk_command_list.cpp:235`）。**Synchronization2 已迁移（batch 3）**：4 处 submit 已改为 `vkQueueSubmit2`（`engine/rendering/vulkan/vk_device.cpp:591`、`:717`、`:1372`、`:1588`）；barrier 已改为 `vkCmdPipelineBarrier2` + `VkImageMemoryBarrier2`（`vk_sync.h:60-67`；`vk_command_list.cpp:75-80`；`vk_device.cpp:547-554`、`:1520-1526`、`:1552-1559`）。Timeline 信号量未实现（未来方向）。 |
| Bind group / descriptor storage | `docs/architecture/01-core/03a-rendering-rhi.md` | 🟡 v0 | Public RHI 已从 Vulkan descriptor set 命名收口到 bind group contract；`VulkanDescriptorPoolManager` 负责 Vulkan descriptor set storage，并提供有上限的 growable pools：默认每池 64 sets / 64 UBO / 64 sampler，默认最多 8 池；达到总预算后返回带 pools/per-pool 预算的 `DescriptorPoolExhausted`。无 per-frame reset、global/transient pool、bindless table、D3D12 descriptor heap/root signature 后端或 shader reflection layout。 |
| GPU Memory Allocation | `docs/architecture/01-core/03g-gpu-memory.md` | 🟡 RF-10.4 backend allocators | `VulkanGpuAllocator` 已作为 Vulkan backend-private VMA-backed allocation 边界，集中 buffer/texture allocation、backing block allocation、aliasing buffer/image creation、domain metadata、debug name、creation serial、budget class、live stats、VMA budget sampling diagnostic、DeviceLocalHostVisible capability、buffer-device-address feature gate 和 reset/release owner 检查。D3D12 backend 已初始化 backend-private `D3D12GpuAllocator` / D3D12MA foundation，记录 RF-10 allocation metadata/capability/budget diagnostics；RF-11 前 public D3D12 buffer/texture/backing/placed resource path 仍显式 unsupported。完整 timeline retirement、upload ring/residency 与跨后端 alias allocator 仍未完成。 |
| GPU 上传 / Copy | `docs/architecture/01-core/03b-gpu-resource-bridge.md` | 🟡 v0 | `GPUResourceBridge::UploadTexture2D` 要求显式 RHI format，并支持 tightly packed RGBA8/RGBA16F/R16G16F subresource upload（`engine/rendering/gpu_bridge/gpu_resource_bridge.cpp:144`、`:168`、`:223-224`）。RHI texture desc 已校验 TextureCube 的 square/6 layers/depth=1 和 mip 上限（`engine/rendering/rhi/rhi_resource_desc.h:281-305`）。Vulkan `CopyBuffer`（`engine/rendering/vulkan/vk_device.cpp:1787`）和 `CopyBufferToTexture`（`:1936`）仍为立即同步提交并等待（`vkQueueSubmit2` + `vkWaitForFences`，`:1912`/`:1920` 与 `:2150`/`:2159`），但 texture copy 已支持显式 format BPP、mip/layer、rowLength/imageHeight 和 bounds 校验。无 staging ring、无异步上传队列；padded `UploadTexture2D::rowPitch` 仍显式拒绝，直到 bridge end-to-end 持有 `bufferRowLength` plumbing。 |
| 序列化 | `docs/architecture/01-core/14-serialization.md` | 🟡 | Binary format v2 + CRC-32/ISO-HDLC 已落地；reader 拒绝非 v2 文件。持久反射类型可用 `DUCT_REFLECT_BEGIN_STABLE` 写入 stable literal；writer/reader 做 stored name/hash 交叉校验、schema gate 和 enum metadata/raw-value 校验。`QualifiedTypeName<T>()` parser path 仍保留给 transient/test 路径，不应作为新增 persisted 类型的长期身份来源。无 v1→v2 迁移 reader。 |
| Scene Renderer PBR | `docs/architecture/01-core/03c-rendering-scene.md` | 🟡 v0 | ECS 驱动的 render item 数据收集已实现（`engine/rendering/scene_renderer/scene_renderer.cpp`）；`RenderMetrics` frame snapshot 已暴露 visible/culled/skipped entity、hard resource/GPU error、generated render item、explicit optional texture fallback 和 material bind group pressure 计数；null/missing material 不再 fallback，作为 hard resource error 返回；PBR 光照系统 v0 已实现（`engine/rendering/scene_renderer/render_lighting_system.cpp`）；GPU mesh/texture/material/environment cache 已实现（`gpu_mesh_cache.cpp`、`gpu_texture_cache.cpp`、`gpu_environment_cache.cpp`）；CPU AABB frustum culling v0 已通过 `CullingSystem` + `JobSystem::ParallelFor` 实现，并写入 renderer-owned transient `RenderVisibility`。Environment lighting v0 已接入：Scene 有 `EnvironmentComponent`，renderer 有 `RenderEnvironmentSystem`，shader ABI 使用 set=2 environment bind group，`render_pipeline_forward::TraditionalGeometryBackend` 绘制 skybox pass 并在 scene shader 中采样 irradiance/prefilter/BRDF LUT，内置 Poly Haven demo environment 由 CPU IBL baker + provenance sidecar 生成。无 Scene-owned `VisibilityState`/LOD、无 instancing、无 GPU culling；RF-05 Forward pipeline 从 `RenderItemBatch` 生成 backend-local draw payload；project-level environment import/cook UI、texture readback/golden screenshot 验证和 D3D12 resource/draw parity 仍未实现。首个真实内容渲染 e2e（`tests/integration/rendering/test_gpu_real_model_e2e.cpp`）已把下载的 `DamagedHelmet.glb` 经 `duct_asset_importer_core` 导入 → `.ductmesh` 往返 → 真实 Vulkan GPU 上传 → `RenderItemBatch` 和 backend-local draw payload 验证打通（几何 + 当前 shader ABI，完整材质/纹理导入 e2e 留待后续阶段）。 |
| Frustum Culling | `docs/architecture/01-core/03c-rendering-scene.md` | 🟢 v0 | AABB vs view-frustum 剔除已实现（`engine/rendering/scene_renderer/culling_system.cpp`）。`JobSystem::ParallelFor` 并行剔除；`RenderVisibility` 组件（`engine/scene/components/render_visibility.h`）按帧写入可见性；forward pipeline extraction 在 `SceneRenderer::OnUpdate` 前调用 `CullingSystem::Run`。单元测试 8 条 pass（`tests/unit/rendering/test_culling_system.cpp`）；场景渲染器可见性测试 4 条 pass（`test_scene_renderer_visibility.cpp`）。无 LOD 感知、无 BVH 加速、无阴影剔除。 |
| Depth Attachment | `docs/architecture/01-core/03a-rendering-rhi.md` | 🟡 v0 | `scene_color` pass 绑定 `D32_SFloat` SceneDepth texture，启用 depth test + write（`CompareOp::Less`）。`RenderingInfo::hasDepth` 可选 depth attachment；`GraphicsPipelineDesc::depthStencil` 默认关闭，现有 color-only pipeline 不受影响。Depth image 通过 depth aspect barrier 转换，使用与 color 相同的 per-submit layout-commit 机制。**已推迟**：depth pre-pass、shadow maps、depth sampling（`ShaderRead`）、stencil、reverse-Z、MSAA depth、FrameGraph 管理的 depth 分配/aliasing。 |
| Post-Processing | `docs/architecture/02-systems/16-post-processing.md` | 🟡 v0 | 仅实现 Reinhard tonemap pass（`engine/rendering/postprocess/tonemap_pass.h:1`、`tonemap_pass.cpp`）。无 bloom、无 SSAO、无 TAA。`PostProcessImage` 结构体定义在 `postprocess_types.h:11`。 |
| Camera | `docs/architecture/02-systems/24-camera.md` | 🟡 v0 | `CameraComponent`（`engine/camera/camera_component.h:14`）支持 Perspective/Orthographic 两种投影；`CameraSystem` 实现 ECS 系统接口（`engine/camera/camera_system.h:7`）。无 camera stack、无 render target 绑定、无 viewport 管理。 |
| ECS Scheduler / SimulationDomain | `docs/architecture/01-core/ecs-scheduler.md` | 🟡 v0 | 顺序版 scheduler 已落地在 `engine/ecs/scheduler.{h,cpp}`：system 显式声明 access，scheduler 构建 stage DAG、检测冲突/环、计算 deterministic buckets，并在 sync point 播放 scheduler-owned ECB。`engine/ecs/simulation_domain.{h,cpp}` 已提供 fixed-step domain：发布 `SimulationStep.fixedDeltaSeconds/tick`、执行注册的 simulation systems、聚合 scheduler/`System::LastError()` 错误。当前不并行，不调用 `JobSystem::ParallelFor`，`duct_ecs` 不依赖 `duct_jobs`。Forward runtime extraction 已注册 transform/camera/render extraction 系统并在 pipeline `Extract()` 中执行。 |
| Editor Foundation | `docs/architecture/04-editor/11-editor.md` | 🟡 v0 | `duct_editor_app` 装配 `EditorRenderPath`；`duct_imgui_backend` 是自写 RHI backend；editor path 已有 DockSpace、Viewport panel、ViewportColor texture、Hierarchy + writeable Inspector、EditorReflectionContext、输入路由、scene dirty state 和 File -> Save 项目默认场景写出。未实现：Undo/Redo、Open/SaveAs/file picker、多场景 tab、Gizmo、Asset Browser、editor world。 |
| Project Manifest Seam | `docs/architecture/01-core/02-core-foundation.md` / `docs/architecture/05-infrastructure/12-application.md` | 🟡 v0 | Core 已落地 `ProjectId`、`.ductproj` v1 parser 和项目内容路径 resolver；Application 支持 `ApplicationDesc::projectPath`、`engineResourceRoot`、项目内 `engine_config`、`/project` VFS mount、按 render-path requirement 挂载 `/engine` built-ins 和 `EngineContext::project`；runtime/editor CLI 支持 `--project <path>` 与 `--engine-resource-root <path>`；editor Save 使用 `Project.defaultScene`。未实现：project manager UI、模板、最近项目列表、运行时切换项目、per-project registry 隔离。 |
| Networking Foundation | `docs/architecture/05-infrastructure/26-networking.md` | 🟡 v0 | `duct_networking` 只依赖 `duct_core`。当前只落地 N0+N1 地基：wire-scoped runtime id、little-endian `PacketWriter`/`PacketReader`、single-endpoint loopback transport，以及 `PropertyHints::Replicated` 静态复制资格位。未实现：socket/session、RPC、prediction、interest management、dedicated server。 |
| Replication Pilot | `docs/architecture/05-infrastructure/27-replication.md` | 🟡 N2 pilot | `duct_replication` 作为独立 L12 模块依赖 `core + ecs + scene + networking`。当前已落地 reflection-driven schema、announce identity reconciliation、full snapshot encode/decode、capture/apply pure functions，以及注册进 `SimulationDomain` 的 capture/apply system 壳；loopback e2e 验证 Transform host→client 同步和 skip announce → `EntityNotFound`。未实现：delta、spawn/despawn、session/socket、prediction、interest management、authority/security policy。 |

---

## 已知限制登记（Known Limitations）

以下限制均为 v0 有意妥协，不是 bug，但需在推进相关功能前解决：

1. **序列化身份边界**：新增 persisted 类型必须使用 stable literal 反射路径；parser-derived type name 只适合 transient/test。
2. **序列化格式兼容性**：二进制格式已升级到 v2 + CRC-32，并明确拒绝 v1 additive 文件；当前没有 v1→v2 迁移 reader。若未来出现需保留的 v1 资产，应新增显式迁移工具或兼容读取路径。
3. **Vulkan Synchronization2 已迁移（batch 3）**：`vkQueueSubmit2` + `vkCmdPipelineBarrier2` 已全面替换经典 API。Timeline 信号量仍未实现（未来方向）。
4. **Bind group / descriptor storage 仍是 explicit v0**：C1 已提供 Vulkan descriptor set growable pools 和预算诊断，D0 已把 public RHI 命名收口到 bind group；仍无 per-frame reset、global/transient pool、bindless table、update-after-bind、D3D12 backend 或 shader reflection layout。
5. **GPU allocation boundary 不是完整 GPU memory system**：RF-10.3/RF-10.4 已把 Vulkan buffer/texture allocation policy 切换为 backend-private VMA-backed `VulkanGpuAllocator`，并为 D3D12 backend 接入 backend-private D3D12MA allocator foundation；Vulkan backing/placed seam 可执行，D3D12 public resource/backing/placed path 仍等待 RF-11 resource/draw parity。完整 timeline retirement、upload ring/residency、Frame Graph physical aliasing policy 和跨后端 pressure/eviction contract 仍属后续范围。
6. **GPU 上传立即同步**：每次 copy 都 submit + wait，无 staging ring。Texture upload 已要求显式
   format 并支持 tightly packed RGBA8/RGBA16F/R16G16F；padded row pitch、真正异步上传队列和
   staging ring 仍属 DEFER（未来方向）。
7. **Environment lighting 是可见 v0，不是完整项目资产管线**：`EnvironmentComponent`、`.ductenv`、
   environment bind group set=2、BRDF LUT、Poly Haven demo environment、CPU IBL baker provenance、skybox pass 和 scene shader
   IBL 分支已接入；仍缺 project-level environment import/cook UI、
   texture readback/screenshot foundation 和 golden image 验收。多 active environment 或空 ResourceRef 必须显式诊断并使渲染路径失败，
   不得选第一个或绑定默认环境。
8. **资源加载同步**：无异步加载、无热重载、无依赖卸载追踪。属 DEFER（未来方向）。
9. **Frame Graph compile plan 仍非完整图编译器**：RF-09 已落地显式 compile plan、builder-only API、barrier/queue planning 和 mutation 错误；barrier/queue plan 尚未由后端执行，仍无真实 GPU allocator/residency/physical aliasing。属 DEFER（未来方向）。
10. **Depth attachment v0 限制**：depth 仅用于 attachment（`DepthStencilAttachment` usage），不支持 sampling（`ShaderRead`）、depth pre-pass、shadow maps、stencil、reverse-Z、MSAA depth 或 FrameGraph 管理的 depth 分配。这些均为有意推迟的未来方向。
11. **Simulation execution domain 已落地**：`SimulationStep` 单例、`Velocity` 组件、`VelocityIntegrator` 系统、`ecs::SimulationDomain` 均已实现；`game_loop.cpp` fixed-step 循环通过 `SimulationDomain::Step(fixedDt,tick)` 驱动真实 simulation 系统；`scene::MarkTransformDirty` 自由函数作为 dirty 协议单一事实源；双域 handoff 端到端测试验证 Transform → LocalToWorld 传播。后续 physics/gameplay/networking N2 simulation systems 须通过 `SimulationDomain::RegisterSystem` 注册。
12. **Editor 写回与保存是 v0 闭环**：Inspector 已能通过 reflected mutable accessor 写回 ECS，Transform 写回会重新标记 dirty，File -> Save 在 project mode 下写 `Project.defaultScene` 相对 content root 的场景；无 project 时显式失败，不再静默写仓库固定路径。仍未实现 Undo/Redo、Open/SaveAs/file picker、多场景 tab、Gizmo、Asset Browser 和 editor world。
13. **Project manifest 是最小接缝**：`.ductproj` v1、项目内 `engine.toml`、`/project` VFS mount、runtime/editor `--project` / `--engine-resource-root` 和 editor 默认场景保存已落地；project manager UI、模板、最近项目、运行时切换项目和 per-project registry 隔离仍是后续工作。
14. **Networking 只是地基切片**：N0+N1 不代表多人游戏功能；真实 transport、session、RPC、prediction/interpolation/reconciliation、interest management 都是后续批次。Replication 已有独立 N2 pilot，但仍是 full snapshot + loopback 验证，不是完整多人游戏栈。
