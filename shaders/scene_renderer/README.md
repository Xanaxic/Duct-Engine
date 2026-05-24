# Scene Renderer Shaders

Phase 2 scene renderer shaders with opaque direct-light PBR v1 support.

## Source Files

- `scene.vert.glsl` -- Vertex shader: reads `SceneFrameUniforms` (set=0), reads push constant `model` matrix, computes world position, transforms normals/tangents for normal mapping, and forwards PBR inputs to the fragment shader.
- `scene.frag.glsl` -- Fragment shader: reads the full material UBO and albedo/normal/metallic-roughness/emissive samplers, then evaluates Cook-Torrance GGX direct lighting for one directional light plus ambient and emissive contribution.

## Descriptor Set ABI

| Set | Stage | Binding 0 | Binding 1 | Binding 2 | Binding 3 | Binding 4 | Purpose |
|-----|-------|-----------|-----------|-----------|-----------|-----------|---------|
| 0 | Vertex, Fragment | `SceneFrameUniforms { mat4 viewProjection; vec4 cameraPosition; vec4 lightDirectionIntensity; vec4 lightColorAmbient; }` | - | - | - | - | Per-frame camera and directional light data |
| 1 | Fragment | `MaterialUniforms { vec4 baseColorFactor; vec4 emissiveAndNormalScale; vec4 metallicRoughnessPadding; }` | `sampler2D albedoTexture` | `sampler2D normalTexture` | `sampler2D metallicRoughnessTexture` | `sampler2D emissiveTexture` | Per-material PBR data |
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
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-vcpkg-nmake --target duct_validate_shaders
```

Manual regeneration from this directory:

```powershell
Get-Command glslangValidator
Get-Command spirv-val
Get-Command spirv-dis
glslangValidator -V scene.vert.glsl -o scene.vert.spv
glslangValidator -V scene.frag.glsl -o scene.frag.spv
spirv-val scene.vert.spv
spirv-val scene.frag.spv
spirv-dis scene.vert.spv -o scene.vert.spvasm
spirv-dis scene.frag.spv -o scene.frag.spvasm
```

These commands must be run from this directory (`shaders/scene_renderer/`). The `.spvasm` files are temporary inspection artifacts and are not committed.

## Notes

- Vulkan GLSL 4.50 (`#version 450`), matching Vulkan 1.3.
- The vertex shader uses set=0 frame data and push constants for transform; normals use the inverse-transpose model basis, tangents use the model linear basis, are re-orthogonalized, and fall back to a stable tangent when degenerate, so non-uniform scale is supported for the B24 path.
- Directional lighting is disabled by setting `lightDirectionIntensity.w` to zero; there is no separate shader-side `hasLight` flag in B24.
- Metallic-roughness textures follow glTF ORM convention: roughness in G, metallic in B. Occlusion in R is reserved for a later batch.
- Emissive contributes self-illumination only. Bloom/glow, HDR render targets, tonemapping, IBL, shadows, point/spot lights, alpha blending, alpha cutoff, and double-sided materials are deferred.
