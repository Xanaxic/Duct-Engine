#pragma once

#include "editor-app/app/product/composition/editor_product_layout.h"
#include "editor-app/app/workspace/editor_workspace_composition.h"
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
class IManagedWindowPlatform;

struct FloatingToolWindowRuntime {
    workspace::FloatingWindowId window{};
    dgui::PlatformViewportId viewport{};
    std::optional<platform::WindowId> platformWindow{};
    std::optional<workspace::LogicalRect> contentRect{};
};

// Created by ProductSurface for the current Draw. Floating compose appends into the same
// instance so primary and floating hosts share move-before-release ordering.
struct WorkspaceIntentAccumulator {
    std::vector<workspace::Intent> intents;
    std::optional<workspace::MovePaneTabIntent> paneTabMove;
    std::optional<workspace::ReleasePaneTabIntent> paneTabRelease;
    std::optional<workspace::MovePaneGroupDragIntent> paneGroupMove;
    std::optional<workspace::ReleasePaneGroupDragIntent> paneGroupRelease;

    void Absorb(workspace::FrameResult result);
    [[nodiscard]] auto Finish() -> std::vector<workspace::Intent>;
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

    [[nodiscard]] auto ResolvePointerHost(dgui::PlatformViewportId pointerViewport) const
        -> workspace::HostId;

    [[nodiscard]] auto Find(workspace::FloatingWindowId window) -> FloatingToolWindowRuntime*;
    [[nodiscard]] auto Find(workspace::FloatingWindowId window) const
        -> const FloatingToolWindowRuntime*;

    [[nodiscard]] auto Compose(const workspace::FloatingRoot& acceptedRoot,
                               FloatingToolWindowFrame& frame) -> Result<void>;

    [[nodiscard]] static auto
    FilterLivePlacements(std::span<const workspace::FloatingRoot> acceptedRoots,
                         std::span<const workspace::FloatingWindowPlacement> pending)
        -> std::vector<workspace::FloatingWindowPlacement>;

  private:
    std::vector<FloatingToolWindowRuntime> runtimes_{};
};

} // namespace duct::editor
