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
    TransformPreviewMutation(duct::scene::SceneWorld&         world,
                             duct::ecs::EntityHandle          entity,
                             const duct::scene::Transform&    before,
                             const duct::scene::Transform&    preview)
        : world_(&world), entity_(entity), before_(before), preview_(preview) {}

    [[nodiscard]] auto Apply() -> duct::Result<void> override {
        return world_->SetTransform(entity_, preview_);
    }

    [[nodiscard]] auto Revert() -> duct::Result<void> override {
        return world_->SetTransform(entity_, before_);
    }

private:
    duct::scene::SceneWorld* world_   = nullptr;
    duct::ecs::EntityHandle  entity_{};
    duct::scene::Transform   before_{};
    duct::scene::Transform   preview_{};
};

} // namespace

GizmoToolBase::GizmoToolBase(editor_widgets::EditorGizmoOperation operation)
    : operation_(operation) {}

void GizmoToolBase::OnDeactivate() noexcept {
    // The caller (EditorToolManager) is responsible for cancelling the shared
    // transaction before switching tools — the tool itself does not own the transaction.
}

auto GizmoToolBase::Tick(const EditorToolFrameDesc& desc) -> Result<void> {
    // ---- Require services ---------------------------------------------------
    if (desc.editContext == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "GizmoToolBase::Tick: editContext is null");
    }
    if (desc.viewportRect == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "GizmoToolBase::Tick: viewportRect is null");
    }
    if (desc.viewMatrix == nullptr || desc.projMatrix == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "GizmoToolBase::Tick: view/proj matrices are null");
    }
    if (desc.transaction == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "GizmoToolBase::Tick: transaction is null");
    }

    auto& editCtx   = *desc.editContext;
    auto& selection = editCtx.selection;

    // No selection → nothing to draw; cancel any in-flight transaction.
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
                                 "GizmoToolBase::Tick: editContext.sceneWorld is null");
    }

    duct::scene::SceneWorld& world  = *editCtx.sceneWorld;
    duct::ecs::EntityHandle  entity = *selection.primary;

    if (!world.GetWorld().IsEntityValid(entity)) {
        return Result<void>::Ok(); // entity was destroyed
    }

    // ---- Read local Transform -----------------------------------------------
    const auto* localTransform =
        world.GetWorld().TryGetComponent<duct::scene::Transform>(entity);
    if (localTransform == nullptr) {
        return Result<void>::Ok(); // entity has no transform component
    }

    // ---- Read parent LocalToWorld (freshness: ComputeWorldTransforms must have run) ---
    duct::math::float4x4 parentWorld = duct::math::float4x4::Identity();
    {
        const auto* parentComp =
            world.GetWorld().TryGetComponent<duct::scene::Parent>(entity);
        if (parentComp != nullptr && !parentComp->entity.IsNull()) {
            const auto* parentLtw =
                world.GetWorld().TryGetComponent<duct::scene::LocalToWorld>(parentComp->entity);
            if (parentLtw != nullptr) {
                parentWorld = parentLtw->matrix;
            }
        }
    }

    // ---- Compose world matrix -----------------------------------------------
    auto worldMatResult = duct::scene::ComposeWorldMatrix(*localTransform, parentWorld);
    if (worldMatResult.IsErr()) {
        return Result<void>::Err(worldMatResult.GetError(),
                                 "GizmoToolBase::Tick: ComposeWorldMatrix failed: " +
                                     std::string(worldMatResult.GetMessage()));
    }
    duct::math::float4x4 worldMatrix = std::move(worldMatResult).Unwrap();

    // ---- Build view/proj matrices from raw float[16] column-major arrays ----
    duct::math::float4x4 viewMat{};
    duct::math::float4x4 projMat{};
    for (int col = 0; col < 4; ++col) {
        for (int row = 0; row < 4; ++row) {
            viewMat.m[col][row] = desc.viewMatrix[col * 4 + row];
            projMat.m[col][row] = desc.projMatrix[col * 4 + row];
        }
    }

    // ---- Draw gizmo ---------------------------------------------------------
    editor_widgets::EditorGizmoDrawDesc drawDesc;
    drawDesc.view         = viewMat;
    drawDesc.projection   = projMat;
    drawDesc.objectMatrix = worldMatrix;
    drawDesc.operation    = operation_;
    drawDesc.mode         = editor_widgets::EditorGizmoMode::World;
    drawDesc.viewportRect = *desc.viewportRect;
    drawDesc.theme        = desc.theme;

    auto gizmoResult = gizmo_.Draw(drawDesc);
    if (gizmoResult.IsErr()) {
        return Result<void>::Err(gizmoResult.GetError(),
                                 "GizmoToolBase::Tick: EditorGizmo::Draw failed: " +
                                     std::string(gizmoResult.GetMessage()));
    }

    const auto& gr = gizmoResult.Unwrap();

    // ---- Handle drag lifecycle ----------------------------------------------
    //
    // Protocol (spec §4.3):
    //   gizmo.started  → snapshot before_, Begin transaction
    //   gizmo.changed  → Preview mutation each frame
    //   gizmo.ended    → Decompose after, Commit SetTransformCommand
    //   (Escape handled by host via EditorTransaction::Cancel)
    //
    // NOTE: EditorTransaction::Begin requires IEditorDocument*, which is not
    // currently in EditorToolFrameDesc. The transaction is pre-begun by the host
    // if provided, OR we operate in a "direct write + commandstack" mode as a
    // fallback. The design is correct; an activeDocument field in
    // EditorToolFrameDesc would wire Begin here (post-E6 cleanup).

    if (gr.started) {
        // Snapshot the before-state at drag start.
        before_ = *localTransform;
    }

    if (gr.changed && gr.active) {
        // Decompose the gizmo's new world matrix → local TRS (preview).
        auto decomposeResult =
            duct::scene::DecomposeWorldMatrixToLocal(gr.objectMatrix, parentWorld);
        if (decomposeResult.IsErr()) {
            return Result<void>::Err(
                decomposeResult.GetError(),
                "GizmoToolBase::Tick: DecomposeWorldMatrixToLocal (preview) failed: " +
                    std::string(decomposeResult.GetMessage()));
        }
        const duct::scene::Transform previewTransform = std::move(decomposeResult).Unwrap();

        if (desc.transaction->IsActive()) {
            // Managed path: transaction owns the mutation lifecycle.
            auto previewResult = desc.transaction->Preview(
                std::make_unique<TransformPreviewMutation>(
                    world, entity, before_, previewTransform));
            if (previewResult.IsErr()) {
                return previewResult;
            }
        } else {
            // Fallback path (transaction not yet bound to a document):
            // Write directly so the viewport stays live.
            auto setResult = world.SetTransform(entity, previewTransform);
            if (setResult.IsErr()) {
                return setResult;
            }
        }
    }

    if (gr.ended) {
        // Decompose final world matrix → local TRS (after-state).
        auto decomposeResult =
            duct::scene::DecomposeWorldMatrixToLocal(gr.objectMatrix, parentWorld);
        if (decomposeResult.IsErr()) {
            return Result<void>::Err(
                decomposeResult.GetError(),
                "GizmoToolBase::Tick: DecomposeWorldMatrixToLocal (commit) failed: " +
                    std::string(decomposeResult.GetMessage()));
        }
        const duct::scene::Transform afterTransform = std::move(decomposeResult).Unwrap();

        auto sceneIdOpt = world.GetSceneId(entity);
        if (!sceneIdOpt.has_value()) {
            // Entity lacks persistent identity — cannot produce an undo command.
            return Result<void>::Ok();
        }

        if (desc.transaction->IsActive()) {
            // Commit: Revert preview → Execute SetTransformCommand (one undo entry).
            auto cmd = std::make_unique<editor_documents::SetTransformCommand>(
                *sceneIdOpt, before_, afterTransform);
            auto commitResult = desc.transaction->Commit(std::move(cmd));
            if (commitResult.IsErr()) {
                return commitResult;
            }
        } else {
            // Fallback: apply final transform directly.
            // Command created but cannot Execute without a command context.
            auto setResult = world.SetTransform(entity, afterTransform);
            if (setResult.IsErr()) {
                return setResult;
            }
        }
    }

    return Result<void>::Ok();
}

} // namespace duct::editor
