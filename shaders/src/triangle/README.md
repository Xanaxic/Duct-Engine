# Triangle Shaders

Minimal triangle smoke test. The vertex shader forwards position and color; the fragment shader
outputs the interpolated color.

## Source Files

- `triangle.vert.hlsl` — Vertex shader: passes through position and color
- `triangle.frag.hlsl` — Fragment shader: outputs interpolated color

## Checked-in Bytecode

Both DXC outputs live under `../../compiled/triangle/`. The smoke test loads checked-in SPIR-V;
it does not invoke a compiler.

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
dxc -T vs_6_0 -E main -HV 2021 -O3 -WX -spirv '-fspv-target-env=vulkan1.3' shaders/src/triangle/triangle.vert.hlsl -Fo build/shader-inspection/triangle.vert.spv
spirv-val build/shader-inspection/triangle.vert.spv
dxc -T ps_6_0 -E main -HV 2021 -O3 -WX -spirv '-fspv-target-env=vulkan1.3' shaders/src/triangle/triangle.frag.hlsl -Fo build/shader-inspection/triangle.frag.spv
spirv-val build/shader-inspection/triangle.frag.spv
```

## Notes

- The vertex shader writes Duct logical clip space on Vulkan and flips Y once on D3D12.
- No descriptor sets, no push constants — minimal shaders for triangle rendering.
