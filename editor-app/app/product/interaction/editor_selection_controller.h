#pragma once

#include "engine/core/error/result.h"
#include "engine/core/identity/scene_entity_id.h"

#include <cstdint>
#include <vector>

namespace duct::editor_framework {
struct EditContext;
} // namespace duct::editor_framework

namespace duct::scene {
class World;
} // namespace duct::scene

namespace duct::editor {

class SceneInteractionSession;

enum class SelectionSource : std::uint8_t {
    Hierarchy,
    Viewport,
    Create,
    UndoReconcile,
    DocumentLifecycle,
    Command,
};

enum class SelectionMode : std::uint8_t {
    Replace,
    Toggle,
    Extend,
};

[[nodiscard]] auto SelectionModeFromModifiers(bool ctrl, bool shift) noexcept -> SelectionMode;

struct SelectionRequest {
    SelectionSource source{};
    SelectionMode mode = SelectionMode::Replace;
    std::vector<core::SceneEntityId> targets{};
};

class SelectionController final {
  public:
    [[nodiscard]] auto Apply(const SelectionRequest& request, scene::World* world,
                             editor_framework::EditContext& editContext,
                             SceneInteractionSession& interaction) -> Result<void>;

    [[nodiscard]] auto Reconcile(scene::World& world, editor_framework::EditContext& editContext,
                                 SceneInteractionSession& interaction) -> Result<void>;

    [[nodiscard]] auto Generation() const noexcept -> std::uint64_t;

  private:
    std::uint64_t generation_ = 1;
};

} // namespace duct::editor
