#include "editor-app/app/product/dispatch/editor_inspector_intent_route.h"

#include "editor-app/app/product/development/editor_scene_visual_review.h"
#include "editor-app/app/product/dispatch/editor_inspector_intent_dispatcher.h"
#include "editor-app/app/product/editor_domain_session.h"
#include "editor-app/app/product/interaction/editor_scene_edit_coordinator.h"

#include "engine/core/error/error_code.h"
#include "engine/core/error/result_macros.h"

#include <algorithm>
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
    propertyIntents.reserve(desc.intents.size() + desc.quickIntents.size());
    for (const inspector::Intent& intent : desc.intents) {
        if (const auto* action = std::get_if<inspector::InvokeActionIntent>(&intent)) {
            if (!desc.domain)
                return Result<void>::Err(ErrorCode::InvalidState,
                                         "Inspector action requires an editable Scene",
                                         ErrorSubsystem::Editor);
            DUCT_TRY_ASSIGN(auto id, desc.projection->ResolveAction(action->key));
            DUCT_TRY(desc.domain->FitIrradianceVolume(id));
        } else if (const auto* assignment = std::get_if<inspector::AssignAssetIntent>(&intent)) {
            if (!desc.domain)
                return Result<void>::Err(ErrorCode::InvalidState,
                                         "HDRI assignment requires an editable Scene",
                                         ErrorSubsystem::Editor);
            DUCT_TRY_ASSIGN(auto address, desc.projection->ResolveProperty(assignment->key));
            DUCT_TRY(
                desc.domain->AssignEnvironmentAsset(address, assignment->asset, assignment->drop));
        } else if (const auto* locate = std::get_if<inspector::LocateAssetIntent>(&intent)) {
            DUCT_TRY_ASSIGN(const auto address, desc.projection->ResolveProperty(locate->key));
            if (address.propertyType != core::PropertyType::AssetId || !desc.locateAsset)
                return Result<void>::Err(ErrorCode::InvalidState,
                                         "Inspector locate requires an asset property and browser",
                                         ErrorSubsystem::Editor);
            DUCT_TRY(desc.locateAsset(locate->asset));
        } else if (std::holds_alternative<inspector::EditPropertyIntent>(intent) ||
                   std::holds_alternative<inspector::SetEntityLayerIntent>(intent)) {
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
    const inspector::OwnerObservation quickOwner =
        desc.quickOwner != nullptr ? *desc.quickOwner : inspector::OwnerObservation{};
    const auto* activeKey = desc.sceneEdit->ActiveInspectorKey();
    // The toolbar draws before the pane. Commit/cancel on the old surface before a
    // replacement Begin, regardless of the order in which the two surfaces were drawn.
    const bool quickFirst =
        activeKey != nullptr &&
        (quickOwner.observedKey == *activeKey ||
         std::ranges::any_of(desc.quickIntents, [activeKey](const inspector::Intent& intent) {
             const auto* edit = std::get_if<inspector::EditPropertyIntent>(&intent);
             return edit != nullptr && edit->key == *activeKey;
         }));
    const auto insertion = quickFirst ? propertyIntents.begin() : propertyIntents.end();
    propertyIntents.insert(insertion, desc.quickIntents.begin(), desc.quickIntents.end());
    return desc.sceneEdit->DispatchInspector(propertyIntents, owner, *desc.projection,
                                             *desc.reflection, quickOwner);
}

} // namespace duct::editor
