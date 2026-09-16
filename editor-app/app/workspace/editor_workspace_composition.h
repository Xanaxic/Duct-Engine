#pragma once

#include "editor_pane_context.h"
#include "editor_pane_registry.h"
#include "editor_workspace_accepted_state.h"
#include "editor_workspace_feedback.h"
#include "editor_workspace_geometry.h"
#include "editor_workspace_intent.h"

#include <cstdint>
#include <span>
#include <vector>

namespace duct::dgui {
class Frame;
struct InputState;
} // namespace duct::dgui

namespace duct::editor::workspace {

struct FrameDesc {
    const FrozenPaneRegistry& paneRegistry;
    const AcceptedState& acceptedState;
    const Geometry& geometry;
    std::span<const NodeId> roots;
    dgui::Frame& frame;
    /// Frame-resolved UI input snapshot. The composite root resolves it once per frame so every
    /// composed host (primary and floating) consumes the same state.
    const dgui::InputState& input;
    FeedbackView feedback;
    HostId host = HostId::Primary();
    HostId pointerHost = HostId::Primary();
    std::uint64_t revision = 0;
    std::uint64_t geometryGeneration = 0;
    float frameDeltaSeconds = 0.0F;
    SizeTier sizeTier = SizeTier::UsableMinimum;
    ui_runtime::LayoutScale uiScale;
    bool interactionEnabled = true;
    bool productShell = false;
    std::optional<PaneStableKey> focusedPane{};
};

struct FrameResult {
    std::vector<Intent> intents;
};

[[nodiscard]] auto ComposeFrame(const FrameDesc& desc) -> Result<FrameResult>;

} // namespace duct::editor::workspace
