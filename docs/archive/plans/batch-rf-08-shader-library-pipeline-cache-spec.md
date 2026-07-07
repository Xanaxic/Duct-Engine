# Batch RF-08 — Shader Library and Pipeline Cache Spec

> Status: active executable spec
> Depends on: RF-07
> Scope: shader package, reflection, variant key, pipeline layout, and PSO cache contract
> Language: Chinese

## 1. 目标

建立长期 shader system：shader library、versioned shader package、reflection schema、variant key、pipeline layout compatibility、backend bytecode artifacts、PSO cache key 和 validation。RF-08 结束后，pipeline 不再通过 shader path string + manual bind group layout 作为长期 contract。

## 2. 非目标

- 不完成全量 material graph UI。
- 不完成 cook/pack project pipeline；RF-12 负责把 shader cook 纳入项目资产闭环。
- 不完成 D3D12 draw parity；RF-11 使用 RF-08 的 DXIL/reflection contract。
- 不实现 hot reload runtime transaction，除非作为 explicit tool/dev hook。

## 3. 当前 repo 事实

- `tools/validate_shaders.py` exists.
- Current `shaders/**` are checked-in assets used by tests/runtime paths.
- `engine/rendering/rhi/rhi_shader.h` has public shader bytecode format contract.
- Vulkan backend accepts SPIR-V; D3D12 backend has DXIL blob/reflection seam but no public draw path parity.
- Current pipeline creation/manual layout is not final shader system.

## 4. Real entry path

```text
shader source
  -> shader compiler/cook tool
  -> versioned ShaderPackage
  -> ShaderLibrary load/validate
  -> reflection-owned bind/pipeline layout
  -> PipelineCache lookup/create
  -> backend-specific PSO
```

Hard invariants:

- Shader variant identity is versioned and deterministic.
- Reflection validates material/mesh/resource binding compatibility.
- Backend bytecode artifacts are explicit: SPIR-V for Vulkan, DXIL for D3D12.
- Missing variant/reflection mismatch fails visibly; no default shader fallback.

## 5. File targets

- `engine/rendering/shader_system/**`
- `shaders/**`
- `shaders/CMakeLists.txt`
- `tools/validate_shaders.py`
- `tools/shader*`
- `engine/application/CMakeLists.txt` for `DUCT_SHADER_DIR` ownership migration
- `engine/rendering/rhi/**`
- `engine/rendering/vulkan/**`
- `engine/rendering/d3d12/**`
- `engine/rendering/pipelines/**`
- `tests/unit/rendering/shader_system/**` or current rendering tests
- `tests/data/d3d12/**`
- relevant architecture docs

## 6. Data contract

Define:

- `ShaderId`
- `ShaderEntryPointId`
- `ShaderPackageVersion`
- `ShaderVariantKey`
- `ShaderFeatureSet`
- `ShaderReflection`
- `ShaderResourceBinding`
- `ShaderVertexInputSignature`
- `ShaderPushConstantRange`
- `PipelineLayoutDescriptor`
- `PipelineCacheKey`
- `PipelineCacheCompatibilityReport`
- `RayTracingShaderStage`
- `ShaderBindingTableLayout`
- `RayTracingPipelineDescriptor`

Package artifacts:

- SPIR-V bytecode + hash + reflection
- DXIL bytecode + hash + reflection
- source provenance and compiler version
- material/geometry/backend feature requirements
- ray tracing shader stages and SBT metadata when present
- RT PSO descriptor shape for backend-neutral validation

Ray tracing shader package seam must cover raygen, miss, closest-hit, any-hit, intersection and callable stages. Vulkan ray tracing and DXR backend bytecode mapping must be represented even if the selected backend reports unsupported at setup time.

## 7. Implementation order

1. Inventory current shader usage and manual pipeline layout creation.
2. Define shader package and reflection schemas.
3. Build or extend shader validation tool to verify package/reflection consistency.
4. Add `ShaderLibrary` load and lookup by id/variant.
5. Add reflection-to-pipeline-layout validation.
6. Add pipeline cache key type with device/driver/backend compatibility fields.
7. Define ray tracing shader stage, SBT layout and RT PSO descriptor schema.
8. Migrate `shaders/CMakeLists.txt`, `tools/validate_shaders.py` and `engine/application/CMakeLists.txt` `DUCT_SHADER_DIR` to the ShaderLibrary/ShaderPackage ownership model.
9. Migrate forward pipeline from path string/manual layout to library lookup.
10. Keep old direct path access only as tool/test migration bridge, not product public contract.

## 8. Error handling

Fail visibly for:

- missing shader package
- missing variant
- bytecode format unsupported by backend
- reflection/resource binding mismatch
- material model requires missing shader feature
- pipeline cache artifact incompatible with backend/device/driver/schema version
- ray tracing shader package missing SBT/RT PSO metadata for a requested RT-capable pipeline

## 9. Tests

Cover:

- shader package load/validation.
- variant key deterministic equality/hash.
- reflection mismatch rejects bind group layout.
- Vulkan accepts SPIR-V and rejects DXIL.
- D3D12 validates DXIL package/reflection seam without claiming draw parity.
- pipeline cache key changes on shader/schema/backend relevant changes.
- ray tracing shader stages/SBT/RT PSO descriptors validate or fail setup-time unsupported diagnostics.

Required targets:

```text
duct_test_shader
duct_test_pipeline_cache
duct_test_rhi
duct_test_d3d12_forward_shader_contract
```

## 10. Verification

```powershell
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --preset debug-vcpkg-nmake
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-vcpkg-nmake --target duct_test_shader
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-vcpkg-nmake --target duct_test_pipeline_cache
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-vcpkg-nmake --target duct_test_rhi
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-vcpkg-nmake --target duct_test_d3d12_forward_shader_contract
python tools/validate_shaders.py
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest -N --preset debug-nmake-no-benchmark -R "^duct_test_shader$"
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest -N --preset debug-nmake-no-benchmark -R "^duct_test_pipeline_cache$"
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest -N --preset debug-nmake-no-benchmark -R "^duct_test_rhi$"
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest -N --preset debug-nmake-no-benchmark -R "^duct_test_d3d12_forward_shader_contract::"
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-nmake-no-benchmark --output-on-failure --no-tests=error -R "^duct_test_shader$"
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-nmake-no-benchmark --output-on-failure --no-tests=error -R "^duct_test_pipeline_cache$"
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-nmake-no-benchmark --output-on-failure --no-tests=error -R "^duct_test_rhi$"
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-nmake-no-benchmark --output-on-failure --no-tests=error -R "^duct_test_d3d12_forward_shader_contract::"
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --preset debug-vcpkg-gpu
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-vcpkg-gpu
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest -N --preset debug-gpu -R "^duct_test_shader$"
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest -N --preset debug-gpu -R "^duct_test_forward_pipeline$"
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-gpu --output-on-failure --no-tests=error -R "^duct_test_shader$"
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-gpu --output-on-failure --no-tests=error -R "^duct_test_forward_pipeline$"
python tools/check_include_boundaries.py
archmap check
archmap generate
archmap check --generated
pytest tools/archmap/tests
git diff --check
```

## 11. Acceptance criteria

- Forward pipeline no longer uses path strings/manual bind layouts as final public contract.
- Shader packages are versioned and reflection-owned.
- Pipeline cache keys are explicit and backend/device compatible.
- D3D12 DXIL/reflection contract is first-class, even if draw parity remains RF-11.
- Ray tracing shader stages, SBT layout and RT PSO descriptor schema exist, with unsupported backends failing at setup time rather than forcing a later public contract change.
- `shaders/CMakeLists.txt`, `tools/validate_shaders.py` and `engine/application/CMakeLists.txt` `DUCT_SHADER_DIR` agree on the same ShaderLibrary/ShaderPackage root.
- Missing/mismatched shader variants fail with diagnostics.
- GPU targets used by `debug-gpu` are registered with the `gpu` label, plus backend/window labels where applicable.

## 12. Stop conditions

- If shader library depends on Vulkan descriptor set numbering as public shape, stop and repair backend-neutral binding model.
- If pipeline cache key omits schema/compiler/backend/device compatibility, stop before writing cache artifacts.
- If missing shader silently falls back to a default shader, RF-08 is not complete.
