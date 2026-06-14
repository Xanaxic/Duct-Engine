<!-- markdownlint-configure-file {"MD024": false, "MD031": false, "MD032": false, "MD036": false, "MD040": false, "MD060": false} -->

# Batch B12 — Config owner-thread registry + immutable worker snapshot

> 文档性质:可分发给次级模型执行的任务计划(execution spec)。
> 创建日期:2026-06-13
> 上游路线图:`docs/plans/core-foundation-and-benchmark-batch-breakdown.md`(本 spec 是其 B12)。
> 宏观依据:`docs/plans/core-foundation-and-benchmark-macro-plan.md` §0.3 / §0.4 / B-Phase 12。
> **代码落地硬前置:A2 benchmark gate 已验收。**
>
> 本批次目标:把 CVar live registry 与 worker 读配置分开。registry 只允许 owner thread 注册/注销/修改;
> worker 只读主线程在 frame boundary 发布的 immutable snapshot。snapshot 必须值拷贝、拥有字符串、无 live
> `CVarBase&` 引用,从契约上消除 data race 与 dangling reference。

---

## 0. 当前事实

- `engine/core/config/cvar.h` 当前有:
  - `CVar<T>`
  - `CVarRegistry`
  - `CVarFlags::{Archive, ReadOnly, RequiresRestart}`
  - supported value types:int / float / bool / string / float4
- `CVarRegistry` 当前使用 `std::map<std::string, CVarBase*>` + `std::vector<std::string>`。
- registry 没有 mutex/atomic/owner-thread guard。
- `Get()` 返回 live `CVarBase&`。
- `CVar<T>` 析构时 `Unregister(this)`,live reference 可悬挂。

---

## 1. 范围

### 1.1 范围内

- 修改:
  - `engine/core/config/cvar.h`
  - `engine/core/config/cvar.cpp`
- 新增:
  - `engine/core/config/cvar_snapshot.h`
  - `engine/core/config/cvar_snapshot.cpp`
  - 可选 `cvar_registry.h/.cpp` 仅当 registry API 膨胀明显。
- 更新 `engine/core/CMakeLists.txt`。
- 新增单测:
  - `tests/unit/core/test_cvar_snapshot.cpp`
  - target 建议:`duct_test_cvar_snapshot`
- 新增 benchmark:
  - `tests/benchmark/core/config/`
  - target 建议:`duct_bench_core_config_cvar_snapshot`
  - 同步 `tests/benchmark/CMakeLists.txt` / `tests/benchmark/core/CMakeLists.txt` /
    `tests/benchmark/core/config/CMakeLists.txt`。
- 更新 architecture docs:
  - `docs/architecture/01-core/02-core-foundation.md`
  - `docs/architecture/01-core/threading-model.md`

### 1.2 范围外

- 不把 registry 改成 fully thread-safe shared mutable map。
- 不允许 worker 直接访问 live `CVarRegistry`。
- 不实现 editor UI。
- 不实现完整 project settings / profile system。
- 不用 `std::string_view` 指向 live CVar 字符串作为 snapshot 值。

---

## 2. 概念轴

| 概念 | 决策 |
|---|---|
| mutable registry | owner thread only; register/unregister/set/load/save live CVars。 |
| immutable snapshot | worker/job/render read-only值拷贝;不持 live 引用。 |
| live reference | 只在 owner thread、短作用域使用;不得跨 frame/job 保存。 |
| published view | frame boundary 发布,读者 acquire 一致版本。 |
| RequiresRestart | 改动不进入当前 runtime snapshot;只进入持久配置/下一次启动语义。 |

---

## 3. Public contract

### 3.1 Snapshot value

建议:

```cpp
namespace duct::config {

using CVarSnapshotValue = std::variant<int, float, bool, std::string, duct::math::float4>;

struct CVarSnapshotEntry {
    std::string name;
    CVarFlags flags = CVarFlags::None;
    CVarSnapshotValue value;
};

class CVarSnapshot {
public:
    [[nodiscard]] auto Find(std::string_view name) const -> const CVarSnapshotEntry*;

    template <typename T>
    [[nodiscard]] auto GetAs(std::string_view name) const -> Result<T>;

    [[nodiscard]] auto Count() const noexcept -> std::size_t;
};

} // namespace duct::config
```

Rules:

- snapshot owns `name` and string values。
- snapshot does not store `CVarBase*`, `CVarBase&`, `string_view`, or pointer into registry。
- snapshot is immutable after construction。

### 3.2 Registry owner-thread rule

Add owner-thread guard similar to VFS in Debug/Development:

- registry captures owner thread on first use or explicit `SetOwnerThreadForTests` if needed。
- `Register`, `Unregister`, `Set`, `LoadConfigFromTOML`, `SaveConfigToTOML`, `ForEach` owner-thread only。
- worker code must use snapshot handle, not registry。

### 3.3 Snapshot publish

Suggested minimal shape:

```cpp
class CVarSnapshotStore {
public:
    [[nodiscard]] auto PublishFromRegistry(const CVarRegistry& registry) -> Result<void>;
    [[nodiscard]] auto Acquire() const noexcept -> std::shared_ptr<const CVarSnapshot>;
};
```

Implementation may use `std::atomic<std::shared_ptr<const CVarSnapshot>>` if compiler support is verified, or
`std::atomic_load` / `std::atomic_store` free functions for `shared_ptr`.

Memory ordering:

- publish uses release。
- acquire uses acquire。
- snapshot object is immutable, so readers need no lock after acquiring shared ownership。

If the engine prefers owner-thread handoff instead of atomic shared pointer, document it and make worker access impossible
without a snapshot object.

### 3.4 RequiresRestart

Define a real runtime rule:

- `ReadOnly` still rejects Set with `Result::Err`。
- `RequiresRestart` values may be changed in persistent config path, but the new value must not enter the active
  runtime snapshot for the current process。
- To support this, registry must preserve a restart-stable value or publish policy must keep the last startup value。
- Do not silently publish changed RequiresRestart values because that makes the flag meaningless。

If implementing pending/startup value tracking is too large, split B12.1:

- B12.1 owner-thread + immutable snapshot for runtime-mutable CVars。
- B12.2 RequiresRestart pending/startup value model。

Do not fake compliance by ignoring `RequiresRestart`.

---

## 4. Implementation steps

1. Add `cvar_snapshot.h/.cpp` with self-contained includes.
2. Add value conversion from each supported `CVar<T>` to `CVarSnapshotValue`.
3. Add `CVarRegistry::BuildSnapshot(...) -> Result<CVarSnapshot>` or equivalent.
4. Add owner-thread checks to registry mutation/read APIs.
5. Add snapshot publish/acquire store if worker-facing sharing is part of this batch.
6. Define and implement `RequiresRestart` publish semantics.
7. Update config load/save if needed:
   - loading modifies owner registry only。
   - publishing snapshot is a separate explicit step。
8. Update CMake lists.
9. Add tests.
10. Add benchmark.
11. Update docs.

---

## 5. Tests

`tests/unit/core/test_cvar_snapshot.cpp` must cover:

- snapshot contains int/float/bool/string/float4 values。
- string values are owning copies: mutate/destroy live CVar after snapshot, snapshot value remains valid。
- snapshot does not reflect later registry mutation until next explicit publish。
- worker-style read uses snapshot only。
- `GetAs<T>` returns type mismatch `Err`。
- missing key returns `Err`。
- `ReadOnly` still rejects Set。
- `RequiresRestart` modified value does not enter current runtime snapshot according to chosen policy。
- unregister live CVar after snapshot does not invalidate snapshot。
- owner-thread guard catches cross-thread registry access in Debug/Development if feasible。
- snapshot publish/acquire returns a consistent version to multiple readers。

Existing `test_cvar_simple.cpp` must still pass.

---

## 6. Benchmark

Create `tests/benchmark/core/config/bench_cvar_snapshot.cpp`:

- registry lookup owner-thread baseline。
- snapshot lookup by name。
- typed `GetAs<T>` snapshot read。
- publish cost for 100 / 1000 / 10000 CVars。
- string-heavy snapshot publish cost。

Target:

```text
duct_bench_core_config_cvar_snapshot
```

Use A1 per-target JSON ENVIRONMENT pattern.

CMake wiring:

- Keep this target under `tests/benchmark/core/config/`, not `tests/benchmark/math/`.
- Ensure `tests/benchmark/CMakeLists.txt` includes `add_subdirectory(core)`.
- Ensure `tests/benchmark/core/CMakeLists.txt` includes `add_subdirectory(config)`.
- The leaf `tests/benchmark/core/config/CMakeLists.txt` must define `_BENCH_OUT_DIR
  "${CMAKE_BINARY_DIR}/benchmark-results"` before `duct_add_gtest(...)` and
  `unset(_BENCH_OUT_DIR)` after the target.

---

## 7. Documentation

Update `02-core-foundation.md`:

- Config public contract includes live registry + immutable snapshot split。
- Supported snapshot value types listed。

Update `threading-model.md`:

- CVar registry owner thread only。
- Workers may read immutable snapshots only。
- publish/acquire memory visibility contract。

If front-matter changes, run archmap full flow.

---

## 8. Validation

```powershell
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --preset debug-vcpkg-nmake
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-vcpkg-nmake
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-nmake-no-benchmark --output-on-failure -R "duct_test_cvar|duct_test_cvar_snapshot|duct_test_engine_config"

.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --preset release-vcpkg-nmake
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset release-vcpkg-nmake --target duct_bench_core_config_cvar_snapshot
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset release-benchmark --output-on-failure -R duct_bench_core_config_cvar_snapshot
python tools/benchmark/collect_results.py --input-dir build/release-nmake/benchmark-results --output build/release-nmake/benchmark-results.json
python tools/benchmark/compare_results.py --gate --results build/release-nmake/benchmark-results.json --baseline-dir docs/reference/benchmark/baselines
```

Run Linux portability if atomics/shared_ptr or threading tests change:

```powershell
.\tools\run_wsl_linux_verification.ps1 -Compiler both
```

---

## 9. Stop conditions

Stop and report if:

- CVar registry cannot enforce owner-thread access without breaking global static CVar registration.
- `RequiresRestart` semantics require a broader startup/config profile model; split B12.1/B12.2 instead of weakening it.
- `std::atomic<std::shared_ptr>` is not portable in the current compiler matrix and no acceptable owner handoff exists.
- worker-facing snapshot would require jobs/application integration outside this batch.

---

## 10. DoD

- [ ] live registry owner-thread contract exists and is tested.
- [ ] immutable snapshot type owns all data and stores no live CVar references.
- [ ] workers have a documented read path that does not touch registry.
- [ ] snapshot publish/acquire visibility is explicit.
- [ ] `RequiresRestart` does not silently enter runtime snapshot.
- [ ] Unit tests and benchmark added.
- [ ] CMake lists updated.
- [ ] Docs updated; archmap flow run if required.
- [ ] A2 benchmark gate passes or explicit baseline update is reviewed.
