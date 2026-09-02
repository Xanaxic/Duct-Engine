#include "editor-app/app/product/interaction/editor_selection_controller.h"

#include "editor-app/app/product/interaction/editor_scene_interaction_session.h"

#include "engine/core/error/error_code.h"
#include "engine/core/error/result_macros.h"
#include "engine/ecs/world.h"
#include "engine/scene/scene_world.h"
#include "engine/ui/editor_framework/edit_context.h"

#include <optional>
#include <vector>

namespace duct::editor {

auto EditorSelectionController::Apply(const EditorSelectionRequest& request,
                                      scene::SceneWorld* world,
                                      editor_framework::EditContext& editContext,
                                      EditorSceneInteractionSession& interaction) -> Result<void> {
    if (!request.target.has_value()) {
        const bool alreadyEmpty = !editContext.selection.HasSelection();
        if (alreadyEmpty && request.source != EditorSelectionSource::DocumentLifecycle) {
            return Result<void>::Ok();
        }
        DUCT_TRY(interaction.Cancel(EditorInteractionCancelReason::SelectionChanging));
        if (!alreadyEmpty) {
            editContext.selection.Clear();
        }
        ++generation_;
        return Result<void>::Ok();
    }

    if (world == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidState,
                                 "EditorSelectionController target lookup requires a SceneWorld",
                                 ErrorSubsystem::Editor);
    }

    const auto handle = world->FindBySceneId(*request.target);
    if (!handle.has_value()) {
        return Result<void>::Err(ErrorCode::EntityNotFound,
                                 "EditorSelectionController target is not in the SceneWorld",
                                 ErrorSubsystem::Editor);
    }

    const bool unchanged = editContext.selection.primary.has_value() &&
                           *editContext.selection.primary == *handle &&
                           editContext.selection.selected.size() == 1;
    if (unchanged) {
        return Result<void>::Ok();
    }

    DUCT_TRY(interaction.Cancel(EditorInteractionCancelReason::SelectionChanging));
    editContext.selection.SelectSingle(*handle);
    ++generation_;
    return Result<void>::Ok();
}

auto EditorSelectionController::Reconcile(scene::SceneWorld& world,
                                          editor_framework::EditContext& editContext,
                                          EditorSceneInteractionSession& interaction)
    -> Result<void> {
    std::vector<ecs::EntityHandle> kept;
    kept.reserve(editContext.selection.selected.size());
    bool changed = false;
    for (const auto entity : editContext.selection.selected) {
        if (!world.GetWorld().IsEntityValid(entity) || !world.GetSceneId(entity).has_value()) {
            changed = true;
            continue;
        }
        kept.push_back(entity);
    }

    std::optional<ecs::EntityHandle> primary = editContext.selection.primary;
    if (primary.has_value()) {
        bool primaryKept = false;
        for (const auto entity : kept) {
            if (entity == *primary) {
                primaryKept = true;
                break;
            }
        }
        if (!primaryKept) {
            primary = kept.empty() ? std::optional<ecs::EntityHandle>{} : kept.front();
            changed = true;
        }
    }

    if (!changed) {
        return Result<void>::Ok();
    }

    DUCT_TRY(interaction.Cancel(EditorInteractionCancelReason::SelectionChanging));
    editContext.selection.selected = std::move(kept);
    editContext.selection.primary = primary;
    ++generation_;
    return Result<void>::Ok();
}

auto EditorSelectionController::Generation() const noexcept -> std::uint64_t {
    return generation_;
}

} // namespace duct::editor
