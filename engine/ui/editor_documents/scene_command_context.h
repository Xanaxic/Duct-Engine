#pragma once

#include "engine/ui/editor_framework/editor_command_context.h"

namespace duct::scene {
class SceneWorld;
} // namespace duct::scene

namespace duct::editor_documents {

/// Command context for Scene documents.
///
/// Holds a borrowed reference to the live SceneWorld so that scene-specific
/// commands (SetTrivialReflectedPropertyCommand, SetTransformCommand, …) can
/// resolve EntityHandle values at apply / revert time without storing stale
/// runtime handles in the command itself.
class SceneCommandContext final : public editor_framework::IEditorCommandContext {
public:
    explicit SceneCommandContext(scene::SceneWorld& world) noexcept : world_(&world) {}

    auto DocumentType() const noexcept -> editor_framework::EditorDocumentType override {
        return editor_framework::EditorDocumentType::Scene;
    }

    [[nodiscard]] auto World() noexcept -> scene::SceneWorld& { return *world_; }
    [[nodiscard]] auto World() const noexcept -> const scene::SceneWorld& { return *world_; }

private:
    scene::SceneWorld* world_ = nullptr;
};

} // namespace duct::editor_documents
