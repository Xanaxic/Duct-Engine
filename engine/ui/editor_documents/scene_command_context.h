#pragma once

#include "engine/ui/editor_framework/editor_command_context.h"

namespace duct::scene {
class World;
} // namespace duct::scene

namespace duct::editor_documents {

/// Command context for Scene documents.
///
/// Holds a borrowed reference to the live SceneWorld so that scene-specific
/// commands (SetTrivialReflectedPropertyCommand, SetTransformCommand, …) can
/// resolve EntityHandle values at apply / revert time without storing stale
/// runtime handles in the command itself.
class SceneCommandContext final : public editor_framework::ICommandContext {
  public:
    explicit SceneCommandContext(scene::World& world) noexcept : world_(&world) {}

    auto DocumentType() const noexcept -> editor_framework::DocumentType override {
        return editor_framework::DocumentType::Scene;
    }

    [[nodiscard]] auto World() noexcept -> scene::World& { return *world_; }
    [[nodiscard]] auto World() const noexcept -> const scene::World& { return *world_; }

  private:
    scene::World* world_ = nullptr;
};

} // namespace duct::editor_documents
