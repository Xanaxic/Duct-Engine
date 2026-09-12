#pragma once

#include "editor_app.h"

namespace duct::editor::detail {

// Maps one Application failure into the product outcome from the transaction state at the failure
// call site. A cancellation with a pending abort request is a user exit; otherwise the active gate
// owns the failure so the bootstrap can present it. Without a managed startup or an active gate the
// original error propagates unchanged.
[[nodiscard]] auto
ResolveFailedWorkspaceRunOutcome(Error failure,
                                 const std::shared_ptr<app::StartupTransaction>& startupTransaction)
    -> Result<WorkspaceRunOutcome>;

// Maps Application success/cancellation into the product outcome. Planned/Running are accepted only
// when a two-phase abort request is pending; otherwise a managed startup must already be terminal.
[[nodiscard]] auto ResolveSuccessfulWorkspaceRunOutcome(
    const std::shared_ptr<app::StartupTransaction>& startupTransaction)
    -> Result<WorkspaceRunOutcome>;

} // namespace duct::editor::detail
