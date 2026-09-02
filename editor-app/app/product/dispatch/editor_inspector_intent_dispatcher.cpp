#include "editor-app/app/product/dispatch/editor_inspector_intent_dispatcher.h"

#include "engine/core/error/error_code.h"
#include "engine/core/error/result_macros.h"

#include <cmath>
#include <utility>

namespace duct::editor {

auto EditorInspectorIntentDispatcher::Dispatch(EditorInspectorUiState& state,
                                               const EditorInspectorProjection& projection,
                                               std::span<const EditorInspectorIntent> intents)
    -> Result<void> {
    EditorInspectorUiState next = state;
    for (const EditorInspectorIntent& intent : intents) {
        if (const auto* expanded = std::get_if<EditorSetInspectorSectionExpandedIntent>(&intent)) {
            DUCT_TRY_ASSIGN(const EditorInspectorSectionAddress address,
                            projection.ResolveSection(expanded->key));
            if (expanded->expanded) {
                next.collapsedComponents.erase(address.componentTypeHash);
            } else {
                next.collapsedComponents.insert(address.componentTypeHash);
            }
            continue;
        }
        if (const auto* scroll = std::get_if<EditorSetInspectorScrollIntent>(&intent)) {
            if (!std::isfinite(scroll->offset) || scroll->offset < 0.0F) {
                return Result<void>::Err(ErrorCode::InvalidData,
                                         "Inspector scroll intent is invalid",
                                         ErrorSubsystem::Editor);
            }
            next.scrollOffset = scroll->offset;
            continue;
        }
        if (std::holds_alternative<EditorEditInspectorPropertyIntent>(intent)) {
            return Result<void>::Err(
                ErrorCode::InvalidState,
                "Inspector property edits require EditorSceneEditCoordinator",
                ErrorSubsystem::Editor);
        }
        return Result<void>::Err(ErrorCode::InvalidData, "Unknown Inspector intent",
                                 ErrorSubsystem::Editor);
    }
    DUCT_TRY(ValidateEditorInspectorUiState(next));
    state = std::move(next);
    return Result<void>::Ok();
}

} // namespace duct::editor
