#pragma once

#include "engine/core/math/mat4.h"
#include "engine/scene/scene_world.h"
#include "engine/ui/editor_framework/editor_command.h"

#include <memory>
#include <span>
#include <vector>

namespace duct::editor_documents {

struct ClipboardSubtree {
    std::shared_ptr<const scene::SubtreeSnapshot> snapshot;
    math::float4x4 worldTransform;
};

class InstantiateSubtreeCommand final : public editor_framework::ICommand {
  public:
    InstantiateSubtreeCommand(std::shared_ptr<const scene::SubtreeSnapshot> snapshot,
                              scene::SubtreePlacement placement, scene::SubtreeIdentityMap ids);
    auto Apply(editor_framework::ICommandContext& ctx) -> Result<void> override;
    auto Revert(editor_framework::ICommandContext& ctx) -> Result<void> override;
    [[nodiscard]] auto Label() const -> std::string_view override;
    [[nodiscard]] auto Ids() const noexcept -> const scene::SubtreeIdentityMap&;

  private:
    std::shared_ptr<const scene::SubtreeSnapshot> snapshot_;
    scene::SubtreeIdentityMap ids_;
    scene::SubtreePlacement placement_;
};

struct InstantiatedEntities {
    std::unique_ptr<editor_framework::ICommand> command;
    // The primary copy is last, matching SelectionController's Replace contract.
    std::vector<core::SceneEntityId> selection;
};

[[nodiscard]] auto CaptureSceneClipboard(scene::World& world,
                                         std::span<const core::SceneEntityId> selected)
    -> Result<std::vector<ClipboardSubtree>>;
[[nodiscard]] auto CreateDuplicateEntitiesCommand(scene::World& world,
                                                  std::span<const core::SceneEntityId> selected,
                                                  std::optional<core::SceneEntityId> primary)
    -> Result<InstantiatedEntities>;
// Roots are placed at scene level, preserving copied world transforms and relative placement.
[[nodiscard]] auto CreatePasteEntitiesCommand(scene::World& world,
                                              std::span<const ClipboardSubtree> clipboard,
                                              std::optional<math::float3> worldTranslation)
    -> Result<InstantiatedEntities>;

} // namespace duct::editor_documents
