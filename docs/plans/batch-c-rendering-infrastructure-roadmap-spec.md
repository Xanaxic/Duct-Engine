# Batch C — Rendering Infrastructure Hardening Roadmap（总 spec）

> **面向 agent 执行者：** 本文件是 Batch C 的 umbrella contract。它不是单个实现批次，
> 不允许从本文件直接开始改代码。执行时先选择下方 C1-C4 的具体 spec，并在执行前重新核实
> 当前 repo 状态。

## 目标

Batch C 把当前可运行的 v0 渲染基础设施推进到长期可承重形态。它的目标不是推倒重写渲染器，
而是把以下四类 v0 缺口拆成可执行、可测试、可逐步替换的地基批次：

1. descriptor pool 固定容量与缺少诊断；
2. FrameGraph 只有顺序执行，缺少 compile plan / access contract；
3. Vulkan buffer/texture 仍直接 raw allocation，缺少 GPU allocation domain；
4. SceneRenderer 仍是逐实体 draw command path，缺少规模化路线与指标。

## 非目标

- 不一次性实现 bindless、shader reflection、pipeline cache、VMA、timeline semaphore、GPU culling、
  instancing、LOD 或完整 GPU-driven renderer。
- 不把 `Resource`、`Scene`、`Editor` 反向塞进 L2 RHI/Vulkan backend。
- 不继续扩大 v0 固定常量来假装解决长期容量问题。
- 不为了“少改调用方”保留并行 legacy path；早期工程允许一次性迁移调用方并删除旧入口。
- 不把计划文档当作实现完成声明；`CODEBASE_REALITY.md` 仍是当前能力边界的事实来源。

## 当前 repo 事实

| 领域 | 当前事实 |
|---|---|
| Descriptor | `engine/rendering/vulkan/vk_descriptor.cpp` 中 `VulkanDescriptorPool` 是单个 device-owned pool，固定 `64` UBO / sampler / set。`VulkanDevice::AllocateDescriptorSet()` 在 `vk_device.cpp` 中 lazy-create 单池。 |
| RHI descriptor API | `engine/rendering/rhi/rhi_descriptor.h` 只有 `UniformBuffer` / `CombinedImageSampler`，`count > 1` 被 v0 validation 拒绝。 |
| FrameGraph | `engine/rendering/frame_graph/frame_graph.h/.cpp` 支持 pass 注册、资源声明、名称/空 callback 校验和顺序执行；无 compile plan、自动 barrier、dead-pass culling 或 aliasing。 |
| GPU memory | `engine/rendering/vulkan/vk_buffer.h` 和 `vk_texture.h` 明确仍用 raw `vkAllocateMemory`；`docs/architecture/01-core/03g-gpu-memory.md` 定义了 VMA/预算/retirement 的计划合约。 |
| SceneRenderer | `engine/rendering/scene_renderer/scene_renderer.cpp` 逐实体生成 `DrawCommand`；`GpuMaterialCache` 每 material entry 分配 descriptor set；CPU culling 已有 `CullingSystem` + `RenderVisibility`。 |
| 现有架构文档 | `03a-rendering-rhi.md` 是 RHI/FrameGraph 总览；`03e-descriptor-bindless.md`、`03g-gpu-memory.md`、`03h-frame-resources-sync.md` 已把 descriptor、memory、sync 计划边界拆开。 |

## 拆分顺序

| 批次 | 文件 | 深度 | 执行顺序 |
|---|---|---|---|
| C1 | `batch-c1-descriptor-pool-growth-spec.md` | 可执行 spec | 第一优先 |
| C2 | `batch-c2-framegraph-compile-contract-spec.md` | 可执行方向 spec | C1 后重新核实 |
| C3 | `batch-c3-gpu-allocation-boundary-spec.md` | 可执行方向 spec | C2 前后均可，但必须避开 aliasing 过早实现 |
| C4 | `batch-c4-scene-renderer-scale-path-spec.md` | 可执行方向 spec | C1 后，C2/C3 边界清楚后推进 |

## 架构决策

### 1. C 是 umbrella，不是单个实现 batch

Descriptor、FrameGraph、GPU memory 和 SceneRenderer scale 涉及不同 owner、不同层级和不同失败模型。
把它们塞进一个实现批次会导致 review 无法判断边界，也容易产生半成品兼容层。C0 只负责定顺序和
共同约束；实际执行以 C1-C4 为单位。

### 2. 先处理 descriptor pool growth

C1 影响面最集中：`vk_descriptor.*`、`vk_device.cpp` 和 descriptor 使用方。它能消除明确的固定上限，
但不需要同时引入 bindless 或 shader reflection。外部 RHI API 应尽量保持稳定。

### 3. FrameGraph 先做 compile contract，再做自动 barrier/aliasing

C2 先把 pass/resource access 编译成可检查的计划，暴露 diagnostics，并保留顺序执行语义。
但 C2 不应保留 `AddPass` 与 builder 两套 public path；应迁移当前可控调用方，选择一个标准入口。
自动 barrier、transient allocation 和 aliasing 只有在 hazard model 与 GPU allocator metadata 存在后才能启用。

### 4. GPU allocation boundary 先收口，再决定 VMA 接入

C3 不应直接把 VMA 调用散落到 buffer/texture wrapper。先定义 backend-private allocator 边界、stats、
debug name、domain 和延迟释放接口；是否接 VMA 是该边界背后的实现选择。

### 5. SceneRenderer scale path 不提前抢 Scene-owned 状态

C4 先做 draw/material/culling 规模化指标和 batch/instancing 接缝。`RenderVisibility` 仍是
renderer-owned transient；不要提前创建持久 `VisibilityState`、`SelectedLOD` 或 Scene spatial tree。

## 跨批次目录设计

| 区域 | 目录策略 |
|---|---|
| Vulkan descriptor internals | 可在 `engine/rendering/vulkan/` 新建 `vk_descriptor_pool_manager.h/.cpp`，把 growable pool 管理从 `vk_descriptor.cpp` 拆出。 |
| FrameGraph compile model | 可在 `engine/rendering/frame_graph/` 新建 `frame_graph_compile_plan.h/.cpp` 与 `frame_graph_resource_registry.h/.cpp`，避免 `frame_graph.cpp` 继续膨胀。 |
| GPU allocation boundary | 可在 `engine/rendering/vulkan/` 新建 `vk_gpu_allocator.h/.cpp`，先 backend-private；公共 RHI 继续只暴露 `BufferDesc` / `TextureDesc` / handles。 |
| SceneRenderer scale | 新文件优先放在 `engine/rendering/scene_renderer/`，例如 `draw_batch.h/.cpp`、`render_metrics.h/.cpp`；不要放进 `scene` 或 `resource`。 |
| Tests | 非 GPU 逻辑测试放 `tests/unit/rendering/`；需要 Vulkan backend 类型但不创建窗口/GPU 的测试放 `tests/unit/rendering_vulkan/`；真实 GPU/window 路径只进 GPU preset。 |

## 废代码清理策略

废代码清理应在执行批次中完成，不在 spec 阶段做假设性删除。

- 替换 v0 实现后，同一批次删除被替换的常量、注释和无用 helper。
- 默认不保留旧入口兼容层；当前仍是早期地基阶段，可迁移调用方后删除旧 API。
- wrapper 只有在承载真实生命周期、错误策略或 backend 隔离时才允许；不能作为迁移懒惰层存在。
- 执行每个 C 批次时都要做 `rg` 清理检查：旧常量名、旧注释、旧错误消息、旧测试名不能误导后续 agent。

## 通用验证

文档阶段：

```powershell
git diff --check
```

实现阶段基础门槛：

```powershell
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --preset debug-vcpkg-nmake
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-vcpkg-nmake
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-nmake-no-benchmark --output-on-failure
```

如果修改 `docs/architecture/**/*.md` front-matter、dependency markers 或 generated architecture outputs，
还必须按 `AGENTS.md` 跑 archmap 流程。
