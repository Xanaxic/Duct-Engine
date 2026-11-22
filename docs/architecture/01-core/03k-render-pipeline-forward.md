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

BC5 normals use the actual resident texture format carried in the existing Material UBO:
`metallicRoughnessPadding.w` is 1 for BC5 and 0 otherwise; the UBO stays 224 bytes.
All GLSL/HLSL Forward fragment variants reconstruct positive Z from sampled XY first, then apply
normalScale to XY and normalize. RGBA8 normals retain their XYZ path, including fallback textures.
Normal decoding does not require a separate binding or bind group.

## Local direct lights

Forward filters each world's immutable Point and Spot records against the current view's frustum.
With no contributors, the view uses the existing pipeline, without local-light bindings or dispatch.
Lit views with contributors use a separate Frame layout with one fragment structured SRV at binding
5. Wireframe, capture and indirect-only views don't request the clustered layout.

Each output and acquired frame slot owns its upload staging and GPU table. The FrameGraph orders
the light-prefix copy, compute mask gather and both opaque and transparent reads. The table begins
with 16 words per light and ends with one bit per light per cluster (32×32 pixels, 24 depth slices).
Perspective slices are logarithmic; orthographic slices are linear and support signed view depth.
The fragment paths reuse Forward's direct-light BRDF, with local-light range and cone attenuation.
Directional shadows attenuate only the directional contribution. Capture excludes local direct
lights rather than baking them into indirect light.

## Indirect lighting query and views

GLSL/HLSL share `shaders/common/indirect_lighting.inc`. The query selects diffuse E from the
valid volume containing the shading point, otherwise from global irradiance. Coverage expresses
availability, not RGB brightness: valid black E replaces constant ambient. With neither volume nor
global diffuse, the existing constant ambient fallback remains. GI capture returns zero indirect
specular; ordinary local-reflection profiles retain their existing cube selection/parallax path,
and other profiles use global prefilter. The consumer evaluates the receiver Fresnel/BRDF once
and calls ComposeIndirectLighting once; AO multiplies the combined indirect contribution only.
Direct and emissive remain separate.

`FrameUniforms.environmentFlags.x` remains IBL availability; `.y` carries the per-view
`render::IndirectLightingView` (0 Normal, 1 IndirectOff, 2 IndirectOnly, 3 AOOnly). The first
192 B keep their offsets; clustered shaders read a 64 B suffix for tile, extent and depth parameters.
Normal applies `ambient * AO + direct + emissive`; Off/Only isolate indirect/direct while
retaining emissive and the independently rendered sky. AOOnly writes the material AO factor,
then bypasses exposure and ACES in the per-view PostChain display pass: AO=1 is white.
IndirectOff and IndirectOnly retain the normal display transform. Tonemap parameters contain
float exposure and uint applyDisplayTransform (8 bytes); Normal defaults to the existing transform.
All eight forward profiles share the fixed Frame atlas bindings below; no local-reflection
selection is performed without Ready reflection candidates. `standard_pbr` and
`shadowed` compile the Normal expression without diagnostic branches. The fragment variants
`indirect_debug` / `shadowed_indirect_debug` share the same query, layouts and vertex modules;
GeometryPass lazily creates their modules/PSOs only when a diagnostic view is prepared. Its PSO
key includes the diagnostic bit, so changing one view does not mutate another view's pipeline.
The pass retains package lookup results and owns module/PSO destruction; it does not retain the
creation-time Library. Missing diagnostic packages leave Normal available and return their original
lookup error only when a diagnostic view is requested. Module/PSO failures propagate through the
existing prepare error path.

## Local reflection probes

`scene::ReflectionProbe` stores captureOffset (world-axis meters, default zero), priority
(default 0), blendDistance (default 0.5 m), and a typed reflection reference (default unassigned,
NotBaked). The capture point is LocalToWorld translation + captureOffset; the offset is not
rotated or scaled. The world-axis-aligned influence box is centered at that translation, with
axis lengths equal to the three LocalToWorld column lengths. Identity Transform gives a 1 m box
[-0.5,0.5]. Rotation does not orient the box; under a nonuniformly scaled parent it can change
those column lengths. Inspector exposes the three author fields and a read-only Reflection
status; the normal serialized reflection field is bake-owned and omitted from editable rows.
Asset-reference inspection and Play/subtree cloning carry the reference through the existing
paths. Assigned missing, wrong-type or corrupt assets are errors, not NotBaked.

`ReflectionProbeResource` uses DRFL format 2 (`.ductreflection`), explicit per-blob format and
complete face-major cube/mips, capture metadata, source Scene/revision and source asset identities.
Progressive previews stay RGBA16F; final publication uses GPU BC6H UF16. Residency derives upload
layout and bytes from the actual format, including minimum tail blocks. DRFL1 requires regeneration. LoadQueue provides
the typed loader; RenderResidency::Manager owns upload, sampler, rollback, eviction and GPU
retirement. HdrCubeCapture performs six real Forward HDR views/readbacks; render_assets exposes
PrepareCubePrefilter + parallel face filtering. The generic filter has no probe identity;
editor-app LightingBake attaches the real probe/source metadata and owns frozen
inputs, whole-stage previews, cancellation and publication through ProjectAssets/WriteSession.
The published lightmap set owns the atlas and its receiver mesh artifacts.
An active Play world keeps its cloned set alive when the author world replaces or detaches it;
the resources are released when the last owner drops that set.

The independent recipe is `.ductbake`; its Asset Browser type is **Baked Reflection**, grouped
under its source Scene and labeled with the probe name. The component remains **Reflection Probe**.
Display grouping does not change resource identity or DRFL storage. `.ductenv` remains the global
environment format.

`RenderSceneSource` joins author validity/volume, requested markers and offered preview versions
once per extracted view, while preserving explicit-resource errors. The snapshot retains the
preview lease; consumers use identity indexes rather than repeated linear joins. Per view, Ready candidates
are limited to K=8 by descending priority, ascending capture-to-camera distance, then stable
SceneEntityId. The selected slots are ordered by descending priority, smaller box volume, then
SceneEntityId. Per-output diagnostics for views with Ready candidates retain actual candidate count, selected count, limit and
available specular sources; overflow limits selection rather than rejecting author data or
changing another view. No-candidate views emit no new diagnostic row, avoiding per-frame
allocation/copy costs on the global-only path. With no candidates, geometry also skips probe
bounds/mask computation. Geometry computes each draw's intersecting slot mask from world bounds.
Without a GI volume, its uniform counts are zero and the query skips atlas sampling.
No-probe and NotBaked views preserve the global-lighting and constant-ambient semantics.

The pipeline owns a creation-time Library value snapshot for the deferred local-reflection
profile; the Application creation Library need not outlive Create. Once local geometry has copied
its packages, the snapshot is released; Shutdown also releases unused creation input.
Lit views with Ready probes lazily use the `local_reflections` shader/layout profile (plus
shadowed/indirect_debug combinations). The original Environment group gains eight individually
named cube bindings 5–12; binding 0 extends the existing UBO to 400 bytes. Frame remains 192 bytes,
model push remains 64 bytes, and no bind group is added. With GI atlases and probe data, the shadowed
local profile requires 24 fragment samplers/images. Root-signature admission retains the RHI's 64-DWORD limit. Actual Vulkan limits and D3D12 binding tier populate the
RHI limits; profile admission runs only when local reflections are enabled. No-probe/NotBaked Lit
views use the global-lighting variants. Wireframe uses a Frame[0]-only layout and bind group and
does not prepare environment or atlas textures.

At the acquired, retired frame slot, Environment updates each view/draw-mask binding's UBO and
descriptors. Cubes remain residency-owned; bindings retire with their output's submission token.
Pixels test box coverage and take only the first two members of the highest-priority covering
set. Each raw edge weight is clamp(distance to nearest box face / transition, 0, 1), or 1 for
zero-width hard boundaries. Local coverage is the maximum of those two weights, divided between
them proportionally; global receives 1 minus that coverage. A zero-weight high-priority boundary
does not admit lower-priority boxes. Box ray exit minus capture position supplies parallax-corrected
cube directions. Static switches sample separately named cubes with textureLod/SampleLevel;
there is no nonuniform descriptor indexing. Roughness maps linearly to the full mip range.
Only specular radiance is replaced; diffuse E, direct, emissive and AO composition retain their
existing semantics. No by-source diagnostic menu is added.

## Directional CSM

`DirectionalLight.castsShadow` 显式开启单方向光阴影，默认 false。方向由 Scene Renderer 从 `LocalToWorld.rotation` 旋转 local −Z 得到；
光源 Transform 的 local +Z 表示光线传播方向，平移和缩放不影响光照。
`RenderSceneSource` 仍拥有 CPU 提取；光源开启时额外收集未被作者隐藏的 OPAQUE/MASK caster，
包含相机视锥外对象，独立于原 scene color 可见项。`MaterialResource::IsShadowCaster()` 排除 BLEND。
`PipelineInstance::PrepareGpuFrame` 计算四级 CSM；缺相机、无有效单方向光或 Wireframe 时不注册阴影。

- 固定四张 1024×1024 D32_SFloat transient texture：`shadow_map_cascade_0/1/2/3`。
- `shadow_depth_N/<OutputId>`（Owner=Scene）先写深度；scene_color 与 scene_transparent 读取全部四张。
  附件 clear=1、store=Store；FrameGraph 独占 DepthWrite→ShaderRead 转换，回调使用 External policy。
- `CascadedShadowManager` 对透视用算术混合 split（λ=.8），对正交用均匀四级，near 可为负。
  两者覆盖 `[cameraNear, min(cameraFar, shadowDistance)]`；距离默认 100 m，区间为空时不注册阴影。
  每级包含前一级末端 15% blend 段，在相机空间取八角点包围球，半径按固定
  1/16 世界单位向上取整。为球心取最近 texel 时仍覆盖全部角点，取整前预留半 texel 余量。
  光源视图只有由光方向决定的旋转，网格原点固定在世界原点；球心 XY 取最近的
  `texelWorld=2r/1024` 网格点，XY 比例不受相机位置和朝向影响。
  RenderItemBatch 随本帧 caster 列表发布各 submesh 经 worldFromLocal 变换的真实世界 AABB；
  light-space 上游边界取这些包围盒与接收球的更上游者，下游边界取接收球下游端，
  不再使用固定上游距离。无 caster 时用接收球自身 z 范围。
  GPU Prepare 前按每级实际正交盒剔除 caster 的世界 AABB，仅给各级可见集合的并集上传和 touch
  mesh/material/texture，级内索引映射到该并集；四级之外的驻留资源可以正常老化。RecordShadow 只提交
  本级列表，保留盒边界相交项，下一帧重建列表，不复用旧视图的可见性。
- OPAQUE 深度 PSO 无 fragment；MASK 保留 albedo UV0/1、变换、base factor、vertex alpha 和 cutoff。
  cull/front-face 延续材质双面与镜像世界矩阵规则。阴影只调制直接光，IBL/ambient/emissive 不变。
- GeometryPass 在创建期持有所需四份 shader package 的值，创建期 ShaderLibrary 可立即销毁；
  开启阴影时才创建相应 RHI shader/layout/PSO，不保留创建参数的借用指针。
  关闭时仍使用原 `standard_pbr` shader/layout。
  FrameUniforms 的原 192 B 字段偏移不变。ShadowUniforms 为 336 B：4×matrix（0）、splits（256）、
  texelWorld（272）、depthRange（288）、view-forward/near（304）、depth/normal/blend/distance-fade（320）。
  有效 far>0 时在 90%～100% far 线性淡出（100 m 时 90–100 m）；far≤0 时用实际覆盖
  `[near, far]` 的末尾 10%，宽度 `0.1*(far-near)`，起点 `far-width`。例如 [-100,-1]
  在 -10.9～-1 淡出，far=0 不零除。保留正 far 外观的分段规则跨零不连续；范围外按受光处理。
  Shadow group 位于 set/space 3：UBO 0、
  comparison sampler array 1/count 4；scene model push 在 D3D12 space 4。
- MaterialBindings 按 OutputId × 实际 RHI frameSlot 持有 shadow UBO/bind group，在该 slot 退休并
  physicalize 后更新；四个数组元素均初始化再绑定。移除 view 后随最后提交 token 退休；sampler 经
  GPU Runtime Acquire/Release 生命周期管理。不存在 descriptor frame scope 自动释放假设。
- depth bias 与 normal offset 均以 texel 为单位，默认 1 / 1；三机位静态偏移对照见 R2 规格 §2.5，
  连续运动与接触质量仍需用户人工验收。
  采样位置沿插值顶点几何法线（背面翻转，不使用法线贴图结果）移动
  `normalOffset * texelWorld[c] * (1-saturate(N·L))`；比较深度再减去
  `depthBias * texelWorld[c] / depthRange[c]`。blend 时相邻两级各自换算，使用 linear comparison
  的四邻 texel 硬件 PCF。Inspector 只在开启后显示两项数值，提示 0–4 texels；步长 .05、两位小数，
  提示范围不作为静默 clamp。
- 非有限/负偏移、无效 caster 包围盒、不可逆相机、非法裁剪区间、shader/descriptor/资源分配及录制失败沿 Result
  返回原根因并结束本帧，不静默关闭阴影或降低级数/分辨率；构图/物理化失败仍遵守原帧事务回滚。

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
| `forward_frame_uniforms.h/.cpp` | `FrameUniforms` GPU ABI (192-byte base with a 64-byte clustered suffix) and `BuildFrameUniforms`. |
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

`ViewportTexture` outputs use their own prepared extent, format and persistent texture; they do
not require an acquired primary presentation image. A batch may acquire only a floating window
while the primary is temporarily unavailable, and its scene views still build normally. Direct
`Swapchain` output requires the explicitly acquired primary image and validates its exact extent
and format; an auxiliary image must never substitute for it.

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
before its next prepare and at frame closure; Environment keeps no copy.
With no ready reflection probes, extraction leaves the local list and per-view slots empty and
Prepare returns the global binding without constructing local texture/400-byte uniform data.
NotBaked components are validated but omitted from the render list; explicit asset failures still
propagate. PreparedEnvironment owns local CPU data only while local probes are present.
Local descriptors and UBOs are cached by OutputId, retired frame slot and draw mask: unchanged
texture/sampler handles do not rewrite the 13 bindings, and unchanged packed uniforms are not
uploaded again. Texture/sampler generations and uniform bytes invalidate their respective cache;
view retirement retains the existing GPU-token release rules. Wireframe uploads frame
uniforms with IBL disabled, including after a Lit frame. DrawCommands consumes the existing
ViewShading variant explicitly and visits it once per draw queue, sharing one indexed-draw loop.

One PipelineInstance owns shared residency, shader/PSO/layouts, overlay pipelines and the frame upload
transactions. ViewState is keyed by OutputId and owns camera, extent, clear, prepared geometry and
environment, object-mask request and FrameTargets. Material frame UBO/bind groups and tonemap input
bindings are also keyed by OutputId. All view passes enter the same FrameGraph with distinct names and
GraphBindingIdentity values; SceneColor/SceneDepth remain transient and use the existing pool.
Sky and geometry recording select their graphics pipeline before binding their view's frame and
environment groups, so a previous view's postprocess pipeline cannot govern those bindings.
ViewportColor is created on that view's first prepare. Views omitted from the next accepted request
are retired before preparing its replacements; replaced outputs are retired after frame closure.
Both use their last GPU submission token; a view with no submission uses existing completed
retirement. Collection waits for the GPU frontier, and
retained same-size views keep their output handles. Product adapters deliver
SubmitPhysicalizedFrame's actual submission token before submitted
EndFrame clears active views or retires replaced textures; GPU confirmation alone does not end
the scene frame. This ordering also applies when resizing a retained OutputId.
AnalyticGridPass owns grid configuration, including
the XZ/XY/ZY axis plane and offset, keyed by OutputId. SetConfigs validates and replaces the whole
table, removing omitted views; Build selects it with OverlayFrameContext.expectedIdentity.outputId
and rejects missing configuration. Grid types and configuration remain in render_overlays, outside the
view request and generic rendering contracts. WorldLinePass receives per-output segments and wire
boxes from the editor; it draws display-referred lines after tonemap using read-only SceneDepth
(LessOrEqual for visible edges, Greater for faint occluded edges; neither writes depth).
Both layers use the same geometry and pixel width. Omitted outputs draw nothing. The editor owns
selection, hidden-entity and per-view Show filtering; the render pass does not borrow ECS or UI state.
Selection input bindings distinguish (frameSlot,
viewIndex). Any view capture/build failure aborts the whole frame before submission. Views may select
different explicitly attached worlds and ECS/external camera sources in the same frame. CPU source
systems and storage belong to each WorldId; Forward consumes published frame values and asset handles
without borrowing the ECS world. Detaching a world invalidates pipeline inputs before its owner may
destroy it. Shared residency and upload ownership do not change. No-active-game-camera frames contain
no geometry; Lit may still draw an admitted environment sky, while Wireframe retains its clear color.

Reflection capture views use the ordinary Forward scene/lighting and pre-tonemap HDR SceneColor,
but skip local-probe extraction and all editor overlay passes. Normal view behavior is unchanged.
An immutable product lighting preview (reflection cubes and irradiance atlases) is uploaded as
a whole set in its own residency transaction
before the normal geometry/material upload transaction. Failure rolls back the whole offered set while
the previous accepted generation remains available. This-frame diagnostics identify a preview upload
failure only after successful rollback, allowing the editor to abort the unsubmitted frame and fail the
bake without relabelling unrelated scene or device/cleanup errors. Capture/readback scheduling belongs to render runtime; progressive
CPU work, stale checks, preview replacement and final asset transactions belong to editor-app.

### Irradiance volume consumption and capture

All eight standard/shadowed/local-reflection/indirect-debug packages use the same GI source.
Frame binding 0 remains the 192-byte Frame UBO; binding 1 is IrradianceVolumeUniforms (48 bytes),
bindings 2/3 are the RGBA16F energy and RG16F geometric atlases, and binding 4 is RGBA16F probe data
(relocation xyz in meters, validity w). Energy alpha remains 1. Zero grid counts disable
sampling. With no volume, RenderResidency supplies 1×1 inert atlases through its existing explicit
texture cache/transaction/retirement mechanism. MaterialBindings owns the sampler and per-acquired-
frame-slot UBOs/bind groups. Wireframe reads only Frame[0] through its dedicated binding layout;
it does not allocate fallback atlases or a GI UBO. Lit views, including sky-only views without
an active camera, retain the complete forward Frame ABI.

RenderSceneSource resolves the authored volume reference using the same loaded-resource policy
as other optional loaded resources. Registered results that failed loading, including DIRV v1/v2,
contribute no GI and appear as Not baked; the resource-loading owner retains the diagnostic.
Unregistered or wrong-type references remain errors. A valid single author volume prefers the
editor's complete offered snapshot before resolving its published reference. Out-of-date data
continues to display until replaced, following the reflection bake owner. Invalid author grids
or multiple volumes contribute no GI. Published atlas bounds/grid belong to that baked snapshot.
Editor Scene views and Play worlds pass through this shared source. SceneRenderPathAdapter also
uses it; the runtime executable still does not open an author Scene at launch, so this batch does
not add a separate startup Scene loader for either reflection or GI assets.

Volume membership tests `p + finalNormal * SurfaceBias`, with the same normal bias constant used
by sampling. The final TBN normal includes the double-sided backface flip. Capture and main
viewport share this test; no boundary epsilon or author-volume expansion is applied.

The grid is cell-centered, including axes with a single probe. Sampling clamps unrelocated grid
coordinates, then uses each neighbor's relocated position for wrapped normal weighting and biased
distance visibility. Chebyshev is cubed with a 0.05 floor; weights are clamped to 1e-6, crushed
below 0.2, then multiplied by trilinear weights. Probe data uses an exact texel fetch, not filtered
validity. Invalid neighbors are skipped; no surviving weight gives black, without a sky fallback.

The sky grid extends the authored cell-centered grid by one sample on every side. Its interior
samples share irradiance relocation and validity; boundary samples do not contribute to E or the
editor's authored probe counts. Each RG16F geometry tile is 16x24: 16x16 distance moments above
two 8x8 visibility tiles for roughness (0, 1/3) and (2/3, 1). Each octahedral tile has folded borders.
Capture classifies only the original +65504 sentinel as sky before clamping distance; the shared
GGX kernel filters this mask with 256 samples. E retains its original eight neighbors. Sky
visibility interpolates eight neighbors from the extended grid with the same distance/normal
weighting formula. This gives outer walls samples on their visible side without changing authored
bounds or inventing a brightness-dependent fallback. The 64-byte volume uniform carries both
atlas layouts; exact probe-data fetches use the geometry layout.
This geometric factor attenuates only global prefiltered sky radiance, including its residual
weight at local-reflection boundaries. Local cubes are not occluded a second time. No volume and
outside-volume queries retain the global environment contract. Separate prefiltering of radiance
and visibility is a low-frequency approximation, not per-pixel ray visibility. Three textures and
the 24-image / 63-DWORD local-shadowed profile are unchanged.

GI capture uses the standard/shadowed shaders with cull-none pipeline states. Frame flags.z alone
controls indirect-specular suppression and signed radial alpha; neither depends on the debug
macro. OPAQUE/MASK write signed radial distance, double-sided surfaces positive, sky/clear +65504.
BLEND keeps opacity for RGB blending while alpha factors Zero/One preserve the underlying distance.
The previous complete E is sampled inside; global irradiance remains outside. Reflection capture
uses final GI diffuse and geometric sky visibility with its ordinary alpha/culling behavior. No GI-specific shader
variant, extra bind group, depth readback or new RHI capability is required.

### Irradiance probe visualization

The editor forwards the selected visible IrradianceVolume identity per view. Forward resolves it
against that view's actual baked volume; absent results issue no sphere draw. The
`IrradianceProbePreviewPass` borrows the existing Frame binding and resident E/probe-data atlases.
One instanced analytic draw uses two triangles per probe. The vertex stage reads grid cell centers
plus FP16 relocation xyz, with radius clamped between 0.05 and 0.2 m from 0.05 times the smallest
baked grid-axis spacing. Its reflection widens Frame bindings 1 and 4 to vertex visibility without
adding a bind group or texture copy.
The fragment stage ray-intersects each sphere, writes logical scene depth, and samples that probe's
E along its world normal and displays E / π; invalid w=0 writes solid red. Both backends use the existing clip-space
boundary. The distinct `Irradiance probe previews` pass precedes transparency/tonemap and is excluded
from reflection/GI captures. The existing Reflection probe previews pass, bindings and shading are
unchanged.
