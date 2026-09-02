#include "editor-app/app/product/dispatch/editor_inspector_intent_route.h"

#include "editor-app/app/product/development/editor_scene_visual_review.h"
#include "editor-app/app/product/dispatch/editor_inspector_intent_dispatcher.h"
#include "editor-app/app/product/interaction/editor_scene_edit_coordinator.h"

#include "engine/core/error/error_code.h"
#include "engine/core/error/result_macros.h"

#include <variant>
#include <vector>

namespace duct::editor {

auto RouteEditorInspectorIntents(const EditorInspectorIntentRouteDesc& desc) -> Result<void> {
    if (desc.visualReview != nullptr) {
        return desc.visualReview->ApplyInspector(desc.intents);
    }
    if (desc.dispatcher == nullptr || desc.state == nullptr || desc.projection == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "Inspector intent route requires live product services",
                                 ErrorSubsystem::Editor);
    }

    std::vector<EditorInspectorIntent> uiIntents;
    std::vector<EditorInspectorIntent> propertyIntents;
    uiIntents.reserve(desc.intents.size());
    propertyIntents.reserve(desc.intents.size());
    for (const EditorInspectorIntent& intent : desc.intents) {
        if (std::holds_alternative<EditorEditInspectorPropertyIntent>(intent)) {
            propertyIntents.push_back(intent);
        } else {
            uiIntents.push_back(intent);
        }
    }
    DUCT_TRY(desc.dispatcher->Dispatch(*desc.state, *desc.projection, uiIntents));

    if (desc.sceneEdit == nullptr || desc.reflection == nullptr) {
        if (!propertyIntents.empty() || (desc.owner != nullptr && desc.owner->paneDrawn)) {
            return Result<void>::Err(
                ErrorCode::InvalidData,
                "Inspector property route requires a scene edit coordinator",
                ErrorSubsystem::Editor);
        }
        return Result<void>::Ok();
    }

    EditorInspectorOwnerObservation owner =
        desc.owner != nullptr ? *desc.owner : EditorInspectorOwnerObservation{};
    return desc.sceneEdit->DispatchInspector(propertyIntents, owner, *desc.projection,
                                             *desc.reflection);
}

} // namespace duct::editor
