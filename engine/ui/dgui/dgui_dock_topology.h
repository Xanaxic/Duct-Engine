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

struct DguiDockHostId {
    constexpr DguiDockHostId() noexcept = default;
    explicit constexpr DguiDockHostId(std::uint64_t value) noexcept : value_(value) {}

    [[nodiscard]] constexpr auto IsValid() const noexcept -> bool { return value_ != 0; }
    [[nodiscard]] constexpr auto Value() const noexcept -> std::uint64_t { return value_; }
    friend constexpr auto operator<=>(DguiDockHostId, DguiDockHostId) noexcept = default;

  private:
    std::uint64_t value_ = 0;
};

struct DguiDockPaneId {
    constexpr DguiDockPaneId() noexcept = default;
    explicit constexpr DguiDockPaneId(std::uint64_t value) noexcept : value_(value) {}

    [[nodiscard]] constexpr auto IsValid() const noexcept -> bool { return value_ != 0; }
    [[nodiscard]] constexpr auto Value() const noexcept -> std::uint64_t { return value_; }
    friend constexpr auto operator<=>(DguiDockPaneId, DguiDockPaneId) noexcept = default;

  private:
    std::uint64_t value_ = 0;
};

struct DguiDockSemanticNodeId {
    constexpr DguiDockSemanticNodeId() noexcept = default;
    explicit constexpr DguiDockSemanticNodeId(std::uint64_t value) noexcept : value_(value) {}

    [[nodiscard]] constexpr auto IsValid() const noexcept -> bool { return value_ != 0; }
    [[nodiscard]] constexpr auto Value() const noexcept -> std::uint64_t { return value_; }
    friend constexpr auto operator<=>(DguiDockSemanticNodeId,
                                      DguiDockSemanticNodeId) noexcept = default;

  private:
    std::uint64_t value_ = 0;
};

enum class DguiDockSplitAxis : std::uint8_t {
    Horizontal,
    Vertical,
};

struct DguiDockLeafNode {
    std::vector<DguiDockPaneId> tabs{};
    std::optional<DguiDockPaneId> activeTab{};
    bool persistent = false;
};

struct DguiDockSplitNode {
    DguiDockSplitAxis axis = DguiDockSplitAxis::Horizontal;
    DguiDockSemanticNodeId firstChild;
    DguiDockSemanticNodeId secondChild;
    float splitRatio = 0.5F;
};

using DguiDockSemanticNodeContent = std::variant<DguiDockLeafNode, DguiDockSplitNode>;

struct DguiDockSemanticNode {
    DguiDockSemanticNodeId id;
    DguiDockSemanticNodeContent content;
    DguiRect rect{};
};

struct DguiDockPaneTopology {
    DguiDockPaneId id;
    std::optional<DguiDockSemanticNodeId> semanticNode;
    bool docked = false;
    bool rawFloating = false;
};

struct DguiDockTopologySnapshot {
    DguiDockHostId host;
    std::optional<DguiDockSemanticNodeId> root{};
    std::vector<DguiDockSemanticNode> nodes{};
    std::vector<DguiDockPaneTopology> panes{};
};

enum class DguiDockHostClassification : std::uint8_t {
    Populated,
    Empty,
};

enum class DguiDockTopologyEventKind : std::uint8_t {
    PaneTabReordered,
    PaneDocked,
    PaneUndocked,
    PaneBecameRawFloating,
    DockNodeCollapsed,
    ActiveTabChanged,
    HostBecameEmpty,
};

inline constexpr std::size_t kInvalidDguiDockTabIndex = std::numeric_limits<std::size_t>::max();

struct DguiDockTopologyEvent {
    DguiDockTopologyEventKind kind = DguiDockTopologyEventKind::PaneTabReordered;
    DguiDockHostId host;
    std::optional<DguiDockPaneId> pane;
    std::optional<DguiDockSemanticNodeId> previousNode;
    std::optional<DguiDockSemanticNodeId> currentNode;
    std::size_t previousTabIndex = kInvalidDguiDockTabIndex;
    std::size_t currentTabIndex = kInvalidDguiDockTabIndex;
};

struct DguiDockTopologyMutation {
    DguiDockTopologySnapshot next;
    std::vector<DguiDockTopologyEvent> events;
};

struct DguiDockTabInsertion {
    std::size_t tabIndex = 0;
};

enum class DguiDockSplitPlacement : std::uint8_t {
    Before,
    After,
};

struct DguiDockSplitInsertion {
    DguiDockSemanticNodeId paneNode;
    DguiDockSemanticNodeId splitNode;
    DguiDockSplitAxis axis = DguiDockSplitAxis::Horizontal;
    DguiDockSplitPlacement placement = DguiDockSplitPlacement::Before;
    float paneRatio = 0.5F;
};

using DguiDockPaneInsertionPlacement = std::variant<DguiDockTabInsertion, DguiDockSplitInsertion>;

struct DguiDockPaneInsertion {
    DguiDockPaneId pane;
    DguiDockPaneId sibling;
    DguiDockPaneInsertionPlacement placement;
};

[[nodiscard]] auto ValidateDguiDockTopology(const DguiDockTopologySnapshot& snapshot)
    -> Result<void>;
[[nodiscard]] auto ClassifyDguiDockHost(const DguiDockTopologySnapshot& snapshot) noexcept
    -> DguiDockHostClassification;
[[nodiscard]] auto CanonicalizeDguiDockTopology(const DguiDockTopologySnapshot& snapshot)
    -> Result<DguiDockTopologySnapshot>;
[[nodiscard]] auto InsertDguiDockPaneRelative(const DguiDockTopologySnapshot& snapshot,
                                              const DguiDockPaneInsertion& insertion)
    -> Result<DguiDockTopologyMutation>;
[[nodiscard]] auto RemoveDguiDockPane(const DguiDockTopologySnapshot& snapshot, DguiDockPaneId pane)
    -> Result<DguiDockTopologyMutation>;
[[nodiscard]] auto DiffDguiDockTopology(const DguiDockTopologySnapshot& previous,
                                        const DguiDockTopologySnapshot& current)
    -> Result<std::vector<DguiDockTopologyEvent>>;

} // namespace duct::dgui

template <> struct std::hash<duct::dgui::DguiDockHostId> {
    [[nodiscard]] auto operator()(duct::dgui::DguiDockHostId id) const noexcept -> std::size_t {
        return std::hash<std::uint64_t>{}(id.Value());
    }
};

template <> struct std::hash<duct::dgui::DguiDockPaneId> {
    [[nodiscard]] auto operator()(duct::dgui::DguiDockPaneId id) const noexcept -> std::size_t {
        return std::hash<std::uint64_t>{}(id.Value());
    }
};

template <> struct std::hash<duct::dgui::DguiDockSemanticNodeId> {
    [[nodiscard]] auto operator()(duct::dgui::DguiDockSemanticNodeId id) const noexcept
        -> std::size_t {
        return std::hash<std::uint64_t>{}(id.Value());
    }
};
