<!-- markdownlint-configure-file {"MD024": false, "MD031": false, "MD032": false, "MD036": false, "MD040": false, "MD060": false} -->

# Job System + ECS Scheduler 地基落地计划

> 文档性质：可分发给次级模型执行的任务计划（execution plan，非架构契约）。
> 创建日期：2026-06-05
> 当前基线：core/vulkan/resource 契约硬化阶段。引擎仍是 **Main 单线程顺序** runtime，
> 全 `engine/` 下无任何 job/task/scheduler/thread 源码（已用 `find` 核实，0 行）。
> 核心目标：以**第三方 enkiTS 为执行底座**落地 `duct_jobs` facade，并据此为
> `ecs-scheduler` 打地基——**每一层都先有真实消费者和测试，再开启并行**，避免"地基空转"。
>
> **权威边界**：架构 front-matter / 架构文档仍是仓库契约；本文件是 job system + ECS scheduler
> 的工程路线图，用来规定落地顺序和关键设计决策。具体可执行步骤以各 Batch spec 为准；当实现改变
> public API、依赖、status 或 target 时，必须同步回写架构文档并按 archmap 纪律重生成产物。
> 不允许让本路线图静默覆盖架构契约，也不允许拿旧 planned 文档反向否定已经核实过的 repo 事实。

---

## 0. 为什么是这份计划（先读这段）

旧的 `planned` 文档把 JobSystem/Scheduler 的**意图**写了，但有两个问题：底座无关（没选实现），
且部分内容已过时。本计划按"最工业化"的标准重新拍板，补两件实质缺口：

1. **底座选型决策**：手搓 work-stealing 调度器在高并发下是"跑一万次崩一次"的风险源，
   不符合工业级目标。选定 **enkiTS** 作为执行底座（理由见 §3）。
2. **落地顺序 + 内存模型**：怎么从"0 行"走到"ECS 能并行"，且中途不产生没有消费者的空转地基
   （`CODEBASE_REALITY.md` 反复警告的失败模式），以及 worker 在高并发下的内存/分配策略（§4.5）——
   这是把"能跑"和"工业级"区分开的地方。

> 关键认知：**ECS Scheduler 不是 enkiTS 的功能，是我们自己的领域逻辑。**
> enkiTS 只负责"把一批独立任务铺到核上 + ParallelFor + 等计数器 + 钉线程"；
> 从组件读写关系算出 DAG、分出可并行 bucket、管 ECB sync point，是 scheduler 的职责。
> 这条分工线决定了下面所有的范围切分。

---

## 1. 范围

### 1.1 范围内（本计划交付）

- 新增 vcpkg 依赖 `enkits`，进 `vcpkg.json`。
- 新增 static library target `duct_jobs`（命名空间 `duct::jobs`），层级 **L1**，只依赖
  `duct_core`。这是把 `job-system.md` 契约**落地为代码**的目标，enkiTS 藏在实现里。
- `duct::jobs` facade：`JobSystem` 生命周期（Initialize/Shutdown）、`Submit`、`ParallelFor`、
  `JobCounter`、`PumpMainThreadJobs`、`Wait`、`main_thread`/pinned 提交、确定性单线程测试模式。
- `Application` 拥有唯一 `JobSystem` 实例，按 `foundation-lifetime.md` 的 owner/shutdown 顺序装配。
- `duct_jobs` 的完整单元测试 + 确定性单线程模式测试 + shutdown 契约测试。
- **ECS scheduler 地基（v0，非并行）**：把 `System` 升级为可携带 access 元数据、可注册、
  可被 stage 化执行的形态——但**首发顺序执行**，并行是后续开关。
- 同步更新 `job-system.md`（记录 enkiTS 决策）、`threading-model.md`（worker 真实存在后的状态行）、
  `ecs-scheduler.md`（Batch 4 后只标记顺序 scheduler 子集，不冒充并行契约已完成）。

### 1.2 范围外（明确不做，防止过度工程）

- **不做 fiber**（不引入 marl）。PC 引擎当前不需要"任务内随意阻塞"模型，见 §3。
- **不做 ECS 并行执行的默认开启**。scheduler 先顺序跑通、metadata 先校验，并行是独立后续批次。
- 不做 render 线程、transfer 线程、physics 专用线程——它们在 `threading-model.md` 仍是 planned。
- 不把 GPU backend 调用搬进 worker（违反 RHI ownership，见 §7）。
- 不做 job 优先级抢占、work-stealing 调参等 enkiTS 已自带或暂不需要的高级特性。
- 不重写 `ECB` 的录制 API 语义；Batch 4 会修正 `Playback()` 的静默吞错，让 sync point 能返回
  `Result<void>` 或结构化 report。

---

## 2. 层级与依赖约束

```
L3: ECS Scheduler   ← 本计划后半段（顺序版地基）
     depends_on: ecs, ecs-command-buffer
     final parallel mode depends_on: job-system (= duct_jobs)
L1: duct_jobs (JobSystem facade)   ← 本计划前半段
     直接依赖: duct_core (Result/log/memory/atomics)
     实现内部依赖: enkiTS (PRIVATE link，不漏进 public header)
     被依赖: ecs-scheduler、resource 异步加载、shader 编译、未来 render helper
```

关键规则（与现有 resource v0 计划同款纪律）：

- `duct_jobs` public header **不得**出现 `enkiTS` 任何类型/头。enkiTS 走 PRIVATE link + PIMPL，
  错误统一转 `Result<T>`。这正是 `AGENTS.md` 第 8 条允许薄 wrapper 的情形：
  wrapper 守护**线程所有权 + pinned 策略 + shutdown 契约**这些真实领域不变量，不是无谓套壳。
- `duct_jobs` 只链 `duct_core`，**不链 ecs/scene/rhi**。job 底座不认识上层概念。
- ECS scheduler **顺序版**（Batch 4）不应为了未来并行提前链接 `duct_jobs`。等 Batch 5 真正调用
  `JobSystem::ParallelFor` 时，`duct_ecs` 再新增对 `duct_jobs` 的依赖（方向合法：L3→L1）。

---

## 3. 底座选型决策：enkiTS

候选对比（PC 引擎 job 底座，2026-06 评估）：

| | **enkiTS** ✅ | Taskflow | Google marl |
|---|---|---|---|
| 定位 | 游戏引擎 task scheduler | 通用任务图计算框架 | fiber-based task system |
| License | **zlib**（最宽松，无 attribution） | MIT | Apache-2.0 |
| 钉线程（pinned task） | **原生支持** | 弱，需自己绕 | 支持 |
| API 表面 | 小、显式、贴近裸金属 | 大、DAG 表达力强 | 中、含 fiber 语义 |
| 隐藏分配 | 无 | 有（子流程/图节点） | fiber 栈分配 |
| vcpkg port | `enkits` | `taskflow` | 需 overlay |
| 平台相关汇编 | 无 | 无 | **有（fiber 切换）** |

**选 enkiTS，理由：**

1. **pinned task 是硬需求。** Vulkan submit/present 必须在固定线程；enkiTS 原生能把 task 钉到
   main/指定 worker。很多库没有这个、后期补很痛。
2. **API 小 → facade 干净。** 表面积小，包一层 `duct::jobs` 把 enkiTS 类型完全挡在 public header 外
   是低成本的，符合"薄但守不变量"的 wrapper 边界。
3. **DAG 表达力我们用不上。** 我们的 DAG 在 **ECS scheduler 层**算（从组件读写关系），
   不需要底座提供图。Taskflow 最大的卖点对我们是冗余功能 → 违反"按需、不过度"。
4. **zlib license 对开源最省心。**

**为什么不选 marl：** fiber 模型解决的是"任务内随意阻塞不占 worker"，PC 引擎当前没有这个需求；
fiber 带平台相关汇编、复杂度高、近年维护放缓。属于过度工程，**先不要**。

> 决策回写：本节结论需同步进 `docs/architecture/01-core/job-system.md` 的"Substrate"小节
> （见 §8），让架构契约也记录底座选择，而非停留在底座无关描述。

---

## 4. duct::jobs Facade 接口形状

以 `job-system.md` 的 API Shape 为准，本节把它具体化到可实现。**public header 零 enkiTS 泄漏。**

```cpp
namespace duct::jobs {

struct JobSystemDesc {
    std::uint32_t workerCount = 0;      // 0 = hardware_concurrency - reserved
    bool          singleThread = false; // deterministic test mode
};

struct JobContext {
    std::uint32_t      workerIndex = 0;
    memory::Allocator* scratchAllocator = nullptr; // v0 可为 default/null，占住长期签名
};

class JobCounter {
public:
    JobCounter() noexcept = default;
    [[nodiscard]] bool IsNull() const noexcept { return index_ == 0; }

private:
    std::uint32_t index_ = 0;      // 0 = null, otherwise slot + 1
    std::uint32_t generation_ = 0; // owner slot generation snapshot

    friend class JobSystem;
};

struct JobDesc {
    std::function<void(JobContext&)> body;
    const char*                       debugName = nullptr;
    bool                              mainThreadOnly = false; // → enkiTS pinned task
};

struct ParallelForDesc {
    std::uint32_t count = 0;
    std::function<void(JobContext&, std::uint32_t /*begin*/, std::uint32_t /*end*/)> body;
    std::uint32_t grainSize = 0; // 0 = implementation default
    const char*   debugName = nullptr;
};

class JobSystem {
public:
    auto Initialize(const JobSystemDesc&) -> Result<void>;
    auto Shutdown() -> Result<void>;          // 拒绝新提交→drain/cancel→join→报告残留

    auto Submit(JobDesc) -> Result<JobCounter>;
    auto ParallelFor(ParallelForDesc) -> Result<JobCounter>;
    auto PumpMainThreadJobs() -> Result<void>;
    auto Wait(const JobCounter&) -> Result<void>; // owner 解析 counter；只在声明的 sync point 使用
    [[nodiscard]] bool IsComplete(const JobCounter&) const noexcept;
};

} // namespace duct::jobs
```

facade 必须落实的不变量（这些就是 wrapper 存在的理由）：

- **错误转换**：enkiTS 的失败/非法状态 → `Result<T>` + 合适 `ErrorCode`，绝不静默。
- **shutdown 契约**：拒绝新提交、按策略 drain 或 cancel、join workers、
  **残留不可取消任务报 error 而非静默丢弃**（`job-system.md` 反捷径条款）。
- **析构兜底契约**：`~JobSystem()` 不得吞掉隐式 shutdown 失败；若对象仍需 owner-thread
  shutdown 或 `Shutdown()` 返回 `Err`，析构必须 fatal/terminate，让生命周期错误暴露在发生点。
- **counter 所有权解析**：`JobCounter` 是纯值句柄 `{index,generation}`，不持有 task 指针、
  不自查询完成状态；完成状态只能由 owner `JobSystem::IsComplete(counter)` / `Wait(counter)` 解析。
  空句柄或 generation 失配的过期副本按"已完成"安全处理，绝不悬垂。
- **pinned/main-thread 提交**：`mainThreadOnly` 与 pinned worker 映射到 enkiTS pinned task；
  pinned work 只能由 owner-thread `PumpMainThreadJobs()` 或等待该 pinned counter 本身的
  owner-thread `Wait()` 驱动。owner 等待 regular job 不得隐式执行 unrelated pinned queue。
- **确定性单线程模式**：`singleThread=true` 时 regular 任务在调用线程内同步跑完，供测试用；
  `mainThreadOnly` 仍表示 owner-thread 语义，非 owner single-thread 提交必须失败。

> **热路径分配警告**：`std::function` 在提交路径会堆分配。v0 facade 先用它换清晰度，
> 但**接口必须留出无分配路径**（小缓冲 inline 存储 / 函数指针 + void* arg），
> 否则每帧成千上万次 `Submit` 会变成 malloc 风暴。这是 §4.5 内存模型要解决的。

---

## 4.5 Worker 内存模型（区分"现在定形状" vs "以后填实现"）

"能跑的 job system"和"工业级 job system"的分水岭在**并发下的内存行为**。但这不等于第一批就写
per-worker 线性分配器——**关键区分**：哪些是**接口形状决策**（错过就得重构，Batch 1 必须做对），
哪些是**实现优化**（没有 job storm 之前不写，否则拖慢第一批、属于过早优化）。

### 4.5.1 Batch 1 就要定的形状（cheap to do right, expensive to retrofit）

- **`JobContext` 传进 job body**：携带 `workerIndex` 和 `scratchAllocator*`。
  Batch 1 里 `scratchAllocator` 可以先指向一个简单的 main/default allocator（甚至 nullptr 占位），
  但**这个参数必须在 body 签名里存在**——否则以后加 per-worker allocator 要改所有 job 签名。

  ```cpp
  struct JobContext {
      std::uint32_t      workerIndex;
      memory::Allocator* scratchAllocator;  // v0 可指向 default allocator
  };
  ```

- **Impl slot 表条目 `alignas(64)`**：热原子量按 cache line 对齐填充，避免 false sharing。
  `JobCounter` public 类型保持 8 字节纯值句柄；false-sharing 对齐放在 owner `JobSystem::Impl`
  的 slot 条目上，避免把实现布局泄漏成 public ABI。
- **`Submit` 留出无分配路径的余地**：v0 body 用 `std::function` 换清晰度可以，
  但接口语义上要承认"未来有 inline 小缓冲存储"，不要把"每次提交必然堆分配"焊死进契约。

### 4.5.2 推迟到有真实压力再做的实现（不在 Batch 1）

- **真正的 per-worker `LinearAllocator`**：每 worker 一个、帧末 reset。复用 core 已有的
  `duct::memory::LinearAllocator`。**等 `duct_jobs v0` 稳了、出现真实 job storm 再填进 `scratchAllocator`。**
- **false-sharing 调优的 per-worker 队列状态**：enkiTS 内部已处理，facade 层暂不重复造。
- 理由：现在还没有高频 job 提交，第一目标是把**生命周期 + 调度 + shutdown 契约**跑通。
  过早做 allocator 会拖慢第一批，且没有 benchmark 验证就是凭空优化。

> 一句话：**Batch 1 ship 形状（JobContext / slot 对齐 / 无分配余地），不 ship 实现（真正的 per-worker allocator）。**

### 4.5.3 Multi-stream ECB — 明确属于 Batch 4，不在 job 底座里

当前 `ECB` 是单一 `std::function<void(World&)>` 顺序队列（见 `engine/ecs/ecb.h`），
有两个问题：每条命令一次堆分配、多 worker 并发不安全。工业级做法是**多条逻辑命令流**：
Batch 4 顺序 scheduler 只使用 owner stream 0，但合并/playback 规则按 stream index 设计；Batch 5
真正并行时再把 `JobContext.workerIndex` 映射到对应 stream。

**但这是 `duct_ecs`/scheduler 的问题，不是 job 底座的问题。** 它必须等 System access metadata 出来后再做，
否则就是脱离消费者的过度设计。**归入 Batch 4，与 scheduler sync point 同批落地**；真正的
ECS bucket 并行仍是 Batch 5。sync point 播放时机和多流确定性合并是同一件事的两面。

## 5. 落地顺序：4 个 Batch，Batch 1 后**硬停验证**

`CODEBASE_REALITY.md` 警告的失败模式是"加了没人用的地基，等真用时接口形状不对又重构"。
对策有两层：**(a) 每个 batch 绑定真实消费者**，**(b) batch 之间硬停——Batch 1 必须独立交付、独立验证、
独立成 PR，绝不在第一批里把 ECS scheduler / multi-stream ECB / 真正的 per-worker allocator 一起塞进来。**

> **现在只做 Batch 1。** Batch 2–4 是路线图，等 Batch 1 验收通过、底座稳了再逐个开。

### Batch 1 — `duct_jobs v0`（enkiTS-backed JobSystem facade）← **现在做这个**

交付物：

- vcpkg 加 `enkits`；新增 `engine/jobs/` + `duct_jobs` target（L1，`PUBLIC duct_core` / `PRIVATE enkiTS`）。
- facade：`JobSystem::Initialize/Shutdown`、`Submit`、`ParallelFor`、`JobCounter`、`PumpMainThreadJobs`、`Wait`。
- `JobContext { workerIndex; scratchAllocator* }` 形状到位（§4.5.1），`scratchAllocator` v0 指 default allocator。
- `JobCounter` 是 owner-resolved 纯值句柄；Impl slot 条目 `alignas(64)`（§4.5.1）。
- `singleThread` 确定性模式。
- public header **零 enkiTS 泄漏**（grep 验证）。

消费者：**测试本身**就是 Batch 1 的消费者（单测 + 单线程模式 + shutdown 契约测试）。
不接 ECS、不接 render、不接 Application 生命周期。

验收（DoD）：

- 所有 jobs 单测通过；`singleThread` 模式稳定可复现。
- shutdown 后拒绝新提交；pending job 能被 wait/drain；残留不可取消任务报 error 不静默丢。
- public header grep 不出现 `enkiTS` / `enki` 符号。
- Linux/WSL 可移植性验证通过（enkiTS 跨平台，但早验）。

**→ 到此硬停。验收全绿后再决定是否开 Batch 2。**

---

### Batch 2 — Application 拥有 JobSystem（runtime 生命周期）

- 按 `foundation-lifetime.md` 把 `JobSystem` 装进 `Application::Impl`（它已集中管 config/platform/
  window/input/timer/rhi/runtimeState/renderPath，放这里很自然），定 init/shutdown 顺序。
- `EngineContext` 暴露 `JobSystem*`（borrowed，不得跨 async 缓存）。
- worker 数从显式 `EngineConfig::jobs.workerCount` 启动配置读取；live CVar 调参不在本批次。
- 处理 `Application::Create()` 创建期顺序陷阱：先构造并初始化局部 `JobSystem`，填入创建期
  `EngineContext` 供 render path 创建使用，再 `std::move` 到 `Impl` 成员。
- 验收：引擎启停无残留 worker；watchdog 构建测试通过。

### Batch 3 — 离线真实消费者（`asset_importer` 用 ParallelFor）

- `tools/asset_importer` 的 mesh/submesh/material/texture 批处理用 `ParallelFor` 跑。
  选它的理由：离线、失败风险低、不碰 Vulkan、不碰 ECS mutable world、结果可与顺序版逐位对拍。
- 执行形态必须是：A. 串行预解析不可并发输入与共享状态；B. `ParallelFor` 写 indexed output slots；
  C. 串行 merge/emit。worker 内不得改共享 `AssetDatabase`，不得向共享 vector `push_back`。
- CLI flag / CVar 控制 single-thread vs parallel，便于对拍。
- 验收：并行版与顺序版结果完全一致。
- **注**：asset_importer 是独立可执行工具，自持 `JobSystem` 实例，**不依赖 Batch 2**——
  若想更早验证 `ParallelFor` 真实负载，本 batch 可与 Batch 2 并行甚至提前。

### Batch 4 — ECS Scheduler 顺序版 + multi-stream ECB

把现有 `System`/`World` 升级到能被 scheduler 编排，**先顺序执行，并行是再后面的事**：

- `System` 增加 access 元数据声明（`reads<T>`/`writes<T>`/`reads_resource`/`writes_resource`/
  `before`/`after`/`requires_sync_point`/`main_thread_only`）。当前只有 `virtual void OnUpdate()`。
- stage（PreUpdate/Update/PostUpdate/PreRender/EndFrame）+ DAG build + cycle 检测 +
  确定性拓扑分桶 + sync bucket 插入。**DAG build 是我们自己的领域逻辑，不碰 enkiTS。**
- multi-stream ECB（§4.5.3）与 sync point 合并播放同批落地。
- `ECB::Playback()` 必须改为 `Result<void>` 或结构化 playback report；`Scheduler::Execute()` 必须传播
  sync point 错误，不能继续吞掉 `World` 操作失败。
- `ComponentTypeId`/`ResourceTypeId` 先用 scheduler-local 运行时 token + 注册期单调 id；不得用
  `typeid().hash_code()`，也不得调用不存在的 `StableTypeHash<T>`。
- **执行先走单桶顺序**，暂不调 `ParallelFor`。
- 真实消费者：现有 `ComputeWorldTransforms`、`CameraSystem`、`RenderLightingSystem`
  迁到 scheduler 注册 + 声明 access——立刻暴露真实读写冲突，验证 metadata 设计。
- 验收：现有场景渲染行为不变（顺序等价）；DAG cycle / 未声明 access 能 fail build 报路径。

> **ECS bucket 并行**（在无冲突 bucket 上调 `ParallelFor` + CVar 开关 + 逐帧对拍 + TSan）
> 是 Batch 4 验收稳定后的**独立后续批次**，本计划不展开——并行永远是最后一步，且消费的是
> Batch 4 已被真实 system 验证过的 access 元数据，不是凭空设计的接口。

---

## 6. 反捷径约束（AGENTS.md 第 4 条 — 不可协商）

落地时**禁止**以下任何一种替代真实地基：

- ❌ 把 `std::async` / detached `std::thread` / 临时线程池当作 JobSystem 契约
  （绕过 shutdown、diagnostics、确定性测试模式）。
- ❌ 在 ECS scheduler 存在并强制 access 规则之前，声称现有 ECS/ECB 是 parallel-safe。
- ❌ 让 shutdown 静默丢弃不可取消任务。
- ❌ job body 持有 frame-local 指针、borrowed `EngineContext` 指针、或超出 counter 生命周期的 runtime handle。
- ❌ 从 worker 直接调用 Vulkan/RHI backend-private API（GPU 工作必须 marshal 回 owning render/transfer 域）。
- ❌ 只从模板 query 推断 access set 当作唯一公开契约；system 必须**显式声明** access 供 review 和工具使用。
- ❌ 若 bucket 顺序依赖 OS 线程调度，就不得声称确定性。

---

## 7. GPU / 线程边界（本计划定义，取代旧 threading-model 中冲突处）

- worker **不碰** GPU backend 对象。enkiTS 的 pinned task 只用于"把必须在 main/特定线程跑的
  CPU 工作钉住"，不等于允许在那里调 Vulkan private API。
- present/submit 仍由 render path / Application 在其拥有的线程序列里做（当前仍是 Main）。
- Batch 4 顺序 scheduler 先把 `PreRender` 完成点定义为 renderer-facing 一致性快照边界；
  Batch 5 开 ECS 并行时继续使用同一边界。落地后回写 `threading-model.md` 的 frame interaction 段。

---

## 8. 文档同步清单（archmap 纪律）

> 改架构 front-matter / 依赖 / status / CMake target 后，按 `AGENTS.md` archmap 段运行：
> `archmap check` → `archmap generate` → `archmap check --generated` →
> `pytest tools/archmap/tests` → `git diff --check`
> （若未装为 console script，用 `python -m archmap.cli ...`）

| 文件 | 改动 | 触发 batch |
|---|---|---|
| `vcpkg.json` | 加 `enkits` | Batch 1 |
| `docs/architecture/01-core/job-system.md` | 新增 **Substrate** 小节记录 enkiTS 决策；Batch 1 落地后标记 `status: partial` 并拆清 `Current v0 subset` / `Future target`，`cmake_targets: [] → [duct_jobs]`，加 `path: engine/jobs/` | Batch 1–2 |
| `docs/architecture/05-infrastructure/threading-model.md` | JobSystem 状态行从"无 target"改为"已落地/Application 拥有" | Batch 2 |
| `docs/architecture/01-core/ecs-scheduler.md` | Batch 4 后标记 `status: partial`（或保留 `planned` 并加 `Current sequential subset`），记录 scheduler 顺序执行已落地、并行 dispatch 仍是 Batch 5；`depends_on_planned: [job-system]` 视实际调用关系处理 | Batch 4 |
| `docs/architecture/01-core/04-ecs.md` | `System` 形状变化；Batch 4 不应新增 `duct_jobs` 依赖，Batch 5 真正并行 dispatch 时再记录该依赖 | Batch 4–5 |

**不要手改** `MAP.md` / `architecture.json` / `module-registry.md`——它们是生成产物，改 front-matter 后 regenerate。

---

## 9. 风险与回退

| 风险 | 缓解 |
|---|---|
| enkiTS 接口 / vcpkg port 名变动 | 开搞前核一遍 `enkits` port 与版本；facade 隔离，换底座不动上层。 |
| 并行后出现不确定性 / 竞争 | ECS 并行批用 CVar 开关，随时回退顺序版逐帧对拍；TSan 跑集成测试。 |
| ECS access metadata 设计不全 | Batch 4 先用真实 system 填充并 fail-build 校验，**在开并行前**暴露问题。 |
| 地基空转（最该防的） | §5 每个 batch 绑定真实消费者 + batch 间硬停；任何 batch 若找不到当步消费者，停下重排顺序而非硬上。 |
| 跨平台（Linux/WSL） | Batch 1 即跑 `run_wsl_linux_verification.ps1`，enkiTS 跨平台但需早验。 |

---

## 10. 验收总览（Definition of Done）

- [ ] `enkits` 进 vcpkg，`duct_jobs` 构建通过，public header 无 enkiTS 泄漏（grep 验证）。
- [ ] facade 单测 + 单线程确定性模式 + shutdown 残留报告测试全绿。
- [ ] 一个真实离线任务用 `ParallelFor` 跑通且与顺序版结果一致。
- [ ] `Application` 拥有 JobSystem，启停无残留 worker。
- [ ] ECS scheduler 顺序版跑通现有场景，DAG cycle / 未声明 access 能 fail build 报路径。
- [ ] Batch 5 打开 ECS 并行开关后逐帧等价于顺序版，竞争检测干净。
- [ ] 架构文档 + archmap 生成产物同步通过校验。
- [ ] Linux/WSL 可移植性验证通过。
