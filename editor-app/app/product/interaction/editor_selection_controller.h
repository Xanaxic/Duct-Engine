#pragma once

#include "engine/core/error/result.h"
#include "engine/core/identity/scene_entity_id.h"

#include <cstdint>
#include <optional>

namespace duct::editor_framework {
struct EditContext;
} // namespace duct::editor_framework

namespace duct::scene {
class SceneWorld;
} // namespace duct::scene

namespace duct::editor {

class EditorSceneInteractionSession;

enum class EditorSelectionSource : std::uint8_t {
    Hierarchy,
    Viewport,
    Create,
    UndoReconcile,
    DocumentLifecycle,
};

struct EditorSelectionRequest {
    EditorSelectionSource source{};
    std::optional<core::SceneEntityId> target{};
};

class EditorSelectionController final {
  public:
    [[nodiscard]] auto Apply(const EditorSelectionRequest& request, scene::SceneWorld* world,
                             editor_framework::EditContext& editContext,
                             EditorSceneInteractionSession& interaction) -> Result<void>;

    [[nodiscard]] auto Reconcile(scene::SceneWorld& world,
                                 editor_framework::EditContext& editContext,
                                 EditorSceneInteractionSession& interaction) -> Result<void>;

    [[nodiscard]] auto Generation() const noexcept -> std::uint64_t;

  private:
    std::uint64_t generation_ = 1;
};

} // namespace duct::editor
