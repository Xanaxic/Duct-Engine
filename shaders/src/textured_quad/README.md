# Textured Quad Shaders

Minimal textured-quad smoke test. The vertex shader forwards position and UV; the fragment
shader samples the texture at the interpolated UV.

## Source Files

- `textured_quad.vert.hlsl` -- Vertex shader: passes through position and UV
- `textured_quad.frag.hlsl` -- Fragment shader: samples texture at interpolated UV

## Checked-in Bytecode

Both DXC outputs live under `../../compiled/textured_quad/`. The smoke test loads checked-in
SPIR-V; it does not invoke a compiler.

## Validate And Regenerate

Use the repository-pinned vcpkg DXC plus `spirv-val` and `spirv-dis`. Both artifacts
are validated; the native Vulkan smoke reads the SPIR-V directly.

Preferred project validation entrypoint:

```powershell
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-msvc-vcpkg-ninja --target duct_validate_shaders
```

Manual inspection from the repository root (leaves committed bytecode untouched):

```powershell
New-Item -ItemType Directory -Force build/shader-inspection | Out-Null
dxc -T vs_6_0 -E main -HV 2021 -O3 -WX -spirv '-fspv-target-env=vulkan1.3' shaders/src/textured_quad/textured_quad.vert.hlsl -Fo build/shader-inspection/textured_quad.vert.spv
spirv-val build/shader-inspection/textured_quad.vert.spv
dxc -T ps_6_0 -E main -HV 2021 -O3 -WX -spirv '-fspv-target-env=vulkan1.3' shaders/src/textured_quad/textured_quad.frag.hlsl -Fo build/shader-inspection/textured_quad.frag.spv
spirv-val build/shader-inspection/textured_quad.frag.spv
```

## Notes

- The vertex shader writes Duct logical clip space on Vulkan and flips Y once on D3D12.
- Uses descriptor set 0, binding 0 for the combined image sampler.
- Texture coordinates range from (0,0) top-left to (1,1) bottom-right.
