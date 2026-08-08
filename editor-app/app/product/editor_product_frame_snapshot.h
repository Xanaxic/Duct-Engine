#pragma once

#include "editor-app/app/workbench/viewport/editor_viewport_camera.h"
#include "editor-app/app/workbench/viewport/editor_viewport_controller.h"
#include "editor-app/app/workspace/editor_ids.h"
#include "editor-app/app/workspace/editor_pane_catalog.h"

#include "engine/core/error/result.h"
#include "engine/core/identity/scene_entity_id.h"
#include "engine/ui/editor_framework/editor_document_types.h"

#include <compare>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace duct::editor {

class EditorDomainSession;

// Process-local key for one projected interactive item. It is not persistent
// identity; dispatchers map it back to durable domain addresses for one frame.
class EditorUiKey final {
  public:
    constexpr EditorUiKey() noexcept = default;
    explicit constexpr EditorUiKey(std::uint64_t value) noexcept : value_(value) {}

    [[nodiscard]] constexpr auto IsValid() const noexcept -> bool { return value_ != 0; }
    [[nodiscard]] constexpr auto Value() const noexcept -> std::uint64_t { return value_; }
    friend constexpr auto operator<=>(EditorUiKey, EditorUiKey) noexcept = default;

  private:
    std::uint64_t value_ = 0;
};

enum class EditorProductPaneAvailability : std::uint8_t {
    Ready,
    Unavailable,
};

struct EditorProductPaneFrameInput {
    EditorUiKey uiKey;
    EditorPaneInstanceId pane;
    EditorPaneKind kind = EditorPaneKind::Toolbox;
    EditorProductPaneAvailability availability = EditorProductPaneAvailability::Ready;
    std::string_view unavailableReason{};
};

struct EditorProductFrameInput {
    std::uint64_t frameSerial = 0;
    std::string_view activeDocumentName{};
    editor_framework::EditorDocumentType activeDocumentType =
        editor_framework::EditorDocumentType::Scene;
    bool activeDocumentDirty = false;
    std::span<const core::SceneEntityId> selectedEntities{};
    std::optional<core::SceneEntityId> primarySelection{};
    std::string_view activeToolName{};
    EditorViewportCameraState viewportCamera{};
    std::optional<EditorViewportSize> viewportSize{};
    EditorViewportPreviewDiagnosticState viewportDiagnostic =
        EditorViewportPreviewDiagnosticState::Ready;
    std::string_view viewportDiagnosticMessage{};
    std::span<const EditorProductPaneFrameInput> panes{};
};

struct EditorProductPaneFrameView {
    EditorUiKey uiKey;
    EditorPaneInstanceId pane;
    EditorPaneKind kind = EditorPaneKind::Toolbox;
    EditorProductPaneAvailability availability = EditorProductPaneAvailability::Ready;
    std::string_view unavailableReason{};
};

struct EditorProductFrameView {
    std::uint64_t frameSerial = 0;
    std::string_view activeDocumentName{};
    editor_framework::EditorDocumentType activeDocumentType =
        editor_framework::EditorDocumentType::Scene;
    bool activeDocumentDirty = false;
    std::span<const core::SceneEntityId> selectedEntities{};
    std::optional<core::SceneEntityId> primarySelection{};
    std::string_view activeToolName{};
    EditorViewportCameraState viewportCamera{};
    std::optional<EditorViewportSize> viewportSize{};
    EditorViewportPreviewDiagnosticState viewportDiagnostic =
        EditorViewportPreviewDiagnosticState::Ready;
    std::string_view viewportDiagnosticMessage{};
    std::span<const EditorProductPaneFrameView> panes{};
};

// Owns every string and array referenced by EditorProductFrameView. Returned
// views remain valid until the snapshot is moved or destroyed.
class EditorProductFrameSnapshot final {
  public:
    [[nodiscard]] static auto Capture(const EditorProductFrameInput& input)
        -> Result<EditorProductFrameSnapshot>;

    EditorProductFrameSnapshot(const EditorProductFrameSnapshot&) = delete;
    auto operator=(const EditorProductFrameSnapshot&) -> EditorProductFrameSnapshot& = delete;
    EditorProductFrameSnapshot(EditorProductFrameSnapshot&&) noexcept = default;
    auto operator=(EditorProductFrameSnapshot&&) noexcept -> EditorProductFrameSnapshot& = default;

    [[nodiscard]] auto View() const noexcept -> EditorProductFrameView;

  private:
    struct PaneStorage {
        EditorUiKey uiKey;
        EditorPaneInstanceId pane;
        EditorPaneKind kind = EditorPaneKind::Toolbox;
        EditorProductPaneAvailability availability = EditorProductPaneAvailability::Ready;
        std::string unavailableReason;
    };

    EditorProductFrameSnapshot() = default;
    void RebuildPaneViews();

    std::uint64_t frameSerial_ = 0;
    std::string activeDocumentName_;
    editor_framework::EditorDocumentType activeDocumentType_ =
        editor_framework::EditorDocumentType::Scene;
    bool activeDocumentDirty_ = false;
    std::vector<core::SceneEntityId> selectedEntities_;
    std::optional<core::SceneEntityId> primarySelection_;
    std::string activeToolName_;
    EditorViewportCameraState viewportCamera_{};
    std::optional<EditorViewportSize> viewportSize_;
    EditorViewportPreviewDiagnosticState viewportDiagnostic_ =
        EditorViewportPreviewDiagnosticState::Ready;
    std::string viewportDiagnosticMessage_;
    std::vector<PaneStorage> paneStorage_;
    std::vector<EditorProductPaneFrameView> paneViews_;
};

[[nodiscard]] auto
CaptureEditorProductFrameSnapshot(const EditorDomainSession& domain,
                                  std::span<const EditorProductPaneFrameInput> panes = {})
    -> Result<EditorProductFrameSnapshot>;

} // namespace duct::editor

template <> struct std::hash<duct::editor::EditorUiKey> {
    [[nodiscard]] auto operator()(duct::editor::EditorUiKey key) const noexcept -> std::size_t {
        return std::hash<std::uint64_t>{}(key.Value());
    }
};
