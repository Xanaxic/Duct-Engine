#include "render_path.h"

namespace duct::app {

auto IRenderPath::TakeRecoverableFrameFailure() -> std::optional<Error> {
    return std::nullopt;
}

auto IRenderPath::HandleEvent(EngineContext& /*engine*/, const platform::Event& /*event*/)
    -> Result<EventRouteResult> {
    return Result<EventRouteResult>::Ok(EventRouteResult::PassThrough);
}

auto IRenderPath::OnCloseRequested(EngineContext& /*engine*/) -> Result<CloseDecision> {
    return Result<CloseDecision>::Ok(CloseDecision::Proceed);
}

} // namespace duct::app
