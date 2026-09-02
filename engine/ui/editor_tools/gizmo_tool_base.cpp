#include "engine/ui/editor_tools/gizmo_tool_base.h"

#include "engine/core/error/error_code.h"
#include "engine/core/math/mat4.h"
#include "engine/ecs/world.h"
#include "engine/scene/components/hierarchy.h"
#include "engine/scene/components/transform.h"
#include "engine/scene/scene_world.h"
#include "engine/scene/transform_utils.h"
#include "engine/ui/editor_documents/set_transform_command.h"
#include "engine/ui/editor_framework/edit_context.h"
#include "engine/ui/editor_framework/editor_transaction.h"
#include "engine/ui/editor_widgets/editor_gizmo.h"
#include "engine/ui/editor_widgets/editor_viewport_rect.h"

namespace duct::editor {

namespace {

// A preview mutation that writes a scene::Transform to an entity each drag frame.
class TransformPreviewMutation final : public duct::editor_framework::IEditorPreviewMutation {
  public:
    TransformPreviewMutation(duct::scene::SceneWorld& world, duct::ecs::EntityHandle entity,
                             const duct::scene::Transform& before,
                             const duct::scene::Transform& preview)
        : world_(&world), entity_(entity), before_(before), preview_(preview) {}

    [[nodiscard]] auto Apply() -> duct::Result<void> override {
        return world_->SetTransform(entity_, preview_);
    }

    [[nodiscard]] auto Revert() -> duct::Result<void> override {
        return world_->SetTransform(entity_, before_);
    }

  private:
    duct::scene::SceneWorld* world_ = nullptr;
    duct::ecs::EntityHandle entity_{};
    duct::scene::Transform before_{};
    duct::scene::Transform preview_{};
};

} // namespace

GizmoToolBase::GizmoToolBase(editor_widgets::EditorGizmoOperation operation)
    : operation_(operation) {}

void GizmoToolBase::OnDeactivate() noexcept {
    // Transaction ownership lives in EditorToolManager.
}

auto GizmoToolBase::Tick(const EditorToolFrameDesc& desc) -> Result<void> {
    if (desc.editContext == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidData, "GizmoToolBase::Tick: editContext is null",
                                 duct::ErrorSubsystem::Editor);
    }
    if (desc.viewportRect == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "GizmoToolBase::Tick: viewportRect is null",
                                 duct::ErrorSubsystem::Editor);
    }
    if (desc.viewMatrix == nullptr || desc.projMatrix == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "GizmoToolBase::Tick: view/proj matrices are null",
                                 duct::ErrorSubsystem::Editor);
    }
    if (desc.canvas == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidData, "GizmoToolBase::Tick: canvas is null",
                                 duct::ErrorSubsystem::Editor);
    }
    if (desc.dguiContext == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidData, "GizmoToolBase::Tick: dguiContext is null",
                                 duct::ErrorSubsystem::Editor);
    }
    if (desc.transaction == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidData, "GizmoToolBase::Tick: transaction is null",
                                 duct::ErrorSubsystem::Editor);
    }
    auto& editCtx = *desc.editContext;
    auto& selection = editCtx.selection;

    if (!selection.HasSelection()) {
        if (desc.transaction->IsActive()) {
            auto cancelResult = desc.transaction->Cancel();
            if (cancelResult.IsErr()) {
                return cancelResult;
            }
        }
        return Result<void>::Ok();
    }

    if (editCtx.sceneWorld == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "GizmoToolBase::Tick: editContext.sceneWorld is null",
                                 duct::ErrorSubsystem::Editor);
    }

    duct::scene::SceneWorld& world = *editCtx.sceneWorld;
    duct::ecs::EntityHandle entity = *selection.primary;

    if (!world.GetWorld().IsEntityValid(entity)) {
        if (desc.transaction->IsActive()) {
            return desc.transaction->Cancel();
        }
        return Result<void>::Ok();
    }

    const auto* localTransform = world.GetWorld().TryGetComponent<duct::scene::Transform>(entity);
    if (localTransform == nullptr) {
        if (desc.transaction->IsActive()) {
            return desc.transaction->Cancel();
        }
        return Result<void>::Ok();
    }

    duct::math::float4x4 parentWorld = duct::math::float4x4::Identity();
    {
        const auto* parentComp = world.GetWorld().TryGetComponent<duct::scene::Parent>(entity);
        if (parentComp != nullptr && !parentComp->entity.IsNull()) {
            const auto* parentLtw =
                world.GetWorld().TryGetComponent<duct::scene::LocalToWorld>(parentComp->entity);
            if (parentLtw != nullptr) {
                parentWorld = parentLtw->matrix;
            }
        }
    }

    auto worldMatResult = duct::scene::ComposeWorldMatrix(*localTransform, parentWorld);
    if (worldMatResult.IsErr()) {
        return duct::PropagateError(std::move(worldMatResult).TakeError(),
                                    "GizmoToolBase::Tick: ComposeWorldMatrix failed");
    }
    duct::math::float4x4 worldMatrix = std::move(worldMatResult).Unwrap();

    duct::math::float4x4 viewMat{};
    duct::math::float4x4 projMat{};
    for (int col = 0; col < 4; ++col) {
        for (int row = 0; row < 4; ++row) {
            viewMat.m[col][row] = desc.viewMatrix[col * 4 + row];
            projMat.m[col][row] = desc.projMatrix[col * 4 + row];
        }
    }

    editor_widgets::EditorGizmoDrawDesc drawDesc;
    drawDesc.view = viewMat;
    drawDesc.projection = projMat;
    drawDesc.objectMatrix = worldMatrix;
    drawDesc.operation = operation_;
    drawDesc.mode = editor_widgets::EditorGizmoMode::World;
    drawDesc.viewportRect = *desc.viewportRect;
    drawDesc.canvas = desc.canvas;
    drawDesc.dguiContext = desc.dguiContext;

    auto gizmoResult = gizmo_.Draw(drawDesc);
    if (gizmoResult.IsErr()) {
        return duct::PropagateError(std::move(gizmoResult).TakeError(),
                                    "GizmoToolBase::Tick: EditorGizmo::Draw failed");
    }

    const auto& gr = gizmoResult.Unwrap();
    if (desc.gizmoClaim != nullptr) {
        desc.gizmoClaim->hovered = gr.hovered;
        desc.gizmoClaim->active = gr.active;
    }

    if (gr.started) {
        if (desc.activeDocument == nullptr) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "GizmoToolBase::Tick: activeDocument is null",
                                     duct::ErrorSubsystem::Editor);
        }
        before_ = *localTransform;
        auto beginResult = desc.transaction->Begin(*desc.activeDocument, {"Transform Entity"});
        if (beginResult.IsErr()) {
            return beginResult;
        }
    }

    if (gr.changed && gr.active) {
        if (!desc.transaction->IsActive()) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "GizmoToolBase::Tick: gizmo changed without an active "
                                     "transaction",
                                     duct::ErrorSubsystem::Editor);
        }
        auto decomposeResult =
            duct::scene::DecomposeWorldMatrixToLocal(gr.objectMatrix, parentWorld);
        if (decomposeResult.IsErr()) {
            return duct::PropagateError(
                std::move(decomposeResult).TakeError(),
                "GizmoToolBase::Tick: DecomposeWorldMatrixToLocal (preview) failed");
        }
        const duct::scene::Transform previewTransform = std::move(decomposeResult).Unwrap();

        auto previewResult = desc.transaction->Preview(
            std::make_unique<TransformPreviewMutation>(world, entity, before_, previewTransform));
        if (previewResult.IsErr()) {
            return previewResult;
        }
    }

    if (gr.ended) {
        if (!desc.transaction->IsActive()) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "GizmoToolBase::Tick: gizmo ended without an active "
                                     "transaction",
                                     duct::ErrorSubsystem::Editor);
        }
        auto decomposeResult =
            duct::scene::DecomposeWorldMatrixToLocal(gr.objectMatrix, parentWorld);
        if (decomposeResult.IsErr()) {
            return duct::PropagateError(
                std::move(decomposeResult).TakeError(),
                "GizmoToolBase::Tick: DecomposeWorldMatrixToLocal (commit) failed");
        }
        const duct::scene::Transform afterTransform = std::move(decomposeResult).Unwrap();

        auto sceneIdOpt = world.GetSceneId(entity);
        if (!sceneIdOpt.has_value()) {
            return Result<void>::Err(
                ErrorCode::InvalidData,
                "GizmoToolBase::Tick: selected entity has no persistent SceneEntityId",
                duct::ErrorSubsystem::Editor);
        }

        auto cmd = std::make_unique<editor_documents::SetTransformCommand>(*sceneIdOpt, before_,
                                                                           afterTransform);
        auto commitResult = desc.transaction->Commit(std::move(cmd));
        if (commitResult.IsErr()) {
            return commitResult;
        }
    }

    return Result<void>::Ok();
}

} // namespace duct::editor
