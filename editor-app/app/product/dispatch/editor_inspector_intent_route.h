#pragma once

#include "engine/core/error/result.h"
#include "engine/ui/editor_surfaces/editor_inspector_surface.h"

#include <span>

namespace duct::editor_framework {
class EditorReflectionContext;
} // namespace duct::editor_framework

namespace duct::editor {

class EditorInspectorIntentDispatcher;
class EditorInspectorProjection;
class EditorSceneEditCoordinator;
class EditorSceneVisualReview;
struct EditorInspectorUiState;

struct EditorInspectorIntentRouteDesc {
    EditorSceneVisualReview* visualReview = nullptr;
    EditorInspectorIntentDispatcher* dispatcher = nullptr;
    EditorInspectorUiState* state = nullptr;
    const EditorInspectorProjection* projection = nullptr;
    EditorSceneEditCoordinator* sceneEdit = nullptr;
    std::span<const EditorInspectorIntent> intents{};
    const EditorInspectorOwnerObservation* owner = nullptr;
    const editor_framework::EditorReflectionContext* reflection = nullptr;
};

[[nodiscard]] auto RouteEditorInspectorIntents(const EditorInspectorIntentRouteDesc& desc)
    -> Result<void>;

} // namespace duct::editor
