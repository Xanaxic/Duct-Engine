#pragma once

#include "editor-app/app/product/editor_product_frame_snapshot.h"
#include "editor-app/app/workspace/editor_pane_catalog.h"
#include "engine/core/error/result.h"
#include "engine/ui/editor_surfaces/editor_surface_availability.h"

#include <string>
#include <string_view>

namespace duct::editor {

struct EditorPaneServiceProjectorInput {
    bool assetBrowserReady = false;
    std::string_view assetBrowserUnavailableReason{};
    bool outputLogReady = false;
    std::string_view outputLogUnavailableReason{};
};

class EditorPaneServiceProjection final {
  public:
    [[nodiscard]] static auto Project(const EditorPaneServiceProjectorInput& input)
        -> Result<EditorPaneServiceProjection>;

    [[nodiscard]] auto SurfaceAvailability(EditorWorkspaceKind workspace, EditorPaneKind pane) const
        -> Result<EditorSurfaceAvailability>;
    [[nodiscard]] auto FrameInput(EditorUiKey uiKey, EditorPaneInstanceId instance,
                                  EditorWorkspaceKind workspace, EditorPaneKind pane) const
        -> Result<EditorProductPaneFrameInput>;

  private:
    bool assetBrowserReady_ = false;
    std::string assetBrowserUnavailableReason_{};
    bool outputLogReady_ = false;
    std::string outputLogUnavailableReason_{};
};

} // namespace duct::editor
