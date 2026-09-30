#include "engine/ui/editor_tools/gizmo_tool_base.h"

#include "engine/core/error/error_code.h"
#include "engine/core/math/epsilon.h"
#include "engine/core/math/mat4.h"
#include "engine/ecs/world.h"
#include "engine/scene/components/hierarchy.h"
#include "engine/scene/components/transform.h"
#include "engine/scene/scene_world.h"
#include "engine/scene/transform_utils.h"
#include "engine/ui/editor_framework/edit_context.h"
#include "engine/ui/editor_widgets/editor_gizmo.h"
#include "engine/ui/editor_widgets/editor_viewport_rect.h"

#include <cmath>

namespace duct::editor {

namespace {

[[nodiscard]] auto TransformIsFinite(const scene::Transform& transform) noexcept -> bool {
    return math::IsFinite(transform.position) && math::IsFinite(transform.rotation) &&
           math::IsFinite(transform.scale);
}

void WriteObservation(const ToolFrameDesc& desc, GizmoObservation observation) {
    if (desc.gizmoObservation != nullptr) {
        *desc.gizmoObservation = observation;
    }
}

} // namespace

GizmoToolBase::GizmoToolBase(editor_widgets::GizmoOperation operation) : operation_(operation) {}

void GizmoToolBase::OnDeactivate() noexcept {}

auto GizmoToolBase::Tick(const ToolFrameDesc& desc) -> Result<void> {
    if (!std::isfinite(desc.gizmoSettings.translationStep) ||
        !std::isfinite(desc.gizmoSettings.angleStepDegrees) ||
        desc.gizmoSettings.translationStep < 0.0F || desc.gizmoSettings.angleStepDegrees < 0.0F) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "Gizmo snap steps must be finite and non-negative",
                                 ErrorSubsystem::Editor);
    }
    if (desc.editContext == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidData, "GizmoToolBase::Tick: editContext is null",
                                 duct::ErrorSubsystem::Editor);
    }
    auto& editCtx = *desc.editContext;
    auto& selection = editCtx.selection;

    if (!selection.HasSelection()) {
        WriteObservation(desc, {});
        return Result<void>::Ok();
    }

    if (editCtx.sceneWorld == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "GizmoToolBase::Tick: editContext.sceneWorld is null",
                                 duct::ErrorSubsystem::Editor);
    }

    duct::scene::World& world = *editCtx.sceneWorld;
    duct::ecs::EntityHandle entity = *selection.primary;

    if (!world.GetWorld().IsEntityValid(entity)) {
        WriteObservation(desc, {});
        return Result<void>::Ok();
    }

    const auto* localTransform = world.GetWorld().TryGetComponent<duct::scene::Transform>(entity);
    if (localTransform == nullptr) {
        WriteObservation(desc, {});
        return Result<void>::Ok();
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

    const duct::math::float4x4 worldMatrix =
        duct::scene::ComposeWorldMatrix(*localTransform, parentWorld);

    duct::math::float4x4 viewMat{};
    duct::math::float4x4 projMat{};
    for (int col = 0; col < 4; ++col) {
        for (int row = 0; row < 4; ++row) {
            viewMat.m[col][row] = desc.viewMatrix[col * 4 + row];
            projMat.m[col][row] = desc.projMatrix[col * 4 + row];
        }
    }

    editor_widgets::GizmoDrawDesc drawDesc;
    drawDesc.view = viewMat;
    drawDesc.projection = projMat;
    drawDesc.objectMatrix = worldMatrix;
    drawDesc.operation = operation_;
    drawDesc.mode = desc.gizmoSettings.space;
    float snapStep = 0.0F;
    switch (operation_) {
    case editor_widgets::GizmoOperation::Translate:
        snapStep = desc.gizmoSettings.translationStep;
        break;
    case editor_widgets::GizmoOperation::Rotate:
        snapStep = desc.gizmoSettings.angleStepDegrees;
        break;
    case editor_widgets::GizmoOperation::Scale:
    default:
        break;
    }
    drawDesc.snapEnabled = snapStep > 0.0F;
    drawDesc.snapValue = {snapStep, snapStep, snapStep};
    drawDesc.viewportRect = *desc.viewportRect;
    drawDesc.canvas = desc.canvas;
    drawDesc.dguiContext = desc.dguiContext;
    drawDesc.activationAllowed = desc.activationAllowed;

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

    GizmoObservation observation;
    observation.operation = operation_;
    observation.source = *localTransform;
    observation.hovered = gr.hovered;
    observation.usingGizmo = gr.active;
    observation.changed = gr.changed;
    observation.started = gr.started;
    observation.ended = gr.ended;
    const auto sceneId = world.GetSceneId(entity);
    if (sceneId.has_value()) {
        observation.entityId = *sceneId;
    }

    auto decomposeResult = duct::scene::DecomposeWorldMatrixToLocal(gr.objectMatrix, parentWorld);
    if (decomposeResult.IsOk()) {
        observation.candidate = std::move(decomposeResult).Unwrap();
        observation.available = !observation.entityId.IsNull() &&
                                TransformIsFinite(observation.source) &&
                                TransformIsFinite(observation.candidate);
    } else {
        observation.available = false;
        observation.changed = false;
    }

    WriteObservation(desc, observation);
    return Result<void>::Ok();
}

} // namespace duct::editor
