#pragma once

#include "engine/core/identity/scene_entity_id.h"
#include "engine/scene/components/transform.h"
#include "engine/ui/editor_framework/editor_command.h"

#include <cstddef>
#include <memory>
#include <optional>
#include <span>

namespace duct::scene {
class World;
} // namespace duct::scene

namespace duct::editor_documents {

/// Changes one entity's parent while preserving its world transform, using persistent identities.
/// The command stores sibling positions at every level, including the scene root.
class ReparentEntityCommand final : public editor_framework::ICommand {
  private:
    struct ConstructionToken {};

  public:
    ReparentEntityCommand(ConstructionToken, core::SceneEntityId childId,
                          std::optional<core::SceneEntityId> beforeParentId,
                          std::optional<core::SceneEntityId> afterParentId,
                          std::optional<std::size_t> beforeSiblingIndex,
                          std::optional<std::size_t> afterSiblingIndex,
                          scene::Transform beforeLocal, scene::Transform afterLocal);

    [[nodiscard]] static auto Create(scene::World& world, core::SceneEntityId childId,
                                     std::optional<core::SceneEntityId> afterParentId,
                                     std::optional<std::size_t> siblingIndex = std::nullopt)
        -> Result<std::unique_ptr<ReparentEntityCommand>>;

    auto Apply(editor_framework::ICommandContext& ctx) -> Result<void> override;
    auto Revert(editor_framework::ICommandContext& ctx) -> Result<void> override;
    [[nodiscard]] auto Label() const -> std::string_view override;

  private:
    [[nodiscard]] auto WriteParent(editor_framework::ICommandContext& ctx,
                                   const std::optional<core::SceneEntityId>& parentId,
                                   const std::optional<std::size_t>& siblingIndex,
                                   const scene::Transform& local) -> Result<void>;

    friend auto CreateReparentEntitiesCommand(scene::World&, std::span<const core::SceneEntityId>,
                                              std::optional<core::SceneEntityId>,
                                              std::optional<std::size_t>)
        -> Result<std::unique_ptr<editor_framework::ICommand>>;

    core::SceneEntityId childId_{};
    std::optional<core::SceneEntityId> beforeParentId_{};
    std::optional<core::SceneEntityId> afterParentId_{};
    std::optional<std::size_t> beforeSiblingIndex_{};
    std::optional<std::size_t> afterSiblingIndex_{};
    scene::Transform beforeLocal_{};
    scene::Transform afterLocal_{};
};

[[nodiscard]] auto CanReparentEntities(const scene::World& world,
                                       std::span<const core::SceneEntityId> selected,
                                       std::optional<core::SceneEntityId> parent) -> bool;

// Filters selected descendants. A selected destination is retained as the parent, not a target.
// Without an index, appends in selection order. An index is measured after removing all targets
// from the destination; the indexed path preserves their authored forest order.
// Empty work returns a null command.
[[nodiscard]] auto
CreateReparentEntitiesCommand(scene::World& world, std::span<const core::SceneEntityId> selected,
                              std::optional<core::SceneEntityId> parent,
                              std::optional<std::size_t> siblingIndex = std::nullopt)
    -> Result<std::unique_ptr<editor_framework::ICommand>>;

} // namespace duct::editor_documents
