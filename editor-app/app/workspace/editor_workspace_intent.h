#pragma once

#include "editor_pane_identity.h"
#include "editor_workspace_geometry.h"
#include "editor_workspace_state.h"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <variant>

namespace duct::editor::workspace {

enum class HostKind : std::uint8_t {
    Primary,
    Floating,
    Outside,
};

struct HostId {
    HostKind kind = HostKind::Primary;
    FloatingWindowId floatingWindow{};

    [[nodiscard]] static constexpr auto Primary() noexcept -> HostId {
        return {.kind = HostKind::Primary};
    }
    [[nodiscard]] static constexpr auto Floating(FloatingWindowId window) noexcept -> HostId {
        return {.kind = HostKind::Floating, .floatingWindow = window};
    }
    [[nodiscard]] static constexpr auto Outside() noexcept -> HostId {
        return {.kind = HostKind::Outside};
    }
    friend constexpr auto operator==(const HostId&, const HostId&) noexcept -> bool = default;
};

struct ActivatePaneTabIntent {
    NodeId paneGroup;
    PaneStableKey pane;
    std::uint64_t baseRevision = 0;
};

struct ClosePaneIntent {
    PaneStableKey pane;
    std::uint64_t baseRevision = 0;
    std::uint64_t geometryGeneration = 0;
    SizeTier sizeTier = SizeTier::UsableMinimum;
};

struct ShowPaneIntent {
    PaneStableKey pane;
    std::uint64_t baseRevision = 0;
    std::uint64_t geometryGeneration = 0;
    SizeTier sizeTier = SizeTier::UsableMinimum;
};

struct ResetLayoutIntent {
    std::uint64_t baseRevision = 0;
    std::uint64_t geometryGeneration = 0;
    SizeTier sizeTier = SizeTier::UsableMinimum;
};

struct TreeSplitterTarget {
    NodeId splitNode;
};

struct ShellSplitterTarget {
    ShellSplitter splitter = ShellSplitter::RightSide;
};

using ResizeTarget = std::variant<TreeSplitterTarget, ShellSplitterTarget>;

struct PressResizeIntent {
    ResizeTarget target;
    LogicalPoint pointer;
    std::uint64_t baseRevision = 0;
    std::uint64_t geometryGeneration = 0;
    SizeTier sizeTier = SizeTier::UsableMinimum;
};

struct MoveResizeIntent {
    LogicalPoint pointer;
    std::uint64_t acceptedRevision = 0;
    std::uint64_t geometryGeneration = 0;
};

struct ReleaseResizeIntent {
    std::uint64_t acceptedRevision = 0;
};

struct PressPaneTabIntent {
    PaneStableKey pane;
    NodeId sourcePaneGroup;
    LogicalPoint pointer;
    float dragThreshold = 0.0F;
    std::uint64_t baseRevision = 0;
};

struct MovePaneTabIntent {
    LogicalPoint pointer{};
    HostId pointerHost{};
    std::optional<std::size_t> destinationIndex{};
    std::optional<NodeId> destinationPaneGroup{};
    std::uint64_t acceptedRevision = 0;
};

struct ReleasePaneTabIntent {
    bool releasedOverSourceTab = false;
    LogicalPoint pointer{};
    HostId pointerHost{};
    std::uint64_t baseRevision = 0;
};

struct PressBottomStripSpanGripIntent {
    LogicalPoint pointer;
    float dragThreshold = 0.0F;
    std::uint64_t baseRevision = 0;
};

struct MoveBottomStripSpanGripIntent {
    LogicalPoint pointer;
    std::uint64_t acceptedRevision = 0;
    float frameDeltaSeconds = 0.0F;
};

struct ReleaseBottomStripSpanGripIntent {
    std::uint64_t baseRevision = 0;
};

struct PressPaneGroupDragIntent {
    NodeId sourcePaneGroup;
    LogicalPoint pointer;
    float dragThreshold = 0.0F;
    std::uint64_t baseRevision = 0;
};

struct MovePaneGroupDragIntent {
    LogicalPoint pointer{};
    HostId pointerHost{};
    std::optional<std::size_t> destinationIndex{};
    std::optional<NodeId> destinationPaneGroup{};
    std::uint64_t acceptedRevision = 0;
};

struct ReleasePaneGroupDragIntent {
    LogicalPoint pointer{};
    HostId pointerHost{};
    std::uint64_t baseRevision = 0;
};

struct CloseFloatingWindowIntent {
    FloatingWindowId window;
    std::uint64_t baseRevision = 0;
};

struct SetContextDeckExpandedIntent {
    bool expanded = false;
    std::uint64_t baseRevision = 0;
    std::uint64_t geometryGeneration = 0;
    SizeTier sizeTier = SizeTier::UsableMinimum;
};

struct SetBottomStripCollapsedIntent {
    bool collapsed = false;
    std::uint64_t baseRevision = 0;
    std::uint64_t geometryGeneration = 0;
    SizeTier sizeTier = SizeTier::UsableMinimum;
};

using Intent =
    std::variant<ActivatePaneTabIntent, ClosePaneIntent, ShowPaneIntent, ResetLayoutIntent,
                 PressResizeIntent, MoveResizeIntent, ReleaseResizeIntent, PressPaneTabIntent,
                 MovePaneTabIntent, ReleasePaneTabIntent, PressBottomStripSpanGripIntent,
                 MoveBottomStripSpanGripIntent, ReleaseBottomStripSpanGripIntent,
                 PressPaneGroupDragIntent, MovePaneGroupDragIntent, ReleasePaneGroupDragIntent,
                 CloseFloatingWindowIntent, SetContextDeckExpandedIntent,
                 SetBottomStripCollapsedIntent>;

template <typename> inline constexpr bool kUnhandledIntent = false;

} // namespace duct::editor::workspace
