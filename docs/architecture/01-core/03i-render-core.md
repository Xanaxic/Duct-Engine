---
id: render-core
layer: 2
title: Render Core
status: v0
path: engine/rendering/render_core/
group: renderer
cmake_targets: [duct_render_core]
depends_on: [core, rendering-rhi]
depends_on_planned: [gpu-feature-profile]
standards:
  layer-discipline: implements
  result-error-handling: implements
  stable-guid-identity: n/a
  versioned-persistent-format: n/a
  components-pure-data: n/a
---

# L2: Render Core

## 职责

`duct_render_core` 是 RF-01 新增的 backend-neutral renderer contract layer。它定义
`SetupDesc` validation、capability negotiation、diagnostics、output/view policy、
`FrameLifecycle`、`FrameToken`、owner-thread policy、frames-in-flight back-pressure、
`FrameContext` 声明访问、plugin-aware registry descriptor，以及
`IPipeline` / `PipelineInstance` / pipeline assembly service 接口。

本模块只提供 RF-02+ 可消费的合同和测试，不拥有 application game loop、scene preview path、
shader library、material/mesh schema、Forward pipeline、render runtime composition 或具体 backend
实现。

`render::WorldId` 是 RenderSceneSource/Instance 内单调分配的世界挂接身份，生命周期覆盖
AttachWorld 到 DetachWorld；不是持久实体 GUID，也不按对象地址生成。ViewRequest 用该身份
选择世界，解除后的身份不复用；render-core 只定义值类型，不拥有 ECS 世界或其缓存。

## 依赖

- `core`：`Result<T>`、错误码、数学矩阵基础类型。
- `rendering-rhi`：backend-neutral format/resource state/feature vocabulary。
- `duct_frame_graph`：只用于 public `FrameGraph` / `ResourceHandle` 合同占位。

**禁止依赖**：`application`、`editor-app`、`scene`、`scene-renderer`、`post-processing`、
`gpu-upload`、`gpu-runtime`、`vulkan`、`d3d12`、`platform`。这些边界由
`tools/check_include_boundaries.py` 覆盖。`render_runtime` 不得 include `engine/rendering/pipelines/`；
`scene_renderer` 不得 include gpu_runtime、render_residency、postprocess、overlays 或 pipelines。

## 模块划分

| 文件 | 职责 |
|---|---|
| `render_ids.h` | Pipeline/output/surface/viewport/frame/registry ID 与 frame resource identity。 |
| `residency_metrics.h` | Shared residency value contract: current occupancy, cumulative counters, and applied pressure frame index; no resource ownership. |
| `render_setup.*` | `SetupDesc` 验证、capability negotiation 汇总、output set 校验。 |
| `render_capabilities.*` | required/optional capability negotiation 与 downgrade diagnostics。 |
| `render_output_surface.*` | Swapchain/viewport/offscreen/capture/XRViewArray 输出合同与 viewport extent policy。 |
| `render_output_texture.h` | Persistent UI-sampleable output record: texture, extent, format, and generation. Generation counts resource replacement, not a successful draw. |
| `render_graph_semantics.h/.cpp` | Graph-local typed color/depth bindings: frame/output identity, graph resource, extent, format/sample count, and color domain or depth convention. Missing required semantic, wrong frame/output identity, wrong color domain, or format/sample mismatch return `Result` errors with no silent repair. Bindings are valid only for the current graph build/consume. |
| `object_mask.h` | This-frame `ObjectMaskRequest` (owned copy of selected `SceneEntityId`s) and this-graph `ObjectMaskBindings` (selection depth/class, identity, extent, validity). `RequireObjectMaskBindings` rejects missing/invalid, wrong serial/output, or mismatched depth/class formats. Empty request is an explicit empty ID list. |
| `render_overlay.h` | Overlay pass contract. Frame context carries typed scene-linear, display-color, depth, and optional ObjectMask bindings rather than vertex/index buffer handles. Overlay implementations live in `engine/rendering/overlays/` and must not include Forward pipeline headers. |
| `render_runtime_contract.*` | `FrameKind`、UI composite phase order、snapshot、pacing、owner/back-pressure policies。 |
| `render_frame_lifecycle.*` | Frame state machine、`FrameToken` lifetime、owner-thread check、slot reuse/back-pressure。 |
| `render_registry.*` | Plugin-aware descriptor version/domain/module/plugin/lifecycle validation and duplicate rejection；`duct_render_runtime` 的 provider registry 复用该 descriptor contract，并额外要求 provider pipeline id 与 descriptor entry id 一致。 |
| `frame_context.*` | RF-03 frame resource declaration/access gate：按 `FrameGraph` resource handle 声明 state/access/texture 或 buffer view，拒绝未声明或错误 intent 的访问。 |
| `render_pipeline.h` | `IPipeline`、`PipelineInstance`、runtime assembly service and begin/extract/build/end contexts。 |

## 接口

RF-01 的产品路径目标入口是：

```text
SetupDesc
  -> ValidateSetupDesc()
  -> FrameLifecycle::Create()
  -> BeginFrame()
  -> AcquireOutputs()
  -> BeginGraphBuild()
  -> PrepareSubmission() -> ConfirmGpuSubmission() or prepared-frame cleanup
  -> Present()
  -> RetireFrame()
  -> MarkGpuFenceRetired()
```

`FrameToken` 是 frame slot、serial 和 output resource identity 的唯一暴露入口；submission prepare、
abort 或 device-lost 后再次访问必须返回 `Err`。每个 slot 显式区分 `Free`、
`ActiveUnsubmitted` 与 `SubmittedPending`：只有 RHI GPU progress 已推进并由
`ConfirmGpuSubmission()` 确认的 slot 才能进入 fence retirement；prepared 但未推进 GPU progress 的
slot 必须通过 retire + exact cancellation cleanup，不能伪装成 submitted work。Exact cancellation
按 slot serial 与 `ActiveUnsubmitted` 状态匹配，允许对仍占用旧 slot 的 prepared frame 做
out-of-order cancellation，而不依赖它仍是最新 active serial。`OwnerThreadToken` 与
`FramesInFlightConfig` 是真实合同：owner mismatch、无限 CPU lead、未退休 slot 复用都会返回显式错误并写入
diagnostics（条目有界：达到上限后拒绝新增并计数，持续 back-pressure 不会让列表无界增长，也不会挤掉首个
根因记录）。`FrameBackPressurePolicy::WaitForRetirement` 不是静态声明项；它必须绑定显式
`IFrameRetirementWaiter`，等待成功后由 lifecycle 标记对应 GPU fence retired，不能隐式清理 frame
slot。普通 shutdown 只允许从 `Idle` 调用 `DrainInFlightFrames()`；一旦进入 `DeviceLost`，GPU 完成已不可
证明，owner 必须调用 `AbandonDeviceLostFrames()` 进入 `Destroyed` 终态并销毁整个 device-owned
generation。该路径只清除 lifecycle bookkeeping，不发送 retired/canceled subscriber 通知，也不推进
retirement frontier，禁止把不可跟踪提交伪装成已退休或未提交取消。

`FrameContext` 的 resource declaration 必须在声明阶段闭合：resource handle/name、concrete
state、access intent、resource kind 必须明确；texture 和 buffer 必须恰好一个有效，且 read/write
intent 必须与 `ResourceState` 兼容。缺失 kind、同时声明 texture+buffer、`Undefined` state 或
read/write state mismatch 都返回 `Err`，不得把不完整声明留给 pipeline 后续消费。

`IPipeline::CreateInstance()` 是产品 renderer instance 的唯一抽象入口。
`PipelineCreateContext` 可携带 runtime-owned `PipelineAssemblyServices`，用于把已验证的
runtime service bundle、shader package service 和 pipeline options 传给具体 pipeline。Runtime 不得
绕过该入口直接构造 concrete pipeline instance；application/editor 也不得 include pipeline internal
assembly header。

`FrameKind::SceneWithUiComposite` 固定 phase order：

```text
UiLayoutPhase -> SceneViewportPhase -> UiDrawPhase
```

这让 RF-02 能在同一帧 UI layout 解析 viewport extent，再驱动 scene render-to-texture，最后执行 UI
draw，而不是通过 ImGui/layout side channel 隐式传递尺寸。

## 设计决策

| 决策 | 理由 |
|---|---|
| Render Core 位于 RHI/FrameGraph 上方但低于 Scene/Application | RF-01 需要定义长期 renderer contract，又不能把 application loop 或 scene renderer 实现细节带入公共边界。 |
| Capability downgrade 必须进入 diagnostics | optional feature 不可 silent fallback；required miss 直接失败。 |
| XRViewArray 在 RF-01 保留输出合同 | RF-01 不执行 XR，但必须提前阻止非 XR 路径把 multi-view 输出误当单 swapchain/viewport。 |
| `FrameToken` 由 lifecycle mint/expire | 防止 frame slot/serial/resource identity 在 submit/abort/retire 后被继续使用。 |
| Registry descriptor 从第一版就带 plugin identity | RF-17 可扩展 lifecycle/extension registry，不需要替换 registry 形状。 |
| Pipeline instance 必须经 `IPipeline::CreateInstance()` 创建 | 防止 runtime/application 直接 new concrete pipeline，避免 RF-01 抽象变成名义接口。 |

## 被依赖

- RF-02 scene product path migration。
- RF-03 FrameGraph/resource declaration/access and imported-output validation。
- 后续 render runtime composition、pipeline registry、plugin lifecycle。
