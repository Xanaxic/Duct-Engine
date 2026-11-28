# Duct Engine Shaders

This directory is the runtime package root. `shader_packages.ductshader` names artifacts relative
to it. Keep source and shared includes under `src/`, and committed SPIR-V/DXIL under the matching
domain paths in `compiled/`. The runtime needs the root manifest and referenced compiled
subtree; it does not load `src/`. The validator writes regenerated candidates to its build directory.

## Contract

- Product runtime code loads versioned ShaderPackage entries from `shader_packages.ductshader` and
  does not require a shader compiler.
- Package rows carry a trailing `artifact_sha256` field after `compiler_version`. The runtime
  verifies the artifact sha256 while loading and rejects mismatches; the package rows keep their
  existing keys. This repository uses `version|3`; the runtime also reads v2 packages.
- Package entries must declare the bytecode artifact and compiler version used to produce it.
- Direct `.spv` / `.dxil` path loading is reserved for explicit tools, tests, samples, and
  migration bridges.
- Every stage source uses an explicit suffix such as `.vert.glsl`, `.frag.glsl`, `.vert.hlsl`,
  `.frag.hlsl`, or `.comp.hlsl`.
- Every GLSL stage source must have a matching committed `.spv` at the mirrored path under `compiled/`. Product HLSL stage
  sources that are consumed by `shader_packages.ductshader` must have a matching committed `.dxil`
  package artifact. A single-source HLSL stage also supplies mirrored `.spv`; both are built by pinned DXC.
- Manifest `resource` and `push` names are shader identifiers (`MaterialRecords`,
  `ModelPushConstant`, ...). Validation cross-checks the language declarations and pins the indexed
  `SceneResources` ABI for every Forward color variant, including actual non-uniform accesses. The manifest has no `set`
  column: validation derives each group's descriptor set from the declarations of its named
  bindings and rejects a group whose rows map to more than one set in the same stage source.
  Names fixed by an external consumer contract (the ImGui renderer reflection shape) and the
  skybox fragment rows that mirror the shared scene descriptor ABI are the only recorded
  exceptions.
- Committed `.spv` files must validate with `spirv-val`, match regenerated SPIR-V disassembly, and
  be covered by the package manifest when consumed by product rendering. Committed `.dxil` files
  must be generated with the manifest-declared DXC version, hash to the manifest value, match the
  DXBC container structure, and be covered by the package manifest. Compute and designated graphics entries require regenerated DXIL disassembly to match.
  Other graphics DXIL packages retain container and digest checks.
- `glslang-committed-spirv-v1` is a repository label, not a pinned glslang release: validation takes
  `glslangValidator` from `PATH` with no version pin, so the regenerated-disassembly comparison can
  drift with the installed toolchain. Pinning a shader compiler toolchain is a recorded source gap.
- `compiled/imgui/imgui.ps.dxil` declares `dxc-1.8.0.4806`; the analytic grid and box outline stages declare
  `dxc-1.9.2602.24-5191-d355aa83`, from the shared vcpkg DXC toolchain. Other committed DXIL
  artifacts retain their recorded producing compiler. The shared indirect-lighting scene fragments
  use the shared vcpkg DXC toolchain; the tonemap fragment retains `dxc-1.8.0.4806`. Each row records
  its compiler; manifest hashes and
  DXBC container structure are validated.

## Clip-space ABI

Duct logical clip space is Vulkan-style: `X` grows right, `Y` grows down, and `Z` is `[0, 1]`.
GLSL and HLSL compiled for Vulkan write logical clip coordinates directly. HLSL compiled for
D3D12 crosses the boundary exactly once through
`src/common/duct_d3d12_clip_space.hlsli::DuctLogicalClipToD3D12NativeClip`: the positive-height
D3D12 viewport maps native NDC Y in the opposite direction. In single-source vertex shaders
select this conversion only in the non-`__spirv__` branch. Do not add backend-specific flips to
ImGui push constants, UI coordinates, camera matrices, or individual draw sites.
If the clip adapter changes, rebuild the affected artifacts and update package minor revisions
consistently across their stages and backends.

The shadow-depth packages build mirrored `.vert.spv` / `.vert.dxil` and `.frag.spv` /
`.frag.dxil` artifacts from the same HLSL sources. The validator uses `vs_6_0` / `ps_6_0` and
targets Vulkan 1.2 for HLSL fragment sources containing `discard` or `clip`. These fragments use
`OpKill`; the renderer does not enable `shaderDemoteToHelperInvocation`.
On D3D12 the fragment signature retains `SV_Position` even when unused: removing it changes the
register packing of the interpolants and breaks vertex/fragment pipeline linkage.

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
and `spirv-dis` on `PATH`, plus the baseline vcpkg `directx-dxc` tool.

Linux CI jobs configure with `DUCT_REQUIRE_SHADER_VALIDATION_TOOLS=ON`, so missing validation tools
fail their configure step. Those jobs' CTest steps run `-L unit -LE tools`, which excludes
`duct_validate_shaders` (label `unit;tools`), so stale committed SPIR-V does not fail the CI test
gate today. The Windows GPU workflow configures the `debug-msvc-vcpkg-ninja-gpu-assets` preset,
which does not set that requirement. The canonical local daily preset
(`ctest --preset debug-msvc-ninja-no-benchmark`) has no `tools` exclusion and runs
`duct_validate_shaders` when the tools are installed. Whether CI should run the shader gate is
tracked as a pending gate decision.

## Compute

Compute packages have a `.comp.hlsl` source and mirrored `.comp.spv` / `.comp.dxil` artifacts.
When the backend entrypoints differ, a matching `.comp.glsl` owns SPIR-V and the HLSL source
owns DXIL. The local-light cluster compute shader uses this route and shares its mask algorithm
between the two entrypoints.
Both rows use stage `compute` in the package manifest. A `storage_buffer` resource row
represents a read/write structured buffer; no storage-image or new texture-format contract is added.
For fragment reads, declare `read_only_storage_buffer|fragment` in the resource row, using a GLSL
`readonly buffer` or an HLSL `StructuredBuffer<T>` at a `t` register. This is one descriptor table
on D3D12, without a sampler, and a storage descriptor with fragment read visibility on Vulkan.

DXC comes from the manifest's fixed vcpkg baseline: `directx-dxc` 2026-05-27,
[Microsoft release v1.9.2602.24](https://github.com/microsoft/DirectXShaderCompiler/releases/tag/v1.9.2602.24),
commit `d355aa836`. The port supports Windows and Linux x64; Linux installs the official
`linux_dxc_2026_05_26.x86_64.tar.gz` payload. CMake obtains `DIRECTX_DXC_TOOL` from the port config:
`<installed>/<triplet>/tools/directx-dxc/dxc[.exe]`. The engine does not link a Linux compiler or
compile shaders at runtime. Missing DXC fails the validation target (and configure when validation
tools are required).

Both DXC outputs use `-T cs_6_0 -E main -HV 2021 -O3 -WX`; DXC SPIR-V additionally uses
`-spirv -fspv-target-env=vulkan1.3`. For example, with the port's DXC executable:

```powershell
New-Item -ItemType Directory -Force build/shader-inspection | Out-Null
dxc -T cs_6_0 -E main -HV 2021 -O3 -WX shaders/src/tests/storage_buffer.comp.hlsl -Fo build/shader-inspection/storage_buffer.comp.dxil
dxc -T cs_6_0 -E main -HV 2021 -O3 -WX -spirv -fspv-target-env=vulkan1.3 shaders/src/tests/storage_buffer.comp.hlsl -Fo build/shader-inspection/storage_buffer.comp.spv
```

Run the examples from the repository root. A GLSL compute inspection similarly writes its
`-o build/shader-inspection/<name>.comp.spv` explicitly.

Use `register(uN, spaceS)` for structured storage, explicit `vk::binding(N,S)` for Vulkan, and
`vk::combinedImageSampler` on a texture/sampler pair sharing one RHI combined binding. Guard
Vulkan attributes with `__spirv__`. A push constant uses `vk::push_constant` for Vulkan and the
existing next-register-space constant-buffer convention for D3D12.

`validate_shaders.py --dxc <port-tool>` and `duct_validate_shaders` recompile both compute artifacts,
run spirv-val and compare SPIR-V disassembly, validate the committed artifact hashes/container,
and compare DXIL instructions/reflection disassembly. The official Windows/Linux compilers embed
different `llvm.ident` strings (`dxcoob` versus `dxc(private)`); only that identified metadata record
and its dependent shader-hash comment are normalized. Instructions, entry points, resource bindings
and every other metadata record remain in the comparison. The DXC commit is checked explicitly.
The package's committed SHA-256 remains exact, independent of this host normalization.
