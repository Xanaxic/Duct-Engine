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

GitHub Actions are manual-only for the current solo-maintainer private repository. `git push`,
including a push to a branch with an open pull request, does not start a workflow. A deliberately
dispatched `CI` run executes cheap preflight checks first, then Linux GCC, then Clang ASan+UBSan only
after GCC succeeds. Manual `CI` dispatch is fail-closed and runs the C++ gates; it does not infer a
documentation-only exemption from an unavailable pull-request diff.
Hosted Linux jobs use the explicit `ubuntu-24.04` runner contract. Both the vcpkg tool checkout and
the manifest builtin registry baseline use the commit in `cmake/vcpkg-version.txt`, and external
GitHub Actions are pinned to immutable commit SHAs.

Code batches may still use short-lived branches and pull requests for history and review, but remote
validation runs only when the maintainer explicitly selects **Run workflow**. `CI / Required` is the
aggregate result inside that manual run; it is neither an automatic merge gate nor a claim that the
current GitHub plan enforces branch protection. Local gates are the normal pre-push evidence, while
manual hosted CI is reserved for deliberate Linux/sanitizer verification. Automatic pull-request
and `push: main` triggers can be restored later if the repository plan, budget, or collaboration
model changes.

This repository has no registered GitHub GPU runner. A manually dispatched CI run can therefore
record that fresh local GPU evidence is needed, but it does not queue or fail on an unavailable
runner. The
strict Windows GPU and fixed-runner performance workflows are manual-only and become executable
only when compatible self-hosted runners are explicitly registered.

| Gate | Source | Current behavior |
|---|---|---|
| Manual CI preflight | `.github/workflows/ci.yml` | installs the pinned `clang-format` and `tools/archmap[test]`; validates ArchMap and fixtures; runs include/build-graph/error-policy checks plus `tools/tests` and `tools/build_test/tests` before any C++ runner is allocated |
| clang-format version | `.github/workflows/ci.yml`, `tools/clang-format-version.txt`, `tools/check_clang_format.py` | preflight installs `clang-format==22.1.4` and fails if `clang-format --version` does not match the pin. Whole-tree `--dry-run --Werror` is the local command (`python tools/check_clang_format.py --root .`) and is not fail-closed in hosted CI until remaining unformatted files are normalized |
| Linux GCC | `.github/workflows/ci.yml`, `CMakePresets.json` | mandatory within a manual `CI` run; configures/builds with `linux-gcc-vcpkg-env`, then runs unit + non-GPU integration tests |
| ASan+UBSan | `.github/workflows/ci.yml`, `CMakePresets.json` | mandatory within a manual `CI` run after GCC succeeds; supplies Clang compiler and sanitizer coverage |
| Linux Clang Debug | `.github/workflows/ci-deep.yml`, `CMakePresets.json` | explicit deep-audit input; normal `linux-clang-vcpkg-env` build with unit + non-GPU integration tests |
| TSan | `.github/workflows/ci-deep.yml`, `CMakePresets.json` | explicit deep-audit input running `linux-clang-tsan`; it never starts from a push |
| Benchmark health | `.github/workflows/ci-deep.yml`, `tests/CMakeLists.txt`, `tests/benchmark/CMakeLists.txt` | benchmark targets are excluded from default builds; the explicit deep-audit input builds the `duct_benchmarks` aggregate target, runs the benchmark preset, and records trend-only artifacts |
| Include/build-graph/error-policy boundaries | `.github/workflows/ci.yml`, `tools/*` | preflight failure before hosted C++ compilation |
| Unit tests | `.github/workflows/ci.yml` | `ctest -L unit --output-on-failure` |
| Python tools/resource artifact tests | `.github/workflows/ci.yml`, `tests/CMakeLists.txt`, `tools/tests`, `tools/build_test/tests` | run once directly in preflight for early failure; `duct_py_tools_tests` remains available to local CTest with labels `unit;tools`, while hosted compiler jobs exclude the `tools` label |
| Non-GPU integration | `.github/workflows/ci.yml` | `ctest -L integration -LE "gpu|window|vulkan" --output-on-failure` |
| GPU evidence planning | `.github/workflows/ci.yml`, `tools/ci/classify_changed_paths.py` | a manual `CI` run emits a non-blocking summary when fresh local GPU evidence is advised |
| Strict GPU rendering | `.github/workflows/gpu-rendering.yml`, `tools/ci/run_gpu_rendering_gate.py`, `tools/ci/rendering_gpu_gate_manifest.json` | isolated workflow dispatch on a future registered Windows GPU runner; it does not fan out hosted Linux jobs |
| Fixed-runner performance gate | `.github/workflows/benchmark-performance.yml`, `tools/benchmark/*` | isolated workflow dispatch on a fixed baseline runner; builds `duct_benchmarks`, runs `release-benchmark`, aggregates results, and compares with `compare_results.py --gate` |

Hosted Ubuntu CI does not run Windows MSVC, Windows clang-cl, GPU/window tests, golden image tests,
or performance thresholds. GPU correctness is a local certification result unless a compatible
self-hosted runner is deliberately registered; hard performance gates remain fixed-runner-only.
Superseded manual runs for the same ref are cancelled, hosted compiler caches are isolated by
compiler/configuration, vcpkg source downloads are shared by dependency identity, vcpkg binary
caches are isolated by compiler/configuration, and each expensive job has an explicit timeout.

Hosted Linux dependency provisioning follows an explicit lifecycle:

1. `setup-linux-build` restores the vcpkg source-download cache, compiler/configuration-specific
   vcpkg binary cache, and ccache.
2. CMake configure runs through `tools/ci/run_cmake_configure_with_retry.py`. The wrapper retries
   once on the same runner only when the captured vcpkg diagnostics prove a transient HTTP, DNS,
   connection, or timeout failure. Deterministic CMake and dependency build failures are not retried.
3. `save-linux-build-cache` runs with `always()` after compiler-cache reporting. A configure, build,
   or test failure therefore preserves completed downloads, valid vcpkg binary archives, and
   compiler outputs under their content/configuration keys instead of forcing the next run to start
   cold. An exact cache hit is never overwritten.

These caches are dependency/compiler acceleration state, not uploaded CMake build trees or product
artifacts. GitHub cache eviction and job cancellation can still remove or prevent cache state, so a
cache hit is an optimization rather than correctness evidence.

## Current Local Gates

Windows local verification uses MSVC + Ninja first and clang-cl + Ninja only as the
compiler-sensitivity fallback after the MSVC path actually fails or stalls in the current session.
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

NMake presets have been removed. A local MSVC/Ninja issue must be diagnosed or cross-checked with
clang-cl/Ninja; it must not be bypassed with an ad-hoc serial generator.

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

Sanitizer runs are headless: the generated script exports `SDL_VIDEODRIVER=dummy`, so the SDL3 X11
backend cannot contribute third-party libX11 globals to LSan (C2). No SDL X11 suppressions are
added, and portability runs keep the normal video driver.

Every phase in the generated script - configure, build, shader validation, include boundaries,
build-graph audit, unit tests, and non-GPU integration tests - is captured through a stage runner.
Each stage prints `[wsl-linux] stage start/pass/FAIL`; if configure or build fails, the later
build-dependent stages report `SKIP` instead of running, and the closing
`[wsl-linux] stage summary` block lists every stage result. The script exits non-zero
when any stage failed; both ctest stages keep `--no-tests=error`, so an empty test selection is a
failure rather than a pass.

## GPU And Window Gates

GPU/window rendering tests have two modes:

- Local exploratory mode: opt-in through the GPU presets below.
- Local strict certification mode: required evidence when rendering correctness is claimed.
- Manual self-hosted mode: available only through explicit workflow dispatch after a compatible
  runner has been registered.

- Configure with `DUCT_ENABLE_GPU_TESTS=ON` through `debug-msvc-vcpkg-ninja-gpu` or
  `debug-clangcl-vcpkg-gpu`.
- Run with `ctest --preset debug-gpu --output-on-failure` or
  `ctest --preset debug-clangcl-gpu --output-on-failure`.
- These tests require a GPU-capable backend or equivalent adapter plus a window/display environment.

Strict certification uses `debug-msvc-vcpkg-ninja-gpu-assets`, builds `duct_fetch_gltf_samples` through
`debug-msvc-vcpkg-ninja-gpu`, then runs
`tools/ci/run_gpu_rendering_gate.py --preset debug-gpu --manifest tools/ci/rendering_gpu_gate_manifest.json --strict-no-skips`.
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

Required validation workloads use `ValidationPolicy::Required`, not a configuration bool as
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
`debug-msvc-ninja-no-benchmark`). They are an explicit opt-in gate, analogous to GPU tests. The
four benchmark-related presets are:

| Preset | configurePreset | Purpose |
|---|---|---|
| `debug-no-benchmark` | `debug` | Default general test flow — excludes benchmark label |
| `debug-msvc-ninja-no-benchmark` | `debug-msvc-vcpkg-ninja` | Canonical Windows local gate — excludes benchmark label |
| `debug-benchmark` | `debug-msvc-vcpkg-ninja` | Opt-in: run benchmarks in Debug (developer diagnostics) |
| `release-benchmark` | `release-msvc-vcpkg-ninja` | Opt-in: local performance gate (Release, baseline machine) |

Running benchmarks (opt-in):

```powershell
# Debug benchmark run (developer diagnostics)
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-benchmark --output-on-failure
# Release performance gate (local baseline machine, Ryzen 7700 / MSVC)
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset release-benchmark --output-on-failure
```

The `release-msvc-vcpkg-ninja` configurePreset and buildPreset reuse the local vcpkg tree at
`build/debug/vcpkg_installed` (same triplet `x64-windows`). binaryDir is
`build/release-msvc-ninja`.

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

Benchmark isolation from the default test flow is complete (A0): the four benchmark-related presets
(`debug-no-benchmark`, `debug-msvc-ninja-no-benchmark`, `debug-benchmark`,
`release-benchmark`) are declared in `CMakePresets.json`; the default local gate uses
`debug-msvc-ninja-no-benchmark`.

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
| Rendering RHI/Vulkan/GPU upload/window/shader/resource residency change | targeted rendering unit tests, non-GPU integration, and a fresh local strict GPU rendering result when rendering correctness is claimed; a manual hosted CI run can record this evidence requirement but cannot execute it |
| Serialization/persistent format change | unit tests for binary reader/writer/schema evolution plus explicit migration/version review |
| Asset importer/tooling or checked-in resource metadata change | `python -m pytest tools/tests tools/build_test/tests -q` locally, plus the CTest-registered `duct_py_tools_tests` gate in default unit suites |
| Public module dependency change | `archmap check`, include-boundary check, CMake configure/build |

## Anti-Shortcut Rules

- Do not cite stale hardcoded CTest totals as proof of coverage.
- Do not treat skipped GPU/window tests as rendering correctness.
- Do not treat the absence or skip of a remote GPU job as rendering correctness evidence.
- If a self-hosted GPU workflow is explicitly dispatched, its runner must have GPU/window/Vulkan/D3D12 capability and the strict job must pass.
- Do not treat benchmark output as a performance gate without a baseline and threshold.
- Do not call Windows verification a CI gate until GitHub Actions actually runs it.
- Do not hide flaky tests by removing labels or broadening skip conditions.
- Do not allow optional downloaded assets to become required for default configure/build/CTest.
