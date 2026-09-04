# Batch RF-15 — GPU-Driven Geometry and Hybrid Routing Spec

> **Status**：active executable spec
> **Depends on**：RF-14
> **Architecture authority**：
> [`ADR-0003`](../adr/0003-render-stack-scene-pipeline-and-extension-boundaries.md) and
> [`Render Stack Architecture Convergence Plan`](render-stack-architecture-convergence-plan.md)
> **Scope**：GPU Scene、instance/material/geometry indirection、HZB、GPU culling、indirect drawing、
> hybrid per-item geometry routing、coverage/pass-participation contracts、metrics/debug views。
> **Language**：Chinese

## 1. 目标

在现有 backend-neutral `RenderItemBatch`、FrameGraph、render residency 和 Forward pipeline
基础上，引入真实 `GpuDrivenIndexedGeometryTechnique`，并建立可同时容纳 Traditional、
GPU-driven、后续 Mesh Shader、skinning、terrain、particle 等路径的 hybrid geometry routing。

RF-15 结束后：

- GPU instance/material/geometry indirection与indirect draw产品路径真实运行；
- HZB/Depth Pyramid作为共享renderer service由FrameGraph构建；
- GPU frustum/occlusion culling与draw compaction有明确resource/hazard/metrics；
- Traditional indexed与GPU-driven indexed可以在同一帧、同一View中按item/batch共存；
- geometry route由`ResolvedRenderStack`中的policy、asset payload、material、view purpose和GPU
  capability确定；
- fallback chain预先解析、显式、可诊断，不是silent；
- depth、shadow、velocity、object/selection mask等辅助coverage不再要求上层重放indexed draw；
- Scene extraction仍然backend-neutral。

本批次不实现Mesh Shader；RF-16负责第三条真实geometry technique。

## 2. 非目标

- 不让SceneRenderer输出backend-specific draw/dispatch commands。
- 不把GPU-driven升级成整套新的Renderer/Pipeline。
- 不全局二选一 `Traditional` 或 `GPU-driven`。
- 不把CPU path叫“fallback”然后在运行时悄悄切换。
- 不实现Mesh Shader、virtual geometry或完整Nanite-like系统。
- 不绕过FrameGraph、residency、shader reflection或pipeline lifecycle。
- 不把Editor selection outline当前的`RenderOverlayMeshDraw`作为新geometry contract。
- 不在没有第二真实geometry technique进入产品路径前提前冻结公共extension SDK。
- 不要求所有material/view都必须走GPU-driven；不支持时应通过resolved route或显式compatibility error。

## 3. 当前仓库事实

- `RenderItemBatch` / `VisibilitySet` 是backend-neutral extraction输出。
- Forward当前通过internal `TraditionalGeometryBackend`生成indexed draws。
- current CPU frustum culling v0存在。
- FrameGraph支持graphics/compute/copy resource declarations、barriers和transient physicalization。
- render residency拥有typed mesh/material/texture/environment GPU records。
- current editor selection outline只能消费opaque static traditional indexed renderer-ready draws。
- RF-13应提供typed semantic catalog；RF-14应提供lighting/environment domain基础。
- 当前RHI/backend对indirect、storage、compute等实际capabilities必须编码复核，不得仅信计划文档。

## 4. Real entry path

```text
RenderScene / RenderItemBatch
+ View / ViewFamily
+ ResolvedRenderStack geometry policy
+ material pass participation
+ asset geometry payload
+ RHI capability report
  -> GeometryRouter
  -> TraditionalIndexedTechnique and/or GpuDrivenIndexedTechnique
  -> GPU Scene / indirection uploads
  -> Depth Pyramid
  -> compute culling + compaction
  -> indirect draw buffers
  -> Forward pipeline FrameGraph passes
```

Hard invariants:

- Geometry domain拥有draw/dispatch shape。
- route单位是item/batch，不是全局renderer开关。
- Scene/RenderScene数据不持有RHI draw handles。
- GPU Scene、indirection和indirect args是runtime state，不是persistent identity。
- persistent asset只保存versioned geometry payload与cook metadata。
- route selection在frame graph build前确定并进入diagnostics。
- explicit fallback由stack policy声明；未声明route不自动降级。
- HZB是shared service，多个消费者不得各建一份。
- object mask、depth、shadow、velocity等coverage由active geometry technique 提供。
- active frame中的route不因异步resource暂缺而悄悄变化；resource failure显式传播或按resolved policy处理。
- Vulkan与D3D12必须通过同一neutral geometry contract。

## 5. File targets

- `engine/rendering/geometry/**` or repo-consistent existing target
- `engine/rendering/geometry_backends/gpu_driven/**`
- `engine/rendering/geometry_backends/traditional/**` only when migration is justified
- `engine/rendering/scene_renderer/**` migration points
- `engine/rendering/pipelines/forward/**`
- `engine/rendering/frame_graph/**`
- `engine/rendering/render_core/**`
- `engine/rendering/render_residency/**`
- `engine/rendering/shader_system/**`
- `shaders/gpu_driven/**`
- `tests/unit/rendering/gpu_driven/**`
- `tests/unit/rendering/geometry/**`
- `tests/integration/rendering/**`
- relevant docs

New engine static libraries require a current default-product consumer and cannot be created just to mirror
the directory diagram。

## 6. Contracts to define

### 6.1 Geometry routing

- `GeometryTechniqueId`
- `GeometryTechniqueVersion`
- `GeometryTechniqueDescriptor`
- `GeometryRoutingPolicy`
- `GeometryRouteRequest`
- `ResolvedGeometryRoute`
- `GeometryCompatibilityReport`
- `GeometryRouteDiagnostics`
- `GeometryFallbackPolicy`

Descriptor must declare:

```text
supported render item kinds
supported material domains/models
supported view purposes
required asset payload blocks
required RHI capabilities
supported pass participation
produced coverage/semantics
shader/cook version requirements
```

### 6.2 Pass participation / coverage

- `GeometryPassPurpose`
- `GeometryPassParticipation`
- `GeometryCoverageRequest`
- `GeometryCoverageOutput`
- `ObjectMaskRequest`
- `ObjectMaskSemantic`
- `GeometryDepthPolicy`
- `GeometryVelocityPolicy`

Minimum pass purposes:

```text
Depth
Opaque
AlphaTest
Transparent
Shadow
Velocity
ObjectMask
ReflectionCapture
```

A technique may reject unsupported purposes. `ResolvedRenderStack` must catch required incompatibility before
a frame is submitted。

Selection outline target path:

```text
Editor selected SceneEntityIds
  -> ObjectMaskRequest
  -> each active geometry technique emits selected coverage
  -> ObjectMask semantic
  -> outline composite
```

RF-15 need not migrate every current Editor path in the first sub-batch, but it must establish the contract and
prove Traditional + GPU-driven object-mask coverage. New GPU-driven entities must not disappear from selection
feedback because the editor only knows indexed RHI handles。

### 6.3 GPU Scene and indirection

- `GpuScene`
- `GpuSceneFrameView`
- `GpuInstanceId` process-local/runtime only
- `GpuInstanceBufferLayout`
- `GpuMaterialIndirectionLayout`
- `GpuGeometryIndirectionLayout`
- `GpuSceneUploadPlan`
- `GpuSceneDiagnostics`

Persistent SceneEntityId / AssetId may be carried for diagnostics/mapping, but GPU indices are not serialized。

### 6.4 Culling and indirect execution

- `DepthPyramidService`
- `HzbResourceDesc`
- `CullingPassDesc`
- `GpuCullingPolicy`
- `IndirectDrawArgsLayout`
- `IndirectCommandRange`
- `DrawCompactionPolicy`
- `GpuDrivenMetrics`
- `GpuDrivenDebugView`

HZB semantic must define:

- source depth contract；
- mip reduction convention；
- reverse-Z convention；
- extent/mip policy；
- view scope/history expectations。

### 6.5 Explicit route examples

A valid resolved policy may be:

```text
Static opaque with GPU-driven-compatible material:
  GpuDrivenIndexed

Static opaque without required indirection payload:
  TraditionalIndexed, only if policy declares this fallback

Editor/debug immediate geometry:
  TraditionalIndexed

Skinned mesh:
  explicit unsupported in RF-15 or a named existing skinned route
```

A missing payload must never trigger an undocumented backend switch。

## 7. Implementation order

1. Audit real Vulkan/D3D12 indirect/compute/storage/copy capabilities。
2. Define geometry technique/routing/pass-participation contracts with Traditional as first real technique。
3. Adapt current Traditional path behind the geometry contract without exposing new public RHI draw data。
4. Build GPU Scene and versioned buffer layouts。
5. Add instance/material/geometry indirection upload through residency/upload lifecycle。
6. Add indirect args buffer and neutral command layout validation。
7. Add Depth Pyramid shared service through RF-13 depth semantic。
8. Add compute frustum culling。
9. Add occlusion culling and draw compaction。
10. Implement `GpuDrivenIndexedGeometryTechnique` for a constrained real material/item subset。
11. Add hybrid routing so unsupported/legacy items can use an explicitly resolved Traditional route。
12. Add depth/opaque/object-mask coverage for both techniques。
13. Add shadow/velocity participation where upstream contracts are available；otherwise mark exact gaps。
14. Add route/culling/compaction metrics and debug views。
15. Update real-content E2E to prove both pure GPU-driven and mixed scenes。
16. Update editor selection/object-mask path or record a blocking migration gate before RF-16。

## 8. Error handling

Fail visibly for:

- selected technique missing required RHI capability；
- route references unsupported item/material/view purpose；
- required asset payload or residency handle missing；
- GPU Scene/indirection index out of range；
- indirect args layout/backend mismatch；
- HZB source semantic missing/incompatible；
- reverse-Z/reduction contract mismatch；
- culling dispatch exceeds bounds；
- draw compaction overflow；
- required pass participation unavailable；
- fallback not declared in resolved stack；
- active route changes implicitly because an upload failed；
- mixed scene contains an item with no resolved route。

No implicit CPU fallback、no clear-only path、no stale previous-frame route reuse。

## 9. Tests

Cover:

- geometry descriptor validation；
- route determinism；
- per-item/batch mixed routing；
- fallback only when declared；
- unsupported material/view purpose；
- GPU Scene layout and identity-domain checks；
- indirection bounds；
- indirect args layout；
- HZB declaration/reverse-Z contract；
- compute culling/compaction；
- resource/hazard declarations through FrameGraph；
- Traditional and GPU-driven opaque output；
- Traditional and GPU-driven object-mask output；
- missing route/error diagnostics；
- pure GPU-driven real model gate；
- mixed Traditional + GPU-driven scene gate；
- Vulkan/D3D12 capability matrix；
- route/debug metrics。

Required targets:

```text
duct_test_geometry_routing
duct_test_gpu_scene
duct_test_gpu_driven
duct_test_visibility
duct_test_indirect
duct_test_hzb
duct_test_object_mask
duct_test_gpu_driven_real_model_e2e
duct_test_mixed_geometry_e2e
```

The GPU-driven E2E must assert the resolved route/metrics; it cannot pass while silently exercising only the
Traditional path。

## 10. Verification

```powershell
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --preset debug-msvc-vcpkg-ninja
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-msvc-vcpkg-ninja --target duct_test_geometry_routing
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-msvc-vcpkg-ninja --target duct_test_gpu_scene
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-msvc-vcpkg-ninja --target duct_test_gpu_driven
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-msvc-vcpkg-ninja --target duct_test_hzb
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-msvc-ninja-no-benchmark --output-on-failure --no-tests=error -R "^duct_test_(geometry_routing|gpu_scene|gpu_driven|visibility|indirect|hzb|object_mask)$"
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --preset debug-msvc-vcpkg-ninja-gpu-assets
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-msvc-vcpkg-ninja-gpu --target duct_fetch_gltf_samples
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-msvc-vcpkg-ninja-gpu
python tools\ci\run_gpu_rendering_gate.py --preset debug-gpu --manifest tools\ci\rendering_gpu_gate_manifest.json --strict-no-skips
python tools/check_include_boundaries.py
archmap check
archmap generate
archmap check --generated
pytest tools/archmap/tests
git diff --check
```

## 11. Acceptance criteria

- Traditional and GPU-driven are two real geometry techniques behind one neutral domain contract。
- both techniques can coexist in one frame。
- routing is deterministic and visible in diagnostics。
- GPU Scene/HZB/indirect resources use FrameGraph/residency lifecycle。
- Scene extraction remains backend-neutral。
- fallback is resolved and explicit。
- required pass participation is validated。
- object/selection mask no longer depends solely on editor replay of indexed RHI draws。
- pure and mixed real-content GPU gates prove actual routes。
- Vulkan/D3D12 capability and shader contracts remain aligned。

## 12. Stop conditions

- SceneRenderer emits backend-specific commands。
- one global `GeometryProvider` forces the whole frame into one backend。
- GPU-driven code directly mutates Forward private targets outside the geometry contract。
- HZB is duplicated per consumer。
- fallback is selected after a runtime failure without prior resolved policy。
- persistent files serialize GPU indices/indirect handles。
- selection outline adds a second GPU-driven-specific editor draw replay path。
- required shadow/depth/velocity/object-mask participation is ignored。
- real-model test can pass through Traditional only。
- FrameGraph cannot express required compute/indirect hazards and implementation proceeds anyway。
