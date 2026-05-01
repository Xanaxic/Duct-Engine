# Scene v0 Minimum Core Implementation Plan

> **For Claude:** REQUIRED SUB-SKILL: Use superpowers:executing-plans to implement this plan task-by-task.

**Goal:** Build the minimum Scene & World layer (L5) on top of ECS: Transform hierarchy, name/tag lookup, and scene save/load via binary serialization.

**Architecture:** Pure-ECS design — Scene is a "view" over ECS World. `duct_scene` defines pure-data Components (Transform, LocalToWorld, Parent, Children, Name, Tag), one System (ComputeWorldTransforms), and a `SceneWorld` facade for hierarchy/name/tag operations. Scene serialization uses existing BinaryWriter/Reader.

**Tech Stack:** C++20, EnTT (via duct_ecs), duct_serialization, duct::math types

---

## Pre-requisites & Reading

Before implementing any task, read:
- `.github/copilot-instructions.md`
- `docs/engineering/agent-coding-guidelines.md`
- `docs/engineering/project-coding-overrides.md`
- `docs/architecture/00-overview.md` (layer stack, dependency graph)
- `docs/architecture/01-core/04-ecs.md`
- `docs/architecture/01-core/14-serialization.md`
- `docs/architecture/02-systems/05-scene-world.md` (reference for full design; v0 scope is subset)

---

## Scope & Non-Scope

### In scope (v0)
- `Transform` component (position, rotation, scale) — pure data, with DUCT_REFLECT
- `LocalToWorld` component (computed float4x4 cache, NOT serialized)
- `Parent` component (EntityHandle, serialized)
- `Children` component (std::vector<EntityHandle>, NOT serialized — rebuilt on load)
- `Name` component (std::string display name)
- `Tag` component (std::string unique tag, with O(1) lookup index)
- `TransformDirty` tag component (empty struct, marks entities needing world matrix recompute)
- `ComputeWorldTransforms` System — dirty propagation + hierarchy traversal
- `SceneWorld` facade — SetParent/GetParent/GetChildren, SetName/FindByName, SetTag/FindByTag, CreateEntity/DestroyEntity with cascade
- Scene save/load — serialize all entities and their components to/from binary format
- `duct_scene` CMake target (depends on `duct_ecs` + `duct_serialization`)

### Out of scope (v1+)
- Loose Octree / spatial index
- Frustum Culling / LOD selection / VisibilityState
- Scene streaming / Sector / World Composition / Origin Shifting
- Scene Variants
- CollisionLayer / SceneLayer
- Spatial query interface (Raycast, SphereOverlap)
- Scene graph utilities (FindByPath, subtree bounds)
- Multiple scenes per World
- Prefab /Scene instantiation

---

## Task 1: Add DeducePropertyType for math types + Quat serialization support

**Files:**
- Modify: `engine/serialization/reflection_registry.h`
- Modify: `engine/serialization/binary_writer.cpp`
- Modify: `engine/serialization/binary_reader.cpp`
- Modify: `tests/unit/serialization/test_reflection_macros.cpp`

**Step 1: Add includes and specializations to reflection_registry.h**

In `engine/serialization/reflection_registry.h`, add after the existing `EntityHandle` specialization:

```cpp
// Include math types for DeducePropertyType specializations
#include "engine/core/math/vec3.h"
#include "engine/core/math/quat.h"

// ── DeducePropertyType specializations for math types ──

template <>
constexpr auto DeducePropertyType<duct::math::float3>() -> duct::core::PropertyType {
    return duct::core::PropertyType::Float3;
}

template <>
constexpr auto DeducePropertyType<duct::math::Quat>() -> duct::core::PropertyType {
    return duct::core::PropertyType::Quat;
}
```

**Step 2: Add Quat support to BinaryWriter::WritePropertyValue**

In `engine/serialization/binary_writer.cpp`, in the `WritePropertyValue` switch, add before the `default:` case:

```cpp
    case duct::core::PropertyType::Quat: {
        auto* f = static_cast<const float*>(data);
        for (int i = 0; i < 4; ++i) {
            std::uint32_t bits;
            std::memcpy(&bits, &f[i], sizeof(float));
            WriteU32(bits);
        }
        break;
    }
```

**Step 3: Add Quat support to BinaryReader::ReadPropertyValue**

In `engine/serialization/binary_reader.cpp`, in the `ReadPropertyValue` switch, add before the `default:` case:

```cpp
    case duct::core::PropertyType::Quat: {
        auto* f = static_cast<float*>(data);
        for (int i = 0; i < 4; ++i) {
            auto bitsResult = ReadU32(offset);
            if (bitsResult.IsErr()) return AsVoidErr(bitsResult);
            std::memcpy(&f[i], &bitsResult.Unwrap(), sizeof(float));
        }
        break;
    }
```

**Step 4: Add test case**

In `tests/unit/serialization/test_reflection_macros.cpp`, add:

```cpp
#include "engine/core/math/vec3.h"
#include "engine/core/math/quat.h"

// Test that DeducePropertyType maps math types correctly
TEST_CASE("DeducePropertyType math types") {
    CHECK(DeducePropertyType<duct::math::float3>() == duct::core::PropertyType::Float3);
    CHECK(DeducePropertyType<duct::math::Quat>() == duct::core::PropertyType::Quat);
}
```

**Step 5: Build and test**

```powershell
.\tools\with_msvc_env.ps1 cmake --build --preset debug-vcpkg --target duct_serialization
.\tools\with_msvc_env.ps1 ctest --preset debug --output-on-failure -R duct_test_reflection_macros
```

**Step 6: Commit**

```bash
git add engine/serialization/reflection_registry.h engine/serialization/binary_writer.cpp engine/serialization/binary_reader.cpp tests/unit/serialization/test_reflection_macros.cpp
git commit -m "feat(serialization): add DeducePropertyType for float3/Quat and Quat serialization support"
```

---

## Task 2: Create duct_scene target and directory structure

**Files:**
- Create: `engine/scene/CMakeLists.txt`
- Create: `engine/scene/scene.cpp` (placeholder)
- Modify: `engine/CMakeLists.txt`
- Create: `tests/unit/scene/CMakeLists.txt`
- Modify: `tests/unit/CMakeLists.txt`

**Step 1: Create engine/scene/CMakeLists.txt**

```cmake
add_library(duct_scene STATIC
    scene.cpp
    # Components added by subsequent tasks
    # Systems added by subsequent tasks
    # SceneWorld added by subsequent tasks
)

target_include_directories(duct_scene PUBLIC
    ${PROJECT_SOURCE_DIR}
)

target_link_libraries(duct_scene PUBLIC
    duct_ecs
    duct_serialization
)

target_compile_features(duct_scene PUBLIC cxx_std_20)

target_compile_definitions(duct_scene PUBLIC
    $<$<CONFIG:Debug>:DUCT_DEBUG>
    $<$<CONFIG:RelWithDebInfo>:DUCT_DEVELOPMENT>
    $<$<CONFIG:Release>:DUCT_RELEASE>
)

if(WIN32)
    target_compile_definitions(duct_scene PUBLIC DUCT_PLATFORM_WINDOWS)
elseif(UNIX AND NOT APPLE)
    target_compile_definitions(duct_scene PUBLIC DUCT_PLATFORM_LINUX)
endif()

duct_set_target_warnings(duct_scene)

source_group(TREE ${CMAKE_CURRENT_SOURCE_DIR} FILES
    scene.cpp
)
```

**Step 2: Create engine/scene/scene.cpp**

```cpp
// Duct Engine — Scene module placeholder.
// Components, systems, and SceneWorld are implemented in their own files.
```

**Step 3: Add scene subdirectory to engine/CMakeLists.txt**

Add line after `add_subdirectory(serialization)`:
```cmake
add_subdirectory(scene)
```

**Step 4: Create tests/unit/scene/CMakeLists.txt**

```cmake
# Scene unit tests added by subsequent tasks
```

**Step 5: Add scene test subdirectory to tests/unit/CMakeLists.txt**

Add line after `add_subdirectory(serialization)`:
```cmake
add_subdirectory(scene)
```

**Step 6: Configure and build**

```powershell
.\tools\with_msvc_env.ps1 cmake --preset debug-vcpkg
.\tools\with_msvc_env.ps1 cmake --build --preset debug-vcpkg --target duct_scene
```

**Step 7: Commit**

```bash
git add engine/scene/ engine/CMakeLists.txt tests/unit/scene/ tests/unit/CMakeLists.txt
git commit -m "feat(scene): create duct_scene target and directory structure"
```

---

## Task 3: Define Scene Components (Transform, LocalToWorld)

**Files:**
- Create: `engine/scene/components/transform.h`
- Create: `engine/scene/components/transform.cpp`
- Modify: `engine/scene/CMakeLists.txt`
- Create: `tests/unit/scene/test_transform.cpp`
- Modify: `tests/unit/scene/CMakeLists.txt`

**Step 1: Create engine/scene/components/transform.h**

```cpp
#pragma once

#include "engine/core/math/vec3.h"
#include "engine/core/math/quat.h"
#include "engine/core/math/mat4.h"
#include "engine/serialization/reflection_macros.h"

namespace duct::scene {

// Local transform component — position, rotation, scale.
// Serialized as part of scene save/load.
struct Transform {
    duct::math::float3 position{};
    duct::math::Quat rotation = duct::math::Quat::Identity();
    duct::math::float3 scale{1.0F, 1.0F, 1.0F};

    DUCT_REFLECT()
};

// Cached world-space matrix. Computed by ComputeWorldTransforms System.
// NOT serialized — rebuilt on load.
struct LocalToWorld {
    duct::math::float4x4 matrix = duct::math::float4x4::Identity();
};

} // namespace duct::scene
```

**Step 2: Create engine/scene/components/transform.cpp**

```cpp
#include "transform.h"

DUCT_REFLECT_BEGIN(duct::scene::Transform)
    DUCT_PROPERTY(position, "Position")
    DUCT_PROPERTY(rotation, "Rotation")
    DUCT_PROPERTY(scale, "Scale")
DUCT_REFLECT_END()
```

**Step 3: Update engine/scene/CMakeLists.txt**

Add to `add_library(duct_scene STATIC`:
```
    components/transform.h
    components/transform.cpp
```

Add to `source_group`:
```
    components/transform.h
    components/transform.cpp
```

**Step 4: Create tests/unit/scene/test_transform.cpp**

```cpp
#include "engine/scene/components/transform.h"

#include "engine/serialization/reflection_registry.h"
#include "engine/serialization/binary_writer.h"
#include "engine/serialization/binary_reader.h"

#include <doctest/doctest.h>

namespace duct::scene {
namespace {

TEST_CASE("Transform default values") {
    Transform t;
    CHECK(t.position.x == 0.0F);
    CHECK(t.position.y == 0.0F);
    CHECK(t.position.z == 0.0F);
    CHECK(t.rotation.x == 0.0F);
    CHECK(t.rotation.y == 0.0F);
    CHECK(t.rotation.z == 0.0F);
    CHECK(t.rotation.w == 1.0F);
    CHECK(t.scale.x == 1.0F);
    CHECK(t.scale.y == 1.0F);
    CHECK(t.scale.z == 1.0F);
}

TEST_CASE("LocalToWorld default is identity") {
    LocalToWorld ltw;
    CHECK(ltw.matrix.m[0][0] == 1.0F);
    CHECK(ltw.matrix.m[1][1] == 1.0F);
    CHECK(ltw.matrix.m[2][2] == 1.0F);
    CHECK(ltw.matrix.m[3][3] == 1.0F);
}

TEST_CASE("Transform round-trip through binary serialization") {
    duct::core::TypeRegistry registry;
    duct::serial::ReflectionRegistry reflReg(registry);
    auto regResult = Transform::RegisterReflection(reflReg);
    REQUIRE(regResult.IsOk());

    Transform original;
    original.position = duct::math::float3{1.0F, 2.0F, 3.0F};
    original.rotation = duct::math::Quat{0.0F, 0.0F, 0.0F, 1.0F};
    original.scale = duct::math::float3{2.0F, 2.0F, 2.0F};

    duct::serial::BinaryWriter writer(registry);
    writer.BeginDocument();
    auto writeResult = writer.WriteObject(&original, Transform::StaticTypeHash());
    REQUIRE(writeResult.IsOk());
    auto data = writer.EndDocument();

    duct::serial::BinaryReader reader(registry);
    auto readResult = reader.BeginDocument(data);
    REQUIRE(readResult.IsOk());

    Transform restored;
    auto readObjResult = reader.ReadObject(&restored, Transform::StaticTypeHash());
    REQUIRE(readObjResult.IsOk());

    CHECK(restored.position.x == 1.0F);
    CHECK(restored.position.y == 2.0F);
    CHECK(restored.position.z == 3.0F);
    CHECK(restored.scale.x == 2.0F);
    CHECK(restored.scale.y == 2.0F);
    CHECK(restored.scale.z == 2.0F);
}

} // namespace
} // namespace duct::scene
```

**Step 5: Update tests/unit/scene/CMakeLists.txt**

```cmake
add_executable(duct_test_scene_transform
    test_transform.cpp
)

target_link_libraries(duct_test_scene_transform PRIVATE
    duct_scene
)

duct_set_target_warnings(duct_test_scene_transform)

add_test(NAME duct_test_scene_transform COMMAND duct_test_scene_transform)
set_tests_properties(duct_test_scene_transform PROPERTIES LABELS unit)
```

**Step 6: Build and test**

```powershell
.\tools\with_msvc_env.ps1 cmake --build --preset debug-vcpkg --target duct_scene
.\tools\with_msvc_env.ps1 cmake --build --preset debug-vcpkg --target duct_test_scene_transform
.\tools\with_msvc_env.ps1 ctest --preset debug --output-on-failure -R duct_test_scene_transform
```

**Step 7: Commit**

```bash
git add engine/scene/components/ engine/scene/CMakeLists.txt tests/unit/scene/
git commit -m "feat(scene): add Transform and LocalToWorld components with serialization"
```

---

## Task 4: Define Hierarchy Components (Parent, Children, TransformDirty)

**Files:**
- Create: `engine/scene/components/hierarchy.h`
- Modify: `engine/scene/CMakeLists.txt`
- Create: `tests/unit/scene/test_hierarchy_components.cpp`
- Modify: `tests/unit/scene/CMakeLists.txt`

**Step 1: Create engine/scene/components/hierarchy.h**

```cpp
#pragma once

#include "engine/core/entity_handle.h"

#include <vector>

namespace duct::scene {

// Points to parent entity. EntityHandle::Null() means no parent.
// Serialized. Children vector is rebuilt on load.
struct Parent {
    duct::ecs::EntityHandle entity{};
};

// List of direct child entities.
// NOT serialized — rebuilt by SceneWorld::SetParent on load.
struct Children {
    std::vector<duct::ecs::EntityHandle> entities{};
};

// Empty tag component. If present, ComputeWorldTransforms will
// recompute this entity's LocalToWorld in the next frame.
struct TransformDirty {};

} // namespace duct::scene
```

**Step 2: Update engine/scene/CMakeLists.txt**

Add to library sources and source_group:
```
    components/hierarchy.h
```

**Step 3: Create tests/unit/scene/test_hierarchy_components.cpp**

```cpp
#include "engine/scene/components/hierarchy.h"

#include <doctest/doctest.h>

namespace duct::scene {
namespace {

TEST_CASE("Parent default is null") {
    Parent p;
    CHECK(p.entity.IsNull());
}

TEST_CASE("Children default is empty") {
    Children c;
    CHECK(c.entities.empty());
}

TEST_CASE("Parent can reference an entity") {
    Parent p;
    p.entity = duct::ecs::EntityHandle{1, 1};
    CHECK(!p.entity.IsNull());
    CHECK(p.entity.index == 1);
    CHECK(p.entity.generation == 1);
}

TEST_CASE("Children can hold entity references") {
    Children c;
    c.entities.push_back(duct::ecs::EntityHandle{1, 1});
    c.entities.push_back(duct::ecs::EntityHandle{2, 1});
    CHECK(c.entities.size() == 2);
}

TEST_CASE("TransformDirty is empty tag") {
    TransformDirty td;
    (void)td; // Compiles and is instantiable
}

} // namespace
} // namespace duct::scene
```

**Step 4: Update tests/unit/scene/CMakeLists.txt**

Add:
```cmake
add_executable(duct_test_scene_hierarchy_components
    test_hierarchy_components.cpp
)

target_link_libraries(duct_test_scene_hierarchy_components PRIVATE
    duct_scene
)

duct_set_target_warnings(duct_test_scene_hierarchy_components)

add_test(NAME duct_test_scene_hierarchy_components COMMAND duct_test_scene_hierarchy_components)
set_tests_properties(duct_test_scene_hierarchy_components PROPERTIES LABELS unit)
```

**Step 5: Build and test**

```powershell
.\tools\with_msvc_env.ps1 cmake --build --preset debug-vcpkg --target duct_test_scene_hierarchy_components
.\tools\with_msvc_env.ps1 ctest --preset debug --output-on-failure -R duct_test_scene_hierarchy
```

**Step 6: Commit**

```bash
git add engine/scene/components/hierarchy.h engine/scene/CMakeLists.txt tests/unit/scene/
git commit -m "feat(scene): add Parent, Children, and TransformDirty hierarchy components"
```

---

## Task 5: Define Name and Tag Components

**Files:**
- Create: `engine/scene/components/name_tag.h`
- Modify: `engine/scene/CMakeLists.txt`
- Create: `tests/unit/scene/test_name_tag.cpp`
- Modify: `tests/unit/scene/CMakeLists.txt`

**Step 1: Create engine/scene/components/name_tag.h**

```cpp
#pragma once

#include <string>

namespace duct::scene {

// Display name for the entity (e.g., in editor hierarchy panel).
// Not required to be unique.
struct Name {
    std::string value{};
};

// Globally unique tag string for code-level entity lookup.
// SceneWorld maintains an O(1) HashMap<Tag, EntityHandle> index.
struct Tag {
    std::string value{};
};

} // namespace duct::scene
```

**Step 2: Update engine/scene/CMakeLists.txt**

Add to library sources and source_group:
```
    components/name_tag.h
```

**Step 3: Create tests/unit/scene/test_name_tag.cpp**

```cpp
#include "engine/scene/components/name_tag.h"

#include <doctest/doctest.h>

namespace duct::scene {
namespace {

TEST_CASE("Name default is empty string") {
    Name n;
    CHECK(n.value.empty());
}

TEST_CASE("Name can be set") {
    Name n;
    n.value = "Player";
    CHECK(n.value == "Player");
}

TEST_CASE("Tag default is empty string") {
    Tag t;
    CHECK(t.value.empty());
}

TEST_CASE("Tag can be set") {
    Tag t;
    t.value = "MainCamera";
    CHECK(t.value == "MainCamera");
}

} // namespace
} // namespace duct::scene
```

**Step 4: Update tests/unit/scene/CMakeLists.txt**

Add:
```cmake
add_executable(duct_test_scene_name_tag
    test_name_tag.cpp
)

target_link_libraries(duct_test_scene_name_tag PRIVATE
    duct_scene
)

duct_set_target_warnings(duct_test_scene_name_tag)

add_test(NAME duct_test_scene_name_tag COMMAND duct_test_scene_name_tag)
set_tests_properties(duct_test_scene_name_tag PROPERTIES LABELS unit)
```

**Step 5: Build and test**

```powershell
.\tools\with_msvc_env.ps1 cmake --build --preset debug-vcpkg --target duct_test_scene_name_tag
.\tools\with_msvc_env.ps1 ctest --preset debug --output-on-failure -R duct_test_scene_name_tag
```

**Step 6: Commit**

```bash
git add engine/scene/components/name_tag.h engine/scene/CMakeLists.txt tests/unit/scene/
git commit -m "feat(scene): add Name and Tag components"
```

---

## Task 6: Implement ComputeWorldTransforms System

**Files:**
- Create: `engine/scene/systems/compute_world_transforms.h`
- Create: `engine/scene/systems/compute_world_transforms.cpp`
- Modify: `engine/scene/CMakeLists.txt`
- Create: `tests/unit/scene/test_compute_world_transforms.cpp`
- Modify: `tests/unit/scene/CMakeLists.txt`

**Step 1: Create engine/scene/systems/compute_world_transforms.h**

```cpp
#pragma once

#include "engine/ecs/system.h"

namespace duct::scene {

// Traverses Transform hierarchy and computes LocalToWorld matrices.
//
// Algorithm:
// 1. Find all entities with TransformDirty tag
// 2. For each dirty entity, walk UP to find the topmost dirty ancestor
// 3. For each subtree root:
//    a. Compute local matrix from Transform (TRS)
//    b. If has Parent: localToWorld = parent.LocalToWorld * localToWorld
//    c. Write LocalToWorld component
//    d. Recursively update children (parent move affects children)
//    e. Remove TransformDirty tag from each updated entity
//
// Only recomputes dirty subtrees — not the full hierarchy every frame.
//
// IMPORTANT (v0 limitation): Does NOT detect parent cycles (A->B->A).
// Caller is responsible for maintaining a DAG hierarchy. A cycle will
// cause infinite recursion / stack overflow. Max hierarchy depth is 256;
// deeper trees will assert in debug builds.
class ComputeWorldTransforms : public duct::ecs::System {
public:
    explicit ComputeWorldTransforms(duct::ecs::World& world);
    void OnUpdate() override;

    static constexpr int kMaxHierarchyDepth = 256;

private:
    void UpdateEntityRecursive(duct::ecs::EntityHandle entity,
                               const duct::math::float4x4& parentWorldMatrix,
                               int depth);
};
public:
    explicit ComputeWorldTransforms(duct::ecs::World& world);
    void OnUpdate() override;

private:
    void UpdateEntityRecursive(duct::ecs::EntityHandle entity,
                               const duct::math::float4x4& parentWorldMatrix);
};

} // namespace duct::scene
```

**Step 2: Create engine/scene/systems/compute_world_transforms.cpp**

```cpp
#include "compute_world_transforms.h"

#include "engine/scene/components/transform.h"
#include "engine/scene/components/hierarchy.h"
#include "engine/core/error/assert.h"

#include <algorithm>

namespace duct::scene {

ComputeWorldTransforms::ComputeWorldTransforms(duct::ecs::World& world)
    : System(world) {}

void ComputeWorldTransforms::OnUpdate() {
    // Collect all entities with TransformDirty before processing, since
    // we modify components during the recursive walk below.
    std::vector<duct::ecs::EntityHandle> dirtyEntities;
    world_.ForEach<Transform, TransformDirty>(
        [&](duct::ecs::EntityHandle e, Transform&, TransformDirty&) {
            dirtyEntities.push_back(e);
        });

    for (auto entity : dirtyEntities) {
        // May have been cleaned already by a prior recursive subtree walk
        if (!world_.HasComponent<TransformDirty>(entity)) {
            continue;
        }

        // Walk up to find the topmost dirty ancestor so we update the
        // entire dirty subtree once from the root.
        auto current = entity;
        while (true) {
            auto parentResult = world_.GetComponent<Parent>(current);
            if (parentResult.IsErr()) break;
            auto parentHandle = parentResult.Unwrap().get().entity;
            if (parentHandle.IsNull()) break;
            if (!world_.IsEntityValid(parentHandle)) break;
            if (!world_.HasComponent<TransformDirty>(parentHandle)) break;
            current = parentHandle;
        }

        // Compute parent's world matrix for the subtree root
        duct::math::float4x4 parentWorldMatrix = duct::math::float4x4::Identity();
        auto parentResult = world_.GetComponent<Parent>(current);
        if (parentResult.IsOk()) {
            auto parentHandle = parentResult.Unwrap().get().entity;
            if (!parentHandle.IsNull() && world_.IsEntityValid(parentHandle)) {
                auto parentLtwResult = world_.GetComponent<LocalToWorld>(parentHandle);
                if (parentLtwResult.IsOk()) {
                    parentWorldMatrix = parentLtwResult.Unwrap().get().matrix;
                }
            }
        }

        UpdateEntityRecursive(current, parentWorldMatrix, 0);
    }
}

void ComputeWorldTransforms::UpdateEntityRecursive(
    duct::ecs::EntityHandle entity,
    const duct::math::float4x4& parentWorldMatrix,
    int depth) {

    DUCT_ASSERT(depth < kMaxHierarchyDepth,
        "Transform hierarchy exceeds max depth (possible cycle?)");

    auto transformResult = world_.GetComponent<Transform>(entity);
    if (transformResult.IsErr()) return;

    const auto& transform = transformResult.Unwrap().get();

    // Compute local matrix: TRS (translation, rotation, scale)
    duct::math::float4x4 localMatrix = duct::math::float4x4::TRS(
        transform.position, transform.rotation, transform.scale);

    // World = parentWorld * local (column-major convention: parent applied second)
    duct::math::float4x4 worldMatrix = parentWorldMatrix * localMatrix;

    // Write or update LocalToWorld
    if (world_.HasComponent<LocalToWorld>(entity)) {
        auto ltwResult = world_.GetComponent<LocalToWorld>(entity);
        if (ltwResult.IsOk()) {
            ltwResult.Unwrap().get().matrix = worldMatrix;
        }
    } else {
        (void)world_.AddComponent<LocalToWorld>(entity, LocalToWorld{worldMatrix});
    }

    // Clean dirty flag
    (void)world_.RemoveComponent<TransformDirty>(entity);

    // Recurse to children (they need to know parent's new world matrix)
    auto childrenResult = world_.GetComponent<Children>(entity);
    if (childrenResult.IsOk()) {
        auto children = childrenResult.Unwrap().get().entities;
        for (auto child : children) {
            if (child.IsNull()) continue;
            if (!world_.IsEntityValid(child)) continue;
            UpdateEntityRecursive(child, worldMatrix, depth + 1);
        }
    }
}

} // namespace duct::scene
```

**Step 3: Update engine/scene/CMakeLists.txt**

Add to library sources:
```
    systems/compute_world_transforms.h
    systems/compute_world_transforms.cpp
```

Add to source_group similarly.

**Step 4: Create tests/unit/scene/test_compute_world_transforms.cpp**

```cpp
#include "engine/ecs/world.h"
#include "engine/scene/systems/compute_world_transforms.h"
#include "engine/scene/components/transform.h"
#include "engine/scene/components/hierarchy.h"

#include <doctest/doctest.h>

namespace duct::scene {
namespace {

TEST_CASE("ComputeWorldTransforms: single entity with identity transform") {
    duct::ecs::World world;
    auto e = world.CreateEntity();
    REQUIRE(!e.IsNull());

    auto addResult = world.AddComponent<Transform>(e);
    REQUIRE(addResult.IsOk());
    world.AddComponent<TransformDirty>(e);

    ComputeWorldTransforms system(world);
    system.OnUpdate();

    auto ltwResult = world.GetComponent<LocalToWorld>(e);
    REQUIRE(ltwResult.IsOk());
    const auto& ltw = ltwResult.Unwrap().get();
    // Should be identity (identity TRS * identity parent)
    CHECK(ltw.matrix.m[0][0] == 1.0F);
    CHECK(ltw.matrix.m[3][3] == 1.0F);

    // Dirty flag should be removed
    CHECK(!world.HasComponent<TransformDirty>(e));
}

TEST_CASE("ComputeWorldTransforms: non-identity position") {
    duct::ecs::World world;
    auto e = world.CreateEntity();

    Transform t;
    t.position = duct::math::float3{5.0F, 0.0F, 0.0F};
    world.AddComponent<Transform>(e, t);
    world.AddComponent<TransformDirty>(e);

    ComputeWorldTransforms system(world);
    system.OnUpdate();

    auto ltwResult = world.GetComponent<LocalToWorld>(e);
    REQUIRE(ltwResult.IsOk());
    const auto& ltw = ltwResult.Unwrap().get();
    // Column-major: column 3 rows 0-2 hold translation
    CHECK(ltw.matrix.m[3][0] == 5.0F);
}

TEST_CASE("ComputeWorldTransforms: parent-child hierarchy") {
    duct::ecs::World world;

    // Create parent at (1,0,0)
    auto parent = world.CreateEntity();
    Transform parentTransform;
    parentTransform.position = duct::math::float3{1.0F, 0.0F, 0.0F};
    world.AddComponent<Transform>(parent, parentTransform);
    world.AddComponent<TransformDirty>(parent);

    // Create child at (2,0,0) relative
    auto child = world.CreateEntity();
    Transform childTransform;
    childTransform.position = duct::math::float3{2.0F, 0.0F, 0.0F};
    world.AddComponent<Transform>(child, childTransform);
    world.AddComponent<TransformDirty>(child);

    // Set up hierarchy: parent <- child
    world.AddComponent<Parent>(child, Parent{parent});
    Children parentChildren;
    parentChildren.entities.push_back(child);
    world.AddComponent<Children>(parent, parentChildren);

    ComputeWorldTransforms system(world);
    system.OnUpdate();

    // Child world position should be parent(1,0,0) + child(2,0,0) = (3,0,0)
    auto ltwResult = world.GetComponent<LocalToWorld>(child);
    REQUIRE(ltwResult.IsOk());
    const auto& ltw = ltwResult.Unwrap().get();
    CHECK(ltw.matrix.m[3][0] == 3.0F);

    // Both dirty flags removed
    CHECK(!world.HasComponent<TransformDirty>(parent));
    CHECK(!world.HasComponent<TransformDirty>(child));
}

TEST_CASE("ComputeWorldTransforms: entity without dirty flag is skipped") {
    duct::ecs::World world;
    auto e = world.CreateEntity();
    world.AddComponent<Transform>(e);
    // No TransformDirty added

    ComputeWorldTransforms system(world);
    system.OnUpdate();

    // Should NOT have LocalToWorld (not dirty, so not computed)
    CHECK(!world.HasComponent<LocalToWorld>(e));
}

TEST_CASE("ComputeWorldTransforms: three-level hierarchy (grandparent->parent->child)") {
    duct::ecs::World world;

    // Grandparent at (1,0,0)
    auto gp = world.CreateEntity();
    Transform gpTransform;
    gpTransform.position = duct::math::float3{1.0F, 0.0F, 0.0F};
    world.AddComponent<Transform>(gp, gpTransform);
    world.AddComponent<TransformDirty>(gp);

    // Parent at (2,0,0) relative
    auto parent = world.CreateEntity();
    Transform pTransform;
    pTransform.position = duct::math::float3{2.0F, 0.0F, 0.0F};
    world.AddComponent<Transform>(parent, pTransform);
    world.AddComponent<TransformDirty>(parent);

    // Child at (3,0,0) relative
    auto child = world.CreateEntity();
    Transform cTransform;
    cTransform.position = duct::math::float3{3.0F, 0.0F, 0.0F};
    world.AddComponent<Transform>(child, cTransform);
    world.AddComponent<TransformDirty>(child);

    // Hierarchy: gp <- parent <- child
    world.AddComponent<Parent>(parent, Parent{gp});
    world.AddComponent<Parent>(child, Parent{parent});
    Children gpChildren;
    gpChildren.entities.push_back(parent);
    world.AddComponent<Children>(gp, gpChildren);
    Children pChildren;
    pChildren.entities.push_back(child);
    world.AddComponent<Children>(parent, pChildren);

    ComputeWorldTransforms system(world);
    system.OnUpdate();

    // Child world position: 1 + 2 + 3 = 6
    auto ltwResult = world.GetComponent<LocalToWorld>(child);
    REQUIRE(ltwResult.IsOk());
    CHECK(ltwResult.Unwrap().get().matrix.m[3][0] == 6.0F);

    // Parent world position: 1 + 2 = 3
    auto pLtwResult = world.GetComponent<LocalToWorld>(parent);
    REQUIRE(pLtwResult.IsOk());
    CHECK(pLtwResult.Unwrap().get().matrix.m[3][0] == 3.0F);
}

} // namespace
} // namespace duct::scene
```

**Step 5: Update tests/unit/scene/CMakeLists.txt**

Add:
```cmake
add_executable(duct_test_scene_compute_world_transforms
    test_compute_world_transforms.cpp
)

target_link_libraries(duct_test_scene_compute_world_transforms PRIVATE
    duct_scene
)

duct_set_target_warnings(duct_test_scene_compute_world_transforms)

add_test(NAME duct_test_scene_compute_world_transforms COMMAND duct_test_scene_compute_world_transforms)
set_tests_properties(duct_test_scene_compute_world_transforms PROPERTIES LABELS unit)
```

**Step 6: Build and test**

```powershell
.\tools\with_msvc_env.ps1 cmake --build --preset debug-vcpkg --target duct_scene
.\tools\with_msvc_env.ps1 cmake --build --preset debug-vcpkg --target duct_test_scene_compute_world_transforms
.\tools\with_msvc_env.ps1 ctest --preset debug --output-on-failure -R duct_test_scene_compute_world_transforms
```

**Step 7: Commit**

```bash
git add engine/scene/systems/ engine/scene/CMakeLists.txt tests/unit/scene/
git commit -m "feat(scene): implement ComputeWorldTransforms system with dirty propagation"
```

---

## Task 7: Implement SceneWorld Facade

**Files:**
- Create: `engine/scene/scene_world.h`
- Create: `engine/scene/scene_world.cpp`
- Modify: `engine/scene/CMakeLists.txt`
- Create: `tests/unit/scene/test_scene_world.cpp`
- Modify: `tests/unit/scene/CMakeLists.txt`

**Step 1: Create engine/scene/scene_world.h**

```cpp
#pragma once

#include "engine/ecs/world.h"
#include "engine/core/entity_handle.h"
#include "engine/core/error/result.h"

#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace duct::scene {

// High-level facade over an ECS World for scene hierarchy and entity lookup.
//
// SceneWorld does NOT own the ECS World — it binds to an existing one.
// It maintains secondary indexes (Tag -> Entity, Name -> Entities) for fast lookup.
class SceneWorld {
public:
    explicit SceneWorld(duct::ecs::World& world);

    // ── Entity lifecycle ──
    // Creates an entity. Automatically adds Transform, TransformDirty.
    [[nodiscard]] auto CreateEntity() -> duct::ecs::EntityHandle;

    // Destroys an entity and all its descendants (cascade).
    [[nodiscard]] auto DestroyEntity(duct::ecs::EntityHandle entity) -> duct::Result<void>;

    // ── Hierarchy operations ──
    // Set parent-child relationship. Pass EntityHandle::Null() to unparent.
    [[nodiscard]] auto SetParent(duct::ecs::EntityHandle child,
                                 duct::ecs::EntityHandle parent) -> duct::Result<void>;

    [[nodiscard]] auto GetParent(duct::ecs::EntityHandle entity) const
        -> std::optional<duct::ecs::EntityHandle>;

    [[nodiscard]] auto GetChildren(duct::ecs::EntityHandle entity) const
        -> std::vector<duct::ecs::EntityHandle>;

    // ── Name ──
    void SetName(duct::ecs::EntityHandle entity, std::string name);
    [[nodiscard]] auto GetName(duct::ecs::EntityHandle entity) const -> std::string;
    [[nodiscard]] auto FindByName(std::string_view name) const
        -> std::vector<duct::ecs::EntityHandle>;

    // ── Tag (globally unique) ──
    [[nodiscard]] auto SetTag(duct::ecs::EntityHandle entity,
                              std::string tag) -> duct::Result<void>;
    void RemoveTag(duct::ecs::EntityHandle entity);
    [[nodiscard]] auto FindByTag(std::string_view tag) const
        -> std::optional<duct::ecs::EntityHandle>;

    // ── Accessors ──
    [[nodiscard]] auto GetWorld() -> duct::ecs::World& { return world_; }
    [[nodiscard]] auto GetWorld() const -> const duct::ecs::World& { return world_; }

private:
    void CollectDescendants(duct::ecs::EntityHandle entity,
                            std::vector<duct::ecs::EntityHandle>& out);

    duct::ecs::World& world_;
    std::unordered_map<std::string, duct::ecs::EntityHandle> tagIndex_;
};

} // namespace duct::scene
```

**Step 2: Create engine/scene/scene_world.cpp**

```cpp
#include "scene_world.h"

#include "engine/scene/components/transform.h"
#include "engine/scene/components/hierarchy.h"
#include "engine/scene/components/name_tag.h"

#include <algorithm>

namespace duct::scene {

SceneWorld::SceneWorld(duct::ecs::World& world)
    : world_(world) {}

auto SceneWorld::CreateEntity() -> duct::ecs::EntityHandle {
    auto entity = world_.CreateEntity();
    (void)world_.AddComponent<Transform>(entity);
    (void)world_.AddComponent<TransformDirty>(entity);
    return entity;
}

auto SceneWorld::DestroyEntity(duct::ecs::EntityHandle entity) -> duct::Result<void> {
    if (!world_.IsEntityValid(entity)) {
        return duct::Result<void>::Err(
            duct::ErrorCode::EntityNotFound, "Entity not found");
    }

    // Collect all descendants for cascade delete
    std::vector<duct::ecs::EntityHandle> toDestroy;
    CollectDescendants(entity, toDestroy);
    toDestroy.push_back(entity);

    // Remove from indexes
    for (auto e : toDestroy) {
        if (world_.HasComponent<Tag>(e)) {
            RemoveTag(e);
        }
    }

    // Unparent from parent first
    auto parentResult = world_.GetComponent<Parent>(entity);
    if (parentResult.IsOk()) {
        auto parentHandle = parentResult.Unwrap().get().entity;
        if (!parentHandle.IsNull() && world_.IsEntityValid(parentHandle)) {
            auto childrenResult = world_.GetComponent<Children>(parentHandle);
            if (childrenResult.IsOk()) {
                auto& children = childrenResult.Unwrap().get().entities;
                children.erase(
                    std::remove(children.begin(), children.end(), entity),
                    children.end());
            }
        }
    }

    // Destroy all entities (reverse order: children first)
    for (auto it = toDestroy.rbegin(); it != toDestroy.rend(); ++it) {
        (void)world_.DestroyEntity(*it);
    }

    return duct::Result<void>::Ok();
}

auto SceneWorld::SetParent(duct::ecs::EntityHandle child,
                           duct::ecs::EntityHandle parent) -> duct::Result<void> {
    if (!world_.IsEntityValid(child)) {
        return duct::Result<void>::Err(
            duct::ErrorCode::EntityNotFound, "Child entity not found");
    }
    if (!parent.IsNull() && !world_.IsEntityValid(parent)) {
        return duct::Result<void>::Err(
            duct::ErrorCode::EntityNotFound, "Parent entity not found");
    }

    // Remove from old parent's Children list
    auto oldParentResult = world_.GetComponent<Parent>(child);
    if (oldParentResult.IsOk()) {
        auto oldParent = oldParentResult.Unwrap().get().entity;
        if (!oldParent.IsNull() && world_.IsEntityValid(oldParent)) {
            auto oldChildrenResult = world_.GetComponent<Children>(oldParent);
            if (oldChildrenResult.IsOk()) {
                auto& oldChildren = oldChildrenResult.Unwrap().get().entities;
                oldChildren.erase(
                    std::remove(oldChildren.begin(), oldChildren.end(), child),
                    oldChildren.end());
            }
        }
    }

    // Set new parent
    if (world_.HasComponent<Parent>(child)) {
        auto pResult = world_.GetComponent<Parent>(child);
        if (pResult.IsOk()) {
            pResult.Unwrap().get().entity = parent;
        }
    } else {
        (void)world_.AddComponent<Parent>(child, Parent{parent});
    }

    // Add to new parent's Children list
    if (!parent.IsNull()) {
        if (!world_.HasComponent<Children>(parent)) {
            (void)world_.AddComponent<Children>(parent);
        }
        auto childrenResult = world_.GetComponent<Children>(parent);
        if (childrenResult.IsOk()) {
            auto& children = childrenResult.Unwrap().get().entities;
            if (std::find(children.begin(), children.end(), child) == children.end()) {
                children.push_back(child);
            }
        }
    }

    // Mark child as dirty
    if (!world_.HasComponent<TransformDirty>(child)) {
        (void)world_.AddComponent<TransformDirty>(child);
    }

    return duct::Result<void>::Ok();
}

auto SceneWorld::GetParent(duct::ecs::EntityHandle entity) const
    -> std::optional<duct::ecs::EntityHandle> {
    if (!world_.IsEntityValid(entity)) return std::nullopt;
    auto result = world_.GetComponent<Parent>(entity);
    if (result.IsErr()) return std::nullopt;
    auto parent = result.Unwrap().get().entity;
    if (parent.IsNull()) return std::nullopt;
    return parent;
}

auto SceneWorld::GetChildren(duct::ecs::EntityHandle entity) const
    -> std::vector<duct::ecs::EntityHandle> {
    if (!world_.IsEntityValid(entity)) return {};
    auto result = world_.GetComponent<Children>(entity);
    if (result.IsErr()) return {};
    return result.Unwrap().get().entities;
}

void SceneWorld::SetName(duct::ecs::EntityHandle entity, std::string name) {
    if (!world_.IsEntityValid(entity)) return;
    if (world_.HasComponent<Name>(entity)) {
        auto nResult = world_.GetComponent<Name>(entity);
        if (nResult.IsOk()) {
            nResult.Unwrap().get().value = std::move(name);
            return;
        }
    }
    (void)world_.AddComponent<Name>(entity, Name{std::move(name)});
}

auto SceneWorld::GetName(duct::ecs::EntityHandle entity) const -> std::string {
    if (!world_.IsEntityValid(entity)) return {};
    auto result = world_.GetComponent<Name>(entity);
    if (result.IsErr()) return {};
    return result.Unwrap().get().value;
}

auto SceneWorld::FindByName(std::string_view name) const
    -> std::vector<duct::ecs::EntityHandle> {
    std::vector<duct::ecs::EntityHandle> results;
    world_.ForEach<const Name>(
        [&](duct::ecs::EntityHandle e, const Name& n) {
            if (n.value == name) {
                results.push_back(e);
            }
        });
    return results;
}

auto SceneWorld::SetTag(duct::ecs::EntityHandle entity,
                        std::string tag) -> duct::Result<void> {
    if (!world_.IsEntityValid(entity)) {
        return duct::Result<void>::Err(
            duct::ErrorCode::EntityNotFound, "Entity not found");
    }

    // Check uniqueness
    auto existing = tagIndex_.find(tag);
    if (existing != tagIndex_.end() && existing->second != entity) {
        // Check if the existing entity still holds this tag
        if (world_.IsEntityValid(existing->second) &&
            world_.HasComponent<Tag>(existing->second)) {
            return duct::Result<void>::Err(
                duct::ErrorCode::AlreadyExists, "Tag already in use");
        }
    }

    // Remove old tag from index
    if (world_.HasComponent<Tag>(entity)) {
        auto oldTagResult = world_.GetComponent<Tag>(entity);
        if (oldTagResult.IsOk()) {
            tagIndex_.erase(oldTagResult.Unwrap().get().value);
        }
    }

    // Set new tag
    if (world_.HasComponent<Tag>(entity)) {
        auto tResult = world_.GetComponent<Tag>(entity);
        if (tResult.IsOk()) {
            tResult.Unwrap().get().value = tag;
        }
    } else {
        (void)world_.AddComponent<Tag>(entity, Tag{tag});
    }

    tagIndex_[std::move(tag)] = entity;
    return duct::Result<void>::Ok();
}

void SceneWorld::RemoveTag(duct::ecs::EntityHandle entity) {
    if (world_.HasComponent<Tag>(entity)) {
        auto result = world_.GetComponent<Tag>(entity);
        if (result.IsOk()) {
            tagIndex_.erase(result.Unwrap().get().value);
        }
        (void)world_.RemoveComponent<Tag>(entity);
    }
}

auto SceneWorld::FindByTag(std::string_view tag) const
    -> std::optional<duct::ecs::EntityHandle> {
    auto it = tagIndex_.find(std::string(tag));
    if (it == tagIndex_.end()) return std::nullopt;
    if (!world_.IsEntityValid(it->second)) return std::nullopt;
    return it->second;
}

void SceneWorld::CollectDescendants(duct::ecs::EntityHandle entity,
                                    std::vector<duct::ecs::EntityHandle>& out) {
    auto childrenResult = world_.GetComponent<Children>(entity);
    if (childrenResult.IsErr()) return;

    const auto& children = childrenResult.Unwrap().get().entities;
    for (auto child : children) {
        if (child.IsNull() || !world_.IsEntityValid(child)) continue;
        out.push_back(child);
        CollectDescendants(child, out);
    }
}

} // namespace duct::scene
```

**Step 3: Update engine/scene/CMakeLists.txt**

Add to library sources:
```
    scene_world.h
    scene_world.cpp
```

Add to source_group similarly.

**Step 4: Create tests/unit/scene/test_scene_world.cpp**

```cpp
#include "engine/scene/scene_world.h"
#include "engine/scene/components/transform.h"
#include "engine/scene/components/hierarchy.h"
#include "engine/scene/components/name_tag.h"

#include <doctest/doctest.h>

namespace duct::scene {
namespace {

TEST_CASE("SceneWorld: CreateEntity adds Transform and TransformDirty") {
    duct::ecs::World world;
    SceneWorld sceneWorld(world);

    auto e = sceneWorld.CreateEntity();
    REQUIRE(!e.IsNull());
    CHECK(world.HasComponent<Transform>(e));
    CHECK(world.HasComponent<TransformDirty>(e));
}

TEST_CASE("SceneWorld: SetParent / GetParent / GetChildren") {
    duct::ecs::World world;
    SceneWorld sceneWorld(world);

    auto parent = sceneWorld.CreateEntity();
    auto child = sceneWorld.CreateEntity();

    auto result = sceneWorld.SetParent(child, parent);
    REQUIRE(result.IsOk());

    CHECK(sceneWorld.GetParent(child).has_value());
    CHECK(sceneWorld.GetParent(child).value() == parent);
    CHECK(sceneWorld.GetChildren(parent).size() == 1);
    CHECK(sceneWorld.GetChildren(parent)[0] == child);
}

TEST_CASE("SceneWorld: SetParent marks child dirty") {
    duct::ecs::World world;
    SceneWorld sceneWorld(world);

    auto parent = sceneWorld.CreateEntity();
    auto child = sceneWorld.CreateEntity();

    // Clear child's initial dirty flag
    world.RemoveComponent<TransformDirty>(child);

    auto result = sceneWorld.SetParent(child, parent);
    REQUIRE(result.IsOk());
    CHECK(world.HasComponent<TransformDirty>(child));
}

TEST_CASE("SceneWorld: DestroyEntity cascade deletes children") {
    duct::ecs::World world;
    SceneWorld sceneWorld(world);

    auto parent = sceneWorld.CreateEntity();
    auto child = sceneWorld.CreateEntity();
    sceneWorld.SetParent(child, parent);

    auto result = sceneWorld.DestroyEntity(parent);
    REQUIRE(result.IsOk());

    CHECK(!world.IsEntityValid(parent));
    CHECK(!world.IsEntityValid(child));
}

TEST_CASE("SceneWorld: SetName / GetName / FindByName") {
    duct::ecs::World world;
    SceneWorld sceneWorld(world);

    auto e = sceneWorld.CreateEntity();
    sceneWorld.SetName(e, "Player");
    CHECK(sceneWorld.GetName(e) == "Player");
    CHECK(sceneWorld.FindByName("Player").size() == 1);
    CHECK(sceneWorld.FindByName("NotFound").empty());
}

TEST_CASE("SceneWorld: SetTag / FindByTag uniqueness") {
    duct::ecs::World world;
    SceneWorld sceneWorld(world);

    auto e1 = sceneWorld.CreateEntity();
    auto e2 = sceneWorld.CreateEntity();

    auto r1 = sceneWorld.SetTag(e1, "MainCamera");
    REQUIRE(r1.IsOk());

    auto found = sceneWorld.FindByTag("MainCamera");
    REQUIRE(found.has_value());
    CHECK(found.value() == e1);

    // Duplicate tag should fail
    auto r2 = sceneWorld.SetTag(e2, "MainCamera");
    CHECK(r2.IsErr());

    // FindByTag for non-existent tag
    CHECK(!sceneWorld.FindByTag("Nonexistent").has_value());
}

TEST_CASE("SceneWorld: RemoveTag") {
    duct::ecs::World world;
    SceneWorld sceneWorld(world);

    auto e = sceneWorld.CreateEntity();
    sceneWorld.SetTag(e, "TempTag");

    sceneWorld.RemoveTag(e);
    CHECK(!sceneWorld.FindByTag("TempTag").has_value());
    CHECK(!world.HasComponent<Tag>(e));
}

TEST_CASE("SceneWorld: Unparenting (SetParent with null)") {
    duct::ecs::World world;
    SceneWorld sceneWorld(world);

    auto parent = sceneWorld.CreateEntity();
    auto child = sceneWorld.CreateEntity();
    sceneWorld.SetParent(child, parent);

    auto result = sceneWorld.SetParent(child, duct::ecs::EntityHandle::Null());
    REQUIRE(result.IsOk());

    CHECK(!sceneWorld.GetParent(child).has_value());
    CHECK(sceneWorld.GetChildren(parent).empty());
}

} // namespace
} // namespace duct::scene
```

**Step 5: Update tests/unit/scene/CMakeLists.txt**

Add:
```cmake
add_executable(duct_test_scene_world
    test_scene_world.cpp
)

target_link_libraries(duct_test_scene_world PRIVATE
    duct_scene
)

duct_set_target_warnings(duct_test_scene_world)

add_test(NAME duct_test_scene_world COMMAND duct_test_scene_world)
set_tests_properties(duct_test_scene_world PROPERTIES LABELS unit)
```

**Step 6: Build and test**

```powershell
.\tools\with_msvc_env.ps1 cmake --build --preset debug-vcpkg --target duct_scene
.\tools\with_msvc_env.ps1 cmake --build --preset debug-vcpkg --target duct_test_scene_world
.\tools\with_msvc_env.ps1 ctest --preset debug --output-on-failure -R duct_test_scene_world
```

**Step 7: Commit**

```bash
git add engine/scene/scene_world.h engine/scene/scene_world.cpp engine/scene/CMakeLists.txt tests/unit/scene/
git commit -m "feat(scene): implement SceneWorld facade with hierarchy and name/tag operations"
```

---

## Task 8: Scene Save/Load (Binary Serialization)

**Files:**
- Create: `engine/scene/scene_serializer.h`
- Create: `engine/scene/scene_serializer.cpp`
- Modify: `engine/scene/CMakeLists.txt`
- Create: `tests/unit/scene/test_scene_serializer.cpp`
- Modify: `tests/unit/scene/CMakeLists.txt`

### Design: Two-layer scene file format

BinaryWriter/Reader handles complex reflection-based serialization of Transforms.
A custom lightweight metadata section appended after the BinaryWriter output
handles parent references, names, and tags (simple types that don't need reflection).

```
File layout:
┌─────────────────────────────────────┐
│ SceneHeader (12 bytes)              │
│   magic:      u32 = 0x45434E53      │  "SCNE" little-endian
│   version:    u32 = 1               │
│   entityCount: u32                  │
├─────────────────────────────────────┤
│ BinaryWriter section (variable)     │  ← Complete BinaryWriter output
│   Header(32) + TypeTable +          │    containing all Transform objects
│   DataSection + Footer(8)           │    (entityCount objects)
├─────────────────────────────────────┤
│ Entity metadata (variable)          │
│   For each entity:                  │
│     u8  flags (bit0=hasParent,      │
│               bit1=hasName,         │
│               bit2=hasTag)          │
│     [if hasParent] u32 parentIndex  │  0-based index into entity array
│     [if hasName]   u32 len + char[] │
│     [if hasTag]    u32 len + char[] │
└─────────────────────────────────────┘
```

**Save flow:**
1. Collect entity metadata into EntitySaveRecord vector, build entity→index map
2. Use BinaryWriter to serialize all Transforms → get binary section bytes
3. Prepend SceneHeader (magic + version + entityCount)
4. Append metadata section (flags + parent index + name/tag strings)

**Load flow:**
1. Read SceneHeader → validate magic/version → get entityCount
2. Create entityCount entities via SceneWorld
3. Create BinaryReader over the BinaryWriter section → read Transforms
4. Parse metadata section → call SetParent/SetName/SetTag

### Step 1: Create engine/scene/scene_serializer.h

```cpp
#pragma once

#include "engine/core/reflection/type_registry.h"
#include "engine/core/error/result.h"

#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <vector>

namespace duct::ecs { class World; }
namespace duct::scene { class SceneWorld; }

namespace duct::scene {

// Scene file format constants
inline constexpr std::uint32_t kSceneMagic = 0x45434E53;  // "SCNE" little-endian
inline constexpr std::uint32_t kSceneVersion = 1;

// Saves all entities (Transform, Parent, Name, Tag) to a binary format.
// LocalToWorld, Children, and TransformDirty are NOT serialized — they
// are rebuilt on load (Children via SetParent, LocalToWorld via
// ComputeWorldTransforms, TransformDirty is re-added by CreateEntity).
class SceneSerializer {
public:
    explicit SceneSerializer(duct::core::TypeRegistry& registry);

    [[nodiscard]] auto Save(const SceneWorld& sceneWorld)
        -> duct::Result<std::vector<std::byte>>;

    [[nodiscard]] auto Load(SceneWorld& sceneWorld, std::span<const std::byte> data)
        -> duct::Result<void>;

private:
    duct::core::TypeRegistry& registry_;
};

} // namespace duct::scene
```

### Step 2: Create engine/scene/scene_serializer.cpp

```cpp
#include "scene_serializer.h"

#include "engine/scene/scene_world.h"
#include "engine/scene/components/transform.h"
#include "engine/scene/components/hierarchy.h"
#include "engine/scene/components/name_tag.h"
#include "engine/serialization/binary_writer.h"
#include "engine/serialization/binary_reader.h"
#include "engine/serialization/reflection_registry.h"

#include <algorithm>
#include <unordered_map>
#include <vector>

namespace duct::scene {

namespace {

// ── Save helpers ──

struct EntitySaveRecord {
    duct::ecs::EntityHandle parentHandle{};
    bool hasParent = false;
    std::string name{};
    bool hasName = false;
    std::string tag{};
    bool hasTag = false;
};

void AppendU32(std::vector<std::byte>& buf, std::uint32_t v) {
    buf.push_back(static_cast<std::byte>(v & 0xFF));
    buf.push_back(static_cast<std::byte>((v >> 8) & 0xFF));
    buf.push_back(static_cast<std::byte>((v >> 16) & 0xFF));
    buf.push_back(static_cast<std::byte>((v >> 24) & 0xFF));
}

void AppendBytes(std::vector<std::byte>& buf, const void* data, std::size_t size) {
    auto* bytes = static_cast<const std::byte*>(data);
    buf.insert(buf.end(), bytes, bytes + size);
}

// ── Load helpers ──

auto ReadU32(std::span<const std::byte> data, std::size_t& offset)
    -> duct::Result<std::uint32_t> {
    if (offset + 4 > data.size()) {
        return duct::Result<std::uint32_t>::Err(
            duct::ErrorCode::InvalidData, "Scene metadata: unexpected end of data");
    }
    std::uint32_t v = static_cast<std::uint32_t>(data[offset]) |
                      (static_cast<std::uint32_t>(data[offset + 1]) << 8) |
                      (static_cast<std::uint32_t>(data[offset + 2]) << 16) |
                      (static_cast<std::uint32_t>(data[offset + 3]) << 24);
    offset += 4;
    return duct::Result<std::uint32_t>::Ok(v);
}

auto ReadString(std::span<const std::byte> data, std::size_t& offset)
    -> duct::Result<std::string> {
    auto lenResult = ReadU32(data, offset);
    if (lenResult.IsErr()) {
        return duct::Result<std::string>::Err(
            lenResult.GetError(), std::string(lenResult.GetMessage()));
    }
    auto len = lenResult.Unwrap();
    if (offset + len > data.size()) {
        return duct::Result<std::string>::Err(
            duct::ErrorCode::InvalidData, "Scene metadata: string exceeds buffer");
    }
    std::string s(reinterpret_cast<const char*>(data.data() + offset), len);
    offset += len;
    return duct::Result<std::string>::Ok(std::move(s));
}

} // namespace

// ═══════════════════════════════════════════════════════════════════════
// SceneSerializer
// ═══════════════════════════════════════════════════════════════════════

SceneSerializer::SceneSerializer(duct::core::TypeRegistry& registry)
    : registry_(registry) {}

auto SceneSerializer::Save(const SceneWorld& sceneWorld)
    -> duct::Result<std::vector<std::byte>> {

    // Ensure Transform is registered for reflection (idempotent)
    duct::serial::ReflectionRegistry reflReg(registry_);
    auto regResult = Transform::RegisterReflection(reflReg);
    if (regResult.IsErr()) {
        return duct::Result<std::vector<std::byte>>::Err(
            regResult.GetError(), "Failed to register Transform for serialization");
    }

    const auto& world = sceneWorld.GetWorld();

    // Single-pass collection: gather metadata, handles, and entity→index map
    // all in one ForEach to guarantee stable ordering.
    std::vector<EntitySaveRecord> records;
    std::vector<duct::ecs::EntityHandle> entityOrder;
    std::unordered_map<duct::ecs::EntityHandle, std::uint32_t,
                       duct::ecs::EntityHandle::Hash> entityToIndex;

    world.ForEach<const Transform>(
        [&](duct::ecs::EntityHandle entity, const Transform&) {
            std::uint32_t idx = static_cast<std::uint32_t>(records.size());
            entityToIndex[entity] = idx;
            entityOrder.push_back(entity);

            EntitySaveRecord rec;

            auto parentResult = world.GetComponent<Parent>(entity);
            if (parentResult.IsOk()) {
                auto ph = parentResult.Unwrap().get().entity;
                if (!ph.IsNull()) {
                    rec.parentHandle = ph;
                    rec.hasParent = true;
                }
            }

            auto nameResult = world.GetComponent<Name>(entity);
            if (nameResult.IsOk()) {
                rec.name = nameResult.Unwrap().get().value;
                rec.hasName = true;
            }

            auto tagResult = world.GetComponent<Tag>(entity);
            if (tagResult.IsOk()) {
                rec.tag = tagResult.Unwrap().get().value;
                rec.hasTag = true;
            }

            records.push_back(std::move(rec));
        });

    // Phase 1: Serialize all Transforms via BinaryWriter
    duct::serial::BinaryWriter writer(registry_);
    writer.BeginDocument();

    for (std::uint32_t i = 0; i < records.size(); ++i) {
        auto transformResult = world.GetComponent<Transform>(entityOrder[i]);
        if (transformResult.IsErr()) continue;
        auto writeResult = writer.WriteObject(
            &transformResult.Unwrap().get(), Transform::StaticTypeHash());
        if (writeResult.IsErr()) {
            return duct::Result<std::vector<std::byte>>::Err(
                writeResult.GetError(), "Failed to write Transform");
        }
    }

    auto binarySection = writer.EndDocument();
    if (binarySection.empty() && records.size() > 0) {
        return duct::Result<std::vector<std::byte>>::Err(
            duct::ErrorCode::InvalidData, "BinaryWriter failed during Transform serialization");
    }

    // Phase 2: Build the full scene file

    std::vector<std::byte> buffer;
    std::uint32_t entityCount = static_cast<std::uint32_t>(records.size());

    // SceneHeader
    AppendU32(buffer, kSceneMagic);       // magic
    AppendU32(buffer, kSceneVersion);     // version
    AppendU32(buffer, entityCount);       // entityCount
    AppendU32(buffer, static_cast<std::uint32_t>(binarySection.size()));

    // BinaryWriter section
    buffer.insert(buffer.end(), binarySection.begin(), binarySection.end());

    // Entity metadata section
    // Re-resolve parent indices (entityToIndex maps handle → index)
    for (std::uint32_t i = 0; i < entityCount; ++i) {
        std::uint8_t flags = 0;
        if (records[i].hasParent) flags |= 0x01;
        if (records[i].hasName)  flags |= 0x02;
        if (records[i].hasTag)   flags |= 0x04;

        buffer.push_back(static_cast<std::byte>(flags));

        if (records[i].hasParent) {
            auto it = entityToIndex.find(records[i].parentHandle);
            std::uint32_t parentIdx = (it != entityToIndex.end()) ? it->second : 0xFFFFFFFFu;
            AppendU32(buffer, parentIdx);
        }

        if (records[i].hasName) {
            AppendU32(buffer, static_cast<std::uint32_t>(records[i].name.size()));
            AppendBytes(buffer, records[i].name.data(), records[i].name.size());
        }

        if (records[i].hasTag) {
            AppendU32(buffer, static_cast<std::uint32_t>(records[i].tag.size()));
            AppendBytes(buffer, records[i].tag.data(), records[i].tag.size());
        }
    }

    return duct::Result<std::vector<std::byte>>::Ok(std::move(buffer));
}

auto SceneSerializer::Load(SceneWorld& sceneWorld,
                           std::span<const std::byte> data) -> duct::Result<void> {
    if (data.size() < 16) {
        return duct::Result<void>::Err(
            duct::ErrorCode::InvalidData,
            "Scene data too small (min 16 bytes for header)");
    }

    std::size_t offset = 0;

    // Read SceneHeader
    auto magicResult = ReadU32(data, offset);
    if (magicResult.IsErr()) return duct::Result<void>::Err(
        magicResult.GetError(), std::string(magicResult.GetMessage()));
    if (magicResult.Unwrap() != kSceneMagic) {
        return duct::Result<void>::Err(
            duct::ErrorCode::InvalidData, "Not a valid scene file (bad magic)");
    }

    auto versionResult = ReadU32(data, offset);
    if (versionResult.IsErr()) return duct::Result<void>::Err(
        versionResult.GetError(), std::string(versionResult.GetMessage()));
    if (versionResult.Unwrap() > kSceneVersion) {
        return duct::Result<void>::Err(
            duct::ErrorCode::SchemaVersionMismatch,
            "Scene file version is newer than supported");
    }

    auto entityCountResult = ReadU32(data, offset);
    if (entityCountResult.IsErr()) return duct::Result<void>::Err(
        entityCountResult.GetError(), std::string(entityCountResult.GetMessage()));
    std::uint32_t entityCount = entityCountResult.Unwrap();

    auto binarySizeResult = ReadU32(data, offset);
    if (binarySizeResult.IsErr()) return duct::Result<void>::Err(
        binarySizeResult.GetError(), std::string(binarySizeResult.GetMessage()));
    std::uint32_t binarySectionSize = binarySizeResult.Unwrap();

    // Validate binary section is within buffer
    std::size_t binaryStart = offset;
    if (binaryStart + binarySectionSize > data.size()) {
        return duct::Result<void>::Err(
            duct::ErrorCode::InvalidData,
            "Scene data: binary section extends past end of buffer");
    }

    // Ensure Transform is registered for reflection
    duct::serial::ReflectionRegistry reflReg(registry_);
    auto regResult = Transform::RegisterReflection(reflReg);
    if (regResult.IsErr()) {
        return duct::Result<void>::Err(
            regResult.GetError(), "Failed to register Transform for deserialization");
    }

    // Phase 1: Create entities and read Transforms
    std::vector<duct::ecs::EntityHandle> loadedEntities;
    loadedEntities.reserve(entityCount);

    if (entityCount > 0) {
        auto binarySpan = data.subspan(binaryStart, binarySectionSize);
        duct::serial::BinaryReader reader(registry_);
        auto beginResult = reader.BeginDocument(binarySpan);
        if (beginResult.IsErr()) {
            return duct::Result<void>::Err(
                beginResult.GetError(), "Failed to read scene binary section");
        }

        for (std::uint32_t i = 0; i < entityCount; ++i) {
            auto entity = sceneWorld.CreateEntity();

            Transform t;
            auto readResult = reader.ReadObject(&t, Transform::StaticTypeHash());
            if (readResult.IsErr()) {
                return duct::Result<void>::Err(
                    readResult.GetError(), "Failed to read Transform from scene");
            }

            auto transformResult = sceneWorld.GetWorld().GetComponent<Transform>(entity);
            if (transformResult.IsOk()) {
                transformResult.Unwrap().get() = t;
            }

            loadedEntities.push_back(entity);
        }

        auto checksumResult = reader.ValidateChecksum();
        if (checksumResult.IsErr()) {
            return duct::Result<void>::Err(
                checksumResult.GetError(), "Scene binary section checksum mismatch");
        }
    }

    // Phase 2: Parse entity metadata
    std::size_t metaOffset = binaryStart + binarySectionSize;

    for (std::uint32_t i = 0; i < entityCount; ++i) {
        if (metaOffset >= data.size()) {
            return duct::Result<void>::Err(
                duct::ErrorCode::InvalidData, "Scene metadata: unexpected end");
        }

        std::uint8_t flags = static_cast<std::uint8_t>(data[metaOffset++]);

        // Parent reference
        if (flags & 0x01) {
            auto parentIdxResult = ReadU32(data, metaOffset);
            if (parentIdxResult.IsErr()) {
                return duct::Result<void>::Err(
                    parentIdxResult.GetError(),
                    std::string(parentIdxResult.GetMessage()));
            }
            std::uint32_t parentIdx = parentIdxResult.Unwrap();
            if (parentIdx < entityCount) {
                (void)sceneWorld.SetParent(loadedEntities[i], loadedEntities[parentIdx]);
            }
        }

        // Name
        if (flags & 0x02) {
            auto nameResult = ReadString(data, metaOffset);
            if (nameResult.IsErr()) {
                return duct::Result<void>::Err(
                    nameResult.GetError(), std::string(nameResult.GetMessage()));
            }
            sceneWorld.SetName(loadedEntities[i], nameResult.Unwrap());
        }

        // Tag
        if (flags & 0x04) {
            auto tagResult = ReadString(data, metaOffset);
            if (tagResult.IsErr()) {
                return duct::Result<void>::Err(
                    tagResult.GetError(), std::string(tagResult.GetMessage()));
            }
            (void)sceneWorld.SetTag(loadedEntities[i], tagResult.Unwrap());
        }
    }

    return duct::Result<void>::Ok();
}

} // namespace duct::scene
```

### Step 3: Update engine/scene/CMakeLists.txt

Add to library sources:
```
    scene_serializer.h
    scene_serializer.cpp
```

### Step 4: Create tests/unit/scene/test_scene_serializer.cpp

```cpp
#include "engine/scene/scene_serializer.h"
#include "engine/scene/scene_world.h"
#include "engine/scene/components/transform.h"
#include "engine/scene/components/hierarchy.h"
#include "engine/scene/components/name_tag.h"
#include "engine/serialization/reflection_registry.h"

#include <doctest/doctest.h>

namespace duct::scene {
namespace {

TEST_CASE("SceneSerializer: save and load empty scene") {
    duct::core::TypeRegistry registry;
    duct::ecs::World world;
    SceneWorld sceneWorld(world);

    SceneSerializer serializer(registry);

    auto saveResult = serializer.Save(sceneWorld);
    REQUIRE(saveResult.IsOk());
    auto data = saveResult.Unwrap();

    duct::ecs::World loadWorld;
    SceneWorld loadSceneWorld(loadWorld);

    auto loadResult = serializer.Load(loadSceneWorld, data);
    REQUIRE(loadResult.IsOk());
    CHECK(loadWorld.GetEntityCount() == 0);
}

TEST_CASE("SceneSerializer: save and load entity with Transform") {
    duct::core::TypeRegistry registry;
    duct::serial::ReflectionRegistry reflReg(registry);
    REQUIRE(Transform::RegisterReflection(reflReg).IsOk());

    duct::ecs::World world;
    SceneWorld sceneWorld(world);

    auto created = sceneWorld.CreateEntity();
    auto tResult = world.GetComponent<Transform>(created);
    REQUIRE(tResult.IsOk());
    tResult.Unwrap().get().position = duct::math::float3{1.0F, 2.0F, 3.0F};
    tResult.Unwrap().get().scale = duct::math::float3{2.0F, 2.0F, 2.0F};

    SceneSerializer serializer(registry);
    auto saveResult = serializer.Save(sceneWorld);
    REQUIRE(saveResult.IsOk());
    auto data = saveResult.Unwrap();

    duct::ecs::World loadWorld;
    SceneWorld loadSceneWorld(loadWorld);
    auto loadResult = serializer.Load(loadSceneWorld, data);
    REQUIRE(loadResult.IsOk());
    CHECK(loadWorld.GetEntityCount() == 1);

    // Verify the loaded transform — first entity in the loaded world
    auto loadedEntities = loadSceneWorld.GetWorld().GetEntityCount();
    CHECK(loadedEntities == 1);
}

TEST_CASE("SceneSerializer: save and load parent-child hierarchy") {
    duct::core::TypeRegistry registry;
    duct::serial::ReflectionRegistry reflReg(registry);
    REQUIRE(Transform::RegisterReflection(reflReg).IsOk());

    duct::ecs::World world;
    SceneWorld sceneWorld(world);

    auto parent = sceneWorld.CreateEntity();
    auto child = sceneWorld.CreateEntity();
    REQUIRE(sceneWorld.SetParent(child, parent).IsOk());
    sceneWorld.SetName(parent, "ParentEntity");
    sceneWorld.SetName(child, "ChildEntity");

    SceneSerializer serializer(registry);
    auto saveResult = serializer.Save(sceneWorld);
    REQUIRE(saveResult.IsOk());
    auto data = saveResult.Unwrap();

    duct::ecs::World loadWorld;
    SceneWorld loadSceneWorld(loadWorld);
    auto loadResult = serializer.Load(loadSceneWorld, data);
    REQUIRE(loadResult.IsOk());
    CHECK(loadWorld.GetEntityCount() == 2);

    // Verify hierarchy was restored
    auto loadedByName = loadSceneWorld.FindByName("ChildEntity");
    REQUIRE(!loadedByName.empty());
    auto loadedChild = loadedByName[0];
    auto loadedParent = loadSceneWorld.GetParent(loadedChild);
    REQUIRE(loadedParent.has_value());
    CHECK(loadSceneWorld.GetName(loadedParent.value()) == "ParentEntity");
}

TEST_CASE("SceneSerializer: save and load entity with tag") {
    duct::core::TypeRegistry registry;
    duct::serial::ReflectionRegistry reflReg(registry);
    REQUIRE(Transform::RegisterReflection(reflReg).IsOk());

    duct::ecs::World world;
    SceneWorld sceneWorld(world);

    auto e = sceneWorld.CreateEntity();
    REQUIRE(sceneWorld.SetTag(e, "Player").IsOk());

    SceneSerializer serializer(registry);
    auto saveResult = serializer.Save(sceneWorld);
    REQUIRE(saveResult.IsOk());
    auto data = saveResult.Unwrap();

    duct::ecs::World loadWorld;
    SceneWorld loadSceneWorld(loadWorld);
    auto loadResult = serializer.Load(loadSceneWorld, data);
    REQUIRE(loadResult.IsOk());

    auto found = loadSceneWorld.FindByTag("Player");
    REQUIRE(found.has_value());
}

TEST_CASE("SceneSerializer: load with bad magic returns error") {
    duct::core::TypeRegistry registry;
    duct::ecs::World world;
    SceneWorld sceneWorld(world);

    SceneSerializer serializer(registry);

    // Create invalid data: wrong magic
    std::vector<std::byte> badData(16, std::byte{0});
    // magic is at offset 0, leave it as 0x00000000 (not "SCNE")

    auto loadResult = serializer.Load(sceneWorld, badData);
    CHECK(loadResult.IsErr());
}

} // namespace
} // namespace duct::scene
```

### Step 5: Build and test

```powershell
.\tools\with_msvc_env.ps1 cmake --build --preset debug-vcpkg --target duct_scene
.\tools\with_msvc_env.ps1 cmake --build --preset debug-vcpkg --target duct_test_scene_serializer
.\tools\with_msvc_env.ps1 ctest --preset debug --output-on-failure -R duct_test_scene_serializer
```

### Step 6: Commit

```bash
git add engine/scene/scene_serializer.h engine/scene/scene_serializer.cpp engine/scene/CMakeLists.txt tests/unit/scene/
git commit -m "feat(scene): implement scene binary save/load with two-layer format"
```

---

## Task 9: Include Boundary and Final Verification

**Files:**
- Modify: `tools/check_include_boundaries.py`

**Step 1: Add Scene boundary rules**

Add to the boundary rules in `tools/check_include_boundaries.py`:

```python
# Scene does not depend on Rendering/Platform/Application
("engine/scene/**", ["engine/rendering/", "engine/platform/", "engine/application/",
                      "<vulkan/", "<SDL3/", "<SDL_"]),
```

**Step 2: Run full verification**

```powershell
.\tools\with_msvc_env.ps1 cmake --preset debug-vcpkg
.\tools\with_msvc_env.ps1 cmake --build --preset debug-vcpkg
.\tools\with_msvc_env.ps1 ctest --preset debug --output-on-failure
python tools\check_include_boundaries.py --root .
```

**Step 3: Commit**

```bash
git add tools/check_include_boundaries.py
git commit -m "feat(scene): add include boundary rules for duct_scene"
```

---

## Milestone: Scene v0 Complete

**Verification checklist:**
- [ ] `duct_scene` target builds
- [ ] `duct_test_scene_transform` passes (Transform serialization round-trip, including Quat fields)
- [ ] `duct_test_scene_hierarchy_components` passes
- [ ] `duct_test_scene_name_tag` passes
- [ ] `duct_test_scene_compute_world_transforms` passes (hierarchy + dirty propagation + 3-level depth)
- [ ] `duct_test_scene_world` passes (facade operations: parent/name/tag/cascade delete/cycle unparent)
- [ ] `duct_test_scene_serializer` passes (save/load round-trip including hierarchy, name, tag, bad magic error)
- [ ] All existing tests still pass (no regression)
- [ ] Include boundary check passes
- [ ] `duct_scene` depends on `duct_ecs` + `duct_serialization`, not on Rendering/Platform

---

## Change Tracking

| Date | Change | Description |
|------|--------|-------------|
| 2026-04-30 | Initial plan | Scene v0 scope defined: Transform hierarchy, Name/Tag, SceneWorld facade, binary save/load |
| 2026-05-01 | Review fixes | Added Quat serialization support to BinaryWriter/Reader; rewrote Task 8 with clean two-layer scene format; added 3-level hierarchy test; added depth assert; added missing `<algorithm>` includes; fixed EntityHandle ordering in Save |
