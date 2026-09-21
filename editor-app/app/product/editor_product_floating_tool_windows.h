#pragma once

#include "editor-app/app/product/composition/editor_product_layout.h"
#include "editor-app/app/product/composition/editor_workspace_intent_accumulator.h"
#include "editor-app/app/workspace/editor_workspace_session.h"

#include "engine/core/error/result.h"
#include "engine/platform/window_id.h"
#include "engine/ui/dgui/dgui_platform_viewport.h"
#include "engine/ui/ui_runtime/ui_scale_environment.h"

#include <optional>
#include <span>
#include <vector>

namespace duct::dgui {
class Frame;
struct InputState;
} // namespace duct::dgui

namespace duct::editor {

class ChromeController;
class InputSession;
class IManagedWindowPlatform;

struct FloatingToolWindowRuntime {
    workspace::FloatingWindowId window{};
    dgui::PlatformViewportId viewport{};
    std::optional<platform::WindowId> platformWindow{};
    std::optional<workspace::LogicalRect> contentRect{};
    std::optional<workspace::LogicalRect> contentWorkArea{};
    std::optional<workspace::LogicalRect> placementRequest{};
    bool placementSubmitted = false;
};

struct FloatingToolWindowFrame {
    dgui::Frame& frame;
    ChromeController& chrome;
    IManagedWindowPlatform& managedWindows;
    const FrozenPaneRegistry& paneRegistry;
    workspace::Session& workspaceSession;
    const ProductLayout& productLayout;
    const dgui::InputState& input;
    ui_runtime::LayoutScale uiScale;
    float paneTabHeight = 0.0F;
    float frameDeltaSeconds = 0.0F;
    bool interactionEnabled = false;
    std::uint64_t geometryGeneration = 0;
    workspace::AcceptedState& presentation;
    workspace::Geometry& geometry;
    std::vector<workspace::FloatingWindowPlacement>& placements;
    std::vector<dgui::PlatformViewportId>& maximizeRequests;
    WorkspaceIntentAccumulator& workspaceIntents;
    workspace::HostId& pointerHost;
    const InputSession* inputSession = nullptr;
};

[[nodiscard]] auto SolvePresentationGeometry(const workspace::AcceptedState& state,
                                             const FrozenPaneRegistry& paneRegistry,
                                             const ProductLayout& productLayout,
                                             ui_runtime::LayoutScale uiScale, float paneTabHeight)
    -> Result<workspace::Geometry>;

// Owns the process-local floating Tool Window runtimes: reconcile against accepted Workspace
// roots, Chrome register/unregister, pointer-host mapping, placement writeback filtering, and
// per-root host/chrome/content compose. Native window create/destroy stays with DGUI / backend /
// Application.
class FloatingToolWindows {
  public:
    [[nodiscard]] auto Reconcile(std::span<const workspace::FloatingRoot> acceptedRoots,
                                 ChromeController& chrome) -> Result<void>;

    void ApplyRuntimeGeometry(workspace::AcceptedState& state) const;
    void ObserveHostBounds(workspace::Geometry& geometry) const;
    void RequestPlacements(std::span<const workspace::FloatingRoot> before,
                           std::span<const workspace::FloatingRoot> after);

    [[nodiscard]] auto ResolvePointerHost(dgui::PlatformViewportId pointerViewport) const
        -> workspace::HostId;

    [[nodiscard]] auto Find(workspace::FloatingWindowId window) -> FloatingToolWindowRuntime*;
    [[nodiscard]] auto Find(workspace::FloatingWindowId window) const
        -> const FloatingToolWindowRuntime*;

    [[nodiscard]] auto Compose(const workspace::FloatingRoot& acceptedRoot,
                               FloatingToolWindowFrame& frame) -> Result<void>;

    [[nodiscard]] auto
    FilterLivePlacements(std::span<const workspace::FloatingRoot> acceptedRoots,
                         std::span<const workspace::FloatingWindowPlacement> pending) const
        -> std::vector<workspace::FloatingWindowPlacement>;

  private:
    std::vector<FloatingToolWindowRuntime> runtimes_{};
};

} // namespace duct::editor
