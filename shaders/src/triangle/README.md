# Triangle Shaders

Phase 1 v0 basic triangle shaders. Vertex outputs position + color, fragment passes through.

## Source Files

- `triangle.vert.glsl` — Vertex shader: passes through position and color
- `triangle.frag.glsl` — Fragment shader: outputs interpolated color

## Pre-compiled SPIR-V

The `.spv` files are compiled from the `.glsl` sources above. They live under `../../compiled/triangle/` so Phase 1 can load shaders without a compiler toolchain.

## Validate And Regenerate

Requires Vulkan SDK 1.3+ with `glslangValidator`, `spirv-val`, and `spirv-dis` on PATH.

Preferred project validation entrypoint:

```powershell
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-msvc-vcpkg-ninja --target duct_validate_shaders
```

Manual inspection from the repository root (leaves committed bytecode untouched):

```powershell
New-Item -ItemType Directory -Force build/shader-inspection | Out-Null
glslangValidator -V shaders/src/triangle/triangle.vert.glsl -o build/shader-inspection/triangle.vert.spv
spirv-val build/shader-inspection/triangle.vert.spv
glslangValidator -V shaders/src/triangle/triangle.frag.glsl -o build/shader-inspection/triangle.frag.spv
spirv-val build/shader-inspection/triangle.frag.spv
```

## Notes

- Vulkan clip space: Y is inverted compared to OpenGL. The vertex shader uses default Vulkan conventions (no flip).
- These shaders use Vulkan GLSL 4.50 (`#version 450`), matching Vulkan 1.3.
- No descriptor sets, no push constants — minimal shaders for triangle rendering.
