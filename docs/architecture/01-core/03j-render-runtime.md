---
id: render-runtime
layer: 6
title: Render Runtime
status: v0
path: engine/rendering/render_runtime/
group: renderer
cmake_targets: [duct_render_runtime]
depends_on: [core, rendering-rhi, render-core, scene]
depends_on_planned: [gpu-memory, descriptor-bindless]
standards:
  layer-discipline: implements
  result-error-handling: implements
  stable-guid-identity: n/a
  versioned-persistent-format: n/a
  components-pure-data: n/a
---

# L6: Render Runtime

## 职责

`duct_render_runtime` is the engine-layer owner for product scene rendering composition. Its
production-facing class, `render_runtime::RenderRuntimeInstance`, selects a pipeline through a
runtime-level `RenderRuntimePipelineRegistry` + `RenderPipelineId`, creates the instance through a
registered `RenderRuntimePipelineProvider`, and drives the neutral RF-01
`RenderPipelineInstance` frame contract. The runtime stores only neutral pipeline instance and
runtime control interfaces; Forward-specific types are not part of the public render-runtime header
or target dependency contract.

Application and editor code may adapt their `EngineContext` into `RenderRuntimeContext`, but they
do not own scene shader modules, bind group layouts, scene pipelines, skybox pass construction,
tonemap composition, or typed render residency records. They do choose/register the concrete product
provider they want to expose, such as the built-in Forward provider adapter. The concrete pipeline
creates/borrows the residency owner below the runtime composition boundary, while
mesh/texture/material/environment record ownership lives in `duct_render_residency`.

RF-06 material closure: render runtime only consumes material resources that have already passed the
selected pipeline's material schema and capability validation. Legacy `.ductmat` schemas
must be migrated/cooked before runtime load; runtime composition does not provide dual-read legacy
compatibility or hidden material/texture fallback.

RF-08 shader closure: `RenderRuntimeCreateDesc` does not expose raw shader directory strings as the
renderer public contract. Application/editor may resolve a configured shader package root, but before
entering render runtime they must load it into `shader::ShaderLibrary` or an equivalent shader
package service. The create desc takes the shader library as a required non-null create-only borrow;
missing package/layout data remains an explicit creation error.

## 依赖

- `core`：`Result<T>`、错误码、日志、数学类型。
- `rendering-rhi`：RHI handles, backend profile and frame resource context.
- `render-core`：render setup identity, frame lifecycle snapshot/token and pipeline instance
  contexts, render registry descriptors and pipeline ids.
- Shader package service：runtime assembly consumes a caller-supplied loaded shader library/service,
  not a raw filesystem path. Concrete provider adapters validate and consume the service.
- `scene`：external editor camera view and scene-facing context types.

## 模块划分

| 文件 | 职责 |
|---|---|
| `render_runtime_instance.h/.cpp` | RF-05 product scene runtime composition. Requires a loaded shader service by type plus explicit `RenderPipelineId` / `RenderRuntimePipelineRegistry`, creates the selected pipeline instance through the provider contract, forwards begin/extract/build/end calls, and exposes neutral viewport texture/external camera controls needed by runtime/editor adapters. |
| `render_runtime_pipeline_registry.h/.cpp` | Runtime-level provider registry and neutral control/diagnostic contract. It validates provider descriptors, requires `descriptor.entryId.value == provider.PipelineId().value`, and rejects missing/null provider creation results. |

## 接口

`RenderRuntimeContext` is a borrowed per-call service view. Callers must construct it from their real
owner state each frame and must not persist pointers taken from it beyond the callback.

```text
Application / Editor adapter
  -> RenderSetup / RenderFrameLifecycle
  -> Register product RenderRuntimePipelineProvider(s)
  -> RenderRuntimeInstance::Create(RenderPipelineId, RenderRuntimePipelineRegistry, ShaderLibrary)
  -> RenderRuntimeInstance::BeginFrame(RenderFrameSnapshot, FrameToken)
  -> RenderRuntimeInstance::Extract(RenderFrameSnapshot, FrameContext)
  -> RenderRuntimeInstance::BuildFrameGraph(RenderFrameSnapshot, FrameContext, RenderRuntimeFrameGraphContext)
  -> RenderRuntimeInstance::PhysicalizeFrameGraph(FrameGraph, FrameResourceContext)
  -> RenderRuntimeInstance::SubmitPhysicalizedFrame(FrameResourceContext, GpuRetirementToken)
     or RenderRuntimeInstance::AbortPhysicalizedFrame(FrameResourceContext, GpuRetirementToken)
  -> RenderRuntimeInstance::EndFrame(RenderFrameSerial, submitted)
```

`RenderRuntimeFrameGraphContext::frameResource` is optional for non-swapchain/editor paths but mandatory for
current-frame swapchain imports. When present, it must carry the RHI frame slot, frames-in-flight
count, and frame serial acquired by the real product frame owner.

`RenderRuntimeCreateDesc` requires a non-null pipeline registry and a valid `RenderPipelineId`.
`RenderRuntimePipelineRegistry::Register(std::unique_ptr<RenderRuntimePipelineProvider>)` takes
ownership of the provider, rejects null providers, validates the provider descriptor through
render-core registry rules, and additionally requires the descriptor entry id to match the provider
pipeline id. `RenderRuntimePipelineRegistry::Create()` revalidates the owned provider contract and
rejects null pipeline instances or null neutral controls.

`RenderRuntimeFrameDiagnostics` is a render-runtime-neutral public diagnostic surface. Concrete
pipelines may adapt their richer internal diagnostics into it, but application/editor code must not
include concrete pipeline diagnostic types through the render-runtime public header.

Overlay passes are configured through `RenderOverlaySetDesc`, not an arbitrary callback list.
Each `RenderOverlayPassDesc` has a stable non-empty id, an explicit phase list, declared scene-depth /
scene-color / viewport-color requirements, and a non-null `RenderOverlayPass`. Forward supports
`SceneColorBeforeTonemap` and `ViewportColorAfterTonemap`; one typed pass may participate in both
phases when one effect needs geometry before tonemap and composition after tonemap. Runtime adapters
can request overlays, but the selected pipeline validates phase support, duplicate phases and ids,
null passes, resource declarations, and depth-preservation requirements before the pass is accepted
into the frame graph. `ConfigureOverlayPasses()` replaces the full overlay set, and
`ClearOverlayPasses()` removes the set; callers do not mutate a live vector or keep implicit append
state. Overlay configuration is a frame-boundary control, not an active-frame callback mutation
path.

Forward transactionally exposes frame-local `RenderOverlayMeshDraw` records only after extraction,
residency resolution, and the remaining frame-data uploads all succeed. A new Extract invalidates
the previous publication before doing fallible work; any Extract failure therefore exposes an empty
view instead of a previous or partial frame. A successful borrowed view remains valid only until the
next Extract begins or the runtime shuts down. Records carry stable scene identity, coverage
classification, current world transform, and the GPU buffers/range already used by the scene path.
The seam does not own editor selection or load resources. The editor selection adapter intersects
these records with its selected `SceneEntityId`
snapshot and accepts only opaque static meshes. SceneDepth is created with attachment + sampled
usage; FrameGraph transitions it from depth attachment state to `ShaderRead` for post-tonemap
selection composition. Vulkan uses a sampled depth image view and D3D12 uses typeless depth storage
with an `R32_FLOAT` shader-resource view for `D32_SFloat`.

FrameGraph transient physicalization is exposed as a neutral control path only. `RenderRuntimeInstance`
forwards `BindFrameLifecycle`, `PhysicalizeFrameGraph`, `SubmitPhysicalizedFrame`, and
`AbortPhysicalizedFrame` to the selected pipeline controls; it does not link to Forward or own a
`TransientResourcePool`. At the Application boundary, `RenderPathRuntimeContract` declares whether
the product adapter supplies lifecycle-only imported-resource services or the complete lifecycle +
physicalization service set. The product frame transaction consumes that closed profile without
RTTI discovery. Editor binds its lifecycle into `RenderRuntimeInstance` during render-path creation
and declares the physicalized profile; a profile/compiled-graph mismatch fails before Execute.

## 设计决策

| 决策 | 理由 |
|---|---|
| Runtime creates pipelines through provider registry | Product scene rendering now enters `RenderFrameLifecycle` and `RenderPipelineInstance` through an explicit registry/selection boundary instead of a hard-coded Forward concrete dependency. This keeps built-in Forward as current product choice without making it the runtime public contract. |
| Keep shader/layout/fixed-vertex/residency details below the pipeline boundary | Concrete provider adapters and pipelines own shader/layout/backend/residency validation. The traditional Vulkan geometry backend remains internal to `duct_render_pipeline_forward` until the RF-11 backend parity work and does not appear in the runtime public contract. |
| Keep application/editor adapters thin but explicit | They translate context/lifecycle and register/select the intended product provider. Rendering-domain failures propagate as `Result<T>` and are not hidden behind clear/sample fallbacks. |
| Keep overlay ownership typed | Overlay installation is an explicit runtime control with stable ids, declared phase participation, declared resource requirements and whole-set replace/clear lifecycle. Frame-local mesh draw records expose renderer-ready geometry without moving editor selection ownership into rendering. This prevents the seam from becoming a generic product callback escape hatch while allowing editor-owned analytic-grid and selection-outline adapters. |
| Keep transient pool ownership out of render runtime public state | Runtime provides a neutral forwarding surface so product frame drivers can drive compile -> physicalize -> execute -> submit/abort without learning concrete pipeline types. The selected pipeline owns pool reuse, ledger binding and lifecycle subscription. |
| Product runtime does not bootstrap sample scene by default | A missing real scene/camera/environment is a product content or policy error, not a reason to create preview mesh/light/camera behind the caller's back. |
| Environment policy is explicit | Product default is `RequireActiveEnvironment`; editor/test paths may opt into `AllowNoEnvironment`. Concrete pipelines may bind inert resources only under that declared policy and must adapt public diagnostics through `RenderRuntimeFrameDiagnostics`. |
| D3D12 Forward consumption is an explicit product path | RF-11 wires Forward through the same RenderRuntime/Forward/FrameGraph/RHI contract for D3D12; runtime must still reject missing capabilities visibly and must never route a D3D12 frame through Vulkan or a clear-only path. |
