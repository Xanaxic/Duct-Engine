---
id: render-runtime
layer: 6
title: Render Runtime
status: v0
path: engine/rendering/render_runtime/
group: renderer
cmake_targets: [duct_render_runtime]
depends_on: [core, rendering-rhi, render-core, scene, scene-renderer, gpu-runtime, render-assets, pipeline-cache]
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
production-facing class, `render_runtime::Instance`, selects a pipeline through a
runtime-level `PipelineRegistry` + `PipelineId`, creates the instance through a
registered `PipelineProvider`, and drives the neutral RF-01
`PipelineInstance` frame contract. The runtime stores only neutral pipeline instance and
runtime control interfaces; Forward-specific types are not part of the public render-runtime header
or target dependency contract.

Application and editor code may adapt their `EngineContext` into `Context`, but they
do not own scene shader modules, bind group layouts, scene pipelines, skybox pass construction,
tonemap composition, or typed render residency records. They do choose/register the concrete product
provider they want to expose, such as the built-in Forward provider adapter. The concrete pipeline
creates/borrows the residency owner below the runtime composition boundary, while
mesh/texture/material/environment record ownership lives in `duct_render_residency`.

RF-06 material closure: render runtime only consumes material resources that have already passed the
selected pipeline's material schema and capability validation. Legacy `.ductmat` schemas
must be migrated/cooked before runtime load; runtime composition does not provide dual-read legacy
compatibility or hidden material/texture fallback.

RF-08 shader closure: `CreateDesc` does not expose raw shader directory strings as the
renderer public contract. Application/editor may resolve a configured shader package root, but before
entering render runtime they must load it into `shader::Library` or an equivalent shader
package service. The create desc takes the shader library as a required non-null create-only borrow;
Instance retains an immutable value copy and selected backend for FindShaderPackage. Lazy bake
services therefore do not add a new library-borrow lifetime requirement to existing callers.
Missing package/layout data remains an explicit error.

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
| `render_runtime_instance.h/.cpp` | Product scene runtime composition. Owns `RenderSceneSource`, creates the selected pipeline with a readonly source borrow and `desc.capabilities`, drives Begin/Extract/Build/End, and owns the per-frame input state machine. |
| `lighting_bake_gpu_processor.h/.cpp` | Bounded GPU capture pool, existing GI/reflection math, packed tile output and small probe-statistics readback. |
| `irradiance_bake_gpu_volume.h/.cpp` | Owned complete-round GPU atlases/mirror, round cloning and complete-tier streaming export. |
| `reflection_bake_gpu_images.h/.cpp` | Complete filtered reflection tiers, FP16 preview export and borrowed encoder inputs. |
| `render_view_request.h` | Named this-frame view input: output id, camera variant, Lit/Wireframe shading variant, extent, clear, environment fallback, `ObjectMaskRequest` and `hiddenSceneEntityIds`. Grid configuration remains owned by its overlay pass. |
| `render_pipeline_device_services.h` | GPU/device services passed to pipeline create. No World/Window. |
| `render_runtime_pipeline_registry.h/.cpp` | Runtime-level provider registry and neutral control/diagnostic contract. Create request fields are grouped: pipeline create options (output mode, preserve-depth, environment policy), device services, capability report, pipeline id, and a readonly `RenderSceneSource` borrow. Camera source stays on `CreateOptions` and is not sent to the selected pipeline. |

`ViewRequest.hiddenSceneEntityIds` 以持久 SceneEntityId 列表拥有本视图的会话隐藏排除项。
空列表不改变场景自身的可见性。Extract 经 `RenderSceneCaptureRequest` 将列表借给同步
Capture，Extract 结束后不保留该借用。候选收集和 SceneRenderer 将排除实体分类为
HiddenByAuthoring，不写入 `MeshRenderer::visible`；这些实体不产生几何或选择描边。

## 接口

`Context` is a borrowed create-time service view split immediately into
`RenderSceneSourceDesc` and `PipelineDeviceServices`. It does not store Window; presentation
size and acquire stay on the product frame context. Callers must not persist pointers taken from it
beyond Create.

```text
Application / Editor adapter
  -> RenderSetup / FrameLifecycle
  -> Register product PipelineProvider(s)
  -> Instance::Create(PipelineId, PipelineRegistry, shader::Library, capabilities)
  -> Instance::BeginFrame(FrameSnapshot, FrameToken)
  -> Instance::Extract(FrameSnapshot, FrameContext, vector<ViewRequest>)
       -> validate token/input state, then RenderSceneSource::Capture
       -> SetFrameSettings(serial, views[OutputId, clear, objectMask])
       -> PipelineInstance::Extract
  -> Instance::BuildFrameGraph(FrameSnapshot, FrameContext, FrameGraphContext)
  -> Instance::PhysicalizeFrameGraph(FrameGraph, FrameResourceContext)
  -> Instance::SubmitPhysicalizedFrame(FrameResourceContext, GpuRetirementToken)
     or Instance::AbortPhysicalizedFrame(FrameResourceContext, GpuRetirementToken)
  -> Instance::EndFrame(FrameSerial, submitted)
```

Each frame accepts a nonempty view list with unique `OutputId` values. A single Instance and
pipeline share world updates, residency, one upload transaction, shaders/PSOs and overlay pipelines.
Capture and GPU draw preparation remain view-local, and all passes enter one graph and submission.
The source publishes only after every capture succeeds; any capture/build failure follows whole-frame
abort. Persistent output and graph-binding queries require `OutputId`. Application and editor product
paths select views explicitly. `ViewRequest.world` selects the initial main world or an attached
`WorldId`; `ViewRequest.camera` alone selects ECS game-camera resolution or an external camera.
There is no instance-wide camera-source option. AttachWorld/DetachWorld are admitted only outside an
active frame transaction; unknown or detached world requests return InvalidData. Detach invalidates
all published CPU frames and pipeline frame inputs before releasing the world's systems, storage
and fallback leases. World transforms and scene systems run once per participating world, while
residency, shaders and the upload transaction remain shared by the single Instance.

An ECS view without an active game camera succeeds with published `view.camera.hasActiveCamera=false`
and no geometry items. It never substitutes an external camera. Existing environment admission and
Lit sky behavior still apply; without an environment, the view contains its clear/postprocess output
and configured overlays. Wireframe continues to omit sky. ReadPublishedFrame(serial, OutputId)
exposes the camera result to consumers.

`ViewRequest.shading` is `ViewShading = variant<ViewLitShading, ViewWireframeShading>` and defaults
to Lit. Wireframe carries only its linear, scene-referred RGBA color; Instance rejects any non-finite
component with InvalidData at the view-request admission boundary. Shading is copied into runtime
PipelineViewSettings and mapped once by the Forward provider into its independent settings type.
Forward records all geometry queues as lines before tonemap, skips sky, Lit geometry and the
transparent pass, while grid, selection and object-mask wiring remain active. A device without enabled
wireframe fill returns explicit InvalidData (`wireframe fill is not supported`) on the frame execution
path; the renderer never substitutes Lit. Environment admission still applies to both modes;
Wireframe does not prepare or bind environment GPU resources. BRDF/IBL/inert preparation belongs to
Lit consumers. Product adapters continue to request default Lit until wired.
`ViewRequest.indirectLightingView` defaults to `render::IndirectLightingView::Normal`; Normal,
IndirectOff, IndirectOnly and AOOnly are per-view inputs, not Scene data. Runtime forwards the
value through neutral PipelineViewSettings and the provider into Forward's settings. Neither
attached Play worlds nor another OutputId inherits a different request's diagnostic view.


`FrameGraphContext::frameResource` is optional for non-swapchain/editor paths but mandatory for
current-frame swapchain imports. When present, it must carry the RHI frame slot, frames-in-flight
count, and frame serial acquired by the real product frame owner.

`CreateDesc` requires a non-null pipeline registry and a valid `PipelineId`.
`PipelineRegistry::Register(std::unique_ptr<PipelineProvider>)` takes
ownership of the provider, rejects null providers, validates the provider descriptor through
render-core registry rules, and additionally requires the descriptor entry id to match the provider
pipeline id. `PipelineRegistry::Create()` revalidates the owned provider contract and
rejects null pipeline instances or null neutral controls.

`FrameDiagnostics` is a render-runtime-neutral public diagnostic surface. Concrete
pipelines may adapt their richer internal diagnostics into it, but application/editor code must not
include concrete pipeline diagnostic types through the render-runtime public header.

`Instance::GetOutputContent(OutputId)` returns `Result<optional<render::OutputContent>>` for the
active frame, after its `BuildFrameGraph` attempt and before `EndFrame`. Calling outside that
interval returns InvalidState. An output not requested in this frame is normally absent, including
an output whose persistent texture still exists from an earlier frame. The Forward provider
publishes one view-local result during graph build, using that view's extraction skip counters and
the distinct objects admitted to its geometry draws; other outputs and worlds do not contribute.
Complete requires zero skipped renderable objects and at least one drawn object. An empty view or
any extraction resource skip is Incomplete. Hidden and culled objects are not resource skips.

Optional null StandardPBR texture slots use their declared defaults and do not make content
incomplete. Non-null texture resolution errors remain hard errors. Forward prepares all views in
the one residency owner's upload transaction, submits the existing synchronous upload batch, then
consumes it and marks its records Resident before graph construction. Uploading records returned
during transaction assembly are therefore never drawn as pending uploads or replaced by
placeholders. GPU/descriptor/upload errors still abort the whole frame; the runtime preserves the
original capture/prepare/build error as Failed for every requested output, without publishing a
partial Complete result. The failure query is available after the graph-build attempt even when
that attempt cannot proceed because Extract failed. EndFrame and the next BeginFrame retire this
report interval. This describes graph content, not a GPU completion fence or proof of presentation.

Preview consumers must synchronously load and lease their mesh, materials and non-null textures
before submitting a view request. A load failure makes that preview unavailable without adding
its request to the shared frame; it must not downgrade the runtime's whole-frame failure policy.

Overlay passes are configured through `OverlaySetDesc`, not an arbitrary callback list.
Each `OverlayPassDesc` has a stable non-empty id, an explicit phase list, declared scene-depth /
scene-color / viewport-color requirements, and a non-null `OverlayPass`. Forward supports
`SceneColorBeforeTonemap` and `ViewportColorAfterTonemap`; one typed pass may participate in both
phases when one effect needs geometry before tonemap and composition after tonemap. Runtime adapters
can request overlays, but the selected pipeline validates phase support, duplicate phases and ids,
null passes, resource declarations, and depth-preservation requirements before the pass is accepted
into the frame graph. `ConfigureOverlayPasses()` replaces the full overlay set, and
`ClearOverlayPasses()` removes the set; callers do not mutate a live vector or keep implicit append
state. Overlay configuration is a frame-boundary control, not an active-frame callback mutation
path.

`ViewRequest` carries this-frame `ObjectMaskRequest`: an owned copy of selected
`SceneEntityId`s. An empty request is an explicit empty ID list, not “unset means last frame”.
The editor copies selected IDs into the view request before Extract; mutating the caller vector
afterwards does not change the request. Forward produces this-graph `ObjectMaskBindings` from
prepared geometry plus that request. Overlay passes consume the typed bindings and do not receive
vertex/index buffer handles. SceneDepth is created with attachment + sampled
usage; FrameGraph transitions it from depth attachment state to `ShaderRead` for post-tonemap
selection composition. Vulkan uses a sampled depth image view and D3D12 uses typeless depth storage
with an `R32_FLOAT` shader-resource view for `D32_SFloat`.

FrameGraph transient physicalization is exposed as a neutral control path only. `Instance`
forwards `BindFrameLifecycle`, `PhysicalizeFrameGraph`, `SubmitPhysicalizedFrame`, and
`AbortPhysicalizedFrame` to the selected pipeline controls; it does not link to Forward or own a
`TransientResourcePool`. At the Application boundary, `RenderPathRuntimeContract` declares whether
the product adapter supplies lifecycle-only imported-resource services or the complete lifecycle +
physicalization service set. The product frame transaction consumes that closed profile without
RTTI discovery. Editor binds its lifecycle into `Instance` during render-path creation
and declares the physicalized profile; a profile/compiled-graph mismatch fails before Execute.

## 设计决策

| 决策 | 理由 |
|---|---|
| Runtime creates pipelines through provider registry | Product scene rendering now enters `FrameLifecycle` and `PipelineInstance` through an explicit registry/selection boundary instead of a hard-coded Forward concrete dependency. This keeps built-in Forward as current product choice without making it the runtime public contract. |
| Keep shader/layout/fixed-vertex/residency details below the pipeline boundary | Concrete provider adapters and pipelines own shader/layout/backend/residency validation. Product code consumes `PipelineControls`; Forward typed controls stay in the Forward internal header and are adapted by the provider. |
| Keep overlay ownership typed | Overlay installation is an explicit runtime control with stable ids, declared phase participation, declared resource requirements and whole-set replace/clear lifecycle. Overlay passes consume typed graph bindings and ObjectMask; they do not receive vertex/index buffer handles. |
| Keep application/editor adapters thin but explicit | They translate context/lifecycle and register/select the intended product provider. Rendering-domain failures propagate as `Result<T>` and are not hidden behind clear/sample fallbacks. |
| Keep transient pool ownership out of render runtime public state | Runtime provides a neutral forwarding surface so product frame drivers can drive compile -> physicalize -> execute -> submit/abort without learning concrete pipeline types. The selected pipeline owns pool reuse, ledger binding and lifecycle subscription. |
| Product runtime does not bootstrap sample scene by default | A missing real scene/camera/environment is a product content or policy error, not a reason to create preview mesh/light/camera behind the caller's back. |
| Environment policy is explicit | Product default is `RequireActiveEnvironment`; editor/test paths may opt into `AllowNoEnvironment`. Concrete pipelines may bind inert resources only under that declared policy and must adapt public diagnostics through `FrameDiagnostics`. |
| D3D12 Forward consumption is an explicit product path | RF-11 wires Forward through the same RenderRuntime/Forward/FrameGraph/RHI contract for D3D12; runtime must still reject missing capabilities visibly and must never route a D3D12 frame through Vulkan or a clear-only path. |

### Frame completion and structural mutation

Runtime keeps transaction identity until one accepted EndFrame/Shutdown, independently of input
publication. A failed graph invalidates inputs but remains abortable with its transaction serial.
Wrong/duplicate serial and submission before a successful graph build return errors without
consuming healthy input. Once admitted, completion errors are terminal for that transaction and
retain the root error; they are not invitations to repeat cleanup. Post-Shutdown Result controls
reject access; resize notifications are safe no-ops.

ClearOverlayPasses returns Result and shares ConfigureOverlayPasses admission. Active frames reject
both; prior submitted frames drain through FrameLifecycle before replacement. FrameGraph
retains callback owners through Reset/destruction for CPU recording lifetime. That retention is
separate from GPU retirement. Terminal renderer Shutdown remains distinct from normal reconfiguration.

## Linear HDR cube capture

`HdrCubeCapture` is an owner-thread rendering service. It attaches a caller-owned frozen world,
requests 90-degree Capture outputs through the same Forward provider, and appends a
FrameGraph copy of this frame's RGBA16F SceneColor before tonemap. Local reflections and overlays
are excluded by `captureReflectionRadiance`; viewport background visibility is not baked UI.
Cube face/row orientation is shared with `render_assets::CubeRadiance`.
Clear/sky-only faces with no visible meshes are valid capture input; admission still rejects
failed outputs and any skipped source resources. The ordinary OutputContent completeness
classification is unchanged.

Create requires a `gpuFace` consumer. After graph construction, AppendCommands passes each
this-graph SceneColor to that consumer with the frame owner's completed pre-batch rollback token.
After every submit/abort, FinishFrame receives the actual GPU token or nullopt. Unsubmitted faces
are removed after the RHI batch abort; submitted faces retain their frozen world until retirement.
Poll advances completion only from retired submissions; capture owns no readback tickets or CPU pixels.
When a reflection probe has local shadow grants, its six frusta share one plan and one 4096² D32
atlas. Preparation clears once, then loads the atlas between batches of at most four nonempty
shadow faces. A measured batch above 4 ms reduces subsequent batches to one face. After preparation,
the six capture faces read the atlas without writing it. A later probe can reuse it only after the
preceding cube retires. Cancellation retains the frozen world and atlas through the last submitted
token. Irradiance capture never enters this path.
NextViews is the sole capture request API and supports a fixed per-frame view budget (reflection
defaults to one). The product consumer copies each source into an owned three-slot batch pool
before its graph expires. Each slot owns capture scratch and a fixed statistics buffer and is
reusable only after its own submission retires. Processing follows the last face in the same graph;
partial faces do not wait for CPU polling. readyForBatch admits work whenever a slot is available,
independently of CPU statistics consumption. Complete relocation iterations, bounce rounds and
stage transitions drain all results and handle errors before adopting output.
Cancel stops new views but retains submitted work; Shutdown drains those frame slots before
DetachWorld and before the frozen world, runtime or device is destroyed. Untrackable submission
must be reported separately and follows the RHI terminal-safety independent-idle teardown contract.

GI captures specialize the same HDR request with `captureIrradiance` and an immutable
`irradianceVolume` set from the previous complete round. Every member reads that same complete
set; only after all members finish does the owner replace the round. Forward owns the capture pipeline state, unified shaders and atlas
residency; the service does not bypass that owner. Color alpha carries signed radial meters,
with sky/clear +65504. No RHI depth readback is involved. The schedule/consumer borrows the frozen world and GPU runtime/device; its scratch resources
remain owned by the processing service. Distance-only relocation uses the same streaming service at 16² and
72 faces/frame; the bake owner recaptures at moved positions and owns both iterations. Callers
retain the frozen world and previous-round resources through submission/retirement, then call
Shutdown. LightingBakeGpuProcessor performs the existing light, distance, sky, relocation-statistics
and reflection math through the packaged lighting_bake compute shader. Each batch copies its
contiguous 32-byte-per-probe statistics once; later irradiance bounces return only error/progress
information. Relocation's free float/uint lanes carry farthest-front distance/index without changing
this readback size; formal captures do not compute those unused fields. Fault bits retain their
original lane. CPU relocation accepts an FP16-safe ellipsoidal
candidate or retains the original position. A Bake
reuses operation/resolution-specific scratch and coefficient tables and shares one shader/pipeline
program across its processors. Final program destruction occurs outside an active native frame;
submitted resources retire with their own actual submission tokens. Failures remain explicit;
no automatic CPU processing fallback is used. LightingBake explicitly initializes and owns its
processing and encoding packages from the product shader library; Instance does not retain a copy
of that library or expose a generic shader lookup service. The processor's named kernel operations,
tile counts and result offsets share `shaders/common/lighting_bake_constants.inc` with HLSL. Its
64-byte parameter POD has size, alignment and every member offset checked at compile time.

The product owner runs Preview at 32² for two transport rounds, then Final at 64² for one round
seeded by the complete Preview GPU result. Final reuses relocation, validity and outer Sky.
Invalid core probes are absent from transport capture lists; seeded fixed tiles and offset/validity
metadata survive round cloning and complete export. All-invalid transport still prepares and exports
a whole round without an empty cube capture. Capture budgets, three in-flight batches and 32-byte
statistics remain unchanged. The owner rejects merged atlases above min(device limit, 16384)
before capture; immutable residency checks its current device limit before first upload.

IrradianceBakeGpuVolume owns a complete-round atlas set and a padded GPU mirror buffer. A new round
clones the mirror on GPU, avoiding a copy-source transition of images concurrently sampled by
Forward. An independent Clone retains its copy source only until the actual initialization
submission retires; Poll also releases completed ancestors held by a retained complete preview.
Create's supplied geometry owner has a different lifetime: its geometry image remains borrowed
and receives subsequent last-use tokens until the destination shuts down. Aborted initialization
keeps the source for re-recording; submitted cancellation retains it through copy completion.
RenderIrradianceVolume accepts a scalar resource, a set of per-volume resources, or immutable packed
GPU bindings. Scalar resources use the same set path. At most 32 volumes share the existing three
texture bindings; active uniform records are uploaded without the unused array tail. Residency
packs v3 payloads and retires a set when any contributing generational handle is unloaded.
Selection uses true receiver p with a four-FP32-roundoff containment guard, sorted by actual cell
volume and stable SceneEntityId, not radiance
or iteration order. The guard only stabilizes boundary comparison; it does not move p/q or change
probe interpolation coordinates. An unbaked region has no lighting source; a ready black/unsupported region
owns its result and never falls back to a coarser region. No cross-volume energy blend is applied.
These sources use the same uniforms, linear sampler and sampling shader. Whole preview/final tiers export
through the existing readback queue's capacity, remove padding and use ordinary resource adoption.
GPU bindings carry the producer-established ShaderRead stage mask. Each atlas import declares that
initial mask and an explicit Fragment export mask; Forward declares its actual Fragment reads and,
for sphere previews, the energy/probe-data Vertex reads. FrameGraph expands read visibility even
when the layout remains ShaderRead, and exports to the declared next-reader stages. Consecutive
CopyDst writes retain a memory dependency even without a layout change. The mirror buffer
explicitly exports CopySrc as its next owner state. Empty Compute passes are not publication barriers.
Exports split a complete set back into per-volume DIRV v3 resources; publication and scene
association use the existing single transaction for the entire set. Partial CPU descriptors are
never registered. Capture near clipping is at most 0.05 m and at most one tenth of the set's
smallest actual cell axis, so fine local cells are not clipped by a coarse fixed near plane. ReflectionBakeGpuImages similarly owns complete
filtered face/mip images and streams whole FP16 preview tiers. GPU owners retain submitted users
and release their resources through FinishFrame, Poll and Shutdown.
Processor, atlas exports and encoder complete retired tickets through GPU Runtime's
FinishReadback protocol. Native read failure consumes and clears the ticket before propagation;
one-shot buffers retire first, reusable statistics buffers remain owned by their batch. Domain
validation runs only after this terminal bookkeeping, so failed data cannot strand a consumed ticket.

ViewRequest's nullable immutable `reflectionPreview` is a product-owned complete set. Null uses
ordinary authored references. Scene extraction still validates explicit authored references;
capture ignores preview input. The frame retains the snapshot owner. Forward uploads every member,
including those outside this view's K candidates, in its existing residency transaction. Product
owners must check freshness before submission, accept a whole generation only at frame boundaries,
and retain old CPU versions through their last GPU token. DomainSession automatic scheduling and
menus are not wired by this service.

## Final reflection cube encoding

`ReflectionCubeEncoder` owns final-publication GPU BC6H UF16 encoding. LightingBake initializes
only the compute package from the existing ShaderLibrary; GPU pipeline creation is lazy at final
publication. The package uses one HLSL source, DXC DXIL/SPIR-V and the usual package validator.
The algorithm is GPURealTimeBC6H Quality at upstream commit
`0416fd30fd85e29d3ae673dee2cb9d0d09a36f61`; its complete MIT license is retained beside the shader
in `shaders/render_runtime/gpu_real_time_bc6h.LICENSE`, following the colocated third-party
license convention used by `extern/imguizmo/LICENSE` and the engine fonts.
Upstream: https://github.com/knarkowicz/GPURealTimeBC6H/tree/0416fd30fd85e29d3ae673dee2cb9d0d09a36f61.

StartGpu borrows validated RGBA16F 2D face/mip images and immutable metadata through retirement,
without CPU pixels or an input upload.
The encoder never retires borrowed images. AppendCommands records bounded block ranges into
scratch storage no larger than the shared readback capacity, using the queue's currently free
bytes for each ticket. Full occupancy defers recording. A range may split one face/mip; completed
chunks assemble privately until the entire selected probe set is validated and GPU resources
retire. No partial set is exposed to publication. Each range dispatch is a graph pass, so
FrameGraph owns output UAV ordering and the subsequent copy transition; callers emit no manual
barriers. The product encodes only the probes selected by its final publication targets.
The shader writes uint4 blocks to StorageBuffer, reads CombinedImageSampler and clamps sampling
coordinates for 2x2/1x1 tail mips. Package 2.0 uses a 24-byte push layout for the image extent,
source block range, destination block offset and dispatch row width; host size/offset assertions
match the HLSL layout. There are no storage images or integer texture additions.

FinishFrame accepts the actual submission token or abort proof. Poll reads only completed GPU
Runtime tickets and produces immutable BC6H descriptions; progressive/current preview resources
remain FP16. Cancel retains submitted resources until retirement and discards encoded results.
Partial allocations are retired once, successful retirement clears each handle, and Shutdown
drains the actual encoding frame before releasing layouts/pipeline. The product owner checks
scene/input freshness before publication through the existing ProjectAssets write/adoption receipt.
