# 双执行域（Simulation + Render）实现计划

> **面向 agent 执行者：** 必需子技能：使用 superpowers:subagent-driven-development（推荐）或 superpowers:executing-plans，按任务逐步实施本计划。步骤使用复选框（`- [ ]`）语法以便跟踪。

**目标：** 建立两个独立的 ECS 执行域——固定时间步长的 **simulation** 调度器写入权威的 `Transform` 状态，以及现有的每帧 **render** 调度器消费最终状态——并通过 `Velocity → Transform.position` 运动学积分器端到端验证。

**架构：** 渲染域 `ecs::Scheduler` 已存在（由渲染路径持有，在 `RenderPath::Tick()` 内每帧运行一次，在 `PostUpdate` 阶段持有 `ComputeWorldTransforms`，在 `PreRender` 阶段持有 camera/lighting）。本计划 **纯增量**：在 `ApplicationRuntimeState` 中新增 *第二个* `ecs::Scheduler` 实例（simulation 调度器），在 `game_loop.cpp` 中已有但为空的固定步长循环内执行。两个调度器操作 *同一个* `ecs::World`。simulation 域写入 `Transform`（权威状态）并标记实体为 dirty；render 域通过未改动的 `ComputeWorldTransforms` 将 `Transform → LocalToWorld` 刷新。`SimulationStep` 单例在域边界传递固定的 `dt`、单调递增的 tick，以及插值 alpha。

**技术栈：** C++20、EnTT 支撑的 ECS（`duct::ecs`）、gtest（`duct_add_gtest`）、CMake。构建/测试通过 `tools/run_with_watchdog.ps1` + `tools/with_msvc_env.ps1`（本地 agent 验证使用 NMake preset）。

---

## 设计决策（开始前必读）

1. **`ComputeWorldTransforms` 不移动。** 它已注册在 render 持有的调度器的 `PostUpdate` 阶段（`engine/application/scene_preview_render_path.cpp:906`），语义上属于 render 域（「transform 传播 / render-data 输入」）。所选设计（正交双域）通过 *新增* simulation 调度器实现，而非搬迁 render 系统。render 路径净变更：零。

2. **积分器必须参与 dirty 协议。** `ComputeWorldTransforms::OnUpdate` 仅对从 `TransformDirtyQueue` 单例收集且 `TransformDirty::value == true` 的实体重算 `LocalToWorld`（`engine/scene/systems/compute_world_transforms.cpp:140-155`）。若积分器写入 `Transform.position` 但 **未** 标记实体 dirty，位移永远不会到达渲染器。因此积分器调用 `SceneWorld::MarkTransformDirty(entity)`（`engine/scene/scene_world.cpp:210-231` 处真实、已测试的协议）——不重复队列逻辑。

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
| `engine/scene/systems/velocity_integrator.h` | 创建 | `duct::scene::VelocityIntegrator` 系统声明。 |
| `engine/scene/systems/velocity_integrator.cpp` | 创建 | 积分器实现：`position += linear * dt`，然后 `MarkTransformDirty`。 |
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

**任务顺序：** Task 1（SimulationStep）→ Task 2（Velocity）→ Task 3（VelocityIntegrator）→ Task 4（关键 handoff 测试）→ Task 5（application + game-loop 接线）。每个任务可独立提交。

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
};
} // namespace duct::scene
```

`OnUpdate()` 行为：
1. 读取 `SimulationStep` 单例。若不存在，不做任何事（系统必须容忍未被驱动；匹配 `ComputeWorldTransforms` 的防御性单例检查）。
2. 对每个同时具有 `Transform` 和 `Velocity` 的实体：`transform.position += velocity.linear * step.fixedDeltaSeconds`。
3. 若该实体 position 实际发生变化（非零 velocity * dt），将其入队到 `TransformDirtyQueue` 并设置 `TransformDirty::value = true`——使用与 `SceneWorld` 相同的 `QueueDirty` 语义。因积分器直接操作 `World`（非 `SceneWorld`），它针对单例 + 组件内联复制最小 dirty 标记，与共享测试辅助 `tests/shared/scene/transform_dirty_test_helpers.h:17-32` 完全一致。这使 `duct_scene` 的系统无需依赖 `SceneWorld`（System 仅持有 `World&`）。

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

#include "engine/ecs/system.h"

namespace duct::scene {

/// Fixed-timestep kinematic integrator. Advances Transform.position by
/// Velocity.linear * SimulationStep.fixedDeltaSeconds and re-marks moved
/// entities dirty so the render domain's ComputeWorldTransforms re-flushes
/// LocalToWorld. The minimal real simulation system proving the simulation
/// execution domain.
class VelocityIntegrator final : public duct::ecs::System {
public:
    explicit VelocityIntegrator(duct::ecs::World& world);
    void OnUpdate() override;
    [[nodiscard]] auto DeclareAccess() const -> duct::ecs::SystemAccess override;
};

} // namespace duct::scene
```

- [ ] **Step 4: 创建积分器实现**

创建 `engine/scene/systems/velocity_integrator.cpp`：

```cpp
#include "velocity_integrator.h"

#include "engine/core/time/simulation_step.h"
#include "engine/ecs/world.h"
#include "engine/scene/components/hierarchy.h"
#include "engine/scene/components/transform.h"
#include "engine/scene/components/velocity.h"

namespace duct::scene {

namespace {

void QueueDirty(TransformDirtyQueue& queue, duct::ecs::EntityHandle entity) {
    if (queue.queued.insert(entity).second) {
        queue.entities.push_back(entity);
    }
}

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
    auto stepResult = world_.GetSingleton<duct::time::SimulationStep>();
    if (stepResult.IsErr()) {
        return; // Not being driven by the simulation domain this run.
    }
    const float dt = stepResult.Unwrap().get().fixedDeltaSeconds;
    if (dt <= 0.0F) {
        return;
    }

    auto queueResult = world_.GetSingleton<TransformDirtyQueue>();

    world_.ForEachEntityWith<Transform, const Velocity>(
        [&](duct::ecs::EntityHandle entity, Transform& transform, const Velocity& velocity) {
            const duct::math::float3 delta = velocity.linear * dt;
            if (delta == duct::math::float3{0.0F, 0.0F, 0.0F}) {
                return;
            }
            transform.position += delta;

            if (auto* dirty = world_.TryGetComponent<TransformDirty>(entity); dirty != nullptr) {
                dirty->value = true;
            }
            if (queueResult.IsOk()) {
                QueueDirty(queueResult.Unwrap().get(), entity);
            }
        });
}

} // namespace duct::scene
```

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
        if (simSteps > 0 && impl->runtimeState_->simulationScheduler) {
            ecs::World& world = impl->runtimeState_->world;
            const float fixedDt = simAccumulator.FixedDeltaSeconds();
            for (std::uint32_t step = 0; step < simSteps; ++step) {
                DUCT_PROFILE_SCOPE("FixedUpdate");
                auto& simStep = world.SetSingleton<time::SimulationStep>();
                simStep.fixedDeltaSeconds = fixedDt;
                simStep.tick = simTick++;
                simStep.interpolationAlpha = simAccumulator.InterpolationAlpha();
                if (auto execResult = impl->runtimeState_->simulationScheduler->Execute();
                    execResult.IsErr()) {
                    DUCT_LOG_WARN(kLogCategory, "Simulation scheduler execute failed: %s",
                                  std::string(execResult.GetMessage()).c_str());
                    break;
                }
            }
        }
```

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

> **已展开为可执行 spec：** [`batch-B-editor-writeback-and-scene-save-spec.md`](batch-B-editor-writeback-and-scene-save-spec.md)（2026-06-15 基于 2026-06-15 代码逐行核实重写，修正了以下笔记中的若干方向性表述——例如写回路径选择新增并行 mutable registry 而非改 const 契约、E4 enum 经核实为纯渲染缺口而非元数据缺口）。

**为何第二：** 杠杆最高。将 reflection 从「显示元数据」变为「修改运行时状态」，并让编辑器编辑进入持久化格式。后续每个系统（camera、light、Transform、未来 physics 参数）都可在 Inspector 中可调、可保存、可回归测试。建立在 A 的真实权威状态之上。

**已存在（勿重建）：** ImGui 已接线；只读 Inspector 渲染 reflected 组件（`engine/ui/editor_panels/inspector_panel.cpp`）；`PropertyInfo::SetValue`/`CanWrite` 可用（`engine/core/reflection/type_registry.h:100-144`）；`SceneSerializer::Save/Load` 为生产级，scene v4（`engine/scene/scene_serializer.h:21-24`）。

**必须构建：** 可变组件 accessor registry（今日 `editor_reflection_context.cpp` 仅注册 **const** accessor）；使 `PropertyRenderer` 可写（移除 `ImGui::BeginDisabled()` 包装，编辑经 `PropertyInfo::SetValue` 路由）；编辑器 dirty 标志（尚不存在）；Save 动作 + scene 文件路径状态，调用 `SceneSerializer::Save`。

**关键陷阱：** **E4 enum-reflection gap**（`[[editor-e4-enum-reflection-gap]]`）—— enum 属性有容器但无 reflection bridge 供下拉使用。 upfront 决定：将 enum bridge 作为前置条件落地，或 B 先限定非 enum 属性。

**粗略规模：** 约 2 个专注日。这是写回 **层**，不是「接两根线」。

### D — N2 networking replication 试点 *(B 之后做)*

**为何第三：** 此时可复制 A 的真实权威 `Transform` 状态并受益于 B 的调参/保存。更早则几乎无真实内容可复制。

**已存在（勿重建）：** `engine/networking/`（约 547 LOC）—— loopback transport、小端 packet codec（`PacketWriter`/`PacketReader`）、强 network-ID 类型、28 个测试。独立库，未接入 Application。**A 产生权威 tick**（`SimulationStep.tick`），本层读取。

**必须构建：** **`PropertyHints::Replicated` 位尚未在 core 中** — 先落地（独立小步）或并入 D 的计划。然后：从 `Replicated` hint 派生 replication schema（永不硬编码组件列表——项目规则）、snapshot 捕获、diff/变更检测、经 `PacketWriter` 编码、接收端 decode+apply，以及 schedule 中的 replication 阶段。

**关键陷阱：** codec **独立于** reflection/持久化序列化（设计如此）——勿将 wire format 与磁盘 v4 格式耦合。`NetworkEntityId` 为 session 作用域，永不替代 `SceneEntityId`。

**试点范围：** 经 loopback 将单个 POD 组件（Transform）host→client 同步，证明元数据足够。非完整 replication 系统。

### C — 渲染/基础设施加固 *(保持雷达上；仅在压力真实时拉入)*

**姿态：** 不要预建。仅当系统数量或 render 负载实际要求时再动——这些是 3c 承重缺口，不是会「缺失」的功能。

**候选（来自 `CODEBASE_REALITY.md` §3c）：** Frame Graph 真实编译器（auto-barrier / resource aliasing / pass culling——当前仅顺序执行，`engine/rendering/frame_graph`）；GPU 内存分配器 / VMA 边界（当前为原始 Vulkan 分配）；descriptor pool 增长（固定 64）；然后是 scene renderer 上的 GPU culling / instancing / LOD。

**触发信号：** 多 pass 需手动 barrier；大资源计数需 residency/aliasing；descriptor 类型溢出；draw-call 数量使 CPU culling/无 instancing 成为瓶颈。


