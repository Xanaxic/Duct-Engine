# Scene Renderer Shaders

Phase 2 v0 scene renderer shaders with textured material support.

## Source Files

- `scene.vert.glsl` -- Vertex shader: reads frame UBO (set=0) for `viewProjection`, reads push constant `model` matrix, outputs `vUV` to fragment shader
- `scene.frag.glsl` -- Fragment shader: reads material UBO `baseColorFactor` (set=1, binding=0) and `albedoTexture` sampler (set=1, binding=1), outputs `texColor * baseColorFactor`

## Descriptor Set ABI

| Set | Stage | Binding 0 | Binding 1 | Purpose |
|-----|-------|-----------|-----------|---------|
| 0 | Vertex, Fragment | `FrameUniforms { mat4 viewProjection; }` | — | Per-frame camera data |
| 1 | Fragment | `MaterialUniforms { vec4 baseColorFactor; }` | `sampler2D albedoTexture` | Per-material data |
| — | Vertex | push constant `ModelPushConstant { mat4 model; }` | — | Per-draw transform |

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

## Regenerate

Requires Vulkan SDK 1.3+ with `glslangValidator` on PATH.

```powershell
glslangValidator -V scene.vert.glsl -o scene.vert.spv
glslangValidator -V scene.frag.glsl -o scene.frag.spv
```

These commands must be run from this directory (`shaders/scene_renderer/`).

## Notes

- Vulkan GLSL 4.50 (`#version 450`), matching Vulkan 1.3.
- The vertex shader uses set=0 (frame UBO) and push constants (model matrix) for transform; viewProjection comes from the frame UBO.
- The fragment shader uses set=1 (material UBO + combined image sampler) for per-material baseColor and albedo texture.
- Opaque-only path in v0; no alpha blending, alpha cutoff, or double-sided culling.
