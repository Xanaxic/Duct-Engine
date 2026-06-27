# Batch RF-00 — Rendering Architecture Lock Spec

> Status: active executable spec
> Source macro plan: `docs/plans/rendering-industrial-foundation-plan.md`
> Scope: Duct Engine industrial rendering foundation, architecture lock before code migration
> Language: Chinese

## 1. 目标

锁定最终工业化渲染地基的公共方向，先把命名、模块边界、旧路径处理、D3D12 parity、FrameGraph ownership、schema/versioning 和验证门槛写进当前活跃文档。RF-00 是后续 RF-01 到 RF-19 的入口闸门，不写运行时代码。

完成后，后续执行者不能再把当前 `ScenePreviewRenderPath` / `SceneRenderer` / Vulkan-only 路径当成最终架构，也不能用旧 plan 或局部 helper API 绕开本计划。

## 2. 非目标

- 不创建新的 C++ module、CMake target 或 runtime API。
- 不实现 `render_core`、`render_runtime`、pipeline、FrameGraph v1、D3D12 draw parity。
- 不为了让旧 `rendering-technique-seams-architecture-plan.md` 继续并行而保留双路线；它只能作为设计背景。
- 不改生成物 `docs/architecture/MAP.md`、`docs/architecture/architecture.json`、`docs/architecture/05-infrastructure/module-registry.md`，除非本批真的修改 architecture front-matter。

## 3. 当前 repo 事实

- `docs/architecture/CODEBASE_REALITY.md` 说明 `application`、`scene-renderer`、`rhi`、`rhi-dispatch`、`vulkan`、D3D12 clear-present、`frame-graph`、`gpu-upload`、`gpu-resource-bridge` 都是真实/v0 代码。
- `engine/application/scene_preview_render_path.*` 当前仍是 scene preview/product scene 的真实入口，且 application 层持有较多 shader/pipeline/material/sky 细节。
- `engine/rendering/scene_renderer/**` 当前输出 draw command，持有 GPU mesh/material/texture/environment cache，是迁移源，不是最终 ownership。
- `engine/rendering/rhi/**` 已有 backend-neutral contract；`engine/rendering/d3d12/**` 是 public backend participant，但 resource/draw path 仍显式 unsupported。
- `engine/rendering/frame_graph/**` 是 builder-only v0，当前不拥有自动 barrier、aliasing、pass culling。
- `docs/plans/rendering-technique-seams-architecture-plan.md` 是旧方向文档；本批应把它标为被工业化宏计划吸收，不再作为 active execution source。

## 4. 真实入口路径

RF-00 锁定后续产品 scene rendering 的唯一目标路径：

```text
ApplicationDesc / Project Render Settings
  -> RenderSetupDesc
  -> RenderSetup validation + capability negotiation
  -> RenderRuntimeInstance / RenderFrameLifecycle
  -> app::IRenderPath adapter
  -> FrameGraph compile/execute
  -> RHI dispatch/backend submit/present
```

硬不变量：

- `duct::app::IRenderPath` 只是 application adapter，不是 renderer 内部主抽象。
- renderer 内部主抽象命名为 `IRenderPipeline` / `RenderPipelineInstance`。
- scene product rendering 必须经过 `RenderSetup`；clear/triangle/textured_quad 只能作为 lab/test/sample 或 backend smoke，不是产品并列主路径。
- FrameGraph 是 frame resource state、pass scheduling、barrier/lifetime/aliasing 的最终 owner。
- Vulkan 和 D3D12 都是 public backend participant；不能把 Vulkan 能跑当作 shared RHI contract 已完成。

## 5. 文件范围

本批只允许改文档：

- `docs/plans/rendering-industrial-foundation-plan.md`
- `docs/plans/rendering-technique-seams-architecture-plan.md`
- `docs/architecture/CODEBASE_REALITY.md`
- `docs/architecture/01-core/03a-rendering-rhi.md`
- `docs/architecture/01-core/03b-gpu-resource-bridge.md`
- `docs/architecture/01-core/03c-rendering-scene.md`
- `docs/architecture/01-core/03d-gpu-upload.md`
- `docs/architecture/01-core/03g-gpu-memory.md`
- `docs/architecture/02-systems/16-post-processing.md`
- `docs/architecture/02-systems/gpu-feature-profile.md`
- `docs/architecture/02-systems/06a-asset-identity-database.md`
- `docs/architecture/02-systems/06c-cook-pack-pipeline.md`
- `docs/architecture/05-infrastructure/12-application.md`
- `docs/architecture/05-infrastructure/28-testing.md` if present
- `docs/engineering/project-coding-overrides.md` only if rendering-specific anti-shortcut rules are missing

## 6. 实施步骤

1. Re-read current `AGENTS.md`, `CODEBASE_REALITY.md`, relevant architecture docs, and both active rendering plans.
2. Check whether any referenced architecture doc already has front-matter fields affected by the final rendering target.
3. Update the macro plan if it still leaves ambiguity on:
   - `IRenderPath` vs `IRenderPipeline`
   - `RenderSetup` as scene product entry gate
   - clear/triangle/textured_quad final ownership
   - D3D12 parity wording
   - FrameGraph final ownership
   - runtime no implicit compatibility for old schema
   - plugin manifest/version/lifecycle, not callback list
4. Mark `rendering-technique-seams-architecture-plan.md` as absorbed background, not a parallel execution plan.
5. Add or tighten architecture docs only where the public current/future contract is stale.
6. If any architecture front-matter or architecture-visible target metadata changes, run the ArchMap gate and include regenerated outputs.

### 6.1 错误处理

- If current repo evidence contradicts a macro-plan claim, update the plan or stop; do not write around the contradiction.
- If an architecture-visible doc change needs ArchMap but ArchMap fails, do not declare RF-00 complete.
- If the old seams plan still reads as an active execution source after this batch, treat that as a doc failure.
- If a reviewer cannot identify the product scene rendering entry path from the updated docs, RF-00 remains incomplete.

## 7. 文档同步规则

- If only active plan prose changes: no ArchMap generation required.
- If `docs/architecture/**/*.md` front-matter, dependency markers, status markers, or target ownership changes: run the full ArchMap gate.
- Do not hand-edit generated outputs as source.

## 8. 验证

Docs-only baseline:

```powershell
git diff --check
```

If architecture front-matter or architecture-visible dependencies changed:

```powershell
archmap check
archmap generate
archmap check --generated
pytest tools/archmap/tests
git diff --check
```

If `archmap` is not installed:

```powershell
python -m archmap.cli check
python -m archmap.cli generate
python -m archmap.cli check --generated
pytest tools/archmap/tests
git diff --check
```

## 9. 接受标准

- Active plans clearly say `rendering-industrial-foundation-plan.md` is the execution source.
- Old seams plan cannot be read as a parallel implementation route.
- D3D12 is explicitly treated as a public backend parity target, not a proof-only backend.
- Product scene rendering is explicitly routed through `RenderSetup` / `RenderFrameLifecycle`.
- No doc implies runtime silent compatibility for old material/mesh/shader/cook schema.
- No new top-level docs directory is created.

## 10. 停止条件

- If current repo evidence contradicts the macro plan’s target module boundary, stop and update the plan before continuing to RF-01.
- If two plausible architecture directions would create different public contracts, ask the user instead of choosing silently.
- If RF-00 cannot make old plan precedence unambiguous, do not start RF-01.
