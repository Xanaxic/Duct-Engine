<!-- markdownlint-configure-file {"MD024": false, "MD031": false, "MD032": false, "MD036": false, "MD040": false, "MD060": false} -->

# Batch 1 — `duct_jobs v0`：enkiTS-backed JobSystem facade

> 文档性质：可分发给次级模型执行的任务计划（execution spec）。
> 创建日期：2026-06-05
> 上游路线图：`docs/implementation/job-system-scheduler-foundation-plan.md`（本 spec 是其 Batch 1 的展开）。
> 当前基线：引擎 `engine/` 下 0 行 job/thread/scheduler 代码；`enkits` 已在 `extern/vcpkg/ports/enkits`
> （version 1.11#3，license Zlib，CMake target `enkiTS::enkiTS`），无需 overlay port。
> 本批次目标：落地 L1 基础设施 `duct_jobs`，把 enkiTS 藏在 `duct::jobs` facade 之后，
> public header **零 enkiTS 泄漏**，错误统一走 `Result<T>`。**不接 ECS、不接 render、不接 Application。**

---

## 0. 范围（务必先读）

### 0.1 范围内

- vcpkg.json 加 `enkits` 依赖。
- 新增 `engine/jobs/` 目录 + `duct_jobs` static library target（L1，`PUBLIC duct_core` / `PRIVATE enkiTS::enkiTS`）。
- `duct::jobs` facade：`JobSystem`（`Initialize`/`Shutdown`/`Submit`/`ParallelFor`/
  `PumpMainThreadJobs`/`Wait`）、`JobCounter`、
  `JobContext`、`JobDesc`、`ParallelForDesc`、`JobSystemDesc`。
- `singleThread` 确定性模式（任务在调用线程内同步跑完）。
- 新增 error codes（见 Task 1）。
- 完整单元测试（含确定性模式、shutdown 契约、并行求和正确性）。
- include-boundary 规则；架构文档 front-matter 同步。

### 0.2 范围外（做了就是越界，必须停下升级）

- ❌ 不碰 `engine/ecs/`、`engine/scene/`、`engine/rendering/`、`engine/application/`、`tools/`。
- ❌ 不实现真正的 per-worker `LinearAllocator`（Batch 1 只定 `JobContext` 形状，`scratchAllocator` 指 default）。
- ❌ 不实现 multi-stream ECB、ECS scheduler、DAG（属 Batch 4）。
- ❌ 不接任何真实消费者（asset_importer 是 Batch 3）。
- ❌ 不引入 enkiTS 以外的第三方库。
- ❌ 不用 `std::async`/裸 `std::thread`/异常/RTTI。

---

## 1. 给次级模型的统一执行协议

### 1.1 必读文件（按顺序）

1. `AGENTS.md`（非协商规则，尤其第 3 条 `Result<T>`、第 4 条反捷径、第 8 条薄 wrapper）
2. `docs/architecture/CODEBASE_REALITY.md`（real vs ghost）
3. `docs/architecture/01-core/job-system.md`（JobSystem planned 契约——本 spec 落地它）
4. `docs/architecture/05-infrastructure/threading-model.md`（线程边界词汇）
5. `docs/engineering/agent-coding-guidelines.md` + `docs/engineering/project-coding-overrides.md`
6. 本文档

按任务额外读：

| 任务 | 额外阅读 |
|---|---|
| Task 1 error codes | `engine/core/error/error_code.h`（枚举末尾追加，勿改既有值顺序） |
| Task 2 target | `engine/platform/CMakeLists.txt`（target 模板）、`engine/CMakeLists.txt`（add_subdirectory 转发）、`extern/vcpkg/ports/enkits/usage` |
| Task 3 facade 头 | `engine/core/error/result.h`、`engine/core/memory/allocator.h`（`memory::Allocator` 接口） |
| Task 4 facade 实现 | enkiTS 头：`enkiTS/TaskScheduler.h`（`enki::TaskScheduler`、`ITaskSet`、`IPinnedTask`、`TaskSetPartition`） |
| Task 6 测试 | `cmake/DuctTests.cmake`（`duct_add_gtest`）、任一 `tests/unit/**/CMakeLists.txt` |
| Task 7 include boundary | `tools/check_include_boundaries.py` |

### 1.2 每个任务完成后必须报告

- 修改文件列表（按目录分组）
- 新增/修改的 public API（签名、类、枚举值）
- 是否改 CMake target / link 关系
- 是否新增第三方依赖
- 新增测试名 + CTest label
- 实际执行的验证命令 + 完整输出
- 未完成 / 阻塞 / 后续风险

### 1.3 必须停止并升级的情况

- 需要在 `engine/ecs|scene|rendering|application` 或 `tools/` 改代码 → 越界，停。
- enkiTS 的某能力（如 `ParallelFor` 的 partition 语义）与本 spec 描述不符 → 停，上报实际 API。
- public header 无法避免出现 enkiTS 类型 → 停，这是设计信号，上报。
- 测试失败且 30 分钟内无法定位 → 停。

---

## 2. 文件布局（本批次新增）

```
engine/jobs/
├── CMakeLists.txt          ← Task 2
├── job_system.h            ← Task 3（唯一 public 头，零 enkiTS）
├── job_system.cpp          ← Task 4（PIMPL，include enkiTS）
├── job_types.h             ← Task 3（JobDesc/ParallelForDesc/JobSystemDesc/JobContext/JobCounter）
└── jobs.h                  ← Task 3（伞头，仅 #include 上面两个，供下游用）

tests/unit/jobs/
├── CMakeLists.txt          ← Task 6
├── job_system_test.cpp     ← Task 6
├── parallel_for_test.cpp   ← Task 6
└── shutdown_test.cpp       ← Task 6
```

> 命名空间统一 `duct::jobs`。文件 `snake_case`。类型 `PascalCase`。私有成员 `camelCase_`。

---

## 3. Public API 契约（job_types.h + job_system.h，零 enkiTS）

实现者照抄这个形状。**public 头里不得出现 `enki::`、`#include <enkiTS/...>`、或任何 enkiTS 类型。**

```cpp
// engine/jobs/job_types.h
#pragma once
#include "engine/core/error/result.h"
#include "engine/core/memory/allocator.h"
#include <cstdint>
#include <functional>

namespace duct::jobs {

// 传入每个 job body 的上下文。Batch 1 只定形状，scratchAllocator v0 指向 default allocator。
struct JobContext {
    std::uint32_t      workerIndex = 0;
    memory::Allocator* scratchAllocator = nullptr; // v0: default allocator；Batch 后续换 per-worker linear
};

struct JobSystemDesc {
    std::uint32_t workerCount = 0;     // 0 = hardware_concurrency - 1（保留主线程）
    bool          singleThread = false; // true = 确定性测试模式：普通任务在调用线程内同步跑完
};

struct JobDesc {
    std::function<void(JobContext&)> body;
    const char*                      debugName = nullptr;
    bool                             mainThreadOnly = false; // → enkiTS pinned task
};

struct ParallelForDesc {
    std::uint32_t                                       count = 0;
    std::function<void(JobContext&, std::uint32_t /*begin*/, std::uint32_t /*end*/)> body;
    std::uint32_t                                       grainSize = 0; // 0 = 实现默认分块
    const char*                                         debugName = nullptr;
};

// 完成句柄：**纯值类型**（{index, generation}，同 EntityHandle/ResourceHandle 模式）。
// 不持有指针、不自查询——完成状态由 owner JobSystem 解析（见 JobSystem::IsComplete/Wait），
// 与 `World::IsEntityValid(handle)` 的所有权模型一致。
// slot 回收时 generation++：任何过期副本在 owner 端查到 generation 不匹配 → 视为"早已完成"，绝不悬垂。
// 注意：false-sharing 对齐在 Impl 的 slot 表条目上做（每条目 alignas(64)），**不在这个 8 字节句柄上**。
class JobCounter {
public:
    JobCounter() noexcept = default;
    [[nodiscard]] bool IsNull() const noexcept { return index_ == 0; } // 仅判空，不查完成状态
private:
    friend class JobSystem;
    std::uint32_t index_ = 0;      // 0 = 空句柄（owner 视为已完成）
    std::uint32_t generation_ = 0; // owner 用它与 slot 表当前 generation 比对
};

} // namespace duct::jobs
```

```cpp
// engine/jobs/job_system.h
#pragma once
#include "engine/jobs/job_types.h"
#include <memory>

namespace duct::jobs {

class JobSystem {
public:
    JobSystem();
    // 析构只做兜底清理；正常路径必须显式 Shutdown() 并检查 Result。
    // 若隐式 Shutdown 失败或需要 owner-thread shutdown，析构必须 fatal。
    ~JobSystem();
    JobSystem(const JobSystem&) = delete;
    JobSystem& operator=(const JobSystem&) = delete;

    auto Initialize(const JobSystemDesc& desc) -> Result<void>;
    auto Shutdown() -> Result<void>;        // 拒绝新提交 → drain/cancel → join → 残留报 error
    [[nodiscard]] bool IsInitialized() const noexcept;
    [[nodiscard]] std::uint32_t WorkerCount() const noexcept; // 含主线程；singleThread 模式返回 1

    auto Submit(JobDesc desc) -> Result<JobCounter>;
    auto ParallelFor(ParallelForDesc desc) -> Result<JobCounter>;
    auto PumpMainThreadJobs() -> Result<void>; // owner-thread-only pinned work pump
    auto Wait(const JobCounter& counter) -> Result<void>; // owner 解析 counter；singleThread 立即 Ok
    // 完成查询由 owner 做（counter 是纯值，不自查询）。空/过期 generation → true（已完成）。
    [[nodiscard]] bool IsComplete(const JobCounter& counter) const noexcept;

private:
    class Impl;                       // PIMPL：Impl 里才 include enkiTS
    std::unique_ptr<Impl> impl_;
};

} // namespace duct::jobs
```

### 3.1 契约语义（实现必须满足）

| 行为 | 契约 |
|---|---|
| `Initialize` 二次调用 | 返回 `Err(AlreadyExists, ...)`，不重复建 scheduler。 |
| 未 `Initialize` 就 `Submit` | 返回 `Err(...)`，不 crash。 |
| `Shutdown` 后 `Submit` | 返回 `Err(...)`（拒绝新提交）。 |
| `Shutdown` 残留不可取消任务 | 报 `Err`，**不静默丢弃**（AGENTS 反捷径）。 |
| 隐式析构清理失败 | `~JobSystem()` 只能作为兜底；若对象仍需要 owner-thread shutdown，或隐式 `Shutdown()` 返回 `Err`，必须 fatal/terminate，不能吞掉错误后继续析构 scheduler。 |
| `singleThread = true` | 普通 `Submit`/`ParallelFor` body 在调用线程内同步执行完毕；`Wait` 立即 Ok；`WorkerCount()==1`。结果必须与多线程逐位一致。`mainThreadOnly` 不被 single-thread 模式降级，非 owner 提交必须失败。 |
| `mainThreadOnly` job | 映射 enkiTS pinned task，钉在 scheduler owner 线程；single-thread 模式也保留 owner-thread 语义。 |
| `PumpMainThreadJobs` | 只能由 `Initialize()` 所在线程调用；非 owner 线程不能 pump pinned work。若刚执行的 pinned job 失败，返回 `JobExecutionFailed`，但保留 slot failure 供后续 `Wait()` 观察。 |
| 非 owner 等待 pinned job | 若 unfinished `mainThreadOnly` job 需要 owner pump，`Wait()` 返回 `Err(JobWaitFailed, ...)`，不得在错误线程执行。 |
| `JobContext::scratchAllocator` | v0 永不为 null：指向一个有效 default allocator（`memory::DefaultAllocator` 或等价）。 |
| job body 抛异常 | facade 捕获并记录 failed slot；inline path 返回 `JobExecutionFailed`，worker path 由 `Wait()`/`Shutdown()` 返回 `JobExecutionFailed`。 |

---

## 4. 任务分解（按顺序执行，每个任务独立可验证）

### Task 1 — Error codes

在 `engine/core/error/error_code.h` 枚举**末尾**追加（勿改既有值顺序，注释分组）：

```cpp
    // Jobs (Batch 1+)
    JobSystemNotInitialized,
    JobSystemAlreadyInitialized,
    JobSystemShuttingDown,
    JobSubmitFailed,
    JobWaitFailed,
    JobExecutionFailed,
```

若 `error_code.cpp` 有 `ErrorCode → string` 的 switch，必须同步加这 5 个分支（漏了会编译警告/失败）。
验证：`duct_core` 单独编译通过。

### Task 2 — `duct_jobs` target + 目录骨架

1. 建 `engine/jobs/`，放空骨架 `job_types.h` / `job_system.h` / `job_system.cpp` / `jobs.h`。
2. 写 `engine/jobs/CMakeLists.txt`（模板照 `engine/platform/CMakeLists.txt`）：

```cmake
find_package(enkiTS CONFIG REQUIRED)

add_library(duct_jobs STATIC
    job_system.cpp
    job_system.h
    job_types.h
    jobs.h
)

target_include_directories(duct_jobs PUBLIC ${PROJECT_SOURCE_DIR})
target_compile_features(duct_jobs PUBLIC cxx_std_20)

# enkiTS 是 PRIVATE：不得泄漏给 duct_jobs 的消费者
target_link_libraries(duct_jobs PUBLIC duct_core)
target_link_libraries(duct_jobs PRIVATE enkiTS::enkiTS)

target_compile_definitions(duct_jobs PUBLIC
    $<$<CONFIG:Debug>:DUCT_DEBUG>
    $<$<CONFIG:RelWithDebInfo>:DUCT_DEVELOPMENT>
    $<$<CONFIG:Release>:DUCT_RELEASE>)
if(WIN32)
    target_compile_definitions(duct_jobs PUBLIC DUCT_PLATFORM_WINDOWS)
elseif(UNIX AND NOT APPLE)
    target_compile_definitions(duct_jobs PUBLIC DUCT_PLATFORM_LINUX)
endif()

duct_set_target_warnings(duct_jobs)
duct_target_precompiled_headers(duct_jobs)
# source_group(...) 照 platform 模板
```

3. `engine/CMakeLists.txt` 在 `add_subdirectory(platform)` 之后加 `add_subdirectory(jobs)`。
4. `vcpkg.json` 的 `dependencies` 数组加 `"enkits"`（紧邻 `"entt"` 即可）。

验证：`cmake --preset debug-vcpkg-nmake` configure 通过，`duct_jobs` 空目标能 build。

### Task 3 — Public 头（照 §3 抄）

写 `job_types.h` + `job_system.h`（内容见 §3），`jobs.h` 只 `#include` 这两个。
**此时不写实现逻辑，函数体留 `// TODO Task 4` 占位但保证签名编译通过**（或 .cpp 里给桩）。
验证：`duct_jobs` 编译通过；`rg -i 'enki' engine/jobs/job_types.h engine/jobs/job_system.h engine/jobs/jobs.h` **无输出**。

### Task 4 — `job_system.cpp`（PIMPL，enkiTS 实现）

`JobSystem::Impl` 在 .cpp 里 `#include <enkiTS/TaskScheduler.h>`，持有 `enki::TaskScheduler scheduler_`。

实现要点：

- **`Initialize`**：构造 `enki::TaskSchedulerConfig`，`numTaskThreadsToCreate = workerCount==0 ? (hw-1) : workerCount`；
  `singleThread` 时记录标志，不启动额外线程。二次 Initialize 返回 `Err(JobSystemAlreadyInitialized)`。
- **`Submit`**：把 `JobDesc.body` 包成 `enki::ITaskSet`（单 set，size=1）或 `enki::IPinnedTask`（当 `mainThreadOnly`）。
  在 task 执行体里构造 `JobContext{ workerIndex=threadnum, scratchAllocator=defaultAlloc_ }` 传给 body。
  `singleThread` 模式直接同步调用 body。**在 slot 表里分配一个 slot**（见下"生命周期"），
  返回 `JobCounter{ index=slot+1, generation=slot 当前 generation }`。
- **`ParallelFor`**：用 `enki::ITaskSet`，`SetSize=count`、`MinRange=grainSize`（0 表示实现默认分区）。
  enkiTS 回调签名是 `(TaskSetPartition range, uint32_t threadnum)` → 转成 `body(ctx, range.start, range.end)`。
  同样分配 slot、返回值 counter。
- **`PumpMainThreadJobs()`**：显式 owner-thread pump。只有调用 `Initialize()` 的线程能执行它；
  非 owner 调用返回 `JobWaitFailed`，不得执行 pinned queue。若 pump 执行的 pinned job 抛异常，
  返回 `JobExecutionFailed`，slot failure 仍保留给后续 `Wait()` / `Shutdown()` 观察。
- **`Wait(counter)`**：owner 解析 counter——`counter.IsNull()` 或 generation 与 slot 不匹配（已回收）→ 立即 `Ok`；
  否则取该 slot 的 enkiTS task 指针。owner-thread `Wait()` 只有在等待的 counter 本身是 unfinished
  `mainThreadOnly` job 时才可以 pump pinned work；等待普通 job 不得顺手执行 unrelated pinned queue。
  非 owner 线程等待 unfinished `mainThreadOnly` job 必须返回 `JobWaitFailed`，不得调用 `RunPinnedTasks()`。
  `singleThread` 模式下 regular job 已同步完成；`mainThreadOnly` 非 owner 提交在 `Submit()` 阶段失败。
- **`IsComplete(counter)`**：同样 owner 解析——空/过期 generation → `true`；否则查 slot 对应 task 的完成标志。
- **`Shutdown`**：置 shuttingDown 标志（之后 `Submit` 返 `Err(JobSystemShuttingDown)`）→ 等待/取消在飞任务 →
  `scheduler_.WaitforAll()` + 析构 → 残留不可取消任务返回 `Err`。
- **生命周期（slot 表，这是 JobCounter 安全的关键）**：Impl 持有一张 slot 表
  `std::vector<Slot>`，每个 `Slot` **`alignas(64)`**（false-sharing 对齐在这里，不在 counter 上），
  含 `{ generation, enki::ICompletable* task, 完成标志 }` + 一个 freelist。
  Submit/ParallelFor 从 freelist 取 slot；task 完成且无人再 Wait 后回收 slot 并 `generation++`
  （使旧 counter 自动失效）。enkiTS task 对象生命周期必须 ≥ 其完成——由 slot 持有其存储/指针保证，
  **不要悬垂、不要用裸指针当 counter**。
- `defaultAlloc_`：Impl 持有一个 `memory::DefaultAllocator`，`JobContext::scratchAllocator` 指它。

> enkiTS API 细节以 `enkiTS/TaskScheduler.h` 实际为准。若签名与上面不符，**按实际实现并在报告里记录差异**，
> 不要为了贴合本 spec 去 hack。

验证：`duct_jobs` 编译链接通过。

### Task 5 —（合并入 Task 4，无独立产物）

`JobSystem::IsComplete(counter)` 实现：owner 解析 counter——`counter.IsNull()`（index_==0）或其
`generation_` 与 slot 表当前 generation 不匹配（slot 已回收）→ 返回 `true`（视为已完成）；
否则查 slot 对应 task 的完成标志。**counter 本身不含指针、不自查询**（见 §3 JobCounter 说明）。

### Task 6 — 单元测试

用 `cmake/DuctTests.cmake` 的 `duct_add_gtest`，建 `tests/unit/jobs/`，`LIBS duct_jobs`，`LABELS unit`。
最少覆盖：

| 测试文件 | 用例 |
|---|---|
| `job_system_test.cpp` | Initialize/Shutdown 正常；二次 Initialize 报错；未 init 时 Submit 报错；`WorkerCount()>=1`。 |
| `parallel_for_test.cpp` | `ParallelFor` 对 100000 元素数组求和，结果 == 顺序求和；单线程模式结果一致；grainSize=0 覆盖完整 range 且无重叠/漏段。 |
| `shutdown_test.cpp` | Shutdown 后 Submit 返回 `Err(JobSystemShuttingDown)`；提交一批任务后 Shutdown 能 join 完成，无残留 worker、无死锁。 |

> 并行正确性测试用**原子累加或分块求和**，不要用裸 `+=`（那本身就是 data race，测不出东西）。

验证：`ctest --preset debug-nmake -R 'jobs' --output-on-failure` 全绿；重复跑 10 次稳定（确定性）。

### Task 7 — include boundary + 文档同步

1. 按 `tools/check_include_boundaries.py` 的既有规则给 `engine/jobs/**` 加边界：
   只允许 include `engine/core/**`、`engine/jobs/**`、标准库；**.cpp 可 include enkiTS，.h 不可**。
2. 架构文档同步（触发 archmap，见 §6）：
   - `docs/architecture/01-core/job-system.md`：**不要**直接把 `status: planned → v0` 当作"契约已满足"。
     当前 Target Contract 还承诺 priority、dependency counter、cancellation token、access 声明、debug hooks——
     Batch 1 **都没实现**。诚实做法（避免 planned-as-implemented 陷阱，AGENTS 第 4 条）：
     - front-matter 用 `status: partial`（或保留 `planned` 并在正文标注已落地子集），`cmake_targets: [] → [duct_jobs]`，加 `path: engine/jobs/`。
     - 正文拆成两节：**"Current v0 subset"**（明确只有 Initialize/Shutdown/Submit/ParallelFor/
       PumpMainThreadJobs/Wait/JobCounter/singleThread/mainThreadOnly + shutdown 残留报告）和 **"Future target"**（priority/cancellation/
       dependency counter/access 声明/debug hooks 仍未实现）。
     - 新增 **Substrate** 小节：底座 = enkiTS（vcpkg `enkits`, Zlib），facade 隔离，public header 零泄漏。
   - `docs/architecture/05-infrastructure/threading-model.md`：JobSystem 状态行从"无 target"
     改为"`duct_jobs` 已落地（L1），尚未接入 Application/ECS"。

验证：见 §5 / §6。

---

## 5. 验收标准（Definition of Done）

- [ ] `vcpkg.json` 含 `enkits`；configure 时 enkiTS 被解析。
- [ ] `duct_jobs` 在 `debug-vcpkg-nmake` 下 build 通过（Windows）。
- [ ] `rg -i 'enki' engine/jobs/*.h`（仅 .h）**无输出** —— public header 零泄漏。
- [ ] `JobContext` 含 `workerIndex` + `scratchAllocator`；`JobCounter` 是 8 字节纯值句柄，Impl slot 条目 `alignas(64)`。
- [ ] `ParallelFor` 求和测试 == 顺序求和；`singleThread` 模式结果一致且可重复 10 次。
- [ ] Shutdown 后 Submit 返回 `Err(JobSystemShuttingDown)`；shutdown 无死锁、无残留 worker。
- [ ] 所有 jobs 单测在 `ctest -R jobs` 全绿。
- [ ] include-boundary 检查通过；archmap 文档同步通过（§6）。
- [ ] Linux/WSL 可移植性验证通过。

---

## 6. 验证命令

```powershell
# 构建
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --preset debug-vcpkg-nmake
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-vcpkg-nmake

# 测试（jobs 子集）
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-nmake -R jobs --output-on-failure

# public header 泄漏检查（应无输出）
rg -i "enki" engine/jobs/job_system.h engine/jobs/job_types.h engine/jobs/jobs.h

# include boundary
python tools/check_include_boundaries.py

# archmap（改了 job-system.md / threading-model.md front-matter 后）
archmap check; archmap generate; archmap check --generated; pytest tools/archmap/tests; git diff --check
# 若无 console script：python -m archmap.cli check 等

# Linux 可移植性
.\tools\run_wsl_linux_verification.ps1 -Compiler both
```

> **不要手改** `MAP.md` / `architecture.json` / `module-registry.md`——改 front-matter 后 regenerate。

---

## 7. 完成后

Batch 1 验收全绿即**硬停**，向上级报告后再开 Batch 2（`docs/implementation/batch-2-application-owns-jobsystem-spec.md`）。
此时 `duct_jobs` 是一个**无消费者但完全自洽**的 L1 模块——这是有意的：Batch 2/3 才接消费者。
