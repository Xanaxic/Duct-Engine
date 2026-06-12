<!-- markdownlint-configure-file {"MD024": false, "MD031": false, "MD032": false, "MD036": false, "MD040": false, "MD060": false} -->

# Batch B10 — VFS read error contract 与策略硬化

> 文档性质:可分发给次级模型执行的任务计划(execution spec)。
> 创建日期:2026-06-13
> 上游路线图:`docs/plans/core-foundation-and-benchmark-batch-breakdown.md`(本 spec 是其 B10)。
> 宏观依据:`docs/plans/core-foundation-and-benchmark-macro-plan.md` §0.3 / §0.4 / B-Phase 10。
> **代码落地硬前置:A2 benchmark gate 已验收。**
>
> 本批次目标:先修 VFS 读路径的 silent fallback:只有“该 mount 下文件不存在”允许继续查低优先级 mount;
> open/read/tellg/partial read/path policy error 必须立即返回显式 `Result::Err`。在此基础上把 read policy、
> case policy、symlink policy、mtime/hash/writable boundary 拆成清晰的小文件契约。

---

## 0. 当前事实

- `engine/core/io/vfs.h` 当前声明 VFS 为 owner-thread v0。
- `ReadText` / `ReadBinary` 会遍历 priority mounts。
- 当前实现中:
  - `!stream.is_open()` 后 `continue`。
  - `tellg() < 0` 后 `continue`。
  - `read` 失败后 `continue`。
  - 最终统一返回 `FileNotFound`。
- 这会把权限错误、目录当文件、损坏/partial read、底层 IO 错误掩盖成 not-found 或低优先级同名文件。

---

## 1. 范围

### 1.1 范围内

- 修改 `engine/core/io/vfs.cpp` 的 `ReadText` / `ReadBinary`。
- 必要时拆出:
  - `engine/core/io/vfs_types.h`
  - `engine/core/io/vfs_read_options.h`
  - `engine/core/io/vfs_path.h`
  - `engine/core/io/vfs_path.cpp`
- 更新 `engine/core/io/vfs.h` 使 facade 保持清晰。
- 更新 `engine/core/CMakeLists.txt`。
- 新增单测:
  - `tests/unit/core/test_vfs_read_errors.cpp`
  - target 建议:`duct_test_vfs_read_errors`
- 新增 benchmark:
  - `tests/benchmark/core/io/`
  - target 建议:`duct_bench_core_io_vfs`
  - 同步 `tests/benchmark/CMakeLists.txt` / `tests/benchmark/core/CMakeLists.txt` /
    `tests/benchmark/core/io/CMakeLists.txt`。
- 更新 architecture docs:
  - `docs/architecture/01-core/02-core-foundation.md`
  - 需要时补充 VFS read-error policy 段。

### 1.2 范围外

- 不实现完整 resource hot reload。
- 不实现 pack/bundle VFS。
- 不把 VFS 改成 thread-safe;本批次沿用 owner-thread contract。
- 不引入写 API,除非同时完整定义 writable mount 与 atomic write。本批次默认固化 VFS 只读。
- 不用低优先级 mount 作为 error recovery fallback。

---

## 2. 概念轴

| 概念 | 允许行为 |
|---|---|
| not-found | 当前 mount 下文件不存在,可继续查低优先级 mount。 |
| read/open error | 文件存在或路径解析到候选,但无法安全读取,必须立即返回 Err。 |
| fallback policy | 默认只对 not-found 生效;任何 error fallback 必须显式参数且本批次不默认启用。 |
| case policy | Windows/Linux 语义差异必须显式声明。 |
| symlink policy | 是否跟随 symlink、是否允许逃出 mount root 必须显式声明。 |
| write boundary | 默认只读;写能力必须另立 writable mount/atomic write contract。 |

---

## 3. Read contract

### 3.1 Mount iteration

For each matching mount in priority order:

1. Build candidate physical path.
2. Validate traversal/symlink/case policy.
3. Query filesystem state with `std::error_code`.
4. If candidate does not exist: continue to next mount.
5. If candidate exists but is not regular file: return `Err(ErrorCode::InvalidData or InvalidPath)`.
6. If metadata query fails: return explicit `Err`, usually `PermissionDenied` or `InvalidPath`.
7. Try open/read.
8. If open/read/tellg fails: return explicit `Err`.
9. On success return content.

After all mounts are checked only through not-found paths, return `FileNotFound`.

### 3.2 ErrorCode mapping

Use existing `ErrorCode` only:

| Case | ErrorCode |
|---|---|
| no matching mount | `FileNotFound` |
| file absent in all matching mounts | `FileNotFound` |
| virtual path traversal | `InvalidPath` |
| resolved path escapes root | `InvalidPath` |
| filesystem metadata permission denied | `PermissionDenied` |
| open failed for existing file | `PermissionDenied` unless stronger evidence says `InvalidData` |
| candidate is directory / not regular file | `InvalidData` |
| `tellg < 0` | `FileCorrupted` |
| partial read / stream bad | `FileCorrupted` |
| invalid read option | `InvalidData` |

Do not map all failures to `FileNotFound`.

### 3.3 Optional read options

If read policy needs to be exposed, use a small options type:

```cpp
namespace duct::io {

enum class VfsReadErrorPolicy : std::uint8_t {
    StopOnError,
    // ContinueOnError may exist only if caller explicitly opts in and tests cover it.
};

struct VfsReadOptions {
    VfsReadErrorPolicy errorPolicy = VfsReadErrorPolicy::StopOnError;
};

} // namespace duct::io
```

Default public `ReadText(path)` / `ReadBinary(path)` must use `StopOnError`.

---

## 4. Implementation steps

1. Add helper to classify candidate state without throwing:
   - use `std::filesystem::*` overloads with `std::error_code`。
   - no exceptions from filesystem path queries.
2. Change `ReadText` and `ReadBinary` to continue only for candidate not found.
3. Add shared internal helper for duplicate logic if it reduces real duplication. Do not over-abstract into a generic FS wrapper.
4. Add `vfs_types.h` / `vfs_read_options.h` if public enums/options are introduced.
5. Add `vfs_path.*` only if path policy grows enough to keep `vfs.cpp` readable.
6. Update CMake lists.
7. Add unit tests before benchmark.
8. Add benchmark.
9. Update docs.

---

## 5. Tests

`tests/unit/core/test_vfs_read_errors.cpp` must cover both `ReadText` and `ReadBinary` where applicable:

- high-priority missing file falls back to low-priority existing file.
- high-priority directory at requested file path returns error and does not read low-priority file.
- high-priority invalid/traversal path returns `InvalidPath`.
- no mount returns `FileNotFound`.
- all mounts missing returns `FileNotFound`.
- same-priority first-mounted behavior still deterministic.
- path normalization still rejects `..`.
- owner-thread behavior remains unchanged.

Portable error construction:

- Prefer “directory where file expected” to simulate open/read invalid data across Windows/Linux.
- Permission-denied tests may be platform-conditional and skipped with explicit reason if Windows ACL behavior is unreliable.
- Do not write a test that depends on arbitrary OS-specific sharing violations unless guarded.

Critical negative assertion:

```text
high priority mount has bad candidate
low priority mount has good file with same virtual path
ReadText/ReadBinary must return the high-priority error, not the low-priority content.
```

---

## 6. Benchmark

Create `tests/benchmark/core/io/bench_vfs.cpp`:

- resolve/read path normalization with one mount.
- resolve/read through 8/32 mounts.
- not-found fallback through multiple mounts.
- existing-file read small payload.
- policy helper overhead if extracted.

Target:

```text
duct_bench_core_io_vfs
```

Use A1 per-target JSON ENVIRONMENT pattern.

CMake wiring:

- Keep this target under `tests/benchmark/core/io/`, not `tests/benchmark/math/`.
- Ensure `tests/benchmark/CMakeLists.txt` includes `add_subdirectory(core)`.
- Ensure `tests/benchmark/core/CMakeLists.txt` includes `add_subdirectory(io)`.
- The leaf `tests/benchmark/core/io/CMakeLists.txt` must define `_BENCH_OUT_DIR
  "${CMAKE_BINARY_DIR}/benchmark-results"` before `duct_add_gtest(...)` and
  `unset(_BENCH_OUT_DIR)` after the target.

---

## 7. Documentation

Update `docs/architecture/01-core/02-core-foundation.md`:

- VFS remains owner-thread v0 unless synchronization changes.
- Add read-error contract:
  - fallback only for not-found.
  - read/open/path errors are explicit Result errors.
  - default VFS is read-only unless future writable mount contract lands.

If new public policy types are added, describe case/symlink/write boundary in the doc or add a clearly scoped subsection.

---

## 8. Validation

```powershell
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --preset debug-vcpkg-nmake
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-vcpkg-nmake
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-nmake-no-benchmark --output-on-failure -R "duct_test_vfs|duct_test_vfs_read_errors"

.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --preset release-vcpkg-nmake
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset release-vcpkg-nmake --target duct_bench_core_io_vfs
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset release-benchmark --output-on-failure -R duct_bench_core_io_vfs
python tools/benchmark/collect_results.py --input-dir build/release-nmake/benchmark-results --output build/release-nmake/benchmark-results.json
python tools/benchmark/compare_results.py --gate --results build/release-nmake/benchmark-results.json --baseline-dir docs/reference/benchmark/baselines
```

Run Linux portability when path/symlink/case behavior changes:

```powershell
.\tools\run_wsl_linux_verification.ps1 -Compiler both
```

---

## 9. Stop conditions

Stop and report if:

- a caller currently depends on read-error fallback to lower-priority mount.
- error classification requires new `ErrorCode` values; do not invent ad hoc codes inside VFS.
- symlink/case policy cannot be made portable inside this batch.
- implementing write support starts expanding beyond read hardening.

---

## 10. DoD

- [ ] `ReadText` / `ReadBinary` continue only on not-found.
- [ ] open/read/tellg/partial read errors return explicit `Err`.
- [ ] high-priority bad file is not masked by low-priority good file.
- [ ] VFS owner-thread contract preserved.
- [ ] New policy/types split out of `vfs.cpp` when needed.
- [ ] Unit tests and benchmark added.
- [ ] Docs updated.
- [ ] A2 benchmark gate passes or explicit baseline update is reviewed.
