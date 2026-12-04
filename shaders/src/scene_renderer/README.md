# Scene Renderer Shaders

Forward scene shaders with alpha-aware PBR, vertex attributes, skybox and IBL support.

## Source Files

- `forward/scene.vert.hlsl` and `forward/scene_vertex.hlsli` -- Four color vertex entrypoints share the
  model/affine and clip-space path. Color adds a flat material selector; opaque depth-normal does not.
- `forward/scene.frag.hlsl` -- Common PBR program for all 28 color variants. Loads one material row
  from `SceneResources`, then samples its five texture slots and independent samplers.
- `local_lighting/rect_light.inc` -- One-sided rectangular emitter using Heitz et al. (2016) LTC. It clips
  the solid angle to the surface horizon, then clips the transformed polygon to the LTC horizon.
  The two 64×64 tables share Environment binding 4 with the split-sum BRDF LUT, sampled at LOD 0.
- `forward/variants/scene_shadowed.frag.hlsl` -- Shadow-enabled scene variants.
  `../common/csm_shadows.inc` reads raw cascade depth with one 2×2 gather per continuous tap.
  Each texel gets its own receiver-plane reference. Zero diameter uses one bilinear compare;
  positive diameter uses 16 weighted Vogel blocker taps and 16 PCSS filter taps. The penumbra
  grows with light-space blocker separation and `tan(angularDiameter / 2)`. Normal bias is
  scaled by the same grazing cosine used for extrapolation, so that extrapolation cannot
  amplify it. Cascades keep the 15% blend and 10% distance fade, with no new bindings.
- `shadows/shadow_depth_clipped` -- Rectangle-light depth writers. Set 0 carries the emitter plane; the
  vertex shader interpolates signed world-space distance and the fragment shader discards the
  back half-space, including the plane itself. The masked variant also applies the existing
  material alpha test (set 1). CSM, Point and Spot retain their existing depth shaders.
- `../common/local_shadows.inc` -- Shared PCF/PCSS consumer for clustered Forward.
  Set 3 is the same for every shadowed variant. Face matrices are read as four column vectors;
  tap coordinates stay in logical Y-down space, including across cube faces. CSM scales only
  directional direct light, and local visibility scales only the matching cluster record.
  `../common/shadow_rotation.inc` shares viewport IGN/PCG rotation with CSM. TAA cycles through
  64 committed phases while projection jitter keeps its eight Halton offsets. Phase zero is
  static. Captures ignore temporal phase and hash quantized world (CSM) or light space (local).
- `shadows/shadow_depth.vert.hlsl` and `shadows/shadow_depth_mask.frag.hlsl` -- Depth-only opaque and alpha-mask caster shaders.
- `shared/scene_material.hlsli` -- The 272 B material row, UV selection and gradients, and MASK
  alpha test used by Forward color, motion, depth-normal, and both shadow families.
- `sky/skybox.vert.hlsl` -- Fullscreen triangle vertex shader: reconstructs world-space view directions from `inverseViewProjection`.
- `sky/skybox.frag.hlsl` -- Fragment shader: samples the active environment cubemap from set=2 binding 1.

The runtime preview's default environment is `resources/engine/kiara_1_dawn.ductenv`, generated from
Poly Haven's CC0 Kiara 1 Dawn HDRI. Resource provenance and regeneration commands live in
[Engine resource README](../../../resources/engine/README.md).

## Ocean

FFT assembly publishes the rest-space height gradient separately from the horizontal
displacement Jacobian. Ocean surface and foam birth combine them using the same cascade
fade, wave scale and choppiness as the displaced mesh. No finite differences of a
quantized displacement map are needed for the surface normal or foam transport area.

C4 is a slope-only 4 m Elfouhaily band. High and Ultra resolve it at 512² (2 cm
wavelengths are outside the taper); Low resolves it at 256² and represents the
removed tail statistically. Its RG first moment and RGB second moment are both
box-filtered from mip zero and sampled together with an isotropic LOD based on
the longer axis of the rest-space pixel footprint, in metres. The resolved
slope fades between 1.5 and 8 cm footprints. The free short-wave spectrum and
its statistical tail use a surface wind of max(0, 2.5 + 1.6 × sea state) m/s;
only the shared transition uses the O1 wind fit. The Beckmann distribution receives twice the missing
slope covariance in its shading tangent basis, with foam damping applied to
both resolved and unresolved slopes. Wave scale also affects both, as a linear
gain on slope and a squared gain on covariance. The O1 displacement bands remain unchanged.

The macro visibility grid covers 1024 m about the first active view of a world.
It bounds displaced C0+C1 triangles from a 2048 m rest patch. Leaf bounds also
keep the candidate rest-index rectangle for geometric tracing. Scatter and
both visibility passes read the same FP32 vertex cache. The sun field is
sampled every 4 m over the rest patch's central 1024 m; the sky field uses
8 m samples and integrates 8 or 16 world-space azimuths. Visibility queries
that exhaust the budget use only proven triangle heights. Views bilinearly
sample the two fields and apply their own distance fade. Wave occlusion affects
direct sun and diffuse sky light, not the horizon reflection compensation.

Residual foam transports area-weighted load and age with the same upwind
face flux, including at a convergent Langmuir streak. The flow is evaluated in
world space and pulled back through the displaced surface Jacobian. Existing
cells rebase by integer offsets; newly covered cells inherit the enclosing
layer. Quadratic loss damps both transported moments by the same fraction.
The foam grid tops out at 512 cells per side (12.5 cm in its finest layer),
independent of the wave FFT resolution.
The default 7 m mixed layer gives a 14 m windrow spacing, independent of
bathymetry. Residual decay defaults to 0.16/s before wavelength-dependent lifetime
scaling. Bubble extinction is integrated in the water column; spindrift
integrates back along the wind to the emitting breaking water rather than
testing the receiving pixel for a crest.
The Foam Coverage diagnostic shows active, residual-only and total coverage
in the red, green and blue channels. Langmuir and Spindrift stay in the Foam
Inspector group because they tune a sea state rather than a per-frame action.

The displaced surface and the infinite continuation share the observer's Physical Sky
View LUT (or HDRI base cube) and the same horizon color and medium path. The horizon uses
the plane intersection up to 25 km, not the camera's geometry far plane; Physical Sky's
existing aerial volume covers that range only in views drawing an ocean horizon. Near the
tangent, color converges to the same sky and fog without changing scene depth
tests or the camera clip distances.

Ocean uses the base Frame layout even in clustered or lightmapped viewports. It binds the
view's sampled camera medium when present and only draws in lit, non-AO-only views. With
no visible skybox, the horizon converges to the view's linear clear color instead of the
IBL fallback. The editor eye masks the selected Ocean, Environment or directional light
at view extraction; it never changes authored component state or Play visibility.

## Descriptor Set ABI

| Set | Stage | Binding 0 | Binding 1 | Binding 2 | Binding 3 | Binding 4 | Binding 5 | Purpose |
|-----|-------|-----------|-----------|-----------|-----------|-----------|-----------|---------|
| 0 | Vertex, Fragment | `SceneFrameUniforms { mat4 viewProjection; mat4 inverseViewProjection; vec4 cameraPosition; vec4 lightDirectionIntensity; vec4 lightColorAmbient; uvec4 environmentFlags; }` | - | - | - | - | - | Per-frame camera, light, and environment flags |
| 1 | Fragment | `MaterialRecords` (272 B structured rows) | `MaterialTextures[4096]` | `MaterialSamplers[256]` | - | - | - | Indexed color and MASK material data |
| 2 | Fragment | `EnvironmentUniforms { vec4 params; }` | `samplerCube environmentCubemap` | `samplerCube irradianceCubemap` | `samplerCube prefilterCubemap` | `sampler2D brdfLutTexture` | - | Per-active-environment skybox and IBL data |
| 3 | Fragment (shadowed variants) | `ShadowUniforms` (512 bytes) | `sampler2D uShadowMaps[4]` | - | - | - | `uLocalShadowAtlas` | Nearest ClampToEdge, no comparison on any depth binding. Slot 6 binds read-only local face records; slot 7 the refracted sun atlas. |
| - | Vertex | push constant `ModelPushConstant { mat4 model; }` | - | - | - | - | - | Per-draw transform |

`ShadowUniforms.flags` at byte 336 holds CSM enable, local enable, capture noise domain and
TAA phase. The float4 at byte 352 stores the tangent of the half diameter, reciprocal cascade
size, size and zero. Bytes 368–495 hold the two refracted sun levels' world-to-clip matrices;
the float4 at 496 holds still-water height, mapped underwater path, RMS wave slope and the
map-present flag. Scene `DirectionalLight` schema 4 stores `angularDiameter` in radians;
schema 3 defaults to 0.53°.

## Depth and view-normal variants

The prepass and color VS share precise HLSL position evaluation and the lightmapped model push.
Vulkan sums the position terms in a fixed order across the two PSOs. Its fragment shader reads the view rotation from three float4 rows in
the 48 B fragment push at offset 64. Native D3D12 push register spaces are 4 (unshadowed) and 5
(shadowed); Vulkan uses one fragment block at offset 64. The Mask variant uses the same
`scene_material` functions and base-color texture as scene shading. Opaque does not
sample material textures or consume a material selector.

`shared/scene_view_normal.inc` packs two 12-bit octahedral coordinates in RGB; A is 255 for coverage.
The normal is Duct RH view space (−Z forward, +Y up), from the interpolated vertex normal with a
single back-face flip. The cleared zero texel has no normal. Read with HLSL `Load` (SPIR-V
`OpImageFetch`), never filtered sampling. Frame set 0, binding 8 (`t8/s8, space0`) is the
`sceneViewNormal` combined resource; binding 7 remains reserved. DXIL retains only t8 because
`Load` does not use the declared sampler. Binding 8 is consulted for coverage only for
opaque/masked fragments at depths ≥ 65534/65535 when `environmentFlags.w` bit 0 is set.

## Vertex Attributes

| Location | Format | Offset | Field |
|----------|--------|--------|-------|
| 0 | Float32x3 | 0 | `inPosition` |
| 1 | Float32x3 | 12 | `inNormal` |
| 2 | Float32x2 | 24 | `inTexCoord0` |
| 3 | Float32x4 | 32 | `inTangent` |
| 4 | Float32x2 | 48 | `inTexCoord1` |
| 5 | Float32x4 | 56 | `inColor` |

Mesh stream stride is 72 B. Lightmaps add a 16 B rectangle at binding 1 / location 6. Color and
masked depth-normal use the 4 B per-instance selector at binding 2 / location 7. The fragment input
is flat location 9 (`TEXCOORD8`); its top bit selects the sampler bank.

Both UV derivative pairs are evaluated before any discard or branch. Per slot, the matching UV set
and its transformed gradients feed `SampleGrad`; XY gradients use only the linear UV matrix. The
albedo sample supplies both RGB and alpha. MASK uses strict less-than cutoff; BLEND retains alpha and
sorted order, and Opaque does not test its alpha. Linear COLOR_0 multiplies base-color RGB and alpha.

## Packaged shaders

DXC generates mirrored `.spv` and `.dxil` from the Forward HLSL sources. The CSM array in
`shadows/shadow_sampling.hlsl` is the Vulkan source exception: pinned DXC cannot apply the combined
annotation to a resource array, so the shader directly emits the same four sampled-image descriptors
and red gather. Artifacts are in `../../compiled/scene_renderer/`.

## Validate And Regenerate

Use the repository-pinned vcpkg DXC plus `spirv-val` and `spirv-dis`. The shared vertex
clip adapter returns Vulkan logical coordinates and flips Y only for D3D12.

Preferred project validation entrypoint:

```powershell
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-msvc-vcpkg-ninja --target duct_validate_shaders
```

Manual inspection from the repository root (leaves committed bytecode untouched):

```powershell
New-Item -ItemType Directory -Force build/shader-inspection | Out-Null
dxc -T vs_6_0 -E main -HV 2021 -O3 -WX -spirv -fspv-target-env=vulkan1.3 shaders/src/scene_renderer/forward/scene.vert.hlsl -Fo build/shader-inspection/scene.vert.spv
spirv-val build/shader-inspection/scene.vert.spv
spirv-dis build/shader-inspection/scene.vert.spv -o build/shader-inspection/scene.vert.spvasm
dxc -T ps_6_0 -E main -HV 2021 -O3 -WX -spirv -fspv-target-env=vulkan1.2 shaders/src/scene_renderer/forward/scene.frag.hlsl -Fo build/shader-inspection/scene.frag.spv
spirv-val build/shader-inspection/scene.frag.spv
spirv-dis build/shader-inspection/scene.frag.spv -o build/shader-inspection/scene.frag.spvasm
dxc -T vs_6_0 -E main -HV 2021 -O3 -WX -spirv -fspv-target-env=vulkan1.3 shaders/src/scene_renderer/sky/skybox.vert.hlsl -Fo build/shader-inspection/skybox.vert.spv
spirv-val build/shader-inspection/skybox.vert.spv
spirv-dis build/shader-inspection/skybox.vert.spv -o build/shader-inspection/skybox.vert.spvasm
dxc -T ps_6_0 -E main -HV 2021 -O3 -WX -spirv -fspv-target-env=vulkan1.3 shaders/src/scene_renderer/sky/skybox.frag.hlsl -Fo build/shader-inspection/skybox.frag.spv
spirv-val build/shader-inspection/skybox.frag.spv
spirv-dis build/shader-inspection/skybox.frag.spv -o build/shader-inspection/skybox.frag.spvasm
```

## Notes

- Fragment HLSL that kills fragments uses the Vulkan 1.2 target to retain `OpKill`;
  the Vulkan device does not enable helper demotion.
- The vertex shader uses set=0 frame data and push constants for transform; normals use the inverse-transpose model basis, tangents use the model linear basis, are re-orthogonalized, and fall back to a stable tangent when degenerate, so non-uniform scale is supported.
- Directional lighting is disabled by setting `lightDirectionIntensity.w` to zero; there is no separate shader-side `hasLight` flag.
- Metallic-roughness textures follow glTF ORM convention: roughness in G, metallic in B. Material occlusion is read from R. With Frame flags W bit 1 clear, material AO multiplies the original sum of indirect diffuse and specular. With bit 1 set, opaque and masked geometry read Frame binding 7 by integer pixel, use `min(materialAO, gtao)`, and apply Jimenez and Lagarde separately to indirect diffuse and specular. Transparency, direct lighting and emissive are unchanged. AOOnly returns the applicable scalar.
- Emissive contributes self-illumination only. Alpha MASK/BLEND and double-sided materials are supported; transparency sorts submesh bounds centers. Directional CSM is optional and defaults off; bloom/glow is deferred. The [Forward contract](../../../docs/architecture/01-core/03k-render-pipeline-forward.md) owns shadow coverage, uniforms and caster rules.
- Environment lighting is enabled only when `environmentFlags.x != 0`; callers must still bind set=2 with an inert entry when no active environment exists so descriptor ABI stays complete without pretending an environment loaded.
- IBL remains enabled at grazing angles with clamped `N dot V = 0`; switching the entire environment contribution off at that boundary creates a dark seam on interpolated normals.
- The irradiance cubemap stores the hemispherical integral `E = integral(L cos(theta) domega)`. The fragment shader applies the Lambert `albedo / pi` term so direct and IBL diffuse use the same energy convention.

## Directional Lightmap

The fragment shaders sample the L0 and L1 pages at mip 0, with UVs clamped inside each page.
`../common/indirect_lighting.inc` supplies the L0 coverage test and L1 direction gain to the Forward variants; the L0 diffuse term retains the same Lambert and material factors.

## XeGTAO

After the depth/normal prepass, `gtao/gtao_prefilter.comp.hlsl` builds five R32F depth mips in one
dispatch. `gtao/gtao_main.comp.hlsl` reconstructs Duct view-space positions and integrates three
two-sided slices in an orthonormal basis perpendicular to the view direction. Slice rotation
and step jitter use separate, fixed-point interleaved gradient phases with per-pixel PCG
jitter, without a repeated noise tile. Submitted views add an R2 phase offset after frame zero.
Horizon samples outside the viewport
are skipped; four-neighbor edge packing still
clamps its depth lookups at the viewport boundary. The pass packs the result and four edges into two
full-resolution R8_UNorm images. `gtao/gtao_denoise.comp.hlsl` writes SpatialGTAO using one
cross-edge-weighted pass, depth/coverage gates, and the authored intensity.

`motion/scene_motion_camera.comp.hlsl` writes unjittered camera motion to RG16F; the
`motion/scene_motion_dynamic` graphics shaders overwrite only moved opaque/masked geometry at equal
prepass depth. `gtao/gtao_temporal.comp.hlsl` reprojects history with current UV minus motion, uses
previous-view linear Z for depth rejection, and clamps history to the current 3×3 neighborhood.
It outputs SceneGTAO and the next AO/depth history pair. First frame, cut, resize and re-enabled
AO use the spatial result directly.

The three spatial passes use `cs_6_0` and the same 64-byte push layout. Use the [compute toolchain and output convention](../../README.md#compute) for DXIL and SPIR-V. Motion graphics use
`vs_6_0` and `ps_6_0`. The Vulkan masked motion fragment targets 1.2 so its discard compiles to
`OpKill`, without requiring helper demotion at device creation.
Frame binding 7 points to SceneGTAO for enabled lit scene views and the shared white texture
otherwise. See the [Forward contract](../../../docs/architecture/01-core/03k-render-pipeline-forward.md#ambient-occlusion-inputs-and-shading)
for pass order and ownership.
