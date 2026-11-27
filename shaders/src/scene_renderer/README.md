# Scene Renderer Shaders

Forward scene shaders with alpha-aware PBR, vertex attributes, skybox and IBL support.

## Source Files

- `forward/scene.vert.glsl` -- Vertex shader: reads `SceneFrameUniforms` (set=0), reads push constant `model` matrix, computes world position, transforms normals/tangents for normal mapping, and forwards PBR inputs to the fragment shader.
- `forward/scene.frag.glsl` -- Fragment shader: reads the full material UBO, material samplers, and environment set=2 data; evaluates Cook-Torrance GGX direct lighting plus active-environment irradiance/prefilter/BRDF LUT contribution.
- `local_lighting/rect_light.inc` -- One-sided rectangular emitter using Heitz et al. (2016) LTC. It clips
  the solid angle to the surface horizon, then clips the transformed polygon to the LTC horizon.
  The two 64×64 tables share Environment binding 4 with the split-sum BRDF LUT, sampled at LOD 0.
- `forward/variants/scene_shadowed.frag.glsl` / `forward/variants/scene_shadowed.frag.hlsl` -- Shadow-enabled scene variants.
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
- `shadows/shadow_depth.vert.glsl` / `shadows/shadow_depth.vert.hlsl`, `shadows/shadow_depth_mask.frag.glsl` / `shadows/shadow_depth_mask.frag.hlsl` -- Depth-only opaque and alpha-mask caster shaders.
- `shared/material_uniforms.glsli` / `shared/material_uniforms.hlsli` -- Shared 224-byte material declaration for scene shading and MASK depth; pass-specific texture declarations remain at each entry.
- `sky/skybox.vert.glsl` -- Fullscreen triangle vertex shader: reconstructs world-space view directions from `inverseViewProjection`.
- `sky/skybox.frag.glsl` -- Fragment shader: samples the active environment cubemap from set=2 binding 1.

The runtime preview's default environment is `resources/engine/kiara_1_dawn.ductenv`, generated from
Poly Haven's CC0 Kiara 1 Dawn HDRI. Resource provenance and regeneration commands live in
[Engine resource README](../../../resources/engine/README.md).

## Descriptor Set ABI

| Set | Stage | Binding 0 | Binding 1 | Binding 2 | Binding 3 | Binding 4 | Binding 5 | Purpose |
|-----|-------|-----------|-----------|-----------|-----------|-----------|-----------|---------|
| 0 | Vertex, Fragment | `SceneFrameUniforms { mat4 viewProjection; mat4 inverseViewProjection; vec4 cameraPosition; vec4 lightDirectionIntensity; vec4 lightColorAmbient; uvec4 environmentFlags; }` | - | - | - | - | - | Per-frame camera, light, and environment flags |
| 1 | Fragment | `MaterialUniforms { vec4 baseColorFactor; vec4 emissiveAndNormalScale; vec4 metallicRoughnessPadding; vec4 alphaParams; vec4 textureUvRows[10]; }` | `sampler2D albedoTexture` | `sampler2D normalTexture` | `sampler2D metallicRoughnessTexture` | `sampler2D emissiveTexture` | `sampler2D occlusionTexture` | Per-material PBR data |
| 2 | Fragment | `EnvironmentUniforms { vec4 params; }` | `samplerCube environmentCubemap` | `samplerCube irradianceCubemap` | `samplerCube prefilterCubemap` | `sampler2D brdfLutTexture` | - | Per-active-environment skybox and IBL data |
| 3 | Fragment (shadowed variants) | `ShadowUniforms` (368 bytes) | `sampler2D uShadowMaps[4]` | - | - | - | `uLocalShadowAtlas` | Nearest ClampToEdge, no comparison on either depth binding. Slot 6 binds read-only local face records. |
| - | Vertex | push constant `ModelPushConstant { mat4 model; }` | - | - | - | - | - | Per-draw transform |

`ShadowUniforms.flags` at byte 336 holds CSM enable, local enable, capture noise domain and
TAA phase. The float4 at byte 352 stores the tangent of the half diameter, reciprocal cascade
size, size and zero. Scene `DirectionalLight` schema 4 stores `angularDiameter` in radians;
schema 3 defaults to 0.53°.

## Depth and view-normal variants

The prepass uses the exact same invariant GLSL / precise HLSL Forward VS as scene color, including
the lightmapped model push. Its fragment shader reads the view rotation from three float4 rows in
the 48 B fragment push at offset 64. Native D3D12 push register spaces are 4 (unshadowed) and 5
(shadowed); Vulkan uses one fragment block at offset 64. The Mask variant uses the same
`scene_material_coverage` functions and base-color texture as scene shading. Opaque does not
sample material textures.

`shared/scene_view_normal.inc` packs two 12-bit octahedral coordinates in RGB; A is 255 for coverage.
The normal is Duct RH view space (−Z forward, +Y up), from the interpolated vertex normal with a
single back-face flip. The cleared zero texel has no normal. Read with HLSL `Load` / GLSL
`texelFetch`, never filtered sampling. Frame set 0, binding 8 (`t8/s8, space0`) is the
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

Stride: 72 bytes, matching `StaticMeshVertex`.

Each material slot selects UV0 or UV1, then applies its UV transform. The first UV row.w is the UV1 selector.
Linear COLOR_0 multiplies base-color RGB and alpha. Material UBO is 224 bytes with alpha/AO parameters and ten UV rows.

## Pre-compiled SPIR-V

The `.spv` files are compiled from the `.glsl` sources above. They live under `../../compiled/scene_renderer/` so the engine can load shaders without a compiler toolchain.

## Validate And Regenerate

Requires Vulkan SDK 1.3+ with `glslangValidator`, `spirv-val`, and `spirv-dis` on PATH.

Preferred project validation entrypoint:

```powershell
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-msvc-vcpkg-ninja --target duct_validate_shaders
```

Manual inspection from the repository root (leaves committed bytecode untouched):

```powershell
New-Item -ItemType Directory -Force build/shader-inspection | Out-Null
glslangValidator -V shaders/src/scene_renderer/forward/scene.vert.glsl -o build/shader-inspection/scene.vert.spv
spirv-val build/shader-inspection/scene.vert.spv
spirv-dis build/shader-inspection/scene.vert.spv -o build/shader-inspection/scene.vert.spvasm
glslangValidator -V shaders/src/scene_renderer/forward/scene.frag.glsl -o build/shader-inspection/scene.frag.spv
spirv-val build/shader-inspection/scene.frag.spv
spirv-dis build/shader-inspection/scene.frag.spv -o build/shader-inspection/scene.frag.spvasm
glslangValidator -V shaders/src/scene_renderer/sky/skybox.vert.glsl -o build/shader-inspection/skybox.vert.spv
spirv-val build/shader-inspection/skybox.vert.spv
spirv-dis build/shader-inspection/skybox.vert.spv -o build/shader-inspection/skybox.vert.spvasm
glslangValidator -V shaders/src/scene_renderer/sky/skybox.frag.glsl -o build/shader-inspection/skybox.frag.spv
spirv-val build/shader-inspection/skybox.frag.spv
spirv-dis build/shader-inspection/skybox.frag.spv -o build/shader-inspection/skybox.frag.spvasm
```

## Notes

- Vulkan GLSL 4.50 (`#version 450`), matching Vulkan 1.3.
- The vertex shader uses set=0 frame data and push constants for transform; normals use the inverse-transpose model basis, tangents use the model linear basis, are re-orthogonalized, and fall back to a stable tangent when degenerate, so non-uniform scale is supported for the B24 path.
- Directional lighting is disabled by setting `lightDirectionIntensity.w` to zero; there is no separate shader-side `hasLight` flag in B24.
- Metallic-roughness textures follow glTF ORM convention: roughness in G, metallic in B. Material occlusion is read from R. With Frame flags W bit 1 clear, material AO multiplies the original sum of indirect diffuse and specular. With bit 1 set, opaque and masked geometry read Frame binding 7 by integer pixel, use `min(materialAO, gtao)`, and apply Jimenez and Lagarde separately to indirect diffuse and specular. Transparency, direct lighting and emissive are unchanged. AOOnly returns the applicable scalar.
- Emissive contributes self-illumination only. Alpha MASK/BLEND and double-sided materials are supported; transparency sorts submesh bounds centers. Directional CSM is optional and defaults off; bloom/glow is deferred. The [Forward contract](../../../docs/architecture/01-core/03k-render-pipeline-forward.md) owns shadow coverage, uniforms and caster rules.
- Environment lighting is enabled only when `environmentFlags.x != 0`; callers must still bind set=2 with an inert entry when no active environment exists so descriptor ABI stays complete without pretending an environment loaded.
- IBL remains enabled at grazing angles with clamped `N dot V = 0`; switching the entire environment contribution off at that boundary creates a dark seam on interpolated normals.
- The irradiance cubemap stores the hemispherical integral `E = integral(L cos(theta) domega)`. The fragment shader applies the Lambert `albedo / pi` term so direct and IBL diffuse use the same energy convention.

## Directional Lightmap

The fragment shaders sample the L0 and L1 pages at mip 0, with UVs clamped inside each page.
`../common/indirect_lighting.inc` supplies the L0 coverage test and L1 direction gain for both
HLSL and GLSL; the L0 diffuse term retains the same Lambert and material factors.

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
