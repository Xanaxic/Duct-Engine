#pragma once

#include "editor-app/app/workbench/viewport/editor_viewport_camera.h"
#include "editor-app/app/workbench/viewport/editor_viewport_state.h"

#include "engine/core/error/result.h"
#include "engine/core/math/geometry.h"
#include "engine/platform/window_id.h"
#include "engine/rendering/overlays/analytic_grid_overlay.h"
#include "engine/rendering/overlays/editor_selection_outline.h"
#include "engine/rendering/render_runtime/render_runtime_pipeline_registry.h"
#include "engine/rendering/render_runtime/render_view_request.h"
#include "engine/rendering/rhi/rhi_types.h"
#include "engine/ui/editor_surfaces/editor_scene_viewport_pane_surface.h"
#include "engine/ui/ui_theme/ui_theme.h"

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

namespace duct::render_runtime {
class Instance;
} // namespace duct::render_runtime

namespace duct::editor {

enum class ViewportPreviewDiagnosticState : std::uint8_t {
    Ready,
    DeviceLost,
};

struct PreviewEnvironmentUse {
    render::OutputId output;
    core::AssetId asset;
    std::uint64_t deviceGeneration = 0;
};

struct ViewportPreviewDiagnostic {
    ViewportPreviewDiagnosticState state = ViewportPreviewDiagnosticState::Ready;
    std::string message;
    bool previewEnvironmentInvalidated = false;
    bool rebuildDeferred = false;
    std::optional<PreviewEnvironmentUse> lastSubmittedEnvironment;
};

struct ViewportPaneObservation {
    platform::WindowId window;
    scene_viewport::PaneGeometry geometry{};
    ViewportSize renderSize{};
};

class ViewportController {
  public:
    [[nodiscard]] static auto BuildScenePreviewCreateOptions() noexcept
        -> render_runtime::CreateOptions;

    [[nodiscard]] static auto BuildPreviewEnvironmentOverride() noexcept
        -> render_runtime::EnvironmentOverride;

    [[nodiscard]] static auto BuildPreviewClearColor() noexcept -> rhi::ClearColor;

    [[nodiscard]] auto ActiveCamera() const noexcept -> const ViewportCameraState&;
    [[nodiscard]] auto Camera(std::size_t slot) const noexcept -> const ViewportCameraState&;
    [[nodiscard]] auto SetCamera(std::size_t slot, ViewportCameraState camera) -> Result<void>;
    [[nodiscard]] auto State() const noexcept -> const ViewportWorkspaceState& { return state_; }
    [[nodiscard]] auto RestoreState(const ViewportWorkspaceState& state) -> Result<void>;
    [[nodiscard]] auto PersistenceDirty() const noexcept -> bool {
        return state_ != persistedState_;
    }
    void AcknowledgePersistenceWrite() noexcept { persistedState_ = state_; }
    [[nodiscard]] auto SetLayout(scene_viewport::LayoutMode mode) -> Result<void>;
    [[nodiscard]] auto SplitRatios() const noexcept -> scene_viewport::SplitRatios;
    [[nodiscard]] auto SplitterGesture() const noexcept
        -> const std::optional<scene_viewport::SplitterGesture>& {
        return splitterGesture_;
    }
    [[nodiscard]] auto ResizeSplitter(const scene_viewport::ResizeSplitterIntent& intent)
        -> Result<void>;
    void CancelSplitter() noexcept { splitterGesture_.reset(); }
    [[nodiscard]] auto SetProjection(std::size_t slot, ViewportProjection projection)
        -> Result<void>;
    [[nodiscard]] auto SetRenderMode(std::size_t slot, ViewportRenderMode mode) -> Result<void>;
    [[nodiscard]] auto Activate(std::size_t slot) -> Result<void>;
    void FreezeActiveSlot(bool frozen) noexcept { activeSlotFrozen_ = frozen; }
    void SetPrimaryOnly(bool enabled) noexcept;
    [[nodiscard]] auto SlotGeneration(std::size_t slot) const noexcept -> std::uint64_t {
        return slotGenerations_[slot];
    }
    [[nodiscard]] auto PrimaryOnly() const noexcept -> bool { return primaryOnly_; }
    [[nodiscard]] auto SetIndirectLightingView(std::size_t slot, bool playWorld,
                                               render::IndirectLightingView view) -> Result<void>;
    [[nodiscard]] auto IndirectLightingView(std::size_t slot, bool playWorld) const noexcept
        -> render::IndirectLightingView;
    [[nodiscard]] auto GridVisible(std::size_t slot) const noexcept -> bool;
    void SetGridVisible(std::size_t slot, bool visible) noexcept;
    [[nodiscard]] auto BoundsVisible(std::size_t slot) const noexcept -> bool;
    void SetBoundsVisible(std::size_t slot, bool visible) noexcept;
    [[nodiscard]] auto VolumeBoundsVisible(std::size_t slot) const noexcept -> bool;
    void SetVolumeBoundsVisible(std::size_t slot, bool visible) noexcept;
    [[nodiscard]] auto IconsVisible(std::size_t slot) const noexcept -> bool;
    void SetIconsVisible(std::size_t slot, bool visible) noexcept;
    [[nodiscard]] auto ReflectionProbesVisible(std::size_t slot) const noexcept -> bool;
    void SetReflectionProbesVisible(std::size_t slot, bool visible) noexcept;
    [[nodiscard]] auto IrradianceVolumesVisible(std::size_t slot) const noexcept -> bool;
    void SetIrradianceVolumesVisible(std::size_t slot, bool visible) noexcept;
    [[nodiscard]] auto DisplayActiveSlot() const noexcept -> std::size_t {
        return primaryOnly_ ? 0 : state_.activeSlot;
    }
    [[nodiscard]] auto DisplayState() const noexcept -> ViewportWorkspaceState;
    [[nodiscard]] auto ViewCount() const noexcept -> std::size_t;
    [[nodiscard]] static auto OutputId(std::size_t slot) -> render::OutputId;

    [[nodiscard]] auto ActiveCameraSize() const noexcept -> const std::optional<ViewportSize>&;
    [[nodiscard]] auto ActivePane() const noexcept -> const std::optional<ViewportPaneObservation>&;
    [[nodiscard]] auto Pane(std::size_t slot) const noexcept
        -> const std::optional<ViewportPaneObservation>&;

    [[nodiscard]] static auto MakeRenderSize(float logicalWidth, float logicalHeight,
                                             float dpiScale) -> Result<ViewportSize>;
    [[nodiscard]] auto BuildCameraView(std::size_t slot, const ViewportSize& renderSize) const
        -> Result<scene::CameraView>;

    void BeginViewportLayoutFrame() noexcept;
    void ClearPaneHover() noexcept;
    [[nodiscard]] auto ActivePaneHovered() const noexcept -> bool;
    [[nodiscard]] auto ObserveViewportPane(std::size_t slot, platform::WindowId window,
                                           const scene_viewport::PaneGeometry& geometry)
        -> Result<void>;

    [[nodiscard]] auto RenderSize(std::size_t slot, std::uint32_t fallbackWidth,
                                  std::uint32_t fallbackHeight) -> Result<ViewportSize>;

    [[nodiscard]] auto BuildActiveCameraView() const -> Result<scene::CameraView>;

    [[nodiscard]] auto BuildAnalyticGridOverlayConfig(std::size_t slot,
                                                      const ui_theme::RuntimeStore& theme) const
        -> Result<render_overlays::AnalyticGridConfig>;
    [[nodiscard]] auto BuildViewShading(std::size_t slot, const ui_theme::RuntimeStore& theme,
                                        bool wireframeSupported, bool playWorld = false) const
        -> Result<render_runtime::ViewShading>;
    [[nodiscard]] auto ConstructionPlane(std::size_t slot) const noexcept -> math::Plane;
    [[nodiscard]] auto BuildSelectionOutlineConfig(const ui_theme::RuntimeStore& theme) const
        -> Result<render_overlays::EditorSelectionOutlineConfig>;

    void RecordPreviewDeviceLost(std::string_view message);
    void RecordSubmittedPreviewEnvironment(const PreviewEnvironmentUse& use);
    void ClearPreviewDiagnostic() noexcept;
    [[nodiscard]] auto PreviewDiagnostic() const noexcept -> const ViewportPreviewDiagnostic&;

  private:
    void InvalidateRemovedSlots(std::size_t previousCount) noexcept;
    struct ViewState {
        std::optional<ViewportSize> lastValidCameraSize;
        std::optional<ViewportSize> currentFrameRenderSize;
        std::optional<ViewportPaneObservation> pane;
        bool hovered = false;
        bool iconsVisible = true;
        bool boundsVisible = false;
        bool volumeBoundsVisible = true;
        bool reflectionProbesVisible = true;
        bool irradianceVolumesVisible = true;
        render::IndirectLightingView indirectLightingView = render::IndirectLightingView::Normal;
        render::IndirectLightingView playIndirectLightingView =
            render::IndirectLightingView::Normal;
        render_overlays::AnalyticGridConfig gridConfig{};
    };
    ViewportWorkspaceState state_{};
    ViewportWorkspaceState persistedState_{};
    bool activeSlotFrozen_ = false;
    bool primaryOnly_ = false;
    std::optional<scene_viewport::SplitterGesture> splitterGesture_{};
    std::array<ViewState, kViewportSlotCount> views_{};
    std::array<std::uint64_t, kViewportSlotCount> slotGenerations_{};
    ViewportPreviewDiagnostic previewDiagnostic_{};
};

} // namespace duct::editor
