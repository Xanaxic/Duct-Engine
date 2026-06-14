<!-- markdownlint-configure-file {"MD024": false, "MD031": false, "MD032": false, "MD036": false, "MD040": false, "MD060": false} -->

# Batch B5 — String-id runtime interning (non-persistent identity)

> 文档性质:可分发给次级模型执行的任务计划(execution spec)。
> 创建日期:2026-06-13
> 上游路线图:`docs/plans/core-foundation-and-benchmark-batch-breakdown.md`(本 spec 是其 B5)。
> **硬前置:A2 已验收。** Soft-coordinates with B1/B8 debugName handling.
>
> 本批次目标:提供 runtime string-id / interning 基础设施,用于 runtime lookup、debug labels、反查和快速比较。
> 它不是 AssetId、SceneEntityId、persistent reference,不得进入长期持久格式。

---

## 0. 范围

### 0.1 范围内

- 新增:
  - `engine/core/hash/string_id.h`
  - `engine/core/hash/string_interner.h`
  - `engine/core/hash/string_interner.cpp`
  - optional `engine/core/hash/string_id.cpp`
- Update:
  - `engine/core/CMakeLists.txt`
- Tests:
  - `tests/unit/core/test_string_id.cpp`
- Benchmark:
  - `tests/benchmark/core/hash/`
  - target:`duct_bench_core_hash_string_id`
  - update benchmark CMake chain:
    `tests/benchmark/CMakeLists.txt` → `tests/benchmark/core/CMakeLists.txt` →
    `tests/benchmark/core/hash/CMakeLists.txt`
- Docs:
  - `docs/architecture/01-core/02-core-foundation.md`
  - `docs/architecture/01-core/identity-handles.md`

### 0.2 范围外

- Do not replace `AssetId` / `SceneEntityId`.
- Do not serialize `StringId` as persistent data.
- Do not use path hash or filename hash as asset identity.
- Do not migrate every string call site.
- Do not make global mutable interning usable from arbitrary worker threads without a declared policy.

---

## 1. Contract

### 1.1 Type

```cpp
namespace duct::core {

struct StringId {
    std::uint64_t value = 0;
};

}
```

Rules:

- `0` is null/invalid.
- hash function uses existing stable hash or an explicitly documented runtime hash.
- equality is value equality.
- value is runtime lookup key, not persistent identity.

### 1.2 Interner

Provide explicit owner:

```cpp
class StringInterner {
public:
    [[nodiscard]] auto Intern(std::string_view text) -> Result<StringId>;
    [[nodiscard]] auto Find(StringId id) const -> Result<std::string_view>;
    void Clear();
};
```

Rules:

- The interner owns stored strings.
- Collision detection is mandatory:
  - same hash + same string is OK.
  - same hash + different string returns `Err` or Fatal according to debug/release policy; never silently aliases.
- Threading policy must be one of:
  - owner-thread only,
  - mutex guarded,
  - immutable snapshot.

Pick one for B5 and document it. Default recommendation: owner-thread interner first; add mutex only if a current caller needs cross-thread intern.

### 1.3 Serialization boundary

- Persistent formats store original string or stable GUID/ID, not `StringId`.
- If a file contains `StringId`, it must be test-only/transient and schema-gated by B4.

---

## 2. Implementation steps

1. Add `StringId` value type.
2. Add `StringInterner`.
3. Implement collision handling.
4. Add debug reverse lookup.
5. Add owner-thread or mutex policy.
6. Add tests.
7. Add benchmark.
8. Update docs.
9. Optionally add B1 debugName integration only if B1 already exposed an interning hook; otherwise leave as follow-up.

---

## 3. Tests

- null id behavior.
- same string interns to same id.
- different strings produce different ids in normal path.
- collision path is explicitly tested using an injectable hash function or test-only interner policy.
- reverse lookup returns original string.
- `Clear` invalidates lookup according to documented policy.
- owner-thread guard or mutex behavior tested.
- no serialization API writes `StringId` as persistent data.

---

## 4. Benchmark

Target:

```text
duct_bench_core_hash_string_id
```

Cases:

- intern new strings.
- intern repeated strings.
- compare ids vs compare strings.
- reverse lookup.
- clear/rebuild table.

CMake wiring:

- Keep this target under `tests/benchmark/core/hash/`, not `tests/benchmark/math/`.
- Ensure `tests/benchmark/CMakeLists.txt` includes `add_subdirectory(core)`.
- Ensure `tests/benchmark/core/CMakeLists.txt` includes `add_subdirectory(hash)`.
- The leaf `tests/benchmark/core/hash/CMakeLists.txt` must define `_BENCH_OUT_DIR
  "${CMAKE_BINARY_DIR}/benchmark-results"` before `duct_add_gtest(...)` and
  `unset(_BENCH_OUT_DIR)` after the target.

---

## 5. Documentation

Update `02-core-foundation.md`:

- String-id is runtime utility.
- It belongs to hash/core utility surface.

Update `identity-handles.md`:

- StringId explicitly listed as non-persistent runtime lookup/cache value.
- It cannot replace AssetId/SceneEntityId.

---

## 6. Validation

```powershell
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --preset debug-vcpkg-nmake
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-vcpkg-nmake
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-nmake-no-benchmark --output-on-failure -R duct_test_string_id

.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --preset release-vcpkg-nmake
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset release-vcpkg-nmake --target duct_bench_core_hash_string_id
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset release-benchmark --output-on-failure -R duct_bench_core_hash_string_id
python tools/benchmark/collect_results.py --input-dir build/release-nmake/benchmark-results --output build/release-nmake/benchmark-results.json
python tools/benchmark/compare_results.py --gate --results build/release-nmake/benchmark-results.json --baseline-dir docs/reference/benchmark/baselines
```

---

## 7. Stop conditions

Stop and report if:

- a caller wants StringId persisted as asset/resource identity.
- collision test requires weakening production hash function.
- thread policy cannot be chosen from current usage.
- B1 debugName integration would force broad allocator rewrite; split follow-up.

---

## 8. DoD

- [ ] StringId and StringInterner implemented.
- [ ] collision detection exists and is tested.
- [ ] threading policy explicit.
- [ ] persistent boundary documented and tested where possible.
- [ ] benchmark added.
- [ ] A2 benchmark gate passes or explicit baseline update is reviewed.
