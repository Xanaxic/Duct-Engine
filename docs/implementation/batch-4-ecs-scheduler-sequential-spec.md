<!-- markdownlint-configure-file {"MD024": false, "MD031": false, "MD032": false, "MD036": false, "MD040": false, "MD060": false} -->

# Batch 4 — ECS Scheduler 顺序版 + multi-stream ECB

> 文档性质：可分发给次级模型执行的任务计划（execution spec）。
> 创建日期：2026-06-05
> 上游路线图：`docs/implementation/job-system-scheduler-foundation-plan.md`（本 spec 是其 Batch 4）。
> **前置条件：Batch 1（`duct_jobs v0`）+ Batch 2（Application 拥有 JobSystem）已验收通过。**
> 这是路线图顺序约束，不是 Batch 4 的代码依赖许可：本批次顺序 scheduler 不应 include/link
> `duct_jobs`，真正的 `duct_ecs -> duct_jobs` 依赖留到 Batch 5 并行 dispatch。
> 本批次目标：把现有 `System`/`World` 升级到能被 scheduler 编排——System 声明 access 元数据、
> scheduler 建 stage DAG、检测冲突、确定性分桶——**但首发顺序执行，绝不开并行**。
> 同时把当前 `std::function` 顺序 ECB 升级为多逻辑流命令缓冲 + sync point 确定性合并播放。
>
> **本批次的并行能力是 OFF 的。** ECS bucket 真正调 `ParallelFor` 是验收稳定后的独立后续批次（Batch 5，本 spec 不展开）。
> 这样做的原因：先让真实 system 把 access 元数据填上、把读写冲突暴露出来、确认 DAG 正确，
> 再在已验证的元数据上开并行——而不是凭空设计并行接口。

---

## 0. 范围

### 0.1 范围内

- `System` 升级：增加 access 元数据声明（`reads<T>`/`writes<T>`/`reads_resource`/`writes_resource`/
  `before`/`after`/`requires_sync_point`/`main_thread_only`）。
- `Scheduler`：stage（PreUpdate/Update/PostUpdate/PreRender/EndFrame）+ system 注册 + DAG build +
  cycle 检测 + 确定性拓扑分桶 + sync bucket 插入 + **顺序执行**。
- ECB 多流化：把当前单一 `std::function` 队列升级为多条逻辑命令流，sync point 按确定性顺序合并播放。
  Batch 4 顺序执行只使用 owner stream 0；Batch 5 才把 `JobContext.workerIndex` 映射到 worker stream。
  **同时修正现有 ECB 的错误吞没**：当前 `Playback()` 丢弃 `World` 操作返回的 `Result`
  （见 `ecs-command-buffer.md` Current State + `engine/ecs/ecb.h`）。Batch 4 必须让 `Playback()` 返回
  `Result<void>` 或结构化 playback report，失败命令**不得静默吞没**（AGENTS 第 3 条 + ECB Target Contract）。
- 现有 system（`ComputeWorldTransforms`、`CameraSystem`、`RenderLightingSystem` 等）迁到 scheduler 注册并声明 access。
- DAG 构建/冲突/分桶的单元测试 + 现有场景行为不变的回归。

### 0.2 范围外

- ❌ **不调 `JobSystem::ParallelFor` 执行 system**（顺序版！并行是 Batch 5）。
- ❌ 不新增 `duct_ecs -> duct_jobs` link 依赖；如果实现觉得必须引用 `jobs::JobSystem`，停下上报。
- ❌ 不改 `duct_jobs` API。
- ❌ 不改 render path 渲染算法（只改 system 被调度的方式）。
- ❌ 不引入新第三方库。

---

## 1. 执行协议

### 1.1 必读

1. `AGENTS.md`（尤其第 4 条反捷径、components-pure-data）
2. `docs/architecture/01-core/ecs-scheduler.md`（Scheduler planned 契约——**本 spec 落地它**）
3. `docs/architecture/01-core/ecs-command-buffer.md`（ECB 契约）
4. `docs/architecture/05-infrastructure/threading-model.md`（sync point / 一致性边界）
5. 现有代码：`engine/ecs/world.{h,cpp}`、`system.{h,cpp}`、`ecb.{h,cpp}`、`component_traits.h`；
   现有 system：`engine/scene/systems/`、`engine/camera/`、`engine/rendering/scene_renderer/`（找 `RenderCameraSystem`/`RenderLightingSystem`）
6. 本文档

### 1.2 完成后报告：同 Batch 1 §1.2，外加"现有场景渲染回归是否逐帧一致"。

### 1.3 必须停止升级

- 想用 `JobSystem::ParallelFor` 真正并行执行 system → **停**，那是 Batch 5，不是本批次。
- 某现有 system 的真实读写无法用 `reads<T>`/`writes<T>` 表达 → 停，上报，可能要扩元数据模型。
- DAG 出现无法消解的 cycle（两个 system 互相 before/after，或读写互锁）→ 停，上报冲突路径。
- 改 ECB 内部表示会破坏现有 `ECB::AddComponent`/`RemoveComponent`/`CreateEntity`/`DestroyEntity`
  录制语义 → 停，先确认兼容策略。`Playback()` 返回 `Result<void>` 是本批次预期内的 public API
  修正，不属于禁止项。

---

## 2. 关键事实（已核实）

- 当前 `System` 只有 `explicit System(World&)` + `virtual void OnUpdate() = 0`，无返回值、无元数据。
- 当前 `ECB` 是 `std::function<void(World&)>` 顺序队列 + PIMPL，命令逐条堆分配；
  对外 API：`CreateEntity`/`DestroyEntity`/`AddComponent<T>`/`RemoveComponent<T>`/`Playback`/`Clear`/`IsEmpty`。
- `World` 是 EnTT 封装，组件操作返回 `Result<...>`。无 system 注册 API、无 scheduler。
- `ComponentTraits<T>` 已存在，但当前只包含编译期 bool trait（zeroable/trivial/blittable/destructor/tag），
  没有 id/name/hash 字段；access type id 必须由 Task 1 明确定义。
- 现有 system 当前在 render path / application 里**直接顺序调用** `OnUpdate()`。

---

## 3. 设计契约

### 3.1 Access 元数据（System 如何声明）

每个 scheduled system 必须显式声明它读/写哪些组件与资源。**不得只靠模板 query 隐式推断**
（AGENTS 反捷径 + `ecs-scheduler.md`）。推荐形状（实现可调整，但必须是"显式声明、可被 scheduler 读取"）：

```cpp
namespace duct::ecs {

struct SystemAccess {
    // 用 scheduler-local type identity helper 收集的组件 type id 集合
    std::vector<ComponentTypeId> reads;
    std::vector<ComponentTypeId> writes;
    std::vector<ResourceTypeId>  readsResource;
    std::vector<ResourceTypeId>  writesResource;
    std::vector<SystemId>        before;   // 本 system 必须在这些之前
    std::vector<SystemId>        after;    // 本 system 必须在这些之后
    bool requiresSyncPoint = false;        // 执行后强制 ECB 播放 / barrier
    bool mainThreadOnly = false;           // 即使 access 无冲突也只在 owner 线程跑
};

class System {
public:
    explicit System(World& world);
    virtual ~System() = default;
    virtual void OnUpdate(/* 后续可加 ExecContext */) = 0;
    // 新增：system 声明自己的 access。默认空 = 必须显式覆写（空且无 OnUpdate 副作用才合法）。
    [[nodiscard]] virtual SystemAccess DeclareAccess() const = 0;
protected:
    World& world_;
};

} // namespace duct::ecs
```

> 用 `reads<T>()`/`writes<T>()` 辅助构造器收集 `ComponentTypeId` 比手填 vector 更安全，二选一皆可，
> 但**对外语义是"显式声明"**。`ComponentTypeId`/`ResourceTypeId` 的来源见 Task 1；不得把
> `ComponentTraits<T>` 当成 id provider，也不得调用不存在的 `StableTypeHash<T>`。

### 3.2 Stage 与 DAG build

固定 5 个 stage（顺序固定）：`PreUpdate → Update → PostUpdate → PreRender → EndFrame`。
每个 stage 内 scheduler 做：

1. 校验 system id 唯一。
2. 建显式 `before`/`after` 边。
3. 加冲突边：write/write 同组件、read/write 同组件、resource 同理。
4. cycle 检测 → 有环返回 `Result<...>::Err` 并附环路径。
5. 确定性拓扑排序 → buckets（**bucket 顺序不依赖 worker 可用性 / OS 调度**）。
6. 在需要处插入 sync bucket（ECB 播放 / `requiresSyncPoint` / `mainThreadOnly` 边界）。

### 3.3 执行（顺序版 —— 本批次的硬约束）

- scheduler 把 bucket **一个接一个顺序执行**，bucket 内 system 也顺序调 `OnUpdate()`。
- **不调 `JobSystem::ParallelFor`**。JobSystem 已被 Application 拥有（Batch 2），但本批次 scheduler 不使用它执行 system。
  Batch 4 的 scheduler public API / constructor 不应要求 `jobs::JobSystem*`；Batch 5 真正并行时再扩展执行上下文。
- sync point 处播放合并后的 ECB（见 3.4）；播放失败必须让 `Scheduler::Execute()` 返回 `Err`。
- `PreRender` 完成 = renderer-facing 一致性快照边界（渲染读 ECS 的安全点）。

### 3.4 Multi-stream ECB

当前 ECB 每命令一次 `std::function` 堆分配，且并发不安全。升级为：

- 每条逻辑 stream 一条**紧凑命令流**记录结构变更（create/destroy/add/remove），用 POD 命令 +
  类型擦除数据块，而不是 `std::function`。
- Batch 4 顺序执行只写 owner stream 0；不得为了预分配 worker streams 而依赖 `duct_jobs` 或 worker count。
- scheduler 在 sync point 按**确定性顺序（stream index 升序，流内保持提交序）**合并播放所有流 →
  回放顺序与调度无关。Batch 5 并行时 `stream index == JobContext.workerIndex`。
- Batch 4 顺序执行下只有一条活跃流，但**合并逻辑和接口现在就要正确**，否则 Batch 5 开并行时回放顺序不确定 → 非确定性 bug。
- 保留 `ECB` 现有的**录制** API（`AddComponent<T>`/`RemoveComponent`/`CreateEntity`/`DestroyEntity`）语义；
  只换内部表示 + 增加 logical stream 维度 + sync point 合并。
- **错误策略（强制，不可保留 v0 的静默吞错）**：当前 `Playback()` 返回 `void` 并**丢弃** `World`
  操作返回的 `Result`（见 `engine/ecs/ecb.cpp` 与 `ecs-command-buffer.md` Current State）。Batch 4 **必须**
  把回放改成 `Playback() -> Result<void>`（或返回结构化 playback report），失败命令**不得静默吞掉**——
  这是 `AGENTS.md` 第 3 条 + `ecs-command-buffer.md` Target Contract 的硬要求。改对外签名是**预期内**的，
  不是"兼容性例外"；调用方（scheduler sync point）必须检查该 `Result`。本批次默认策略是
  `Scheduler::Execute()` 立即返回 `Err` 并停止后续 system，除非调用点已经显式定义 recoverable 边界。
- 失败诊断要能定位到 entity、component 类型、命令来源（`ecs-command-buffer.md` Playback Rules）。
  若一次 sync point 有多条命令失败，按确定性顺序汇总报告，不止报第一条。

---

## 4. 任务分解

### Task 1 — SystemId / ComponentTypeId 标识

- **先把事实摆正**：当前 `ComponentTraits<T>`（`engine/ecs/component_traits.h`）**只有编译期 bool 标志，
  没有任何 id/name/hash 字段**。所以"复用现有 hash"无现成可用——本任务要**定义**标识来源，且必须 review 通过。
- 新增 scheduler-local type identity helper（例如 `engine/ecs/scheduler_type_id.h`，仍归
  `duct_ecs` 所有），定义：
  - `ComponentTypeId` / `ResourceTypeId` 是进程内运行时调度 id，不持久化、不写入资产/存档/scene。
  - 类型 key 用无 RTTI 的静态 token，例如 `template<class T> const void* RuntimeTypeToken() noexcept`
    返回函数内 `static const char` 的地址；注册表把 token 映射为单调递增 id。
  - id 分配发生在 scheduler/access 注册阶段；同一类型在同一进程内多次取 id 必须一致，不同类型必须不同。
  - 诊断可携带调用点提供的 `debugName`，但 debug name 不是 identity source。
- 若未来 editor/tooling/serialization 需要跨运行稳定 component/resource identity，先引入显式稳定类型名
  （例如组件注册表里的 `"duct.scene.LocalTransform"`），再用现有 `core::StableTypeHash(std::string_view)`
  计算稳定 hash。当前 `core` 没有 `StableTypeHash<T>`，不得在本批次假设它存在。
- **禁止**：`typeid(T).hash_code()` / `std::type_info` 派生 id（跨编译器不稳、AGENTS 反捷径），
  不要使用 EnTT `entt::type_hash` 作为持久或跨运行契约，也不要新造第三套 hash。
- `SystemId`：注册时分配，进程内稳定即可。
- 验证：`duct_ecs` 编译通过；同一类型多次取 id 一致、不同类型 id 不同；grep 确认无
  `typeid(`、`hash_code`、`StableTypeHash<T>`。

### Task 2 — System access 元数据

- 按 §3.1 给 `System` 加 `DeclareAccess()`（纯虚或带默认）+ `SystemAccess` 结构。
- 加 `reads<T>()`/`writes<T>()` 辅助（可选）。
- 验证：编译通过；一个 dummy system 能声明 access。

### Task 3 — Scheduler：注册 + DAG build + cycle 检测

- 新增 `engine/ecs/scheduler.{h,cpp}`（`duct_ecs` 内，或独立 `duct_ecs_scheduler` target——
  优先放 `duct_ecs` 内避免过早拆 target；若拆，更新 `engine/CMakeLists.txt` + 架构文档）。
- API：`RegisterSystem(stage, System&)` / `AddDependency(before, after) -> Result<void>` /
  `Build() -> Result<void>` / `Execute() -> Result<void>`。
- `Build()` 实现 §3.2 的 1–6 步；cycle / 未声明 access → `Err` 带路径。
- 验证：见 Task 6 的 DAG 测试。

### Task 4 — Multi-stream ECB 升级

- 按 §3.4 改 `engine/ecs/ecb.{h,cpp}`：内部命令流 + logical stream 维度 + sync point 确定性合并播放。
- 保持 `AddComponent<T>`/`RemoveComponent`/`CreateEntity`/`DestroyEntity` 录制语义；`Playback()`
  改为 `Result<void>` 是本批次要求，所有调用点必须检查返回值。
- 验证：现有 ECB 测试更新后仍绿；新增"多流合并回放顺序确定"和"回放失败返回错误且不吞错"测试。

### Task 5 — 现有 system 迁移到 scheduler（顺序执行）

- 把 `ComputeWorldTransforms`、`CameraSystem`、`RenderLightingSystem`（及其它现有 system）
  迁到 scheduler 注册，各自实现 `DeclareAccess()`（**这一步会真实暴露读写冲突——记录下来**）。
- 把当前 render path / application 里**直接调 `OnUpdate()`** 的地方换成 `scheduler.Execute()`，
  并检查 `Result<void>`；失败路径要携带 stage/system/sync point 信息向上返回或显式 log error。
- **顺序执行，行为必须与迁移前逐帧一致。**
- 验证：场景预览渲染回归（见 §5）。

### Task 6 — 测试

- DAG 单测：唯一性、before/after 边、读写冲突边、cycle 检测报路径、确定性分桶（同输入同 bucket 序）。
- ECB 单测：多流合并回放顺序确定、与旧录制语义兼容、`Playback()` 失败返回错误且诊断可定位。
- Scheduler/ECB 集成单测：sync point playback 失败时 `Scheduler::Execute()` 返回 `Err`，
  后续 system 不继续执行（除非测试明确覆盖 recoverable 边界）。
- 回归：现有 scene/camera/renderer 测试仍绿；场景预览逐帧一致。
- 验证：`ctest -R 'ecs|scene|scheduler|camera'` 全绿。

### Task 7 — 文档同步

- `ecs-scheduler.md`：不要直接把 `status: planned → v0` 当作完整契约已满足。本批次只落地
  顺序 scheduler 子集；front-matter 用 `status: partial`（或保留 `planned` 并新增
  `Current sequential subset`），正文明确并行 dispatch / `ParallelFor` bucket execution 仍是 Batch 5。
- `ecs-command-buffer.md`：更新为 multi-stream 命令流 + sync point 合并；说明 Batch 4 只用 owner stream 0。
- `threading-model.md`：ECS 行更新为"scheduler 顺序执行已落地；并行 OFF"。
- `04-ecs.md`：`System` 形状变化；明确 Batch 4 仍不依赖 `duct_jobs`。如果代码必须新增该依赖，
  先停止并修订本 spec，不要把"引用 `duct_jobs` 头但不调用"作为铺路改动。

---

## 5. 验收标准（DoD）

- [ ] `System` 支持显式 access 声明；未声明 access 的 scheduled system 会 fail build。
- [ ] Scheduler 建 stage DAG、检测 cycle 并报路径、确定性分桶（同输入 → 同 bucket 序）。
- [ ] `ComponentTypeId`/`ResourceTypeId` 使用 scheduler-local runtime token + 注册期 id；无 RTTI hash、
  无 `StableTypeHash<T>` 假接口。
- [ ] 现有 system 全部迁到 scheduler 注册并声明 access；读写冲突已记录在报告里。
- [ ] **执行是顺序的**：scheduler 不调 `ParallelFor`（grep 确认 `engine/ecs/scheduler.cpp` 无 `ParallelFor`）。
- [ ] `duct_ecs` 未新增 `duct_jobs` link 依赖；`engine/ecs/scheduler.*` 不 include `engine/jobs/**`。
- [ ] `Scheduler::Execute() -> Result<void>`；sync point `ECB::Playback()` 失败会向上传播，不吞错。
- [ ] multi-stream ECB：多流合并回放顺序确定；Batch 4 不依赖 worker count；旧录制语义兼容、测试绿。
- [ ] 场景预览渲染**逐帧一致**于迁移前（截图/数值回归）。
- [ ] DAG/ECB/回归测试全绿，重复稳定。
- [ ] 文档 + archmap 同步通过。
- [ ] Linux/WSL 验证通过。

## 6. 验证命令

```powershell
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-vcpkg-nmake
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-nmake -R 'ecs|scene|scheduler|camera' --output-on-failure

# 确认没有偷偷开并行（应无输出）
rg -n "ParallelFor|JobSystem" engine/ecs/scheduler.cpp

archmap check; archmap generate; archmap check --generated; pytest tools/archmap/tests; git diff --check
.\tools\run_wsl_linux_verification.ps1 -Compiler both
```

## 7. 完成后 — Batch 5（本 spec 不展开）

Batch 4 顺序版验收稳定后，**独立的** Batch 5 才开 ECS bucket 并行：
在"access set 证明无冲突且非 `mainThreadOnly`"的 bucket 上调 `JobSystem::ParallelFor`，
bucket 边界 `Wait(JobCounter)`，sync point 按 `JobContext.workerIndex` 合并播放 multi-stream ECB；用 CVar `ecs.parallel`
控制开关，并行结果与顺序版**逐帧对拍**，TSan 跑集成测试。
并行永远是最后一步，且消费的是 Batch 4 已被真实 system 验证过的 access 元数据——这是整条路线的收尾，不是起点。
