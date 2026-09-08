# Scene Renderer Shaders

Phase 2 scene renderer shaders with opaque direct-light PBR v1 and skybox/IBL v0 support.

## Source Files

- `scene.vert.glsl` -- Vertex shader: reads `SceneFrameUniforms` (set=0), reads push constant `model` matrix, computes world position, transforms normals/tangents for normal mapping, and forwards PBR inputs to the fragment shader.
- `scene.frag.glsl` -- Fragment shader: reads the full material UBO, material samplers, and environment set=2 data; evaluates Cook-Torrance GGX direct lighting plus active-environment irradiance/prefilter/BRDF LUT contribution.
- `skybox.vert.glsl` -- Fullscreen triangle vertex shader: reconstructs world-space view directions from `inverseViewProjection`.
- `skybox.frag.glsl` -- Fragment shader: samples the active environment cubemap from set=2 binding 1.

The runtime preview's default environment is `resources/engine/kiara_1_dawn.ductenv`, generated from
Poly Haven's CC0 Kiara 1 Dawn HDRI. Resource provenance and regeneration commands live in
`resources/engine/README.md`.

## Descriptor Set ABI

| Set | Stage | Binding 0 | Binding 1 | Binding 2 | Binding 3 | Binding 4 | Purpose |
|-----|-------|-----------|-----------|-----------|-----------|-----------|---------|
| 0 | Vertex, Fragment | `SceneFrameUniforms { mat4 viewProjection; mat4 inverseViewProjection; vec4 cameraPosition; vec4 lightDirectionIntensity; vec4 lightColorAmbient; uvec4 environmentFlags; }` | - | - | - | - | Per-frame camera, light, and environment flags |
| 1 | Fragment | `MaterialUniforms { vec4 baseColorFactor; vec4 emissiveAndNormalScale; vec4 metallicRoughnessPadding; }` | `sampler2D albedoTexture` | `sampler2D normalTexture` | `sampler2D metallicRoughnessTexture` | `sampler2D emissiveTexture` | Per-material PBR data |
| 2 | Fragment | `EnvironmentUniforms { vec4 params; }` | `samplerCube environmentCubemap` | `samplerCube irradianceCubemap` | `samplerCube prefilterCubemap` | `sampler2D brdfLutTexture` | Per-active-environment skybox and IBL data |
| - | Vertex | push constant `ModelPushConstant { mat4 model; }` | - | - | - | - | Per-draw transform |

## Vertex Attributes

| Location | Format | Offset | Field |
|----------|--------|--------|-------|
| 0 | Float32x3 | 0 | `inPosition` |
| 1 | Float32x3 | 12 | `inNormal` |
| 2 | Float32x2 | 24 | `inTexCoord0` |
| 3 | Float32x4 | 32 | `inTangent` |

Stride: 48 bytes, matching `StaticMeshVertex`.

## Pre-compiled SPIR-V

The `.spv` files are compiled from the `.glsl` sources above. They are included in the repository so the engine can load shaders without a compiler toolchain.

## Validate And Regenerate

Requires Vulkan SDK 1.3+ with `glslangValidator`, `spirv-val`, and `spirv-dis` on PATH.

Preferred project validation entrypoint:

```powershell
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-msvc-vcpkg-ninja --target duct_validate_shaders
```

Manual regeneration from this directory:

```powershell
Get-Command glslangValidator
Get-Command spirv-val
Get-Command spirv-dis
glslangValidator -V scene.vert.glsl -o scene.vert.spv
glslangValidator -V scene.frag.glsl -o scene.frag.spv
glslangValidator -V skybox.vert.glsl -o skybox.vert.spv
glslangValidator -V skybox.frag.glsl -o skybox.frag.spv
spirv-val scene.vert.spv
spirv-val scene.frag.spv
spirv-val skybox.vert.spv
spirv-val skybox.frag.spv
spirv-dis scene.vert.spv -o scene.vert.spvasm
spirv-dis scene.frag.spv -o scene.frag.spvasm
spirv-dis skybox.vert.spv -o skybox.vert.spvasm
spirv-dis skybox.frag.spv -o skybox.frag.spvasm
```

These commands must be run from this directory (`shaders/scene_renderer/`). The `.spvasm` files are temporary inspection artifacts and are not committed.

## Notes

- Vulkan GLSL 4.50 (`#version 450`), matching Vulkan 1.3.
- The vertex shader uses set=0 frame data and push constants for transform; normals use the inverse-transpose model basis, tangents use the model linear basis, are re-orthogonalized, and fall back to a stable tangent when degenerate, so non-uniform scale is supported for the B24 path.
- Directional lighting is disabled by setting `lightDirectionIntensity.w` to zero; there is no separate shader-side `hasLight` flag in B24.
- Metallic-roughness textures follow glTF ORM convention: roughness in G, metallic in B. Occlusion in R is reserved for a later batch.
- Emissive contributes self-illumination only. Bloom/glow, shadows, point/spot lights, alpha blending, alpha cutoff, and double-sided materials are deferred.
- Environment lighting is enabled only when `environmentFlags.x != 0`; callers must still bind set=2 with an inert entry when no active environment exists so descriptor ABI stays complete without pretending an environment loaded.
- The irradiance cubemap stores the hemispherical integral `E = integral(L cos(theta) domega)`. The fragment shader applies the Lambert `albedo / pi` term so direct and IBL diffuse use the same energy convention.
