#pragma once

#include "engine/ui/dgui/dgui_dock_topology.h"
#include "engine/ui/dgui/dgui_scoped_dock_layout.h"

#include <cstdint>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace duct::dgui::detail {

struct ScopedDockNativeNodeBinding {
    std::uint32_t nativeNode = 0;
    DockSemanticNodeId semanticNode;
};

struct ScopedDockNativePaneBinding {
    DockPaneId pane;
    std::string stableWindowId;
};

struct ScopedDockLayoutCaptureDesc {
    std::string_view hostStableId;
    std::uint32_t nativeRoot = 0;
    std::span<const ScopedDockNativeNodeBinding> nodes;
    std::span<const ScopedDockNativePaneBinding> panes;
};

struct ScopedDockLayoutRestoreState {
    std::uint32_t nativeRoot = 0;
    std::vector<ScopedDockNativeNodeBinding> nodes;
    std::vector<ScopedDockNativePaneBinding> panes;
    std::string nativeIni;
};

[[nodiscard]] auto CaptureScopedDockLayout(const ScopedDockLayoutCaptureDesc& desc)
    -> Result<ScopedDockLayoutBlob>;

[[nodiscard]] auto RestoreScopedDockLayout(const ScopedDockLayoutBlob& blob)
    -> Result<ScopedDockLayoutRestoreState>;

[[nodiscard]] auto
ApplyScopedDockLayouts(std::span<const ScopedDockLayoutRestoreState* const> states) -> Result<void>;

} // namespace duct::dgui::detail
