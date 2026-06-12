# Plan: Frustum Culling v0 — JobSystem 的首个真实消费者

> 状态：草案 / 待审。本文件是实施计划，不是架构契约。落地后按需更新
> `IMPLEMENTATION_STATUS.md` 与相关架构文档。

## 目标（一句话）

让刚打好地基的 JobSystem 第一次被真实代码踩上：用 `ParallelFor` 做 view-frustum
culling，把不可见物体在 draw command 收集前剔除掉。这同时填补 CODEBASE_REALITY
3c 节列出的「无视锥剔除」与「JobSystem 无消费者」两个信号。

## 为什么是这个任务（设计依据）

- JobSystem 当前在 `application`/`runtime-app` 中**零引用**（已核实），是个孤岛。
  加高级特性前必须先让它被真实负载验证一次，否则是在猜接口。
- frustum culling 是天然 data-parallel、无共享写、收益可测量的负载。
- **所需数据全部已存在**（已逐个核实，无幽灵依赖）：
  - `duct::math::BuildFrustumFromViewProjection(vp)` — `engine/core/math/geometry.h:183`
  - `duct::math::TransformAABB(m, aabb)` — `geometry.h:79`
  - `duct::math::TryCullAABBs(span<AABB>, Frustum, span<uint8_t>)` — `engine/core/math/culling.h:13`
  - `mesh.GetBoundingBox()` 返回 local-space `AABB` — `mesh_resource.h:65`
  - `LocalToWorld.matrix` — `engine/scene/components/transform.h:18`
  - `RenderViewData.viewProjectionMatrix` — `render_camera.h:17`

## 已确认的决策（来自 owner）

1. 可见性结果归属：**独立 CullingSystem + ECS 组件**（不塞进 SceneRenderer 私有，
   也不旁挂 RenderViewData）。更接近未来 render graph 形状。
2. 首个并行路径：**ParallelFor 做 frustum cull**（重心放在并行，不是先接生命周期）。
3. 包围盒精度：**world-space AABB**（`TransformAABB` 保守包围，旋转物体偏保守但安全）。
4. JobSystem 校验范围：**加进 `ValidateRenderingContext`，不加进 `ValidateRenderDeviceContext`**
   （工业化裁决，依据见下）。
5. ParallelFor body 实现：**body 内联 6-plane 测试、无错误通道**；`TryCullAABBs` 作为
   single-thread 回退与测试 oracle 共用（工业化裁决，依据见下）。

## 两个工业化裁决（已核实代码，非推断）

**裁决 A — JobSystem 校验放在 rendering 层而非 device 层。**
代码库已有现成的两层校验契约（`engine_context.cpp`）：
- `ValidateRenderDeviceContext`（`:7`）只验 RHI + gpuBridge —— triangle / textured_quad
  这类 bring-up path 用（`triangle_render_path.cpp:148`、`textured_quad_render_path.cpp:267`）。
- `ValidateRenderingContext`（`:17`）额外验 window + 资源服务 + 场景服务（world / sceneWorld /
  cameraSystem）—— scene_preview 这类完整场景 path 用（`scene_preview_render_path.cpp:561`、`:903`）。

JobSystem 是**场景并行 culling** 的前提，不是裸三角形的前提。顺着既有分层，把
`jobSystem` 加进 `ValidateRenderingContext`（与 world / cameraSystem 同档），**不**碰
`ValidateRenderDeviceContext`。这样 bring-up path 不受影响，完整场景 path 在 context 边界
上拿到 JobSystem 非空保证——契约声明在边界，比 CullingSystem 构造点局部检查更正统、与现有
模式一致。

**裁决 B — ParallelFor body 不引入错误通道，且生产路径只有一条。**
工业 job system 的 body 应是纯计算、无跨线程错误传播。`TryCullAABBs` 唯一的失败是
output mask size 不匹配，而主线程提交前 `mask.resize(bounds.size())` 已保证 size，body 内
不该再有失败路径。因此：
- ParallelFor body 内对每个 AABB 直接做 6-plane 正向角点测试、写 `mask[i]`（无 Result）。
- **生产路径永远只走 `ParallelFor` + 这一个 body**。JobSystem 单线程模式下 `ParallelFor`
  会 inline 执行同一个 body（`RunInlineParallelFor`，`job_system.cpp:1069` 跑用户 body，
  **不会**自动调 `TryCullAABBs`），结果与多线程完全一致。**不**用 `WorkerCount()==1`
  分支去切换到 `TryCullAABBs` —— 那会让生产代码出现两条 cull 实现，正是漂移风险。
- `TryCullAABBs`（`culling.h:13`）**只做单元测试 oracle**：作为独立的第二实现，单测断言
  它与并行 body 结果逐位一致。它不进 CullingSystem 生产路径。

## 关键架构约束（必须遵守）

- **EnTT 视图迭代非线程安全**：不能在 `ParallelFor` 内调用 `ForEachEntityWith`。
  因此数据流必须是三段式：
  1. 主线程串行遍历 ECS，把每个候选 entity 的 world-space AABB 收集进**连续 POD 数组**；
  2. `ParallelFor` 在该 POD 数组上并行算 visibility mask（无 ECS 触碰、无共享写）；
  3. 主线程按 mask 把可见性写回 ECS 组件 / 可见列表。
- 全程 `Result<T>`，无 bool/nullptr 错误信号，无静默回退（AGENTS.md 非协商规则 3）。
  例外：ParallelFor body 是纯计算无错误通道（见裁决 B），错误只在提交 / Wait 边界产生。
- JobSystem 生命周期：单线程回退路径已内建（`singleThread` / `count==0` 走 inline），
  CullingSystem 在 inline 模式下退化为串行 `TryCullAABBs`，行为与并行路径一致。

## 实施步骤

### 步骤 0 — JobSystem 接入 application 生命周期（承重前提）

**关键事实（已核实）**：`CreateRenderPath` 在 `application.cpp:218` 调用，而
`make_unique<Impl>` 在 `:233` —— render path 创建时 `Impl` 尚不存在。render path setup
拿到的服务来自 `:205` 处的**局部 `EngineContext`**，其指针指向 `ApplicationRuntimeState`
（`application_internal.h:32`）持有的对象。因此 JobSystem 必须放进 `ApplicationRuntimeState`，
**不能**放进 `Impl`（否则配线时拿不到指针）。

- 在 `ApplicationRuntimeState`（`application_internal.h:32`）加 `jobs::JobSystem jobSystem;`
  （值成员，紧邻 vfs / world 等其它服务）。
- 在 `application.cpp:186` 创建 runtimeState 后、`CreateRenderPath` 之前，
  `runtimeState->jobSystem.Initialize(jobs::JobSystemDesc{})`，`IsErr` 则返回错误。
- 两处 `EngineContext` 构造（`:47` Impl::BuildEngineContext、`:205` Create 局部）
  都加 `.jobSystem = &runtimeState(_)->jobSystem`。
- `EngineContext`（`engine_context.h:43`）加 forward decl `namespace duct::jobs { class JobSystem; }`
  与字段 `jobs::JobSystem* jobSystem = nullptr;`。
- `ValidateRenderingContext`（`engine_context.cpp:17`）加 `if (!context.jobSystem) Err(...)`
  （见裁决 A —— 只动 rendering 层校验）。
- **CMake**：`duct_application` 当前**未**链接 `duct_jobs`（`CMakeLists.txt:29-43`）。
  `ApplicationRuntimeState` 值持有 `jobs::JobSystem` 需要完整类型，必须加 `duct_jobs`。
- 析构顺序（正常退出）：`~Application`（`application.cpp:256`）已先 `renderPath_->Shutdown` +
  `renderPath_.reset()`（`:269`，CullingSystem 随 path 销毁）、再 `gpuBridge.reset()`（`:271`）。
  在 `:269` 之后、`:271` 之前插入 **owner 线程显式 `runtimeState_->jobSystem.Shutdown()`
  并检查 Result**（此时 culling 已销毁、无人再提交 job；显式取 Result 是为报告未完成 job）。
- **不在 `Create()` 早退路径手动 Shutdown**（明确决策，非遗漏）：`runtimeState` 在 `Create()`
  里是局部 `unique_ptr`，任一早退点析构它 → `ApplicationRuntimeState` 析构 → 值成员
  `jobSystem` 析构器在**同一 owner 线程**跑隐式 Shutdown（`job_system.cpp:1101`）。且
  Initialize 刚成功、未提交任何 job，隐式 Shutdown 必返回 Ok、不 Fatal。RAII 已正确兜底；
  在每个早退点手插 Shutdown 反而制造漏配/顺序出错面。工业化正解是让 RAII 工作。
- 文件：`application_internal.h`、`application.cpp`、`engine_context.h`、`engine_context.cpp`、
  `engine/application/CMakeLists.txt`
- 验收：引擎启动/退出无 Fatal；`WorkerCount() > 0`；正常退出 Shutdown 返回 Ok。

### 步骤 1 — 新增可见性结果组件

- 新组件 `engine/scene/components/render_visibility.h`：
  `struct RenderVisibility { bool visibleThisFrame = true; };`
  - **缺省 `= true`**：CullingSystem 漏跑、未接入某 path、或单测单独跑 SceneRenderer 时，
    物体默认可见，不会凭空消失（保守正确）。
  - 命名用 `RenderVisibility` 而非 `Visibility`，避免与 `MeshRenderer.visible`
    （`mesh_renderer.h:16`，作者/编辑器层开关）语义混淆。两者是不同概念，AND 关系。
- 纯数据组件，无逻辑。
- **CMake**：`engine/scene/CMakeLists.txt` 是手写文件列表且有**两份**（约 L3-19 与 L50+），
  新 header 要在两处都加。
- 不引入 `WorldBounds` 组件（见末尾权衡，v0 每帧重算）。

### 步骤 2 — 新建 CullingSystem

- 位置：`engine/rendering/scene_renderer/culling_system.{h,cpp}`。
- **不继承 `ecs::System`**：基类 `OnUpdate` 是 `virtual void`（`system.h:15`），会把 fallible
  点压成日志，违反 Result 规则。改为普通类 + `auto Run() -> Result<void>`，与
  `SceneRenderer`（同样不继承 System、自带 `OnUpdate()->Result<void>`）风格一致。
- 构造参数（**补齐 resource 服务** —— 解析 meshRef 取 boundingBox 必需）：
  `CullingSystem(ecs::World&, const resource::AssetRegistry&, resource::ResourceRegistry&, jobs::JobSystem&)`。
  mesh 解析复用 `loaded_mesh_resolver.h` 的 `FindLoadedMeshResource`（SceneRenderer 已用）。
- **资源错误分类提成 shared helper**：`IsOptionalResourceMissing`（区分「未加载可跳过」
  ResourceNotFound/ResourceNotLoaded vs「类型错误硬失败」）当前是 `scene_renderer.cpp:28`
  的私有 helper。CullingSystem 复用会复制规则 → 漂移风险。提到 shared header（如
  `engine/rendering/scene_renderer/loaded_resource_policy.h`），SceneRenderer 与 CullingSystem
  共用同一份判定。null meshRef 在调用 resolver **之前**判断（与 SceneRenderer 一致）。
- 流程（四段式，第 0 段是关键修正）：
  0. **主线程串行**遍历所有 `MeshRenderer`，确保每个可渲染 entity 的 `RenderVisibility`
     存在且**本帧先 reset 成 `true`**（缺则 AddComponent，检查 Result）。
     —— RenderVisibility 是持久组件，上一帧写的 `false` 不 reset 会变成 stale false，
     导致「上帧背后、本帧无相机/未加载」的物体永久消失。此段是正确性必需，不是优化。
  1. 读 `RenderViewData` singleton；无 active camera → 直接早退（此时所有 visibility 已是
     第 0 段 reset 的 `true`，保守全可见）。
  2. `BuildFrustumFromViewProjection(viewProjectionMatrix)` 得 frustum。
  3. **主线程串行**遍历 `MeshRenderer + LocalToWorld`：null meshRef 先跳过；解析出已加载
     mesh 的 entity，`TransformAABB(ltw.matrix, mesh.GetBoundingBox())` 收进
     `std::vector<AABB> bounds`，entity handle 收进平行数组。未加载 mesh 的 entity **不进
     数组**，保持第 0 段的 `true`。然后 `mask.resize(bounds.size())`。
  4. `bounds.empty()` → 跳过提交直接进第 5 段。否则 `jobSystem.ParallelFor`：body 内对
     `bounds[i]` 做 6-plane 测试写 `mask[i]`（无 Result，见裁决 B）。grainSize 初值待调。
     **生产路径只走 ParallelFor**；单线程模式它自动 inline 跑同一 body（不切到
     `TryCullAABBs`，见裁决 B）。`Wait(counter)` 主线程同步等，IsErr 透传。
  5. **主线程串行**按 mask 写回候选 entity 的 `RenderVisibility.visibleThisFrame = mask[i] != 0`
     （第 0 段已保证组件存在）。
- EnTT 视图迭代非线程安全 → 第 0、3、5 段必须在主线程，ParallelFor 只碰 POD `bounds`/`mask`。
- **CMake**：`duct_scene_renderer` 当前**未**链接 `duct_jobs`（`CMakeLists.txt:28-37`），需加。

### 步骤 3 — SceneRenderer 消费可见性

- `SceneRenderer::OnUpdate`（`scene_renderer.cpp:145`）的 `ForEachEntityWith` 查询保持
  `MeshRenderer + LocalToWorld` 不变，在 body 内**额外读** RenderVisibility（保守缺省可见）：
  `auto* vis = world_->TryGetComponent<scene::RenderVisibility>(entity);`
  `if (vis && !vis->visibleThisFrame) return;`
  - 用 `TryGetComponent` 而非把 RenderVisibility 加进查询签名：缺组件 → 默认渲染，
    保证 CullingSystem 未接入时 SceneRenderer 独立可用（单测、其它 path）。
  - `MeshRenderer.visible` 的既有检查保留，与 RenderVisibility 是 AND。
- 其余 draw command 收集逻辑不动。

### 步骤 4 — 编排接线

- `scene_preview_render_path.cpp` Impl 加 `std::unique_ptr<CullingSystem>`（与
  renderCameraSystem / sceneRenderer 并列，`:139-140`）。
- path setup（`:787` 构造 sceneRenderer 附近）构造 CullingSystem，传入
  world + assetRegistry + resourceRegistry + jobSystem（从 EngineContext 取）。
- system 链（`:943-948`）在 `renderCameraSystem->OnUpdate()` 之后、`sceneRenderer->OnUpdate()`
  之前插入 `cullingSystem->Run()`，`IsErr` 则透传错误（与 `:948` sceneRenderer 错误处理一致）。

### 步骤 5 — 测试（分两层）

**CullingSystem 单元测试** `tests/unit/scene_renderer/test_culling_system.cpp`：
- active camera + 正前方 AABB → `RenderVisibility.visibleThisFrame == true`
- active camera + 相机背后 AABB → `false`
- 部分相交 AABB → `true`（保守）
- 无 active camera → 所有 RenderVisibility 被 reset 成 `true`
- null meshRef / 未加载 mesh 的 entity → 保持 `true`（**culling 不剔除**；注意这只断言
  visibility，不断言 draw command——后者由 SceneRenderer 的 mesh skip 决定，是另一层）
- **stale-false 回归（关键）**：先跑一帧让背后物体变 `false`；下一帧切到「无 active camera」
  或「mesh 卸载」，断言该物体 visibility 回到 `true`（验证第 0 段 reset 生效，物体不会永久消失）
- **并行 vs oracle 一致**：同一组 bounds，CullingSystem 的并行 body 结果与独立调用
  `TryCullAABBs`（oracle）逐位一致；且单线程 JobSystem（inline 同一 body）与多线程结果一致
  —— 验证 ParallelFor body 正确性的核心锁定点。

**SceneRenderer 集成测试**（复用现有 24 个 render 测试基建）：
- `RenderVisibility.visibleThisFrame == false` 的 entity → 不生成 draw command
- 缺 RenderVisibility 组件的 entity → 正常生成 draw command（缺省可见）
- `MeshRenderer.visible == false` → 仍跳过（既有行为不回归）

## 一个待落地时定的权衡

`WorldBounds` 是否需要作为持久 ECS 组件？两种选择：
- **不存组件**（CullingSystem 内部 vector，每帧重算）：更简单，无组件注册负担，
  但每帧 transform 8 角点。v0 走这个 —— 先正确，再谈缓存。
- **存组件 + 脏标记**：避免重算，但要 transform 变更追踪。属过早优化，DEFER。

本计划默认走「不存组件」，不引入 `WorldBounds`；只引入 `RenderVisibility` 结果组件。

## 落地顺序（一步一验证，每步可独立构建）

1. **步骤 0** — JobSystem 接入 ApplicationRuntimeState + EngineContext + ValidateRenderingContext
   + 析构显式 Shutdown。独立验证：引擎启停无 Fatal。
2. **步骤 1** — RenderVisibility 组件 + scene CMake 两处文件列表。
3. **步骤 2** — CullingSystem（Result<void>、补齐 resource 服务、duct_jobs 链接）。
4. **步骤 4** — 接 ScenePreviewRenderPath（构造 + 编排插入点）。
5. **步骤 3** — SceneRenderer 消费 RenderVisibility（放最后，避免中间态物体消失）。
6. **步骤 5** — 两层测试。

> 注意步骤 3 故意排在步骤 4 之后：先让 CullingSystem 跑起来写 RenderVisibility，
> 再让 SceneRenderer 开始读它。否则中间提交会出现「组件还没人写、SceneRenderer 已开始读」
> 的窗口——靠缺省 `true` 兜底虽不会崩，但顺序对了更干净。

## 验收标准

1. 构建通过（`debug-vcpkg-nmake` + watchdog 包裹）。
2. 新单元测试全绿，含「并行 vs inline 结果一致」。
3. 引擎启动渲染场景，相机转向时背后物体的 draw command 数量下降（可日志验证）。
4. JobSystem 启停无 Fatal、Shutdown 返回 Ok。
5. 无新增反向依赖；CullingSystem 在 scene_renderer 层，只依赖下层 core/math、ecs、jobs。

## 这一步会暴露什么（这才是真正目的）

- `JobContext::scratchAllocator` 现在恒为 default allocator —— cull 用得上吗？
- `grainSize` 取多少合理？ParallelFor 的分块粒度第一次有真实数据说话。
- `Wait()` 在 game loop 主线程同步等的时机对不对？是否该 overlap 到别的阶段？
- 这些问题只有真消费者能回答。答案出来后，再决定 JobSystem 地基要不要补——
  **让需求定形状，不凭空加特性**。
