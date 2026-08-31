# Batch RF-19 — CI, Golden, Performance Gates Spec

> Status: active executable spec
> Depends on: RF-18
> Scope: long-term rendering quality gates across CPU, GPU, golden, performance, portability, architecture, cook, artifacts, and explicit RF-19 capability status
> Language: Chinese

## 1. 目标

建立长期 rendering quality gates，使 rendering PR 不能只靠 build pass 合并。RF-19 收口 CPU/unit, GPU backend smoke, golden image, performance, portability, architecture, asset cook, failure artifact upload gates, and the final capability status report for the RF rendering foundation.

## 2. 非目标

- 不把 GPU/window availability 当成渲染相关 PR 的可选条件；执行任务的 GPU runner 必须有真实 GPU、显示环境、Vulkan driver、D3D12-capable adapter、MSVC 环境和 pinned asset fetch 网络能力。
- 不把 GPU hard gate 扩大到所有 PR；纯 docs / 纯 CPU 非渲染改动不被重型 GPU 队列阻塞。
- 不让 flaky/manual visual checks become acceptance proof.
- 不把 benchmark 默认跑进普通 unit gate；benchmark remains opt-in/perf gate.
- 不把 contract-ready capability 描述成 working renderer output。Ray tracing、HDR display、runtime eviction 等能力必须由 gate 决定状态。

## 3. 当前 repo 事实

- `.github/workflows/ci.yml` exists and ordinary hosted Linux jobs still exclude GPU/window/vulkan labels.
- Rendering-related PRs must be routed through `gpu-gate-plan` -> self-hosted `gpu-rendering` -> always-on `gpu-gate-required`.
- `CMakePresets.json` contains `debug-msvc-vcpkg-ninja-gpu` and `debug-gpu`.
- Existing GPU integration tests live under `tests/integration/rendering/**` and are gated by `DUCT_ENABLE_GPU_TESTS`; strict CI must configure `debug-msvc-vcpkg-ninja-gpu-assets` and treat zero-test, disabled, skipped, asset-missing, driver/display preflight failure as hard failures.
- `tools/check_include_boundaries.py`, ArchMap, and benchmark directories exist.
- SGG-1~SGG-5 已把 strict GPU skip/false-pass、validation 与 artifact 合同落到 CI。
  仍未闭合的是 **SGG-6**：startup handoff / foundation lab 不等于正式 `duct_editor.exe`
  Workspace 产品 GPU E2E。该项从已归档的 strict-gpu 台账继承到本规格，等 Editor 产品
  路径稳定后再设计，不得用 lab 绿冒充产品 E2E。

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
- Capability status: generated from gates, distinguishing complete, contract-ready, unsupported, and future-batch capabilities.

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
4. Add CI steps that require the self-hosted GPU runner only for rendering-related PRs; the runner is not optional when the path classifier requires GPU.
5. Add artifact upload paths and naming.
6. Add golden diff threshold/profile config.
7. Add benchmark collection/compare scripts if missing.
8. Document local commands and CI expectations.
9. Ensure gate definitions cover Vulkan and D3D12 explicitly.
10. Add explicit capability-status generation:
    - transparent rendering requires `duct_test_forward_transparency`.
    - render-thread proof requires `duct_test_render_thread_snapshot`.
    - MSAA requires `duct_test_msaa_resolve` plus backend GPU resolve gate.
    - HDR display output requires `duct_test_hdr_output` or is reported as HDR scene-color only.
    - shader hot reload requires `duct_test_shader_hot_reload`.
    - ray tracing remains contract-ready/unsupported-or-smoke unless real dispatch/golden RT gates exist.
    - residency eviction/OOM requires `duct_test_render_residency_pressure`.

## 7. Error handling

Fail visibly for:

- GPU gate requested but no GPU/display/driver available on the self-hosted runner.
- Required GPU target has zero discovered CTest entries.
- Required GPU target is disabled.
- Required GPU test reports `GTEST_SKIP()`.
- Required real-content asset is absent after `duct_fetch_gltf_samples`.
- golden missing deterministic profile.
- perf baseline missing or incompatible.
- artifact upload missing required diagnostic after failure.
- D3D12 tests hidden by Vulkan-only label or preset.
- capability report claims support without a backing gate.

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
- `duct_test_forward_transparency`
- `duct_test_d3d12_forward_shader_contract`
- `duct_test_d3d12_forward_pipeline`
- `duct_test_d3d12_real_model_e2e`
- `duct_test_postprocess_golden`
- `duct_test_msaa_resolve`
- `duct_test_hdr_output`
- `duct_test_render_thread_snapshot`
- `duct_test_shader_hot_reload`
- `duct_test_render_residency_pressure`
- `duct_test_lighting_golden`
- `duct_test_shadow_golden`
- `duct_test_sky_golden`
- rendering benchmarks under `tests/benchmark/**`

The authoritative required target roster is macro plan §7.0. RF-19 must generate or validate CI/local gate definitions from that roster, not from hand-written alternate names. `duct_test_d3d12` is forbidden as proof: it is neither the RF-11 CPU shader-contract target nor a GPU parity target.

## 9. Verification

```powershell
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --preset debug-msvc-vcpkg-ninja
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-msvc-vcpkg-ninja
$requiredCpuRenderingTargets = @(
  @{ Target = "duct_test_render_core"; Pattern = "^duct_test_render_core::" },
  @{ Target = "duct_test_application_render_path"; Pattern = "^duct_test_application_render_path::" },
  @{ Target = "duct_test_scene_preview_lifecycle"; Pattern = "^duct_test_scene_preview_lifecycle::" },
  @{ Target = "duct_test_frame_graph"; Pattern = "^duct_test_frame_graph::" },
  @{ Target = "duct_test_frame_context"; Pattern = "^duct_test_frame_context::" },
  @{ Target = "duct_test_postprocess"; Pattern = "^duct_test_postprocess::" },
  @{ Target = "duct_test_scene_renderer"; Kind = "Aggregate" },
  @{ Target = "duct_test_render_item"; Pattern = "^duct_test_render_item::" },
  @{ Target = "duct_test_visibility"; Pattern = "^duct_test_visibility::" },
  @{ Target = "duct_test_forward_pipeline"; Pattern = "^duct_test_forward_pipeline::" },
  @{ Target = "duct_test_render_runtime"; Pattern = "^duct_test_render_runtime::" },
  @{ Target = "duct_test_material"; Pattern = "^duct_test_material::" },
  @{ Target = "duct_test_resource"; Pattern = "^duct_test_resource::" },
  @{ Target = "duct_test_shader"; Pattern = "^duct_test_shader::" },
  @{ Target = "duct_test_mesh"; Pattern = "^duct_test_mesh::" },
  @{ Target = "duct_test_geometry"; Pattern = "^duct_test_geometry::" },
  @{ Target = "duct_test_gpu_upload"; Kind = "Aggregate" },
  @{ Target = "duct_test_pipeline_cache"; Pattern = "^duct_test_pipeline_cache::" },
  @{ Target = "duct_test_rhi"; Kind = "Aggregate" },
  @{ Target = "duct_test_descriptor"; Pattern = "^duct_test_descriptor::" },
  @{ Target = "duct_test_gpu_memory"; Pattern = "^duct_test_gpu_memory::" },
  @{ Target = "duct_test_d3d12_forward_shader_contract"; Pattern = "^duct_test_d3d12_forward_shader_contract::" },
  @{ Target = "duct_test_asset_identity"; Pattern = "^duct_test_asset_identity::" },
  @{ Target = "duct_test_cook_pack"; Pattern = "^duct_test_cook_pack::" },
  @{ Target = "duct_test_render_asset_cook"; Pattern = "^duct_test_render_asset_cook::" },
  @{ Target = "duct_test_pack_manifest_rejection"; Pattern = "^duct_test_pack_manifest_rejection::" },
  @{ Target = "duct_test_post_chain"; Pattern = "^duct_test_post_chain::" },
  @{ Target = "duct_test_taa"; Pattern = "^duct_test_taa::" },
  @{ Target = "duct_test_msaa_resolve"; Pattern = "^duct_test_msaa_resolve::" },
  @{ Target = "duct_test_lighting"; Pattern = "^duct_test_lighting::" },
  @{ Target = "duct_test_shadow"; Pattern = "^duct_test_shadow::" },
  @{ Target = "duct_test_gi"; Pattern = "^duct_test_gi::" },
  @{ Target = "duct_test_sky"; Pattern = "^duct_test_sky::" },
  @{ Target = "duct_test_gpu_driven"; Pattern = "^duct_test_gpu_driven::" },
  @{ Target = "duct_test_meshlet"; Pattern = "^duct_test_meshlet::" },
  @{ Target = "duct_test_cook"; Pattern = "^duct_test_cook::" },
  @{ Target = "duct_test_plugin"; Pattern = "^duct_test_plugin::" },
  @{ Target = "duct_test_render_registry"; Pattern = "^duct_test_render_registry::" },
  @{ Target = "duct_test_extension"; Pattern = "^duct_test_extension::" },
  @{ Target = "duct_test_render_plugins"; Pattern = "^duct_test_render_plugins::" },
  @{ Target = "duct_test_editor"; Pattern = "^duct_test_editor::" },
  @{ Target = "duct_test_render_debug"; Pattern = "^duct_test_render_debug::" },
  @{ Target = "duct_test_profiling"; Pattern = "^duct_test_profiling::" },
  @{ Target = "duct_test_golden"; Pattern = "^duct_test_golden::" },
  @{ Target = "duct_test_render_thread_snapshot"; Pattern = "^duct_test_render_thread_snapshot::" },
  @{ Target = "duct_test_shader_hot_reload"; Pattern = "^duct_test_shader_hot_reload::" },
  @{ Target = "duct_test_render_residency_pressure"; Pattern = "^duct_test_render_residency_pressure::" }
)
foreach ($entry in $requiredCpuRenderingTargets) {
  .\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-msvc-vcpkg-ninja --target $entry.Target
  if ($entry.Kind -eq "Aggregate") {
    continue
  }
  .\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest -N --preset debug-msvc-ninja-no-benchmark -R $entry.Pattern
}
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-msvc-ninja-no-benchmark --output-on-failure --no-tests=error
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --preset debug-msvc-vcpkg-ninja-gpu-assets
.\tools\run_with_watchdog.ps1 -IdleTimeoutSeconds 600 -TimeoutSeconds 1800 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-msvc-vcpkg-ninja-gpu --target duct_fetch_gltf_samples
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-msvc-vcpkg-ninja-gpu
$requiredGpuRenderingTargets = @(
  @{ Target = "duct_test_scene_renderer"; Kind = "Aggregate" },
  @{ Target = "duct_test_gpu_real_model_e2e"; Pattern = "^duct_test_gpu_real_model_e2e::" },
  @{ Target = "duct_test_forward_real_model_golden"; Pattern = "^duct_test_forward_real_model_golden::" },
  @{ Target = "duct_test_forward_transparency"; Pattern = "^duct_test_forward_transparency::" },
  @{ Target = "duct_test_material_golden"; Pattern = "^duct_test_material_golden::" },
  @{ Target = "duct_test_geometry_golden"; Pattern = "^duct_test_geometry_golden::" },
  @{ Target = "duct_test_shader"; Pattern = "^duct_test_shader::" },
  @{ Target = "duct_test_forward_pipeline"; Pattern = "^duct_test_forward_pipeline::" },
  @{ Target = "duct_test_d3d12_forward_pipeline"; Pattern = "^duct_test_d3d12_forward_pipeline::" },
  @{ Target = "duct_test_frame_graph"; Pattern = "^duct_test_frame_graph::" },
  @{ Target = "duct_test_d3d12_frame_graph_barriers"; Pattern = "^duct_test_d3d12_frame_graph_barriers::" },
  @{ Target = "duct_test_gpu_upload"; Kind = "Aggregate" },
  @{ Target = "duct_test_texture_upload"; Pattern = "^duct_test_texture_upload::" },
  @{ Target = "duct_test_d3d12_clear"; Pattern = "^duct_test_d3d12_clear::" },
  @{ Target = "duct_test_d3d12_resource_draw"; Pattern = "^duct_test_d3d12_resource_draw::" },
  @{ Target = "duct_test_d3d12_real_model_e2e"; Pattern = "^duct_test_d3d12_real_model_e2e::" },
  @{ Target = "duct_test_d3d12_ray_tracing_unsupported_or_smoke"; Pattern = "^duct_test_d3d12_ray_tracing_unsupported_or_smoke::" },
  @{ Target = "duct_test_render_asset_pack_runtime"; Pattern = "^duct_test_render_asset_pack_runtime::" },
  @{ Target = "duct_test_postprocess_golden"; Pattern = "^duct_test_postprocess_golden::" },
  @{ Target = "duct_test_tonemap"; Pattern = "^duct_test_tonemap::" },
  @{ Target = "duct_test_bloom"; Pattern = "^duct_test_bloom::" },
  @{ Target = "duct_test_taa"; Pattern = "^duct_test_taa::" },
  @{ Target = "duct_test_hdr_output"; Pattern = "^duct_test_hdr_output::" },
  @{ Target = "duct_test_lighting_golden"; Pattern = "^duct_test_lighting_golden::" },
  @{ Target = "duct_test_shadow_golden"; Pattern = "^duct_test_shadow_golden::" },
  @{ Target = "duct_test_sky_golden"; Pattern = "^duct_test_sky_golden::" },
  @{ Target = "duct_test_gpu_driven"; Pattern = "^duct_test_gpu_driven::" },
  @{ Target = "duct_test_indirect"; Pattern = "^duct_test_indirect::" },
  @{ Target = "duct_test_hzb"; Pattern = "^duct_test_hzb::" },
  @{ Target = "duct_test_gpu_driven_real_model_e2e"; Pattern = "^duct_test_gpu_driven_real_model_e2e::" },
  @{ Target = "duct_test_meshlet"; Pattern = "^duct_test_meshlet::" },
  @{ Target = "duct_test_mesh_shader"; Pattern = "^duct_test_mesh_shader::" }
)
foreach ($entry in $requiredGpuRenderingTargets) {
  .\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-msvc-vcpkg-ninja-gpu --target $entry.Target
  if ($entry.Kind -eq "Aggregate") {
    continue
  }
  .\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest -N --preset debug-gpu -R $entry.Pattern
}
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-gpu --output-on-failure --no-tests=error
python tools\ci\run_gpu_rendering_gate.py --preset debug-gpu --manifest tools\ci\rendering_gpu_gate_manifest.json --strict-no-skips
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
- Rendering-related PRs cannot merge unless `gpu-gate-required` observes a successful self-hosted `gpu-rendering` job.
- Golden/perf failures produce actionable artifacts.
- Linux portability is covered.
- Rendering PR gate cannot be represented as compile-only.
- GPU crash/fault artifacts upload when available.
- Required target registration is audited with exact anchored `ctest -N` against the §7.0 roster before broad CPU/GPU gate execution.
- All targets reached through `debug-gpu` carry the `gpu` label, so preset filtering cannot turn an exact target check into a silent zero-test pass.
- If a §7.0 roster entry is a CMake aggregate/custom target, RF-19 must mark it `Kind = "Aggregate"` and use `cmake --build --target` as the proof, or expand it into concrete registered CTest patterns. It must not invent `^aggregate::` patterns. Broad prefixes such as `^duct_test_scene_renderer` are forbidden.
- Capability status is generated from gates: ray tracing is reported as contract-ready/unsupported-or-smoke unless real RT dispatch/golden gates exist; residency eviction/OOM is unclosed unless `duct_test_render_residency_pressure` passes.

## 11. Stop conditions

- If a GPU test can only be judged manually, add screenshot/readback/diagnostic artifact first.
- If a required GPU target skips because the runner lacks GPU/window/driver/assets, fix the runner or fetch step; do not weaken the gate.
- If D3D12 parity tests are not addressable by labels/presets, fix test registration.
- If perf gate lacks baseline/profile semantics, keep it opt-in and do not make unreliable blocking CI.
- If any gate references `duct_test_d3d12`, stop and replace it with the exact RF-11 CPU/GPU targets from §7.0, especially `duct_test_d3d12_forward_shader_contract`.
- If a registration audit uses broad prefix matching or `^aggregate::` to cover an aggregate target, stop and mark the entry `Kind = "Aggregate"` or expand the manifest to concrete CTest registrations.
- If RF-19 release notes imply ray-traced output, HDR display output, MSAA resolve, shader hot reload, or eviction/OOM support without the matching gate, stop and downgrade the status or add the missing gate.
