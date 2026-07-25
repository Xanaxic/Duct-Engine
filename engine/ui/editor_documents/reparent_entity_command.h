#pragma once

#include "engine/core/identity/scene_entity_id.h"
#include "engine/ui/editor_framework/editor_command.h"

#include <cstddef>
#include <memory>
#include <optional>

namespace duct::scene {
class SceneWorld;
} // namespace duct::scene

namespace duct::editor_documents {

/// Changes one entity's parent using persistent identities. The command stores
/// sibling positions for parented states so undo/redo restores the exact
/// hierarchy ordering within the current editor session.
class ReparentEntityCommand final : public editor_framework::IEditorCommand {
  private:
    struct ConstructionToken {};

  public:
    ReparentEntityCommand(ConstructionToken, core::SceneEntityId childId,
                          std::optional<core::SceneEntityId> beforeParentId,
                          std::optional<core::SceneEntityId> afterParentId,
                          std::optional<std::size_t> beforeSiblingIndex,
                          std::optional<std::size_t> afterSiblingIndex);

    [[nodiscard]] static auto Create(scene::SceneWorld& world, core::SceneEntityId childId,
                                     std::optional<core::SceneEntityId> afterParentId)
        -> Result<std::unique_ptr<ReparentEntityCommand>>;

    auto Apply(editor_framework::IEditorCommandContext& ctx) -> Result<void> override;
    auto Revert(editor_framework::IEditorCommandContext& ctx) -> Result<void> override;
    [[nodiscard]] auto Label() const -> std::string_view override;

  private:
    [[nodiscard]] auto WriteParent(editor_framework::IEditorCommandContext& ctx,
                                   const std::optional<core::SceneEntityId>& parentId,
                                   const std::optional<std::size_t>& siblingIndex) -> Result<void>;

    core::SceneEntityId childId_{};
    std::optional<core::SceneEntityId> beforeParentId_{};
    std::optional<core::SceneEntityId> afterParentId_{};
    std::optional<std::size_t> beforeSiblingIndex_{};
    std::optional<std::size_t> afterSiblingIndex_{};
};

} // namespace duct::editor_documents
