#include "editor-app/app/product/dispatch/editor_inspector_intent_route.h"

#include "editor-app/app/product/development/editor_scene_visual_review.h"
#include "editor-app/app/product/dispatch/editor_inspector_intent_dispatcher.h"

#include "engine/core/error/error_code.h"

namespace duct::editor {

auto RouteEditorInspectorIntents(const EditorInspectorIntentRouteDesc& desc) -> Result<void> {
    if (desc.visualReview != nullptr) {
        return desc.visualReview->ApplyInspector(desc.intents);
    }
    if (desc.dispatcher == nullptr || desc.state == nullptr || desc.projection == nullptr ||
        desc.sceneWorld == nullptr || desc.reflection == nullptr || desc.editContext == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "Inspector intent route requires live product services",
                                 ErrorSubsystem::Editor);
    }
    return desc.dispatcher->Dispatch(*desc.state, *desc.projection, desc.intents, *desc.sceneWorld,
                                     *desc.reflection, *desc.editContext);
}

} // namespace duct::editor
