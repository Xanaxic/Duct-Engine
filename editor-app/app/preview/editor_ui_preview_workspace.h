#pragma once

#include "engine/core/error/result.h"

#include <cstdint>

namespace duct::dgui {
class DguiFrame;
}

namespace duct::editor {

struct EditorUiPreviewLayout;

enum class EditorUiPreviewWorkspacePage : std::uint8_t {
    Scene,
    Materials,
    Animation,
    Profiler,
};

[[nodiscard]] auto DrawEditorUiPreviewWorkspace(dgui::DguiFrame& dguiFrame,
                                                const EditorUiPreviewLayout& layout,
                                                EditorUiPreviewWorkspacePage page, float uiScale)
    -> Result<void>;

} // namespace duct::editor
