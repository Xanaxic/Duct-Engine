# Textured Quad Shaders

Phase 1 textured quad shaders. Vertex outputs position + UV, fragment samples a texture.

## Source Files

- `textured_quad.vert.glsl` -- Vertex shader: passes through position and UV
- `textured_quad.frag.glsl` -- Fragment shader: samples texture at interpolated UV

## Pre-compiled SPIR-V

The `.spv` files are compiled from the `.glsl` sources above. They are included in the repository so Phase 1 can load shaders without a compiler toolchain.

## Regenerate

Requires Vulkan SDK 1.4+ with `glslangValidator` on PATH.

```powershell
glslangValidator -V textured_quad.vert.glsl -o textured_quad.vert.spv
glslangValidator -V textured_quad.frag.glsl -o textured_quad.frag.spv
```

These commands must be run from this directory (`shaders/textured_quad/`).

## Notes

- Vulkan GLSL 4.50 (`#version 450`), matching Vulkan 1.3.
- Uses descriptor set 0, binding 0 for the combined image sampler.
- Texture coordinates range from (0,0) top-left to (1,1) bottom-right.
