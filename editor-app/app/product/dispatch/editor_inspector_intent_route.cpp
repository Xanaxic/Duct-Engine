#include "editor-app/app/product/dispatch/editor_inspector_intent_route.h"

#include "editor-app/app/product/development/editor_scene_visual_review.h"
#include "editor-app/app/product/dispatch/editor_inspector_intent_dispatcher.h"
#include "editor-app/app/product/editor_domain_session.h"
#include "editor-app/app/product/interaction/editor_scene_edit_coordinator.h"

#include "engine/core/error/error_code.h"
#include "engine/core/error/result_macros.h"

#include <variant>
#include <vector>

namespace duct::editor {

auto RouteInspectorIntents(const InspectorIntentRouteDesc& desc) -> Result<void> {
    if (desc.visualReview != nullptr) {
        return desc.visualReview->ApplyInspector(desc.intents);
    }
    if (desc.dispatcher == nullptr || desc.state == nullptr || desc.projection == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "Inspector intent route requires live product services",
                                 ErrorSubsystem::Editor);
    }

    std::vector<inspector::Intent> uiIntents;
    std::vector<inspector::Intent> propertyIntents;
    uiIntents.reserve(desc.intents.size());
    propertyIntents.reserve(desc.intents.size());
    for (const inspector::Intent& intent : desc.intents) {
        if (const auto* action = std::get_if<inspector::InvokeActionIntent>(&intent)) {
            if (!desc.domain)
                return Result<void>::Err(ErrorCode::InvalidState,
                                         "Inspector action requires an editable Scene",
                                         ErrorSubsystem::Editor);
            DUCT_TRY_ASSIGN(auto id, desc.projection->ResolveAction(action->key));
            DUCT_TRY(desc.domain->FitIrradianceVolume(id));
        } else if (std::holds_alternative<inspector::EditPropertyIntent>(intent)) {
            propertyIntents.push_back(intent);
        } else {
            uiIntents.push_back(intent);
        }
    }
    DUCT_TRY(desc.dispatcher->Dispatch(*desc.state, *desc.projection, uiIntents));

    if (desc.sceneEdit == nullptr || desc.reflection == nullptr) {
        if (!propertyIntents.empty() || (desc.owner != nullptr && desc.owner->paneDrawn)) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "Inspector property route requires a scene edit coordinator",
                                     ErrorSubsystem::Editor);
        }
        return Result<void>::Ok();
    }

    inspector::OwnerObservation owner =
        desc.owner != nullptr ? *desc.owner : inspector::OwnerObservation{};
    return desc.sceneEdit->DispatchInspector(propertyIntents, owner, *desc.projection,
                                             *desc.reflection);
}

} // namespace duct::editor
