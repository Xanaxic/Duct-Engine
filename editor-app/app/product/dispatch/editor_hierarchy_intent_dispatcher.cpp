#include "editor-app/app/product/dispatch/editor_hierarchy_intent_dispatcher.h"

#include "engine/core/error/error_code.h"
#include "engine/core/error/result_macros.h"
#include "engine/scene/scene_world.h"
#include "engine/ui/editor_framework/edit_context.h"

#include <cmath>

namespace duct::editor {

auto DispatchEditorHierarchyIntents(EditorHierarchyUiState& state,
                                    const EditorHierarchyProjection& projection,
                                    std::span<const EditorSceneHierarchyIntent> intents,
                                    scene::SceneWorld& sceneWorld,
                                    editor_framework::EditContext& editContext,
                                    EditorHierarchyCapabilities capabilities) -> Result<void> {
    EditorHierarchyUiState next = state;
    auto nextSelection = editContext.selection;
    if (capabilities.layers || capabilities.selectionSets || capabilities.visibility ||
        capabilities.locking) {
        return Result<void>::Err(
            ErrorCode::InvalidData,
            "Hierarchy dispatcher received an unimplemented product capability",
            ErrorSubsystem::Editor);
    }

    for (const EditorSceneHierarchyIntent& intent : intents) {
        if (const auto* tab = std::get_if<EditorSelectSceneHierarchyTabIntent>(&intent)) {
            const bool supported = tab->tab == EditorSceneHierarchyTab::Scene;
            if (!supported) {
                return Result<void>::Err(ErrorCode::InvalidData,
                                         "Hierarchy intent selected an unsupported tab",
                                         ErrorSubsystem::Editor);
            }
            next.activeTab = tab->tab;
            continue;
        }
        if (const auto* filter = std::get_if<EditorSetSceneHierarchyFilterIntent>(&intent)) {
            next.filter = filter->filter;
            continue;
        }
        if (const auto* scroll = std::get_if<EditorSetSceneHierarchyScrollIntent>(&intent)) {
            if (!std::isfinite(scroll->offset) || scroll->offset < 0.0F) {
                return Result<void>::Err(ErrorCode::InvalidData,
                                         "Hierarchy scroll intent is invalid",
                                         ErrorSubsystem::Editor);
            }
            next.scrollOffset = scroll->offset;
            continue;
        }

        EditorUiKey key{};
        if (const auto* selected = std::get_if<EditorSelectSceneHierarchyRowIntent>(&intent)) {
            key = selected->key;
        } else if (const auto* expanded =
                       std::get_if<EditorSetSceneHierarchyRowExpandedIntent>(&intent)) {
            key = expanded->key;
        } else if (const auto* visible =
                       std::get_if<EditorSetSceneHierarchyRowVisibleIntent>(&intent)) {
            if (!capabilities.visibility) {
                return Result<void>::Err(ErrorCode::InvalidData,
                                         "Hierarchy visibility has no product backend",
                                         ErrorSubsystem::Editor);
            }
            key = visible->key;
        } else if (const auto* locked =
                       std::get_if<EditorSetSceneHierarchyRowLockedIntent>(&intent)) {
            if (!capabilities.locking) {
                return Result<void>::Err(ErrorCode::InvalidData,
                                         "Hierarchy locking has no product backend",
                                         ErrorSubsystem::Editor);
            }
            key = locked->key;
        }

        DUCT_TRY_ASSIGN(const EditorHierarchyAddress address, projection.Resolve(key));
        if (const auto* selected = std::get_if<EditorSelectSceneHierarchyRowIntent>(&intent)) {
            (void)selected;
            if (address.kind != EditorHierarchyAddressKind::Entity) {
                return Result<void>::Err(ErrorCode::InvalidData,
                                         "Hierarchy scene root is not selectable",
                                         ErrorSubsystem::Editor);
            }
            const auto entity = sceneWorld.FindBySceneId(address.entity);
            if (!entity.has_value()) {
                return Result<void>::Err(ErrorCode::EntityNotFound,
                                         "Hierarchy selection target no longer exists",
                                         ErrorSubsystem::Editor);
            }
            nextSelection.SelectSingle(*entity);
            continue;
        }
        if (const auto* expanded = std::get_if<EditorSetSceneHierarchyRowExpandedIntent>(&intent)) {
            if (address.kind == EditorHierarchyAddressKind::SceneRoot) {
                next.sceneRootExpanded = expanded->expanded;
            } else if (expanded->expanded) {
                next.collapsedEntities.erase(address.entity);
            } else {
                next.collapsedEntities.insert(address.entity);
            }
            continue;
        }
        return Result<void>::Err(
            ErrorCode::InvalidState,
            "Enabled hierarchy visibility or lock behavior has no dispatcher implementation",
            ErrorSubsystem::Editor);
    }

    DUCT_TRY(ValidateEditorHierarchyUiState(next));
    state = std::move(next);
    editContext.selection = std::move(nextSelection);
    return Result<void>::Ok();
}

} // namespace duct::editor
