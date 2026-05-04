# Scene Renderer Shaders

Phase 2 v0 scene renderer shaders.

## Source Files

- `scene.vert.glsl` -- Vertex shader: applies modelViewProjection matrix via push constants to vertex position
- `scene.frag.glsl` -- Fragment shader: outputs a hardcoded blue-ish color (no material support in v0)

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
- Vertex shader expects position at location 0 and takes the `modelViewProjection` matrix via push constants (`PushConstants` block).
- Fragment shader outputs a single color with no descriptor sets -- minimal for v0 scene rendering.
