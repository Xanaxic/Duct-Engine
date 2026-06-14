<!-- markdownlint-configure-file {"MD024": false, "MD031": false, "MD032": false, "MD036": false, "MD040": false, "MD060": false} -->

# Batch B9 — Core `duct::time` 上收与 game-time/fixed-step 契约

> 文档性质:可分发给次级模型执行的任务计划(execution spec)。
> 创建日期:2026-06-13
> 上游路线图:`docs/plans/core-foundation-and-benchmark-batch-breakdown.md`(本 spec 是其 B9)。
> 宏观依据:`docs/plans/core-foundation-and-benchmark-macro-plan.md` §0.3 / §0.4 / B-Phase 9。
> **代码落地硬前置:A2 benchmark gate 已验收。** doc/spec 可先行。
>
> 本批次目标:把现有 `engine/application/fixed_step_accumulator.*` 上收为 core 公共 `duct::time`
> fixed-step contract,并补齐 game-time pause/scale 与 frame-delta 派生。`platform::Timer` 继续只做物理
> steady-clock 源;`application` 只注入和编排,不保留第二套时间数学。

---

## 0. 当前事实

- `engine/application/fixed_step_accumulator.h/.cpp` 已存在,namespace 是 `duct::app`。
- 现有注释明确该类型 intentionally pure、no time source,可单测。
- `engine/application/game_loop.cpp` 当前创建 `FixedStepAccumulator simAccumulator` 并调用
  `simAccumulator.Advance(frameDelta)`。
- `tests/unit/application/test_fixed_step_accumulator.cpp` 已覆盖 fixed-step 行为。
- `engine/platform/timer.h` 是物理 frame ticker:delta / smoothed delta / total / frame count。
- core 当前没有 `engine/core/time/`。

---

## 1. 范围

### 1.1 范围内

- 新增 `engine/core/time/`:
  - `time_types.h`
  - `fixed_step_accumulator.h`
  - `fixed_step_accumulator.cpp`
  - `game_clock.h`
  - `game_clock.cpp`
  - 可选 `time_state.h`
  - 可选很薄的 `time.h` umbrella
- 删除或移动 `engine/application/fixed_step_accumulator.*`。
- 修改 `engine/application/game_loop.cpp` 改用 `duct::time`。
- 修改 `engine/application/CMakeLists.txt` 移除 application accumulator 源/头。
- 修改 `engine/core/CMakeLists.txt` 加 time 源/头。
- 将 fixed-step 单测迁到 `tests/unit/core/test_time.cpp`。
- 修改 `tests/unit/application/CMakeLists.txt` 移除旧 target。
- 修改 `tests/unit/core/CMakeLists.txt` 新增 `duct_test_time`。
- 新增 benchmark:
  - `tests/benchmark/core/time/`
  - target 建议:`duct_bench_core_time`
  - 同步 `tests/benchmark/CMakeLists.txt` / `tests/benchmark/core/CMakeLists.txt` /
    `tests/benchmark/core/time/CMakeLists.txt`。
- 更新 architecture docs:
  - `docs/architecture/01-core/02-core-foundation.md`
  - `docs/architecture/01-core/threading-model.md` 如需说明 snapshot/read-only time state
  - `docs/architecture/05-infrastructure/12-application.md` 如需说明 Application 只编排 time

### 1.2 范围外

- 不改 `platform::Timer` 为 game-time clock。
- 不引入 SDL/platform 依赖到 `duct_core`。
- 不实现物理系统 scheduler。
- 不引入兼容 shim:迁移完成后不得同时存在 `duct::app::FixedStepAccumulator` 与
  `duct::time::FixedStepAccumulator` 两套 public 类型。
- 不把 time 概念堆进 `core.h` 或 `application/game_loop.cpp` 私有 helper。

---

## 2. 概念轴

| 概念 | Owner | 说明 |
|---|---|---|
| steady time | `platform` | 物理时钟源,单调时间/帧 delta/平滑 delta。 |
| frame delta | `core/time` 派生值 | 从 steady delta 输入得到的 raw/scaled delta 等 frame 状态。 |
| game time | `core/time` | 可 pause / time-scale,供 gameplay、animation、script 后续消费。 |
| fixed-step | `core/time` | 确定 simulation step 累加器,不拥有物理 clock。 |
| application orchestration | `application` | 从 platform timer 取 raw delta,注入 core time,驱动 loop。 |

任何实现若把 game-time 放进 `platform::Timer`,或把 fixed-step 数学留在 `application`,都违反本批次目标。

---

## 3. Public contract

### 3.1 `FixedStepAccumulator`

迁移现有行为,保持回归等价:

- 构造参数:`tickRateHz`, `maxStepsPerFrame`。
- invalid tickRate sanitize 到安全默认值。
- `maxStepsPerFrame == 0` clamp 到 1。
- negative/non-finite frame delta treated as zero。
- `Advance(frameDeltaSeconds)` 返回本帧 fixed steps。
- spiral-of-death cap 后丢弃超预算 backlog。
- `FixedDeltaSeconds()` 返回 `1 / tickRateHz`。
- `InterpolationAlpha()` 返回 `[0,1)`。
- `Reset()` 清空 accumulator。

### 3.2 `GameClock`

建议 public API:

```cpp
namespace duct::time {

struct FrameDelta {
    float rawSeconds = 0.0F;
    float scaledSeconds = 0.0F;
    float gameSeconds = 0.0F;
    std::uint64_t frameIndex = 0;
};

class GameClock {
public:
    void SetPaused(bool paused) noexcept;
    void SetTimeScale(float scale) noexcept;
    [[nodiscard]] auto IsPaused() const noexcept -> bool;
    [[nodiscard]] auto TimeScale() const noexcept -> float;
    [[nodiscard]] auto TotalGameSeconds() const noexcept -> double;
    [[nodiscard]] auto Advance(float rawDeltaSeconds) noexcept -> FrameDelta;
    void Reset() noexcept;
};

} // namespace duct::time
```

Required semantics:

- paused clock produces `scaledSeconds == 0`, keeps `rawSeconds` visible。
- negative/non-finite raw delta treated as zero。
- negative/non-finite scale rejected or sanitized loudly by documented policy; no silent negative time。
- scale `0` is allowed only if equivalent to pause is explicitly documented。
- `TotalGameSeconds` advances by scaled delta only。

### 3.3 Application integration

`game_loop.cpp` must:

- keep platform timer as source of physical delta。
- advance `duct::time::GameClock` once per frame。
- pass the chosen delta into `FixedStepAccumulator` according to explicit contract:
  - fixed simulation should use scaled game delta if pause/slow motion should affect gameplay;
  - if a future subsystem needs unscaled fixed step, add explicit API then, not a hidden branch now。
- preserve current behavior when `paused == false` and `timeScale == 1`。

---

## 4. Implementation steps

1. Create `engine/core/time/` files.
2. Move existing accumulator code from application to core namespace.
3. Add `GameClock` and small value structs.
4. Update `engine/core/CMakeLists.txt` source list and source_group.
5. Update application include and namespace usage.
6. Remove application accumulator source/header from `engine/application/CMakeLists.txt`.
7. Move tests from `tests/unit/application/test_fixed_step_accumulator.cpp` into
   `tests/unit/core/test_time.cpp`; preserve existing test names where possible.
8. Remove `duct_test_fixed_step_accumulator` target from application tests.
9. Add `duct_test_time` target under core tests.
10. Add time benchmark.
11. Update docs and archmap generated outputs if front-matter changes.

---

## 5. Tests

`tests/unit/core/test_time.cpp` must include all existing fixed-step tests:

- fixed delta matches tick rate.
- sub-step frame banks remainder.
- exact step runs once.
- multiple-step catch-up.
- zero delta.
- negative/non-finite delta.
- spiral cap drops backlog.
- interpolation alpha tracks remainder.
- reset clears accumulator.
- invalid tick rate sanitized.
- zero max steps clamped.

Add game-clock tests:

- raw delta visible while paused, scaled delta zero.
- timeScale applies to scaled delta and total game time.
- reset clears total and frame index.
- negative/non-finite delta does not advance.
- invalid scale follows documented policy.
- default clock is unpaused scale 1.

Add application integration smoke if practical:

- current `game_loop` default config produces same fixed-step counts as before for a deterministic delta sequence.

---

## 6. Benchmark

Create `tests/benchmark/core/time/bench_time.cpp`:

- `FixedStepAccumulator::Advance` with small deltas。
- catch-up deltas with cap。
- `GameClock::Advance` paused/unpaused。
- combined game-clock + fixed-step frame path。

Use A1 per-target JSON ENVIRONMENT pattern. Target:

```cmake
duct_bench_core_time
```

Do not put this under `tests/benchmark/math/`.

CMake wiring:

- Ensure `tests/benchmark/CMakeLists.txt` includes `add_subdirectory(core)`.
- Ensure `tests/benchmark/core/CMakeLists.txt` includes `add_subdirectory(time)`.
- The leaf `tests/benchmark/core/time/CMakeLists.txt` must define `_BENCH_OUT_DIR
  "${CMAKE_BINARY_DIR}/benchmark-results"` before `duct_add_gtest(...)` and
  `unset(_BENCH_OUT_DIR)` after the target.

---

## 7. Documentation

Update `02-core-foundation.md`:

- Add Time public surface under `duct::time`。
- Mark `platform::Timer` as physical source, not game clock。

Update application doc:

- Application owns/advances runtime clock state and injects physical delta.
- Application does not define time math.

If front-matter dependency/status changes, run:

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
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-nmake-no-benchmark --output-on-failure -R "duct_test_time|duct_test_render_path_factory|duct_test_event_routing"

.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --preset release-vcpkg-nmake
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset release-vcpkg-nmake --target duct_bench_core_time
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset release-benchmark --output-on-failure -R duct_bench_core_time
python tools/benchmark/collect_results.py --input-dir build/release-nmake/benchmark-results --output build/release-nmake/benchmark-results.json
python tools/benchmark/compare_results.py --gate --results build/release-nmake/benchmark-results.json --baseline-dir docs/reference/benchmark/baselines
```

---

## 9. Stop conditions

Stop and report if:

- moving accumulator to core would introduce dependency from core to application/platform.
- a second public accumulator remains necessary for compatibility.
- game-time pause/scale semantics cannot be agreed without affecting existing loop behavior.
- archmap says core cannot expose `duct::time` without front-matter/model changes that are outside this batch.

---

## 10. DoD

- [ ] `duct::time::FixedStepAccumulator` exists in `engine/core/time/`.
- [ ] `duct::app::FixedStepAccumulator` public type no longer exists.
- [ ] Application uses core time and keeps behavior equivalent at default pause=false/scale=1.
- [ ] GameClock pause/scale contract exists and is tested.
- [ ] Core/application CMake lists updated.
- [ ] Core time unit tests and benchmark added.
- [ ] Docs updated; archmap flow run if required.
- [ ] A2 benchmark gate passes or explicit baseline update is reviewed.
