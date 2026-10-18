#include "compute_world_transforms.h"

#include "engine/core/error/assert.h"
#include "engine/core/log/log.h"
#include "engine/ecs/world.h"
#include "engine/scene/components/hierarchy.h"
#include "engine/scene/components/transform.h"

#include <algorithm>
#include <vector>

namespace duct::scene {

namespace {

constexpr duct::log::Category kSceneLog{"Scene"};

auto HasHandle(const std::vector<duct::ecs::EntityHandle>& handles, duct::ecs::EntityHandle entity)
    -> bool {
    return std::find(handles.begin(), handles.end(), entity) != handles.end();
}

auto IsTransformDirty(const duct::ecs::World& world, duct::ecs::EntityHandle entity) -> bool {
    const auto* dirty = world.TryGetComponent<TransformDirty>(entity);
    return dirty != nullptr && dirty->value;
}

void MarkTransformClean(duct::ecs::World& world, duct::ecs::EntityHandle entity) {
    if (auto* dirty = world.TryGetComponent<TransformDirty>(entity); dirty != nullptr) {
        dirty->value = false;
    }
}

void CollectQueuedDirtyEntities(duct::ecs::World& world, TransformDirtyQueue& queue,
                                std::vector<duct::ecs::EntityHandle>& dirtyEntities) {
    dirtyEntities.reserve(queue.entities.size());
    for (auto entity : queue.entities) {
        if (world.IsEntityValid(entity) && IsTransformDirty(world, entity)) {
            dirtyEntities.push_back(entity);
        }
    }

    queue.entities.clear();
    queue.queued.clear();
}

void SetIdentityAndClearDirtySubtree(duct::ecs::World& world, duct::ecs::EntityHandle entity,
                                     std::vector<duct::ecs::EntityHandle>& path) {
    if (!world.IsEntityValid(entity) || HasHandle(path, entity)) {
        return;
    }

    path.push_back(entity);

    if (auto* ltw = world.TryGetComponent<LocalToWorld>(entity); ltw != nullptr) {
        ltw->matrix = duct::math::float4x4::Identity();
        ltw->rotation = duct::math::Quat::Identity();
    }

    MarkTransformClean(world, entity);

    if (auto* children = world.TryGetComponent<Children>(entity); children != nullptr) {
        auto childrenCopy = children->entities;
        for (auto child : childrenCopy) {
            SetIdentityAndClearDirtySubtree(world, child, path);
        }
    }

    path.pop_back();
}

void UpdateRecursive(duct::ecs::World& world, duct::ecs::EntityHandle entity,
                     const duct::math::float4x4& parentWorld,
                     const duct::math::Quat& parentRotation, int depth,
                     std::vector<duct::ecs::EntityHandle>& path) {
    if (HasHandle(path, entity)) {
        DUCT_LOG_ERROR(kSceneLog, "Cycle detected in hierarchy");
        return;
    }

    if (depth > ComputeWorldTransforms::kMaxHierarchyDepth) {
        DUCT_LOG_ERROR(kSceneLog, "Max hierarchy depth %d exceeded at entity",
                       ComputeWorldTransforms::kMaxHierarchyDepth);
        SetIdentityAndClearDirtySubtree(world, entity, path);
        return;
    }

    auto* transform = world.TryGetComponent<Transform>(entity);
    if (transform == nullptr) {
        MarkTransformClean(world, entity);
        return;
    }

    path.push_back(entity);

    auto local =
        duct::math::float4x4::TRS(transform->position, transform->rotation, transform->scale);
    auto worldMatrix = parentWorld * local;
    const auto worldRotation = parentRotation * transform->rotation;

    auto* ltw = world.TryGetComponent<LocalToWorld>(entity);
    if (ltw != nullptr) {
        ltw->matrix = worldMatrix;
        ltw->rotation = worldRotation;
    }

    MarkTransformClean(world, entity);

    auto* children = world.TryGetComponent<Children>(entity);
    if (children != nullptr) {
        // Copy children list before recursing to avoid invalidation
        auto childrenCopy = children->entities;
        for (auto child : childrenCopy) {
            if (world.IsEntityValid(child)) {
                UpdateRecursive(world, child, worldMatrix, worldRotation, depth + 1, path);
            }
        }
    }

    path.pop_back();
}

} // namespace

ComputeWorldTransforms::ComputeWorldTransforms(duct::ecs::World& world)
    : duct::ecs::System(world) {}

auto ComputeWorldTransforms::DeclareAccess() const -> duct::ecs::SystemAccess {
    // Reads the local transform and hierarchy; consumes the dirty queue, writes
    // the resolved world matrix, and clears TransformDirty::value.
    return duct::ecs::SystemAccess{}
        .Reads<Transform>()
        .Reads<Parent>()
        .Reads<Children>()
        .Writes<LocalToWorld>()
        .Writes<TransformDirty>()
        .WritesResource<TransformDirtyQueue>();
}

void ComputeWorldTransforms::OnUpdate() {
    // 1. Collect all dirty entities from the scene dirty queue.
    auto queueResult = world_.GetSingleton<TransformDirtyQueue>();
    if (queueResult.IsErr()) {
        DUCT_LOG_ERROR(kSceneLog, "ComputeWorldTransforms requires TransformDirtyQueue singleton");
        DUCT_ASSERT(false, "ComputeWorldTransforms requires TransformDirtyQueue singleton");
        return;
    }

    std::vector<duct::ecs::EntityHandle> dirtyEntities;
    CollectQueuedDirtyEntities(world_, queueResult.Unwrap().get(), dirtyEntities);

    if (dirtyEntities.empty()) {
        return;
    }

    // 2. Find update roots by climbing to topmost dirty ancestor
    std::vector<duct::ecs::EntityHandle> roots;
    for (auto entity : dirtyEntities) {
        std::vector<duct::ecs::EntityHandle> climbPath;
        auto current = entity;
        bool cycle = false;

        while (true) {
            if (HasHandle(climbPath, current)) {
                DUCT_LOG_ERROR(kSceneLog, "Cycle detected while climbing parent chain");
                cycle = true;
                break;
            }
            climbPath.push_back(current);

            auto* parent = world_.TryGetComponent<Parent>(current);
            if (parent == nullptr || parent->entity.IsNull()) {
                break;
            }

            auto parentEntity = parent->entity;
            if (!world_.IsEntityValid(parentEntity)) {
                break;
            }

            if (!IsTransformDirty(world_, parentEntity)) {
                break;
            }

            current = parentEntity;
        }

        if (cycle) {
            std::vector<duct::ecs::EntityHandle> clearPath;
            SetIdentityAndClearDirtySubtree(world_, entity, clearPath);
            continue;
        }

        // current is now the topmost dirty ancestor
        if (!HasHandle(roots, current)) {
            roots.push_back(current);
        }
    }

    // 3. For each root, recursively compute world transforms
    std::vector<duct::ecs::EntityHandle> path;
    auto identity = duct::math::float4x4::Identity();

    for (auto root : roots) {
        // Determine parent world matrix for this root
        auto* parentComp = world_.TryGetComponent<Parent>(root);
        duct::math::float4x4 parentWorld = identity;
        auto parentRotation = duct::math::Quat::Identity();

        if (parentComp != nullptr && !parentComp->entity.IsNull()) {
            auto* parentLtw = world_.TryGetComponent<LocalToWorld>(parentComp->entity);
            if (parentLtw != nullptr) {
                parentWorld = parentLtw->matrix;
                parentRotation = parentLtw->rotation;
            }
        }

        path.clear();
        UpdateRecursive(world_, root, parentWorld, parentRotation, 0, path);
    }
}

} // namespace duct::scene
