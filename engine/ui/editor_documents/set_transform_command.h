#pragma once

// Transform edit command addressed by persistent SceneEntityId.
// Runtime EntityHandle values are intentionally not stored in the command.

#include "engine/core/identity/scene_entity_id.h"
#include "engine/scene/components/transform.h"
#include "engine/ui/editor_framework/editor_command.h"

#include <memory>
#include <span>
#include <vector>

namespace duct::scene {
class World;
}

namespace duct::editor_documents {

// Pivot Median is the mean of root world origins. Targets must be nonempty.
template <typename Target, typename WorldMatrix>
[[nodiscard]] auto MedianWorldOrigins(std::span<const Target> targets, WorldMatrix worldMatrix)
    -> math::float3 {
    math::float3 position{};
    for (const auto& target : targets) {
        position += worldMatrix(target).GetTranslation();
    }
    return position / static_cast<float>(targets.size());
}

enum class ResetTransformComponent { Position, Rotation, Scale };

struct TransformChange {
    core::SceneEntityId id;
    scene::Transform before;
    scene::Transform after;
};

#ifdef _MSC_VER
#pragma warning(push)
#pragma warning(disable : 4324)
#endif
struct TransformTarget {
    core::SceneEntityId id;
    scene::Transform beforeLocal;
    math::float4x4 beforeWorld;
    math::float4x4 parentWorld;
};
#ifdef _MSC_VER
#pragma warning(pop)
#endif

// Captures selected roots and their world/parent matrices before a gesture mutates anything.
[[nodiscard]] auto CaptureTransformTargets(scene::World& world,
                                           std::span<const core::SceneEntityId> selected)
    -> Result<std::vector<TransformTarget>>;
[[nodiscard]] auto TransformChangesFromWorldDelta(std::span<const TransformTarget> targets,
                                                  const math::float4x4& delta, math::float3 pivot,
                                                  bool individual)
    -> Result<std::vector<TransformChange>>;
// Empty work returns a null command; otherwise the whole batch is one undo step.
[[nodiscard]] auto CreateSetTransformsCommand(std::span<const TransformChange> changes)
    -> Result<std::unique_ptr<editor_framework::ICommand>>;
[[nodiscard]] auto CreateResetTransformsCommand(scene::World& world,
                                                std::span<const core::SceneEntityId> selected,
                                                ResetTransformComponent component)
    -> Result<std::unique_ptr<editor_framework::ICommand>>;

class SetTransformCommand final : public editor_framework::ICommand {
  public:
    SetTransformCommand(core::SceneEntityId entityId, scene::Transform before,
                        scene::Transform after);

    [[nodiscard]] auto Apply(editor_framework::ICommandContext& ctx) -> Result<void> override;
    [[nodiscard]] auto Revert(editor_framework::ICommandContext& ctx) -> Result<void> override;
    [[nodiscard]] auto Label() const -> std::string_view override;

  private:
    [[nodiscard]] auto WriteTransform(editor_framework::ICommandContext& ctx,
                                      const scene::Transform& transform) -> Result<void>;

    core::SceneEntityId entityId_{};
    scene::Transform before_{};
    scene::Transform after_{};
};

} // namespace duct::editor_documents
