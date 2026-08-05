#pragma once

#include "editor_ui_preview_session.h"
#include "engine/core/error/result.h"
#include "engine/ui/editor_surfaces/editor_status_bar_surface.h"

#include <array>
#include <string>
#include <string_view>

namespace duct::editor {

struct EditorUiPreviewStatusBarFrameModel {
    std::array<EditorStatusBarSegmentModel, 3> leftSegments{};
    std::string dynamicPrimary;
    std::string dynamicTertiary;

    [[nodiscard]] auto Model(const EditorUiPreviewWorkspaceState& state,
                             EditorUiPreviewWorkspacePage page, std::string_view sceneToolLabel)
        -> Result<EditorStatusBarModel>;
};

} // namespace duct::editor
