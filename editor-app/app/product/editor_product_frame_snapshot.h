#pragma once

#include "editor-app/app/workbench/viewport/editor_viewport_camera.h"
#include "editor-app/app/workbench/viewport/editor_viewport_controller.h"
#include "engine/core/error/result.h"
#include "engine/core/identity/scene_entity_id.h"
#include "engine/ui/editor_framework/editor_document_types.h"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace duct::editor {

class DomainSession;

[[nodiscard]] auto FallbackEntityLabel(core::SceneEntityId id) -> std::string;

struct ProductFrameInput {
    std::uint64_t frameSerial = 0;
    std::string_view activeDocumentName{};
    editor_framework::DocumentType activeDocumentType = editor_framework::DocumentType::Scene;
    bool activeDocumentDirty = false;
    std::span<const core::SceneEntityId> selectedEntities{};
    std::optional<core::SceneEntityId> primarySelection{};
    std::string_view activeToolName{};
    ViewportCameraState viewportCamera{};
    std::optional<ViewportSize> viewportSize{};
    ViewportPreviewDiagnosticState viewportDiagnostic = ViewportPreviewDiagnosticState::Ready;
    std::string_view viewportDiagnosticMessage{};
};

struct ProductFrameView {
    std::uint64_t frameSerial = 0;
    std::string_view activeDocumentName{};
    editor_framework::DocumentType activeDocumentType = editor_framework::DocumentType::Scene;
    bool activeDocumentDirty = false;
    std::span<const core::SceneEntityId> selectedEntities{};
    std::optional<core::SceneEntityId> primarySelection{};
    std::string_view activeToolName{};
    ViewportCameraState viewportCamera{};
    std::optional<ViewportSize> viewportSize{};
    ViewportPreviewDiagnosticState viewportDiagnostic = ViewportPreviewDiagnosticState::Ready;
    std::string_view viewportDiagnosticMessage{};
};

// Owns every string and array referenced by ProductFrameView. Returned
// views remain valid until the snapshot is moved or destroyed.
class ProductFrameSnapshot final {
  public:
    [[nodiscard]] static auto Capture(const ProductFrameInput& input)
        -> Result<ProductFrameSnapshot>;

    ProductFrameSnapshot(const ProductFrameSnapshot&) = delete;
    auto operator=(const ProductFrameSnapshot&) -> ProductFrameSnapshot& = delete;
    ProductFrameSnapshot(ProductFrameSnapshot&&) noexcept = default;
    auto operator=(ProductFrameSnapshot&&) noexcept -> ProductFrameSnapshot& = default;

    [[nodiscard]] auto View() const noexcept -> ProductFrameView;

  private:
    ProductFrameSnapshot() = default;

    std::uint64_t frameSerial_ = 0;
    std::string activeDocumentName_;
    editor_framework::DocumentType activeDocumentType_ = editor_framework::DocumentType::Scene;
    bool activeDocumentDirty_ = false;
    std::vector<core::SceneEntityId> selectedEntities_;
    std::optional<core::SceneEntityId> primarySelection_;
    std::string activeToolName_;
    ViewportCameraState viewportCamera_{};
    std::optional<ViewportSize> viewportSize_;
    ViewportPreviewDiagnosticState viewportDiagnostic_ = ViewportPreviewDiagnosticState::Ready;
    std::string viewportDiagnosticMessage_;
};

[[nodiscard]] auto CaptureProductFrameSnapshot(const DomainSession& domain)
    -> Result<ProductFrameSnapshot>;

} // namespace duct::editor
