---
id: render-pipeline-forward
layer: 6
title: Forward Render Pipeline
status: v0
path: engine/rendering/pipelines/forward/
group: renderer
cmake_targets: [duct_render_pipeline_forward, duct_render_pipeline_forward_runtime_provider]
depends_on: [core, platform, rendering-rhi, render-core, render-runtime, render-transient-runtime, scene-renderer, render-assets, post-processing, pipeline-cache, scene, camera, gpu-runtime, ecs, job-system, resource]
depends_on_planned: [gpu-memory, descriptor-bindless]
standards:
  layer-discipline: implements
  result-error-handling: implements
  stable-guid-identity: n/a
  versioned-persistent-format: n/a
  components-pure-data: n/a
---

# L6: Forward Render Pipeline

## 职责

`duct_render_pipeline_forward` owns the current product Forward PBR scene pipeline. It implements
the RF-01 `IRenderPipeline` / `RenderPipelineInstance` frame contract and consumes
`SceneRenderer::GetRenderItemBatch()` / `GetVisibilitySet()` as the public scene extraction input.
`duct_render_pipeline_forward_runtime_provider` is the narrow adapter that registers Forward with
`duct_render_runtime`; it depends on both targets, but `duct_render_runtime` does not depend back on
Forward.

RF-11.2 transient physicalization ownership also lives here: `ForwardRenderPipelineInstance` owns the
`TransientResourcePool`, binds it to the real `RenderFrameLifecycle`, and exposes only neutral
physicalization controls through render runtime. Application/editor code never owns or directly
mutates the transient pool.

The module still contains a `TraditionalGeometryBackend` bridge for the existing fixed vertex
format and indexed draw path used by the current Vulkan and D3D12 product paths. Shader bytecode and pipeline layout now come through the RF-08
ShaderLibrary / ShaderPackage / reflection-owned layout contract. The bridge is internal to the
forward pipeline and is not a public pipeline contract.

RF-06 material capability boundary: the current Forward pipeline explicitly supports only the
current `StandardPBR` material schema. `render_assets/material` owns the StandardPBR color-space,
explicit optional texture fallback resources, and Forward capability validation policy. Material
validation happens before GPU material upload; unknown schema/model, double-sided rendering, or
mismatched texture slot policy fail visibly. Opaque, alpha-mask, and alpha-blend StandardPBR modes
are routed through explicit Forward queues. Optional null texture slots use the StandardPBR
explicit texture fallback policy, but null/missing/corrupt material references and non-null
missing/corrupt texture references are hard errors rather than cache-owned fallback.

## 依赖

- `render-core`：pipeline id, instance lifecycle contexts, frame context and render frame snapshot.
- `render-runtime`：provider adapter implements `RenderRuntimePipelineProvider` and adapts Forward
  controls/diagnostics into runtime-neutral controls/diagnostics.
- `render-transient-runtime`：transactional FrameGraph physicalization, transient pool reuse and GPU
  Runtime transient ledger binding.
- `scene-renderer`：`RenderItemBatch` / `VisibilitySet` extraction. The migration draw-command
  accessor remains for legacy tests/metrics, not as this pipeline's input.
- `post-processing`：tonemap pass creation and execution; tonemap descriptor/sampler lifecycle is
  still routed through `gpu-runtime`.
- `rendering-rhi` / `frame_graph`：resources, backend profile, frame graph import/pass recording and
  command submission contracts.
- `pipeline-cache` / `duct_shader_system`：ShaderLibrary lookup, backend bytecode validation,
  reflection-owned pipeline layout descriptor and pipeline cache key compatibility schema.
- `platform`：current traditional backend still needs borrowed window/swapchain extent access for
  swapchain output.
- `gpu-runtime` / `render-assets` / `resource`：current typed
  mesh/material/texture/environment residency path used by the traditional backend.
- `ecs` / `job-system` / `scene` / `camera`：render-time extraction scheduling and camera source
  selection.

## 模块划分

| 文件 | 职责 |
|---|---|
| `forward_render_pipeline.h` | Public forward pipeline id and `IRenderPipeline` implementation. It does not expose shader paths, descriptor layouts, fixed vertex strides or backend descriptor-set assumptions. |
| `forward_render_pipeline_internal.h/.cpp` | Runtime-only assembly service, concrete `ForwardRenderPipelineInstance`, transient pool ownership and validation of backend support/resources. |
| `forward_pipeline_frame_state.h/.cpp` | Explicit Forward frame state machine: Ready -> FrameBegun -> Extracted -> GraphBuilt -> Ready/ShutDown. |
| `traditional_geometry_backend.h/.cpp` | Internal bridge for the existing Forward PBR / sky / tonemap execution path on Vulkan and D3D12; shader package lookup selects SPIR-V or DXIL by RHI backend, reflection-owned layout remains backend-neutral, opaque/alpha-test/transparent queues map to explicit pipeline state, and tonemap resource creation consumes explicit bytecode format instead of public `*Spirv` fields. FrameGraph declares SceneColor/SceneDepth as per-frame transient textures; the backend resolves their physical handles after physicalization and refreshes the tonemap input before execution. Only ViewportColor remains a persistent imported target and tracks cross-frame submitted state. Runtime-owned descriptors/samplers and tonemap resource retirement are handled here until later RF batches split the backend further. |
| `../forward_runtime_provider/forward_runtime_provider.h/.cpp` | Runtime provider adapter target. It exposes `CreateForwardRenderRuntimeProvider()`, validates the Forward pipeline id/registry descriptor match, creates the concrete Forward pipeline, and adapts `ForwardRuntimeControls` / frame diagnostics to the neutral render-runtime surface. |

## 接口

```text
RenderRuntimeInstance
  -> RenderRuntimePipelineRegistry::Create(kForwardRenderPipelineId)
  -> Forward runtime provider adapter
  -> ForwardRenderPipelineInstance::BeginFrame()
  -> ForwardRenderPipelineInstance::Extract()
       -> SceneRenderer::OnUpdate()
       -> RenderItemBatch / VisibilitySet
       -> TraditionalGeometryBackend internal draw conversion
  -> ForwardRenderPipelineInstance::BuildGraph()
       -> scene opaque+alpha-test / optional scene_transparent / sky / tonemap / final output slots
  -> ForwardRenderPipelineInstance::PhysicalizeFrameGraph()
       -> BuildPhysicalizationPlan / TransientResourcePool / GpuRuntime ledger sink
       -> resolve physical SceneColor / refresh tonemap input bind group
  -> ForwardRenderPipelineInstance::SubmitPhysicalizedFrame()
       or ForwardRenderPipelineInstance::AbortPhysicalizedFrame()
  -> ForwardRenderPipelineInstance::EndFrame()
```

The public forward contract is the pipeline id plus the neutral `RenderPipelineInstance` lifecycle.
`ForwardRuntimeControls` remains concrete pipeline state; application/editor code reaches equivalent
viewport/external-camera operations through `RenderRuntimePipelineControls` on
`RenderRuntimeInstance`, not by including forward internal headers or render-runtime exposing Forward
types.

The runtime-only assembly header carries a required non-null create-only `ShaderLibrary` borrow,
runtime service pointers, and explicit options required by the internal backend. It does not carry
raw shader directory strings. Product application/editor code must not include that internal header.

`ForwardRenderPipelineInstance` rejects illegal lifecycle order: Extract before BeginFrame, BuildGraph
before Extract, submitted EndFrame before BuildGraph, repeated Extract/Build after EndFrame, and any
call after Shutdown all return `Err`. `EndFrame(submitted=false)` is the abort closure and returns the
instance to Ready for the next frame.

## 设计决策

| 决策 | 理由 |
|---|---|
| Consume `RenderItemBatch` instead of public `DrawCommand` | RF-05 moves product rendering onto the RF-04 scene extraction contract; draw commands remain a backend-local migration result. |
| Keep the traditional backend internal | Current PBR/IBL/tonemap code can keep running while later RF batches replace the remaining fixed vertex/indexed draw bridge. RF-10+ must split/delete this bridge when allocator/residency and geometry backend ownership are ready; it is not a permanent public contract. |
| Use a separate Forward runtime provider adapter | Forward is the current built-in product pipeline, but runtime selection must stay registry/provider-driven. The adapter lets app/editor register Forward explicitly without making `duct_render_runtime` link or expose Forward concrete headers. |
| Use ShaderLibrary for product shaders | Forward pipeline fails visibly on missing package, missing variant, unsupported bytecode, or reflection/layout mismatch instead of constructing a default shader or manual layout fallback. |
| Gate product draw backends explicitly | Forward supports the Vulkan and D3D12 product paths only when the RHI feature profile supplies the required push constants, bind-group slots, and combined-image-sampler contract. Unsupported backends or missing capabilities return visible errors; no Vulkan fallback, clear-only path, or helper-only D3D12 gate is allowed. |
| Declare material model support explicitly | RF-06 prevents shader path strings or GPU cache defaults from becoming the material model support contract; the pipeline supports current StandardPBR only until later RF batches add more models. |
| Keep Forward transparency as an explicit pass | Alpha-mask draws share the depth-writing scene pass; alpha-blend draws are sorted far-to-near and executed in a separate color-load pass with read-only depth. Depth read/write state is declared in frame graph rather than hidden in backend fallback behavior. |
| Keep overlay phase explicit | Forward accepts overlays only through `RenderOverlaySetDesc` entries whose id, phase, depth-read and color-write requirements validate against the current backend contract. E8 analytic grid runs in `SceneColorBeforeTonemap`, reads preserved scene depth and writes scene color before tonemap. Whole-set replace/clear is allowed at frame boundaries; active-frame reconfiguration remains rejected by the pipeline instance. |
| Keep only cross-frame output state at the Forward owner | SceneColor and SceneDepth are per-frame transients, so FrameGraph is their only lifetime/state owner. ViewportColor crosses render/UI frames and remains imported persistent; the Forward owner records and commits only its submitted state. |
| Own transient physicalization below the pipeline boundary | FrameGraph owns the virtual plan and RHI owns native allocation, but pool reuse and GPU Runtime ledger binding must live with the concrete pipeline lifecycle. This keeps application adapters thin and prevents a product frame driver from becoming a renderer memory owner. |
| Replace changed transient signatures at the Forward owner | A dynamic viewport or presentation topology can change SceneColor/SceneDepth signatures between uses of one frame slot. Forward replaces only a retired/reacquired slot, transfers its old RHI ownership into the transient pool's queued-release list during physicalization, and flushes that list from `EndFrame()` after the presentation batch closes. Active/submitted slots still fail closed, and application/editor code never mutates the pool. |
| Keep tonemap descriptors runtime-owned and physicalization-aware | RF-10 requires the forward path, render residency and postprocess tonemap to share the same GPU lifecycle owner; postprocess pass code may describe rendering work but must not allocate/free bind groups or samplers directly from RHI. Forward refreshes the runtime-owned tonemap bind group with the physical SceneColor handle after each successful physicalization and before FrameGraph execution; bind failure aborts the physicalized frame without a persistent-texture fallback. |
| No material or environment silent fallback | Null material is a hard resource error. Missing environment is a hard product error unless the caller explicitly selects `AllowNoEnvironment`, in which case inert set=2 descriptors preserve shader ABI and `ForwardPipelineFrameDiagnostics.allowedNoEnvironmentUseCount` records the policy use. |
