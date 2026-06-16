# Batch D0 — SimulationDomain 调度接缝（设计 spec）

> **面向 agent 执行者：** 本文件是 **设计阶段 spec**（目标 / 架构 / 设计决策 / 范围 /
> 接缝）。经 owner 审核后，在同一文件内展开为逐 Task/Step 的可执行计划。
>
> **执行顺序：** 本 spec 必须先于 Batch D 网络复制试点落地。Batch D 的复制系统壳依赖这里锁定的
> `SimulationDomain` API 与 `SimulationStep` 发布契约。

## 目标

把 `ApplicationRuntimeState` 里硬编码的 `VelocityIntegrator + ecs::Scheduler` 固定步调度接缝，抽成
`duct::ecs::SimulationDomain`：

- simulation 系统通过 `SimulationDomain::RegisterSystem(Stage, System&)` 注册，而不是继续塞进
  `ApplicationRuntimeState` 成员。
- 每个固定步由 `SimulationDomain::Step(fixedDt, tick)` 统一发布 `SimulationStep.fixedDeltaSeconds`
  与 `SimulationStep.tick`，再驱动已有 `Scheduler::Execute()`。
- `SimulationStep.interpolationAlpha` 保持由 game loop 在渲染侧逐帧发布，不进入 fixed-step domain。
- 系统执行后的错误统一经 `System::LastError()` 聚合，替代 game loop 对
  `VelocityIntegrator::LastError()` 的硬编码检查。

验收标准：application 现有固定步行为不变；`VelocityIntegrator` 仍推进权威 `Transform` 并标 dirty；
`game_loop.cpp` 不再直接持有/执行 simulation scheduler，也不再知道某个具体 simulation system 的错误接口。

## 当前代码事实

这些事实基于 2026-06-16 仓库状态，执行前仍应再用 `rg`/源码核对一次：

| 事实 | 当前位置 |
|---|---|
| `ApplicationRuntimeState` 硬持有 `VelocityIntegrator` 与 `ecs::Scheduler`，旁边有 PILOT SEAM 注释 | `engine/application/internal/application_internal.h` |
| `Application::Create` 构造 integrator、scheduler，注册 `Stage::Update` 后 `Build()` | `engine/application/application.cpp` |
| fixed-step loop 手动发布 `SimulationStep.fixedDeltaSeconds/tick`，再 `simulationScheduler->Execute()` | `engine/application/game_loop.cpp` |
| `interpolationAlpha` 在 fixed-step loop 之后逐帧发布，注释明确不要固定为 fixed-step 值 | `engine/application/game_loop.cpp` |
| get-or-create helper 只存在于 app-internal `AcquireSimulationStep(World&)`，因为 `SetSingleton` 会重置已有值 | `engine/application/internal/simulation_step_publish.*`、`engine/ecs/world.h` |
| `Scheduler` 已提供 `RegisterSystem` / `Build` / `Execute`，排序由 Stage + DAG + access metadata 负责 | `engine/ecs/scheduler.*` |
| `SystemAccess` 已有 `requiresSyncPoint` / `mainThreadOnly` 字段 | `engine/ecs/system.h` |
| `System` 没有通用错误接口；`VelocityIntegrator` 独有 `LastError()` | `engine/ecs/system.h`、`engine/scene/systems/velocity_integrator.*` |
| `duct_ecs` 已依赖 `duct_core`，因此可引用 `core::Result` 与 `time::SimulationStep`，不会形成反向依赖 | `engine/ecs/CMakeLists.txt`、`engine/core/time/simulation_step.h` |

## 架构决策

1. **`SimulationDomain` 放在 `duct_ecs`，不新增模块。**
   它是 ECS 调度领域边界，不是 application 设施。`duct_ecs` 依赖 `duct_core` 已成立，引用
   `time::SimulationStep` 不会引入环。把模拟感知放进 `duct_ecs` 的理由是：它管理的是 `World` 内的
   fixed-step resource 发布与 `ecs::System` 调度接缝，而不是 runtime 会话、render interpolation、platform loop
   或项目策略；若拆成“通用 Domain + application 侧发布 SimulationStep”，会把同一个固定步契约拆回 app-private
   glue，正是本 spec 要消除的接缝漂移。不要创建 `duct_simulation` 或 `duct_project` 类似的新 target。

2. **API 锁定为 `RegisterSystem(Stage, System&)` / `Build()` / `Step(fixedDt, tick)`。**
   `SimulationDomain` 是现有 `Scheduler` 的领域封装，不是新调度器。它不引入 phase priority、依赖 DSL、
   system registrar、插件注册表或并行执行模型。排序继续由 `Stage`、`SystemAccess`、`Scheduler` 的 DAG 负责。

3. **`Step()` 不接收 alpha。**
   `SimulationStep.interpolationAlpha` 是 render-side per-frame 混合因子，生命周期和 fixed-step 的 `dt/tick`
   不同。`SimulationDomain::Step(float fixedDt, std::uint64_t tick)` 只发布 fixed-step 状态；game loop 在
   fixed-step 之后继续用同一个 singleton 发布 alpha，即使本帧没有执行 fixed-step 也要更新。

4. **把 get-or-mutate 提升为 `World::GetOrCreateSingleton<T>()`。**
   这是正经 ECS 基础原语，不应留在 `duct_application` 私有 helper，更不应在 `SimulationDomain` 里复刻。
   语义必须是：已有则返回已有实例；不存在才用传入参数构造并插入；绝不重置已有 singleton。

5. **`System::LastError()` 进入基类，默认返回 `Ok()`。**
   `OnUpdate()` 仍保持 `void`，避免本 batch 重切 scheduler 执行签名。`SimulationDomain::Step()` 在
   `Scheduler::Execute()` 成功后，按注册顺序查询每个系统的 `LastError()`，返回第一个 `Err`。这把
   `VelocityIntegrator` 的特例提升为所有 simulation system 的统一契约。

6. **错误优先级固定。**
   `Step()` 先发布 `SimulationStep`，再调用 `Scheduler::Execute()`。如果 scheduler 返回 `Err`，直接返回；
   只有 scheduler 成功后才聚合 `System::LastError()`。不要吞掉 scheduler/ECB 错误，也不要把 system error 记录成日志后继续
   `Ok()`。

7. **`SimulationDomain` 借用系统，不拥有系统。**
   与 `Scheduler` 现状一致，`RegisterSystem` 接收 `System&`，system 必须活得比 domain 长。
   application 可以继续拥有 `VelocityIntegrator`，但不再拥有 scheduler；后续 Batch D 的 replication system 壳也按同样
   方式由测试装置或上层 runtime 拥有。

8. **application runtime 只保留一个 simulation domain 接缝。**
   `ApplicationRuntimeState` 不能继续新增 `replicationCaptureSystem`、`physicsSystem` 这类硬编码成员链。
   本 batch 后 runtime state 允许持有 `SimulationDomain` 与当前必需的 system 对象；新增 simulation system 必须经
   domain 注册。

## Public API 草案

新增 `engine/ecs/simulation_domain.h/.cpp`：

```cpp
namespace duct::ecs {

class SimulationDomain {
public:
    explicit SimulationDomain(World& world);
    ~SimulationDomain();

    SimulationDomain(const SimulationDomain&) = delete;
    SimulationDomain& operator=(const SimulationDomain&) = delete;

    [[nodiscard]] auto RegisterSystem(Stage stage, System& system) -> SystemId;
    [[nodiscard]] auto Build() -> Result<void>;
    [[nodiscard]] auto Step(float fixedDeltaSeconds, std::uint64_t tick) -> Result<void>;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace duct::ecs
```

`Step()` 行为必须等价于：

1. `auto& step = world.GetOrCreateSingleton<time::SimulationStep>();`
2. `step.fixedDeltaSeconds = fixedDeltaSeconds;`
3. `step.tick = tick;`
4. `auto executed = scheduler.Execute(); if (executed.IsErr()) return executed;`
5. 遍历注册系统，返回第一个 `system.LastError().IsErr()`；否则 `Ok()`。

`System` 基类新增：

```cpp
[[nodiscard]] virtual auto LastError() const -> Result<void>;
```

返回值建议按值返回，默认实现 `Result<void>::Ok()`。`VelocityIntegrator` 改为 override 该接口；内部仍可保存
`lastError_`，但对外不再提供只有 application 知道的特殊错误路径。

`World` 新增：

```cpp
template <typename T, typename... Args>
auto GetOrCreateSingleton(Args&&... args) -> T&;
```

实现使用 `registry_.ctx().find<T>()` 查找，存在则返回 `*ptr`；不存在才 `insert_or_assign` 或等价 emplace。
必须加测试证明第二次调用不会重置已有字段，尤其覆盖 `SimulationStep.interpolationAlpha` 不被 fixed-step 发布抹掉。

## 代码范围

| 文件 | 动作 | 要点 |
|---|---|---|
| `engine/ecs/world.h` | 修改 | 添加 `GetOrCreateSingleton<T>()`，保留 `SetSingleton` 的 reset 语义。 |
| `engine/ecs/system.h/.cpp` | 修改 | 引入 `Result<void>`，添加默认 `LastError()`。 |
| `engine/ecs/simulation_domain.h/.cpp` | 创建 | 封装 `Scheduler`、注册系统表、`SimulationStep` 发布与错误聚合。 |
| `engine/ecs/CMakeLists.txt` | 修改 | 加入 `simulation_domain.cpp`，必要时更新 public headers 安装/分组。 |
| `engine/application/internal/application_internal.h` | 修改 | 用 `std::unique_ptr<ecs::SimulationDomain>` 替代 `simulationScheduler`。保留 system ownership。 |
| `engine/application/application.cpp` | 修改 | 创建 domain，注册 `VelocityIntegrator`，调用 `Build()`。 |
| `engine/application/game_loop.cpp` | 修改 | fixed-step 调 `simulationDomain->Step(dt, tick)`；渲染侧 alpha 继续单独发布。 |
| `engine/application/internal/simulation_step_publish.*` | 删除或降级 | app-private helper 不再需要；若删除则同步 CMake 和测试。 |
| `engine/scene/systems/velocity_integrator.*` | 修改 | `LastError()` override `ecs::System::LastError()`。 |
| `tests/unit/ecs/*` | 新增/修改 | 覆盖 `GetOrCreateSingleton`、`SimulationDomain::Step`、错误聚合。 |
| `tests/unit/application/*` | 修改 | 原 `AcquireSimulationStep` 测试迁移到 ECS singleton/domain 行为测试。 |
| `docs/architecture/01-core/04-ecs.md` | 修改 | 记录 `SimulationDomain` 与 singleton get-or-create API。 |
| `docs/architecture/05-infrastructure/12-application.md` | 修改 | application 不再拥有裸 scheduler，固定步经 ECS domain。 |
| `docs/architecture/CODEBASE_REALITY.md` | 修改 | 更新 fixed-step domain 接缝状态，移除“SimulationDomain 未落地”的当前事实。 |

## 测试要求

最少覆盖：

- `World::GetOrCreateSingleton<T>()` 首次创建、再次返回同一实例、不会重置字段。
- `SimulationDomain::Step()` 发布 `fixedDeltaSeconds/tick` 后系统能从 `SimulationStep` singleton 读到它。
- `SimulationDomain::Step()` 不修改既有 `SimulationStep.interpolationAlpha`。
- `SimulationDomain::Build()` 透传 scheduler build 错误。
- `SimulationDomain::Step()` 透传 scheduler execute/ECB 错误。
- 两个 registered system 都有 `LastError()` 时，返回注册顺序中的第一个错误。
- `VelocityIntegrator` 仍可经 domain 推进 `Transform` 并标 dirty。
- game loop alpha 发布路径在零 fixed-step 帧仍能更新 alpha。

## 验证命令

```powershell
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --preset debug-vcpkg-nmake
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-vcpkg-nmake --target duct_test_ecs_scheduler
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-vcpkg-nmake --target duct_test_application
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-nmake-no-benchmark --output-on-failure -R "duct_test_ecs|duct_test_application|duct_test_scene"
git diff --check
```

最终合入前仍应跑：

```powershell
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-vcpkg-nmake
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-nmake-no-benchmark --output-on-failure
```

## 停止条件

遇到以下情况停止并回报，不要用临时结构绕过去：

- 需要把 alpha 塞进 `SimulationDomain::Step()` 才能跑通。
- 想在 `SimulationDomain` 内复刻 app-private `AcquireSimulationStep` 逻辑，而不是提升到 `World`。
- 想继续在 game loop 里硬编码检查某个具体 system 的 `LastError()`。
- 想把复制/物理/脚本 system 继续追加成 `ApplicationRuntimeState` 的调度特例。
- 为了 ordering 需求引入新的 phase-priority 或自制调度器，而不是使用已有 `Stage`/`SystemAccess`/`Scheduler`。

## Commit slicing 建议

1. `feat(ecs): add get-or-create singleton primitive`
2. `feat(ecs): add simulation domain`
3. `refactor(app): route fixed-step simulation through domain`
4. `docs(ecs): document simulation domain seam`
