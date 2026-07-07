# Build/Test Industrialization Plan

> Status: active macro plan
> Scope: local and CI build reliability, clean-build speed, incremental correctness, test topology,
> Windows/Linux gates, and build-time observability
> Language: Chinese
> Created: 2026-06-29

## 0. Implementation progress

- BT-0 implemented: `tools/build_test/profile_build.ps1`, JSON phase output, plan-only mode, targeted build
  support, and tool tests.
- BT-1 partially implemented: incremental-failure capture runbook and conservative
  `tools/build_test/audit_build_graph.py` baseline. No broad header dependency workaround has been added;
  that remains gated on a captured stale-state sample.
- BT-2 implemented: vcpkg implicit applocal is disabled, product/tool/lab executables explicitly
  own runtime DLL copy, and GoogleTest executables use a CTest launcher PATH instead of per-test
  runtime DLL copy/scans by default. Hand-written CTest compatibility entries now use the same
  runtime launcher helper; the `duct_test_mesh` / `duct_test_material_golden` missing `GTest.dll`
  regression was verified fixed by the full `debug-msvc-ninja-no-benchmark` CTest gate.
- BT-3 partially implemented: `tools/build_test/report_test_topology.py` reports CTest/GoogleTest topology and
  module-level unit bundle candidates while excluding GPU/window/integration/benchmark boundaries.
  Actual test executable bundling remains gated on profile evidence and compatibility mapping.
- BT-4 partially implemented: `debug-msvc-vcpkg-ninja` and
  `debug-msvc-ninja-no-benchmark` provide an explicit opt-in MSVC+Ninja fast path. NMake remains the
  stable fallback until repeated clean profiles prove Ninja reliability on developer machines.

## 1. Goal

把 Duct Engine 的构建与测试从"本地能跑但越来越慢"推进到工业化流程：

- 日常开发不依赖 clean rebuild 维持正确性。
- clean build 有可测量、可预测、可追踪的耗时构成。
- Windows 本地不再长期被 NMake 串行构建锁死。
- 测试数量继续增长时，不让 executable/link/post-build 成本线性失控。
- CI 覆盖真实门禁，尤其是当前缺失的 Windows MSVC 非 GPU 构建信号。
- 构建优化必须有证据，不用缓存、PCH、Unity、测试聚合掩盖增量依赖缺陷。

## 2. Non-goals

- 不替换 CMake/vcpkg 为 Bazel、Premake、xmake 或其他构建系统。
- 不把 GPU/window/golden/performance rendering gate 混进本计划；这些由
  `docs/plans/batch-rf-19-ci-golden-performance-gates-spec.md` 继续负责。本计划只提供构建/
  测试基础设施能力。
- 不把 benchmark 默认跑回普通 local/CI gate；benchmark 保持 opt-in。
- 不为了减少 test executable 数量牺牲 CTest case 可见性、label 筛选、失败定位或测试隔离边界。
- 不把 Unity build、compiler cache 或 Ninja 当作增量正确性的替代品。
- 不新增持久 runtime/asset/scene 格式，不改变游戏/编辑器产品行为。

## 3. Current repo facts

以下事实来自当前源码、CMake、文档和只读统计，不从历史计划推断：

- 根 `CMakeLists.txt` 已包含 `DuctPrecompiledHeaders`、`DuctHeaderDependencies`、
  `DuctRuntimeDlls`、`DuctTests`。
- `cmake/DuctPrecompiledHeaders.cmake` 已有实测依据：代表性 TU 约 92% 编译时间花在
  frontend/header parse，并且 PCH 只应用到至少 `DUCT_PCH_MIN_TU=4` 的 target，避免小 target
  反向变慢。
- 根 `CMakeLists.txt` 已有 `DUCT_PLATFORM_ABI_HEADERS`，并对 platform/application consumers
  用 `OBJECT_DEPENDS` 补偿 MSVC/NMake 本地化 `/showIncludes` 依赖扫描问题。这说明仓库已经
  遇到过 stale object / ABI header 依赖问题。
- `cmake/DuctTests.cmake` 中 `duct_add_gtest()` 对每个 test executable 调用
  `duct_copy_runtime_dlls()`，并使用 `gtest_discover_tests(... DISCOVERY_MODE PRE_TEST)`。
- `cmake/DuctRuntimeDlls.cmake` 对 Windows target 添加两个 `POST_BUILD` custom command：
  `$<TARGET_RUNTIME_DLLS>` copy 和 `copy_vcpkg_runtime_dlls.cmake` runtime dependency scan/copy。
- 当前只读统计：
  - `rg "duct_add_gtest" tests -g CMakeLists.txt` = 280 个 GoogleTest target。
  - 其中 `tests/unit` = 238，`tests/integration` = 25，`tests/benchmark` = 17。
  - `engine` 下当前约 615 个 `.h/.cpp`，其中 241 个 `.cpp`。
- `docs/architecture/CODEBASE_REALITY.md` 明确记录：Windows 本地 Ninja 并行构建会被 AV
  进程锁 post-build 文件干扰，导致 all-target 并行构建偶发失败；NMake + watchdog 是当前规避。
- `CMakePresets.json` 里 `debug-vcpkg-nmake` 是 Windows local validation preset；
  `debug-vcpkg` 目前也是 NMake legacy alias；`debug-clangcl-vcpkg` 使用 Ninja + clang-cl +
  lld-link。
- `.github/workflows/ci.yml` 当前只跑 Ubuntu GCC/Clang、ASan/UBSan、TSan 和 benchmark health；
  `docs/architecture/05-infrastructure/testing-gates.md` 也明确 "CI does not currently run
  Windows MSVC"。若 README 表格声称 CI 覆盖 Windows，应视为文档漂移，后续批次修正。

## 4. Real path and state machine

本计划治理的真实路径不是某个局部 helper，而是完整开发与验证路径：

```text
source / CMake / test / tool changes
  -> dependency restore (vcpkg installed tree)
  -> configure preset
  -> build graph generation
  -> compile static libs and executables
  -> link test/product/tool executables
  -> runtime DLL staging or runtime PATH setup
  -> GoogleTest discovery through CTest
  -> CTest execution by label/preset
  -> CI/local gate result and diagnostics
```

状态机：

| State | Hard invariant | Owner |
|---|---|---|
| Dependency restored | vcpkg root/install tree matches preset triplet and does not silently pick arbitrary host packages | `tools/bootstrap_vcpkg.ps1`, `cmake/duct_vcpkg_toolchain.cmake` |
| Configured | CMake graph includes all real sources, generated files, byproducts, labels, and options | root CMake, module `CMakeLists.txt`, `CMakePresets.json` |
| Built | Changed public ABI headers, generated files, resources needed at build time, and linked libs trigger rebuild/relink | CMake target graph and dependency helper modules |
| Runtime-ready | Product/tool executables can find DLLs; tests do not multiply post-build DLL scans unnecessarily | `DuctRuntimeDlls.cmake`, `DuctTests.cmake`, CTest properties |
| Discovered | CTest sees expected GoogleTest cases and zero-test matches are explicit failures in targeted gates | `gtest_discover_tests`, test presets, gate scripts |
| Verified | Local/CI gate reports exact failed layer with logs/artifacts, not "clean and retry" as the normal remedy | `run_with_watchdog`, CI workflows, testing-gates docs |

## 5. Architecture decision

Treat build/test infrastructure as a first-class engine infrastructure subsystem:

- Build graph correctness comes before speed. Any "incremental fail, clean pass" sample is a
  build graph or stale-runtime-state defect until proven otherwise.
- Test topology must remain module-oriented and label-addressable, but the executable target count is
  not sacred. Unit tests may be bundled by module when link/post-build cost dominates.
- Runtime DLL availability must be owned centrally. Product/tool executables may copy DLLs beside the
  executable; test executables should prefer a shared staging directory or CTest environment PATH
  instead of per-target scan/copy.
- Fast paths are explicit presets, not hidden behavior changes. CI/full local gates stay canonical.
- Any cache layer is transparent and invalidatable. Cache hit cannot be used as proof that the
  dependency graph is correct.

This is not a shortcut because it does not replace correctness with speed. It first adds observability
and dependency verification, then removes duplicated post-build work, then reintroduces parallelism and
caches with gates proving equivalence.

## 6. Dependencies and boundaries

- Allowed files/directories for this plan:
  - `CMakeLists.txt`
  - `CMakePresets.json`
  - `cmake/Duct*.cmake`
  - `cmake/copy_vcpkg_runtime_dlls.cmake`
  - `tools/*.ps1`
  - `tools/*.py`
  - `.github/workflows/*.yml`
  - `tests/**/CMakeLists.txt`
  - selected test source files only when bundling requires moving `main()` ownership or resolving duplicate symbols
  - `docs/architecture/05-infrastructure/15-build-system.md`
  - `docs/architecture/05-infrastructure/28-testing.md`
  - `docs/architecture/05-infrastructure/testing-gates.md`
  - `docs/engineering/local-windows-setup.md`
  - `README.md`
- Forbidden:
  - Engine runtime APIs, asset/resource/scene persistence contracts, editor product behavior.
  - Adding dependencies from production code to `labs`.
  - Silently broadening CTest skips or removing labels to make gates pass.
  - Making Windows Defender/AV exclusions the only fix. They may be documented as optional local
    acceleration, not as a correctness dependency.

## 7. Implementation batches

### Batch BT-0: Build and test observability baseline

Purpose: measure before changing behavior.

Tasks:

1. Add a PowerShell profiling wrapper, suggested path `tools/build_test/profile_build.ps1`.
2. The wrapper records elapsed time and exit code for:
   - dependency bootstrap check
   - configure
   - full build
   - targeted build
   - `ctest -N`
   - selected CTest execution
3. The wrapper must write machine-readable output under `build/build-profile/`, for example JSON
   plus a text summary. It must not write into source-controlled directories unless explicitly asked.
4. Add optional parsing of CMake/Ninja/NMake output only when it is robust; do not depend on localized
   compiler text for correctness.
5. Document how to run a baseline without deleting build trees and how to run a clean baseline.

Acceptance:

```powershell
.\tools\build_test\profile_build.ps1 -Preset debug-vcpkg-nmake -NoClean
.\tools\build_test\profile_build.ps1 -Preset debug-vcpkg-nmake -CleanBuildTree
```

Expected evidence:

- JSON contains configure/build/ctest-discovery/test elapsed times.
- Failure exits non-zero and points to the failed phase.
- No source files or docs are generated by the profiling run.

Stop conditions:

- If profiling itself adds enough overhead to distort normal builds, keep it opt-in and document the overhead.
- If a phase cannot be measured reliably under both NMake and Ninja, split the metric instead of guessing.

### Batch BT-1: Incremental correctness audit and guardrails

Purpose: reduce the need for clean builds by making stale state detectable.

Tasks:

1. Add a runbook section describing how to capture an "incremental fail, clean pass" sample:
   changed files, preset, target, failing test, crash/error, and clean rebuild result.
2. Add a build graph audit script, suggested path `tools/build_test/audit_build_graph.py`, that reports:
   - generated files in source or build tree with no obvious CMake `BYPRODUCTS`/`OUTPUT` anchor,
   - custom commands touching source-tree generated files,
   - test targets missing labels,
   - target names referenced in docs/plans that are not registered by CMake when a build tree exists.
3. Extend `DuctHeaderDependencies.cmake` only for proven dependency-scan holes. Do not broadly add
   every header as `OBJECT_DEPENDS`.
4. Audit current generated-resource tools such as UI icon atlas and shader validation outputs; confirm
   checked-in generated files have a `--check` path and generated build-tree files have proper CMake
   dependencies.
5. Add targeted reproduction tests only when a stale-state class can be reduced to a deterministic
   configure/build/test sequence.

Acceptance:

```powershell
python tools\build_test\audit_build_graph.py --root .
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --preset debug-vcpkg-nmake
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-vcpkg-nmake --target <audited-target>
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-nmake-no-benchmark --output-on-failure -R "<audited-test>"
```

Expected evidence:

- The audit script has deterministic output and exits non-zero only for real policy violations.
- Any new explicit dependency names the exact unreliable scanner/toolchain path it compensates for.

Stop conditions:

- If an incremental failure points to undefined behavior in engine code rather than build graph state,
  stop treating that sample as a build-system defect and move it to ordinary debugging.
- If a proposed dependency workaround would force near-global rebuilds on ordinary header edits, do not
  land it without a narrower target-specific proof.

### Batch BT-2: Runtime DLL staging and post-build de-amplification

Purpose: remove the likely Windows AV/Ninja amplification point: 280 test executables each scanning
and copying runtime DLLs after link.

Tasks:

1. Split `duct_copy_runtime_dlls(target)` policy into product/tool copy and test runtime environment.
2. Keep product executables and user-facing tools able to run directly from their output directory.
   Current known product/tool paths include `duct_runtime`, `duct_editor`, and `duct_asset_importer`.
3. For test executables, prefer one of these designs after measuring:
   - shared vcpkg runtime staging directory under `${CMAKE_BINARY_DIR}/test-runtime-dlls`, added to
     CTest `ENVIRONMENT_MODIFICATION` or `ENVIRONMENT PATH=...`;
   - or one custom target that stages DLLs once before CTest, with tests inheriting PATH.
4. Preserve `gtest_discover_tests(... DISCOVERY_MODE PRE_TEST)`. Discovery must also see the test
   runtime PATH, otherwise discovery can fail before test execution.
5. Add an option only if needed, for example `DUCT_COPY_TEST_RUNTIME_DLLS`, defaulting to the new
   staged behavior after it is proven.
6. Document the policy in build-system and testing docs.

Acceptance:

```powershell
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --preset debug-vcpkg-nmake
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-vcpkg-nmake --target duct_test_vec3
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-nmake-no-benchmark --output-on-failure -R "^duct_test_vec3"
.\build\debug-nmake\tools\asset_importer\duct_asset_importer.exe --help
```

Expected evidence:

- Product/tool executables still launch without missing DLL popups.
- Test executables no longer each run the full vcpkg runtime dependency scan/copy path.
- `ctest -N` and actual CTest execution both work.

Stop conditions:

- If CTest discovery cannot inherit the runtime environment reliably, do not land a test-only PATH
  design until discovery is fixed.
- If any test intentionally validates direct exe launch outside CTest, keep a narrow copy path for that
  target and document why.

### Batch BT-3: Unit test topology and link-cost reduction

Purpose: keep 2000+ and future test cases visible while reducing executable/link/post-build count.

Tasks:

1. Use BT-0 data to rank test targets by clean link time and post-build time.
2. Keep GPU/window/integration/benchmark tests as independent executables unless data proves a safer
   grouping.
3. For unit tests, introduce module-level bundles where appropriate. Candidate first modules:
   - `tests/unit/math` -> one or a small number of `duct_test_math_*` bundles.
   - `tests/unit/core` -> grouped by memory/log/config/io/reflection if one bundle is too broad.
   - `tests/unit/rendering` -> group only low-level non-GPU tests; keep D3D12/Vulkan-specific tests
     independently addressable if required by rendering plans.
4. Preserve CTest case names through GoogleTest suites. CTest may lose exact old executable names only
   after all docs/plans/gates that reference them are updated or mapped.
5. Add a helper only if it removes real duplication. A possible helper is `duct_add_gtest_bundle()`,
   but it must remain a thin CMake convenience around existing `duct_add_gtest()` semantics, not a
   second test framework.
6. Update docs that currently say "one executable per test file" to the new policy:
   - unit tests may be module-bundled for build efficiency;
   - integration/GPU/benchmark tests remain isolated by default;
   - labels and CTest-discovered case visibility are mandatory.

Current implementation note:

- `tools/build_test/report_test_topology.py --root . --min-bundle-targets 4` is the first BT-3 artifact. It
  reports current target topology and candidate unit directories before any CMake target renaming.
- The first real bundling patch must be preceded by a BT-0 profile showing link/post-build cost for
  the selected module and a compatibility review for any docs/plans/gates that reference old target
  names.

Acceptance:

```powershell
python tools\build_test\report_test_topology.py --root . --min-bundle-targets 4
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --preset debug-vcpkg-nmake
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-vcpkg-nmake --target <new-bundled-target>
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest -N --preset debug-nmake-no-benchmark -R "<new-bundled-target-or-case-prefix>"
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-nmake-no-benchmark --output-on-failure -L unit
```

Expected evidence:

- `ctest -N` count does not unexpectedly drop except for intentional executable-name changes while
  preserving GoogleTest case coverage.
- Build profile shows fewer link/post-build steps and reduced clean build time.
- Failure output still identifies the failing GoogleTest suite/case.

Stop conditions:

- If bundling creates duplicate symbols, shared global state, or order dependence, split the bundle.
- If a rendering plan requires exact target names, update that plan or keep a compatibility target
  until the plan sequence is revised.

### Batch BT-4: Restore a fast Windows parallel path

Purpose: make Windows local full builds fast again after post-build amplification is reduced.

Tasks:

1. Re-measure Ninja after BT-2, because the known AV/Ninja issue may be post-build-copy dominated.
2. Decide whether to:
   - restore a clearly named MSVC+Ninja+vcpkg preset, or
   - make `debug-vcpkg` a true Ninja preset again and keep `debug-vcpkg-nmake` as fallback.
3. Keep `debug-vcpkg-nmake` available as a stable fallback until Ninja is proven across machines.
4. Compare `cl+link`, `clang-cl+lld-link`, and NMake on the same clean and incremental scenarios.
5. Document recommended usage:
   - inner loop: fast parallel preset.
   - fallback/local agent: NMake.
   - CI: explicit Windows MSVC preset.

Acceptance:

```powershell
.\tools\build_test\profile_build.ps1 -Preset debug-msvc-vcpkg-ninja -CleanBuildTree
.\tools\build_test\profile_build.ps1 -Preset debug-vcpkg-nmake -CleanBuildTree
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-msvc-ninja-no-benchmark --output-on-failure -L unit
```

Expected evidence:

- Fast preset is measurably faster than NMake on clean build.
- No missing DLL or AV-lock failures appear in repeated runs.
- Docs state fallback path clearly.

Stop conditions:

- If Ninja still fails due to AV locks after BT-2, keep NMake as default and document the exact remaining
  lock target/process evidence.
- If clang-cl/lld-link exposes compiler differences, treat them as compiler-sensitivity findings, not
  as reasons to hide the preset.

### Batch BT-5: Compiler and dependency cache layer

Purpose: reduce clean rebuild waste after correctness and runtime staging are stable.

Tasks:

1. Add optional compiler launcher support for `sccache` on Windows/Linux and `ccache` on Linux if
   available. Prefer presets or tool scripts over global hidden environment requirements.
2. Add a cache diagnostic command that prints whether the compiler launcher is active.
3. Add vcpkg binary cache guidance and, if feasible, script-managed defaults that stay under documented
   local/cache paths.
4. Add CI cache configuration only after local cache behavior is deterministic.
5. Ensure cache can be disabled with a documented preset or cache variable.

Acceptance:

```powershell
.\tools\build_test\profile_build.ps1 -Preset <cached-preset> -CleanBuildTree
.\tools\build_test\profile_build.ps1 -Preset <cached-preset> -CleanBuildTree
```

Expected evidence:

- Second clean build shows cache hits and shorter compile time.
- Disabling cache returns to normal behavior.
- Cache miss/failure does not silently change compiler or linker.

Stop conditions:

- If a compiler launcher changes diagnostics, debug info, or object compatibility, keep it opt-in.
- If vcpkg binary cache requires credentials or host-specific state, document it as local acceleration,
  not a required build contract.

### Batch BT-6: Windows CI and gate documentation closure

Purpose: stop relying on one local Windows machine as the only MSVC signal.

Tasks:

1. Add GitHub Actions Windows MSVC non-GPU job, or document why project budget requires a self-hosted
   runner first.
2. The Windows job should configure/build/test using the chosen stable preset. If GitHub-hosted runners
   cannot support repo-local vcpkg cost, add cache first or narrow the first gate to a targeted target
   set, then expand.
3. Keep Linux GCC/Clang/sanitizer jobs unchanged except for cache and docs updates.
4. Update `testing-gates.md`, `15-build-system.md`, `28-testing.md`, `local-windows-setup.md`, and
   README so they agree on:
   - Windows local fast path.
   - Windows local fallback path.
   - CI truth.
   - benchmark opt-in.
   - GPU/window opt-in.
5. Add `--no-tests=error` to targeted CI/local scripted gates where zero-test matches would be a false
   pass.

Acceptance:

```powershell
git diff --check
python tools\check_include_boundaries.py --root .
```

CI acceptance:

- Windows job configures, builds, and runs unit/non-GPU integration or the explicitly scoped first
  target set.
- Testing docs no longer claim a gate that `.github/workflows/ci.yml` does not run.

Stop conditions:

- If Windows hosted CI time is excessive before BT-2/BT-5, do not add a permanently flaky required job.
  Add a non-required exploratory workflow or self-hosted plan, then revisit.

### Batch BT-7: Long-term header and target hygiene

Purpose: keep compile time from regressing as engine code grows.

Tasks:

1. Use BT-0 data to identify top expensive TUs and broadest public headers.
2. Add include hygiene rules to build-system/testing docs:
   - public headers self-contained;
   - no volatile project headers in shared PCH;
   - no heavy third-party headers in public contracts unless required;
   - prefer forward declarations where ownership/ABI allows.
3. Add an opt-in include-time audit path using compiler-supported time trace or `/Bt+` only if it is
   reliable on the chosen toolchain.
4. Review PCH contents after each major module wave. Do not expand PCH without measured benefit.
5. Consider target splits only when evidence shows a target dominates incremental rebuilds; avoid
   fragmenting modules into tiny static libraries that increase PCH/link overhead.

Acceptance:

```powershell
.\tools\build_test\profile_build.ps1 -Preset <recommended-local-preset> -NoClean
```

Expected evidence:

- Build profile records top offenders or points to generated compiler traces.
- Any PCH/header/target change has before/after numbers.

Stop conditions:

- If a proposed split only improves one measurement while making dependencies harder to reason about,
  reject it until there is a clearer owner boundary.

## 8. Data and artifacts

- Build profiles are generated artifacts under `build/build-profile/`.
- CI artifacts may include build profile JSON, selected logs, and benchmark trend artifacts.
- No generated profile data is committed by default.
- Reference baselines, if later needed for build-time thresholds, belong under `docs/reference/`.
  This plan does not make build time a hard performance gate until runner hardware and thresholds are
  stable.

## 9. Error handling and logging

- Scripts must fail non-zero on failed command phases.
- Missing tools should produce actionable messages: tool name, searched path, suggested setup command.
- Requested gates must not silently skip. GPU/window/benchmark remain opt-in, but once selected they
  must either run, fail visibly, or report a documented environment blocker.
- Targeted CTest commands in scripts should use `--no-tests=error` when the intent is an exact gate.
- Build profile output must record command, preset, working directory, elapsed time, and exit code.

## 10. Verification strategy

Docs-only changes to this plan:

```powershell
git diff --check
```

Build/test infrastructure code changes:

```powershell
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --preset debug-vcpkg-nmake
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-vcpkg-nmake
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-nmake-no-benchmark --output-on-failure --no-tests=error
```

When CMake presets or test registration changes:

```powershell
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest -N --preset debug-nmake-no-benchmark --no-tests=error
```

When public module dependencies or architecture docs change:

```powershell
archmap check
archmap generate
archmap check --generated
pytest tools/archmap/tests
python tools\check_include_boundaries.py --root .
git diff --check
```

When Windows fast path is changed:

```powershell
.\tools\build_test\profile_build.ps1 -Preset debug-vcpkg-nmake -CleanBuildTree
.\tools\build_test\profile_build.ps1 -Preset <windows-fast-preset> -CleanBuildTree
```

## 11. Documentation updates

Update docs in the same PR that changes behavior:

- `docs/architecture/05-infrastructure/15-build-system.md` for preset, PCH, DLL staging, cache, and
  build-system design decisions.
- `docs/architecture/05-infrastructure/28-testing.md` for test topology policy.
- `docs/architecture/05-infrastructure/testing-gates.md` for current local/CI gates.
- `docs/engineering/local-windows-setup.md` for daily Windows workflow.
- `README.md` for high-level commands and CI truth.
- `AGENTS.md` only if default agent commands change.

Architecture front-matter changes require the full archmap flow. Plain `docs/plans/**` edits do not.

## 12. Commit and PR slicing

Recommended slices:

1. `docs(build): plan build and test industrialization`
2. `build(tools): add build profile baseline script`
3. `build(test): centralize test runtime dll staging`
4. `test(cmake): bundle first unit test module`
5. `build(windows): restore measured parallel preset`
6. `build(cache): add optional compiler and vcpkg cache support`
7. `ci(windows): add non-gpu msvc gate`
8. `docs(build): close build and testing gate documentation`

Each code PR should include before/after build profile evidence when it claims speed improvement.

## 13. Risks

- Reducing test executable count can hide process-global state coupling if bundles are too broad.
- Reintroducing Ninja before reducing post-build DLL work may reproduce AV lock failures.
- Compiler cache can mask missing dependency edges if used before BT-1 evidence.
- Windows hosted CI may be too slow without cache or vcpkg binary reuse.
- Existing rendering plans may reference target names that test bundling wants to retire.

## 14. Open questions

- Should Windows Defender/AV exclusions be documented as optional local acceleration for `build/**`, or
  should the project avoid relying on them entirely?
- What is the acceptable local clean-build budget on the primary Windows machine after BT-2 and BT-5:
  10 minutes, 15 minutes, or another threshold?
- Is GitHub-hosted Windows CI acceptable for this repository's dependency/build cost, or should Windows
  CI be self-hosted?
- Which module should be the first unit-test bundling pilot: `math`, `core`, or `rendering`?
