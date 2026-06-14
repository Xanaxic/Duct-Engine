<!-- markdownlint-configure-file {"MD024": false, "MD031": false, "MD032": false, "MD036": false, "MD040": false, "MD060": false} -->

# Batch B4 — Reflection-aware serialization pilot + persistent schema gate

> 文档性质:可分发给次级模型执行的任务计划(execution spec)。
> 创建日期:2026-06-13
> 上游路线图:`docs/plans/core-foundation-and-benchmark-batch-breakdown.md`(本 spec 是其 B4)。
> **硬前置:B3 + A2 已验收。**
>
> 本批次目标:把 reflection metadata 接入一个最小 serialization pilot,并建立 persistent schema gate:
> 长期持久格式默认禁止 runtime handle / cached handle / borrowed pointer 落盘。当前 `EntityHandle`
> binary codec 是技术能力,不是 persistent identity 许可。

---

## 0. 当前事实

- `binary_writer.cpp` 当前能写 `PropertyType::EntityHandle` 为 u64。
- `binary_reader.cpp` 当前能读回 `EntityHandle` index/generation。
- `identity-handles.md` 明确 runtime handle 不得进入长期持久格式。
- `ResourceRef<T>` 当前契约只允许 `assetId` 落盘,`cachedHandle` 反序列化后清空。

---

## 1. 范围

### 1.1 范围内

- Add serialization schema/persistence policy:
  - `engine/serialization/serialization_schema.h`
  - `engine/serialization/serialization_schema.cpp`
  - optional `persistent_property_policy.h`
- Modify:
  - `engine/serialization/binary_writer.*`
  - `engine/serialization/binary_reader.*`
  - `engine/serialization/reflection_registry.*` if schema metadata attaches there.
- Tests:
  - new `tests/unit/serialization/test_persistent_schema_gate.cpp`
  - extend binary writer/reader tests where needed.
- Benchmark:
  - `tests/benchmark/serialization/`
  - target:`duct_bench_serialization_reflection_marshal`
  - update `tests/benchmark/CMakeLists.txt` with `add_subdirectory(serialization)` if absent.
  - leaf `tests/benchmark/serialization/CMakeLists.txt` owns the target and JSON output env.
- Docs:
  - `docs/architecture/01-core/14-serialization.md`
  - `docs/architecture/01-core/identity-handles.md` only if wording needs precision.

### 1.2 范围外

- Full scene/save/prefab migration.
- Full old-version migration reader.
- Editor inspector.
- Network delta serialization.
- Allowing runtime handles in persistent files under compatibility pressure.

---

## 2. Persistent schema gate

Define schema intent:

```cpp
enum class SerializationSchemaKind : std::uint8_t {
    Persistent,
    Transient,
    TestOnly,
};
```

Rules:

- `Persistent` allows only:
  - primitive POD values.
  - stable persistent IDs (`Guid`, `AssetId`, `SceneEntityId`).
  - version/schema metadata.
  - approved pure data fields.
- `Persistent` rejects:
  - `EntityHandle`.
  - `ResourceHandle<T>`.
  - cached handles.
  - backend handles.
  - raw pointers/references/views.
  - frame-local or allocator record IDs.
- `Transient`/`TestOnly` may allow runtime handles only if explicitly marked and not used by project/shipping data.

Gate must run at schema registration or marshal entry, not by relying on human memory at each call site.

---

## 3. Implementation steps

1. Add schema kind and property persistence policy.
2. Teach reflection metadata which fields are persistent vs transient if B3 does not already.
3. Add validation function:
   - `ValidatePersistentSchema(ComponentTypeDesc)` or equivalent.
4. Wire validation before binary persistent write.
5. Keep low-level EntityHandle codec only for transient/test schemas if needed.
6. Add stored type-name cross-check from B3 to read path.
7. Implement one pilot type:
   - has persistent pure fields.
   - has a runtime-only field excluded from persistent schema.
8. Add negative tests for EntityHandle in persistent schema.
9. Add benchmark.
10. Update docs.

---

## 4. Tests

Required:

- persistent schema with `EntityHandle` returns `Err` or compile-time/static registration failure.
- transient/test schema with `EntityHandle` is allowed only through explicit marker.
- `ResourceRef<T>`/equivalent writes only `assetId`; cached handle is not written.
- stored type name mismatch rejects read.
- pilot type serializes persistent fields and excludes runtime-only fields.
- corrupted/unsupported schema returns explicit `Err`, no default object fallback.
- old binary writer tests still pass where they are test-only/transient.

---

## 5. Benchmark

Target:

```text
duct_bench_serialization_reflection_marshal
```

Cases:

- reflection-driven marshal vs current hand-written marshal for pilot type.
- schema validation cost.
- type-name cross-check cost.
- persistent whitelist validation for N properties.

Use A1 per-target JSON ENVIRONMENT. Add `tests/benchmark/serialization/` rather than putting this under core/math.

CMake wiring:

- Keep this target under `tests/benchmark/serialization/`, not `tests/benchmark/math/` and not
  `tests/benchmark/core/`.
- Ensure `tests/benchmark/CMakeLists.txt` includes `add_subdirectory(serialization)`.
- The leaf `tests/benchmark/serialization/CMakeLists.txt` must define `_BENCH_OUT_DIR
  "${CMAKE_BINARY_DIR}/benchmark-results"` before `duct_add_gtest(...)` and
  `unset(_BENCH_OUT_DIR)` after the target.

---

## 6. Documentation

Update `14-serialization.md`:

- distinguish runtime reflection metadata from persistent schema.
- remove/qualify claim that `EntityHandle` serializes as persistent ID.
- document persistent whitelist.
- document transient/test-only escape hatch and its limits.

Update `identity-handles.md` only if needed to point at the machine-enforced schema gate.

---

## 7. Validation

```powershell
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --preset debug-vcpkg-nmake
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-vcpkg-nmake
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-nmake-no-benchmark --output-on-failure -R "duct_test_persistent_schema_gate|duct_test_binary_writer|duct_test_binary_reader|duct_test_schema_evolution"

.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --preset release-vcpkg-nmake
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset release-vcpkg-nmake --target duct_bench_serialization_reflection_marshal
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset release-benchmark --output-on-failure -R duct_bench_serialization_reflection_marshal
python tools/benchmark/collect_results.py --input-dir build/release-nmake/benchmark-results --output build/release-nmake/benchmark-results.json
python tools/benchmark/compare_results.py --gate --results build/release-nmake/benchmark-results.json --baseline-dir docs/reference/benchmark/baselines
```

---

## 8. Stop conditions

Stop and report if:

- existing scene/resource tests rely on persistent EntityHandle files.
- schema metadata cannot distinguish persistent vs transient fields after B3.
- `ResourceRef<T>` layout cannot be validated without resource module dependency.
- adding benchmark requires A1/A2 infrastructure not present.

---

## 9. DoD

- [ ] persistent schema gate rejects runtime handles by default.
- [ ] transient/test-only escape is explicit and isolated.
- [ ] one reflection-aware serialization pilot exists.
- [ ] ResourceRef/cached-handle boundary is enforced or explicitly deferred with blocker.
- [ ] docs no longer imply runtime handle persistent identity.
- [ ] tests and benchmark added.
- [ ] A2 benchmark gate passes or explicit baseline update is reviewed.
