<!-- markdownlint-configure-file {"MD024": false, "MD031": false, "MD032": false, "MD036": false, "MD040": false, "MD060": false} -->

# Batch B8 — Allocator-aware 容器 / STL adapter

> 文档性质:可分发给次级模型执行的任务计划(execution spec)。
> 创建日期:2026-06-13
> 上游路线图:`docs/plans/core-foundation-and-benchmark-batch-breakdown.md`(本 spec 是其 B8)。
> 宏观依据:`docs/plans/core-foundation-and-benchmark-macro-plan.md` §0.3 / §0.4 / B-Phase 8。
> **硬前置:B1 + A2 已验收。** B1 提供 allocation domain / record / leak report;A2 提供 benchmark gate。
>
> 本批次目标:给 `duct::memory` 提供满足 C++ allocator 要求的 STL adapter,让 `std::vector` /
> `std::unordered_map` 等容器分配进入 B1 的 allocation domain 与 allocation record,同时把 allocator
> lifetime、domain 归属、copy/move/swap 语义写成长期契约。

---

## 0. 范围

### 0.1 范围内

- 新增 `engine/core/memory/allocator_adapter.h`。
  - template adapter、domain-aware alias、factory 放头文件。
  - 仅当需要非模板 helper 时新增 `allocator_adapter.cpp`。
- 同步 `engine/core/CMakeLists.txt` target source list 与 `source_group(TREE ...)`。
- 新增单测 target:
  - `tests/unit/core/test_memory_allocator_adapter.cpp`
  - `tests/unit/core/CMakeLists.txt`
- 新增 benchmark:
  - `tests/benchmark/core/memory/`
  - target 建议:`duct_bench_core_memory_allocator_adapter`
  - 同步 `tests/benchmark/CMakeLists.txt` / `tests/benchmark/core/CMakeLists.txt` /
    `tests/benchmark/core/memory/CMakeLists.txt`,不要假设 B1 已经创建完整链。
- 更新 architecture doc:
  - `docs/architecture/01-core/02-core-foundation.md`
  - `docs/architecture/01-core/foundation-lifetime.md` 若 B1 契约需要补 adapter lifetime 条款。

### 0.2 范围外

- 不实现 B1 未完成的 domain / record / `AllocationReport`。
- 不创建自研 `Vector` / `HashMap` / 平行容器库。
- 不把 adapter 塞进 `memory.h` / `allocator.h` 作为大杂烩。
- 不给所有现有容器做全仓库迁移;只迁移本批次测试与必要样板。
- 不以默认构造 silently 落到 `GetDefaultAllocator()` 或 `AllocationDomain::General`。

---

## 1. 执行协议

### 1.1 必读

1. `AGENTS.md` — Non-Negotiable Rules 3/4/8、Code Conventions。
2. `docs/engineering/agent-coding-guidelines.md` §4.1 / §4.2。
3. `docs/engineering/project-coding-overrides.md` OVR-000。
4. `docs/architecture/CODEBASE_REALITY.md` core 当前事实。
5. `docs/architecture/01-core/02-core-foundation.md` Memory Contract。
6. `docs/architecture/01-core/foundation-lifetime.md` Memory Domain & Leak/OOM Contract。
7. B1 最终实现 diff 与 API,尤其 `AllocationDesc`、`AllocationDomain`、`Allocator::Allocate(...)`。
8. `engine/core/memory/allocator.h`、`default_allocator.*`、`linear_allocator.*`、`pool_allocator.*`。
9. `tests/benchmark/math/CMakeLists.txt` 的 per-target JSON ENVIRONMENT 范式。
10. 本文档。

### 1.2 完成后报告

- 新增 public API 清单,包括 adapter 名称、alias/factory 名称、默认构造语义。
- 单测 target 与 benchmark target 名称。
- benchmark JSON 产物路径与 A2 `compare_results.py --gate` 结果。
- 是否更新了 architecture front-matter;若更新,贴 archmap 全流程结果。
- 明确声明:无 silent default allocator fallback、无 silent General fallback、无自研容器库。

---

## 2. 反捷径护栏

1. **默认态不得可用地分配。** 若 C++ allocator requirements 需要 default constructor,default-constructed
   adapter 只能是 invalid/sentinel 状态;一旦 `allocate()` 被调用必须 `Fatal` 或 debug assert + fatal,
   不能悄悄调用 `GetDefaultAllocator()`。
2. **domain 必须显式。** domain-aware 容器的 factory/constructor 必须传入 `AllocationDomain`;不能用
   `General` 作为“懒得分类”的默认值。确属 General 的调用点必须在调用处有理由。
3. **adapter 只借用 allocator。** adapter 不拥有 allocator,容器不能比 allocator owner 活得久。发现需要跨
   owner 生命周期时,停止并要求该子系统先定义 owner-owned allocator。
4. **不造平行容器库。** 允许少量 alias/factory 让正确用法更简单;禁止复制 STL 容器语义。
5. **unequal allocator 行为必须明确。** copy/move/swap propagation、allocator equality、rebind 不允许
   “按 STL 默认猜”。不确定时宁可禁止并让测试锁死。
6. **overflow/align/debugName 不得含糊。** `n * sizeof(T)` 必须 overflow-check;alignment 使用
   `alignof(T)`;debug label 是 `std::string_view`,并服从 B1 static-lifetime 规则。

---

## 3. Public contract

> 命名可在实现时按现有 B1 API 微调,但语义不得弱化。若改名,同步本文档或在执行报告说明。

### 3.1 建议 API 形状

```cpp
namespace duct::memory {

template <typename T>
class StlAllocatorAdapter {
public:
    using value_type = T;

    StlAllocatorAdapter() noexcept; // invalid sentinel; allocate() must fail loudly.
    StlAllocatorAdapter(Allocator& allocator, AllocationDomain domain,
                        std::string_view debugName) noexcept;

    template <typename U>
    StlAllocatorAdapter(const StlAllocatorAdapter<U>& other) noexcept;

    [[nodiscard]] auto allocate(std::size_t count) -> T*;
    void deallocate(T* ptr, std::size_t count) noexcept;

    template <typename U>
    struct rebind {
        using other = StlAllocatorAdapter<U>;
    };
};

template <typename T>
using DomainVector = std::vector<T, StlAllocatorAdapter<T>>;

template <typename T>
[[nodiscard]] auto MakeDomainVector(Allocator& allocator, AllocationDomain domain,
                                    std::string_view debugName) -> DomainVector<T>;

} // namespace duct::memory
```

### 3.2 Equality

- Equal iff:
  - same allocator owner address,
  - same allocation domain,
  - same debug-label policy.
- Different value types produced by `rebind` remain equal if the above owner/domain/policy are equal.
- `debugName` may be treated as diagnostics-only for equality if B1's record model stores allocation-site labels per
  call. If implementation chooses that path, document it in code and tests.

### 3.3 Propagation

Decide explicitly and test:

- `propagate_on_container_copy_assignment`: default `false` unless there is a concrete reason.
- `propagate_on_container_move_assignment`: default `true` only if unequal allocator move is either rejected or handled
  by element move into destination allocator.
- `propagate_on_container_swap`: default `false`; unequal allocator swap must fail loudly in debug or be disallowed by
  documented precondition.
- `select_on_container_copy_construction`: preserve the same allocator/domain unless a factory explicitly requests a
  different allocator.

### 3.4 AllocationDesc mapping

Each `allocate(count)` call must construct B1's `AllocationDesc` with:

- `size = count * sizeof(T)` after checked multiplication.
- `alignment = alignof(T)`.
- `domain = explicit domain stored in adapter`.
- `debugName` = static-lifetime `std::string_view` debug label from constructor/factory.

`deallocate(ptr, count)` must release through the same allocator owner. `count` must not be trusted as the source of
truth for record size if B1 tracks record size internally; it is still validated where useful.

---

## 4. Implementation steps

1. Add `allocator_adapter.h` with self-contained includes.
2. Implement adapter state:
   - `Allocator* allocator_ = nullptr`
   - `AllocationDomain domain_`
   - `std::string_view debugName_`
3. Add checked multiplication helper if B1 does not already expose one. Prefer existing `memory/checked_math.h`.
4. Define allocator traits and `rebind`.
5. Add `DomainVector<T>` and, only if tests need it, `DomainUnorderedMap<K,V,...>` alias/factory.
6. Add unit tests before migrating any real call site.
7. Add benchmark target under `tests/benchmark/core/memory/`.
8. Update CMake lists.
9. Update docs.
10. Run validation commands.

---

## 5. Tests

### 5.1 Required unit coverage

`tests/unit/core/test_memory_allocator_adapter.cpp` must cover:

- `std::vector<int, StlAllocatorAdapter<int>>` allocates and frees via B1 records.
- `std::unordered_map` rebind path allocates node/bucket storage with the same domain.
- `clear()` and destructor return live bytes to zero.
- copy construction preserves allocator/domain according to `select_on_container_copy_construction`.
- move construction/assignment behavior is locked by test.
- swap with equal allocator works.
- swap/move assignment with unequal allocator follows the chosen contract; if prohibited, use death/assert tests in
  Debug/Development or an explicit `Result` factory path.
- default-constructed adapter allocation fails loudly; no allocation appears under default allocator.
- debugName lifetime test uses string literal/static storage only.
- overflow test: `allocate(max_size)` returns/fails according to B1 fatal/error policy, never wraps.

### 5.2 Negative tests

- Container created with adapter whose allocator owner has already shut down must fail loudly in debug/development.
- Missing domain factory overload must not compile or must be absent. Do not provide a convenience overload that hides
  domain as `General`.

---

## 6. Benchmark

Create `tests/benchmark/core/memory/` with at least:

- vector push/reserve/clear with default STL allocator vs `StlAllocatorAdapter`.
- unordered_map insert/erase with adapter.
- B1 record overhead per allocation for small and medium payloads.
- destruction/free throughput.

Target:

```cmake
set(_BENCH_OUT_DIR "${CMAKE_BINARY_DIR}/benchmark-results")

duct_add_gtest(duct_bench_core_memory_allocator_adapter
    SOURCES bench_allocator_adapter.cpp
    LIBS duct_core
    LABELS benchmark
    PROPERTIES ENVIRONMENT "DUCT_BENCH_OUTPUT_DIR=${_BENCH_OUT_DIR}\\;DUCT_BENCH_TARGET=duct_bench_core_memory_allocator_adapter"
)

unset(_BENCH_OUT_DIR)
```

CMake wiring:

Create or update the minimal CMake chain; do not assume B1 already created it:

- `tests/benchmark/CMakeLists.txt` adds `add_subdirectory(core)`.
- `tests/benchmark/core/CMakeLists.txt` adds `add_subdirectory(memory)`.
- `tests/benchmark/core/memory/CMakeLists.txt` owns this target and defines `_BENCH_OUT_DIR`
  locally before any target using the A1 JSON output env.

---

## 7. Documentation

Update `docs/architecture/01-core/02-core-foundation.md`:

- Memory public surface summary includes allocator-aware STL adapter.
- Status remains tied to actual implementation state.

Update `docs/architecture/01-core/foundation-lifetime.md` only if needed:

- Clarify adapter borrows allocator owner.
- Containers using adapter cannot outlive allocator owner.

If any front-matter changes, run archmap full flow:

```powershell
archmap check
archmap generate
archmap check --generated
pytest tools/archmap/tests
git diff --check
```

---

## 8. Validation

```powershell
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --preset debug-vcpkg-nmake
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-vcpkg-nmake
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-nmake-no-benchmark --output-on-failure -R "duct_test_memory_allocator_adapter|duct_test_allocator"

.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --preset release-vcpkg-nmake
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset release-vcpkg-nmake --target duct_bench_core_memory_allocator_adapter
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset release-benchmark --output-on-failure -R duct_bench_core_memory_allocator_adapter
python tools/benchmark/collect_results.py --input-dir build/release-nmake/benchmark-results --output build/release-nmake/benchmark-results.json
python tools/benchmark/compare_results.py --gate --results build/release-nmake/benchmark-results.json --baseline-dir docs/reference/benchmark/baselines
```

---

## 9. Stop conditions

Stop and report instead of patching around if:

- B1 did not land `AllocationDomain` / `AllocationDesc` / record reporting.
- allocator owner shutdown state is not observable enough to test misuse.
- a standard allocator requirement forces a usable default allocator fallback.
- `std::unordered_map` rebind semantics cannot be made correct without widening API; split a smaller B8a first.

---

## 10. DoD

- [ ] Adapter satisfies standard allocator requirements for vector and unordered_map.
- [ ] No usable default allocator fallback.
- [ ] No silent `General` fallback.
- [ ] allocator lifetime contract documented and tested.
- [ ] CMake source lists and source_group updated.
- [ ] Unit tests and benchmark added.
- [ ] A2 benchmark gate passes or explicit regression is reviewed and baseline updated by human action.
- [ ] Architecture docs updated; archmap flow run if required.
