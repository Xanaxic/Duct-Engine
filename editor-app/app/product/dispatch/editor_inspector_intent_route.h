#pragma once

#include "engine/core/error/result.h"
#include "engine/ui/editor_surfaces/editor_inspector_surface.h"

#include <span>

namespace duct::editor_framework {
class EditorReflectionContext;
struct EditContext;
} // namespace duct::editor_framework

namespace duct::scene {
class SceneWorld;
} // namespace duct::scene

namespace duct::editor {

class EditorInspectorIntentDispatcher;
class EditorInspectorProjection;
class EditorSceneVisualReview;
struct EditorInspectorUiState;

struct EditorInspectorIntentRouteDesc {
    EditorSceneVisualReview* visualReview = nullptr;
    EditorInspectorIntentDispatcher* dispatcher = nullptr;
    EditorInspectorUiState* state = nullptr;
    const EditorInspectorProjection* projection = nullptr;
    std::span<const EditorInspectorIntent> intents{};
    scene::SceneWorld* sceneWorld = nullptr;
    const editor_framework::EditorReflectionContext* reflection = nullptr;
    editor_framework::EditContext* editContext = nullptr;
};

[[nodiscard]] auto RouteEditorInspectorIntents(const EditorInspectorIntentRouteDesc& desc)
    -> Result<void>;

} // namespace duct::editor
