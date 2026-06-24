#pragma once

// Transform edit command addressed by persistent SceneEntityId.
// Runtime EntityHandle values are intentionally not stored in the command.

#include "engine/core/identity/scene_entity_id.h"
#include "engine/scene/components/transform.h"
#include "engine/ui/editor_framework/editor_command.h"

namespace duct::editor_documents {

class SetTransformCommand final : public editor_framework::IEditorCommand {
  public:
    SetTransformCommand(core::SceneEntityId entityId, scene::Transform before,
                        scene::Transform after);

    [[nodiscard]] auto Apply(editor_framework::IEditorCommandContext& ctx) -> Result<void> override;
    [[nodiscard]] auto Revert(editor_framework::IEditorCommandContext& ctx)
        -> Result<void> override;
    [[nodiscard]] auto Label() const -> std::string_view override;

  private:
    [[nodiscard]] auto WriteTransform(editor_framework::IEditorCommandContext& ctx,
                                      const scene::Transform& transform) -> Result<void>;

    core::SceneEntityId entityId_{};
    scene::Transform before_{};
    scene::Transform after_{};
};

} // namespace duct::editor_documents
