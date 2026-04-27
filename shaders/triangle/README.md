# Triangle Shaders

Phase 1 v0 basic triangle shaders. Vertex outputs position + color, fragment passes through.

## Source Files

- `triangle.vert.glsl` — Vertex shader: passes through position and color
- `triangle.frag.glsl` — Fragment shader: outputs interpolated color

## Pre-compiled SPIR-V

The `.spv` files are compiled from the `.glsl` sources above. They are included in the repository so Phase 1 can load shaders without a compiler toolchain.

## Regenerate

Requires Vulkan SDK 1.4+ with `glslc` on PATH.

```powershell
glslc -fshader-stage=vert triangle.vert.glsl -o triangle.vert.spv
glslc -fshader-stage=frag triangle.frag.glsl -o triangle.frag.spv
```

These commands must be run from this directory (`shaders/triangle/`).

## Notes

- Vulkan clip space: Y is inverted compared to OpenGL. The vertex shader uses default Vulkan conventions (no flip).
- These shaders use Vulkan GLSL 4.50 (`#version 450`), matching Vulkan 1.3.
- No descriptor sets, no push constants — minimal shaders for triangle rendering.
