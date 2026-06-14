<!-- markdownlint-configure-file {"MD024": false, "MD031": false, "MD032": false, "MD036": false, "MD040": false, "MD060": false} -->

# Batch B6 — Generational pool primitive + handle audit

> 文档性质:可分发给次级模型执行的任务计划(execution spec)。
> 创建日期:2026-06-13
> 上游路线图:`docs/plans/core-foundation-and-benchmark-batch-breakdown.md`(本 spec 是其 B6)。
> **硬前置:B1 + A2 已验收。**
>
> 本批次目标:先审计当前 runtime handle owner registry,再提供一个底层 `GenerationalPool` primitive。
> 它用于复用 slot/generation 管理,不是统一替换 ECS/RHI/resource public handles。

---

## 0. 当前事实

- `EntityHandle` / `ResourceHandle<T>` 是 `{index,generation}`,空值 `{0,0}`。
- RHI handles invalid index 是 `0xFFFFFFFF`。
- `identity-handles.md` 明确 runtime handle 只能通过 owner registry 查询。
- 不同模块有不同 invalid encoding 和 owner registry 语义。

---

## 1. 范围

### 1.1 范围内

- Audit first:
  - ECS handle usage.
  - Resource handle usage.
  - RHI handle usage.
  - JobCounter usage if relevant.
- New primitive if audit confirms:
  - `engine/core/identity/generational_pool.h`
  - optional `engine/core/identity/generational_pool.cpp`
- Update:
  - `engine/core/CMakeLists.txt`
- Tests:
  - `tests/unit/core/test_generational_pool.cpp`
- Benchmark:
  - `tests/benchmark/core/identity/`
  - target:`duct_bench_core_identity_generational_pool`
  - update benchmark CMake chain:
    `tests/benchmark/CMakeLists.txt` → `tests/benchmark/core/CMakeLists.txt` →
    `tests/benchmark/core/identity/CMakeLists.txt`
- Docs:
  - `docs/architecture/01-core/identity-handles.md`
  - `docs/architecture/01-core/foundation-lifetime.md` if owner/lifetime wording changes.

### 1.2 范围外

- Do not migrate ECS public `EntityHandle`.
- Do not migrate RHI public handles.
- Do not migrate Resource public `ResourceHandle<T>`.
- Do not expose pool slot layout as persistent format.
- Do not claim pool is thread-safe by default.

---

## 2. Audit deliverable

Before coding primitive, write/update a short section in `identity-handles.md` or execution report:

| Module | Existing handle | Invalid value | Owner registry | Can use primitive? | Public type migration? |
|---|---|---|---|---|---|
| ECS | `EntityHandle` | `{0,0}` | `World` | audit result | default no |
| Resource | `ResourceHandle<T>` | `{0,0}` | `ResourceRegistry` | audit result | default no |
| RHI | RHI handles | `0xFFFFFFFF` index | backend registry | audit result | default no |
| Jobs | `JobCounter` | index 0 | `JobSystem` | audit result | default no |

This audit prevents a thin “unify everything” wrapper.

---

## 3. Primitive contract

Recommended shape:

```cpp
namespace duct::core {

struct GenerationalIndex {
    std::uint32_t index = 0;
    std::uint32_t generation = 0;
};

template <typename T>
class GenerationalPool {
public:
    [[nodiscard]] auto Acquire(T value) -> Result<GenerationalIndex>;
    [[nodiscard]] auto Resolve(GenerationalIndex handle) -> Result<std::reference_wrapper<T>>;
    [[nodiscard]] auto Resolve(GenerationalIndex handle) const
        -> Result<std::reference_wrapper<const T>>;
    [[nodiscard]] auto Release(GenerationalIndex handle) -> Result<void>;
    [[nodiscard]] auto Contains(GenerationalIndex handle) const noexcept -> bool;
};

}
```

Rules:

- index/generation are runtime metadata only.
- generation increments on release/reuse and skips invalid zero if using `{0,0}` null convention.
- stale handle returns explicit `Err`, not nullptr/bool.
- owner registry decides thread safety; pool default is owner-thread/no internal sync.
- pool may accept allocator/domain if B1 integration is useful.

---

## 4. Implementation steps

1. Complete audit.
2. Add primitive header/source.
3. Add allocator/domain integration only if it does not widen scope.
4. Add stale/invalid diagnostics.
5. Add tests.
6. Add benchmark.
7. Update docs with audit and non-goals.

---

## 5. Tests

- acquire returns non-null handle.
- resolve valid handle returns object.
- release invalid/stale handle returns Err.
- released slot reuse increments generation.
- stale old generation fails after reuse.
- generation wrap policy tested or guarded.
- null handle behavior explicit.
- pool default not thread-safe; no worker claims.
- allocator/domain stats if integrated.

---

## 6. Benchmark

Target:

```text
duct_bench_core_identity_generational_pool
```

Cases:

- acquire/release throughput.
- resolve throughput.
- stale resolve failure cost.
- reuse-heavy workload.

CMake wiring:

- Keep this target under `tests/benchmark/core/identity/`, not `tests/benchmark/math/`.
- Ensure `tests/benchmark/CMakeLists.txt` includes `add_subdirectory(core)`.
- Ensure `tests/benchmark/core/CMakeLists.txt` includes `add_subdirectory(identity)`.
- The leaf `tests/benchmark/core/identity/CMakeLists.txt` must define `_BENCH_OUT_DIR
  "${CMAKE_BINARY_DIR}/benchmark-results"` before `duct_add_gtest(...)` and
  `unset(_BENCH_OUT_DIR)` after the target.

---

## 7. Documentation

Update `identity-handles.md`:

- Add audit table.
- Clarify primitive vs public handle types.
- Re-state no persistent serialization of pool indices/generation.

---

## 8. Validation

```powershell
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --preset debug-vcpkg-nmake
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-vcpkg-nmake
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-nmake-no-benchmark --output-on-failure -R "duct_test_generational_pool|duct_test_entity_handle"

.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --preset release-vcpkg-nmake
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset release-vcpkg-nmake --target duct_bench_core_identity_generational_pool
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset release-benchmark --output-on-failure -R duct_bench_core_identity_generational_pool
python tools/benchmark/collect_results.py --input-dir build/release-nmake/benchmark-results --output build/release-nmake/benchmark-results.json
python tools/benchmark/compare_results.py --gate --results build/release-nmake/benchmark-results.json --baseline-dir docs/reference/benchmark/baselines
```

---

## 9. Stop conditions

Stop and report if:

- audit shows primitive would force public handle migration.
- generation wrap semantics cannot be resolved.
- module-specific invalid values cannot be represented without leaky abstraction.
- thread-safety requirements pull in a scheduler/registry redesign.

---

## 10. DoD

- [ ] handle audit completed and documented.
- [ ] primitive implemented only if audit supports it.
- [ ] public handles are not forcibly migrated.
- [ ] stale/null/reuse behavior tested.
- [ ] benchmark added.
- [ ] no persistent serialization of runtime metadata.
- [ ] A2 benchmark gate passes or explicit baseline update is reviewed.
