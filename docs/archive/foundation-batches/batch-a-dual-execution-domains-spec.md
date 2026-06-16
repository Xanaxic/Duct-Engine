# 双执行域（Simulation + Render）实现计划

> **面向 agent 执行者：** 必需子技能：使用 superpowers:subagent-driven-development（推荐）或 superpowers:executing-plans，按任务逐步实施本计划。步骤使用复选框（`- [ ]`）语法以便跟踪。

**目标：** 建立两个独立的 ECS 执行域——固定时间步长的 **simulation** 调度器写入权威的 `Transform` 状态，以及现有的每帧 **render** 调度器消费最终状态——并通过 `Velocity → Transform.position` 运动学积分器端到端验证。

**架构：** 渲染域 `ecs::Scheduler` 已存在（由渲染路径持有，在 `RenderPath::Tick()` 内每帧运行一次，在 `PostUpdate` 阶段持有 `ComputeWorldTransforms`，在 `PreRender` 阶段持有 camera/lighting）。本计划 **纯增量**：在 `ApplicationRuntimeState` 中新增 *第二个* `ecs::Scheduler` 实例（simulation 调度器），在 `game_loop.cpp` 中已有但为空的固定步长循环内执行。两个调度器操作 *同一个* `ecs::World`。simulation 域写入 `Transform`（权威状态）并标记实体为 dirty；render 域通过未改动的 `ComputeWorldTransforms` 将 `Transform → LocalToWorld` 刷新。`SimulationStep` 单例在域边界传递固定的 `dt`、单调递增的 tick，以及插值 alpha。

**技术栈：** C++20、EnTT 支撑的 ECS（`duct::ecs`）、gtest（`duct_add_gtest`）、CMake。构建/测试通过 `tools/run_with_watchdog.ps1` + `tools/with_msvc_env.ps1`（本地 agent 验证使用 NMake preset）。

---

## 设计决策（开始前必读）

1. **`ComputeWorldTransforms` 不移动。** 它已注册在 render 持有的调度器的 `PostUpdate` 阶段（`engine/application/scene_preview_render_path.cpp:906`），语义上属于 render 域（「transform 传播 / render-data 输入」）。所选设计（正交双域）通过 *新增* simulation 调度器实现，而非搬迁 render 系统。render 路径净变更：零。

2. **积分器必须参与 dirty 协议——经单一事实源，不复制队列逻辑。** `ComputeWorldTransforms::OnUpdate` 仅对从 `TransformDirtyQueue` 单例收集且 `TransformDirty::value == true` 的实体重算 `LocalToWorld`（`engine/scene/systems/compute_world_transforms.cpp:140-155`）。若积分器写入 `Transform.position` 但 **未** 标记实体 dirty，位移永远不会到达渲染器。

   **核实（2026-06-15 逐行读源码）：** dirty 标记逻辑当前唯一存在于 `engine/scene/scene_world.cpp` 的匿名命名空间（`QueueDirty` / `RequireTransformDirty` / `RequireTransformDirtyQueue`，行 28-50），仅供 `SceneWorld::MarkTransformDirty`（行 209-231）使用。`SceneWorld::MarkTransformDirty` 的契约是 **require 语义**：实体必须已有 `TransformDirty` 组件且 `TransformDirtyQueue` 单例必须已存在，否则返回 `Err(ComponentRequired)`——它 **不** 隐式创建二者。`SceneWorld::CreateEntity` 在建实体时已加 `TransformDirty` 并入队（行 198-206 调 `MarkTransformDirty`），故所有经 `SceneWorld` 创建的实体天然满足前置。

   **本计划的硬约束：dirty 协议只能有一个实现。** 积分器 **绝不**复制 `QueueDirty`。取而代之，把 dirty 标记从 `scene_world.cpp` 的匿名命名空间提升为一个 **正式的自由函数** `duct::scene::MarkTransformDirty(ecs::World&, ecs::EntityHandle) -> Result<void>`（新文件 `engine/scene/transform_dirty.h/.cpp`，见文件结构）。`SceneWorld::MarkTransformDirty` 改为委托给它（保持 require 语义与现有错误契约一字不变，仅去重）；`VelocityIntegrator` 也调用它。System 仍只依赖 `World&`（自由函数取 `World&`，不需要 `SceneWorld`），同时 dirty 协议只有一个事实源。

   **错误处理（禁止 silent fallback）：** `MarkTransformDirty` 返回 `Result<void>`。`VelocityIntegrator::OnUpdate` 的契约是 nullary `void`（`System::OnUpdate`），无法直接传播 `Result`。因此积分器 **不得** 在 dirty 标记失败时静默移动 `Transform`——它必须保证前置（实体有 `TransformDirty` + 队列存在，与 `SceneWorld` 创建的实体一致），并在 `MarkTransformDirty` 返回 `Err` 时记录第一个错误到一个成员 `lastError_`（`Result<void>`），供调度器/调用方在 `Execute()` 后查询；同时 `DUCT_LOG_ERROR` 记录根因。**绝不**「队列缺失就跳过入队但仍移动 position」——那是被禁止的 silent fallback。前置由 simulation 域装配保证（Task 5：所有 simulation 实体经 `SceneWorld` 创建）。

3. **系统通过单例读取帧输入。** `ecs::System::OnUpdate()` 无参数（`engine/ecs/system.h:60`）。既定惯用法是读取单例（例如 `ComputeWorldTransforms` 读取 `TransformDirtyQueue`）。simulation 的 `dt` 同样交付：game loop 在每次 `Execute()` 前设置 `SimulationStep` 单例，积分器读取它。

4. **插值 alpha 归属。** `SimulationStep.interpolationAlpha` 是 render 混合因子的唯一、明确定义归属。game loop 在每个固定步写入完整的 `SimulationStep` 单例，alpha 来自 `FixedStepAccumulator::InterpolationAlpha()`（`engine/core/time/fixed_step_accumulator.h:32`）。**尚无系统消费 alpha**——render 侧插值明确不在范围内（YAGNI）。该字段现在存在，以便定义其生产者，后续构建插值时不再争论归属。

5. **`Velocity` 不序列化。** 无 `DUCT_REFLECT()`。复制元数据（`PropertyHints::Replicated`）是独立、后续工作——不在本计划内。

6. **范围外（不要构建）：** physics、gameplay framework、network replication、prediction、render 侧插值消费者、多流 ECB 用法、任一调度器的 JobSystem 并行化。

---

## 文件结构

| 文件 | 创建/修改 | 职责 |
|------|---------------|----------------|
| `engine/core/time/simulation_step.h` | 创建 | `duct::time::SimulationStep` 值类型（固定 dt、tick、插值 alpha）。仅头文件。 |
| `engine/core/CMakeLists.txt` | 修改 | 将 `simulation_step.h` 加入 `duct_core` sources + `source_group`。 |
| `engine/scene/components/velocity.h` | 创建 | `duct::scene::Velocity` 纯数据组件（`float3 linear`）。仅头文件。 |
| `engine/scene/transform_dirty.h` | 创建 | `duct::scene::MarkTransformDirty(ecs::World&, ecs::EntityHandle) -> Result<void>` 自由函数声明。dirty 协议的单一事实源。 |
| `engine/scene/transform_dirty.cpp` | 创建 | 实现：从 `scene_world.cpp` 匿名命名空间提升 `QueueDirty`/`RequireTransformDirty`/`RequireTransformDirtyQueue` 语义，保持 require 错误契约一字不变。 |
| `engine/scene/scene_world.cpp` | 修改 | `SceneWorld::MarkTransformDirty` 改为委托 `scene::MarkTransformDirty`（去重；其余 `RequireTransformDirty` 内部用法不变）。 |
| `engine/scene/systems/velocity_integrator.h` | 创建 | `duct::scene::VelocityIntegrator` 系统声明（含 `lastError_` 成员 + accessor）。 |
| `engine/scene/systems/velocity_integrator.cpp` | 创建 | 积分器实现：`position += linear * dt`，然后调 `scene::MarkTransformDirty`，失败记录 `lastError_` + `DUCT_LOG_ERROR`。 |
| `engine/scene/CMakeLists.txt` | 修改 | 将 velocity 组件 + 积分器源加入 `duct_scene`。 |
| `engine/application/internal/application_internal.h` | 修改 | 在 `ApplicationRuntimeState` 中加入 sim 调度器 + 积分器。 |
| `engine/application/application.cpp` | 修改 | 构造 + 注册 + 构建 simulation 调度器。 |
| `engine/application/game_loop.cpp` | 修改 | 在固定循环中设置 `SimulationStep` 单例 + `Execute()` sim 调度器。 |
| `tests/unit/core/test_simulation_step.cpp` | 创建 | `SimulationStep` 字段测试。 |
| `tests/unit/core/CMakeLists.txt` | 修改 | 添加 `duct_test_simulation_step` target。 |
| `tests/unit/scene/test_velocity_component.cpp` | 创建 | `Velocity` 添加/读取往返测试。 |
| `tests/unit/scene/test_velocity_integrator.cpp` | 创建 | 积分器按 dt 移动 position + 重新标记 dirty。 |
| `tests/unit/scene/test_dual_domain_handoff.cpp` | 创建 | **关键：** 两个调度器共享一个 World；位移到达 `LocalToWorld`。 |
| `tests/unit/scene/CMakeLists.txt` | 修改 | 添加三个 scene 测试 target。 |

**任务顺序：** Task 1（SimulationStep）→ Task 2（Velocity）→ Task 2b（提升 `scene::MarkTransformDirty` 自由函数）→ Task 3（VelocityIntegrator，调用该自由函数）→ Task 4（关键 handoff 测试）→ Task 5（application + game-loop 接线）。每个任务可独立提交。

---
### Task 1: SimulationStep 值类型

跨域 handoff 结构体。与 `time/` 下其他类型（`game_clock.h`、`fixed_step_accumulator.h`）同处 `duct_core`。纯数据；仅头文件。

**文件：**
- 创建：`engine/core/time/simulation_step.h`
- 修改：`engine/core/CMakeLists.txt`（sources 列表约第 99-104 行，以及镜像的 `source_group` 列表约第 234-239 行）
- 修改：`tests/unit/core/CMakeLists.txt`
- 测试：`tests/unit/core/test_simulation_step.cpp`

- [ ] **Step 1: 编写失败测试**

创建 `tests/unit/core/test_simulation_step.cpp`：

```cpp
#include "engine/core/time/simulation_step.h"

#include <gtest/gtest.h>

using duct::time::SimulationStep;

TEST(SimulationStep, DefaultsAreZeroedAndInert) {
    SimulationStep step;
    ASSERT_FLOAT_EQ(step.fixedDeltaSeconds, 0.0F);
    ASSERT_EQ(step.tick, 0U);
    ASSERT_FLOAT_EQ(step.interpolationAlpha, 0.0F);
}

TEST(SimulationStep, HoldsAssignedFields) {
    SimulationStep step;
    step.fixedDeltaSeconds = 1.0F / 60.0F;
    step.tick = 42U;
    step.interpolationAlpha = 0.25F;

    ASSERT_FLOAT_EQ(step.fixedDeltaSeconds, 1.0F / 60.0F);
    ASSERT_EQ(step.tick, 42U);
    ASSERT_FLOAT_EQ(step.interpolationAlpha, 0.25F);
}
```

- [ ] **Step 2: 运行测试以验证失败**

运行：`.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-vcpkg-nmake --target duct_test_simulation_step`
预期：FAIL — 配置错误 `Cannot find source file: test_simulation_step.cpp` 或编译错误 `cannot open source file "engine/core/time/simulation_step.h"`（target 尚不存在）。

- [ ] **Step 3: 创建头文件**

创建 `engine/core/time/simulation_step.h`：

```cpp
#pragma once

#include <cstdint>

namespace duct::time {

/// One fixed-timestep simulation step's parameters, published by the game loop
/// as an ECS singleton so simulation systems can read a stable dt without
/// taking it as a parameter (System::OnUpdate is nullary by contract).
///
/// `fixedDeltaSeconds` is the constant simulation step duration (1 / tickRate).
/// `tick` is the monotonic simulation step index since startup; it is the
/// authoritative tick a future networking layer will read (see 26-networking).
/// `interpolationAlpha` is the [0,1) fraction of a step accumulated but not yet
/// consumed, for a future render-side interpolation consumer. No system reads
/// alpha today — the field defines its producer/owner ahead of that work.
struct SimulationStep {
    float fixedDeltaSeconds = 0.0F;
    std::uint64_t tick = 0;
    float interpolationAlpha = 0.0F;
};

} // namespace duct::time
```

- [ ] **Step 4: 在 `duct_core` 中注册头文件**

在 `engine/core/CMakeLists.txt` 的 `add_library(duct_core STATIC ...)` 列表中，在 `time/game_clock.h` 行（约第 102 行）之后添加：

```cmake
    time/simulation_step.h
```

然后在镜像的 `source_group(TREE ...)` 列表中，在对应的 `time/game_clock.h`（约第 237 行）之后添加相同行：

```cmake
    time/simulation_step.h
```

- [ ] **Step 5: 添加测试 target**

在 `tests/unit/core/CMakeLists.txt` 中，在 `duct_test_time` 块（约第 22 行）之后追加：

```cmake
duct_add_gtest(duct_test_simulation_step
    SOURCES test_simulation_step.cpp
    LIBS
    duct_core
    LABELS "unit;core"
)
```

- [ ] **Step 6: 重新配置、构建并运行测试**

运行：`.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --preset debug-vcpkg-nmake`
然后：`.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-nmake-no-benchmark --output-on-failure -R duct_test_simulation_step`
预期：PASS — 2 个测试（`SimulationStep.DefaultsAreZeroedAndInert`、`SimulationStep.HoldsAssignedFields`）。

- [ ] **Step 7: 提交**

```bash
git add engine/core/time/simulation_step.h engine/core/CMakeLists.txt tests/unit/core/test_simulation_step.cpp tests/unit/core/CMakeLists.txt
git commit -m "feat(time): add SimulationStep handoff value type"
```

---

### Task 2: Velocity 组件

纯数据、未序列化的 ECS 组件。与其他 scene 组件同处。无 `DUCT_REFLECT()`（不持久化——见设计决策 5）。

**文件：**
- 创建：`engine/scene/components/velocity.h`
- 修改：`engine/scene/CMakeLists.txt`（组件列表，在 `components/transform.h` 之后）
- 修改：`tests/unit/scene/CMakeLists.txt`
- 测试：`tests/unit/scene/test_velocity_component.cpp`

- [ ] **Step 1: 编写失败测试**

创建 `tests/unit/scene/test_velocity_component.cpp`：

```cpp
#include "engine/ecs/world.h"
#include "engine/scene/components/velocity.h"

#include <gtest/gtest.h>

using duct::ecs::World;
using duct::scene::Velocity;

TEST(VelocityComponent, DefaultsToZero) {
    Velocity v;
    ASSERT_FLOAT_EQ(v.linear.x, 0.0F);
    ASSERT_FLOAT_EQ(v.linear.y, 0.0F);
    ASSERT_FLOAT_EQ(v.linear.z, 0.0F);
}

TEST(VelocityComponent, AddAndReadBackOnEntity) {
    World world;
    auto entity = world.CreateEntity();

    auto added = world.AddComponent<Velocity>(entity, Velocity{{1.0F, 2.0F, 3.0F}});
    ASSERT_TRUE(added.IsOk());

    auto fetched = world.GetComponent<Velocity>(entity);
    ASSERT_TRUE(fetched.IsOk());
    const Velocity& v = fetched.Unwrap().get();
    ASSERT_FLOAT_EQ(v.linear.x, 1.0F);
    ASSERT_FLOAT_EQ(v.linear.y, 2.0F);
    ASSERT_FLOAT_EQ(v.linear.z, 3.0F);
}
```

- [ ] **Step 2: 运行测试以验证失败**

运行：`.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-vcpkg-nmake --target duct_test_velocity_component`
预期：FAIL — 配置错误 `Cannot find source file: test_velocity_component.cpp` 或编译错误 `cannot open source file "engine/scene/components/velocity.h"`。

- [ ] **Step 3: 创建组件头文件**

创建 `engine/scene/components/velocity.h`：

```cpp
#pragma once

#include "engine/core/math/vec3.h"

namespace duct::scene {

/// Linear velocity in world units per second. Pure data, consumed by
/// VelocityIntegrator in the fixed-timestep simulation domain. Not serialized
/// (no DUCT_REFLECT): authoritative runtime state only.
struct Velocity {
    duct::math::float3 linear;
};

} // namespace duct::scene
```

- [ ] **Step 4: 在 `duct_scene` 中注册头文件**

在 `engine/scene/CMakeLists.txt` 的 source 列表中，在 `components/transform.cpp`（约第 4 行）之后添加：

```cmake
    components/velocity.h
```

（若文件有镜像的 `source_group(TREE ...)` 块列出相同组件路径，也在那里添加相同行。匹配现有文件结构。）

- [ ] **Step 5: 添加测试 target**

在 `tests/unit/scene/CMakeLists.txt` 中追加：

```cmake
duct_add_gtest(duct_test_velocity_component
    SOURCES test_velocity_component.cpp
    LIBS
    duct_scene
    LABELS unit
)
```

- [ ] **Step 6: 重新配置、构建并运行测试**

运行：`.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --preset debug-vcpkg-nmake`
然后：`.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-nmake-no-benchmark --output-on-failure -R duct_test_velocity_component`
预期：PASS — 2 个测试。

- [ ] **Step 7: 提交**

```bash
git add engine/scene/components/velocity.h engine/scene/CMakeLists.txt tests/unit/scene/test_velocity_component.cpp tests/unit/scene/CMakeLists.txt
git commit -m "feat(scene): add Velocity component"
```

---
### Task 2b: 提升 `scene::MarkTransformDirty` 为单一事实源自由函数

dirty 标记逻辑当前只存在于 `scene_world.cpp` 匿名命名空间，仅 `SceneWorld` 可用。Task 3 的积分器只持有 `World&`（不持 `SceneWorld`），却必须复用 **同一** dirty 协议（设计决策 2）。本任务把该协议提升为 `duct_scene` 的公共自由函数，`SceneWorld` 与积分器共用，**杜绝队列逻辑被复制**。纯重构 + 一个新公共入口；不改任何外部可见行为。

**文件：**
- 创建：`engine/scene/transform_dirty.h`
- 创建：`engine/scene/transform_dirty.cpp`
- 修改：`engine/scene/scene_world.cpp`（`MarkTransformDirty` 委托新函数；删除现已外移的匿名 helper 中只被它用到的部分——见 Step 3）
- 修改：`engine/scene/CMakeLists.txt`
- 修改：`tests/unit/scene/CMakeLists.txt`
- 测试：`tests/unit/scene/test_transform_dirty.cpp`

- [ ] **Step 1: 编写失败测试**

创建 `tests/unit/scene/test_transform_dirty.cpp`，固化 require 语义（与 `SceneWorld::MarkTransformDirty` 现有契约一字不差）：

```cpp
#include "engine/ecs/world.h"
#include "engine/scene/components/hierarchy.h"
#include "engine/scene/components/transform.h"
#include "engine/scene/transform_dirty.h"

#include "engine/core/error/error_code.h"

#include <gtest/gtest.h>

using duct::ecs::World;
using duct::scene::Transform;
using duct::scene::TransformDirty;
using duct::scene::TransformDirtyQueue;

TEST(MarkTransformDirty, MarksAndQueuesWhenPrerequisitesPresent) {
    World world;
    auto& queue = world.SetSingleton<TransformDirtyQueue>();
    auto e = world.CreateEntity();
    (void)world.AddComponent<Transform>(e);
    (void)world.AddComponent<TransformDirty>(e, TransformDirty{false});

    ASSERT_TRUE(duct::scene::MarkTransformDirty(world, e).IsOk());
    EXPECT_TRUE(world.GetComponent<TransformDirty>(e).Unwrap().get().value);
    ASSERT_EQ(queue.entities.size(), 1U);
    EXPECT_EQ(queue.entities.front(), e);
}

TEST(MarkTransformDirty, MissingTransformDirtyComponentIsComponentRequired) {
    World world;
    world.SetSingleton<TransformDirtyQueue>();
    auto e = world.CreateEntity();
    (void)world.AddComponent<Transform>(e); // no TransformDirty

    auto r = duct::scene::MarkTransformDirty(world, e);
    ASSERT_TRUE(r.IsErr());
    EXPECT_EQ(r.GetError(), duct::ErrorCode::ComponentRequired);
}

TEST(MarkTransformDirty, MissingQueueSingletonIsComponentRequired) {
    World world; // no TransformDirtyQueue singleton
    auto e = world.CreateEntity();
    (void)world.AddComponent<Transform>(e);
    (void)world.AddComponent<TransformDirty>(e, TransformDirty{false});

    auto r = duct::scene::MarkTransformDirty(world, e);
    ASSERT_TRUE(r.IsErr());
    EXPECT_EQ(r.GetError(), duct::ErrorCode::ComponentRequired);
}

TEST(MarkTransformDirty, InvalidEntityIsEntityNotFound) {
    World world;
    world.SetSingleton<TransformDirtyQueue>();
    auto e = world.CreateEntity();
    ASSERT_TRUE(world.DestroyEntity(e).IsOk());

    auto r = duct::scene::MarkTransformDirty(world, e);
    ASSERT_TRUE(r.IsErr());
    EXPECT_EQ(r.GetError(), duct::ErrorCode::EntityNotFound);
}
```

- [ ] **Step 2: 创建 `transform_dirty.h`**

```cpp
#pragma once

#include "engine/core/error/result.h"
#include "engine/core/identity/entity_handle.h"

namespace duct::ecs {
class World;
} // namespace duct::ecs

namespace duct::scene {

/// Mark `entity`'s transform dirty: set its TransformDirty::value = true and
/// enqueue it in the TransformDirtyQueue singleton so ComputeWorldTransforms
/// re-flushes LocalToWorld next render pass. THE single source of truth for the
/// dirty protocol — SceneWorld::MarkTransformDirty and simulation systems
/// (e.g. VelocityIntegrator) both call this; neither re-implements queueing.
///
/// Require semantics (unchanged from the prior SceneWorld-private impl):
///   * invalid/stale entity                 -> Err(EntityNotFound)
///   * entity lacks TransformDirty component -> Err(ComponentRequired)
///   * TransformDirtyQueue singleton absent  -> Err(ComponentRequired)
/// This function never implicitly creates the component or singleton — callers
/// that own scene construction (SceneWorld) establish them up front.
[[nodiscard]] auto MarkTransformDirty(ecs::World& world, ecs::EntityHandle entity)
    -> Result<void>;

} // namespace duct::scene
```

> 核实 `entity.h` / `result.h` 的实际头路径与 `EntityHandle` 全名（`engine/ecs/world.h` 当前转引的头）；按现有 include 风格修正。

- [ ] **Step 3: 创建 `transform_dirty.cpp`，并让 `scene_world.cpp` 委托它**

`transform_dirty.cpp` 把 `scene_world.cpp` 匿名命名空间里的 `RequireTransformDirty` / `RequireTransformDirtyQueue` / `QueueDirty`（`scene_world.cpp:28-50`）语义内联进 `MarkTransformDirty`：

```cpp
#include "engine/scene/transform_dirty.h"

#include "engine/ecs/world.h"
#include "engine/scene/components/hierarchy.h"

namespace duct::scene {

auto MarkTransformDirty(ecs::World& world, ecs::EntityHandle entity) -> Result<void> {
    if (!world.IsEntityValid(entity)) {
        return Result<void>::Err(ErrorCode::EntityNotFound, "Entity not found or invalid");
    }
    auto* dirty = world.TryGetComponent<TransformDirty>(entity);
    if (dirty == nullptr) {
        return Result<void>::Err(ErrorCode::ComponentRequired,
                                 "TransformDirty component required");
    }
    auto queueResult = world.GetSingleton<TransformDirtyQueue>();
    if (queueResult.IsErr()) {
        return Result<void>::Err(ErrorCode::ComponentRequired,
                                 "TransformDirtyQueue singleton required");
    }
    dirty->value = true;
    auto& queue = queueResult.Unwrap().get();
    if (queue.queued.insert(entity).second) {
        queue.entities.push_back(entity);
    }
    return Result<void>::Ok();
}

} // namespace duct::scene
```

`scene_world.cpp` 的 `SceneWorld::MarkTransformDirty`（行 209-231）改为：

```cpp
auto SceneWorld::MarkTransformDirty(duct::ecs::EntityHandle entity) -> duct::Result<void> {
    return duct::scene::MarkTransformDirty(*world_, entity);
}
```

> `scene_world.cpp` 内 `RequireTransformDirty` 仍被其它方法（`SetParent` 等，行 246/348/393）使用——**保留**它；`RequireTransformDirtyQueue` 与匿名 `QueueDirty` 若仅 `MarkTransformDirty` 用到，移除以免重复（核实其它引用：grep 显示 `QueueDirty` 仅 229 行用，`RequireTransformDirtyQueue` 仅 221 行用——可删；`EnsureTransformDirtyQueue` 另有用途，保留）。删除前 grep 确认无其它引用。

- [ ] **Step 4: 注册到 `duct_scene` + 测试 target；构建并验证**

`engine/scene/CMakeLists.txt` source 列表加 `transform_dirty.h` / `transform_dirty.cpp`（+ 镜像 `source_group`）。`tests/unit/scene/CMakeLists.txt` 加：

```cmake
duct_add_gtest(duct_test_transform_dirty
    SOURCES test_transform_dirty.cpp
    LIBS
    duct_scene
    LABELS unit
)
```

运行：`.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --preset debug-vcpkg-nmake`
然后：`.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-nmake-no-benchmark --output-on-failure -R "duct_test_transform_dirty|duct_test_scene_world"`
预期：PASS — 新 4 条 + 既有 `SceneWorld` dirty 测试全绿（证明委托未改变外部行为）。

- [ ] **Step 5: 提交**

```bash
git add engine/scene/transform_dirty.h engine/scene/transform_dirty.cpp engine/scene/scene_world.cpp engine/scene/CMakeLists.txt tests/unit/scene/test_transform_dirty.cpp tests/unit/scene/CMakeLists.txt
git commit -m "refactor(scene): extract MarkTransformDirty free function as single dirty-protocol source"
```

---
### Task 3: VelocityIntegrator 系统

最小真实 simulation 系统。读取 `Velocity` + `SimulationStep` 单例，将 `Transform.position` 推进 `linear * dt`，并重新标记实体 dirty，以便 render 域重刷 world matrix（设计决策 2）。

完全镜像现有系统模式：`ComputeWorldTransforms`（`engine/scene/systems/compute_world_transforms.{h,cpp}`）的结构，以及 `tests/unit/ecs/test_system.cpp:37-53` 中 `TestMoveSystem` 的 access-declaration 惯用法。

**文件：**
- 创建：`engine/scene/systems/velocity_integrator.h`
- 创建：`engine/scene/systems/velocity_integrator.cpp`
- 修改：`engine/scene/CMakeLists.txt`（systems 列表，在 `systems/compute_world_transforms.cpp` 之后）
- 修改：`tests/unit/scene/CMakeLists.txt`
- 测试：`tests/unit/scene/test_velocity_integrator.cpp`

**接口契约（本任务及 Task 4、Task 5 使用）：**

```cpp
namespace duct::scene {
class VelocityIntegrator final : public duct::ecs::System {
public:
    explicit VelocityIntegrator(duct::ecs::World& world);
    void OnUpdate() override;
    [[nodiscard]] auto DeclareAccess() const -> duct::ecs::SystemAccess override;

    /// First dirty-marking error observed during the most recent OnUpdate, or
    /// Ok if none. OnUpdate is nullary (System contract) and cannot return a
    /// Result; the scheduler/owner queries this after Execute() to surface a
    /// broken dirty protocol instead of silently dropping displacement.
    [[nodiscard]] auto LastError() const -> const Result<void>& { return lastError_; }

private:
    Result<void> lastError_ = Result<void>::Ok();
};
} // namespace duct::scene
```

`OnUpdate()` 行为：
1. 读取 `SimulationStep` 单例。若不存在，不做任何事（系统必须容忍未被驱动；匹配 `ComputeWorldTransforms` 的防御性单例检查）。`lastError_` 重置为 `Ok`。
2. 对每个同时具有 `Transform` 和 `Velocity` 的实体：`transform.position += velocity.linear * step.fixedDeltaSeconds`。
3. 若该实体 position 实际发生变化（非零 velocity * dt），调 **`scene::MarkTransformDirty(world_, entity)`**（Task 2b 的单一事实源自由函数）——**不复制队列逻辑**。若它返回 `Err`，记录到 `lastError_`（保留第一个错误）并 `DUCT_LOG_ERROR` 根因；**不**回滚已写的 position，但也**不**静默吞掉错误——调度器接线（Task 5）在 `Execute()` 后检查 `LastError()`。前置（实体有 `TransformDirty` + 队列存在）由 simulation 域装配保证（所有 simulation 实体经 `SceneWorld` 创建）。

- [ ] **Step 1: 编写失败测试**

创建 `tests/unit/scene/test_velocity_integrator.cpp`：

```cpp
#include "engine/core/time/simulation_step.h"
#include "engine/ecs/world.h"
#include "engine/scene/components/hierarchy.h"
#include "engine/scene/components/transform.h"
#include "engine/scene/components/velocity.h"
#include "engine/scene/systems/velocity_integrator.h"

#include <gtest/gtest.h>

using duct::ecs::World;
using duct::scene::Transform;
using duct::scene::TransformDirty;
using duct::scene::TransformDirtyQueue;
using duct::scene::Velocity;
using duct::scene::VelocityIntegrator;
using duct::time::SimulationStep;

namespace {
auto MakeMovingEntity(World& world, duct::math::float3 vel) -> duct::ecs::EntityHandle {
    auto e = world.CreateEntity();
    (void)world.AddComponent<Transform>(e);
    (void)world.AddComponent<Velocity>(e, Velocity{vel});
    (void)world.AddComponent<TransformDirty>(e, TransformDirty{false});
    return e;
}
} // namespace

TEST(VelocityIntegrator, AdvancesPositionByVelocityTimesDt) {
    World world;
    world.SetSingleton<TransformDirtyQueue>();
    auto& step = world.SetSingleton<SimulationStep>();
    step.fixedDeltaSeconds = 0.5F;

    auto e = MakeMovingEntity(world, {2.0F, 0.0F, -4.0F});

    VelocityIntegrator integrator(world);
    integrator.OnUpdate();

    const Transform& t = world.GetComponent<Transform>(e).Unwrap().get();
    ASSERT_FLOAT_EQ(t.position.x, 1.0F);  // 2.0 * 0.5
    ASSERT_FLOAT_EQ(t.position.y, 0.0F);
    ASSERT_FLOAT_EQ(t.position.z, -2.0F); // -4.0 * 0.5
}

TEST(VelocityIntegrator, MarksMovedEntityDirtyAndQueued) {
    World world;
    auto& queue = world.SetSingleton<TransformDirtyQueue>();
    auto& step = world.SetSingleton<SimulationStep>();
    step.fixedDeltaSeconds = 1.0F / 60.0F;

    auto e = MakeMovingEntity(world, {1.0F, 0.0F, 0.0F});

    VelocityIntegrator integrator(world);
    integrator.OnUpdate();

    ASSERT_TRUE(world.GetComponent<TransformDirty>(e).Unwrap().get().value);
    ASSERT_EQ(queue.entities.size(), 1U);
    ASSERT_EQ(queue.entities.front(), e);
}

TEST(VelocityIntegrator, ZeroVelocityDoesNotMoveOrDirty) {
    World world;
    auto& queue = world.SetSingleton<TransformDirtyQueue>();
    auto& step = world.SetSingleton<SimulationStep>();
    step.fixedDeltaSeconds = 1.0F / 60.0F;

    auto e = MakeMovingEntity(world, {0.0F, 0.0F, 0.0F});

    VelocityIntegrator integrator(world);
    integrator.OnUpdate();

    const Transform& t = world.GetComponent<Transform>(e).Unwrap().get();
    ASSERT_FLOAT_EQ(t.position.x, 0.0F);
    ASSERT_FALSE(world.GetComponent<TransformDirty>(e).Unwrap().get().value);
    ASSERT_TRUE(queue.entities.empty());
}

TEST(VelocityIntegrator, NoSimulationStepSingletonIsNoOp) {
    World world;
    world.SetSingleton<TransformDirtyQueue>();
    auto e = MakeMovingEntity(world, {5.0F, 5.0F, 5.0F});
    // Intentionally NO SimulationStep singleton.

    VelocityIntegrator integrator(world);
    integrator.OnUpdate();  // must not crash

    const Transform& t = world.GetComponent<Transform>(e).Unwrap().get();
    ASSERT_FLOAT_EQ(t.position.x, 0.0F);  // unchanged
}
```

- [ ] **Step 2: 运行测试以验证失败**

运行：`.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-vcpkg-nmake --target duct_test_velocity_integrator`
预期：FAIL — 配置错误 `Cannot find source file: test_velocity_integrator.cpp` 或编译错误 `cannot open source file "engine/scene/systems/velocity_integrator.h"`。

- [ ] **Step 3: 创建积分器头文件**

创建 `engine/scene/systems/velocity_integrator.h`：

```cpp
#pragma once

#include "engine/core/error/result.h"
#include "engine/ecs/system.h"

namespace duct::scene {

/// Fixed-timestep kinematic integrator. Advances Transform.position by
/// Velocity.linear * SimulationStep.fixedDeltaSeconds and re-marks moved
/// entities dirty (via scene::MarkTransformDirty — the single dirty-protocol
/// source) so the render domain's ComputeWorldTransforms re-flushes
/// LocalToWorld. The minimal real simulation system proving the simulation
/// execution domain.
class VelocityIntegrator final : public duct::ecs::System {
public:
    explicit VelocityIntegrator(duct::ecs::World& world);
    void OnUpdate() override;
    [[nodiscard]] auto DeclareAccess() const -> duct::ecs::SystemAccess override;

    /// First dirty-marking error from the most recent OnUpdate (Ok if none).
    [[nodiscard]] auto LastError() const -> const Result<void>& { return lastError_; }

private:
    Result<void> lastError_ = Result<void>::Ok();
};

} // namespace duct::scene
```

- [ ] **Step 4: 创建积分器实现**

创建 `engine/scene/systems/velocity_integrator.cpp`：

```cpp
#include "velocity_integrator.h"

#include "engine/core/log/log.h"
#include "engine/core/time/simulation_step.h"
#include "engine/ecs/world.h"
#include "engine/scene/components/hierarchy.h"
#include "engine/scene/components/transform.h"
#include "engine/scene/components/velocity.h"
#include "engine/scene/transform_dirty.h"

namespace duct::scene {

namespace {
constexpr duct::log::Category kLogCategory{"VelocityIntegrator"};
} // namespace

VelocityIntegrator::VelocityIntegrator(duct::ecs::World& world)
    : duct::ecs::System(world) {}

auto VelocityIntegrator::DeclareAccess() const -> duct::ecs::SystemAccess {
    return duct::ecs::SystemAccess{}
        .Reads<Velocity>()
        .Writes<Transform>()
        .Writes<TransformDirty>()
        .ReadsResource<duct::time::SimulationStep>()
        .WritesResource<TransformDirtyQueue>();
}

void VelocityIntegrator::OnUpdate() {
    lastError_ = Result<void>::Ok();

    auto stepResult = world_.GetSingleton<duct::time::SimulationStep>();
    if (stepResult.IsErr()) {
        return; // Not being driven by the simulation domain this run.
    }
    const float dt = stepResult.Unwrap().get().fixedDeltaSeconds;
    if (dt <= 0.0F) {
        return;
    }

    world_.ForEachEntityWith<Transform, const Velocity>(
        [&](duct::ecs::EntityHandle entity, Transform& transform, const Velocity& velocity) {
            const duct::math::float3 delta = velocity.linear * dt;
            if (delta == duct::math::float3{0.0F, 0.0F, 0.0F}) {
                return;
            }
            transform.position += delta;

            // Single dirty-protocol source — never re-implement queueing here.
            if (auto markResult = scene::MarkTransformDirty(world_, entity); markResult.IsErr()) {
                if (lastError_.IsOk()) {
                    lastError_ = Result<void>::Err(markResult.GetError(),
                                                   std::string(markResult.GetMessage()));
                }
                DUCT_LOG_ERROR(kLogCategory,
                               "MarkTransformDirty failed for entity %u: %.*s — render domain "
                               "will not see this displacement",
                               entity.index, static_cast<int>(markResult.GetMessage().size()),
                               markResult.GetMessage().data());
            }
        });
}

} // namespace duct::scene
```

> **前置保证（非 silent fallback）：** 积分器 **不**自行创建 `TransformDirty`/队列；它依赖 simulation 域装配（Task 5）保证所有 simulation 实体经 `SceneWorld` 创建（天然带 `TransformDirty` + 队列）。若前置被破坏，`MarkTransformDirty` 返回 `Err`，积分器记录 `lastError_` + `DUCT_LOG_ERROR`——错误被显式暴露，而非吞掉。日志 API（`DUCT_LOG_ERROR` 参数风格）以 `engine/core/log/log.h` 实际签名为准，实现前核实。

- [ ] **Step 5: 在 `duct_scene` 中注册系统**

在 `engine/scene/CMakeLists.txt` 的 source 列表中，在 `systems/compute_world_transforms.cpp`（约第 16 行）之后添加：

```cmake
    systems/velocity_integrator.h
    systems/velocity_integrator.cpp
```

（若有镜像的 `source_group(TREE ...)` 块列出相同 system 路径，也在那里添加相同两行。）

- [ ] **Step 6: 添加测试 target**

在 `tests/unit/scene/CMakeLists.txt` 中追加：

```cmake
duct_add_gtest(duct_test_velocity_integrator
    SOURCES test_velocity_integrator.cpp
    LIBS
    duct_scene
    LABELS unit
)
```

- [ ] **Step 7: 重新配置、构建并运行测试**

运行：`.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --preset debug-vcpkg-nmake`
然后：`.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-nmake-no-benchmark --output-on-failure -R duct_test_velocity_integrator`
预期：PASS — 4 个测试。

- [ ] **Step 8: 提交**

```bash
git add engine/scene/systems/velocity_integrator.h engine/scene/systems/velocity_integrator.cpp engine/scene/CMakeLists.txt tests/unit/scene/test_velocity_integrator.cpp tests/unit/scene/CMakeLists.txt
git commit -m "feat(scene): add VelocityIntegrator simulation system"
```

---

### Task 4: 双域 handoff 测试（关键）

证明 *架构* 而不仅是单个系统的测试。在一个 `World` 上搭建两个 `ecs::Scheduler` 实例——simulation 调度器（`Update` 中的 `VelocityIntegrator`）和 render 调度器（`PostUpdate` 中的 `ComputeWorldTransforms`）——运行 simulation 调度器 N 次再运行 render 调度器一次，并断言移动后的 position 一路传播到 `LocalToWorld`。这是 Task 5 接入真实 game loop 的契约。

这是纯逻辑测试（无 RHI/window），因此属于 `tests/unit/scene/`，链接 `duct_scene`（传递提供 `duct_ecs` 和 `duct_core`；见 `engine/scene/CMakeLists.txt:28-32`）。

**文件：**
- 测试：`tests/unit/scene/test_dual_domain_handoff.cpp`
- 修改：`tests/unit/scene/CMakeLists.txt`

- [ ] **Step 1: 编写失败测试**

创建 `tests/unit/scene/test_dual_domain_handoff.cpp`：

```cpp
#include "engine/core/math/mat4.h"
#include "engine/core/time/simulation_step.h"
#include "engine/ecs/scheduler.h"
#include "engine/ecs/world.h"
#include "engine/scene/components/hierarchy.h"
#include "engine/scene/components/transform.h"
#include "engine/scene/components/velocity.h"
#include "engine/scene/systems/compute_world_transforms.h"
#include "engine/scene/systems/velocity_integrator.h"

#include <gtest/gtest.h>

using duct::ecs::Scheduler;
using duct::ecs::Stage;
using duct::ecs::World;
using duct::scene::ComputeWorldTransforms;
using duct::scene::LocalToWorld;
using duct::scene::Transform;
using duct::scene::TransformDirty;
using duct::scene::TransformDirtyQueue;
using duct::scene::Velocity;
using duct::scene::VelocityIntegrator;
using duct::time::SimulationStep;

// Two schedulers, one World: simulation writes Transform; render flushes
// Transform -> LocalToWorld. Proves the dual-domain handoff end to end.
TEST(DualDomainHandoff, SimulationMovementReachesRenderWorldMatrix) {
    World world;
    world.SetSingleton<TransformDirtyQueue>();
    auto& step = world.SetSingleton<SimulationStep>();
    step.fixedDeltaSeconds = 0.5F;

    // Entity moving at +2 units/s on X, starting at origin, dirty so the first
    // render flush establishes its baseline LocalToWorld.
    auto e = world.CreateEntity();
    (void)world.AddComponent<Transform>(e);
    (void)world.AddComponent<LocalToWorld>(e);
    (void)world.AddComponent<Velocity>(e, Velocity{{2.0F, 0.0F, 0.0F}});
    (void)world.AddComponent<TransformDirty>(e, TransformDirty{true});
    world.GetSingleton<TransformDirtyQueue>().Unwrap().get().entities.push_back(e);
    world.GetSingleton<TransformDirtyQueue>().Unwrap().get().queued.insert(e);

    // Simulation domain.
    VelocityIntegrator integrator(world);
    Scheduler simScheduler(world);
    simScheduler.RegisterSystem(Stage::Update, integrator);
    ASSERT_TRUE(simScheduler.Build().IsOk());

    // Render domain.
    ComputeWorldTransforms compute(world);
    Scheduler renderScheduler(world);
    renderScheduler.RegisterSystem(Stage::PostUpdate, compute);
    ASSERT_TRUE(renderScheduler.Build().IsOk());

    // Three fixed steps (0.5s each) then one render flush.
    for (int i = 0; i < 3; ++i) {
        ASSERT_TRUE(simScheduler.Execute().IsOk());
        // Scheduler::Execute() returning Ok is NOT sufficient: the integrator's
        // dirty-protocol side effect (scene::MarkTransformDirty) is fallible and
        // its failure surfaces only via LastError() (OnUpdate is nullary). Lock
        // that hidden path here so a green Execute() can't hide a broken handoff.
        ASSERT_TRUE(integrator.LastError().IsOk()) << integrator.LastError().GetMessage();
    }
    ASSERT_TRUE(renderScheduler.Execute().IsOk());

    // Authoritative Transform advanced 2.0 * 0.5 * 3 = 3.0 on X.
    const Transform& t = world.GetComponent<Transform>(e).Unwrap().get();
    ASSERT_FLOAT_EQ(t.position.x, 3.0F);

    // And the render world matrix reflects it (translation column).
    const LocalToWorld& ltw = world.GetComponent<LocalToWorld>(e).Unwrap().get();
    ASSERT_FLOAT_EQ(ltw.matrix.GetTranslation().x, 3.0F);
    ASSERT_FLOAT_EQ(ltw.matrix.GetTranslation().y, 0.0F);
    ASSERT_FLOAT_EQ(ltw.matrix.GetTranslation().z, 0.0F);
}
```

- [ ] **Step 2: 添加测试 target**

在 `tests/unit/scene/CMakeLists.txt` 中追加：

```cmake
duct_add_gtest(duct_test_dual_domain_handoff
    SOURCES test_dual_domain_handoff.cpp
    LIBS
    duct_scene
    LABELS "unit;ecs"
)
```

- [ ] **Step 3: 重新配置、构建并运行测试**

运行：`.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --preset debug-vcpkg-nmake`
然后：`.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-nmake-no-benchmark --output-on-failure -R duct_test_dual_domain_handoff`
预期：PASS — 1 个测试。（依赖 Task 2 和 Task 3 完成。若缺少 `VelocityIntegrator` 或 `Velocity`，编译失败——这是正确的顺序信号。）

- [ ] **Step 4: 提交**

```bash
git add tests/unit/scene/test_dual_domain_handoff.cpp tests/unit/scene/CMakeLists.txt
git commit -m "test(scene): prove dual-domain simulation-to-render handoff"
```

---
### Task 5: 将 simulation 域接入 application

将已验证的部件连接到真实引擎。在 `ApplicationRuntimeState` 中添加 simulation `Scheduler` + `VelocityIntegrator`，在 `Application::Create` 中构建，并在 `game_loop.cpp` 的固定步长循环内执行调度器——该循环今日计算 `simSteps` 但循环体为空（`engine/application/game_loop.cpp:92-96`）。

本任务无独立单元测试（是对已测单元的集成接线）；验证为「引擎仍能构建且完整测试套件保持绿色」，加上 Task 4 的关键测试覆盖逻辑。遵循 `engine/application/scene_preview_render_path.cpp:905-925` 处现有 render 调度器构造模式。

> **未来扩展 seam（A5，现在 **不** 构建，但定调以免后续漂移）：** 本任务把 **第一条** built-in simulation system（`VelocityIntegrator`）直接 hardcode 进 `ApplicationRuntimeState`。作为 pilot 这是可接受的最小落地。**但这不是长期形态**——physics、gameplay、network replication 等后续 simulation system **绝不**继续往 `ApplicationRuntimeState` 里塞。后续地基（独立计划，非本任务）应引入 `SimulationDomain` / `SimulationSystemRegistrar`：subsystem 自行注册其 simulation systems，`Application` 只持有 domain（与 render 域装配同构）。本任务在 `ApplicationRuntimeState` 注释里留一行指向该未来 seam，避免下一个 agent 误以为「往 runtime state 塞系统」是既定模式。

**文件：**
- 修改：`engine/application/internal/application_internal.h:33-46`（`ApplicationRuntimeState`）
- 修改：`engine/application/application.cpp:228-231`（构造）——并在其后添加 build 块
- 修改：`engine/application/game_loop.cpp:92-96`（固定循环体）及其 includes

- [ ] **Step 1: 向 `ApplicationRuntimeState` 添加 simulation 成员**

在 `engine/application/internal/application_internal.h` 中，在其他 engine includes 附近添加 include（第 14 行 `#include "engine/ecs/world.h"` 之后）：

```cpp
#include "engine/ecs/scheduler.h"
#include "engine/scene/systems/velocity_integrator.h"
```

然后扩展 struct（当前第 33-46 行）——在 `cameraSystem`（第 43 行）之后添加两个成员：

```cpp
struct ApplicationRuntimeState {
    jobs::JobSystem jobSystem; // Destroyed last, after services that may submit jobs.

    io::VFS vfs;
    resource::AssetRegistry assetRegistry;
    std::unique_ptr<resource::ResourceRegistry> resourceRegistry;

    ecs::World world;
    std::unique_ptr<scene::SceneWorld> sceneWorld;
    std::unique_ptr<scene::ComputeWorldTransforms> computeWorldTransforms;
    std::unique_ptr<camera::CameraSystem> cameraSystem;

    // Simulation execution domain: fixed-timestep scheduler + its systems.
    // Distinct from the render-domain scheduler owned by the active render path.
    // PILOT SEAM: VelocityIntegrator is the first built-in simulation system and
    // is hardcoded here only to prove the domain. Do NOT keep adding systems to
    // this struct — future physics/gameplay/replication systems register through
    // a SimulationDomain/SimulationSystemRegistrar (separate plan). See Task 5.
    std::unique_ptr<scene::VelocityIntegrator> velocityIntegrator;
    std::unique_ptr<ecs::Scheduler> simulationScheduler;

    std::unique_ptr<gpu::GPUResourceBridge> gpuBridge;
};
```

- [ ] **Step 2: 在 `Application::Create` 中构造并构建 simulation 调度器**

在 `engine/application/application.cpp` 中，紧接 `cameraSystem` 构造（第 231 行：`runtimeState->cameraSystem = std::make_unique<camera::CameraSystem>(runtimeState->world);`）之后插入：

```cpp
    // Establish the TransformDirtyQueue singleton (SceneWorld's ctor already
    // did this, but be explicit so the simulation domain never depends on
    // construction order) and assemble the simulation execution domain.
    runtimeState->velocityIntegrator =
        std::make_unique<scene::VelocityIntegrator>(runtimeState->world);
    runtimeState->simulationScheduler =
        std::make_unique<ecs::Scheduler>(runtimeState->world);
    runtimeState->simulationScheduler->RegisterSystem(
        ecs::Stage::Update, *runtimeState->velocityIntegrator);
    if (auto buildResult = runtimeState->simulationScheduler->Build(); buildResult.IsErr()) {
        return Result<Application>::Err(buildResult.GetError(),
                                        "Simulation scheduler build failed: " +
                                            std::string(buildResult.GetMessage()));
    }
```

在 `application.cpp` 顶部添加 includes（若尚未存在）（放在现有 `engine/scene/...` includes 附近）：

```cpp
#include "engine/ecs/scheduler.h"
#include "engine/scene/systems/velocity_integrator.h"
```

（`<string>` 已通过本文件现有错误消息构造间接包含；若构建报错，添加 `#include <string>`。）

- [ ] **Step 3: 从固定循环驱动 simulation 调度器**

在 `engine/application/game_loop.cpp` 中，在第 8 行（`#include "engine/core/time/fixed_step_accumulator.h"`）之后添加 include：

```cpp
#include "engine/core/time/simulation_step.h"
#include "engine/ecs/scheduler.h"
#include "engine/ecs/world.h"
```

将空的固定步循环（当前第 92-96 行）：

```cpp
        const std::uint32_t simSteps = simAccumulator.Advance(frameDelta.scaledSeconds);
        for (std::uint32_t step = 0; step < simSteps; ++step) {
            DUCT_PROFILE_SCOPE("FixedUpdate");
            // (no dt-consuming simulation systems registered yet)
        }
```

替换为：

```cpp
        const std::uint32_t simSteps = simAccumulator.Advance(frameDelta.scaledSeconds);
        // Hoisted: also used by the per-frame alpha publish below (Step 3b).
        ecs::World& world = impl->runtimeState_->world;
        if (simSteps > 0 && impl->runtimeState_->simulationScheduler) {
            const float fixedDt = simAccumulator.FixedDeltaSeconds();
            for (std::uint32_t step = 0; step < simSteps; ++step) {
                DUCT_PROFILE_SCOPE("FixedUpdate");
                auto& simStep = world.SetSingleton<time::SimulationStep>();
                simStep.fixedDeltaSeconds = fixedDt;
                simStep.tick = simTick++;
                // NOTE: interpolationAlpha is published per-frame below, OUTSIDE
                // this loop — see Step 3b. It is a render-side blend factor and
                // must not be pinned to a value sampled mid-fixed-step.
                if (auto execResult = impl->runtimeState_->simulationScheduler->Execute();
                    execResult.IsErr()) {
                    // A scheduler failure means the system DAG / ECB playback /
                    // execution contract is broken — not a transient frame glitch.
                    // Propagate as a hard error; the caller decides whether to exit.
                    // (Contrast: per-frame render failures warn + abort the frame.)
                    DUCT_LOG_ERROR(kLogCategory, "Simulation scheduler execute failed: %s",
                                   std::string(execResult.GetMessage()).c_str());
                    return Result<void>::Err(execResult.GetError(),
                                             "Simulation scheduler execute failed: " +
                                                 std::string(execResult.GetMessage()));
                }
                // Surface a broken dirty protocol from the integrator (it cannot
                // return a Result from nullary OnUpdate — see Task 3 LastError()).
                if (const auto& integErr = impl->runtimeState_->velocityIntegrator->LastError();
                    integErr.IsErr()) {
                    DUCT_LOG_ERROR(kLogCategory, "VelocityIntegrator reported error: %s",
                                   std::string(integErr.GetMessage()).c_str());
                    return Result<void>::Err(integErr.GetError(),
                                             "VelocityIntegrator dirty-protocol error: " +
                                                 std::string(integErr.GetMessage()));
                }
            }
        }
```

> **错误传播（A2，禁止 silent fallback）：** 早期草案在 `Execute()` 失败时 `DUCT_LOG_WARN` + `break` 然后继续渲染。这被否决——这是执行域地基，调度失败意味着系统 DAG / ECB playback / 执行契约坏了，必须让 `game_loop::Run()` 返回 `Result<void>::Err(...)`（`Run` 已是 `Result<void>`，`game_loop.cpp:23`），由上层决定退出。这与 **render 路径** 的逐帧失败（warn + abort 单帧、循环继续）是有意不同的策略：render 帧可降级，simulation 执行契约不可。

- [ ] **Step 3b: 每帧发布 interpolation alpha（A3，循环外）**

`interpolationAlpha` 是 **render 侧混合因子**，必须每帧反映「当前累加但未消费的步长比例」。若把它写在固定步循环 **内部**，当某帧 `simSteps == 0`（渲染快于 sim tick）时 alpha 维持上一帧的过期值。因此在固定步循环 **之后**、render 调度器执行 **之前**，每帧无条件发布一次 alpha：

```cpp
        // Publish render-side interpolation alpha every frame (NOT only when
        // simSteps > 0): a frame with zero fixed steps still renders and needs
        // a fresh [0,1) blend factor. tick/dt stay as last written by the loop.
        {
            auto& simStep = world.SetSingleton<time::SimulationStep>();
            simStep.interpolationAlpha = simAccumulator.InterpolationAlpha();
        }
```

> **归属保持不变（设计决策 4）：** `SimulationStep` 仍是 alpha 的唯一归属。本调整只把 alpha 的 **发布时机** 从「每个固定步」改为「每帧一次」，使其对 `simSteps == 0` 的帧不再过期。`tick` 与 `fixedDeltaSeconds` 仍由固定步循环写入（它们表达「最近一个 fixed tick 输入」），alpha 表达「本 render 帧的插值状态」——两者在同一 singleton 内但生命周期不同，注释已说明。`world` 引用已在 Step 3 代码块顶部（`simSteps` 判断之前）提升声明，循环外仍可见。

在 accumulator 声明旁添加 `simTick` 计数器（第 34 行 `simAccumulator` 构造之后）：

```cpp
    std::uint64_t simTick = 0;
```

- [ ] **Step 4: 构建整个引擎并运行完整单元测试套件**

运行：`.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-vcpkg-nmake`
预期：SUCCESS — 干净构建，无 warnings-as-errors。`impl->runtimeState_` 访问可编译，因为 `game_loop.cpp` 已 include `application_internal.h`（第 3 行）且已在别处解引用 `impl->runtimeState_`——确认 `runtimeState_` 可访问；它是 `Application::Impl` 的成员，`game_loop.cpp` 在第 24 行使用 `auto* impl = app.impl_.get();`。

然后：`.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-nmake-no-benchmark --output-on-failure`
预期：PASS — 整个单元套件绿色，包括新的 `duct_test_simulation_step`、`duct_test_velocity_component`、`duct_test_velocity_integrator`、`duct_test_dual_domain_handoff`。

- [ ] **Step 5: 提交**

```bash
git add engine/application/internal/application_internal.h engine/application/application.cpp engine/application/game_loop.cpp
git commit -m "feat(application): drive simulation scheduler in fixed-timestep loop"
```

---

## 最终验证

五个任务全部完成后，运行完整默认流程及 Linux 可移植性检查（项目目标平台为 Windows + Linux）：

- [ ] **完整单元 + 集成套件（NMake，watchdog 包装）：**

```
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-vcpkg-nmake
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-nmake-no-benchmark --output-on-failure
```
预期：全部绿色。

- [ ] **Linux 可移植性检查（捕获仅 MSVC 构造）：**

```
.\tools\run_wsl_linux_verification.ps1 -Compiler both
```
预期：通过 WSL 在 gcc + clang 下配置、构建并测试。

- [ ] **确认无架构文档漂移：** 本计划新增 `time/` 类型及 `scene/` 组件+系统，但不引入新 CMake *target*、无新模块依赖边、无 front-matter 可见 status 变更（所有新增落在现有 target `duct_core` / `duct_scene` / `duct_application`）。因此无需 `archmap` 重新生成。用以下命令做健全性检查：

```
git diff --check
```
预期：无空白字符错误。若触及任何 `docs/architecture/**` front-matter（不应发生），按 `AGENTS.md` 中的 archmap 工作流处理。

- [ ] **更新现实文档（强制）：** 本计划落地后，fixed-step simulation execution domain 从「承重缺口」变为「已实现」。更新：
  - `docs/architecture/CODEBASE_REALITY.md`：将 §核心承重缺口表的「固定步长 simulation execution domain」行（约第 151 行）状态改为已实现（fixed-step loop 现驱动真实 `VelocityIntegrator` simulation system）；同步 **core** 行（第 95 行，「simulation execution domain 仍未接入」）、**application** 行（第 98 行，「fixed-step 段仍没有真实 simulation systems」）、**ecs** 行（第 104 行，「simulation/render execution domain 尚未拆清」）的限定语。
  - `docs/architecture/IMPLEMENTATION_STATUS.md`：同步对应条目。
  - 这是 `agent-coding-guidelines` 文档同步规则的强制项——公共行为/模块依赖/工作流变化必须同步现实文档。这些是 prose 行（非 front-matter），不触发 archmap。

---

## 自检（计划作者已完成）

**1. 规格覆盖** —  agreed design 的每个元素都映射到任务：

| 规格元素（来自讨论） | 任务 |
|---|---|
| 两个执行域，同一 `Scheduler` 实现，两个实例/运行上下文 | Task 5（sim 调度器）+ 现有 render 调度器；Task 4 证明 |
| 固定循环 *仅* 运行 simulation 调度器 | Task 5 Step 3 |
| Render 路径 *仅* 运行 render 调度器（未改） | 设计决策 1（无变更） |
| `SimulationStep`：固定 dt、tick/步索引、插值 alpha 归属 | Task 1 |
| Simulation 写入权威 `Transform` | Task 3 |
| Render 消费最终状态（`Transform → LocalToWorld`） | Task 4 断言；`ComputeWorldTransforms` 未改 |
| 最小真实系统：`Velocity → Transform.position` 积分器 | Task 2 + 3 |
| 参与 dirty 协议使位移到达渲染器 | 设计决策 2；Task 3 Step 1、4 |
| 明确 *不是* physics/gameplay/replication/prediction/interpolation-UI | 设计决策 6；alpha 有生产者无消费者（决策 4） |

未发现缺口。

**2. 占位符扫描** — 无 `TBD`/`TODO`/"handle edge cases"/"similar to Task N"/裸 "write tests"。每个代码步骤展示完整代码；每个运行步骤展示确切命令与预期结果。

**3. 类型一致性** — 跨任务已验证：
- `SimulationStep{ float fixedDeltaSeconds; std::uint64_t tick; float interpolationAlpha; }` — Task 1、3、4、5 中一致。
- `Velocity{ duct::math::float3 linear; }` — Task 2、3、4 中一致。
- `VelocityIntegrator(World&)` / `OnUpdate()` / `DeclareAccess()` — Task 3、4、5 中签名一致。
- `world.SetSingleton<T>()` 返回 `T&`，`GetSingleton<T>()` 返回 `Result<reference_wrapper<T>>` — 用法匹配 `engine/ecs/world.h:84-91`。
- `Scheduler::RegisterSystem(Stage, System&)`、`Build()→Result<void>`、`Execute()→Result<void>` — 匹配 `engine/ecs/scheduler.h:55-71`。
- `float4x4::GetTranslation()` — 匹配 `engine/core/math/mat4.h:328`；`float3 operator+=`/`operator*(float3,float)`/`operator==` — 匹配 `engine/core/math/vec3.h:37,25,69`。

未发现不一致。

---

## 未来路线图：B → D → C（仅方向——非本计划任务）

> **先读这个：** 以下条目 **不是** 可执行步骤。它们是 A 落地后 agreed sequence 的记忆辅助。每一项轮到时会成为独立完整计划（通过 `superpowers:writing-plans`）—— **不要** 从这些笔记直接实现；先针对当前代码重新调查。此处事实来自 2026-06-15 代码调查，会随时间漂移。

### B — Inspector 写回 + dirty 跟踪 + scene 保存 *(A 之后做)*

> **已展开为可执行 spec：** [`batch-b-editor-writeback-and-scene-save-spec.md`](batch-b-editor-writeback-and-scene-save-spec.md)（2026-06-15 基于 2026-06-15 代码逐行核实重写，修正了以下笔记中的若干方向性表述——例如写回路径选择新增并行 mutable registry 而非改 const 契约、E4 enum 经核实为纯渲染缺口而非元数据缺口）。

**为何第二：** 杠杆最高。将 reflection 从「显示元数据」变为「修改运行时状态」，并让编辑器编辑进入持久化格式。后续每个系统（camera、light、Transform、未来 physics 参数）都可在 Inspector 中可调、可保存、可回归测试。建立在 A 的真实权威状态之上。

**已存在（勿重建）：** ImGui 已接线；只读 Inspector 渲染 reflected 组件（`engine/ui/editor_panels/inspector_panel.cpp`）；`PropertyInfo::SetValue`/`CanWrite` 可用（`engine/core/reflection/type_registry.h:100-144`）；`SceneSerializer::Save/Load` 为生产级，scene v4（`engine/scene/scene_serializer.h:21-24`）。

**必须构建：** 可变组件 accessor registry（今日 `editor_reflection_context.cpp` 仅注册 **const** accessor）；使 `PropertyRenderer` 可写（移除 `ImGui::BeginDisabled()` 包装，编辑经 `PropertyInfo::SetValue` 路由）；编辑器 dirty 标志（尚不存在）；Save 动作 + scene 文件路径状态，调用 `SceneSerializer::Save`。

**关键陷阱：** **E4 enum-reflection gap**（`[[editor-e4-enum-reflection-gap]]`）—— enum 属性有容器但无 reflection bridge 供下拉使用。 upfront 决定：将 enum bridge 作为前置条件落地，或 B 先限定非 enum 属性。

**粗略规模：** 约 2 个专注日。这是写回 **层**，不是「接两根线」。

### D — N2 networking replication 试点 *(B 之后做)*

**为何第三：** 此时可复制 A 的真实权威 `Transform` 状态并受益于 B 的调参/保存。更早则几乎无真实内容可复制。

**已存在（勿重建）：** `engine/networking/`（约 547 LOC）—— loopback transport、小端 packet codec（`PacketWriter`/`PacketReader`）、强 network-ID 类型、28 个测试。独立库，未接入 Application。**A 产生权威 tick**（`SimulationStep.tick`），本层读取。

**必须构建：** `PropertyHints::Replicated` 位 **已存在于 core**（`engine/core/reflection/type_registry.h:62`，`Replicated = 1 << 8`，2026-06-15 核实）——D 直接读取它，**无需**再落地该位。然后：从 `Replicated` hint 派生 replication schema（永不硬编码组件列表——项目规则）、snapshot 捕获、diff/变更检测、经 `PacketWriter` 编码、接收端 decode+apply，以及 schedule 中的 replication 阶段。

**关键陷阱：** codec **独立于** reflection/持久化序列化（设计如此）——勿将 wire format 与磁盘 v4 格式耦合。`NetworkEntityId` 为 session 作用域，永不替代 `SceneEntityId`。

**试点范围：** 经 loopback 将单个 POD 组件（Transform）host→client 同步，证明元数据足够。非完整 replication 系统。

### C — 渲染/基础设施加固 *(保持雷达上；仅在压力真实时拉入)*

**姿态：** 不要预建。仅当系统数量或 render 负载实际要求时再动——这些是 3c 承重缺口，不是会「缺失」的功能。

**候选（来自 `CODEBASE_REALITY.md` §3c）：** Frame Graph 真实编译器（auto-barrier / resource aliasing / pass culling——当前仅顺序执行，`engine/rendering/frame_graph`）；GPU 内存分配器 / VMA 边界（当前为原始 Vulkan 分配）；descriptor pool 增长（固定 64）；然后是 scene renderer 上的 GPU culling / instancing / LOD。

**触发信号：** 多 pass 需手动 barrier；大资源计数需 residency/aliasing；descriptor 类型溢出；draw-call 数量使 CPU culling/无 instancing 成为瓶颈。


