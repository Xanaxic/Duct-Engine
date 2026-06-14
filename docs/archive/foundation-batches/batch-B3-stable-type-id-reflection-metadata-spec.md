<!-- markdownlint-configure-file {"MD024": false, "MD031": false, "MD032": false, "MD036": false, "MD040": false, "MD060": false} -->

# Batch B3 — Stable type-id + reflection property access + enum metadata

> 文档性质:可分发给次级模型执行的任务计划(execution spec)。
> 创建日期:2026-06-13
> 上游路线图:`docs/plans/core-foundation-and-benchmark-batch-breakdown.md`(本 spec 是其 B3)。
> **硬前置:A2 已验收。** B4 persistent schema gate depends on this batch.
>
> 本批次目标:把 persisted 类型身份从 compiler signature parser 推向显式 stable name contract,并把
> `TypeRegistry` 的 property metadata 从“描述字段”升级为可安全读写字段的 runtime reflection 基础。
> 同时补 enum metadata。反射 static/dynamic 两轴必须拆清楚。

---

## 0. 当前事实

- `engine/serialization/reflection_registry.h` 当前通过 `QualifiedTypeName<T>()` 解析 `__FUNCSIG__` /
  `__PRETTY_FUNCTION__`。
- `Future work` 已写明 `DUCT_REFLECT_BEGIN_STABLE(Type, "duct::x::Y")`。
- `engine/core/hash/stable_type_hash.h` 已有 FNV-1a `StableTypeHash(std::string_view)`。
- `engine/core/reflection/type_registry.h` 当前有 `PropertyInfo` / `ComponentTypeDesc`,但无 typed get/set accessor。
- `docs/architecture/01-core/14-serialization.md` 仍有 `duct::reflect` 和 xxHash64 等旧设计描述,与当前代码漂移。

---

## 1. 范围

### 1.1 范围内

- Serialization static reflection:
  - `engine/serialization/reflection_macros.h`
  - `engine/serialization/reflection_registry.h`
  - `engine/serialization/reflection_registry.cpp`
- Core runtime reflection:
  - `engine/core/reflection/type_registry.h`
  - `engine/core/reflection/type_registry.cpp`
  - optional `engine/core/reflection/property_access.h`
  - optional `engine/core/reflection/enum_metadata.h`
- Tests:
  - `tests/unit/serialization/test_reflection_macros.cpp`
  - `tests/unit/serialization/test_type_name_stability.cpp`
  - `tests/unit/core/test_type_registry.cpp`
  - new `tests/unit/core/test_reflection_property_access.cpp`
- Benchmark:
  - `tests/benchmark/core/reflection/`
  - target:`duct_bench_core_reflection_metadata`
  - update benchmark CMake chain:
    `tests/benchmark/CMakeLists.txt` → `tests/benchmark/core/CMakeLists.txt` →
    `tests/benchmark/core/reflection/CMakeLists.txt`
- Docs:
  - `docs/architecture/01-core/14-serialization.md`
  - `docs/architecture/01-core/02-core-foundation.md`

### 1.2 范围外

- B4 schema gate and binary writer persistent whitelist.
- Editor inspector UI.
- Full custom serializers for arbitrary containers.
- Persisting enum/string-id metadata.
- Replacing all existing macros in one broad migration unless tests prove necessary.

---

## 2. Concept axes

| Axis | Contract |
|---|---|
| static type identity | compile-time declared stable type name and hash. |
| dynamic registry metadata | runtime lookup table with properties/accessors/hints. |
| persistent stable name | hard-coded literal for data that may be written to disk. |
| compiler parsed name | allowed only for transient/test types; not sufficient for long-term formats. |
| POD offset fast path | allowed only for standard-layout/trivially safe fields. |
| accessor/codec path | required for strings, vectors, resources, handles, validated/custom fields. |

---

## 3. Public contract

### 3.1 Stable type declaration

Add a macro variant or equivalent API:

```cpp
DUCT_REFLECT_BEGIN_STABLE(Type, "duct::namespace::Type")
```

Rules:

- literal must be non-empty.
- hash = `duct::core::StableTypeHash(literal)`.
- persisted types must use the stable variant.
- compiler parser remains only for non-persistent/transient/test types.
- registration detects hash collision where type names differ and returns `Err` or Fatal according to startup policy.
- deserialization-facing code must be able to cross-check stored type name against local registered stable name.

### 3.2 Property access

`PropertyInfo` needs either direct accessor data or a separate access table:

- offset/size fast path only for standard-layout POD-like fields.
- non-trivial fields must use registered getter/setter/copy/parse callbacks or codec.
- setters must return `Result<void>`, not bool.
- read-only/hidden/transient hints must be enforceable by API, not only stored text.

### 3.3 Enum metadata

Add enum metadata sufficient for editor/runtime reflection:

- enum type stable name/hash.
- value name -> integer.
- integer -> value name.
- flags/bitmask option.
- duplicate names/values rejected explicitly.

---

## 4. Implementation steps

1. Add stable macro/API without breaking existing transient tests.
2. Update known persisted scene component reflection to stable names if required by current tests.
3. Add collision detection in `TypeRegistry::RegisterComponent`.
4. Add stored-name cross-check hook for B4 to consume.
5. Extend `PropertyInfo` or add `PropertyAccessor` structure.
6. Implement typed get/set helpers for supported property types.
7. Add enum metadata structures and registration.
8. Update CMake if new core reflection files are split out.
9. Fix architecture doc drift:
   - namespace is current `duct::core` / `duct::serial`, not ghost `duct::reflect`.
   - hash function is current `StableTypeHash`, not xxHash64 unless code changes.
10. Add tests and benchmark.

---

## 5. Tests

Required:

- stable macro produces same hash as literal.
- stable macro rejects empty name.
- two different type names with same hash path are rejected via injected test hook or controlled registry setup.
- same typeName duplicate rejected.
- stored-name cross-check rejects mismatch.
- old parser-based macro remains valid for transient test type only.
- property get/set works for POD numeric fields.
- string property uses accessor/codec path, not raw memcpy.
- read-only hint blocks setter.
- enum name/value lookup works and rejects duplicates.
- docs tests/build do not reference ghost namespace.

---

## 6. Benchmark

Target:

```text
duct_bench_core_reflection_metadata
```

Cases:

- property get via offset fast path vs direct field.
- property set via accessor.
- enum name lookup.
- type registry hash lookup.
- registration cost for N component descs.

CMake wiring:

- Keep this target under `tests/benchmark/core/reflection/`, not `tests/benchmark/math/`.
- Ensure `tests/benchmark/CMakeLists.txt` includes `add_subdirectory(core)`.
- Ensure `tests/benchmark/core/CMakeLists.txt` includes `add_subdirectory(reflection)`.
- The leaf `tests/benchmark/core/reflection/CMakeLists.txt` must define `_BENCH_OUT_DIR
  "${CMAKE_BINARY_DIR}/benchmark-results"` before `duct_add_gtest(...)` and
  `unset(_BENCH_OUT_DIR)` after the target.

---

## 7. Documentation

Update `14-serialization.md` to current reality:

- no `duct::reflect` ghost API as implemented claim.
- stable hash is `duct::core::StableTypeHash`.
- parser-based name is transitional for transient types.
- collision and stored-name cross-check are implemented after this batch.

Update `02-core-foundation.md` reflection row to mention property access/enum metadata only after implementation.

---

## 8. Validation

```powershell
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --preset debug-vcpkg-nmake
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-vcpkg-nmake
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-nmake-no-benchmark --output-on-failure -R "duct_test_type_registry|duct_test_reflection_macros|duct_test_type_name_stability|duct_test_reflection_property_access"

.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --preset release-vcpkg-nmake
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset release-vcpkg-nmake --target duct_bench_core_reflection_metadata
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset release-benchmark --output-on-failure -R duct_bench_core_reflection_metadata
python tools/benchmark/collect_results.py --input-dir build/release-nmake/benchmark-results --output build/release-nmake/benchmark-results.json
python tools/benchmark/compare_results.py --gate --results build/release-nmake/benchmark-results.json --baseline-dir docs/reference/benchmark/baselines
```

Run WSL/Clang/GCC verification because the core issue is cross-compiler type identity:

```powershell
.\tools\run_wsl_linux_verification.ps1 -Compiler both
```

---

## 9. Stop conditions

Stop and report if:

- stable macro would change existing persisted hash without migration decision.
- property access for non-trivial fields tempts raw offset memcpy.
- docs and code disagree on namespace/API shape after update.
- collision testing requires invasive hash function override; split a registry-only test hook first.

---

## 10. DoD

- [ ] Stable type-name declaration exists.
- [ ] persisted types no longer depend only on compiler signature parsing.
- [ ] collision detection and stored name cross-check are test-covered.
- [ ] property get/set contract exists with POD vs accessor split.
- [ ] enum metadata exists and is tested.
- [ ] architecture docs no longer describe ghost API as current implementation.
- [ ] benchmark and A2 gate complete.
