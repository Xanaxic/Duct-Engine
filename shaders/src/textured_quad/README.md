# Textured Quad Shaders

Phase 1 textured quad shaders. Vertex outputs position + UV, fragment samples a texture.

## Source Files

- `textured_quad.vert.glsl` -- Vertex shader: passes through position and UV
- `textured_quad.frag.glsl` -- Fragment shader: samples texture at interpolated UV

## Pre-compiled SPIR-V

The `.spv` files are compiled from the `.glsl` sources above. They live under `../../compiled/textured_quad/` so Phase 1 can load shaders without a compiler toolchain.

## Validate And Regenerate

Requires Vulkan SDK 1.3+ with `glslangValidator`, `spirv-val`, and `spirv-dis` on PATH.

Preferred project validation entrypoint:

```powershell
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-msvc-vcpkg-ninja --target duct_validate_shaders
```

Manual inspection from the repository root (leaves committed bytecode untouched):

```powershell
New-Item -ItemType Directory -Force build/shader-inspection | Out-Null
glslangValidator -V shaders/src/textured_quad/textured_quad.vert.glsl -o build/shader-inspection/textured_quad.vert.spv
spirv-val build/shader-inspection/textured_quad.vert.spv
glslangValidator -V shaders/src/textured_quad/textured_quad.frag.glsl -o build/shader-inspection/textured_quad.frag.spv
spirv-val build/shader-inspection/textured_quad.frag.spv
```

## Notes

- Vulkan GLSL 4.50 (`#version 450`), matching Vulkan 1.3.
- Uses descriptor set 0, binding 0 for the combined image sampler.
- Texture coordinates range from (0,0) top-left to (1,1) bottom-right.
