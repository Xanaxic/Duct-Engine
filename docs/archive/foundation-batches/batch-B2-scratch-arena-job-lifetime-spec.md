<!-- markdownlint-configure-file {"MD024": false, "MD031": false, "MD032": false, "MD036": false, "MD040": false, "MD060": false} -->

# Batch B2 — Scratch / Arena allocator + job lifetime contract

> 文档性质:可分发给次级模型执行的任务计划(execution spec)。
> 创建日期:2026-06-13
> 上游路线图:`docs/plans/core-foundation-and-benchmark-batch-breakdown.md`(本 spec 是其 B2)。
> **硬前置:B1 + A2 已验收。** B1 提供 domain/record;A2 提供 benchmark gate。
>
> 本批次目标:让 `JobContext::scratchAllocator` 从“永远指向 default allocator 的占位字段”变成真正的
> per-worker/per-job scratch arena。scratch 生命周期必须短、显式、可测试,不得跨 job/frame 保存。

---

## 0. 当前事实

- `engine/jobs/job_types.h` 已有 `JobContext { workerIndex, scratchAllocator }`。
- `engine/jobs/job_system.cpp` 当前 `scratchAllocator_ = &memory::GetDefaultAllocator()`。
- `MakeContext()` 把同一个 default allocator 注入每个 job。
- `job-system.md` 明确 v0 尚无 per-worker linear allocator。

---

## 1. 范围

### 1.1 范围内

- 新增 core memory scratch/arena:
  - `engine/core/memory/scratch_allocator.h`
  - `engine/core/memory/scratch_allocator.cpp`
  - 可选 `scratch_scope.h` if scope type is header-only.
- 修改 jobs:
  - `engine/jobs/job_system.cpp`
  - `engine/jobs/job_system.h` if config surface changes.
  - `engine/jobs/job_types.h` only if `JobContext` needs stronger type.
- CMake:
  - `engine/core/CMakeLists.txt`
  - `engine/jobs/CMakeLists.txt` if sources change.
- Tests:
  - `tests/unit/core/test_scratch_allocator.cpp`
  - extend `tests/unit/jobs/job_system_test.cpp`
  - extend `tests/unit/jobs/parallel_for_test.cpp`
- Benchmark:
  - `tests/benchmark/core/memory/bench_scratch_allocator.cpp`
  - target:`duct_bench_core_memory_scratch_allocator`
  - update `tests/benchmark/CMakeLists.txt` / `tests/benchmark/core/CMakeLists.txt` /
    `tests/benchmark/core/memory/CMakeLists.txt` so the target is reachable from
    `release-benchmark`.
- Docs:
  - `docs/architecture/01-core/foundation-lifetime.md`
  - `docs/architecture/01-core/job-system.md`
  - `docs/architecture/01-core/threading-model.md` if worker lifetime wording changes.

### 1.2 范围外

- 不 implement ECS scheduler integration。
- 不 let scratch memory escape job callback。
- 不 use TLS/global hidden arena that bypasses JobContext。
- 不 silently fallback to default allocator when scratch is exhausted。
- 不 change JobSystem substrate.

---

## 2. Contract

### 2.1 Scratch lifetime

- Scratch allocations are valid only during the current job callback or current `ParallelFor` chunk callback.
- Nested scratch scopes may be used inside one job on the same worker.
- End of job/chunk resets scratch to its pre-job mark.
- Saving scratch pointers into persistent state, other jobs, ECS components, resources, or async callbacks is illegal.

### 2.2 Exhaustion policy

- Scratch capacity overflow is Fatal in core allocator terms unless a recoverable policy is explicitly designed.
- No silent default allocator fallback.
- Debug/Development should record high-water mark.

### 2.3 Ownership

- JobSystem owns worker scratch arenas when initialized.
- Single-thread mode still provides a valid scratch allocator, owned by the JobSystem instance.
- `JobContext::scratchAllocator` is borrowed; job code never deletes it.
- Shutdown destroys arenas after all accepted jobs drain.

### 2.4 Domain

- Scratch allocations use `AllocationDomain::Frame` or a specific `Scratch` domain if B1 added one.
- If B1 did not define `Scratch`, do not invent a new domain inside B2 without updating B0/B1 docs.

---

## 3. Implementation steps

1. Implement `ScratchAllocator` as arena/linear style allocator with marks.
2. Implement `ScratchScope` RAII mark/reset if useful:
   - constructor saves mark.
   - destructor resets to mark.
   - destructor no-throw.
3. Add per-worker arena storage to `JobSystem::Impl`.
4. Initialize arenas in `JobSystem::Initialize()` based on worker count.
5. In `MakeContext(workerIndex)`, provide that worker's scratch allocator.
6. Wrap job body execution:
   - save mark before callback.
   - restore after callback even on caught exception.
7. Poison freed/reset scratch memory in Debug/Development if practical.
8. Update docs.
9. Add tests and benchmark.

---

## 4. Tests

Core scratch tests:

- allocate/reset releases used bytes.
- nested scopes restore to correct marks.
- alignment obeyed.
- overflow policy is fatal/explicit.
- high-water mark tracked.
- debug poison path if implemented.

Jobs tests:

- regular `Submit` receives non-default scratch allocator.
- `ParallelFor` chunks receive worker-local scratch allocator.
- single-thread mode receives valid scratch allocator.
- allocations made in one job are reset before next job on same worker.
- exception in job still restores scratch mark.
- scratch pointer is not valid after job; test via debug poison or explicit invalidation if available.

---

## 5. Benchmark

Target:

```text
duct_bench_core_memory_scratch_allocator
```

Cases:

- small transient allocation with scope reset.
- nested scope reset.
- large transient allocation.
- per-worker contention comparison vs default allocator.
- job callback scratch allocation in `ParallelFor`.

CMake wiring:

- Keep this target under `tests/benchmark/core/memory/`, not `tests/benchmark/math/`.
- Ensure `tests/benchmark/CMakeLists.txt` includes `add_subdirectory(core)`.
- Ensure `tests/benchmark/core/CMakeLists.txt` includes `add_subdirectory(memory)`.
- The leaf `tests/benchmark/core/memory/CMakeLists.txt` must define `_BENCH_OUT_DIR
  "${CMAKE_BINARY_DIR}/benchmark-results"` before any new `duct_add_gtest(...)` target that
  uses A1 JSON output, and `unset(_BENCH_OUT_DIR)` after the target block.

---

## 6. Documentation

Update `job-system.md`:

- current state no longer says scratch uses default allocator.
- scratch lifetime rules.
- workerIndex/scratch mapping.
- shutdown ordering.

Update `foundation-lifetime.md`:

- scratch is frame/job-local.
- scratch allocations may not escape owner callback.

---

## 7. Validation

```powershell
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --preset debug-vcpkg-nmake
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-vcpkg-nmake
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-nmake-no-benchmark --output-on-failure -R "duct_test_scratch_allocator|duct_test_jobs_job_system|duct_test_jobs_parallel_for|duct_test_jobs_shutdown"

.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --preset release-vcpkg-nmake
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset release-vcpkg-nmake --target duct_bench_core_memory_scratch_allocator
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset release-benchmark --output-on-failure -R duct_bench_core_memory_scratch_allocator
python tools/benchmark/collect_results.py --input-dir build/release-nmake/benchmark-results --output build/release-nmake/benchmark-results.json
python tools/benchmark/compare_results.py --gate --results build/release-nmake/benchmark-results.json --baseline-dir docs/reference/benchmark/baselines
```

---

## 8. Stop conditions

Stop and report if:

- B1 domain/reporting is not available.
- scratch capacity/config needs Application-level config not defined in current docs.
- JobSystem cannot restore scratch after exception without broad execution rewrite.
- tests cannot distinguish default allocator from scratch allocator.

---

## 9. DoD

- [ ] `JobContext::scratchAllocator` points to real scratch arena.
- [ ] scratch lifetime is job/chunk-local and tested.
- [ ] no default allocator fallback on exhaustion.
- [ ] docs updated from v0 placeholder to implemented subset.
- [ ] unit tests and benchmark added.
- [ ] A2 benchmark gate passes or explicit baseline update is reviewed.
