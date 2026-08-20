#pragma once

#include "engine/ui/dgui/dgui_dock_topology.h"

#include <cstdint>

namespace duct::editor {

enum class EditorWorkspaceKind : std::uint8_t {
    Scene,
};

[[nodiscard]] constexpr auto IsValidEditorWorkspaceKind(EditorWorkspaceKind kind) noexcept -> bool {
    return kind == EditorWorkspaceKind::Scene;
}

namespace scene_preset_nodes {

inline constexpr dgui::DguiDockSemanticNodeId Documents{150};
inline constexpr dgui::DguiDockSemanticNodeId Utilities{120};
inline constexpr dgui::DguiDockSemanticNodeId Panels{160};
inline constexpr dgui::DguiDockSemanticNodeId Hierarchy{170};
inline constexpr dgui::DguiDockSemanticNodeId Inspector{180};

} // namespace scene_preset_nodes

} // namespace duct::editor
