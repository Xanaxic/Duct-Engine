#pragma once

#include "editor_app.h"

namespace duct::editor::detail {

// Maps Application success/cancellation into the product outcome. Planned/Running are accepted only
// when a two-phase abort request is pending; otherwise a managed startup must already be terminal.
[[nodiscard]] auto ResolveSuccessfulEditorRunOutcome(
    const std::shared_ptr<app::StartupTransaction>& startupTransaction)
    -> Result<EditorWorkspaceRunOutcome>;

} // namespace duct::editor::detail
