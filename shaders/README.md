# Duct Engine Shaders

Shader source files and committed SPIR-V binaries live together under this directory.

## Contract

- Runtime code loads committed `.spv` files and does not require a shader compiler.
- Every stage source uses an explicit suffix such as `.vert.glsl`, `.frag.glsl`, or `.comp.glsl`.
- Every stage source must have a matching committed `.spv` next to it.
- Committed `.spv` files must validate with `spirv-val` and match regenerated SPIR-V disassembly.

## Validation

Preferred local entrypoint:

```powershell
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-vcpkg-nmake --target duct_validate_shaders
```

Direct script entrypoint:

```powershell
python tools\validate_shaders.py --root .
```

Both paths require Vulkan SDK or platform packages that provide `glslangValidator`, `spirv-val`,
and `spirv-dis` on `PATH`.

CI configures with `DUCT_REQUIRE_SHADER_VALIDATION_TOOLS=ON`, so missing tools or stale committed
SPIR-V fails the non-GPU test gate.
