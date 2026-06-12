<!-- markdownlint-configure-file {"MD024": false, "MD031": false, "MD032": false, "MD036": false, "MD040": false, "MD060": false} -->

# Batch B1 — Memory allocation domain / record / leak report / OOM policy

> 文档性质:可分发给次级模型执行的任务计划(execution spec)。
> 创建日期:2026-06-13
> 上游路线图:`docs/plans/core-foundation-and-benchmark-batch-breakdown.md`(本 spec 是其 B1)。
> **硬前置:B0 + A2 已验收。** B0 提供 memory/lifetime 契约;A2 提供 benchmark gate。
>
> 本批次目标:把 `engine/core/memory` 从 v0 allocator 扩展为带 allocation domain、allocation record、
> leak report、显式 OOM policy 的 core memory contract。实现必须服从 `foundation-lifetime.md`:
> 可失败报告走显式 `ReportLeaks()` / `Shutdown()`;析构 no-fail/no-throw。

---

## 0. 当前事实

- `Allocator` 当前只有 3 个 pure virtual:
  - `Allocate(size, alignment, debugName)`
  - `Free(pointer)`
  - `GetAllocatedSize(pointer)`
- 三个子类 `DefaultAllocator` / `LinearAllocator` / `PoolAllocator` 都直接 override 旧签名。
- 旧调用点很少,但包含 concrete object 调用:
  - `tests/unit/core/test_allocator.cpp`
  - `tests/unit/core/test_allocator_overflow.cpp`
  - `memory.h` 的 `DUCT_NEW`
- 如果派生类只新增 `Allocate(const AllocationDesc&)`,C++ name hiding 会让 concrete old-signature 调用编译失败。
- `DefaultAllocator::Allocate` OOM 当前 `Fatal`;B0 已把 core allocator OOM 固化为 Fatal。
- `debugName` 当前被 allocator 实现忽略;B1 必须让它进入 record,但不能保存悬空 view / 指针。

---

## 1. 范围

### 1.1 范围内

- 新增/修改:
  - `engine/core/memory/allocation_desc.h`
  - `engine/core/memory/allocation_report.h`
  - `engine/core/memory/allocator.h`
  - `engine/core/memory/default_allocator.{h,cpp}`
  - `engine/core/memory/linear_allocator.{h,cpp}`
  - `engine/core/memory/pool_allocator.{h,cpp}`
  - `engine/core/memory/memory.h`
  - `engine/core/CMakeLists.txt`
- 单测:
  - 扩展 `tests/unit/core/test_allocator.cpp`
  - 扩展 `tests/unit/core/test_allocator_overflow.cpp`
  - 新增 `tests/unit/core/test_allocator_report.cpp`
- Benchmark:
  - `tests/benchmark/core/memory/`
  - target 建议:`duct_bench_core_memory_allocator`
  - 若这是第一个 core benchmark,同步创建/更新:
    - `tests/benchmark/CMakeLists.txt` 加 `add_subdirectory(core)`。
    - `tests/benchmark/core/CMakeLists.txt` 加 `add_subdirectory(memory)`。
    - `tests/benchmark/core/memory/CMakeLists.txt` 定义本批 target。
- Docs:
  - `docs/architecture/01-core/02-core-foundation.md`
  - `docs/architecture/01-core/foundation-lifetime.md` only if implementation reveals contract wording drift.

### 1.2 范围外

- 不实现 B8 STL adapter。
- 不实现 B2 scratch arena。
- 不实现 B5 string interner;B1 只要求 static-lifetime debugName。
- 不把 `AllocationDomain` / debugName 写入持久格式。
- 不把 core allocator OOM 改成 silent nullptr 或 recoverable fallback。

---

## 2. Public contract

### 2.1 Allocation domain

```cpp
namespace duct::memory {

enum class AllocationDomain : std::uint8_t {
    General,
    Frame,
    Resource,
    Tool,
    GpuAdjacent,
};

}
```

Rules:

- Domain is runtime diagnostics only; it is not identity and not persistent data.
- `General` is allowed only for genuinely cross-cutting or not-yet-migrated external boundaries.
- Engine-owned call sites must be audited; do not hide everything in `General`.

### 2.2 AllocationDesc

```cpp
struct AllocationDesc {
    std::size_t size = 0;
    std::size_t alignment = 16;
    AllocationDomain domain = AllocationDomain::General;
    std::string_view debugName{}; // static lifetime only in B1
};
```

Validation:

- size overflow/alignment errors remain Fatal for core allocators.
- alignment must be power-of-two.
- `debugName` may be empty, but non-empty must refer to static-lifetime storage in B1.
- public headers that expose `AllocationDesc` must include `<string_view>` explicitly.

### 2.3 Allocator API migration

`Allocator` becomes:

```cpp
class Allocator {
public:
    virtual ~Allocator() = default;

    virtual void* Allocate(const AllocationDesc& desc) = 0;
    virtual void Free(void* pointer) = 0;
    [[nodiscard]] virtual std::size_t GetAllocatedSize(void* pointer) const = 0;
    [[nodiscard]] virtual auto ReportLeaks() const -> Result<AllocationReport> = 0;

    void* Allocate(std::size_t size, std::size_t alignment = 16,
                   const char* debugName = nullptr);
};
```

The old three-argument overload is a non-virtual source-compatibility adapter only. It converts the
legacy `const char*` argument into `AllocationDesc::debugName`; it must not become a second public
allocation policy surface.

Every derived allocator must include:

```cpp
using Allocator::Allocate;
```

or an equivalent forwarding overload, to preserve concrete old-signature call sites during migration.

### 2.4 AllocationReport

`AllocationReport` must expose:

- per-domain current bytes.
- per-domain peak bytes.
- per-domain live allocation count.
- total current/peak/count.
- optional live allocation records with pointer, size, domain, alignment, static-lifetime
  `debugName` view.

`ReportLeaks()` returns:

- `Ok(report)` when no implementation/internal error occurred.
- report still contains live allocations; live allocations are not themselves a failed function call.
- `Err` only for report-generation failure or invalid allocator state.

No destructor returns `Result` or throws.

---

## 3. Implementation steps

1. Add `allocation_desc.h` and `allocation_report.h`.
2. Change `Allocator` virtual API to desc-based.
3. Keep old signature as non-virtual inline adapter.
4. Add `using Allocator::Allocate;` in all derived allocator headers.
5. Update `DefaultAllocator` record table:
   - replace `unordered_map<void*, size>` with record struct.
   - update domain stats on allocate/free.
   - protect with existing mutex path.
6. Update `LinearAllocator`:
   - record per-allocation debug/domain if feasible.
   - `ReportLeaks()` reports used bytes / outstanding allocations according to linear allocator semantics.
   - `Reset()` validates guards and clears records.
7. Update `PoolAllocator`:
   - records allocated blocks and per-domain stats.
   - owner-thread guard unchanged.
8. Update `DUCT_NEW` to construct `AllocationDesc` with explicit domain only if API is expanded; otherwise keep old adapter but add a follow-up note for B8/B2 consumers.
9. Audit all `Allocate(` call sites:
   - classify domain.
   - do not touch `vk_device.cpp` descriptor-pool `Allocate`, it is unrelated.
10. Add tests and benchmark.
11. Update docs only where implementation differs from B0 wording.

---

## 4. Tests

Required tests:

- base-class `Allocator&` desc allocation works.
- concrete `DefaultAllocator` old signature still compiles and works.
- concrete `LinearAllocator` old signature still compiles and works.
- concrete `PoolAllocator` old signature still compiles and works.
- per-domain stats update on allocate/free.
- peak bytes do not decrease after free.
- leak report lists live records with domain/debugName.
- `ReportLeaks()` after all frees returns zero live records.
- double/unknown free behavior remains fatal or explicit as current contract states.
- alignment and overflow death tests remain.
- debugName record uses static string storage and does not store a dangling stack view/pointer.

Add a test that would fail if `using Allocator::Allocate` is removed.

---

## 5. Benchmark

Create `tests/benchmark/core/memory/bench_allocator.cpp`:

- `DefaultAllocator` allocate/free throughput.
- record-enabled vs baseline measurement scenario when a clean baseline case is measurable.
- domain stats update overhead.
- `ReportLeaks()` cost for 0 / 100 / 10000 live records.
- `PoolAllocator` block allocate/free.
- `LinearAllocator` allocate/reset.

Use A1 per-target JSON ENVIRONMENT. Target:

```text
duct_bench_core_memory_allocator
```

CMake wiring:

- Do not put this target under `tests/benchmark/math/`.
- `tests/benchmark/CMakeLists.txt` must include `add_subdirectory(core)` if absent.
- `tests/benchmark/core/CMakeLists.txt` must include `add_subdirectory(memory)` if absent.
- `tests/benchmark/core/memory/CMakeLists.txt` must set:

```cmake
set(_BENCH_OUT_DIR "${CMAKE_BINARY_DIR}/benchmark-results")
```

before `duct_add_gtest(...)` and `unset(_BENCH_OUT_DIR)` after the target. Do not rely on
`_BENCH_OUT_DIR` from any sibling benchmark directory.

---

## 6. Documentation

Update `02-core-foundation.md` only from target/planned to implemented where code is actually complete.

Update `foundation-lifetime.md` only if:

- implementation changes B0 semantics.
- new wording is needed for `LinearAllocator`/`PoolAllocator` report behavior.

If front-matter changes, run archmap full flow.

---

## 7. Validation

```powershell
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --preset debug-vcpkg-nmake
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-vcpkg-nmake
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-nmake-no-benchmark --output-on-failure -R "duct_test_allocator|duct_test_allocator_overflow|duct_test_allocator_report"

.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --preset release-vcpkg-nmake
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset release-vcpkg-nmake --target duct_bench_core_memory_allocator
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset release-benchmark --output-on-failure -R duct_bench_core_memory_allocator
python tools/benchmark/collect_results.py --input-dir build/release-nmake/benchmark-results --output build/release-nmake/benchmark-results.json
python tools/benchmark/compare_results.py --gate --results build/release-nmake/benchmark-results.json --baseline-dir docs/reference/benchmark/baselines
```

---

## 8. Stop conditions

Stop and report if:

- B0 contract and current code disagree in a way that requires architecture decision.
- static-lifetime debugName cannot be enforced well enough; split a smaller B1a before storing names.
- `ReportLeaks()` semantics for non-default allocators are unclear; document separate per-allocator report model before coding.
- domain audit discovers broad engine-owned allocations that need owner decisions.

---

## 9. DoD

- [ ] Desc-based allocator API implemented.
- [ ] Old signature works through non-virtual adapter and concrete calls still compile.
- [ ] Derived classes avoid overload hiding.
- [ ] Domain stats and leak records implemented.
- [ ] OOM remains explicit Fatal; no nullptr fallback.
- [ ] debugName lifetime rule enforced/documented.
- [ ] Unit tests and benchmark added.
- [ ] Docs reflect implemented status only where true.
- [ ] A2 benchmark gate passes or explicit baseline update is reviewed.
