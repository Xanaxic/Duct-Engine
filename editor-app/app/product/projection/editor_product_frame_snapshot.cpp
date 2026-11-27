#include "editor-app/app/product/editor_product_frame_snapshot.h"

#include "editor-app/app/product/editor_domain_session.h"

#include "editor-app/app/workbench/document/editor_document_controller.h"

#include "engine/core/error/error_code.h"
#include "engine/core/error/result_macros.h"
#include "engine/scene/scene_world.h"
#include "engine/ui/editor_framework/edit_context.h"
#include "engine/ui/editor_framework/editor_document.h"
#include "engine/ui/editor_framework/editor_document_registry.h"
#include "engine/ui/editor_tools/editor_tool_manager.h"

#include <algorithm>
#include <cmath>
#include <string>
#include <unordered_set>
#include <utility>

namespace duct::editor {

auto FallbackEntityLabel(core::SceneEntityId id) -> std::string {
    return "Entity " + core::FormatGuid(id).substr(0, 8);
}

namespace {

[[nodiscard]] auto IsValidDocumentType(editor_framework::DocumentType type) noexcept -> bool {
    using Type = editor_framework::DocumentType;
    switch (type) {
    case Type::Scene:
    case Type::Material:
    case Type::Blueprint:
    case Type::Prefab:
    case Type::Animation:
    case Type::Graph:
    case Type::Timeline:
        return true;
    }
    return false;
}

[[nodiscard]] auto IsValidCamera(const ViewportCameraState& camera) noexcept -> bool {
    const auto finite3 = [](const auto& value) {
        return std::isfinite(value.x) && std::isfinite(value.y) && std::isfinite(value.z);
    };
    return finite3(camera.position) && std::isfinite(camera.yawRadians) &&
           std::isfinite(camera.pitchRadians) && std::isfinite(camera.horizontalFovRadians) &&
           std::isfinite(camera.nearPlane) && std::isfinite(camera.farPlane) &&
           camera.horizontalFovRadians > 0.0F && camera.nearPlane > 0.0F &&
           camera.farPlane > camera.nearPlane;
}

[[nodiscard]] auto ValidateInput(const ProductFrameInput& input) -> Result<void> {
    if (input.frameSerial == 0 || input.activeDocumentName.empty() ||
        input.activeToolName.empty() || !IsValidDocumentType(input.activeDocumentType) ||
        !IsValidCamera(input.viewportCamera)) {
        return Result<void>::Err(
            ErrorCode::InvalidData,
            "Editor product frame requires a serial, document, tool, and valid camera",
            ErrorSubsystem::Editor);
    }
    if (input.viewportSize.has_value() &&
        (input.viewportSize->width == 0 || input.viewportSize->height == 0)) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "Editor product frame viewport extent must be positive",
                                 ErrorSubsystem::Editor);
    }
    switch (input.viewportDiagnostic) {
    case ViewportPreviewDiagnosticState::Ready:
        if (!input.viewportDiagnosticMessage.empty()) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "Ready Editor viewport cannot carry a failure diagnostic",
                                     ErrorSubsystem::Editor);
        }
        break;
    case ViewportPreviewDiagnosticState::DeviceLost:
        if (input.viewportDiagnosticMessage.empty()) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "Unavailable Editor viewport requires a diagnostic",
                                     ErrorSubsystem::Editor);
        }
        break;
    default:
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "Editor product frame viewport state is unsupported",
                                 ErrorSubsystem::Editor);
    }

    std::unordered_set<core::SceneEntityId, core::SceneEntityIdHash> selected;
    for (const auto id : input.selectedEntities) {
        if (id.IsNull() || !selected.insert(id).second) {
            return Result<void>::Err(
                ErrorCode::InvalidData,
                "Editor product frame selection requires unique stable entity IDs",
                ErrorSubsystem::Editor);
        }
    }
    if (input.primarySelection.has_value() != !input.selectedEntities.empty() ||
        (input.primarySelection.has_value() && !selected.contains(*input.primarySelection))) {
        return Result<void>::Err(
            ErrorCode::InvalidData,
            "Editor product frame primary selection must belong to the selection",
            ErrorSubsystem::Editor);
    }

    return Result<void>::Ok();
}

} // namespace

auto ProductFrameSnapshot::Capture(const ProductFrameInput& input) -> Result<ProductFrameSnapshot> {
    DUCT_TRY(ValidateInput(input));
    ProductFrameSnapshot snapshot;
    snapshot.frameSerial_ = input.frameSerial;
    snapshot.activeDocumentName_ = input.activeDocumentName;
    snapshot.activeDocumentType_ = input.activeDocumentType;
    snapshot.activeDocumentDirty_ = input.activeDocumentDirty;
    snapshot.selectedEntities_.assign(input.selectedEntities.begin(), input.selectedEntities.end());
    snapshot.primarySelection_ = input.primarySelection;
    snapshot.activeToolName_ = input.activeToolName;
    snapshot.viewportCamera_ = input.viewportCamera;
    snapshot.viewportSize_ = input.viewportSize;
    snapshot.viewportDiagnostic_ = input.viewportDiagnostic;
    snapshot.viewportDiagnosticMessage_ = input.viewportDiagnosticMessage;
    return Result<ProductFrameSnapshot>::Ok(std::move(snapshot));
}

auto ProductFrameSnapshot::View() const noexcept -> ProductFrameView {
    return ProductFrameView{
        .frameSerial = frameSerial_,
        .activeDocumentName = activeDocumentName_,
        .activeDocumentType = activeDocumentType_,
        .activeDocumentDirty = activeDocumentDirty_,
        .selectedEntities = selectedEntities_,
        .primarySelection = primarySelection_,
        .activeToolName = activeToolName_,
        .viewportCamera = viewportCamera_,
        .viewportSize = viewportSize_,
        .viewportDiagnostic = viewportDiagnostic_,
        .viewportDiagnosticMessage = viewportDiagnosticMessage_,
    };
}

auto CaptureProductFrameSnapshot(const DomainSession& domain) -> Result<ProductFrameSnapshot> {
    DUCT_TRY(domain.Validate());
    const auto* world = domain.SceneWorld();
    const auto* document = domain.Documents().GetActiveDocument();
    if (world == nullptr || document == nullptr || domain.FrameSerial() == 0) {
        return Result<ProductFrameSnapshot>::Err(
            ErrorCode::InvalidState,
            "Editor product frame projection requires live domain services",
            ErrorSubsystem::Editor);
    }

    const auto& selection = domain.EditContext().selection;
    std::vector<core::SceneEntityId> selected;
    selected.reserve(selection.selected.size());
    for (const auto entity : selection.selected) {
        const auto id = world->GetSceneId(entity);
        if (!id.has_value()) {
            return Result<ProductFrameSnapshot>::Err(
                ErrorCode::InvalidState,
                "Editor product frame projection found a stale selected entity",
                ErrorSubsystem::Editor);
        }
        selected.push_back(*id);
    }
    std::optional<core::SceneEntityId> primary;
    if (selection.primary.has_value()) {
        primary = world->GetSceneId(*selection.primary);
        if (!primary.has_value()) {
            return Result<ProductFrameSnapshot>::Err(
                ErrorCode::InvalidState,
                "Editor product frame projection found a stale primary entity",
                ErrorSubsystem::Editor);
        }
    }

    const auto& viewport = domain.Viewport();
    const auto& diagnostic = viewport.PreviewDiagnostic();
    return ProductFrameSnapshot::Capture(ProductFrameInput{
        .frameSerial = domain.FrameSerial(),
        .activeDocumentName = document->DisplayName(),
        .activeDocumentType = document->Type(),
        .activeDocumentDirty = document->IsDirty(),
        .selectedEntities = selected,
        .primarySelection = primary,
        .activeToolName = domain.Tools().ActiveToolName(),
        .viewportCamera = viewport.ActiveCamera(),
        .viewportSize = viewport.ActiveCameraSize(),
        .viewportDiagnostic = diagnostic.state,
        .viewportDiagnosticMessage = diagnostic.message,
    });
}

} // namespace duct::editor
