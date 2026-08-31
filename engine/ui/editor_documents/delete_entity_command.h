#pragma once

#include "engine/core/identity/scene_entity_id.h"
#include "engine/scene/scene_subtree_snapshot.h"
#include "engine/ui/editor_framework/editor_command.h"

#include <memory>
#include <string_view>
#include <utility>

namespace duct::scene {
class SceneWorld;
} // namespace duct::scene

namespace duct::editor_documents {

/// Deletes one SceneWorld subtree through a session-only snapshot. The command
/// stores persistent identity, never a runtime EntityHandle or editor selection.
class DeleteEntityCommand final : public editor_framework::IEditorCommand {
  public:
    [[nodiscard]] static auto Create(scene::SceneWorld& world, core::SceneEntityId rootId)
        -> Result<std::unique_ptr<DeleteEntityCommand>>;

    [[nodiscard]] auto RootId() const noexcept -> core::SceneEntityId { return rootId_; }

    auto Apply(editor_framework::IEditorCommandContext& ctx) -> Result<void> override;
    auto Revert(editor_framework::IEditorCommandContext& ctx) -> Result<void> override;
    [[nodiscard]] auto Label() const -> std::string_view override;

  private:
    DeleteEntityCommand(core::SceneEntityId rootId, scene::SceneSubtreeSnapshot snapshot)
        : rootId_(rootId), snapshot_(std::move(snapshot)) {}

    core::SceneEntityId rootId_{};
    scene::SceneSubtreeSnapshot snapshot_;
};

} // namespace duct::editor_documents
