# Dual Execution Domains (Simulation + Render) Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** Establish two distinct ECS execution domains — a fixed-timestep **simulation** scheduler that writes authoritative `Transform` state, and the existing per-frame **render** scheduler that consumes final state — proven end-to-end by a `Velocity → Transform.position` kinematic integrator.

**Architecture:** The render-domain `ecs::Scheduler` already exists (owned by the render path, run once per frame inside `RenderPath::Tick()`, holding `ComputeWorldTransforms` in `PostUpdate` and camera/lighting in `PreRender`). This plan is **purely additive**: it adds a *second* `ecs::Scheduler` instance (the simulation scheduler) owned by `ApplicationRuntimeState`, executed inside the already-present-but-empty fixed-step loop in `game_loop.cpp`. Both schedulers operate on the *same* `ecs::World`. The simulation domain writes `Transform` (authoritative state) and marks entities dirty; the render domain flushes `Transform → LocalToWorld` via the unchanged `ComputeWorldTransforms`. A `SimulationStep` singleton carries the fixed `dt`, the monotonic tick, and the interpolation alpha across the seam.

**Tech Stack:** C++20, EnTT-backed ECS (`duct::ecs`), gtest (`duct_add_gtest`), CMake. Build/test via `tools/run_with_watchdog.ps1` + `tools/with_msvc_env.ps1` (NMake preset for local agent verification).

---

## Design Decisions (read before starting)

1. **`ComputeWorldTransforms` does NOT move.** It is already registered in the render-owned scheduler's `PostUpdate` stage (`engine/application/scene_preview_render_path.cpp:906`), which is semantically the render domain ("transform propagation / render-data inputs"). The chosen design (orthogonal dual domains) is achieved by *adding* a simulation scheduler, not by relocating render systems. Net render-path churn: zero.

2. **The integrator MUST participate in the dirty protocol.** `ComputeWorldTransforms::OnUpdate` only recomputes `LocalToWorld` for entities collected from the `TransformDirtyQueue` singleton whose `TransformDirty::value == true` (`engine/scene/systems/compute_world_transforms.cpp:140-155`). If the integrator writes `Transform.position` but does **not** mark the entity dirty, the movement never reaches the renderer. The integrator therefore calls `SceneWorld::MarkTransformDirty(entity)` (the real, tested protocol at `engine/scene/scene_world.cpp:210-231`) — it does not duplicate the queue logic.

3. **Systems read frame inputs via singletons.** `ecs::System::OnUpdate()` takes no parameters (`engine/ecs/system.h:60`). The established idiom is to read a singleton (e.g. `ComputeWorldTransforms` reads `TransformDirtyQueue`). The simulation `dt` is delivered the same way: the game loop sets a `SimulationStep` singleton before each `Execute()`, and the integrator reads it.

4. **Interpolation alpha ownership.** `SimulationStep.interpolationAlpha` is the single, defined home for the render blend factor. The game loop writes the whole `SimulationStep` singleton each fixed step, sourcing alpha from `FixedStepAccumulator::InterpolationAlpha()` (`engine/core/time/fixed_step_accumulator.h:32`). **No system consumes alpha yet** — render interpolation is explicitly out of scope (YAGNI). The field exists now so its producer is defined and ownership is not relitigated when interpolation is built later.

5. **`Velocity` is not serialized.** It carries no `DUCT_REFLECT()`. Replication metadata (`PropertyHints::Replicated`) is a separate, later effort — not part of this plan.

6. **Out of scope (do NOT build):** physics, gameplay framework, network replication, prediction, render-side interpolation consumer, multi-stream ECB usage, JobSystem parallelization of either scheduler.

---

## File Structure

| File | Create/Modify | Responsibility |
|------|---------------|----------------|
| `engine/core/time/simulation_step.h` | Create | `duct::time::SimulationStep` value type (fixed dt, tick, interpolation alpha). Header-only. |
| `engine/core/CMakeLists.txt` | Modify | Add `simulation_step.h` to `duct_core` sources + `source_group`. |
| `engine/scene/components/velocity.h` | Create | `duct::scene::Velocity` pure-data component (`float3 linear`). Header-only. |
| `engine/scene/systems/velocity_integrator.h` | Create | `duct::scene::VelocityIntegrator` system declaration. |
| `engine/scene/systems/velocity_integrator.cpp` | Create | Integrator impl: `position += linear * dt`, then `MarkTransformDirty`. |
| `engine/scene/CMakeLists.txt` | Modify | Add velocity component + integrator sources to `duct_scene`. |
| `engine/application/internal/application_internal.h` | Modify | Add sim scheduler + integrator to `ApplicationRuntimeState`. |
| `engine/application/application.cpp` | Modify | Construct + register + build the simulation scheduler. |
| `engine/application/game_loop.cpp` | Modify | Set `SimulationStep` singleton + `Execute()` sim scheduler in the fixed loop. |
| `tests/unit/core/test_simulation_step.cpp` | Create | `SimulationStep` field tests. |
| `tests/unit/core/CMakeLists.txt` | Modify | Add `duct_test_simulation_step` target. |
| `tests/unit/scene/test_velocity_component.cpp` | Create | `Velocity` add/read round-trip. |
| `tests/unit/scene/test_velocity_integrator.cpp` | Create | Integrator moves position by dt + re-marks dirty. |
| `tests/unit/scene/test_dual_domain_handoff.cpp` | Create | **Keystone:** two schedulers over one World; movement reaches `LocalToWorld`. |
| `tests/unit/scene/CMakeLists.txt` | Modify | Add the three scene test targets. |

**Task order:** Task 1 (SimulationStep) → Task 2 (Velocity) → Task 3 (VelocityIntegrator) → Task 4 (keystone handoff test) → Task 5 (application + game-loop wiring). Each task is independently committable.

---
### Task 1: SimulationStep value type

The cross-domain handoff struct. Lives in `duct_core` alongside the other `time/` types (`game_clock.h`, `fixed_step_accumulator.h`). Pure data; header-only.

**Files:**
- Create: `engine/core/time/simulation_step.h`
- Modify: `engine/core/CMakeLists.txt` (sources list ~line 99-104, and the mirrored `source_group` list ~line 234-239)
- Modify: `tests/unit/core/CMakeLists.txt`
- Test: `tests/unit/core/test_simulation_step.cpp`

- [ ] **Step 1: Write the failing test**

Create `tests/unit/core/test_simulation_step.cpp`:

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

- [ ] **Step 2: Run test to verify it fails**

Run: `.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-vcpkg-nmake --target duct_test_simulation_step`
Expected: FAIL — configure error `Cannot find source file: test_simulation_step.cpp` OR compile error `cannot open source file "engine/core/time/simulation_step.h"` (target does not exist yet).

- [ ] **Step 3: Create the header**

Create `engine/core/time/simulation_step.h`:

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

- [ ] **Step 4: Register the header in `duct_core`**

In `engine/core/CMakeLists.txt`, in the `add_library(duct_core STATIC ...)` list, after the line `time/game_clock.h` (≈line 102) add:

```cmake
    time/simulation_step.h
```

Then in the mirrored `source_group(TREE ...)` list, after the matching `time/game_clock.h` (≈line 237) add the identical line:

```cmake
    time/simulation_step.h
```

- [ ] **Step 5: Add the test target**

In `tests/unit/core/CMakeLists.txt`, append after the `duct_test_time` block (≈line 22):

```cmake
duct_add_gtest(duct_test_simulation_step
    SOURCES test_simulation_step.cpp
    LIBS
    duct_core
    LABELS "unit;core"
)
```

- [ ] **Step 6: Reconfigure, build, and run the test**

Run: `.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --preset debug-vcpkg-nmake`
Then: `.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-nmake-no-benchmark --output-on-failure -R duct_test_simulation_step`
Expected: PASS — 2 tests (`SimulationStep.DefaultsAreZeroedAndInert`, `SimulationStep.HoldsAssignedFields`).

- [ ] **Step 7: Commit**

```bash
git add engine/core/time/simulation_step.h engine/core/CMakeLists.txt tests/unit/core/test_simulation_step.cpp tests/unit/core/CMakeLists.txt
git commit -m "feat(time): add SimulationStep handoff value type"
```

---

### Task 2: Velocity component

A pure-data, non-serialized ECS component. Lives with the other scene components. No `DUCT_REFLECT()` (not persisted — see Design Decision 5).

**Files:**
- Create: `engine/scene/components/velocity.h`
- Modify: `engine/scene/CMakeLists.txt` (component list, after `components/transform.h`)
- Modify: `tests/unit/scene/CMakeLists.txt`
- Test: `tests/unit/scene/test_velocity_component.cpp`

- [ ] **Step 1: Write the failing test**

Create `tests/unit/scene/test_velocity_component.cpp`:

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

- [ ] **Step 2: Run test to verify it fails**

Run: `.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-vcpkg-nmake --target duct_test_velocity_component`
Expected: FAIL — configure error `Cannot find source file: test_velocity_component.cpp` OR compile error `cannot open source file "engine/scene/components/velocity.h"`.

- [ ] **Step 3: Create the component header**

Create `engine/scene/components/velocity.h`:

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

- [ ] **Step 4: Register the header in `duct_scene`**

In `engine/scene/CMakeLists.txt`, in the source list, after `components/transform.cpp` (≈line 4) add:

```cmake
    components/velocity.h
```

(If the file has a mirrored `source_group(TREE ...)` block listing the same component paths, add the identical line there too. Match the existing file's structure.)

- [ ] **Step 5: Add the test target**

In `tests/unit/scene/CMakeLists.txt`, append:

```cmake
duct_add_gtest(duct_test_velocity_component
    SOURCES test_velocity_component.cpp
    LIBS
    duct_scene
    LABELS unit
)
```

- [ ] **Step 6: Reconfigure, build, and run the test**

Run: `.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --preset debug-vcpkg-nmake`
Then: `.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-nmake-no-benchmark --output-on-failure -R duct_test_velocity_component`
Expected: PASS — 2 tests.

- [ ] **Step 7: Commit**

```bash
git add engine/scene/components/velocity.h engine/scene/CMakeLists.txt tests/unit/scene/test_velocity_component.cpp tests/unit/scene/CMakeLists.txt
git commit -m "feat(scene): add Velocity component"
```

---
### Task 3: VelocityIntegrator system

The minimal real simulation system. Reads `Velocity` + the `SimulationStep` singleton, advances `Transform.position` by `linear * dt`, and re-marks the entity dirty so the render domain re-flushes its world matrix (Design Decision 2).

Mirror the existing system pattern exactly: `ComputeWorldTransforms` (`engine/scene/systems/compute_world_transforms.{h,cpp}`) for structure, and the `TestMoveSystem` in `tests/unit/ecs/test_system.cpp:37-53` for the access-declaration idiom.

**Files:**
- Create: `engine/scene/systems/velocity_integrator.h`
- Create: `engine/scene/systems/velocity_integrator.cpp`
- Modify: `engine/scene/CMakeLists.txt` (systems list, after `systems/compute_world_transforms.cpp`)
- Modify: `tests/unit/scene/CMakeLists.txt`
- Test: `tests/unit/scene/test_velocity_integrator.cpp`

**Interface contract (used by this task AND Task 4 and Task 5):**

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

Behavior of `OnUpdate()`:
1. Read `SimulationStep` singleton. If absent, do nothing (a system must tolerate not being driven; matches `ComputeWorldTransforms`'s defensive singleton check).
2. For each entity with both `Transform` and `Velocity`: `transform.position += velocity.linear * step.fixedDeltaSeconds`.
3. If that entity's position actually changed (non-zero velocity * dt), enqueue it into `TransformDirtyQueue` and set `TransformDirty::value = true` — using the same `QueueDirty` semantics as `SceneWorld`. Because the integrator operates directly on a `World` (not a `SceneWorld`), it replicates the minimal dirty-marking inline against the singleton + component, exactly as the shared test helper `tests/shared/scene/transform_dirty_test_helpers.h:17-32` does. This keeps `duct_scene`'s system free of a `SceneWorld` dependency (a System owns only a `World&`).

- [ ] **Step 1: Write the failing test**

Create `tests/unit/scene/test_velocity_integrator.cpp`:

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

- [ ] **Step 2: Run test to verify it fails**

Run: `.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-vcpkg-nmake --target duct_test_velocity_integrator`
Expected: FAIL — configure error `Cannot find source file: test_velocity_integrator.cpp` OR compile error `cannot open source file "engine/scene/systems/velocity_integrator.h"`.

- [ ] **Step 3: Create the integrator header**

Create `engine/scene/systems/velocity_integrator.h`:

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

- [ ] **Step 4: Create the integrator implementation**

Create `engine/scene/systems/velocity_integrator.cpp`:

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

- [ ] **Step 5: Register the system in `duct_scene`**

In `engine/scene/CMakeLists.txt`, in the source list, after `systems/compute_world_transforms.cpp` (≈line 16) add:

```cmake
    systems/velocity_integrator.h
    systems/velocity_integrator.cpp
```

(If a mirrored `source_group(TREE ...)` block lists the same system paths, add the identical two lines there too.)

- [ ] **Step 6: Add the test target**

In `tests/unit/scene/CMakeLists.txt`, append:

```cmake
duct_add_gtest(duct_test_velocity_integrator
    SOURCES test_velocity_integrator.cpp
    LIBS
    duct_scene
    LABELS unit
)
```

- [ ] **Step 7: Reconfigure, build, and run the test**

Run: `.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --preset debug-vcpkg-nmake`
Then: `.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-nmake-no-benchmark --output-on-failure -R duct_test_velocity_integrator`
Expected: PASS — 4 tests.

- [ ] **Step 8: Commit**

```bash
git add engine/scene/systems/velocity_integrator.h engine/scene/systems/velocity_integrator.cpp engine/scene/CMakeLists.txt tests/unit/scene/test_velocity_integrator.cpp tests/unit/scene/CMakeLists.txt
git commit -m "feat(scene): add VelocityIntegrator simulation system"
```

---

### Task 4: Dual-domain handoff test (keystone)

The test that proves the *architecture*, not just one system. It stands up TWO `ecs::Scheduler` instances over ONE `World` — a simulation scheduler (`VelocityIntegrator` in `Update`) and a render scheduler (`ComputeWorldTransforms` in `PostUpdate`) — runs the simulation scheduler N times then the render scheduler once, and asserts the moved position propagated all the way to `LocalToWorld`. This is the contract Task 5 wires into the real game loop.

This is a pure-logic test (no RHI/window), so it belongs in `tests/unit/scene/` linking `duct_scene` (which transitively provides `duct_ecs` and `duct_core`; see `engine/scene/CMakeLists.txt:28-32`).

**Files:**
- Test: `tests/unit/scene/test_dual_domain_handoff.cpp`
- Modify: `tests/unit/scene/CMakeLists.txt`

- [ ] **Step 1: Write the failing test**

Create `tests/unit/scene/test_dual_domain_handoff.cpp`:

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

- [ ] **Step 2: Add the test target**

In `tests/unit/scene/CMakeLists.txt`, append:

```cmake
duct_add_gtest(duct_test_dual_domain_handoff
    SOURCES test_dual_domain_handoff.cpp
    LIBS
    duct_scene
    LABELS "unit;ecs"
)
```

- [ ] **Step 3: Reconfigure, build, and run the test**

Run: `.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --preset debug-vcpkg-nmake`
Then: `.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-nmake-no-benchmark --output-on-failure -R duct_test_dual_domain_handoff`
Expected: PASS — 1 test. (This depends on Tasks 2 and 3 being complete. If `VelocityIntegrator` or `Velocity` are missing, it fails to compile — that is the correct ordering signal.)

- [ ] **Step 4: Commit**

```bash
git add tests/unit/scene/test_dual_domain_handoff.cpp tests/unit/scene/CMakeLists.txt
git commit -m "test(scene): prove dual-domain simulation-to-render handoff"
```

---
### Task 5: Wire the simulation domain into the application

Connect the proven pieces to the real engine. Add the simulation `Scheduler` + `VelocityIntegrator` to `ApplicationRuntimeState`, build them during `Application::Create`, and execute the scheduler inside the fixed-step loop in `game_loop.cpp` — the loop that today computes `simSteps` but has an empty body (`engine/application/game_loop.cpp:92-96`).

This task has no unit test of its own (it is integration wiring of already-tested units); verification is "the engine still builds and the full suite stays green," plus the keystone test from Task 4 covers the logic. Follow the existing render-scheduler construction pattern at `engine/application/scene_preview_render_path.cpp:905-925`.

**Files:**
- Modify: `engine/application/internal/application_internal.h:33-46` (`ApplicationRuntimeState`)
- Modify: `engine/application/application.cpp:228-231` (construction) — and add the build block after it
- Modify: `engine/application/game_loop.cpp:92-96` (fixed loop body) and its includes

- [ ] **Step 1: Add simulation members to `ApplicationRuntimeState`**

In `engine/application/internal/application_internal.h`, add the include near the other engine includes (after line 14, `#include "engine/ecs/world.h"`):

```cpp
#include "engine/ecs/scheduler.h"
#include "engine/scene/systems/velocity_integrator.h"
```

Then extend the struct (currently lines 33-46) — add the two members after `cameraSystem` (line 43):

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

- [ ] **Step 2: Construct and build the simulation scheduler in `Application::Create`**

In `engine/application/application.cpp`, immediately after the `cameraSystem` construction (line 231: `runtimeState->cameraSystem = std::make_unique<camera::CameraSystem>(runtimeState->world);`), insert:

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

Add the includes at the top of `application.cpp` if not already present (place near the existing `engine/scene/...` includes):

```cpp
#include "engine/ecs/scheduler.h"
#include "engine/scene/systems/velocity_integrator.h"
```

(`<string>` is already included transitively via the existing error-message construction in this file; if the build complains, add `#include <string>`.)

- [ ] **Step 3: Drive the simulation scheduler from the fixed loop**

In `engine/application/game_loop.cpp`, add the include after line 8 (`#include "engine/core/time/fixed_step_accumulator.h"`):

```cpp
#include "engine/core/time/simulation_step.h"
#include "engine/ecs/scheduler.h"
#include "engine/ecs/world.h"
```

Replace the empty fixed-step loop (currently lines 92-96):

```cpp
        const std::uint32_t simSteps = simAccumulator.Advance(frameDelta.scaledSeconds);
        for (std::uint32_t step = 0; step < simSteps; ++step) {
            DUCT_PROFILE_SCOPE("FixedUpdate");
            // (no dt-consuming simulation systems registered yet)
        }
```

with:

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

Add the `simTick` counter next to the accumulator declaration (after line 34, the `simAccumulator` construction):

```cpp
    std::uint64_t simTick = 0;
```

- [ ] **Step 4: Build the whole engine and run the full unit suite**

Run: `.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-vcpkg-nmake`
Expected: SUCCESS — clean build, no warnings-as-errors. The `impl->runtimeState_` access compiles because `game_loop.cpp` already includes `application_internal.h` (line 3) and already dereferences `impl->runtimeState_` elsewhere is via accessors — confirm `runtimeState_` is reachable; it is a member of `Application::Impl` and `game_loop.cpp` uses `auto* impl = app.impl_.get();` at line 24.

Then: `.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-nmake-no-benchmark --output-on-failure`
Expected: PASS — entire unit suite green, including the new `duct_test_simulation_step`, `duct_test_velocity_component`, `duct_test_velocity_integrator`, `duct_test_dual_domain_handoff`.

- [ ] **Step 5: Commit**

```bash
git add engine/application/internal/application_internal.h engine/application/application.cpp engine/application/game_loop.cpp
git commit -m "feat(application): drive simulation scheduler in fixed-timestep loop"
```

---

## Final Verification

After all five tasks, run the full default flow plus a Linux portability check (the project targets Windows + Linux):

- [ ] **Full unit + integration suite (NMake, watchdog-wrapped):**

```
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-vcpkg-nmake
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-nmake-no-benchmark --output-on-failure
```
Expected: all green.

- [ ] **Linux portability check (catches MSVC-only constructs):**

```
.\tools\run_wsl_linux_verification.ps1 -Compiler both
```
Expected: configures, builds, and tests under gcc + clang via WSL.

- [ ] **Confirm no architecture-doc drift:** This plan adds a new `time/` type and new `scene/` component+system but introduces no new CMake *target*, no new module dependency edge, and no front-matter-visible status change (all additions land in existing targets `duct_core` / `duct_scene` / `duct_application`). Therefore no `archmap` regeneration is required. Sanity-check with:

```
git diff --check
```
Expected: no whitespace errors. If any `docs/architecture/**` front-matter was touched (it should not have been), follow the archmap workflow in `AGENTS.md`.

---

## Self-Review (completed by plan author)

**1. Spec coverage** — every element of the agreed design maps to a task:

| Spec element (from discussion) | Task |
|---|---|
| Two execution domains, same `Scheduler` impl, two instances/run contexts | Task 5 (sim scheduler) + existing render scheduler; proven in Task 4 |
| Fixed loop runs *only* the simulation scheduler | Task 5 Step 3 |
| Render path runs *only* the render scheduler (unchanged) | Design Decision 1 (no change) |
| `SimulationStep`: fixed dt, tick/step index, interpolation alpha ownership | Task 1 |
| Simulation writes authoritative `Transform` | Task 3 |
| Render consumes final state (`Transform → LocalToWorld`) | Task 4 asserts it; `ComputeWorldTransforms` unchanged |
| Minimal real system: `Velocity → Transform.position` integrator | Tasks 2 + 3 |
| Dirty-protocol participation so movement reaches the renderer | Design Decision 2; Task 3 Steps 1,4 |
| Explicitly NOT physics/gameplay/replication/prediction/interpolation-UI | Design Decision 6; alpha has producer but no consumer (Decision 4) |

No gaps found.

**2. Placeholder scan** — no `TBD`/`TODO`/"handle edge cases"/"similar to Task N"/bare "write tests". Every code step shows complete code; every run step shows the exact command and expected outcome.

**3. Type consistency** — verified across tasks:
- `SimulationStep{ float fixedDeltaSeconds; std::uint64_t tick; float interpolationAlpha; }` — identical in Tasks 1, 3, 4, 5.
- `Velocity{ duct::math::float3 linear; }` — identical in Tasks 2, 3, 4.
- `VelocityIntegrator(World&)` / `OnUpdate()` / `DeclareAccess()` — identical signature in Tasks 3, 4, 5.
- `world.SetSingleton<T>()` returns `T&`, `GetSingleton<T>()` returns `Result<reference_wrapper<T>>` — usage matches `engine/ecs/world.h:84-91`.
- `Scheduler::RegisterSystem(Stage, System&)`, `Build()→Result<void>`, `Execute()→Result<void>` — matches `engine/ecs/scheduler.h:55-71`.
- `float4x4::GetTranslation()` — matches `engine/core/math/mat4.h:328`; `float3 operator+=`/`operator*(float3,float)`/`operator==` — match `engine/core/math/vec3.h:37,25,69`.

No inconsistencies found.

---

## Future Roadmap: B → D → C (direction only — NOT tasks for this plan)

> **Read this first:** The items below are **not** executable steps. They are a memory aid for the agreed sequence after A lands. Each becomes its own full plan (via `superpowers:writing-plans`) when its turn comes — do **not** implement from these notes; re-investigate against current code first. Facts here are from the 2026-06-15 code investigation and will drift.

### B — Inspector write-back + dirty tracking + scene save  *(do after A)*

**Why second:** highest-leverage. Turns reflection from "displays metadata" into "modifies runtime state," and lets editor edits enter the persistent format. Every later system (camera, light, Transform, future physics params) becomes tunable + saveable + regression-testable in the Inspector. Compounds on A's real authoritative state.

**Already real (don't rebuild):** ImGui wired; read-only Inspector renders reflected components (`engine/ui/editor_panels/inspector_panel.cpp`); `PropertyInfo::SetValue`/`CanWrite` work (`engine/core/reflection/type_registry.h:100-144`); `SceneSerializer::Save/Load` is production-grade, scene v4 (`engine/scene/scene_serializer.h:21-24`).

**Must build:** mutable component-accessor registry (only **const** accessors registered today in `editor_reflection_context.cpp`); make `PropertyRenderer` writable (remove the `ImGui::BeginDisabled()` wrap, route edits through `PropertyInfo::SetValue`); editor dirty flag (none exists); a Save action + scene file-path state that calls `SceneSerializer::Save`.

**Key gotcha:** the **E4 enum-reflection gap** (`[[editor-e4-enum-reflection-gap]]`) — enum properties have a container but no reflection bridge for a dropdown. Decide up front: land the enum bridge as a prerequisite, or scope B to non-enum properties first.

**Rough size:** ~2 focused days. It's a write-back **layer**, not "wire two links."

### D — N2 networking replication pilot  *(do after B)*

**Why third:** by here it can replicate A's real authoritative `Transform` state and benefit from B's tuning/saving. Earlier, there'd be almost nothing real to replicate.

**Already real (don't rebuild):** `engine/networking/` (~547 LOC) — loopback transport, little-endian packet codec (`PacketWriter`/`PacketReader`), strong network-ID types, 28 tests. Standalone lib, not wired to Application. **A produces the authoritative tick** (`SimulationStep.tick`) this layer reads.

**Must build:** the **`PropertyHints::Replicated` bit is not yet in core** — land it first (own small step) or fold into D's plan. Then: replication schema derived from the `Replicated` hint (never a hardcoded component list — project rule), snapshot capture, diff/change detection, encode via `PacketWriter`, decode+apply on the receiver, and a replication phase in the schedule.

**Key gotcha:** codec is **independent of** reflection/persistent serialization by design — don't couple wire format to the on-disk v4 format. `NetworkEntityId` is session-scoped, never replaces `SceneEntityId`.

**Scope as a pilot:** sync one POD component (Transform) host→client over loopback to prove metadata sufficiency. Not the full replication system.

### C — Rendering/infrastructure hardening  *(keep on radar; pull in only when pressure is real)*

**Posture:** don't pre-build. Move only when system count or render load actually demands it — these are the 3c load-bearing gaps, not features that "go missing."

**Candidates (from `CODEBASE_REALITY.md` §3c):** Frame Graph real compiler (auto-barrier / resource aliasing / pass culling — currently sequential only, `engine/rendering/frame_graph`); GPU memory allocator / VMA boundary (currently raw Vulkan allocation); descriptor pool growth (fixed 64); then GPU culling / instancing / LOD on the scene renderer.

**Trigger signals:** many passes needing manual barriers; large resource counts needing residency/aliasing; descriptor-type overflow; draw-call counts where CPU culling/no-instancing bottlenecks.



