#pragma once

#include "engine/core/error/result.h"
#include "engine/ui/dgui/dgui_context.h"
#include "engine/ui/dgui/dgui_platform_viewport.h"

#include <compare>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <limits>
#include <optional>
#include <variant>
#include <vector>

namespace duct::dgui {

struct DockHostId {
    constexpr DockHostId() noexcept = default;
    explicit constexpr DockHostId(std::uint64_t value) noexcept : value_(value) {}

    [[nodiscard]] constexpr auto IsValid() const noexcept -> bool { return value_ != 0; }
    [[nodiscard]] constexpr auto Value() const noexcept -> std::uint64_t { return value_; }
    friend constexpr auto operator<=>(DockHostId, DockHostId) noexcept = default;

  private:
    std::uint64_t value_ = 0;
};

struct DockPaneId {
    constexpr DockPaneId() noexcept = default;
    explicit constexpr DockPaneId(std::uint64_t value) noexcept : value_(value) {}

    [[nodiscard]] constexpr auto IsValid() const noexcept -> bool { return value_ != 0; }
    [[nodiscard]] constexpr auto Value() const noexcept -> std::uint64_t { return value_; }
    friend constexpr auto operator<=>(DockPaneId, DockPaneId) noexcept = default;

  private:
    std::uint64_t value_ = 0;
};

struct DockSemanticNodeId {
    constexpr DockSemanticNodeId() noexcept = default;
    explicit constexpr DockSemanticNodeId(std::uint64_t value) noexcept : value_(value) {}

    [[nodiscard]] constexpr auto IsValid() const noexcept -> bool { return value_ != 0; }
    [[nodiscard]] constexpr auto Value() const noexcept -> std::uint64_t { return value_; }
    friend constexpr auto operator<=>(DockSemanticNodeId,
                                      DockSemanticNodeId) noexcept = default;

  private:
    std::uint64_t value_ = 0;
};

enum class DockSplitAxis : std::uint8_t {
    Horizontal,
    Vertical,
};

struct DockLeafNode {
    std::vector<DockPaneId> tabs{};
    std::optional<DockPaneId> activeTab{};
    bool persistent = false;
};

struct DockSplitNode {
    DockSplitAxis axis = DockSplitAxis::Horizontal;
    DockSemanticNodeId firstChild;
    DockSemanticNodeId secondChild;
    float splitRatio = 0.5F;
};

using DockSemanticNodeContent = std::variant<DockLeafNode, DockSplitNode>;

struct DockSemanticNode {
    DockSemanticNodeId id;
    DockSemanticNodeContent content;
    Rect rect{};
};

struct DockPaneTopology {
    DockPaneId id;
    std::optional<DockSemanticNodeId> semanticNode;
    bool docked = false;
    bool rawFloating = false;
};

struct DockTopologySnapshot {
    DockHostId host;
    std::optional<DockSemanticNodeId> root{};
    std::vector<DockSemanticNode> nodes{};
    std::vector<DockPaneTopology> panes{};
};

enum class DockHostClassification : std::uint8_t {
    Populated,
    Empty,
};

enum class DockTopologyEventKind : std::uint8_t {
    PaneTabReordered,
    PaneDocked,
    PaneUndocked,
    PaneBecameRawFloating,
    DockNodeCollapsed,
    ActiveTabChanged,
    HostBecameEmpty,
};

inline constexpr std::size_t kInvalidDockTabIndex = std::numeric_limits<std::size_t>::max();

struct DockTopologyEvent {
    DockTopologyEventKind kind = DockTopologyEventKind::PaneTabReordered;
    DockHostId host;
    std::optional<DockPaneId> pane;
    std::optional<DockSemanticNodeId> previousNode;
    std::optional<DockSemanticNodeId> currentNode;
    std::size_t previousTabIndex = kInvalidDockTabIndex;
    std::size_t currentTabIndex = kInvalidDockTabIndex;
};

struct DockTopologyMutation {
    DockTopologySnapshot next;
    std::vector<DockTopologyEvent> events;
};

struct DockTabInsertion {
    std::size_t tabIndex = 0;
};

enum class DockSplitPlacement : std::uint8_t {
    Before,
    After,
};

struct DockSplitInsertion {
    DockSemanticNodeId paneNode;
    DockSemanticNodeId splitNode;
    DockSplitAxis axis = DockSplitAxis::Horizontal;
    DockSplitPlacement placement = DockSplitPlacement::Before;
    float paneRatio = 0.5F;
};

using DockPaneInsertionPlacement = std::variant<DockTabInsertion, DockSplitInsertion>;

struct DockPaneInsertion {
    DockPaneId pane;
    DockPaneId sibling;
    DockPaneInsertionPlacement placement;
};

[[nodiscard]] auto ValidateDockTopology(const DockTopologySnapshot& snapshot)
    -> Result<void>;
[[nodiscard]] auto ClassifyDguiDockHost(const DockTopologySnapshot& snapshot) noexcept
    -> DockHostClassification;
[[nodiscard]] auto CanonicalizeDguiDockTopology(const DockTopologySnapshot& snapshot)
    -> Result<DockTopologySnapshot>;
[[nodiscard]] auto InsertDguiDockPaneRelative(const DockTopologySnapshot& snapshot,
                                              const DockPaneInsertion& insertion)
    -> Result<DockTopologyMutation>;
[[nodiscard]] auto RemoveDguiDockPane(const DockTopologySnapshot& snapshot, DockPaneId pane)
    -> Result<DockTopologyMutation>;
[[nodiscard]] auto DiffDguiDockTopology(const DockTopologySnapshot& previous,
                                        const DockTopologySnapshot& current)
    -> Result<std::vector<DockTopologyEvent>>;

} // namespace duct::dgui

template <> struct std::hash<duct::dgui::DockHostId> {
    [[nodiscard]] auto operator()(duct::dgui::DockHostId id) const noexcept -> std::size_t {
        return std::hash<std::uint64_t>{}(id.Value());
    }
};

template <> struct std::hash<duct::dgui::DockPaneId> {
    [[nodiscard]] auto operator()(duct::dgui::DockPaneId id) const noexcept -> std::size_t {
        return std::hash<std::uint64_t>{}(id.Value());
    }
};

template <> struct std::hash<duct::dgui::DockSemanticNodeId> {
    [[nodiscard]] auto operator()(duct::dgui::DockSemanticNodeId id) const noexcept
        -> std::size_t {
        return std::hash<std::uint64_t>{}(id.Value());
    }
};
