#pragma once

#include "editor-app/app/product/projection/editor_inspector_projector.h"
#include "engine/core/error/result.h"
#include "engine/ui/editor_framework/editor_command_stack.h"

#include <cstdint>
#include <optional>
#include <span>

namespace duct::editor_framework {
class EditorReflectionContext;
struct EditContext;
} // namespace duct::editor_framework

namespace duct::scene {
class SceneWorld;
} // namespace duct::scene

namespace duct::editor {

class EditorInspectorIntentDispatcher final {
  public:
    [[nodiscard]] auto Dispatch(EditorInspectorUiState& state,
                                const EditorInspectorProjection& projection,
                                std::span<const EditorInspectorIntent> intents,
                                scene::SceneWorld& sceneWorld,
                                const editor_framework::EditorReflectionContext& reflection,
                                editor_framework::EditContext& editContext) -> Result<void>;

    [[nodiscard]] auto IsEditing() const noexcept -> bool;

  private:
    struct ActiveEdit {
        EditorUiKey key{};
        EditorInspectorPropertyAddress address{};
        editor_framework::EditorCommandMergeKey mergeKey{};
    };

    [[nodiscard]] auto DispatchOne(EditorInspectorUiState& state,
                                   const EditorInspectorProjection& projection,
                                   const EditorInspectorIntent& intent,
                                   scene::SceneWorld& sceneWorld,
                                   const editor_framework::EditorReflectionContext& reflection,
                                   editor_framework::EditContext& editContext) -> Result<void>;
    [[nodiscard]] auto NextMergeKey() noexcept -> editor_framework::EditorCommandMergeKey;

    std::optional<ActiveEdit> activeEdit_{};
    std::uint64_t nextGestureId_ = 1;
};

} // namespace duct::editor
