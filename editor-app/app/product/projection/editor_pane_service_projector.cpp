#include "editor_pane_service_projector.h"

#include "engine/core/error/error_code.h"

#include <utility>

namespace duct::editor {

auto EditorPaneServiceProjection::Project(const EditorPaneServiceProjectorInput& input)
    -> Result<EditorPaneServiceProjection> {
    if ((!input.assetBrowserReady && input.assetBrowserUnavailableReason.empty()) ||
        (input.assetBrowserReady && !input.assetBrowserUnavailableReason.empty()) ||
        (!input.outputLogReady && input.outputLogUnavailableReason.empty()) ||
        (input.outputLogReady && !input.outputLogUnavailableReason.empty())) {
        return Result<EditorPaneServiceProjection>::Err(
            ErrorCode::InvalidData,
            "Editor pane service availability requires a reason exactly when unavailable",
            ErrorSubsystem::Editor);
    }
    EditorPaneServiceProjection projection;
    projection.assetBrowserReady_ = input.assetBrowserReady;
    projection.assetBrowserUnavailableReason_ = input.assetBrowserUnavailableReason;
    projection.outputLogReady_ = input.outputLogReady;
    projection.outputLogUnavailableReason_ = input.outputLogUnavailableReason;
    return Result<EditorPaneServiceProjection>::Ok(std::move(projection));
}

} // namespace duct::editor
