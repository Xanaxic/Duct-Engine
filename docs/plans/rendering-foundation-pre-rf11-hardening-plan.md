# Rendering 地基 RF-11 前硬化计划（pre-RF-11 hardening）

> Status: active plan（仅本人确认后才执行；本文件只描述要改什么、怎么改，不含实现）
> Depends on: RF-00 → RF-10
> Blocks: RF-11（D3D12 resource/draw parity）
> Scope: 把 RF-00..RF-10 地基里"已定义未承重 / 不一致 / 文档滞后"的项收口，确认地基达工业化后再进 RF-11
> Language: Chinese

## 0. 这份计划要解决什么

RF-00..RF-10 已落地，深度评审结论：方向专业、可承重，**不是 demo 级**，但有三类问题必须在 RF-11 前处理：

1. **架构闭合**：FrameGraph 当前只规划不执行；两条声明过的扩展接缝（registry / frame phase）0 引用未承重。
2. **一致性**：个别 public API 不走 `Result<T>`。
3. **可观测/文档**：RHI 缺线程安全与版本声明，部分 arch doc 滞后。

本计划**不引入新功能**，不提前做未来批次（D3D12 draw=RF-11、post chain=RF-13、LOD/GPU-driven=RF-15、pipeline blob=RF-11/12）。目标是"把已建的地基钉死，去掉会污染长期架构的悬空接缝"。

## 1. 非目标

- 不做 D3D12 resource/draw parity（RF-11）。
- 不做 TAA/bloom/post chain（RF-13）、LOD/instancing/GPU-driven（RF-15）、pipeline blob 持久化（RF-11/12）。
- 不实现物理 staging ring / async transfer queue（已文档化为后续）。
- 不为兼容旧 schema 写 runtime 双读；旧资产仍走显式拒绝 + cook（RF-12）。

## 2. 批次总览

| 批次 | 主题 | 优先级 | 风险 | 是否 RF-11 硬前置 |
|---|---|---|---|---|
| H1 | FrameGraph 执行闭合或显式降级 | P0 | 中 | 是 |
| H2 | registry / frame phase 接线或显式降级 | P0 | 中 | 是 |
| H3 | TraditionalGeometryBackend 边界与删除 gate | P1 | 低 | 否 |
| H4 | frame_graph `Create*` 错误处理一致性 | P1 | 低 | 否 |
| H5 | RHI 线程/版本声明 + 文档同步 | P2 | 低 | 否 |

---

## H1 — FrameGraph 执行闭合或显式降级（P0）

**问题**：`FrameGraphCompilePlan` 已生成 barrier/aliasing/cull/queue，但 backend 不下发；真实跨 pass 状态转换靠 RHI render-pass attachment `finalState`，forward 全程无手工 barrier。即 macro-plan §6.6"FrameGraph 是 sync 最终 owner"未闭合，RF-15 GPU-driven 强依赖此能力。

**证据**：`engine/rendering/frame_graph/frame_graph_compile_plan.h`（plan 有字段）；`pipelines/forward` 0 处 barrier/transition；RF-09 closeout 自述"barrier/queue plan 尚未由 backend 执行，sharing off"。

**要改（二选一，先定方向）**：
- 方案 A（推荐，闭合）：让 forward + tonemap 的 transient/imported 资源转换由 compile plan 驱动 Vulkan `vkCmdPipelineBarrier2`，attachment finalState 仅作 import 边界；新增 barrier 执行单测 + 移除 pass 内私自 transition。
- 方案 B（降级，省工）：把 §6.6 显式拆成"compile=now / execute=RF-11"，在 macro-plan、CODEBASE_REALITY、RF-11 spec 写清 FrameGraph 当前只验证不下发，RF-11 内闭合，并加防绕过断言。

**验收**：方向 A——Vulkan golden 用 framegraph barrier 跑通且无 pass 私自 barrier；方向 B——三处文档一致声明，RF-11 spec 列为前置。

---

## H2 — registry / frame phase 接线或显式降级（P0）

**问题**：`RenderRegistry`、`RenderFrameParticipant`/`UiLayoutPhase` 已定义但全仓 0 引用；`render_runtime` CMake 硬链 `forward`。"pipeline owns composition"扩展模型未承重。

**证据**：`render_core/render_registry.h`、`render_runtime/CMakeLists.txt` 硬链 forward；grep 无消费者。

**要改（二选一）**：
- 方案 A：`RenderRuntimeInstance::Create` 经 registry+capability 选 pipeline；editor composite frame 走 phase 枚举。
- 方案 B：明确单 pipeline=v0，registry/phase 标 `// reserved seam, wired in RF-17/RF-02b` 并写进 CODEBASE_REALITY，去掉"已实现"暗示。

**验收**：A——加 pipeline 经 registry 解析单测；B——文档与注释一致，不残留死接缝错觉。

---

## H3 — TraditionalGeometryBackend 边界（P1）

**问题**：forward 仍桥旧 Vulkan 固定顶点路径，是产品路径。**改**：标 `[[deprecated]]` 删除 gate；删除时机绑 RF-11/RF-15 写进 CODEBASE_REALITY。**验收**：注释+文档明确"RF-11 后删除"。

## H4 — frame_graph Create* 一致性（P1）

**问题**：`CreateTexture/CreateBuffer` 返 `ResourceHandle` 非 `Result`。**改**：改 `Result<ResourceHandle>` 或文档"never fail, invalid 即 err"；同步调用点。**验收**：创建失败可上报，全仓一致。

## H5 — RHI 声明 + 文档同步（P2）

**改**：`rhi_device.h` 加线程契约注释 + `RHI_API_VERSION`；`RhiResourceLeakReport` 接 VMA/D3D12MA 或标 stub；arch doc 03e/03g/03h 升 `v0` 走 archmap。**验收**：archmap 全过。

## 3. 完成定义

H1+H2 收口（实现或显式降级）→ 地基可进 RF-11；H3/H4/H5 同批或紧随。完成移入 `archive/`。
