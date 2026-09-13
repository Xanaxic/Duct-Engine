#include "render_path.h"

namespace duct::app {

auto IRenderPath::TakeRecoverableFrameFailure() -> std::optional<Error> {
    return std::nullopt;
}

auto IRenderPath::HandleEvent(EngineContext& /*engine*/, const platform::Event& /*event*/)
    -> Result<EventDisposition> {
    return Result<EventDisposition>::Ok(EventDisposition::PassThrough);
}

auto IRenderPath::OnCloseRequested(EngineContext& /*engine*/, CloseRequestOrigin /*origin*/)
    -> Result<CloseDecision> {
    return Result<CloseDecision>::Ok(CloseDecision::Proceed);
}

} // namespace duct::app
