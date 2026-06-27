# Batch RF-19 — CI, Golden, Performance Gates Spec

> Status: active executable spec
> Depends on: RF-18
> Scope: long-term rendering quality gates across CPU, GPU, golden, performance, portability, architecture, cook, artifacts
> Language: Chinese

## 1. 目标

建立长期 rendering quality gates，使 rendering PR 不能只靠 build pass 合并。RF-19 收口 CPU/unit, GPU backend smoke, golden image, performance, portability, architecture, asset cook, and failure artifact upload gates.

## 2. 非目标

- 不把本地 GPU availability 当成 CI 必须条件；GPU CI 可以是 optional/self-hosted/preset-gated, but test definitions and artifacts must be real.
- 不让 flaky/manual visual checks become acceptance proof.
- 不把 benchmark 默认跑进普通 unit gate；benchmark remains opt-in/perf gate.

## 3. 当前 repo 事实

- `.github/workflows/ci.yml` exists and currently excludes GPU/window/vulkan labels for ordinary CI.
- `CMakePresets.json` contains `debug-vcpkg-gpu` and `debug-gpu`.
- Existing GPU integration tests live under `tests/integration/rendering/**` and are gated by `DUCT_ENABLE_GPU_TESTS`.
- `tools/check_include_boundaries.py`, ArchMap, and benchmark directories exist.

## 4. Gate model

Required gate families:

- CPU/unit rendering contract gates.
- GPU smoke: Vulkan + D3D12.
- Golden image diff.
- Performance trend gate.
- Portability: MSVC + WSL GCC/Clang/Linux CI.
- Architecture: include boundaries + archmap generated parity.
- Asset cook: shader/material/mesh/environment cook -> runtime load.
- Failure artifacts: frame graph dump, diagnostics JSON, golden diff, shader log, GPU fault artifacts.

## 5. File targets

- `.github/workflows/**`
- `tools/**`
- `tests/unit/**`
- `tests/integration/**`
- `tests/benchmark/**`
- `tests/data/rendering/golden/**`
- `docs/engineering/**`
- `CMakePresets.json`
- relevant README/docs

## 6. Implementation order

1. Inventory current test labels and presets.
2. Define rendering gate matrix:
   - non-GPU CPU/unit
   - GPU local/self-hosted
   - golden
   - performance
   - portability
   - architecture/docs
   - cook/pack
3. Add or update CMake presets for gate clarity.
4. Add CI steps without forcing unavailable GPU hardware on ordinary runners.
5. Add artifact upload paths and naming.
6. Add golden diff threshold/profile config.
7. Add benchmark collection/compare scripts if missing.
8. Document local commands and CI expectations.
9. Ensure gate definitions cover Vulkan and D3D12 explicitly.

## 7. Error handling

Fail visibly for:

- GPU gate requested but no GPU/display/driver available.
- golden missing deterministic profile.
- perf baseline missing or incompatible.
- artifact upload missing required diagnostic after failure.
- D3D12 tests hidden by Vulkan-only label or preset.

No silent skip when a required gate is selected.

## 8. Tests and checks

Gate examples:

- `duct_test_render_core`
- `duct_test_frame_graph`
- `duct_test_shader_system`
- `duct_test_material_resource`
- `duct_test_mesh_resource`
- `duct_test_plugin`
- `duct_test_gpu_real_model_e2e`
- `duct_test_d3d12_forward_pipeline`
- `duct_test_vulkan_rendering_golden`
- rendering benchmarks under `tests/benchmark/**`

## 9. Verification

```powershell
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --preset debug-vcpkg-nmake
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-vcpkg-nmake
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-nmake-no-benchmark --output-on-failure --no-tests=error
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --preset debug-vcpkg-gpu -DDUCT_FETCH_TEST_ASSETS=ON
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-vcpkg-gpu --target duct_fetch_gltf_samples
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-vcpkg-gpu
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-gpu --output-on-failure --no-tests=error
.\tools\run_wsl_linux_verification.ps1 -Compiler both
python tools/check_include_boundaries.py
archmap check
archmap generate
archmap check --generated
pytest tools/archmap/tests
git diff --check
```

Performance gate, opt-in:

```powershell
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset release-benchmark --output-on-failure
```

## 10. Acceptance criteria

- CI/local docs define CPU, GPU, golden, perf, portability, architecture, cook gates.
- GPU backend regressions have independent Vulkan and D3D12 signals.
- Golden/perf failures produce actionable artifacts.
- Linux portability is covered.
- Rendering PR gate cannot be represented as compile-only.
- GPU crash/fault artifacts upload when available.

## 11. Stop conditions

- If a GPU test can only be judged manually, add screenshot/readback/diagnostic artifact first.
- If D3D12 parity tests are not addressable by labels/presets, fix test registration.
- If perf gate lacks baseline/profile semantics, keep it opt-in and do not make unreliable blocking CI.

