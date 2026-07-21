#pragma once

#include "editor_app.h"

namespace duct::editor::detail {

// Maps a successful Application::Run() return into the product outcome. A managed startup may
// leave RunEditor only after Application has terminalized the transaction as Ready or Aborted.
[[nodiscard]] auto ResolveSuccessfulEditorRunOutcome(
    const std::shared_ptr<app::StartupTransaction>& startupTransaction)
    -> Result<EditorWorkspaceRunOutcome>;

} // namespace duct::editor::detail
