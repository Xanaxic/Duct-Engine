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

GitHub Actions currently runs on Ubuntu only:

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

CI does not currently run Windows MSVC, Windows clang-cl, GPU/window tests, benchmarks, golden image
tests, or performance thresholds.

## Current Local Gates

Windows local verification should prefer the NMake preset in this Codex/PowerShell environment.
Benchmarks are excluded from the default local gate and are an explicit opt-in (see §Benchmark Gates below).

```powershell
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --preset debug-vcpkg-nmake
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-vcpkg-nmake
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-nmake-no-benchmark --output-on-failure
```

The opt-in Windows fast path uses MSVC with Ninja. Treat it as an acceleration path until repeated
clean profiles are stable on the local machine:

```powershell
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --preset debug-msvc-vcpkg-ninja
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-msvc-vcpkg-ninja
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-msvc-ninja-no-benchmark --output-on-failure
```

Compiler-sensitivity checks can use clang-cl:

```powershell
.\tools\with_msvc_env.ps1 cmake --preset debug-clangcl-vcpkg
.\tools\with_msvc_env.ps1 cmake --build --preset debug-clangcl-vcpkg
.\tools\with_msvc_env.ps1 ctest --preset debug-clangcl --output-on-failure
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

GPU/window rendering tests are opt-in:

- Configure with `DUCT_ENABLE_GPU_TESTS=ON` through `debug-vcpkg-gpu` or `debug-clangcl-vcpkg-gpu`.
- Run with `ctest --preset debug-gpu --output-on-failure` or
  `ctest --preset debug-clangcl-gpu --output-on-failure`.
- These tests require a GPU-capable backend or equivalent adapter plus a window/display environment.

Current GPU/window tests are smoke and integration gates. They are not golden image correctness
gates unless a test explicitly captures and compares pixels.

## Benchmark Gates

Benchmarks are excluded from the default local test flow (`debug-no-benchmark` / `debug-nmake-no-benchmark`).
They are an explicit opt-in gate, analogous to GPU tests. The four benchmark presets are:

| Preset | configurePreset | Purpose |
|---|---|---|
| `debug-no-benchmark` | `debug` | Default general test flow — excludes benchmark label |
| `debug-nmake-no-benchmark` | `debug-vcpkg-nmake` | Default Windows local agent gate — excludes benchmark label |
| `debug-msvc-ninja-no-benchmark` | `debug-msvc-vcpkg-ninja` | Opt-in Windows fast path — excludes benchmark label |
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

Benchmark isolation from the default test flow is complete (A0): the four benchmark presets
(`debug-no-benchmark`, `debug-nmake-no-benchmark`, `debug-benchmark`, `release-benchmark`) are
declared in `CMakePresets.json` and the default local gate uses `debug-nmake-no-benchmark`.

Full performance gate capability requires all of the following before benchmark output can be
treated as a merge gate:

- fixed runner hardware or a controlled self-hosted runner
- baseline artifacts committed or stored by the gate
- threshold policy per benchmark
- noise handling rules
- machine-readable result collection (A1: per-target JSON + aggregator)
- a review workflow for intentional baseline updates (A2)

Benchmark output alone must not be used as a merge gate.

## Gate Selection Rules

| Change type | Minimum gate |
|---|---|
| Docs-only ArchMap/front-matter/status change | update front-matter/status markers, `archmap check`, `archmap generate`, `archmap check --generated`, `pytest tools/archmap/tests`, `git diff --check` |
| Core/Platform/Resource/ECS source change | Windows local configure/build/ctest or equivalent CI/Linux gate, plus targeted tests |
| Rendering RHI/Vulkan/GPU upload change | targeted rendering unit tests, non-GPU integration, and GPU preset when hardware is available |
| Serialization/persistent format change | unit tests for binary reader/writer/schema evolution plus explicit migration/version review |
| Asset importer/tooling or checked-in resource metadata change | `python -m pytest tools/tests tools/build_test/tests -q` locally, plus the CTest-registered `duct_py_tools_tests` gate in default unit suites |
| Public module dependency change | `archmap check`, include-boundary check, CMake configure/build |

## Anti-Shortcut Rules

- Do not cite stale hardcoded CTest totals as proof of coverage.
- Do not treat skipped GPU/window tests as rendering correctness.
- Do not treat benchmark output as a performance gate without a baseline and threshold.
- Do not call Windows verification a CI gate until GitHub Actions actually runs it.
- Do not hide flaky tests by removing labels or broadening skip conditions.
- Do not allow optional downloaded assets to become required for default configure/build/CTest.
