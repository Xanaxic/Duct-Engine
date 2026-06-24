#pragma once

// SetTransformCommand (PR 9 — batch-e6-pr9)
//
// Spec §4.2 / §11.3:
//   - Stores SceneEntityId (never EntityHandle — handles are frame-local).
//   - Apply() writes after_ to the entity's Transform component.
//   - Revert() writes before_ to the entity's Transform component.
//   - Receives IEditorCommandContext& and downcasts to SceneCommandContext.
//   - Type mismatch (non-Scene context) → Err, no silent fallback.
//   - Entity not found → Err.

#include "engine/core/identity/scene_entity_id.h"
#include "engine/scene/components/transform.h"
#include "engine/ui/editor_framework/editor_command.h"

namespace duct::editor_documents {

class SetTransformCommand final : public editor_framework::IEditorCommand {
public:
    SetTransformCommand(core::SceneEntityId entityId,
                        scene::Transform before,
                        scene::Transform after);

    [[nodiscard]] auto Apply(editor_framework::IEditorCommandContext& ctx)  -> Result<void> override;
    [[nodiscard]] auto Revert(editor_framework::IEditorCommandContext& ctx) -> Result<void> override;
    [[nodiscard]] auto Label() const -> std::string_view override;

private:
    [[nodiscard]] auto WriteTransform(editor_framework::IEditorCommandContext& ctx,
                                      const scene::Transform& transform) -> Result<void>;

    core::SceneEntityId entityId_{};
    scene::Transform    before_{};
    scene::Transform    after_{};
};

} // namespace duct::editor_documents
