---
id: testing
layer: 12
title: Testing
status: v0
group: infrastructure
cmake_targets: []
depends_on: [build-system]
standards:
  layer-discipline: implements
  result-error-handling: implements
  stable-guid-identity: n/a
  versioned-persistent-format: n/a
  components-pure-data: n/a
---

# Testing

## 职责

Define the repository testing strategy, naming conventions, CTest integration style, and local/CI
workflow. This doc stays stable and process-oriented. The exact current gates, GPU/window opt-in
semantics, golden image requirements, and perf gate policy live in `testing-gates.md`.

## 依赖

- `15-build-system.md` - CMake presets, target wiring, CTest registration.
- `testing-gates.md` - current and planned validation gates.
- `.github/workflows/ci.yml` - live CI command truth.

## Testing Model

| Test class | Purpose | Default expectation |
|---|---|---|
| Unit | Fast module-level behavior with minimal dependencies. | Runs in local/CI default suites. |
| Integration | Cross-module workflows and tool/runtime boundaries. | Runs when no GPU/window/Vulkan dependency is required. |
| GPU/window integration | Real Vulkan/window rendering smoke and behavior checks. | Opt-in through GPU presets/options. |
| Benchmark | Local performance measurement. | Not a perf gate until baselines/thresholds exist. |
| Golden image | Pixel correctness for rendering. | Planned; requires fixed real GPU runner and artifacts. |

## Current Repo Shape

- Tests are CTest-registered targets. Unit tests may be independent executables or deliberately
  module-bundled GoogleTest executables when build/profile data justifies reducing link and
  post-build cost.
- GoogleTest is the long-term test framework for new and migrated tests.
- Some legacy tests still use hand-written `main()`/`assert()` style during migration; do not use that style for new tests.
- Tests are grouped under `tests/unit/`, `tests/integration/`, `tests/benchmark/`, and optional `tests/data/`.
- GPU/window/Vulkan integration tests are disabled by default unless GPU test options/presets enable them.
- CI currently runs unit tests and non-GPU integration tests through CTest label selection.
- On Windows, GoogleTest executables get runtime DLLs through the CTest launcher PATH. Run them
  through CTest by default; direct exe launch is only guaranteed when configured with
  `DUCT_COPY_TEST_RUNTIME_DLLS=ON`.
- If a legacy or compatibility CTest name must be registered manually for a GoogleTest executable,
  register it with `duct_add_runtime_test(target name)`. Do not use a bare `$<TARGET_FILE:...>`
  `add_test` command on Windows because it bypasses the runtime DLL launcher.

Avoid hardcoding total CTest counts in this file. Counts drift as modules are added. Use CTest output,
`testing-gates.md`, or generated build artifacts for exact current numbers.

## Naming And Wiring

| Item | Convention |
|---|---|
| Unit test file | `test_<feature>.cpp` |
| Benchmark file | `bench_<feature>.cpp` |
| Test target | `duct_test_<feature>` |
| Unit bundle target | `duct_test_<module>_<group>` |
| Benchmark target | `duct_bench_<feature>` |
| CTest labels | `unit`, `integration`, `benchmark`, plus optional `gpu`, `window`, `vulkan`, `tools` |

Minimal CMake pattern:

```cmake
duct_add_gtest(duct_test_some_feature
    SOURCES test_some_feature.cpp
    LIBS duct_core
    LABELS "unit;core"
)
```

Rules:

1. Link only the smallest dependency set needed by the test.
2. Unit tests must not require GPU, window, network, downloaded assets, or machine-local paths.
3. Integration tests may skip unavailable optional environments only when the environment is genuinely absent.
4. Missing required shaders/assets/configuration is a failure, not an environment skip.
5. Optional external samples must be opt-in and offline-safe by default.

## Test Topology Policy

Use `tools/build_test/report_test_topology.py` before changing test executable topology:

```powershell
python tools\build_test\report_test_topology.py --root . --min-bundle-targets 4
```

The report is advisory evidence for choosing a bundling pilot; it does not modify CMake or generated
build files. Module-level unit bundles are allowed when they preserve GoogleTest suite/case names,
CTest labels, and failure diagnostics. GPU/window/Vulkan, integration, golden, and benchmark tests
stay isolated by default because process boundaries are part of their failure containment and gate
semantics.

Bundling must not hide global state coupling or change gate intent. If a bundle introduces duplicate
symbols, order dependence, or unclear ownership of shared fixtures, split it into smaller module
groups and keep the CTest labels intact.

### Compatibility CTest Names And Developer Aliases

- `duct_test_mesh` is a compatibility CTest name registered with
  `duct_add_runtime_test(duct_test_mesh_resource duct_test_mesh)` so established
  `-R "^duct_test_mesh$"` filters keep matching the mesh resource executable; the GoogleTest
  target itself remains `duct_test_mesh_resource`. The same name is also a build-only aggregate
  target. Keep it until a migration replaces those filters.
- `duct_test_material_golden` registers a hand-written whole-executable CTest entry with the same
  name as its GoogleTest target (`duct_add_runtime_test(duct_test_material_golden
  duct_test_material_golden)`) so exact-name GPU/golden invocations keep working alongside the
  discovered `duct_test_material_golden::...` cases.
- Developer build aliases are not test registrations: `duct_test_resource`, `duct_test_mesh`,
  `duct_test_gpu_upload`, `duct_test_scene_renderer`, `duct_test_render_residency`, `duct_test_rhi`,
  and `duct_benchmarks` are `add_custom_target` aggregates for targeted `cmake --build --target`
  runs.
- Current topology pilots: `duct_test_math` (39 math sources) and the editor_app workspace
  bundles `duct_test_editor_workspace` / `duct_test_editor_app_services`. Other module
  directories (`duct_test_editor_surfaces`, `duct_test_editor_widgets`, `duct_test_dgui`, ...)
  follow the same case/label-preserving rules.
- Binary serialization uses `duct_test_serialization_binary` for reader, writer, and checksum/version
  sources. Build that target and select CTest with `-R "^duct_test_serialization_binary::"`;
  append `BinaryReader\.`, `BinaryWriter\.`, or `ChecksumAndVersion\.` to select one suite.
  Suite/case names and the `unit;persistence` labels are unchanged. Reflection and scene-schema
  tests remain separate.

## Local Verification

Default Windows agent route:

```powershell
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --preset debug-msvc-vcpkg-ninja
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-msvc-vcpkg-ninja
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-msvc-ninja-no-benchmark --output-on-failure
```

GPU validation uses the dedicated `debug-msvc-vcpkg-ninja-gpu` build tree and canonical
`debug-gpu` test preset. NMake presets have been removed.

Docs/tooling-only architecture changes usually require:

```powershell
python -m archmap.cli check
python -m archmap.cli generate
pytest tools/archmap/tests
git diff --check
```

## Test Authoring Rules

- Prefer deterministic inputs and explicit expected outputs.
- Use real temporary directories for VFS/file tests; clean them with RAII-style helpers.
- Mock engine interfaces only at public boundaries; do not mock internals that the test is supposed to verify.
- Keep helper code in headers or local anonymous namespaces unless there is a clear shared-test-library need.
- Tests that validate `Result<T>` paths should check both success/failure and meaningful error category.
- New tests must use GoogleTest assertions; legacy `assert()` tests are migration debt.
- Rendering smoke tests are not pixel correctness. Pixel correctness requires golden image gates.

## What `testing-gates.md` Owns

| Topic | Reason |
|---|---|
| Current CI commands | They drift with presets and workflow edits. |
| GPU/window opt-in rules | They are gate policy, not general testing style. |
| Golden image gates | Need fixed runner, reference artifacts, thresholds, and diff outputs. |
| Performance gates | Need baseline artifacts and non-flaky thresholds before becoming CI gates. |
| Portability gates | Compiler/OS/GPU combinations belong in gate policy. |

## 设计决策

| 决策 | 理由 |
|---|---|
| Unit topology may be bundled by module | Keeps CTest case visibility while reducing executable/link/post-build growth when profile data justifies it. |
| GPU/integration/benchmark isolation by default | Preserves failure containment and opt-in gate semantics for environment-sensitive tests. |
| GoogleTest for new/migrated tests | Provides non-`NDEBUG` assertions, discoverable named cases, and better failure diagnostics without custom local runners. |
| CTest labels | Lets CI/local workflows select unit, integration, GPU, tool, and benchmark subsets. |
| CTest launcher for Windows test DLLs | Keeps GoogleTest discovery/execution working without per-test vcpkg applocal copy cost. |
| Keep exact gates in `testing-gates.md` | Prevents this strategy doc from becoming stale every time counts or CI commands change. |
| GPU tests opt-in by default | Most CI runners do not provide a reliable Vulkan GPU/window environment. |
| Golden image separated from smoke | Rendering correctness needs pixel artifacts and thresholds, not just no-crash tests. |

## 被依赖

- All module docs reference this document for test authoring style.
- `testing-gates.md` defines which verification commands must pass for a given change type.
- `15-build-system.md` owns CMake/CTest infrastructure wiring.
