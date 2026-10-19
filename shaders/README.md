# Duct Engine Shaders

Shader source files, committed SPIR-V/DXIL binaries, and the checked-in ShaderPackage manifest live
together under this directory. Product rendering treats this directory as the ShaderPackage root,
not as a public contract of ad hoc shader file paths.

## Contract

- Product runtime code loads versioned ShaderPackage entries from `shader_packages.ductshader` and
  does not require a shader compiler.
- Package rows carry a trailing `artifact_sha256` field after `compiler_version`. The runtime
  verifies the artifact sha256 while loading and rejects mismatches; the package rows keep their
  existing keys and the manifest is `version|2`.
- Package entries must declare the bytecode artifact and compiler version used to produce it.
- Direct `.spv` / `.dxil` path loading is reserved for explicit tools, tests, samples, and
  migration bridges.
- Every stage source uses an explicit suffix such as `.vert.glsl`, `.frag.glsl`, `.vert.hlsl`,
  `.frag.hlsl`, or `.comp.glsl`.
- Every GLSL stage source must have a matching committed `.spv` next to it. Product HLSL stage
  sources that are consumed by `shader_packages.ductshader` must have a matching committed `.dxil`
  package artifact.
- Manifest `resource` and `push` names are the shader source identifiers (`albedoTexture`,
  `MaterialUniforms`, `ModelPushConstant`, ...). Validation cross-checks them against the GLSL
  declarations and pins the standard PBR material sampled slots 1-4. The manifest has no `set`
  column: validation derives each group's descriptor set from the declarations of its named
  bindings and rejects a group whose rows map to more than one set in the same stage source.
  Names fixed by an external consumer contract (the ImGui renderer reflection shape) and the
  skybox fragment rows that mirror the shared scene descriptor ABI are the only recorded
  exceptions.
- Committed `.spv` files must validate with `spirv-val`, match regenerated SPIR-V disassembly, and
  be covered by the package manifest when consumed by product rendering. Committed `.dxil` files
  must be generated with the manifest-declared DXC version, hash to the manifest value, match the
  DXBC container structure, and be covered by the package manifest. Deeper DXIL validation
  (disassembly, validator version, DXIL validator) is not available without a DXC toolchain and is
  tracked as a gap.
- `glslang-committed-spirv-v1` is a repository label, not a pinned glslang release: validation takes
  `glslangValidator` from `PATH` with no version pin, so the regenerated-disassembly comparison can
  drift with the installed toolchain. Pinning a shader compiler toolchain is a recorded source gap.
- `imgui/imgui.ps.dxil` declares `dxc-1.8.0.4806`; the analytic grid stages declare
  `dxc-1.9.2602.24-5191-d355aa83`, from the shared vcpkg DXC toolchain. Other committed DXIL
  artifacts retain their recorded producing compiler. The shared indirect-lighting scene fragments
  and tonemap fragment use `dxc-1.8.0.4806`. Each row records its compiler; manifest hashes and
  DXBC container structure are validated.

## Clip-space ABI

Duct logical clip space is Vulkan-style: `X` grows right, `Y` grows down, and `Z` is `[0, 1]`.
GLSL is already native to that contract with the engine's positive-height Vulkan viewport. Every
product HLSL vertex shader must cross the D3D12 boundary exactly once through
`common/duct_d3d12_clip_space.hlsli::DuctLogicalClipToD3D12NativeClip`; D3D12's positive-height
viewport maps native NDC Y in the opposite direction. Do not add backend-specific flips to ImGui
push constants, UI coordinates, camera matrices, or individual draw sites.

When the adapter changes, rebuild the five affected `*.vs.dxil` artifacts with the manifest's DXC
version and increment the package minor revision consistently for both stages and both backends.

## Validation

Preferred local entrypoint:

```powershell
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-msvc-vcpkg-ninja --target duct_validate_shaders
```

Direct script entrypoint:

```powershell
python tools\validate_shaders.py --root .
```

Both paths require Vulkan SDK or platform packages that provide `glslangValidator`, `spirv-val`,
and `spirv-dis` on `PATH`.

Linux CI jobs configure with `DUCT_REQUIRE_SHADER_VALIDATION_TOOLS=ON`, so missing validation tools
fail their configure step. Those jobs' CTest steps run `-L unit -LE tools`, which excludes
`duct_validate_shaders` (label `unit;tools`), so stale committed SPIR-V does not fail the CI test
gate today. The Windows GPU workflow configures the `debug-msvc-vcpkg-ninja-gpu-assets` preset,
which does not set that requirement. The canonical local daily preset
(`ctest --preset debug-msvc-ninja-no-benchmark`) has no `tools` exclusion and runs
`duct_validate_shaders` when the tools are installed. Whether CI should run the shader gate is
tracked as a pending gate decision.
