#pragma once

#include "engine/ui/dgui/dgui_dock_topology.h"
#include "engine/ui/dgui/dgui_scoped_dock_layout.h"

#include <cstdint>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace duct::dgui::detail {

struct DguiScopedDockNativeNodeBinding {
    std::uint32_t nativeNode = 0;
    DguiDockSemanticNodeId semanticNode;
};

struct DguiScopedDockNativePaneBinding {
    DguiDockPaneId pane;
    std::string stableWindowId;
};

struct DguiScopedDockLayoutCaptureDesc {
    std::string_view hostStableId;
    std::uint32_t nativeRoot = 0;
    std::span<const DguiScopedDockNativeNodeBinding> nodes;
    std::span<const DguiScopedDockNativePaneBinding> panes;
};

struct DguiScopedDockLayoutRestoreState {
    std::uint32_t nativeRoot = 0;
    std::vector<DguiScopedDockNativeNodeBinding> nodes;
    std::vector<DguiScopedDockNativePaneBinding> panes;
    std::string nativeIni;
};

[[nodiscard]] auto CaptureDguiScopedDockLayout(const DguiScopedDockLayoutCaptureDesc& desc)
    -> Result<DguiScopedDockLayoutBlob>;

[[nodiscard]] auto RestoreDguiScopedDockLayout(const DguiScopedDockLayoutBlob& blob)
    -> Result<DguiScopedDockLayoutRestoreState>;

[[nodiscard]] auto ApplyDguiScopedDockLayouts(
    std::span<const DguiScopedDockLayoutRestoreState* const> states) -> Result<void>;

} // namespace duct::dgui::detail
