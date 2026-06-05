<!-- markdownlint-configure-file {"MD024": false, "MD031": false, "MD032": false, "MD036": false, "MD040": false, "MD060": false} -->

# Batch 2 — Application 拥有 JobSystem（runtime 生命周期接入）

> 文档性质：可分发给次级模型执行的任务计划（execution spec）。
> 创建日期：2026-06-05
> 上游路线图：`docs/implementation/job-system-scheduler-foundation-plan.md`（本 spec 是其 Batch 2）。
> **前置条件：Batch 1（`duct_jobs v0`）已验收通过。** 若 `duct_jobs` 尚不存在，停下做 Batch 1。
> 本批次目标：让 `Application` 成为唯一的 `JobSystem` owner，按 `foundation-lifetime.md` 的
> owner/shutdown 顺序装配，并通过 `EngineContext` 以 **borrowed** 方式暴露给 render path / 未来 system。
> **本批次不接 ECS scheduler、不开任何并行、不改渲染逻辑。** 只做"拥有 + 暴露 + 正确关闭"。

---

## 0. 范围

### 0.1 范围内

- `Application::Impl` 持有 `std::unique_ptr<jobs::JobSystem>`，在 core 服务之后 `Initialize`、
  在反向 shutdown 序列中先于它可能触碰的服务 `Shutdown`。
- `EngineContext` 暴露 `jobs::JobSystem*`（非拥有、borrowed）。
- `duct_application` 链接 `duct_jobs`。
- worker 数从显式 `EngineConfig::jobs.workerCount` 启动配置读取（默认 0，表示自动
  `hardware_concurrency - 1`）。
- 启停生命周期测试 + 文档同步。

### 0.2 范围外

- ❌ 不接 ECS（`World`/`System` 不改）。
- ❌ 不在 game loop 里调 `Submit`/`ParallelFor`（除一个可选的 smoke 自检，见 Task 4）。
- ❌ 不改 render path 渲染逻辑。
- ❌ 不做 per-worker allocator、multi-stream ECB。

---

## 1. 执行协议

### 1.1 必读

1. `AGENTS.md`（尤其第 4 条反捷径）
2. `docs/architecture/01-core/foundation-lifetime.md`（owner/borrowed/shutdown 词汇——**核心**）
3. `docs/architecture/05-infrastructure/threading-model.md`（当前 v0 owner 表）
4. `docs/implementation/batch-1-duct-jobs-v0-spec.md`（`JobSystem` API）
5. 现有代码：`engine/application/application.cpp`、`application_internal.h`、`engine_context.h`、`engine_context.cpp`
6. 配置代码：`engine/core/config/engine_config.{h,cpp}`、`tests/unit/core/test_engine_config.cpp`
7. 本文档

### 1.2 完成后报告：同 Batch 1 §1.2。

### 1.3 必须停止升级

- 发现需要在 system 执行里调 JobSystem（那是 Batch 5 ECS 并行，不是本批次）→ 停。
- shutdown 顺序与 `foundation-lifetime.md` 冲突且无法调和 → 停，上报。
- `EngineContext` 的现有传递方式不允许加非拥有指针 → 停，上报实际结构。

---

## 2. 关键事实（已核实，实现照此）

- `Application::Impl` 的成员里已有 `std::unique_ptr<rhi::RHIDevice> rhiDevice`、
  `std::unique_ptr<ApplicationRuntimeState> runtimeState`、`std::unique_ptr<IRenderPath> renderPath`
  （见 `application.cpp`）。`JobSystem` 作为同级 `std::unique_ptr<jobs::JobSystem> jobSystem` 加入。
- shutdown 已是"reverse of init"序列（`application.cpp` 注释 `// Shutdown order: reverse of init`）。
- `EngineContext` 是 borrowed view，**只在 Tick/BuildFrameGraph/resize/Shutdown 调用期间有效**
  （见 `threading-model.md`：不得缓存 context 指针）。JobSystem 指针遵守同样规则。
- 当前 `EngineConfig` 只有 `WindowConfig window{}` 与 `RenderingConfig rendering{}`；parser 只识别
  `[window]` / `[rendering]`，`ParseInt()` 只接受正整数。因此本批次必须显式新增 `[jobs]`
  与非负整数解析，不能假设已有 worker 配置字段或用隐藏 CVar 兜底。
- ⚠️ **创建期顺序陷阱（已核实，必须处理）**：`Application::Create()` 在 `application.cpp` 里
  **先**构造一个临时 `EngineContext`（约 line 205）并调 `CreateRenderPath(...)`（约 line 218），
  **之后**才 `make_unique<Impl>(...)`（约 line 233）。也就是说 **render path 创建发生在 Impl 存在之前**——
  如果 `jobSystem` 是 Impl 成员，render path 创建时它还不存在。本批次必须明确解决这个顺序，
  见 Task 1 的步骤 3。

---

## 3. 任务分解

### Task 1 — 链接 + 拥有 + 解决创建期顺序

1. `engine/application/CMakeLists.txt` 的 `target_link_libraries(... PUBLIC ...)` 加 `duct_jobs`。
2. `Application::Impl` 加成员 `std::unique_ptr<jobs::JobSystem> jobSystem`（最终归宿）。
3. **解决 §2 的创建期顺序陷阱**：在 `Application::Create()` 里，把 JobSystem 构造为一个**局部
   `std::unique_ptr`**，位置在构造临时 `EngineContext`（约 line 205）**之前**：

   ```cpp
   auto jobSystem = std::make_unique<jobs::JobSystem>();
   if (auto r = jobSystem->Initialize(jobDesc); r.IsErr()) return Result<Application>::Err(...);
   // ...构造 EngineContext 时把 jobSystem.get() 填进去（见 Task 3），
   //    使 render path 创建期就能拿到它...
   // 最后构造 Impl 时 std::move(jobSystem) 进去：
   auto impl = std::make_unique<Impl>(..., std::move(jobSystem), ...);
   ```

   这样 render path 在创建期（`CreateRenderPath`）就能通过 context 看到 JobSystem，
   且所有权最终干净地落到 Impl。`Initialize` 失败 `return Err` 终止启动，不静默继续。

验证：编译通过；render path 创建期 context 里 `jobSystem != nullptr`；启动不崩。

### Task 2 — worker 数配置

- 在 `engine/core/config/engine_config.h` 增加 `JobsConfig jobs{}`，字段为
  `std::uint32_t workerCount = 0`（0=自动，自动策略由 `duct_jobs` 统一解释为
  `hardware_concurrency - reserved`）。
- 在配置解析里增加 `[jobs] worker_count = <non-negative integer>`。当前 `ParseInt()` 只接受正整数；
  本任务应补一个非负整数解析 helper（或等价实现）并保持窗口宽高继续使用正整数规则。
- `Application::Create()` 构造 `JobSystemDesc{ workerCount = config.jobs.workerCount, singleThread = false }`。
- runtime CVar/live tuning 不在本批次；需要动态调 worker 数时另开计划，不能把启动配置和运行时调参混在一起。

验证：改配置能改 worker 数（日志打印 `WorkerCount()` 确认）；`worker_count = 0` 走自动策略。
新增/更新 `tests/unit/core/test_engine_config.cpp` 覆盖默认值、`[jobs] worker_count = 0`、
正整数值、负数/非数字返回 `FileCorrupted`。

### Task 3 — EngineContext 暴露（borrowed）

- `EngineContext` 加 `jobs::JobSystem* jobSystem = nullptr`（非拥有）。
- 在构造 context 的地方（Tick/BuildFrameGraph 等）填入 `impl_->jobSystem.get()`。
- 文档/注释标明：**borrowed，不得跨帧/跨 async 缓存**（与 `EngineContext` 其它成员同规则）。

验证：render path 能拿到非空 `jobSystem`（用一句 log 自检，提交后删）。

### Task 4 — Shutdown 顺序（最关键，安全相关）

- 在反向 shutdown 序列里，`jobSystem->Shutdown()` 必须发生在**任何可能还有在飞 job 的服务销毁之前**，
  且在 `profiler::Shutdown()` 之前（job 可能带 profiler scope）。Batch 2 没有真实 job 消费者，
  但顺序契约现在就要定对——否则 Batch 3/4 接入后会出现 use-after-free。
- `Shutdown()` 返回的 `Result` 要检查：残留不可取消任务应 log error（不 crash 退出，但要可见）。

> ⚠️ 这是 use-after-free 风险点：JobSystem 必须先停（join 所有 worker），
> 再销毁 worker 可能引用的任何 Application 拥有的对象。务必与 `foundation-lifetime.md` 对齐。

验证：见 §4。

### Task 5 —（可选）启动 smoke 自检

- 启动后跑一次 `ParallelFor`（如对 1..1000 求和）验证 JobSystem 在真实进程里活着，结果对就 log 一行。
- 这不是真实消费者（Batch 3 才是），只是生命周期 smoke。**可选，做了要能一个开关关掉。**

### Task 6 — 文档同步

- `threading-model.md`：JobSystem 行 → "已落地并由 `Application` 拥有；worker pool 运行；
  ECS 仍 Main-only；尚无并行 system 执行"。owner 表加一行 `JobSystem | Main(owner) | Application 拥有`。
- `12-application.md`（若存在 application 架构文档）：补 JobSystem 进 owned-services 列表。

---

## 4. 验收标准（DoD）

- [ ] `duct_application` 链接 `duct_jobs`，编译通过。
- [ ] 引擎启动时 JobSystem `Initialize` 成功，worker 数符合配置。
- [ ] `EngineConfig` 支持 `[jobs] worker_count`；默认 0、显式 0、正整数和非法值测试覆盖。
- [ ] `EngineContext` 暴露非拥有 `jobSystem`，render path 可见。
- [ ] 引擎正常退出：JobSystem 在依赖它的服务销毁前 `Shutdown`，**无残留 worker、无死锁、无 use-after-free**。
- [ ] 关闭路径在 Debug 下无 ASan/校验报错。
- [ ] 文档 + archmap 同步通过。
- [ ] Linux/WSL 验证通过。

## 5. 验证命令

```powershell
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-vcpkg-nmake
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-nmake --output-on-failure
# 手动跑 runtime-app 启停一轮，看日志无残留 worker / 无报错
archmap check; archmap generate; archmap check --generated; pytest tools/archmap/tests; git diff --check
.\tools\run_wsl_linux_verification.ps1 -Compiler both
```

## 6. 完成后

验收全绿 → 可开 Batch 3（asset_importer 真实消费者）或 Batch 4（ECS scheduler）。
二者不互相阻塞；Batch 3 用独立 JobSystem 实例（工具进程），可与 Batch 4 并行推进。
