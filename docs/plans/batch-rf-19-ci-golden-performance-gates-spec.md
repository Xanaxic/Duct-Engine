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
- `duct_test_shader`
- `duct_test_material`
- `duct_test_mesh`
- `duct_test_plugin`
- `duct_test_gpu_real_model_e2e`
- `duct_test_forward_real_model_golden`
- `duct_test_d3d12_forward_pipeline`
- `duct_test_d3d12_real_model_e2e`
- `duct_test_postprocess_golden`
- `duct_test_lighting_golden`
- `duct_test_shadow_golden`
- `duct_test_sky_golden`
- rendering benchmarks under `tests/benchmark/**`

The authoritative required target roster is macro plan §7.0. RF-19 must generate or validate CI/local gate definitions from that roster, not from hand-written alternate names.

## 9. Verification

```powershell
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --preset debug-vcpkg-nmake
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-vcpkg-nmake
$requiredRenderingTargets = @(
  "duct_test_render_core",
  "duct_test_application_render_path",
  "duct_test_scene_preview_lifecycle",
  "duct_test_frame_graph",
  "duct_test_frame_context",
  "duct_test_postprocess",
  "duct_test_scene_renderer",
  "duct_test_render_item",
  "duct_test_visibility",
  "duct_test_forward_pipeline",
  "duct_test_render_runtime",
  "duct_test_material",
  "duct_test_resource",
  "duct_test_shader",
  "duct_test_mesh",
  "duct_test_geometry",
  "duct_test_gpu_upload",
  "duct_test_pipeline_cache",
  "duct_test_rhi",
  "duct_test_descriptor",
  "duct_test_gpu_memory",
  "duct_test_d3d12",
  "duct_test_asset_identity",
  "duct_test_cook_pack",
  "duct_test_render_asset_cook",
  "duct_test_pack_manifest_rejection",
  "duct_test_post_chain",
  "duct_test_taa",
  "duct_test_lighting",
  "duct_test_shadow",
  "duct_test_gi",
  "duct_test_sky",
  "duct_test_gpu_driven",
  "duct_test_meshlet",
  "duct_test_cook",
  "duct_test_plugin",
  "duct_test_render_registry",
  "duct_test_extension",
  "duct_test_render_plugins",
  "duct_test_editor",
  "duct_test_render_debug",
  "duct_test_profiling",
  "duct_test_golden"
)
foreach ($target in $requiredRenderingTargets) {
  .\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest -N --preset debug-nmake-no-benchmark -R "^$target$"
}
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-nmake-no-benchmark --output-on-failure --no-tests=error
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --preset debug-vcpkg-gpu -DDUCT_FETCH_TEST_ASSETS=ON
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-vcpkg-gpu --target duct_fetch_gltf_samples
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-vcpkg-gpu
$requiredGpuRenderingTargets = @(
  "duct_test_scene_renderer",
  "duct_test_gpu_real_model_e2e",
  "duct_test_forward_real_model_golden",
  "duct_test_material_golden",
  "duct_test_geometry_golden",
  "duct_test_shader",
  "duct_test_forward_pipeline",
  "duct_test_d3d12_forward_pipeline",
  "duct_test_frame_graph",
  "duct_test_d3d12_frame_graph_barriers",
  "duct_test_gpu_upload",
  "duct_test_texture_upload",
  "duct_test_d3d12_clear",
  "duct_test_d3d12_resource_draw",
  "duct_test_d3d12_real_model_e2e",
  "duct_test_d3d12_ray_tracing_unsupported_or_smoke",
  "duct_test_render_asset_pack_runtime",
  "duct_test_postprocess_golden",
  "duct_test_tonemap",
  "duct_test_bloom",
  "duct_test_taa",
  "duct_test_lighting_golden",
  "duct_test_shadow_golden",
  "duct_test_sky_golden",
  "duct_test_gpu_driven",
  "duct_test_indirect",
  "duct_test_hzb",
  "duct_test_gpu_driven_real_model_e2e",
  "duct_test_meshlet",
  "duct_test_mesh_shader"
)
foreach ($target in $requiredGpuRenderingTargets) {
  .\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest -N --preset debug-gpu -R "^$target$"
}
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
- Required target registration is audited with exact anchored `ctest -N` against the §7.0 roster before broad CPU/GPU gate execution.
- All targets reached through `debug-gpu` carry the `gpu` label, so preset filtering cannot turn an exact target check into a silent zero-test pass.

## 11. Stop conditions

- If a GPU test can only be judged manually, add screenshot/readback/diagnostic artifact first.
- If D3D12 parity tests are not addressable by labels/presets, fix test registration.
- If perf gate lacks baseline/profile semantics, keep it opt-in and do not make unreliable blocking CI.
