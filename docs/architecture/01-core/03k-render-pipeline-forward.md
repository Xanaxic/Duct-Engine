---
id: render-pipeline-forward
layer: 6
title: Forward Render Pipeline
status: v0
path: engine/rendering/pipelines/forward/
group: renderer
cmake_targets: [duct_render_pipeline_forward, duct_render_pipeline_forward_runtime_provider]
depends_on: [core, rendering-rhi, render-core, render-runtime, render-transient-runtime, scene-renderer, render-assets, post-processing, gpu-runtime, resource, pipeline-cache]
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
the RF-01 `IPipeline` / `PipelineInstance` frame contract and consumes a published
`RenderSceneFrame` through `RenderSceneSource::ReadFrame(serial, OutputId)`. CPU extraction belongs to
`duct_scene_renderer::RenderSceneSource`; Forward GPU-prepares that frame.
`duct_render_pipeline_forward_runtime_provider` is the narrow adapter that registers Forward with
`duct_render_runtime`; it depends on both targets, but   `duct_render_runtime` does not depend back on
Forward. Include-boundary checks forbid `render_runtime` from including `pipelines/`.

RF-11.2 transient physicalization ownership also lives here: `render_pipeline_forward::PipelineInstance` owns the
`TransientResourcePool`, binds it to the real `FrameLifecycle`, and exposes only neutral
physicalization controls through render runtime. Application/editor code never owns or directly
mutates the transient pool.

The module composes indexed geometry, material/frame bindings, HDRI environment, and output
targets under `render_pipeline_forward::PipelineInstance`. Shader bytecode and pipeline layout come through
the RF-08 ShaderLibrary / ShaderPackage / reflection-owned layout contract. Indexed draw
submission is owned by `render_pipeline_forward::GeometryPass`; it is not a public pipeline contract.

RF-06 material capability boundary: the current Forward pipeline explicitly supports only the
current `StandardPBR` material schema. `render_assets/material` owns the StandardPBR color-space
and explicit optional texture fallback resources. Forward owns `ValidateStandardPBRMaterial`
(`forward_material_support.cpp`): supported model, Opaque/Mask/Blend, and single-/double-sided. Support
policy runs against this frame's actual materials before GPU cache lookup on both resolved and
explicit fallback texture paths. A residency cache hit is not proof that Forward supports the
material. Material schema/slot/color-space failures stay in resource/render-assets; residency
rejects GPU representations it cannot back. Opaque, alpha-mask, and alpha-blend StandardPBR modes
are routed through explicit Forward queues. Optional null texture slots use the StandardPBR
explicit texture fallback policy at GPU prepare, but null/missing/corrupt material references and
non-null missing/corrupt texture references are hard extract errors.

Lit PSO 由 GeometryPass 按实际使用组合懒创建：Opaque（包含 MASK）/Transparent ×
Back/None × CounterClockwise/Clockwise。单面 Back、双面 None；world 3×3 determinant < 0
选择 Clockwise。双面背面按 GLSL gl_FrontFacing / HLSL SV_IsFrontFace 翻转最终着色法线，
与选中的 FrontFace 一致。MASK 沿用 alpha uniform discard，BLEND 沿用透明队列与原排序，
不增加宏变体。AO sampler 是 Material binding 5，R 通道按 strength 与 1 插值，
只乘间接光（IBL diffuse + specular），直接光与 emissive 不受影响。空 AO 使用 1。
emissiveFactor 可大于 1；导入器把 KHR_materials_emissive_strength 乘入该因子。
KHR_materials_transmission 不支持，导入通过 sidecar warning 明确报告。

## 依赖

- `render-core`：pipeline id, instance lifecycle contexts, frame context and render frame snapshot.
- `render-runtime`：provider adapter implements `PipelineProvider` and adapts Forward
  controls/diagnostics into runtime-neutral controls/diagnostics.
- `render-transient-runtime`：transactional FrameGraph physicalization, transient pool reuse and GPU
  Runtime transient ledger binding.
- `scene-renderer`：published CPU `RenderSceneFrame` via borrowed `RenderSceneSource`. Forward
  GPU-prepares that frame and does not borrow World, CameraSystem, JobSystem, or Window.
  Internal metrics still observe `RenderItemBatch` / `VisibilitySet`.
- `post-processing`：tonemap pass creation and execution; tonemap descriptor/sampler lifecycle is
  still routed through `gpu-runtime`.
- `rendering-rhi` / `frame_graph`：resources, backend profile, frame graph import/pass recording and
  command submission contracts.
- `pipeline-cache` / `duct_shader_system`：ShaderLibrary lookup, backend bytecode validation,
  reflection-owned pipeline layout descriptor and pipeline cache key compatibility schema.
- `gpu-runtime` / `render-assets` / `resource`：current typed
  mesh/material/texture/environment residency path used by Forward GPU prepare.

## 模块划分

| 文件 | 职责 |
|---|---|
| `forward_render_pipeline.h` | Public forward pipeline id, device/create/frame settings types, and `IPipeline` implementation. It does not expose shader paths, descriptor layouts, fixed vertex strides, bind-group assumptions, or Forward runtime controls. |
| `forward_runtime_controls.h` | Forward-internal typed controls. Product code consumes `PipelineControls`; only the Forward provider adapter and Forward unit tests include this header. |
| `forward_render_pipeline_internal.h/.cpp` | Runtime-only assembly service, concrete `render_pipeline_forward::PipelineInstance`, Begin/Prepare/Build/End composition, transient pool ownership, `PostChain` ownership, and validation of device support/resources. `BuildGraph` is the only Forward composition entry. |
| `forward_pipeline_frame_state.h/.cpp` | Explicit Forward frame state machine: Ready -> FrameBegun -> Extracted -> GraphBuilt -> Ready/ShutDown. Sub-owners keep only their own resource state. |
| `forward_material_support.h/.cpp` | Forward StandardPBR support policy: schema plus supported model, alpha mode, and single-/double-sided. Called before GPU cache lookup on the prepare path. |
| `forward_material_bindings.h/.cpp` | Unique owner of shared frame and material bind-group layouts, the 192-byte frame UBO, and StandardPBR texture/material resolve used by geometry prepare. Geometry and sky borrow layouts/values only. |
| `forward_frame_uniforms.h/.cpp` | `FrameUniforms` GPU ABI (192 bytes, same offsets as the scene shader UBO) and `BuildFrameUniforms`. |
| `forward_geometry_pass.h/.cpp` | Indexed geometry: draw lists, shared DrawIndexed recording, Lit opaque/alpha-test/transparent PSOs and optional Wireframe PSO/layout, and prepared geometry records consumed by the object mask. Does not own camera, world, output, or tonemap. |
| `indexed_object_mask_pass.h/.cpp` | Geometry-owned ObjectMask: draws selected Opaque StaticMesh into this-graph D32 selection depth and UNORM class. Empty request or no supported objects declare no GPU work. Overlay composite consumes the typed bindings. |
| `forward_environment.h/.cpp` | Shared scene-environment admission and layout; Lit-only IBL/BRDF/inert GPU preparation returns per-view facts to ViewState. |
| `hdri_sky_pass.h/.cpp` | HDRI sky shaders and PSO. Records the fullscreen sky draw; borrows the geometry pipeline layout. |
| `forward_frame_target_manager.h/.cpp` | Scene/viewport target declaration, persistent ViewportColor (`OutputTexture`), and this-graph SceneColor/SceneDepth/display bindings. Does not own Tonemap bytecode or Tonemap GPU state. |
| `../forward_runtime_provider/forward_runtime_provider.h/.cpp` | Runtime provider adapter target. It exposes `CreateForwardRuntimeProvider()`, validates the Forward pipeline id/registry descriptor match, creates the concrete Forward pipeline, and adapts `render_pipeline_forward::RuntimeControls` / frame diagnostics to the neutral render-runtime surface. |

## 接口

```text
Instance
  -> PipelineRegistry::Create(render_pipeline_forward::kRenderPipelineId)
  -> Forward runtime provider adapter
  -> render_pipeline_forward::PipelineInstance::BeginFrame()
  -> render_pipeline_forward::PipelineInstance::Extract()
       -> RenderSceneSource::ReadFrame(snapshot.serial, view.outputId)
       -> GPU mesh/texture/material/environment prepare (one upload transaction)
       -> geometry draw conversion
  -> render_pipeline_forward::PipelineInstance::BuildGraph()
       -> scene opaque+alpha-test / optional scene_transparent / indexed object mask when the
          request is non-empty and supported objects exist / overlay SceneColor / PostChain Tonemap /
          overlay ViewportColor / final output slots
  -> render_pipeline_forward::PipelineInstance::PhysicalizeFrameGraph()
       -> BuildPhysicalizationPlan / TransientResourcePool / gpu_runtime::Runtime ledger sink
       -> resolve physical SceneColor / PostChain binds physical SceneColor
  -> render_pipeline_forward::PipelineInstance::SubmitPhysicalizedFrame()
       or render_pipeline_forward::PipelineInstance::AbortPhysicalizedFrame()
  -> render_pipeline_forward::PipelineInstance::EndFrame()
```

The public forward contract is the pipeline id plus the neutral `PipelineInstance` lifecycle.
`render_pipeline_forward::RuntimeControls` is Forward-internal (`forward_runtime_controls.h`). Per-frame camera, extent, clear, and
environment fallback are consumed from the published `RenderSceneFrame` and `SetFrameSettings`;
application/editor code does not call Forward or runtime per-frame setters. Forward create takes
`DeviceServices` plus a borrowed `RenderSceneSource`; it does not borrow World,
SceneWorld, CameraSystem, JobSystem, or Window.

The runtime-only assembly header carries a required non-null create-only `shader::Library` borrow,
runtime service pointers, and explicit create options. It does not carry
raw shader directory strings. Product application/editor code must not include that internal header.

`render_pipeline_forward::PipelineInstance` rejects illegal lifecycle order: Extract before BeginFrame, BuildGraph
before Extract, submitted EndFrame before BuildGraph, repeated Extract/Build after EndFrame, and any
call after Shutdown all return `Err`. `EndFrame(submitted=false)` is the abort closure and returns the
instance to Ready for the next frame.

StaticPBR 顶点读取 UV0/UV1 和线性 COLOR_0；五个材质槽分别选择 UV 集再应用 SRT，
224 字节 Material UBO 的每槽首个 UV row.w 保存 UV1 选择（0/1），布局大小不变。
颜色乘入 baseColor，包括 alpha；缺失颜色默认为白色。
透明队列的深度来自每个 submesh 局部 AABB 中心，经 worldFromLocal 和 viewMatrix 变换，
按 view z 从远到近；同深度保留既有确定性 tie-break。不透明排序不变，不执行逐三角形排序或 OIT。

## Forward 组合规则

| 决策 | 理由 |
|---|---|
| Consume `RenderItemBatch` instead of public `DrawCommand` | RF-05 moves product rendering onto the RF-04 scene extraction contract; draw commands remain Forward geometry-pass local. |
| Split Forward domain owners under pipeline composition | Geometry, material/frame bindings, environment/HDRI sky, and the frame target manager are separate owners. `render_pipeline_forward::PipelineInstance::BuildGraph` is the only composition entry. Sub-owners receive only the bindings they need. |
| Use a separate Forward runtime provider adapter | Forward is the current built-in product pipeline, but runtime selection must stay registry/provider-driven. The adapter lets app/editor register Forward explicitly without making `duct_render_runtime` link or expose Forward concrete headers. |
| Use ShaderLibrary for product shaders | Forward pipeline fails visibly on missing package, missing variant, unsupported bytecode, or reflection/layout mismatch instead of constructing a default shader or manual layout fallback. |
| Gate product draw backends explicitly | Forward supports the Vulkan and D3D12 product paths only when the RHI feature profile supplies the required push constants, bind-group slots, and combined-image-sampler contract. Unsupported backends or missing capabilities return visible errors; no Vulkan fallback, clear-only path, or helper-only D3D12 gate is allowed. |
| Declare material model support explicitly | RF-06 prevents shader path strings or GPU cache defaults from becoming the material model support contract; the pipeline supports current StandardPBR only until later RF batches add more models. |
| Keep Forward transparency as an explicit pass | Alpha-mask draws share the depth-writing scene pass; alpha-blend draws are sorted far-to-near and executed in a separate color-load pass with read-only depth. Depth read/write state is declared in frame graph rather than hidden in backend fallback behavior. |
| Keep overlay phase explicit | Forward accepts overlays only through `OverlaySetDesc` entries whose id, phase, depth-read and color-write requirements validate against the current backend contract. E8 analytic grid runs in `SceneColorBeforeTonemap`. Editor selection outline composites in `ViewportColorAfterTonemap` from geometry-owned ObjectMask bindings. Whole-set replace/clear is allowed at frame boundaries; active-frame reconfiguration remains rejected by the pipeline instance. |
| Keep only cross-frame output state at the Forward owner | SceneColor and SceneDepth are per-frame transients, so FrameGraph is their only lifetime/state owner. ViewportColor crosses render/UI frames and remains imported persistent; the Forward owner records and commits only its submitted state. |
| Own transient physicalization below the pipeline boundary | FrameGraph owns the virtual plan and RHI owns native allocation, but pool reuse and GPU Runtime ledger binding must live with the concrete pipeline lifecycle. This keeps application adapters thin and prevents a product frame driver from becoming a renderer memory owner. |
| Replace changed transient signatures at the Forward owner | A dynamic viewport or presentation topology can change SceneColor/SceneDepth signatures between uses of one frame slot. Forward replaces only a retired/reacquired slot, transfers its old RHI ownership into the transient pool's queued-release list during physicalization, and flushes that list from `EndFrame()` after the presentation batch closes. Active/submitted slots still fail closed, and application/editor code never mutates the pool. |
| Keep tonemap descriptors runtime-owned and physicalization-aware | RF-10 requires the forward path, render residency and postprocess tonemap to share the same GPU lifecycle owner; postprocess pass code may describe rendering work but must not allocate/free bind groups or samplers directly from RHI. `PostChain` owns Tonemap prepare/build/retire. Forward refreshes the runtime-owned tonemap bind group with the physical SceneColor handle after each successful physicalization and before FrameGraph execution; bind failure aborts the physicalized frame without a persistent-texture fallback. |
| No material or environment silent fallback | Null material is a hard resource error. Missing environment is a hard product error unless the caller explicitly selects `AllowNoEnvironment`. The admission diagnostic `allowedNoEnvironmentUseCount` records that policy use for either shading; Lit then prepares inert set=2 descriptors for its shader ABI, while Wireframe prepares no environment GPU resources. |

Forward 的可写 uniform/descriptor 由同一实例复用。绑定生命周期的 `cpuSubmitLead` 必须为 `1`，更高值在绑定时返回 `InvalidData`。生命周期先退休旧提交再允许
下一帧覆盖这些资源。提高并发度需要先改变资源分槽合同。
正常 EndFrame 清除图绑定和 prepared 数据；直接 pipeline 的帧诊断保留为上一帧事实，
失败输入失效会清除 prepared/object-mask 诊断，避免报告可用发布。

`render_pipeline_forward::FrameTargets` 独占 persistent viewport texture，禁止 copy/move；输出纹理描述仍是可复制的借用值。Forward 在物理化前验证已发布 SceneColor 与传入图的 scope 一致，随后才分配并绑定 transient resources。

### Multi-view ownership

Each view selects `ViewShading`, a Lit/Wireframe variant with Lit as the default. Lit retains sky,
opaque/alpha-test and sorted transparency. Wireframe records every opaque, alpha-test and transparent
draw as lines in the scene pass, skips sky and Lit geometry, and creates no transparent pass. Its
requested RGBA is linear, scene-referred color written to SceneColor before tonemap, alongside grid.
Object-mask, depth storage and grid/selection overlay wiring are preserved.

GeometryPass creates shared Wireframe shader/PSO/layout resources only when the device enables
wireframe fill. The layout uses only the frame set and the complete 80-byte WireframePushConstants
(model followed by color), visible to vertex and fragment; each draw writes it once. The vertex input
layout stays identical to opaque, while shader operations consume position only. RecordWireframe
is the sole request-time capability check: an absent pipeline returns InvalidData with
`wireframe fill is not supported`, through the existing whole-frame abort path, without Lit fallback.
Wireframe does not consume or bind environment, but scene environment admission remains frame-wide:
Environment::ValidateAdmission applies the same scene-state and RequireActiveEnvironment checks to
both modes, including per-view environment fallback. Only Lit calls Environment::Prepare to load BRDF
and prepare IBL or inert descriptors; those resource-preparation failures affect Lit consumers.
AllowNoEnvironment remains explicit. PreparedEnvironment is returned directly to the view, cleared
before its next prepare and at frame closure; Environment keeps no copy. Wireframe uploads frame
uniforms with IBL disabled, including after a Lit frame. DrawCommands consumes the existing
ViewShading variant explicitly and visits it once per draw queue, sharing one indexed-draw loop.

One PipelineInstance owns shared residency, shader/PSO/layouts, overlay pipelines and one frame upload
transaction. ViewState is keyed by OutputId and owns camera, extent, clear, prepared geometry and
environment, object-mask request and FrameTargets. Material frame UBO/bind groups and tonemap input
bindings are also keyed by OutputId. All view passes enter the same FrameGraph with distinct names and
GraphBindingIdentity values; SceneColor/SceneDepth remain transient and use the existing pool.
Sky and geometry recording select their graphics pipeline before binding their view's frame and
environment groups, so a previous view's postprocess pipeline cannot govern those bindings.
ViewportColor is created on that view's first prepare. Replaced outputs and views omitted from the
next accepted request are retired after frame closure using their last GPU submission token; a view
with no submission uses existing completed retirement. Collection waits for the GPU frontier, and
retained same-size views keep their output handles. Product adapters deliver
SubmitPhysicalizedFrame's actual submission token before submitted
EndFrame clears active views or retires replaced textures; GPU confirmation alone does not end
the scene frame. This ordering also applies when resizing a retained OutputId.
AnalyticGridPass owns grid configuration, including
the XZ/XY/ZY axis plane and offset, keyed by OutputId. SetConfigs validates and replaces the whole
table, removing omitted views; Build selects it with OverlayFrameContext.expectedIdentity.outputId
and rejects missing configuration. Grid types and configuration remain in render_overlays, outside the
view request and generic rendering contracts. Selection input bindings distinguish (frameSlot,
viewIndex). Any view capture/build failure aborts the whole frame before submission. Views may select
different explicitly attached worlds and ECS/external camera sources in the same frame. CPU source
systems and storage belong to each WorldId; Forward consumes published frame values and asset handles
without borrowing the ECS world. Detaching a world invalidates pipeline inputs before its owner may
destroy it. Shared residency and upload ownership do not change. No-active-game-camera frames contain
no geometry; Lit may still draw an admitted environment sky, while Wireframe retains its clear color.
