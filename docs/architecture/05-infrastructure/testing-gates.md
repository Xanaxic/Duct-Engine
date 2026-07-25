---
id: testing-gates
layer: 12
title: Testing Gates
status: v0
group: infrastructure
cmake_targets: []
depends_on: [build-system, testing]
standards:
  layer-discipline: implements
  result-error-handling: implements
  stable-guid-identity: n/a
  versioned-persistent-format: n/a
  components-pure-data: n/a
---

# Testing Gates

## Responsibility

Define which validation commands are real gates today, which are optional local gates, and which
future gates are not yet implemented. This document is the gate contract; `28-testing.md` remains
the broad testing strategy.

Do not hardcode total CTest counts here. Use `ctest -N` against the configured build tree when a
fresh count matters.

## Current CI Gates

GitHub Actions runs the default CPU/tooling gates on hosted Ubuntu runners. Rendering-related PRs
also require the strict self-hosted Windows GPU gate; the GPU runner is assumed to have a real GPU,
display/window session, Vulkan driver, D3D12-capable adapter, MSVC environment, and network access
for pinned test assets.

| Gate | Source | Current behavior |
|---|---|---|
| ArchMap tooling | `.github/workflows/ci.yml` | installs `tools/archmap[test]`, runs `archmap check`, regenerates outputs, verifies generated freshness, runs pytest and fixture validation |
| Linux GCC | `.github/workflows/ci.yml`, `CMakePresets.json` | configure/build with `linux-gcc-vcpkg-env`, test preset `linux-gcc` |
| Linux Clang | `.github/workflows/ci.yml`, `CMakePresets.json` | configure/build with `linux-clang-vcpkg-env`, test preset `linux-clang` |
| ASan+UBSan | `.github/workflows/ci.yml`, `CMakePresets.json` | required CI gate running `linux-clang-asan-ubsan` with unit + non-GPU integration tests |
| TSan | `.github/workflows/ci.yml`, `CMakePresets.json` | required CI gate running `linux-clang-tsan` with unit + non-GPU integration tests |
| Include boundaries | `tools/check_include_boundaries.py` | CI failure on invalid include direction |
| Unit tests | `.github/workflows/ci.yml` | `ctest -L unit --output-on-failure` |
| Python tools/resource artifact tests | `tests/CMakeLists.txt`, `tools/tests`, `tools/build_test/tests` | `duct_py_tools_tests` is registered with CTest labels `unit;tools`, so the existing unit CTest gate validates generator behavior, build/test diagnostics, and checked-in engine resource metadata |
| Non-GPU integration | `.github/workflows/ci.yml` | `ctest -L integration -LE "gpu|window|vulkan" --output-on-failure` |
| GPU gate planning | `.github/workflows/ci.yml`, `tools/ci/classify_changed_paths.py` | classifies changed paths and marks rendering/RHI/shader/resource residency/GPU upload/window/application GPU integration/shared rendering helper/CI gate changes as requiring the strict GPU gate |
| Strict GPU rendering | `.github/workflows/ci.yml`, `tools/ci/run_gpu_rendering_gate.py`, `tools/ci/rendering_gpu_gate_manifest.json` | required for rendering-related PRs; configures `debug-msvc-vcpkg-ninja-gpu-assets`, fetches real-content assets, builds `debug-msvc-vcpkg-ninja-gpu`, and runs every manifest target through the exact CTest executable recorded by that build tree, with zero-test/disabled/skipped failures treated as gate failures |
| Required GPU status | `.github/workflows/ci.yml` | always runs and fails if `gpu-gate-plan` required GPU but the self-hosted GPU job did not succeed |
| Fixed-runner performance gate | `.github/workflows/ci.yml`, `tools/benchmark/*` | workflow-dispatch only on a fixed baseline runner; runs `release-benchmark`, aggregates results, and compares with `compare_results.py --gate` |
| Project Manager baseline integrity | `tools/ui_visual/project_manager_visual_baselines.py`, `tools/tests/test_project_manager_visual_baselines.py` | the normal Python tools/unit gate validates corpus completeness, hashes, provenance and fail-closed approval behavior; it does not capture windows or approve new images |

Hosted Ubuntu CI does not run Windows MSVC, Windows clang-cl, GPU/window tests, golden image tests,
or performance thresholds. GPU correctness and hard performance gates are self-hosted runner gates.

Project Manager exact-RGBA comparison is a Windows reference-environment gate. Its checked-in corpus
is versioned under `docs/reference/editor-ui/project-manager-preview/matrix-v4/`; the matrix runner
validates the complete approved manifest before comparing. Automated capture/compare lane wiring and
the 100%/150% manual interaction gate are PM4 C4 work, not part of the hosted Ubuntu gate.

## Current Local Gates

Windows local verification uses the following fallback order: MSVC + Ninja first, clang-cl + Ninja
second, and serial NMake only after the Ninja paths actually fail or stall in the current session.
The default MSVC/Ninja gate excludes benchmarks. The existing `debug-clangcl` preset currently runs
all registered labels, including benchmarks and locally available GPU integration tests; do not
describe that preset as the non-benchmark gate (see §Benchmark Gates below).

```powershell
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --preset debug-msvc-vcpkg-ninja
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-msvc-vcpkg-ninja
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-msvc-ninja-no-benchmark --output-on-failure
```

If MSVC + Ninja fails, use clang-cl + Ninja as the compiler-sensitivity and portability fallback:

```powershell
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --preset debug-clangcl-vcpkg
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-clangcl-vcpkg
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-clangcl --output-on-failure
```

Use NMake only as the last-resort serial fallback when both Ninja paths have actually failed or a
watchdog has proven a no-output stall:

```powershell
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --preset debug-vcpkg-nmake
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-vcpkg-nmake
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-nmake-no-benchmark --output-on-failure
```

Linux portability from Windows uses:

```powershell
.\tools\run_wsl_linux_verification.ps1 -Compiler both
```

Sanitizer verification from Windows uses:

```powershell
.\tools\run_wsl_linux_verification.ps1 -Compiler clang -Sanitizer asan-ubsan
.\tools\run_wsl_linux_verification.ps1 -Compiler clang -Sanitizer tsan
```

WSL sanitizer verification requires the Linux environment to provide the configured compiler and
build tools (`cmake`, `ninja`, `clang++` for the clang sanitizer presets). Missing prerequisites are
an environment blocker, not a passing sanitizer result.

## GPU And Window Gates

GPU/window rendering tests have two modes:

- Local exploratory mode: opt-in through the GPU presets below.
- Rendering PR gate mode: mandatory when `gpu-gate-plan` marks a change as rendering-related.

- Configure with `DUCT_ENABLE_GPU_TESTS=ON` through `debug-msvc-vcpkg-ninja-gpu` or
  `debug-clangcl-vcpkg-gpu`.
- Run with `ctest --preset debug-gpu --output-on-failure` or
  `ctest --preset debug-clangcl-gpu --output-on-failure`.
- These tests require a GPU-capable backend or equivalent adapter plus a window/display environment.

Strict CI uses `debug-msvc-vcpkg-ninja-gpu-assets`, builds `duct_fetch_gltf_samples` through
`debug-msvc-vcpkg-ninja-gpu`, then runs
`tools/ci/run_gpu_rendering_gate.py --preset debug-gpu --manifest tools/ci/rendering_gpu_gate_manifest.json --strict-no-skips`.
The old `debug-vcpkg-gpu*` NMake presets are deprecated compatibility fallbacks and are not accepted
as the canonical strict gate.
In this mode:

- manifest schema v2 names the exact `buildDirectory`; the runner reads that tree's
  `CMakeCache.txt` and rejects a missing or mismatched CTest executable instead of accepting a
  different CMake installation from `PATH`
- no discovered CTest entries for a required target is a failure
- disabled required entries are failures
- any GTest skip is a failure
- missing real-content assets are failures
- missing GPU/display/driver preflight is a failure
- each run gets a unique invocation directory, with separate manifest-target and exact-CTest-case
  directories; stale files and evidence from another target/case cannot satisfy the current result
- the runner always retains runner-owned command/output/metadata evidence and validates fresh XML
  when the test process produces it; a target that enters its declared capture stage must also
  satisfy its typed `failureEvidence.producer/readyStage/requiredFiles` contract with fresh,
  non-empty test-produced files
- malformed XML, zero executed tests, producer/stage mismatch, missing required files and evidence
  directory contamination are gate failures

Required validation workloads use `RHIValidationPolicy::Required`, not a configuration bool as
activation proof. They retain a backend-neutral diagnostics handle across device teardown and
require a finalized, facility-complete report with zero warning/error/corruption/dropped messages
and no collector overflow. Vulkan requires the validation layer, debug-utils and persistent debug
messenger; D3D12 requires the debug layer, InfoQueue and DXGI teardown diagnostics. GPU-based
validation is reported when available but is not currently claimed as a required baseline.

Current GPU/window tests are smoke, integration, and foundational golden/readback gates. A test is an
image-diff correctness gate only when it writes deterministic capture metadata and compares pixels
with an explicit tolerance policy.

## Benchmark Gates

Benchmarks are excluded from the default local test flow (`debug-no-benchmark` /
`debug-msvc-ninja-no-benchmark`).
They are an explicit opt-in gate, analogous to GPU tests. The five benchmark-related presets are:

| Preset | configurePreset | Purpose |
|---|---|---|
| `debug-no-benchmark` | `debug` | Default general test flow — excludes benchmark label |
| `debug-nmake-no-benchmark` | `debug-vcpkg-nmake` | Deprecated serial fallback — excludes benchmark label |
| `debug-msvc-ninja-no-benchmark` | `debug-msvc-vcpkg-ninja` | Canonical Windows local gate — excludes benchmark label |
| `debug-benchmark` | `debug-vcpkg-nmake` | Opt-in: run benchmarks in Debug (developer diagnostics) |
| `release-benchmark` | `release-vcpkg-nmake` | Opt-in: local performance gate (Release, baseline machine) |

Running benchmarks (opt-in):

```powershell
# Debug benchmark run (developer diagnostics)
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-benchmark --output-on-failure
# Release performance gate (local baseline machine, Ryzen 7700 / MSVC)
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset release-benchmark --output-on-failure
```

The `release-vcpkg-nmake` configurePreset and buildPreset reuse the local vcpkg tree at
`build/debug/vcpkg_installed` (same triplet `x64-windows`). binaryDir is `build/release-nmake`.

## Golden Image Gates

Status: planned.

Golden image tests require all of the following before they can be treated as gates:

- deterministic scene setup and camera state
- explicit GPU/backend profile used for the baseline
- pixel capture path with fixed color space and tolerance policy
- baseline artifact storage and review workflow
- clear skip policy for unsupported GPU/driver environments
- non-zero failure signal when the gate is enabled and output differs

Skipping a GPU/window test is not a rendering correctness pass.

## Performance Gates

Status: A 主线推进中 (A0 已落地隔离; JSON 输出 / baseline 快照 / --gate 门禁在 A1/A2)。

Benchmark isolation from the default test flow is complete (A0): the five benchmark-related presets
(`debug-no-benchmark`, `debug-msvc-ninja-no-benchmark`, `debug-nmake-no-benchmark`,
`debug-benchmark`, `release-benchmark`) are declared in `CMakePresets.json`; the default local gate
uses `debug-msvc-ninja-no-benchmark`, while NMake remains deprecated compatibility only.

Hosted CI benchmark comparison remains trend-only. Hard performance gating is allowed only on the
fixed baseline runner through the workflow-dispatch `benchmark-performance-gate` job. Full
performance gate capability requires all of the following before benchmark output can be treated as a
merge gate:

- fixed runner hardware or a controlled self-hosted runner
- baseline artifacts committed or stored by the gate
- threshold policy per benchmark
- noise handling rules
- machine-readable result collection (A1: per-target JSON + aggregator)
- a review workflow for intentional baseline updates (A2)

Benchmark output alone must not be used as a merge gate. Missing or incompatible baselines fail in
hard `--gate` mode only; they must not turn the default unit/GPU correctness gates red.

## Gate Selection Rules

| Change type | Minimum gate |
|---|---|
| Docs-only ArchMap/front-matter/status change | update front-matter/status markers, `archmap check`, `archmap generate`, `archmap check --generated`, `pytest tools/archmap/tests`, `git diff --check` |
| Core/Platform/Resource/ECS source change | Windows local configure/build/ctest or equivalent CI/Linux gate, plus targeted tests |
| Rendering RHI/Vulkan/GPU upload/window/shader/resource residency change | targeted rendering unit tests, non-GPU integration, and strict GPU rendering gate on the self-hosted GPU runner |
| Serialization/persistent format change | unit tests for binary reader/writer/schema evolution plus explicit migration/version review |
| Asset importer/tooling or checked-in resource metadata change | `python -m pytest tools/tests tools/build_test/tests -q` locally, plus the CTest-registered `duct_py_tools_tests` gate in default unit suites |
| Public module dependency change | `archmap check`, include-boundary check, CMake configure/build |

## Anti-Shortcut Rules

- Do not cite stale hardcoded CTest totals as proof of coverage.
- Do not treat skipped GPU/window tests as rendering correctness.
- Do not treat a self-hosted GPU runner skip as an acceptable PR result; the runner is required to have GPU/window/Vulkan/D3D12 capability.
- Do not treat benchmark output as a performance gate without a baseline and threshold.
- Do not call Windows verification a CI gate until GitHub Actions actually runs it.
- Do not hide flaky tests by removing labels or broadening skip conditions.
- Do not allow optional downloaded assets to become required for default configure/build/CTest.
