# Implementation Status Matrix

> 更新日期：2026-05-31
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
| Frame Graph | `docs/architecture/01-core/03a-rendering-rhi.md` | 🟡 骨架 | 按声明顺序执行，无自动 barrier 插入、无资源 aliasing、无 pass 剔除。`Compile()` 只做名称/依赖校验（`engine/rendering/frame_graph/frame_graph.cpp:82`）；`Execute()` 顺序遍历 passes（`:147-188`）。 |
| Resource Loading | `docs/architecture/02-systems/06-resource.md` | 🟡 部分 | 同步加载为主；`ResourceLoadState` 状态机已实现（`engine/resource/resource_load_status.h:12`），但 `WaitingForGpuUpload` 状态尚未真正异步化。无热重载、无依赖卸载追踪（`engine/resource/resource_load_queue.h:25-27` 注释已说明）。 |
| Vulkan 同步 | `docs/architecture/01-core/03a-rendering-rhi.md` | 🟡 部分 | Dynamic Rendering 已用（`engine/rendering/vulkan/vk_command_list.cpp:235`）。**Synchronization2 已迁移（batch 3）**：4 处 submit 已改为 `vkQueueSubmit2`（`engine/rendering/vulkan/vk_device.cpp:591`、`:717`、`:1372`、`:1588`）；barrier 已改为 `vkCmdPipelineBarrier2` + `VkImageMemoryBarrier2`（`vk_sync.h:60-67`；`vk_command_list.cpp:75-80`；`vk_device.cpp:547-554`、`:1520-1526`、`:1552-1559`）。Timeline 信号量未实现（未来方向）。 |
| 描述符管理 | `docs/architecture/01-core/03a-rendering-rhi.md` | 🟡 v0 | 固定上限：64 UBO / 64 sampler / 64 sets（`engine/rendering/vulkan/vk_descriptor.cpp:139-154`）。无增长、无 per-frame reset。超限返回 `ErrorCode::DescriptorPoolExhausted`（`:189-190`）。Bindless 为未来方向。 |
| GPU 上传 / Copy | `docs/architecture/01-core/03b-gpu-resource-bridge.md` | 🟡 v0 | `CopyBuffer`（`engine/rendering/vulkan/vk_device.cpp:1254`）和 `CopyBufferToTexture`（`:1394`）均为立即同步提交并等待（`vkQueueSubmit2` + `vkWaitForFences`，`:1372`/`:1383` 与 `:1588`/`:1601`）。无 staging ring、无异步上传队列。 |
| 序列化 | `docs/architecture/01-core/14-serialization.md` | 🟡 | Type hash 由 `QualifiedTypeName<T>()` 解析 `__FUNCSIG__`/`__PRETTY_FUNCTION__` 推导（`engine/serialization/reflection_registry.h:45`），写入二进制类型表（`engine/serialization/binary_writer.h:18`，**format version = 2**）。**校验和已升级为 CRC-32/ISO-HDLC**（`engine/serialization/binary_writer.cpp:177`，8-byte footer 内 zero-extended；batch 2 完成）；reader 拒绝非 v2 文件。编译期 type-name 自检见 `tests/unit/serialization/test_type_name_stability.cpp`。剩余：跨编译器 hash 仍依赖编译器字符串格式（A1 已加编译期护栏但未引入稳定名宏）。 |
| Scene Renderer PBR | `docs/architecture/01-core/03c-rendering-scene.md` | 🟡 v0 | ECS 驱动的 draw command 收集已实现（`engine/rendering/scene_renderer/scene_renderer.cpp`）；PBR 光照系统 v0 已实现（`engine/rendering/scene_renderer/render_lighting_system.cpp`）；GPU mesh/texture/material cache 已实现（`gpu_mesh_cache.cpp`、`gpu_texture_cache.cpp`、`gpu_material_cache.cpp`）；CPU AABB frustum culling v0 已通过 `CullingSystem` + `JobSystem::ParallelFor` 实现，并写入 renderer-owned transient `RenderVisibility`。无 Scene-owned `VisibilityState`/LOD、无 instancing、无 GPU culling。 |
| Frustum Culling | `docs/plans/frustum-culling-spec-tasks.md` | 🟢 v0 | AABB vs view-frustum 剔除已实现（`engine/rendering/scene_renderer/culling_system.cpp`）。`JobSystem::ParallelFor` 并行剔除；`RenderVisibility` 组件（`engine/scene/components/render_visibility.h`）按帧写入可见性；`ScenePreviewRenderPath` 在 `SceneRenderer::OnUpdate` 前调用 `CullingSystem::Run`。单元测试 8 条 pass（`tests/unit/rendering/test_culling_system.cpp`）；场景渲染器可见性测试 3 条 pass（`test_scene_renderer_visibility.cpp`）。无 LOD 感知、无 BVH 加速、无阴影剔除。 |
| Depth Attachment | `docs/architecture/01-core/03a-rendering-rhi.md` | 🟡 v0 | `scene_color` pass 绑定 `D32_SFloat` SceneDepth texture，启用 depth test + write（`CompareOp::Less`）。`RenderingInfo::hasDepth` 可选 depth attachment；`GraphicsPipelineDesc::depthStencil` 默认关闭，现有 color-only pipeline 不受影响。Depth image 通过 depth aspect barrier 转换，使用与 color 相同的 per-submit layout-commit 机制。**已推迟**：depth pre-pass、shadow maps、depth sampling（`ShaderRead`）、stencil、reverse-Z、MSAA depth、FrameGraph 管理的 depth 分配/aliasing。 |
| Post-Processing | `docs/architecture/02-systems/16-post-processing.md` | 🟡 v0 | 仅实现 Reinhard tonemap pass（`engine/rendering/postprocess/tonemap_pass.h:1`、`tonemap_pass.cpp`）。无 bloom、无 SSAO、无 TAA。`PostProcessImage` 结构体定义在 `postprocess_types.h:11`。 |
| Camera | `docs/architecture/02-systems/24-camera.md` | 🟡 v0 | `CameraComponent`（`engine/camera/camera_component.h:14`）支持 Perspective/Orthographic 两种投影；`CameraSystem` 实现 ECS 系统接口（`engine/camera/camera_system.h:7`）。无 camera stack、无 render target 绑定、无 viewport 管理。 |

---

## 已知限制登记（Known Limitations）

以下限制均为 v0 有意妥协，不是 bug，但需在推进相关功能前解决：

1. **序列化 type hash 稳定性**：依赖编译器字符串格式，跨编译器 / 编译器升级可能产生不同 hash，导致旧文件不兼容。短期编译期护栏已落地；后续完整稳定名 / 迁移策略以 `docs/maintenance/industrialization-gap-register.md` 为准。
2. **序列化格式兼容性**：二进制格式已升级到 v2 + CRC-32，并明确拒绝 v1 additive 文件；当前没有 v1→v2 迁移 reader。若未来出现需保留的 v1 资产，应新增显式迁移工具或兼容读取路径。
3. **Vulkan Synchronization2 已迁移（batch 3）**：`vkQueueSubmit2` + `vkCmdPipelineBarrier2` 已全面替换经典 API。Timeline 信号量仍未实现（未来方向）。
4. **描述符池固定上限**：超限返回错误，无自动增长。后续 descriptor / bindless / 池增长能力以 `docs/maintenance/industrialization-gap-register.md` 为准。
5. **GPU 上传立即同步**：每次 copy 都 submit + wait，无 staging ring。属 DEFER（未来方向）。
6. **资源加载同步**：无异步加载、无热重载、无依赖卸载追踪。属 DEFER（未来方向）。
7. **Frame Graph 无图编译器**：无自动 barrier、无 aliasing、无 pass 剔除。属 DEFER（未来方向）。
8. **Depth attachment v0 限制**：depth 仅用于 attachment（`DepthStencilAttachment` usage），不支持 sampling（`ShaderRead`）、depth pre-pass、shadow maps、stencil、reverse-Z、MSAA depth 或 FrameGraph 管理的 depth 分配。这些均为有意推迟的未来方向。
