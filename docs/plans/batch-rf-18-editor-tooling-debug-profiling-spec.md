# Batch RF-18 — Render Stack Editor, Diagnostics, Debug, and Profiling Spec

> **Status**：active executable spec
> **Depends on**：RF-17 direction gates as applicable；core tooling slices may proceed earlier only when
> their real public data source already exists。
> **Architecture authority**：
> [`ADR-0003`](../adr/0003-render-stack-scene-pipeline-and-extension-boundaries.md) and
> [`Render Stack Architecture Convergence Plan`](render-stack-architecture-convergence-plan.md)
> **Scope**：render settings、ResolvedRenderStack inspection、semantic/dependency diagnostics、debug
> views、GPU profiling、capture/fault artifacts、asset preview、golden tooling、render-thread proof、
> transactional shader hot reload。
> **Language**：Chinese

## 1. 目标

把渲染架构变成可观察、可调试、可编辑、可验证的生产工具链。

RF-18结束后，开发者不需要阅读raw logs或private Forward state即可回答：

- 当前项目选择了哪个RenderStack/Quality/Look？
- Resolver为何选择或拒绝某个technique/feature/material？
- 每个semantic由谁生产、谁消费、生命周期是什么？
- 一个RenderItem为何走Traditional、GPU-driven或Mesh Shader route？
- 当前View purpose、history scope和auxiliary views是什么？
- 每个pass/feature的GPU成本、resource lifetime和错误是什么？
- shader hot reload失败后是否保留旧working package？
- golden来自哪个stack hash、platform、backend、camera和deterministic profile？

## 2. 非目标

- 不让Editor UI include backend-private headers。
- 不用fake panels或static mock text代替real diagnostics。
- 不让labs成为production dependency。
- 不把RenderDoc/PIX/vendor crash tools变成必须存在的hard dependency。
- 不把RenderStack结构变更做成active-frame即时mutation。
- 不把shader hot reload等同于extension unload。
- 不实现arbitrary live shader graph editing UX。
- 不在underlying resolver/semantic/geometry route尚不存在时伪造对应Inspector。
- 不把工具UI设计成无边界的developer dump；必须有清晰产品信息层级。

## 3. 当前仓库事实

- `editor-app/**`拥有正式Editor product entry。
- DGUI/editor framework/widgets已存在。
- rendering diagnostics/profiling/debug modules尚未形成完整公共合同。
- current Editor已能显示viewport、analytic grid、selection outline和部分failure banner。
- FrameGraph已有debug dump基础。
- rendering_lab是opt-in deletable leaf。
- RF-13～RF-16计划引入semantic、history、lighting/environment和geometry routing。
- RF-17公共extension实现仍deferred。
- `RenderFrameSnapshot`/render thread与shader hot reload仍需真实产品证明。

## 4. Real entry path

```text
Editor product UI
  -> project RenderStack / Quality / Look settings
  -> RenderStackResolver request / result
  -> public render diagnostics snapshots
  -> semantic / view / route / graph / profiler data
  -> editor panels and overlays
  -> optional capture / fault / golden / hot-reload tools
```

Hard invariants:

- Editor只读public immutable diagnostics snapshots。
- UI不持有RHI/pipeline/private pointers跨帧。
- stack structural edit触发validated re-resolution和drained pipeline recreation。
- failed resolution保留last-known-good active pipeline并显示错误；不能half-swap。
- profiler/debug/capture availability明确。
- labs保持downward-only leaf。
- main->render handoff使用immutable snapshot。
- shader hot reload是transactional。
- deterministic golden记录stack hash和所有影响输出的输入。

## 5. File targets

- `editor-app/**`
- `engine/rendering/render_core/**`
- `engine/rendering/render_runtime/**`
- `engine/rendering/debug/**`
- `engine/rendering/profiling/**`
- `engine/rendering/frame_graph/**` only for public debug snapshot
- `engine/rendering/shader_system/**`
- `labs/rendering_lab/**`
- `tools/**`
- `tests/unit/rendering/**`
- `tests/integration/rendering/**`
- `tests/data/rendering/golden/**`
- relevant docs

New engine targets require current default-product consumers。

## 6. Public diagnostics contracts

Define only when backed by real owners：

- `RenderSettingsModel`
- `RenderStackResolutionRequest`
- `ResolvedRenderStackSnapshot`
- `RenderStackResolutionDiagnostic`
- `RenderDependencyEdge`
- `RenderConflictDiagnostic`
- `RenderSemanticSnapshot`
- `RenderSemanticProducerSnapshot`
- `RenderSemanticConsumerSnapshot`
- `RenderViewSnapshot`
- `GeometryRouteSnapshot`
- `MaterialCompatibilitySnapshot`
- `RenderFrameDiagnosticsSnapshot`
- `RenderProfilerFrame`
- `GpuPassTiming`
- `GpuResourceLifetimeSnapshot`
- `FrameCaptureRequest`
- `FrameCaptureAvailability`
- `GpuFaultArtifact`
- `DebugViewDescriptor`
- `DebugViewRegistry`
- `GoldenCaptureConfig`
- `GoldenCompareResult`
- `DeterministicRenderProfile`
- `RenderFrameSnapshotHandoff`
- `RenderThreadRecordingResult`
- `ShaderHotReloadTransaction`
- `RenderingLabGraduationChecklist`

Snapshots must use stable ids/versions and copied/owned data。

They must not expose：

- `ForwardRenderPipelineInstance*`
- `TraditionalGeometryBackend*`
- raw `FrameGraphBuilder*`
- live RHI handles except opaque diagnostic ids with explicit lifetime
- editor pointers
- mutable registries

## 7. Editor surfaces

### 7.1 Render Stack settings

Show separately：

```text
Render Stack Asset
Quality Profile
Look Profile
Active Pipeline Family
Resolution status
Pending restart/recreate state
```

Do not merge all fields into one undifferentiated “Renderer Profile” page。

Structural changes：

- validate request；
- show dependency/capability errors；
- drain/recreate pipeline only on explicit apply；
- preserve last-known-good pipeline on failure；
- mark Scene/Project dirty according to actual owner。

Look-only changes may apply through their declared runtime/volume path without rebuilding structural stack。

### 7.2 Resolved Render Stack Inspector

Show：

- stack asset id/version/hash；
- selected pipeline；
- enabled modules；
- resolved techniques and fallback chains；
- material model support；
- required/provided semantics；
- quality/platform decisions；
- cook/shader variant provenance；
- downgraded optional capabilities；
- unresolved errors。

### 7.3 Dependency / conflict graph

Visualize：

- extension/module dependencies；
- domain cardinality；
- conflicts；
- semantic producer/consumer edges；
- view-purpose compatibility；
- shared-service coalescing。

The graph must come from resolver data, not ad hoc UI reconstruction。

### 7.4 Semantic resource viewer

For each semantic：

- id/version；
- scope；
- format/space；
- extent/sample/history；
- producer；
- consumers；
- current FrameGraph resource/debug name；
- availability；
- invalidation reason。

### 7.5 View / ViewFamily inspector

Show：

- purpose；
- camera/output；
- parent/auxiliary relation；
- history identity；
- active features/techniques；
- XR/multiview applicability；
- visibility and jitter state。

### 7.6 Geometry routing view

Show per aggregate and optional selected entity：

- requested/preferred technique；
- resolved technique；
- fallback reason；
- asset payload compatibility；
- material/pass compatibility；
- GPU capability；
- culling/compaction metrics；
- ObjectMask/Shadow/Velocity participation。

### 7.7 Material / shader inspector

Show：

- material model/schema；
- supported pipeline/techniques；
- compiled variants；
- missing pass variants；
- cook provenance；
- shader package/reflection compatibility；
- estimated variant and runtime cost。

### 7.8 FrameGraph / profiler

Show：

- pass order；
- resource producer/consumer；
- transient lifetime/aliasing；
- queue/barrier；
- per-pass GPU timing；
- per-feature aggregate cost；
- history and persistent resources；
- culled passes；
- backend markers。

### 7.9 Debug views

Minimum candidate views, only as underlying semantics exist：

- SceneDepth device/linear；
- normals/material properties；
- motion vectors；
- object/selection mask；
- HZB；
- light clusters；
- shadow atlas；
- indirect diffuse/specular；
- sky/IBL；
- aerial perspective；
- material model/classification；
- geometry route；
- overdraw placeholder only with real implementation。

### 7.10 Capture / fault

Optional integrations：

- RenderDoc / Vulkan；
- PIX / D3D12；
- D3D12 DRED/device removed；
- Vulkan fault diagnostics；
- optional vendor crash dump。

Unavailable integrations return typed availability and explanation。

## 8. Golden and deterministic profiles

`DeterministicRenderProfile` must lock or record：

- RenderStackAssetId/version；
- ResolvedRenderStackHash；
- QualityProfile；
- LookProfile；
- backend/GPU capability profile；
- shader/cook versions；
- scene/asset versions；
- camera/view purpose/extent；
- time/seed/weather；
- exposure；
- jitter/history reset；
- dynamic resolution；
- async variability policy；
- output color/display contract。

At minimum keep independent golden sets for：

```text
ReferencePbrDesktop
StylizedDesktop
```

A golden captured without stack hash/provenance is invalid。

## 9. Render-thread proof

RF-18 must prove one real worker-side recording path：

1. Product/main side builds immutable RenderFrameSnapshot or equivalent packet。
2. Snapshot contains no borrowed mutable Editor/Scene/Application state。
3. Worker/render thread records at least one real FrameGraph/command-list path。
4. Main-side mutation after handoff cannot alter recorded data。
5. Resize/recreate、abort、device-lost and shutdown cross-thread ownership are explicit。
6. Diagnostics preserve the source stack/view/frame identity。

The existence of a thread, job or `RenderPipelineInstance` alone is not proof。

## 10. Shader hot reload transaction

Flow：

```text
tooling trigger/watch
  -> compile candidate
  -> validate package/reflection/layout/material/pass compatibility
  -> prepare dependent pipeline variants
  -> frame-boundary/drained atomic swap
  -> keep old package on any failure
  -> publish diagnostics/provenance
```

Rules：

- no half-swapped package；
- no active-frame mutation；
- failed reload does not invalidate last-known-good；
- Material/RenderStack compatibility is rechecked；
- hot reload is not extension unload；
- shipping runtime need not include watchers/compiler。

## 11. Rendering lab graduation

A lab can explore provisional implementation, but graduation requires：

- implementation moved into correct `engine/` owner；
- product consumer；
- public/neutral contract；
- unit/integration/GPU tests；
- Vulkan/D3D12 applicability；
- diagnostics；
- docs；
- lab remains deletable；
- no product dependency on `labs/**`。

## 12. Implementation order

1. Define public immutable diagnostics snapshot conventions。
2. Implement base render diagnostics panel from current real runtime/lifecycle data。
3. Add RenderStack settings/resolution UI only when resolver exists。
4. Add Resolved Stack inspector。
5. Add semantic producer/consumer viewer。
6. Add View/ViewFamily inspector。
7. Add geometry route/material compatibility inspectors as RF-15/16 land。
8. Add FrameGraph resource/pass viewer and GPU profiler。
9. Add debug view registry backed by real semantic resources。
10. Add capture/fault availability and artifacts。
11. Add asset preview that selects an explicit stack/view purpose。
12. Add deterministic golden capture/compare/update tooling。
13. Add ReferencePbrDesktop + StylizedDesktop independent golden management。
14. Harden rendering_lab graduation checks。
15. Deliver render-thread immutable snapshot proof。
16. Deliver transactional shader hot reload。
17. Add performance/variant budgets and regression reports。

## 13. Error handling

Fail visibly for：

- editor asks for unavailable profiler/capture/debug semantic；
- diagnostics snapshot references expired live object；
- stack resolution/recreate fails；
- partial stack/pipeline swap；
- debug view consumes undeclared resource；
- semantic contract/version mismatch；
- geometry route data unavailable but UI labels it active；
- golden lacks deterministic stack/profile/provenance；
- GPU fault artifact cannot be written；
- lab/product include boundary violation；
- render thread reads mutable state after handoff；
- failed hot reload replaces old package；
- structural setting changes mutate active frame。

No fake success panels、silent unavailable integration or log-only fatal diagnostics。

## 14. Tests

Cover：

- snapshot ownership/lifetime；
- stack resolution diagnostics projection；
- last-known-good pipeline preserved after failed apply；
- semantic graph data；
- view-purpose data；
- geometry route/material compatibility projection；
- profiler aggregation；
- FrameGraph lifetime snapshot；
- debug view registry validation；
- unavailable capture typed state；
- golden provenance/hash enforcement；
- ReferencePbrDesktop and StylizedDesktop golden separation；
- rendering_lab boundary；
- GPU fault artifact schema；
- render-thread snapshot immutability；
- worker-side real recording；
- abort/resize/device-lost handoff；
- shader hot reload success/failure atomicity。

Required targets evolve with real features：

```text
duct_test_render_diagnostics
duct_test_render_stack_editor
duct_test_render_debug
duct_test_profiling
duct_test_golden
duct_test_render_thread_snapshot
duct_test_shader_hot_reload
```

Do not create empty targets before corresponding real data source/product consumer exists。

## 15. Verification

```powershell
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --preset debug-msvc-vcpkg-ninja
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-msvc-vcpkg-ninja
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-msvc-ninja-no-benchmark --output-on-failure --no-tests=error -R "^duct_test_(render_diagnostics|render_stack_editor|render_debug|profiling|golden|render_thread_snapshot|shader_hot_reload)$"
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --preset debug-msvc-vcpkg-ninja-gpu-assets
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-msvc-vcpkg-ninja-gpu
python tools\ci\run_gpu_rendering_gate.py --preset debug-gpu --manifest tools\ci\rendering_gpu_gate_manifest.json --strict-no-skips
python tools/check_include_boundaries.py
archmap check
archmap generate
archmap check --generated
pytest tools/archmap/tests
git diff --check
```

## 16. Acceptance criteria

- Renderer failures and active configuration are understandable through public diagnostics。
- Resolved Stack、semantics、views、geometry routes and material compatibility are inspectable。
- GPU pass/resource/feature costs are visible。
- structural stack changes are validated、drained and atomic。
- last-known-good pipeline/shader package survives failures。
- capture/fault tools report availability accurately。
- goldens bind to deterministic stack/profile/provenance。
- two first-party stacks have independent evidence。
- rendering_lab remains a leaf。
- real worker-side recording proves immutable handoff。
- Editor includes no backend-private render headers。

## 17. Stop conditions

- UI fabricates resolver/semantic/route state。
- editor directly reads Forward/private fields。
- settings merge stack、quality、look and environment into one giant object。
- structural edits mutate active frame。
- diagnostics hold live pointers/RHI handles across frames。
- golden lacks stack hash or deterministic profile。
- failed reload half-swaps resources。
- render-thread path reads mutable Scene/Editor state。
- lab becomes production dependency。
- feature/debug tool is marked supported without a real backend/resource path。
