# Rendering 地基 RF-11 前硬化计划（pre-RF-11 hardening）

> Status: implemented in current hardening batch（2026-06-29；保留为计划/审计记录）
> Depends on: RF-00 → RF-10
> Blocks: RF-11（D3D12 resource/draw parity）
> Scope: 把 RF-00..RF-10 地基里"已定义未承重 / 不一致 / 文档滞后"的项收口，确认地基达工业化后再进 RF-11
> Language: Chinese
> Repo audit: 2026-06-29（按当前源码与架构文档复核）

## 0. 这份计划要解决什么

RF-00..RF-10 已落地，深度评审结论：方向专业、可承重，**不是 demo 级**。本批选择长期路线而不是最小化补丁，已把 RF-11 前最容易污染架构边界的悬空接缝收口：

1. **架构闭合**：FrameGraph 对当前 backed texture/backbuffer/history/imported barrier 执行已闭合；unbacked transient texture barrier 与 queue sync point 显式失败，物理 transient allocation / async queue 留后续。
2. **扩展接缝定性**：render runtime 改为 provider registry + `RenderPipelineId` 创建 pipeline；Forward 通过独立 runtime provider adapter 由 app/editor 显式注册。
3. **一致性与可观测/文档**：FrameGraph declaration `Create*` API 改为 `Result<ResourceHandle>`；RHI 增加 API version、owner-thread/recording/transition ownership 合同；架构文档/frontmatter 同步。

本计划**不引入新功能**，不提前做未来批次（D3D12 draw=RF-11、post chain=RF-13、LOD/GPU-driven=RF-15、pipeline blob=RF-11/12）。目标是"把已建的地基钉死，去掉会污染长期架构的悬空接缝"。

## 1. 非目标

- 不做 D3D12 resource/draw parity（RF-11）。
- 不做 TAA/bloom/post chain（RF-13）、LOD/instancing/GPU-driven（RF-15）、pipeline blob 持久化（RF-11/12）。
- 不实现物理 staging ring / async transfer queue（已文档化为后续）。
- 不为兼容旧 schema 写 runtime 双读；旧资产仍走显式拒绝 + cook（RF-12）。

## 2. 批次总览

| 批次 | 主题 | 优先级 | 风险 | 是否 RF-11 硬前置 |
|---|---|---|---|---|
| H1 | FrameGraph barrier/queue plan 执行闭合或显式降级 | P0 | 中 | 已选 A：当前 backed texture/backbuffer barriers 执行闭合，queue sync 显式拒绝 |
| H2 | registry / frame phase 接线或显式降级 | P1 | 中 | 已选 A：runtime provider registry + Forward adapter |
| H3 | TraditionalGeometryBackend 边界与删除 gate | P1 | 低 | 保持内部桥，删除 gate 继续绑定 RF-11/RF-15 后续 |
| H4 | frame_graph `Create*` declaration API 一致性 | P2 | 低 | 已选 A：`Result<ResourceHandle>` |
| H5 | RHI 线程/版本声明 + 文档同步 | P2 | 低 | 已实现 |

---

## H1 — FrameGraph barrier/queue plan 执行闭合或显式降级（P0）

**批前问题**：`FrameGraphCompilePlan` 已生成 barrier / queue / aliasing / cull plan，`FrameGraph::Execute()` 也会按 live execution plan 调 pass callback；但 backend 当时还不消费 `plan.barriers` / `plan.queuePlan`。真实 GPU 状态转换仍由 RHI render-pass attachment `finalState`、`VulkanCommandList::BeginRendering()` 内部 image transition、upload/readback helper 等 backend-local 路径承担。即 macro-plan §6.6"FrameGraph 是 sync 最终 owner"在本批前尚未执行闭合，RF-15 GPU-driven / async queue / 更复杂 post chain 都依赖此能力。

**批前证据**：`engine/rendering/frame_graph/frame_graph_compile_plan.h` 定义 `FrameGraphBarrier` / `FrameGraphQueuePlan`；`engine/rendering/frame_graph/frame_graph_compile_plan.cpp` 生成 pass access transition 与 final-state policy barrier；`engine/rendering/frame_graph/frame_graph.cpp` 的 `Execute()` 当时只调用 pass callback；Forward / tonemap 通过 `ExecuteContext::ResolveAttachmentFinalState()` 把 plan 的 final state 填入 `RenderingInfo`，再由 Vulkan command list 局部 transition。

**实施决策**：
- 方案 A（闭合）：新增 backend-neutral barrier execution seam，让 forward + tonemap 当前涉及的 imported / persistent texture 状态转换由 compile plan 驱动 Vulkan `vkCmdPipelineBarrier2`；RHI render-pass attachment `finalState` 只保留为 render-pass end / import boundary 的局部事实。必须同步定义 D3D12 unsupported gate，不能只把 Vulkan 私有 barrier API 泄漏到 FrameGraph public contract。
- 已执行方案 A 的当前物理资源子集：`RHICommandList::TransitionTexture` + Vulkan Sync2/layout helper + FrameGraph pass/final barrier execution；queue sync 和 unbacked transient 以 `InvalidData` 明确拒绝。

**验收**：方案 A——Vulkan golden 用 FrameGraph barrier execution 跑通，forward/tonemap 不再依赖 pass-local 跨 pass transition；D3D12 明确 unsupported 或等价 plan consumer；新增单测覆盖 barrier 顺序与 final-state policy。方案 B——三处文档一致声明，RF-11 spec 列为前置/子任务，并有测试或断言防止新代码把 `plan.barriers` 当已执行事实。

---

## H2 — registry / frame phase 接线或显式降级（P1）

**原问题**：`RenderRegistry` 已定义并有 render-core 单测，但 product/runtime composition 尚未消费；`render_runtime` CMake 仍硬链 `forward`，`RenderRuntimeInstance::Create()` 直接构造 `ForwardRenderPipeline`。`RenderFrameParticipant` / `UiLayoutPhase` 不是 0 引用：它们已被 render-core snapshot/order 测试和 editor composite frame order 校验使用；缺口是 phase order 还不是 render runtime 的实际调度 owner。

**证据**：`engine/rendering/render_core/render_registry.h` 定义 registry；`engine/rendering/render_runtime/CMakeLists.txt` PUBLIC 链接 `duct_render_pipeline_forward`；`engine/rendering/render_runtime/render_runtime_instance.cpp` 直接构造 Forward；`editor-app/app/editor_render_path.cpp` 已调用 `BuildFrameParticipantOrder(RenderFrameKind::SceneWithUiComposite)` 校验 `UiLayoutPhase -> SceneViewportPhase -> UiDrawPhase`。

**实施决策**：
- 方案 A：`RenderRuntimeInstance::Create` 经 registry + capability 选择 pipeline，消除 runtime 对 Forward concrete target 的直接硬链；editor composite frame 不只校验 phase order，还由 runtime/composition 边界消费 phase order。
- 已执行方案 A 的 pipeline selection/provider 边界：runtime 通过 `RenderRuntimePipelineRegistry` + `RenderPipelineId` 创建 pipeline；Forward 由独立 provider adapter 注册，runtime public target 不再硬链 Forward。

**验收**：A——加 pipeline 经 registry 解析单测，render_runtime 不再 PUBLIC 硬链 forward concrete target；editor composite frame 的 phase order 由 runtime/composition 入口消费。B——文档与注释一致声明 single-pipeline v0 / registry reserved seam / phase-order current consumer，不残留"0 引用"或"已完整调度"错觉。

---

## H3 — TraditionalGeometryBackend 边界（P1）

**原问题**：forward 仍通过 `TraditionalGeometryBackend` 承载现有 Vulkan fixed vertex / indexed draw 产品路径。它是内部桥，不是 public renderer API，但仍是当前真实产品路径，不能用 `[[deprecated]]` 制造常规编译噪声或暗示调用方马上停用。

**实施决策**：保留内部桥身份，补强删除 gate：在 header/doc/CODEBASE_REALITY 写清"RF-11 D3D12 parity 后拆出 backend-neutral draw path；RF-15 GPU-driven/LOD 前不得继续扩大 fixed-vertex bridge contract"。若后续要加 deprecated，只在替代 backend path 已存在且产品路径已迁走后加。

**验收**：注释 + 03j/03k/CODEBASE_REALITY 明确删除触发条件；Forward public header 不暴露 fixed vertex stride、Vulkan-only draw payload 或 backend descriptor-set 假设。

## H4 — frame_graph Create* declaration API 一致性（P2）

**原问题**：`FrameGraphBuilder::CreateTexture/CreateBuffer/CreateAccelerationStructure/CreateScratchBuffer` 是 declaration API，当前返回裸 `ResourceHandle`；descriptor validation 多在后续 `Compile()` 阶段完成。这不等同于 RHI 资源创建失败，但 public API 语义容易被误读成 fallible create 却不走 `Result<T>`。

**实施决策**：
- 方案 A：把 declaration API 改为 `Result<ResourceHandle>`，在声明时拒绝明显非法 desc（空 extent、Undefined format、0-size buffer、非法 lifetime/output policy）。
- 已执行方案 A：调用点显式 `Unwrap()` 或错误传播；跨 pass 合同错误仍由 compile-time diagnostics 负责。

**验收**：A——调用点同步，非法 desc 在声明时可见失败。B——03a/API 注释/单测一致说明 declaration-vs-compile error boundary；不得再把该项描述成 RHI resource create failure。

## H5 — RHI 声明 + 文档同步（P2）

**原问题**：`RHIDevice` 已有大量方法级生命周期注释，但缺统一 class-level 线程/owner 契约；RHI public API 没有集中版本常量。`RhiResourceLeakReport` 结构与 Vulkan capture path 已存在，03g 也声明 split ledger；需要复核 D3D12MA/current clear-present slice 的报告边界，而不是简单说"未接"。`03e` / `03g` / `03h` front-matter 仍是 `status: planned`、`cmake_targets: []`，但正文已经包含多项 v0 事实。

**实施决策**：
- `rhi_device.h` 加统一线程/owner 契约注释，明确当前 public device 操作是否 render-owner-thread only、哪些 query 可跨线程、哪些必须在 BeginFrame/Submit/Abort 窗口内调用。
- 增加 `RHI_API_VERSION` 或等价 `kRhiApiVersion`，只表达 public RHI contract version，不替代 persisted asset/schema version。
- 复核 `RhiResourceLeakReport`：Vulkan committed/backing ledger 与 D3D12 clear-present slice 的 unsupported/stub 边界要在代码注释与 03g 中一致。
- 若修改 `docs/architecture/**/*.md` front-matter，把 03e/03g/03h 的 status/targets 更新为当前 v0 事实并走 archmap 流程。

**验收**：相关注释和 docs 一致；如改 arch front-matter，运行 `archmap check`、`archmap generate`、`archmap check --generated`、`pytest tools/archmap/tests`、`git diff --check`。

## 3. 完成定义

H1/H2/H4/H5 已按长期路线收口；H3 继续作为 Forward 内部桥删除 gate 跟踪，不扩大 public contract。RF-11 前仍不能把 FrameGraph 描述成完整跨资源/跨队列 GPU sync owner：当前闭合范围是 backed texture/backbuffer/history/imported barriers，physical transient allocation、buffer/AS barriers、async queue waits/signals 和 D3D12 resource/draw parity 仍是后续门槛。计划完成或废弃后可按 `docs/README.md` 移入 `archive/`。
