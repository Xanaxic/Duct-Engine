<!-- markdownlint-configure-file {"MD024": false, "MD031": false, "MD032": false, "MD036": false, "MD040": false, "MD060": false} -->

# Batch B11 — Logging failure model / async sink / ring buffer

> 文档性质:可分发给次级模型执行的任务计划(execution spec)。
> 创建日期:2026-06-13
> 上游路线图:`docs/plans/core-foundation-and-benchmark-batch-breakdown.md`(本 spec 是其 B11)。
> 宏观依据:`docs/plans/core-foundation-and-benchmark-macro-plan.md` §0.3 / §0.4 / B-Phase 11。
> **代码落地硬前置:A2 benchmark gate 已验收。**
>
> 本批次目标:先修 logging 的错误模型,消除 `FileSink` open failure 抛异常与 `Init/AddSink/Flush/Shutdown`
> 无法表达失败的问题;再在清晰 failure model 上引入 async sink、ring buffer 与 crash emergency flush 边界。

---

## 0. 当前事实

- `engine/core/log/log.h` 当前 public API:
  - `void Init()`
  - `void Shutdown()`
  - `void AddSink(std::unique_ptr<LogSink>)`
  - `void Flush()`
  - `void Write(...)` / `WriteAt(...)`
- `engine/core/log/log_sinks.h` 当前 `LogSink::Write` / `Flush` 返回 `void`。
- `engine/core/log/log_sinks.cpp` 当前 `FileSink` 构造失败抛 `std::runtime_error`。
- `log.cpp` 的 `EnsureInitialized()` 隐式创建 `ConsoleSink` + `FileSink`。

---

## 1. 范围

### 1.1 范围内

- 修改:
  - `engine/core/log/log.h`
  - `engine/core/log/log.cpp`
  - `engine/core/log/log_sinks.h`
  - `engine/core/log/log_sinks.cpp`
- 新增:
  - `engine/core/log/log_ring_buffer.h`
  - `engine/core/log/log_ring_buffer.cpp`
  - `engine/core/log/async_log_sink.h`
  - `engine/core/log/async_log_sink.cpp`
  - `engine/core/log/log_queue.h` / `.cpp` only if async queue needs separation.
- 更新 `engine/core/CMakeLists.txt`。
- 新增单测:
  - `tests/unit/core/test_log_failure_model.cpp`
  - target 建议:`duct_test_log_failure_model`
- 新增 benchmark:
  - `tests/benchmark/core/log/`
  - target 建议:`duct_bench_core_log`
  - 同步 `tests/benchmark/CMakeLists.txt` / `tests/benchmark/core/CMakeLists.txt` /
    `tests/benchmark/core/log/CMakeLists.txt`。
- 更新 architecture docs:
  - `docs/architecture/01-core/02-core-foundation.md`
  - `docs/architecture/01-core/error-policy.md`
  - `docs/architecture/01-core/threading-model.md` 如 async thread ownership 有 public 影响。

### 1.2 范围外

- 不实现完整 minidump / crash reporter 管线。
- 不把 logging 改成无分配、实时系统可用的 tracing 框架。
- 不让 core logging 在 file sink 失败时自动静默 console-only。
- 不保留异常作为 core API failure path。
- 不在 `log.cpp` 里塞入 async queue/ring buffer 的全部实现。

---

## 2. 概念轴

| 概念 | 决策 |
|---|---|
| Result failure model vs exception | core logging public fallible path 使用 `Result`,不抛异常穿出。 |
| sync sink vs async sink | sync 直接写;async 只入队,后台 drain。 |
| queue full policy | 显式阻塞/丢弃策略 + lost-count,禁止 silent drop。 |
| sink lifecycle | `Init` 创建,`Shutdown` drain/flush,失败通过 Result 汇报。 |
| crash path | crash 时不能依赖 async 线程,必须有 emergency synchronous flush/dump。 |

---

## 3. Public contract

### 3.1 API shape

建议迁移到:

```cpp
namespace duct::log {

struct LogConfig {
    bool enableConsoleSink = true;
    bool enableFileSink = true;
    const char* filePath = "duct_engine.log";
    bool truncateFile = false;
};

[[nodiscard]] auto Init(const LogConfig& config = {}) -> Result<void>;
[[nodiscard]] auto Shutdown() -> Result<void>;
[[nodiscard]] auto AddSink(std::unique_ptr<LogSink> sink) -> Result<void>;
[[nodiscard]] auto Flush() -> Result<void>;

void Write(Level level, const Category& category, const char* format, ...);
void WriteAt(Level level, const Category& category, const char* file, int line,
             const char* format, ...);

} // namespace duct::log
```

`Write` / macros may remain `void` for call-site ergonomics, but sink failures must not vanish:

- sink `Write` should return `Result<void>` or update a health state that `Flush/Shutdown/GetHealth` exposes。
- any sink write failure increments an observable failure counter and stores first/last error。
- `Flush()` / `Shutdown()` returns `Err` if any sink had unreported write/flush failure。
- Fatal/crash path calls emergency flush synchronously。

### 3.2 Sink construction

Replace throwing constructor with factory:

```cpp
class FileSink final : public LogSink {
public:
    [[nodiscard]] static auto Create(const std::string& path, bool truncate = false)
        -> Result<std::unique_ptr<FileSink>>;
};
```

The constructor may become private. No `throw std::runtime_error` on open failure.

### 3.3 Init failure policy

- Default `Init()` with file sink enabled:
  - if file sink cannot open, return `Err`。
  - caller decides `Fatal` or explicit console-only config。
- `EnsureInitialized()` inside `Write` cannot silently swallow this by disabling file sink。
- If a log write happens before explicit `Init`, choose one:
  - require explicit `Init` and write to a minimal emergency console path with a visible error state; or
  - auto-init only console sink and mark state "implicit console-only" so `Init` later can report.

Do not silently auto-init full file logging when file open may fail without a `Result` path.

---

## 4. Implementation steps

1. Add `Result` include to log headers without creating include cycles.
2. Change `LogSink` interface to return `Result<void>` for fallible operations, or add an explicit sink health interface.
   Prefer `Result<void>` for `Flush` and sink construction; keep `Write` carefully designed for hot-path ergonomics.
3. Convert `FileSink` constructor to `Create(...) -> Result<std::unique_ptr<FileSink>>`。
4. Change `Init/AddSink/Flush/Shutdown` to return `Result<void>`。
5. Update call sites that ignore new `Result`; no `Unwrap()` unless logically impossible.
6. Add ring buffer in `log_ring_buffer.*`:
   - fixed capacity。
   - stores recent formatted entries or compact `LogEntry` copy。
   - exposes emergency dump/flush API。
7. Add async sink in `async_log_sink.*`:
   - owns worker thread。
   - explicit start/stop/drain。
   - queue full policy enum。
   - lost-count visible。
8. Keep `log.cpp` as facade/state orchestration only.
9. Add tests and benchmark.
10. Update docs.

---

## 5. Tests

`tests/unit/core/test_log_failure_model.cpp` must cover:

- `FileSink::Create` on invalid/unwritable path returns `Err`, not throw。
- `Init` with file sink open failure returns `Err`。
- explicit console-only `LogConfig` succeeds when file path is invalid。
- `AddSink(nullptr)` returns `Err`。
- `Flush` propagates sink flush failure via a test sink。
- `Shutdown` drains and propagates failure state。
- calling `Write` before explicit `Init` follows documented policy and does not hide file sink failure。
- ring buffer keeps last N entries and overwrites old entries deterministically。
- async sink drains on shutdown。
- async queue full policy increments lost-count or blocks according to config; no silent drop。

If death tests are used for invalid lifecycle, guard them to Debug/Development.

---

## 6. Benchmark

Create `tests/benchmark/core/log/bench_log.cpp`:

- sync console-disabled/test sink write overhead。
- ring buffer write overhead。
- async enqueue overhead。
- async drain throughput。
- queue-full behavior cost for chosen policy。

Use a null/test sink for benchmark; do not benchmark OS console spam.

Target:

```text
duct_bench_core_log
```

Use A1 per-target JSON ENVIRONMENT pattern.

CMake wiring:

- Keep this target under `tests/benchmark/core/log/`, not `tests/benchmark/math/`.
- Ensure `tests/benchmark/CMakeLists.txt` includes `add_subdirectory(core)`.
- Ensure `tests/benchmark/core/CMakeLists.txt` includes `add_subdirectory(log)`.
- The leaf `tests/benchmark/core/log/CMakeLists.txt` must define `_BENCH_OUT_DIR
  "${CMAKE_BINARY_DIR}/benchmark-results"` before `duct_add_gtest(...)` and
  `unset(_BENCH_OUT_DIR)` after the target.

---

## 7. Documentation

Update `02-core-foundation.md`:

- Logging supports explicit failure model.
- File sink creation failure is `Result`, not exception.
- async/ring/crash emergency boundaries if implemented.

Update `error-policy.md`:

- Logging itself must not use silent fallback for sink initialization failure.
- Fatal path must emergency flush without relying solely on async thread.

Update `threading-model.md` if async sink introduces a logging-owned thread:

- owner, shutdown, and restrictions.

---

## 8. Validation

```powershell
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --preset debug-vcpkg-nmake
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-vcpkg-nmake
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-nmake-no-benchmark --output-on-failure -R "duct_test_log|duct_test_log_failure_model"

.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --preset release-vcpkg-nmake
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset release-vcpkg-nmake --target duct_bench_core_log
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset release-benchmark --output-on-failure -R duct_bench_core_log
python tools/benchmark/collect_results.py --input-dir build/release-nmake/benchmark-results --output build/release-nmake/benchmark-results.json
python tools/benchmark/compare_results.py --gate --results build/release-nmake/benchmark-results.json --baseline-dir docs/reference/benchmark/baselines
```

Run Linux portability if file path / thread behavior changed:

```powershell
.\tools\run_wsl_linux_verification.ps1 -Compiler both
```

---

## 9. Stop conditions

Stop and report if:

- too many call sites require broad API churn; split B11.1 failure model first, async/ring later。
- current startup path depends on implicit `Write` auto-init with file sink.
- async sink cannot be shut down deterministically without blocking destructor.
- making `Write` return `Result` would explode macro ergonomics; choose health-state propagation and document it.

---

## 10. DoD

- [ ] No `throw` from `FileSink` open failure.
- [ ] `Init/AddSink/Flush/Shutdown` can report failure.
- [ ] Default file sink failure is explicit, not silent console-only.
- [ ] async queue full behavior has explicit policy + lost-count.
- [ ] ring buffer exists and is tested if included in this batch.
- [ ] crash emergency path does not depend only on async thread.
- [ ] Unit tests and benchmark added.
- [ ] Docs updated; archmap flow run if required.
- [ ] A2 benchmark gate passes or explicit baseline update is reviewed.
