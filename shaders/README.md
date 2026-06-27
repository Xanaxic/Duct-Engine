# Duct Engine Shaders

Shader source files, committed SPIR-V binaries, and the checked-in ShaderPackage manifest live
together under this directory. Product rendering treats this directory as the ShaderPackage root,
not as a public contract of ad hoc shader file paths.

## Contract

- Product runtime code loads versioned ShaderPackage entries from `shader_packages.ductshader` and
  does not require a shader compiler.
- Package entries must declare the bytecode artifact and compiler version used to produce it.
- Direct `.spv` path loading is reserved for explicit tools, tests, samples, and migration bridges.
- Every stage source uses an explicit suffix such as `.vert.glsl`, `.frag.glsl`, or `.comp.glsl`.
- Every stage source must have a matching committed `.spv` next to it.
- Committed `.spv` files must validate with `spirv-val`, match regenerated SPIR-V disassembly, and
  be covered by the package manifest when consumed by product rendering.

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
