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

The module composes indexed geometry, material/frame bindings, HDRI or physical environment, and output
targets under `render_pipeline_forward::PipelineInstance`. Shader bytecode and pipeline layout come through
the RF-08 ShaderLibrary / ShaderPackage / reflection-owned layout contract. Indexed draw
submission is owned by `render_pipeline_forward::GeometryPass`; it is not a public pipeline contract.

RF-06 material capability boundary: the current Forward pipeline explicitly supports only the
current `StandardPBR` material schema. `render_assets/material` owns the StandardPBR color-space
and explicit optional texture fallback resources. Forward owns `ValidateStandardPBRMaterial`
(`geometry/forward_material_support.cpp`): supported model, Opaque/Mask/Blend, and single-/double-sided. Support
policy runs against this frame's actual materials before GPU cache lookup on both resolved and
explicit fallback texture paths. A residency cache hit is not proof that Forward supports the
material. Material schema/slot/color-space failures stay in resource/render-assets; residency
rejects GPU representations it cannot back. Opaque, alpha-mask, and alpha-blend StandardPBR modes
are routed through explicit Forward queues. Optional null texture slots use the StandardPBR
explicit texture fallback policy at GPU prepare, but null/missing/corrupt material references and
non-null missing/corrupt texture references are hard extract errors.

Lit PSO 由 GeometryPass 按实际使用组合懒创建：Opaque（包含 MASK）/Transparent ×
Back/None × CounterClockwise/Clockwise。单面 Back、双面 None；world 3×3 determinant < 0
选择 Clockwise。双面背面按 `SV_IsFrontFace` 翻转最终着色法线，
与选中的 FrontFace 一致。MASK 仅在 alpha 小于 cutoff 时 discard，BLEND 沿用透明队列与原排序，
不增加宏变体。第五材质槽是 AO，R 通道按 strength 与 1 插值，
只乘间接光（IBL diffuse + specular），直接光与 emissive 不受影响。空 AO 使用 1。
emissiveFactor 可大于 1；导入器把 KHR_materials_emissive_strength 乘入该因子。
KHR_materials_transmission 不支持，导入通过 sidecar warning 明确报告。

BC5 normals use the actual resident texture format in the indexed material row:
`metallicRoughnessPadding.w` is 1 for BC5 and 0 otherwise.
All Forward color variants reconstruct positive Z from sampled XY first, then apply
normalScale to XY and normalize. RGBA8 normals retain their XYZ path, including fallback textures.
Normal decoding does not require a separate binding or bind group.

## Depth and view-normal prepass

Editor scene views (including Play and auxiliary views) and the runtime scene adapter explicitly
request the prepass. Wireframe, both probe captures, material preview and thumbnails leave it
disabled. AOOnly can use the prepass and displays the effective occlusion of the shaded material.

Forward declares one per-view transient SceneDepth and, only when requested, SceneViewNormal
(`R8G8B8A8_UNorm`, color attachment + sampled). The prepass clears depth to 1 and normals to
zero, stores both, and uses Less with depth writes. It traverses the same opaque and masked draw
lists, VS modules and model pushes as scene_color. Masked fragments use the same base-color UV,
implicit LOD, vertex alpha and cutoff; equality with the cutoff survives. SceneViewNormal RGB
encodes the interpolated inverse-transpose vertex normal as 2×12-bit octahedral coordinates in
Duct view space (−Z forward, +Y up); A is 255 for geometry and zero for clear. Flip the normal on
back faces once, after the mirrored winding rule; normal maps do not affect this attachment.

Scene color loads read-only SceneDepth with Equal for opaque/masked geometry. Near the far plane
it rejects fragments at uncovered pixels using the alpha channel of the integer-pixel read from
Frame binding 8. Disabled lit views bind an existing 1×1 fallback at binding 8 and clear the coverage
flag. Transparency still uses Less with read-only depth. Sky,
probe previews, overlays and exposure retain their existing order. Equal permits multiple
fragments at the exact same stored depth; no artificial depth bias is used to choose a winner.

`PublishedSceneViewNormal()` is scoped to that view and graph build, like the depth binding.
Descriptors for physical normal textures are assigned after physicalization per acquired frame
slot. The prepass uses the same Frame UBO through a b0-only binding, never through a group that
binds its own output. FrameGraph and the existing transient owner govern transitions, resize
and abort. D3D12 discards texture and buffer state edits when a recorded command list is not
submitted. Read normals only with unfiltered integer texel coordinates.

### Ambient occlusion inputs and shading

Environment component schema 3 adds Ambient Occlusion (enabled by default), Radius (0.45 m)
and Intensity (1.0). Both older component schemas use these defaults without changing exposure
or baked-lighting inputs. Invalid enabled values are rejected for lit main views that request the
prepass; probe captures do not consume them.

Frame binding 7 is the screen-space AO texture. When Frame flags W bit 1 is set, opaque and
masked materials read it at integer pixel coordinates and combine it with material occlusion by
`min`. Jimenez multi-bounce occlusion affects indirect diffuse; Lagarde specular occlusion affects
indirect specular. Neither affects direct lighting or emissive. AOOnly displays the combined scalar
without exposure or tone mapping. Blended materials and views with bit 1 clear retain the previous
material-only AO behavior.

A lit view with a depth/normal prepass produces `R16G16_SFloat` SceneMotion only for TAA,
active GTAO, or an explicit graph readback. A compute pass reconstructs world position from
Standard-Z depth and writes current minus previous logical UV using unjittered camera transforms.
For sky pixels (depth 1), prior projection uses the same sky ray without camera translation.
A depth-equal, read-only draw overwrites velocities for moved opaque and masked geometry only,
using the same material coverage and face winding as the prepass. FrameGraph retains the passes
through their consumers, including an explicitly declared readback. SceneMotion needs one color
attachment, not MRT. Consumers reproject with `previousUv = currentUv - velocity` in logical
Y-down space.

With authored AO enabled and intensity above zero, Forward runs four compute passes:

| Pass | Reads | Transient writes |
| --- | --- | --- |
| GTAO depth prefilter | SceneDepth | WorkingDepth, five R32F mips; extent padded to a multiple of 16 and extended by edge replication |
| GTAO horizons | WorkingDepth, SceneViewNormal | WorkingAOTerm and WorkingEdges, full-resolution R8_UNorm |
| GTAO denoise | WorkingAOTerm, WorkingEdges, SceneViewNormal, WorkingDepth mip 0 | SpatialGTAO, full-resolution R8_UNorm |
| GTAO temporal | SpatialGTAO, SceneMotion, SceneDepth, SceneViewNormal, WorkingDepth mip 0, previous AO and depth history | SceneGTAO, full-resolution R8_UNorm; also writes the next persistent history pair |

The 64-byte push block stores logical and padded extents, near/far planes, radius and intensity,
signed inverse XY projection coefficients with their offsets, and the perspective flag. Positive
depth is reconstructed from Standard-Z using the logical projection. Integration keeps Duct
view-space normals and positions (−Z forward, +Y up); only the screen sampling step negates Y.
The horizon pass uses three slices, three steps on each side, and thin-occluder falloff. A
two-channel interleaved gradient noise with per-pixel PCG phase jitter drives slice rotation and
step placement. It uses full pixel coordinates and a fixed-point phase without a tiled pattern.
Submitted frames add a 64-phase R2 offset. Frame zero keeps the original spatial phase.
Slice angles are uniform in the plane perpendicular to the view direction.
Horizon lookups skip off-screen samples; the four depth lookups for edge packing
still clamp to the viewport. One edge-aware denoise pass applies the output power and intensity.
Uncovered texels are white, including alpha-tested holes without other geometry behind them.

The temporal pass projects current world position into previous view-space Z before depth
rejection, clips the reprojected history to the covered 3×3 spatial neighborhood, and decreases
its weight with pixel velocity. Newly revealed pixels can show one frame of spatial noise; small
subpixel differences can soften slightly. A cut or resize starts with the spatial result.

Each output owns its submitted camera, entity transforms and two R8/R32F history pairs. History
flips only on a submitted frame. A camera cut invalidates old samples immediately, even if the
cut frame aborts; allocation and GPU retirement still use submission tracking. A changed
camera/world key or AO re-enable starts a new accumulation. Motion and temporal bind groups and
buffers reuse the acquired frame slot. Their dispatches resolve the graph's physical textures
and rewrite the group only if the texture handles changed. Forward retires replaced histories at
resize, AO disable, view removal or shutdown.
FrameGraph synchronizes imported history images and the transient working textures. AO history
follows raster samples: with camera jitter it
reprojects using the previous minus current jitter offset in addition to unjittered motion.
Wireframe, previews and probe captures without a prepass produce neither motion nor temporal AO.

### Directional contact shadows

Contact Length is an opt-in supplement to CSM for opaque and masked Lit surfaces in Normal and
IndirectOff views. It requires an active sun and SceneViewNormal; it does not schedule a prepass,
motion vectors, GTAO or history on its own. Probe captures and AOOnly/IndirectOnly exclude it.
The full-resolution compute pass reconstructs view-space rays using the actual jittered
projection and SceneDepth mip 0. Eight samples test short blockers; angle, edge and distance fades
keep the result neutral away from valid hits. The phase is the output's TAA index, or zero with TAA
off. The forward shader applies the minimum of CSM and contact visibility to the directional term
only, including under Froxel; transparent surfaces do not consume background contact shadows.

Forward's existing Frame binding 7 is white when neither effect is active, R8 SceneGTAO when
only AO is active, or transient RGBA8 `(AO, contact, 0, 1)` when contact is active. The contact pass
copies final AO, or writes one when AO is off. Contact visibility never enters AO history.
Bits 1 and 2 of `environmentFlags.w` independently gate AO and contact. Compute bindings are
owned by the output's acquired frame slot and retired on disable, view removal or shutdown.

### Directional light shafts

Set a directional light's **Light Shafts** above zero to redistribute sky radiance into
sunward screen-space streaks. The setting is independent of Casts Shadow. A Normal Lit
perspective view must draw its sky and have SceneDepth, SceneViewNormal, and an authored sun
with positive effective irradiance. Orthographic views, debug views, and captures omit the
passes. A Physical Sky fallback sun cannot activate them.

Forward reads the opaque scene HDR after camera-medium composition and before previews,
BLEND, TAA/CAS, exposure, bloom, and tonemapping. Four compute passes own transient
RGBA16F resources per output: a half-resolution donor/receiver mask, a half-resolution
fine and coarse radial results, and a new full-resolution SceneColor. Two dispatches of the same
12-tap shader multiply the scales to form 144 logarithmically spaced taps down to half the sun
distance, with a 5% exponential tail. Both dispatches write incoming and outgoing terms,
use zero outside the viewport and include the area Jacobian in the incoming term.
The intermediate is bilinearly sampled in RGBA16F.
The final pass transfers capped radiance from sky to geometry, upsamples each term using
same-class prepass coverage and retains source alpha. It does not modify Froxel scattering or
introduce a second solar contribution.

### Ocean view boundary

Forward classifies the eye and the four corners of the jittered near plane before scheduling
camera-medium composition. A cached sum over the seeded, band-limited FFT coefficients bounds
the displaced mesh at all wave phases. The bound is **not** significant wave height: an eye well
above the current crest can still require the mixed path. A certified dry view keeps the ordinary
water graph. Mixed and wet views prepare the world's shared simulation early; a second output
in the same frame consumes the same wave fields.

Only a mixed view produces full-resolution R8 near-plane coverage. The near-waterline compute
pass first bins displaced triangles from the same morphed patch grid as the vertex shader. The
horizontal displacement bound expands the rest-space search. For tiles away from a crossing,
a local inverse and screen-space finite differences identify the medium; a vertical ray from
air resolves ambiguous or folded sheets by parity. Cut pixels use four spatial samples. A wet
view uses constant coverage one without creating that image. Both views rasterize the first
mesh interface into a separate R8 tag (bytes 0/1/2: none/front/back) and D32 depth. Neither
attachment changes scene depth. The topology comparison uses **opaque** depth, not depth after
the ocean draw. Final and the geometry diagnostics consume the same coverage, tag and depth.

A mixed view preserves the air composite on dry rays. Only front interfaces contribute air-side
water lighting and SSR; the back faces still write surface depth. Air light shafts mask donors,
stop radial sampling at the waterline and mask receivers. For a wet origin, `OceanMediumPass`
reads pre-atmosphere HDR, never the camera fog composite. A fully wet view skips camera air
composition, air shafts and water-surface SSR. Its fresh HDR destination needs no colour copy.

Water transport returns in-scattered radiance and transmittance for world-space endpoints. The
six integration steps sample local displaced wave height; neighbouring segments compose as
`J1 + T1*J2, T1*T2`. Surface refraction and direct underwater views use the same submerged
receiver correction. At a back interface, unpolarized Fresnel splits air-calibrated reduced
radiance without an exposure multiplier. Only refracting samples query the above-water opaque
Hi-Z trace or directional sky. Total internal reflection sees directional deep-water scattering;
subpixel samples straddling the critical angle decide independently. Backlit foam attenuates
the window and scatters incident light. Outside the mesh, a rising ray can exit at the far
mean plane; an empty horizontal or downward ray sees deep water.

Same-side transparent draws transport light over the segment ending at the fragment, not the
opaque receiver. TAA stores optical branch and near-plane coverage in two per-output R8 pages.
Only submission publishes the new page. A reprojected branch change rejects history locally
at the boundary, including on the first frame back in air; settled dry views use ordinary TAA.

### Water receivers

A lit ocean mesh reads opaque linear HDR **before** camera medium and light shafts. When that
image is also the water render target, Forward snapshots it before drawing water; otherwise it
reads the original directly. The ocean samples an immutable R32F copy of opaque depth and writes
the actual scene depth attachment. These per-view images are not requested by ocean-free views.

With positive `ssrStrength`, a visible air-side water mesh also requests a power-of-two R32F min-depth
pyramid. Mip zero covers 2×2 opaque pixels; padding is far depth. A separate premultiplied RGB /
solid-coverage pyramid excludes sky and leaves receiver alpha untouched. Prepare rasterizes the
same displaced instances at scene resolution. The trace normal low-passes the four slope bands;
the discarded slope energy contributes bounded anisotropic variance. Surface lighting retains
its full-band normal. Trace refines intersections in jittered screen space, fades near-horizontal
rays and waterline hits, and continues past rejected candidates. Resolve estimates hit coverage
from depth- and normal-compatible water pixels, using a wider footprint on distant rough water.
It filters opaque radiance around one representative hit, never treating a miss as black radiance.
The surface reads its resolved texel before Fresnel; unsupported areas use the environment.
The water-to-air transmission trace also requests depth Hi-Z when surface SSR is disabled;
it does not need the solid-colour pyramid. At 1080p the per-view incremental budgets are
36 MiB for a mixed view and 32 MiB for a wet view, including both R8 history pages with TAA.
Report the shared ForwardHiZ allocation separately; both reflection and transmission use
that same pyramid. Process GPU commitment is a separate measurement.
The textures are transient and descriptors belong to the in-flight view
slot; an aborted frame has no reflection history to publish. With reflections disabled the surface
binds resident zero radiance and needs none of those passes.

For views with caustics, bit 3 of `environmentFlags.w` lets opaque and alpha-tested materials
pack their unshadowed diffuse reflectance and the sun visibility they applied in the half-float
HDR alpha channel after coverage testing. Water point-loads both at the validated receiver,
removes exactly that sun and adds the caustic sunlight with the same visibility, so caustics end
where the opaque shadow ends. The correction applies to directional diffuse light, not emission,
IBL or local lights. Transparent materials retain their ordinary alpha. Receiver positions use
the rasterized view's jittered matrices and point depth; normals use the published view normal
or a same-surface depth difference.

Below the still water of a caustic view with cascades, the sun reaches opaque receivers along its
refraction. Casters above the water shade the entry point through the cascades; submerged casters
shade the underwater path through a refracted shadow atlas of two camera-centred levels, 64 m and
256 m wide, whose depth runs along the refracted ray from the still water. Both treat the sun as
an extended source: its refracted disk widened by the RMS slope of the drawn waves. Penumbrae
therefore grow with the distance to the caster and with sea roughness, and a waving shadow edge
reads as a soft, moving boundary rather than a cut-out. Underwater receivers skip contact shadows.

Waterline refraction approaches zero with optical thickness. Dry foreground rejects an offset;
a clear refracted ray instead sees deep water. At a submerged silhouette, filter only the solid
members of the bilinear footprint. The original water pixel supplies the shore depth.

Contact foam comes from opaque mesh parts that cross the still-water plane; parts wholly above or
below it do not touch the sea. Once per world and frame, before the foam source, the ocean
rasterizes them from above into four cross-sections, at ±0.5 and ±1.5 significant amplitudes
around sea level, over the 64 m and 256 m foam domains. Opposite surfaces cancel in each signed
winding count, so contact meshes must be closed or heightfields. Six Euclidean jump-flood steps
turn every cross-section into a signed horizontal distance in metres. The foam source
interpolates it at each water parcel's displaced position and instantaneous height, so the
contact follows run-up on a slope. Parcels that reach geometry add foam in proportion to sea
energy, surge height and exposure to the mean wave direction; gentle slopes count as head-on
because waves refract over them. Near geometry foam cannot flow inward, a return flow carries it
seaward, and it keeps the breaking-crest lifetime. Contact foam is then transported, aged and
shaded with the same history as whitecaps. The water draw reuses directional cascades for direct
sunlight on its surface.

### Temporal anti-aliasing

Editor and standalone Runtime load anti-aliasing from the project's `engine.toml`:
`[rendering].anti_aliasing` is `"off"` (default) or `"taa"`, `taa_sharpness` is 0–1 (default 0.30),
and `texture_mip_bias` is −1–0 (default −0.50). Editor commits the managed keys atomically before
publishing the AA settings at the next frame boundary. Backend and VSync selection apply at
startup. Environment v6 does not store AA; the v5 reader consumes and discards its historical AA
byte without modifying the project config. IBL, Exposure, AO and Bloom remain scene-authored.

TAA runs only on normal lit views with a camera, depth/normal prepass and a render extent of at
least 2×2. Wireframe, diagnostic and probe capture views never enable jitter, CAS or mip bias.

An eight-phase Halton(2,3) subpixel offset shifts the logical projection used to rasterize the
scene. Prepass, sky, geometry, transparency and probe previews share it. GTAO and motion reconstruct
depth with the shifted projection; motion subtracts the current pixel offset and stays in
unjittered UV. CSM, cluster construction, object masks, grid, outlines and world lines keep the
unshifted camera. The outline samples selection depth at the unshifted UV and scene depth at
that UV plus the raster offset. This aligns sampling coordinates, not raster coverage:
a blocker exactly on a pixel boundary can still toggle coverage between phases. Grid and world
lines keep their hardware depth test against the original scene depth. The backend vertex clip
adapter remains the only D3D12 Y flip.

PostChain resolves the fully drawn HDR scene after transparency. A positive `taa_sharpness` adds
a five-tap [contrast-adaptive pass](https://gpuopen.com/fidelityfx-cas/) in Karis-compressed HDR
with neighborhood clipping. CAS writes
only the transient `SharpenedSceneColor`; it never feeds `TaaHistory`. Exposure, Bloom and tonemap
consume that sharpened result, the unsharpened resolve at sharpness 0, or raw `SceneColor` when TAA
is off. Grid, selection outline and world lines then composite in that order onto
`DisplayAcesUnorm` `ViewportColor`; none contributes to exposure or Bloom. The resolve dilates motion from the closest depth, samples history
with five Catmull–Rom taps, and clips it against the current 3×3 color variance in
luminance-compressed YCoCg.
Non-finite HDR components are cleared and the range is bounded for FP16. Each view advances its
phase and ping-pong history only after submission; camera cuts, key changes, resize and enabling
TAA restart at phase 0. A cut keeps phase 0 pending until the next successful submission.
Committed views then cycle 1–64. Halton uses `phase % 8 + 1` so it retains
the original eight offsets; the full phase rotates both CSM and local shadow kernels. Views without TAA use SceneColor directly.

Each draw selects a sampler bank while retaining the same material row. Bias is clamped to the
device limit and affects only eligible mipmapped 2D material textures. A TAA viewport and a
reflection capture in the same frame can select bank 1 and bank 0 respectively. Shadow casters
select bank 0. Changing bias does not upload rows or duplicate texture views; overwritten sampler
references retire with the table versions that use them. CAS reuses a uniform buffer and bind group
per output and frame slot; disabling it or removing the output retires those slots.

A sudden disocclusion can soften briefly. Fast camera motion can leave mild lag on translucent
surfaces that do not write depth or velocity. CAS increases local contrast without correcting
those reprojection cases.

The heaviest color variant uses 23 ordinary fragment combined image samplers (22 without a Lightmap),
plus the indexed `SceneResources` group. D3D12 root tables remain 25 DWORD. Ordinary and indexed
descriptor limits are checked separately. Opaque, MASK and BLEND share the same 28 fragment variants;
the color pass binds group 1 once per layout and active table version, and changes material per draw
by setting the selector stream offset. BLEND remains sorted far-to-near.

Extraction classifies one culling grain on the caller instead of queueing a job and immediately
waiting for it. Larger candidate sets keep the same parallel classification and sort.

An editor composited view with an unassigned HDRI slot draws no sky and uses no global IBL;
it still extracts the authored exposure, AO, bloom and fog. If several Environments are active,
editor views use no Environment until the author resolves the conflict. Runtime and bake captures
retain strict admission. A non-null reference that cannot be resolved or loaded is a resource
error. Scene extraction leases assigned HDRI resources by output and current registered path.

Physical mode does not resolve or fall back to an HDRI asset. A world owns optical depth
(256×64), multiple scattering (32×32), and the 2 m reference sky view (192×108) and its
draw binding. A viewport at the reference height and lighting captures within 50 m of it
share those resources without dispatching another sky-view pass. Higher captures share
one sky view per metre of observer height within their frozen world. Other viewport
heights have private sky views; rotation, resolution, jitter and exposure do not
invalidate them. The graph packs disk-free sky radiance, diffuse irradiance and all seven
GGX mips into aligned GPU scratch ranges and copies them into cubes before shading.
The current frame reads the cubes through the existing Set 2; neither Forward
descriptor counts nor its root signature change. Cache keys advance only on submission.

The authored directional light supplies the unattenuated solar source. Direct lighting
uses atmospheric transmittance and the visible disk fraction, while Sky Intensity
scales only the sky and IBL. No authored light means a white 60° sky source, no direct
light or shadow. The disk is visible in ordinary lit views only and is excluded from
all IBL and Reflection captures. Irradiance and surface lightmap baking use the same disk-free
atmosphere from their shared ray scene; sky alpha no longer carries geometry.

Camera media use Environment component v8 fields. In a normal lit view, Forward writes
sky and opaque/masked surfaces first, then computes camera media into a separate scene-linear
color target. Probe previews and transparent draws follow; TAA receives the composited HDR
color. Attachment depth is unchanged. With fog and aerial perspective off, these passes and
targets are absent.

Physical mode can add two 256×128 RGBA16F atlases per output. Each atlas packs 32 depth
slices as 8×4 tiles of 32×32 texels. One thread integrates each unjittered ray once, stores
radiance and RGB optical depth at logarithmic distances, and reuses a submitted atlas until
the camera, optics or solar source changes. Consumers interpolate inside each tile and
between its two neighboring slices before computing RGB transmittance. Perspective rays
start at the eye; orthographic rays start at the corresponding point on the near plane.

Height fog works in both modes. It integrates the exponential density along each camera ray,
using the lower endpoint and a logarithmic optical-depth calculation. Sky pixels are
identified by prepass coverage and receive only height fog, evaluated at the ray's far plane.
Geometry is clamped to the same far plane. BLEND draws evaluate both effects at the fragment's
own distance and keep the authored alpha and sorting. They reuse Frame[7–8] via a separate
frame-slot bind group; opaque draws retain GTAO and view-normal bindings. The 368-byte Frame
uniform keeps the first 256 bytes and existing descriptor layouts unchanged.

A normal lit perspective view can opt into volumetric fog in the Fog card. Froxel injection
samples the existing directional and local shadow maps and the clustered light table (including
baked emitters). Directional shadows average two stratified samples along each slice;
directional and local scattering use the same normalized two-lobe phase function. A separate
compute layout reads the current irradiance-volume constants and three atlases. Valid probes
provide bidirectional diffuse radiance weighted by trilinear interpolation and visibility.
Outside probe coverage, the global sky contributes 15% in full directional shadow and 100%
in sunlight. Front-to-back integration writes cumulative radiance and transmittance at each
far slice boundary. The grid has 128 shifted-log radial slices with exact eye and far endpoints.
XY spacing starts at 8 screen pixels and coarsens to stay within 240×135 cells in landscape.

The cleared shadow fallback depth image is a persistent offscreen export for Fragment and
Compute. FrameGraph transitions it to ShaderRead after the clear even when all views use real
shadows that frame. Turning away from the last local shadow can then sample it without recording
another clear. Offscreen depth attachments without declared export stages retain their existing
final-state policy.

Each output owns its source, two ping-pong histories, and integrated RGBA16F 3D image. History
is published only after submission and invalidated on aborts, cuts, grid/projection/world
changes, or lighting changes, including probe-atlas replacement. A stationary view blends the
exact same history texel at 0.92. A moving view reprojects, clips against the variance and extrema
of the current texel and its six axial neighbors, and lowers history weight from 0.80 toward 0.56
with displacement or history disagreement. Composite and transparent shaders sample the near integral with a deterministic
depth bias of at most half a slice toward the camera, then apply the analytic far segment and
cap opacity once. Representable in-scattering survives half-precision rounding of transmittance
to 1 unless the opacity cap is zero. In this mode the AP compute pass writes one
256×256 atlas (radiance over optical depth); transparent variants sample it in Frame[7] and the
3D fog image in Frame[8]. Orthographic views keep analytic fog. The maximum Forward layout
uses 23 ordinary combined bindings plus `SceneResources`, with 25 D3D12 root DWORDs.

Diagnostic shading modes, wireframe, and lighting captures bypass camera media. Fog,
aerial perspective and per-light volumetric scattering do not participate in any offline
lighting bake revision.

## Local direct lights

Forward filters each world's immutable Point, Spot and Rectangle records against the current view's frustum.
With no contributors, the view uses the existing pipeline, without local-light bindings or dispatch.
Lit views with contributors use a separate Frame layout with one fragment structured SRV at binding
5. Wireframe and indirect-only views don't request the clustered layout; reflection capture can use it.

Each output and acquired frame slot owns its upload staging and GPU table. The FrameGraph orders
the light-prefix copy, compute mask gather and both opaque and transparent reads. The table begins
with 16 words per light and ends with one bit per light per cluster (32×32 pixels, 24 depth slices).
Perspective slices are logarithmic; orthographic slices are linear and support signed view depth.
Point and Spot use the shared BRDF with candela intensity, inverse-square distance attenuation
and the squared range window `max(1 − (d / range)^4, 0)^2`. The denominator is bounded at `(0.01 m)^2`;
zero distance contributes nothing because the direction is undefined. Spot additionally uses squared
interpolation between the inner/outer half-angle cosines; equal encoded cosines give a hard edge.
The spot axis is world-rotated local +Z. Directional shadows attenuate only directional light.
Probe transport includes local lighting at a surface bounce, not as direct lighting at the probe.
Reflection capture uses the clustered direct-light path. For measured budgets and product coverage,
see the [R5 baseline](../../reference/rendering/sponza-gpu-baseline.md#r5-局部灯回归门与产品验收).

Point, Spot and Rectangle lights persist a default-off `baked` property. Both scene
readers accept their schema-1 records as schema-2 lights with the default value.
The clustered light record uses word 13 bit 31 for this property; the lower
31 bits remain the light kind. The flag does not change light culling.

## Directional surface lightmaps

Lightmapped Forward profiles bind one linear RGBA16F `Texture2DArray` at Frame
binding 6: layer `2p` stores irradiance RGB and coverage A; layer `2p+1`
stores the directional vector. The draw pushes its page grid and reads its
FP32 UV rectangle from per-instance vertex slot 1. The fragment shader
selects the layer from continuous UVs; cross-page receivers have a one-texel
guard copied from neighboring interiors, including corners. Single-page UVs
sample directly. A zero-filled 1 × 1 × 2 array keeps the binding legal without
enabling baked lighting. Equidistant chart gutters have zero coverage and
write neither chart's signal. Forward accepts filtered coverage above
`1e-3` and divides both planes by that coverage before applying directional
gain, so a gutter tap cannot dim the neighboring chart. For covered front-face
fragments, baked lighting replaces indirect diffuse and suppresses direct contributions from
local lights marked baked. Invalid or unmatched texels and backfaces use the
regular lighting path. A zero direction vector, or equal geometric and shading
normals, gives unit directional gain.

On first use, residency queues at most 8 MiB of pixel rows per atlas per frame
(at least one row), plus the rectangle buffer on the final slice. Views in the
same frame transaction share that slice. Until the final slice, Forward uses
the unlightmapped variant without sampling the partial atlas. A failed upload
submission discards the partial atlas; aborting an unsubmitted frame preserves
the previously committed rows of an existing upload.

The editor bakes visible static opaque receivers even without probes. When a
request also contains probes, their capture/filter work completes before
surface tracing begins.

The shared ray-bake snapshot freezes static geometry, instance and mesh-artifact
identity, linear material means, effective lights and the sky. It does not need
UV1 and can pack a sky with no geometry. Positions and light origins are
rebased against an FP64 scene origin; mirrored instances keep their authored
front faces. The software backend packs a single buffer with 32-byte BVH
nodes (16-bin SAH, depth at most 48, up to eight triangles per leaf) and 64-byte
triangles (positions, stable source primitive ID, material, participation and
geometric normal). The bake session owns the buffer; Lightmap borrows it and
reports its last submission for retirement. The buffer is admitted against
the device's storage-binding range and reported device-local budget before
chunked upload. No geometry is paged or silently dropped to meet a limit.

Lightmap defaults to `Auto`: a capable Vulkan or D3D12 device uses Compute
Inline RayQuery; otherwise the bake uses software without loading the optional
hardware shader. `DUCT_LIGHTMAP_TRACE_BACKEND=auto|hardware|software` overrides
the startup preference, and an explicit bake request takes precedence over it.
Failure after selecting hardware ends that bake rather than retrying in software.
The selected backend is not part of the scene or its baked-input fingerprint.

Hardware preparation streams world bounds and packs shared object-space face
metadata instead of building the software tree. The active Forward residency
manager lends the original vertex/index buffers until the build fence retires.
BLAS reuse is scoped to this bake and keyed by mesh artifact and ordered participating
index ranges. A partition contains at most 1,048,576 triangles, including when
one authored submesh exceeds the limit. One partition is built per submitted
frame. TLAS builds in its own frame and the first trace waits for that frame.
An aborted recording does not advance the build cursor. Scratch and mesh leases
are released after TLAS retirement; the TLAS and BLAS stay live through the
last trace token. Both shader variants use the same transport and
receiver filtering. The hardware query confirms only triangle candidates in
the original ray interval, including hits on other faces closer than the self
bias. Probe-only and reflection-only jobs do not allocate acceleration structures.

Visible Static `MASK` geometry can block rays and supply secondary bounce material,
but only `OPAQUE` geometry can receive a Lightmap. `BLEND` never enters either set.
The snapshot decodes only mip-0 linear coverage for MASK: 8-bit alpha planes are
deduplicated by asset and decoded content and uploaded in a separate read-only buffer.
Untextured MASK uses texture alpha 1; an invalid bound texture aborts preparation.
Per-MASK corner attributes use the selected UV set and vertex alpha. Hardware shares
object-winding records by mesh artifact and UV set; software stores corners in BVH
triangle winding. Both trace paths use the same transformed UV, wrap and mip-0
base filter, and reject only alpha strictly below cutoff before accepting any hit.
MASK coverage inputs and cooked base-color artifact identity enter Lightmap freshness.
Fully opaque scenes have no MASK records or planes and bind only a four-byte placeholder.

Lightmap runs separate receiver admission, charting and texel rasterization.
Scene density determines receiver resolution. Receivers fitting the preferred
page size use deterministic shelf packing; larger receivers use a contiguous
virtual page grid without reducing density. A nondegenerate
opaque face with zero UV1 area, an out-of-range UV, or overlapping coverage
from a different chart rejects the receiver; guard-only contact warns. The
shared transport calls closest-hit or any-hit with the Lightmap participation
mask, and at the root texel samples only explicitly baked local emitters for
direct light. Secondary surfaces can also see realtime emitters and the sun.

A worker prefetches one receiver block against the shared chart/UV index. The
processor skips empty expanded blocks and streams each occupied core plus a
65-texel work halo through one reused work buffer, checked against the actual
device storage binding range. The scene's Lighting Bake quality defaults to
Final (32 independent pilot pairs, then 128/256/512 production pairs per
texel); Preview uses 64 production pairs. The trace work buffer includes a
packed list of valid texels. Each submission covers a timestamp-budgeted
range of that list and at most 32 pairs; the original virtual texel
coordinates still seed the samples. A receiver's unique, exactly reversed triangle
can share its self-intersection offset. Different triangles keep the closed
near interval, including distinct walls and contacts below that offset.
Explicit bake requests can fix the
production count and bypass the pilot. Two independently scrambled Sobol
sample sets preserve the paired transport estimator and feed a fixed FP32
variance guide. The five à-trous passes (1/2/4/8/16) use geometry, chart and
signal uncertainty to jointly filter energy and direction. Agreement between
the two estimates protects resolved peaks and edges; a black estimate or a
short, noisy indirect estimate still uses the spatial guide. Directional
confidence propagates the paired residual separately through lobe amplitude
and axis, so correlated brightness changes do not count twice. The guide, filters,
direction encode, pack and readback are submitted together with explicit
storage dependencies. Low-confidence directions fade to zero, including exact
zero L1 wherever half-quantized L0 is black; coverage is unchanged.

Non-finite readback fails before publication. Each retired core is scattered
into a leased scratch-file mapping. Page guards copy the final adjacent
interiors. Residency and the asset transaction consume the same immutable
mapping, without a full-atlas heap copy or synchronous scratch flush. Only
a complete candidate can enter atomic publication.
Quality and layout changes invalidate bake reuse without changing the physical
input revision or stripping compatible previous lighting. Preview and Final
use the same DLM0 v2 layout and Forward bindings.

## Indirect lighting query and views

Forward shares `shaders/src/common/indirect_lighting.inc` across its HLSL variants. The query selects diffuse E from the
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
float exposure and uint applyDisplayTransform (8 bytes) for Manual. The active scene Environment
supplies exp2(Compensation EV − Manual EV); without an active Environment the multiplier is 1.
All four display variants dither non-endpoint ACES output with a fixed pixel-space TPDF in sRGB
code units. They return linear light for the sRGB presentation path. Exact black, white, and the
AOOnly passthrough are unchanged.

Auto meters the linear HDR scene after transparent draws and any TAA/CAS.
Clear, Histogram, and Reduce run on the graphics queue; Bloom and Auto Tonemap consume the
same-frame result. Tonemap reads it from a fragment read-only structured buffer. Its 4-byte push constant
only selects the display transform. The 256 weighted log-luminance buckets use fractional
percentile boundaries and preserve actual min/max luminance in each bucket. Reduce adapts base EV
using raw wall-clock frame delta (clamped to 0.1 s); compensation is applied after adaptation.
Authoring validates that the two percentiles are strictly ordered after rounding to the same
basis points sent to Reduce.

Each output owns one persistent 4,108-byte buffer; descriptor inputs are per acquired frame slot.
The graph returns the buffer to ShaderRead, and only submission commits history and consumes
reset. A document, attached world or camera identity change, entering Auto, or an explicit cut
resets adaptation; ordinary movement, resize and output format changes do not. Probe visualization
freezes committed exposure, or displays at 1× if history needs initialization or reset. AOOnly,
probe capture and asset thumbnails do not meter or advance that history. Exposure edits do not
invalidate baked lighting.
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
`Scene → Lighting → Bake` runs stale stages in dependency order: Irradiance, Surface Lightmap,
then Reflection. Reflection uses the selected GI and shares the final, current Lightmap mount
with the author world. The editor keeps the old mount during upload and publishes
the new mount only after every layer and rectangle is resident. Cancelling an
upload drops the pending candidate without replacing the old mount. When the
scene is registered, the surface atlas appears first in memory;
reflection capture waits for the `.ductlightmap` artifact to be adopted so that the published
reflection recipe names the same inputs after reopening. Save persists the scene-level reference;
baking does not rewrite the scene. Unregistered scenes keep an in-memory atlas only.
Local light energy changes invalidate Lightmap and Reflection; effective shadow settings invalidate
only Reflection. `Bake Lightmaps Only` bypasses both probe stages; `Rebuild All` starts all present
stages from scratch. In-flight commands cannot replace the active request.
The editor holds immutable mesh, material, texture and sky inputs while a job packs the
lightmap scene. The published lightmap set owns the atlas and its receiver mesh artifacts.
An active Play world keeps its cloned set alive when the author world replaces or detaches it;
the resources are released when the last owner drops that set. A mesh artifact replacement
invalidates the author bake. GPU progress counts retired nonempty tile/sample batches and the
five postprocessing steps per receiver. The editor keeps or reopens a stale lighting atlas as a
preview only while the static opaque receiver set and every receiver mesh artifact still match.
The status bar names the stale layer; incremental Bake replaces it. An incompatible receiver
set detaches the atlas. Reflection capture and standalone runtime still require the exact current
input revision; neither consumes stale preview lighting.
If a stale lightmap includes direct light from a local light with **Bake Direct Light** checked,
editing that light's switch or parameters, or unchecking **Bake Direct Light**, can leave the old
direct contribution or add it twice until rebake. Stage 2 will resolve this with multi-page
lightmaps and revised light modes.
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

The pipeline owns a Library snapshot until shutdown. Every geometry profile uses it for deferred
shader lookup, including the default profile's depth-normal and clipped local-shadow shaders.
The caller's Library is only borrowed during Create.
Lit views with Ready probes lazily use the `local_reflections` shader/layout profile (plus
shadowed/indirect_debug combinations). The original Environment group gains eight individually
named cube bindings 5–12; binding 0 extends the existing UBO to 400 bytes. Frame is 256 bytes,
including the 64-byte clustered suffix; model push remains 64 bytes, and no bind group is added.
The shadowed local profile requires 22 ordinary fragment combined bindings, or 23 with a Lightmap.
Both use the same indexed material group.
Root-signature admission retains the RHI's 64-DWORD limit. Actual Vulkan limits and D3D12 binding tier populate the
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
包含相机视锥外对象，独立于原 scene color 可见项。有效的局部阴影灯也会请求同一批 CPU caster；
方向光 CSM 的调度条件不变；局部灯阴影可独立开启。`MaterialResource::IsShadowCaster()` 排除 BLEND。

`PipelineInstance::PrepareGpuFrame` 计算四级 CSM；缺相机、无有效单方向光或 Wireframe 时不注册阴影。

- 固定四张 2048×2048 D32_SFloat transient texture（合计 64 MiB 原始像素）：`shadow_map_cascade_0/1/2/3`。
- `shadow_depth_N/<OutputId>`（Owner=Scene）先写深度；scene_color 与 scene_transparent 读取全部四张。
  附件 clear=1、store=Store；FrameGraph 独占 DepthWrite→ShaderRead 转换，回调使用 External policy。
- `CascadedShadowManager` 对透视用实用混合 split（λ=.65；对数项的 near 下限为 0.5 m，短覆盖平滑退出），
  对正交用均匀四级，near 可为负。
  两者覆盖 `[cameraNear, min(cameraFar, shadowDistance)]`；距离默认 100 m，区间为空时不注册阴影。
  每级包含前一级末端 15% blend 段，在相机空间取八角点包围球，半径按固定
  1/16 世界单位向上取整。为球心取最近 texel 时仍覆盖全部角点，取整前预留半 texel 余量。
  光源视图只有由光方向决定的旋转，网格原点固定在世界原点；球心 XY 取最近的
  `texelWorld=2r/kShadowMapSize` 网格点，XY 比例不受相机位置和朝向影响。
  RenderItemBatch 随本帧 caster 列表发布各 submesh 经 worldFromLocal 变换的真实世界 AABB；
  light-space 上游边界取这些包围盒与接收球的更上游者，下游边界取接收球下游端，
  不再使用固定上游距离。无 caster 时用接收球自身 z 范围。
  GPU Prepare 前按每级实际正交盒剔除 caster 的世界 AABB，仅给各级可见集合的并集上传和 touch
  mesh/material/texture，级内索引映射到该并集；四级之外的驻留资源可以正常老化。RecordShadow 只提交
  本级列表，保留盒边界相交项，下一帧重建列表，不复用旧视图的可见性。
- OPAQUE 深度 PSO 无 fragment；MASK 保留 albedo UV0/1、变换、base factor、vertex alpha 和 cutoff。
  cull/front-face 延续材质双面与镜像世界矩阵规则。阴影只调制直接光，IBL/ambient/emissive 不变。
- GeometryPass 在创建期复制普通阴影所需的 shader package；矩形灯裁剪阴影按需从
  Forward 持有的 Shader Library 查找。开启阴影时才创建对应 RHI shader/layout/PSO。
  关闭时仍使用原 `standard_pbr` shader/layout。
  FrameUniforms 的原 192 B 字段偏移不变。ShadowUniforms 为 512 B：4×matrix（0）、splits（256）、
  texelWorld（272）、depthRange（288）、view-forward/near（304）、depth/normal/blend/distance-fade（320）、
  flags（336：CSM、局部阴影、采集空间噪声、时域相位）、PCSS 参数（352：半角正切、贴图尺寸倒数、
  贴图尺寸、0）、两级折射阳光 matrix（368）、水下参数（496：静水高度、映射水下路径、波面 RMS 斜率、
  折射图存在）。
  有效 far>0 时在 90%～100% far 线性淡出（100 m 时 90–100 m）；far≤0 时用实际覆盖
  `[near, far]` 的末尾 10%，宽度 `0.1*(far-near)`，起点 `far-width`。例如 [-100,-1]
  在 -10.9～-1 淡出，far=0 不零除。保留正 far 外观的分段规则跨零不连续；范围外按受光处理。
  Shadow group 位于 set/space 3：UBO 0、
  非比较最近点深度数组 1/count 4，与 Atlas 5、折射阳光 Atlas 7 共用 ClampToEdge sampler；
  14,352 B 只读元数据 6。
  scene model push 在 D3D12 space 4。统一表后最重 Forward 根签名仍为 25 DWORD。
- MaterialBindings 按 OutputId × 实际 RHI frameSlot 持有 shadow UBO/bind group，在该 slot 退休并
  physicalize 后更新；四个数组元素均初始化再绑定。移除 view 后随最后提交 token 退休；sampler 经
  GPU Runtime Acquire/Release 生命周期管理。不存在 descriptor frame scope 自动释放假设。
- depth bias 与 normal offset 均以 texel 为单位，默认 1 / 1；三机位静态偏移对照见 R2 规格 §2.5，
  连续运动与接触质量仍需用户人工验收。
  采样位置沿插值顶点几何法线（背面翻转，不使用法线贴图结果）移动
  `normalOffset * texelWorld[c] * (1-saturate(N·L)) * max(saturate(N·L), 0.1)`，抵消接收面外推对
  掠射角法线偏移的放大；比较深度再减去
  `depthBias * texelWorld[c] / depthRange[c]`。方向光 schema v4 增加弧度字段 `angularDiameter`
  （默认 0.53°、范围 0–10°）；v3 补默认值，v2 仍为 opaque。非有限值禁用方向光，有限越界值只夹紧
  渲染提取值并告警。Inspector 在 Casts Shadow 开启时用以度显示的 NumberField；不进入 Scene 快调栏。
- 直径为 0 时用一次 2×2 gather 做亚纹素双线性比较。正直径先以 `20 m * tan(半角) / texelWorld`
  确定（1–10 texel）16 点遮挡搜索半径，再由平均遮挡距离估算半影，用 16 点滤波（0.75–10 texel）。
  遮挡搜索和滤波都按每 tap 的连续坐标给四点加权，并在各自 texel 中心用接收平面梯度修正参考深度。
  级联融合共用同一旋转角，淡出公式不变。
  两类阴影视口使用相同 Q0.32 IGN + PCG，相位 1–64 加黄金比例偏移；相位 0 完全静态。
  诊断视图不推进旋转；探针采集使用量化世界位置（CSM）或光空间位置（局部阴影），不依赖屏幕像素或时间。
- 无效 caster 包围盒、不可逆相机、非法裁剪区间、shader/descriptor/资源分配及录制失败沿 Result
  返回原根因并结束本帧，不静默降低级数/分辨率；构图/物理化失败仍遵守原帧事务回滚。

## 局部灯 Shadow Atlas

非探针采集的实时视口按世界联合选灯，评分取可见视口最大值。世界内按稳定灯键打破平局；
实时历史提供分档滞回和上帧授予优先级。每灯原子申请同档伙伴 Tile（128–1024，
每边 10 像素保护带），每世界上限 64 灯、128 面。无授予时不创建 Atlas。
同一世界仅一个 4096×4096 D32 Pass：清图一次，按面设 viewport/scissor，
先以覆盖该灯全部扩角视锥的保守球筛选 caster AABB，再测试各面视锥。矩形灯在
逐面测试前剔除整个落在发射面背后的 AABB，穿过发射面的几何仍在深度着色时裁切。
方向光与局部面共用 caster 驻留准备。各面保持 caster 顺序，裁切绑定每面一次，
Opaque 不绑定遮罩材质，重复的管线、材质和顶点/索引绑定不重新录制。

实时 Atlas 由 FrameGraph 的瞬态槽管理；矩形裁切 UBO 与绑定组按世界和在飞帧槽复用。
帧槽获取后只写平面值，容量不足才扩容。扩容、世界解绑后的下一帧边界和销毁均按最后使用的
GPU 提交令牌退休旧资源；中止未提交的帧不替换该令牌。每个视口依据 cluster 源灯索引独立构建 14,352 B 元数据
（16 B 头，64×32 B 灯记录，128×96 B 面记录）。元数据随 slot 上传；
FrameGraph 声明传输写到片元读，并为不透明、MASK 与透明队列声明 Atlas 深度写到片元读。
CSM 或局部阴影独立启用，缺席的部分绑定共享 1×1 全亮深度与空记录。局部可见性只乘
对应灯的贡献，不乘方向光或环境光。Reflection 在六面联合视锥中确定同一套灯和 Tile，关闭历史滞回；
每面仍按自身 cluster 索引上传元数据。最终烘焙遇到预算拒绝时失败，不发布缺阴影的反射。

Point 和 Spot（含五面宽角 Spot）用 Source Radius 控制球源 PCSS。灯记录保持 32 B；
`settings.zw` 是球源的 `(radius, 0)` 或矩形的两个半尺寸。零半径仍走 16-tap、1.75 texel
PCF，不搜索遮挡物。球源在接收射线的垂直平面构建采样椭圆；16 次遮挡搜索将跨面样本投到
接收面的深度轴，随后以 24 次 PCF 过滤，主轴最多 8 texel。有效正半径参与反射烘焙 freshness；
零半径不改变既有指纹。

Rectangle 的亮度为 cd/m²；固定亮度下，改变面积不调低或补偿亮度。局部 X / Y 为宽 / 高，+Z 单面发光；
Range 从矩形最近点起算，采用同一平滑窗，背面、范围外和禁用不贡献。按 Range 加半对角线构造保守分簇包围球。
实时 Rectangle 着色使用 [Heitz 等人（2016）](https://doi.org/10.1145/2897824.2925895) 的单波瓣 LTC：接收面和 LTC 空间分别裁地平线，
按边积分求镜面项，漫反射的 Fresnel 余项用球面三角形求积。离线
`tools/generate_ltc_lut.cpp` 拟合 Forward GGX/Smith，按对数粗糙度和有符号视角行序
输出正行列式逆矩阵与两个 Fresnel 能量矩。Environment set 2/binding 4 的 RGBA16F
纹理保留原 BRDF 区域；两个 LTC 区域在右下角。无天空时也绑定含 LTC 的纹理。
两个 Fresnel 能量矩共用同一空间波瓣，因而不能复现镜面峰外的角度依赖 Fresnel。
硬性精度回归独立比较漫反射和 `F0 = 1` 镜面基函数；低 `F0` 和有色金属保留能量、
有限性与连续性检查。以 `r = 0.9`、`N·V = 0.25`、距表面 1 m 的 10 cm 方灯为例，
沿视线平面取 `−75°` 和 `+45°` 两个入射方向，独立积分得黑色电介质与
`F0 = 0.9` 灰金属的亮度比为 0.28146 和 0.04444。单波瓣对此只能给出同一个比值，
至少一个积分亮度误差达到 43.13%（即使两个方向的波瓣积分可各自任意缩放）。

Point/Spot 用 16 tap Vogel PCF；Rectangle 先用 16 tap 搜寻遮挡，再按投影导数
生成各向异性椭圆，用 24 tap PCSS 滤波。各 tap 在目标面上校正接收平面深度，
跨面遮挡距离转换为中心面上的线性深度后才平均。Tile 内原始 D32 采样使用最近点，
屏幕噪声使用全分辨率 IGN，不作 64 像素平铺；Reflection 启用灯空间量化相位，使探针六面不按各自的屏幕原点重新起相位。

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
| `forward_render_pipeline_internal.h`; `frame/forward_render_pipeline.cpp`, `frame/forward_view_preparation.cpp`, `frame/forward_view_graph.cpp`, `frame/forward_frame_physicalization.cpp` | Runtime-only assembly service and concrete `render_pipeline_forward::PipelineInstance`. The frame units separate lifecycle, view preparation, graph assembly, and physicalization. They retain transient pool and `PostChain` ownership; `BuildGraph` is the only Forward composition entry. |
| `forward_pipeline_frame_state.h`, `frame/forward_pipeline_frame_state.cpp` | Explicit Forward frame state machine: Ready -> FrameBegun -> Extracted -> GraphBuilt -> Ready/ShutDown. Sub-owners keep only their own resource state. |
| `forward_frame_uniforms.h`, `frame/forward_frame_uniforms.cpp` | `FrameUniforms` GPU ABI (192-byte base with a 64-byte clustered suffix) and `BuildFrameUniforms`. |
| `forward_frame_target_manager.h`, `frame/forward_frame_target_manager.cpp` | Scene/viewport target declaration, persistent ViewportColor (`OutputTexture`), and this-graph SceneColor/SceneDepth/display bindings. Does not own Tonemap bytecode or Tonemap GPU state. |
| `forward_material_support.h`, `geometry/forward_material_support.cpp` | Forward StandardPBR support policy: schema plus supported model, alpha mode, and single-/double-sided. Called before GPU cache lookup on the prepare path. |
| `forward_material_bindings.h`, `geometry/forward_material_bindings.cpp` | Owns frame, shadow and wireframe bindings; resolves StandardPBR texture views and material rows for geometry prepare. GPU Runtime owns the physical indexed group; residency owns rows and shared slots. |
| `forward_geometry_pass.h`, `geometry/forward_geometry_pass.cpp` | Indexed geometry: draw lists, shared DrawIndexed recording, Lit opaque/alpha-test/transparent PSOs and optional Wireframe PSO/layout, and prepared geometry records consumed by the object mask. Does not own camera, world, output, or tonemap. |
| `indexed_object_mask_pass.h`, `geometry/indexed_object_mask_pass.cpp` | Geometry-owned ObjectMask: draws selected Opaque StaticMesh into this-graph D32 selection depth and UNORM class. Empty request or no supported objects declare no GPU work. Overlay composite consumes the typed bindings. |
| `geometry/forward_lightmap_binding.h/.cpp`; `forward_shader_layout.h`, `geometry/forward_shader_layout.cpp` | Lightmap stream binding and Forward shader layout helpers. |
| `lighting/` | CSM and local shadows, light clustering, GTAO, contact shadows, temporal passes, and probe previews. Existing consumer headers remain at the root; private contact-shadow and irradiance-preview headers live with their implementations. |
| `forward_environment.h`, `environment/forward_environment.cpp` | Shared scene-environment admission and layout; Lit-only IBL/BRDF/inert GPU preparation returns per-view facts to ViewState. |
| `environment/hdri_sky_pass.h/.cpp` | HDRI sky shaders and PSO. Records the fullscreen sky draw; borrows the geometry pipeline layout. |
| `environment/physical_sky_pass.h/.cpp` | Physical atmosphere LUTs, world IBL cubes, and per-view fullscreen sky. Owns generated GPU resources and publishes them through the existing environment layout. |
| `environment/camera_medium_pass.h/.cpp`, `environment/light_shaft_pass.cpp`, `environment/volumetric_fog_pass.cpp` | Camera medium, directional light shafts, and Froxel fog. The shared C++/shader `analytic_height_fog.inl` stays at the root. |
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
          request is non-empty and supported objects exist / PostChain TAA → CAS → Exposure →
          Bloom → Tonemap (when enabled) / overlay ViewportColor / final output slots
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
272 B 材质行的每槽首个 UV row.w 保存 UV1 选择（0/1）。片元先求 UV0/UV1 导数，再将各槽 UV 与梯度交给显式 `SampleGrad`。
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
| Keep editor overlays display-referred | Forward accepts a nonempty `OverlaySetDesc` only for `ViewportTexture` output, validates stable ids and depth preservation, then records each pass once in registration order after Tonemap. Grid and world lines use read-only SceneDepth; the outline samples SceneDepth and the geometry-owned ObjectMask. Whole-set replace/clear is allowed only at frame boundaries. |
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
requested RGBA is linear, scene-referred color written to SceneColor before tonemap.
Object-mask and depth storage are unchanged; grid and selection composite onto the viewport display afterward.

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
environment, object-mask request and FrameTargets. `MaterialBindings` owns frame UBOs and all main
geometry bind groups (base, clustered and lightmapped) by OutputId and retired frame slot.
`LightClusterSlot` owns the compute inputs, output and compute binding only. Sky and probe previews
still use the base frame layout; depth/normal and wireframe use the uniform-only layout.
`PostChain` owns the manual/auto tonemap programs separately from each view's frame-slot bindings.
All view passes enter the same FrameGraph with distinct names and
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

Reflection capture views use ordinary Forward local direct lighting, shadow visibility, and valid
Lightmap texels. Baked lights skip realtime direct only at covered front-facing texels. Capture
exports pre-tonemap RGBA16F and skips local-probe sampling, overlays, the depth-normal prepass,
XeGTAO and exposure. The editor bakes irradiance separately by tracing its frozen scene; it never reads the surface Lightmap.
An immutable product lighting preview (reflection cubes and irradiance atlases) is uploaded as
a whole set in its own residency transaction before the normal geometry/material upload transaction.
Ordered CPU irradiance inputs are resolved once per view for both transactions. The preview index is
selected from the same atlas-region order used by the shaders. Failure rolls back the whole offered set while
the previous accepted generation remains available. This-frame diagnostics identify a preview upload
failure only after successful rollback, allowing the editor to abort the unsubmitted frame and fail the
bake without relabelling unrelated scene or device/cleanup errors. Capture/readback scheduling belongs to render runtime; progressive
CPU work, stale checks, preview replacement and final asset transactions belong to editor-app.

### Irradiance volume consumption and bake

All standard/shadowed/local-reflection/indirect-debug scene variants use the same GI source.
Frame binding 0 is the 256-byte Frame UBO; binding 1 holds the region count and the 112-byte records
of `IrradianceSetUniforms` (3,648 bytes total),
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
Unregistered or wrong-type references remain errors. The editor bake owner offers one complete
snapshot only while its author identities match the current scene. A stale snapshot for the same
authors can remain visible until replaced. Without an offered snapshot, the source joins loaded
published references with the authored regions. Invalid author grids are skipped. Published
atlas bounds and grid belong to the baked snapshot. Editor Scene views, Play worlds, and the
standalone runtime consume GI through this same source.

Volume membership uses the unbiased receiver position `p` with a floating-point boundary tolerance.
After selecting a volume, the query position is `q = p + Ng * min(0.02 * h, 0.02 m)`, where `Ng`
is the geometric normal and `h` is the shortest cell spacing. View bias is zero.

The grid is cell-centered, including axes with a single probe. Each query clamps its grid
coordinates, fetches validity exactly, and rejects invalid probes or relocated probes behind the
geometric normal at `p`. The surviving probes use squared wrapped cosine and cubed distance
visibility from `q`, crushed below 0.2 without a visibility floor. Both diffuse and sky visibility
divide by the larger of the accumulated visibility weight and 0.2 times the accumulated geometric
weight, after applying trilinear factors. Only absent geometric support triggers one unbiased
retry at `p`. Zero visibility returns zero rather than falling back to global lighting.

Each placement batch first traces rays to propose an offset, rounds the offset to FP16, and
revalidates the relocated position without moving it again. In both ray backends, a placement
backface counts as a front hit if the ray also intersects a front face on the same represented
plane with opposite winding. Both hits must pass material coverage. A separate nearby layer
does not cancel the backface. Probes inside closed solid geometry or with a backface fraction of
at least 9/16 are invalid. Invalid probes do not trace transport rays and retain their offset
and invalid bit in DIRV v3.

The sky grid extends the authored cell-centered grid by one sample on every side. Its interior
samples share irradiance relocation and validity; boundary samples do not contribute to E or the
editor's authored probe counts. Each RG16F geometry tile is 16x24: 16x16 distance moments above
two 8x8 visibility tiles for roughness (0, 1/3) and (2/3, 1). Each octahedral tile has folded borders.
The bake classifies only a ray miss as sky. A hit beyond the distance-moment range saturates the
distance but remains an occluder. The sharpest sky tier reconstructs a cube texel footprint with
direct rays; the other three tiers use a solid-angle-weighted GGX convolution. E retains its
original eight neighbors. Sky
visibility interpolates eight neighbors from the extended grid with the same distance/normal
weighting formula. This gives outer walls samples on their visible side without changing authored
bounds or inventing a brightness-dependent fallback. The 64-byte volume uniform carries both
atlas layouts; exact probe-data fetches use the geometry layout.
This geometric factor attenuates only global prefiltered sky radiance, including its residual
weight at local-reflection boundaries. Local cubes are not occluded a second time. No volume and
outside-volume queries retain the global environment contract. Separate prefiltering of radiance
and visibility is a low-frequency approximation, not per-pixel ray visibility. GI still uses three
atlas textures.

Probe placement, geometry and energy use the shared ray-bake scene, not a six-face Forward capture
or a previous irradiance atlas as feedback. Reflection still captures six Forward HDR views and consumes
the selected complete GI result, including directional sky visibility, with ordinary alpha and culling.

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
