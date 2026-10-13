#include "render_path.h"

namespace duct::app {

auto IRenderPath::AttachWorld(const scene_renderer::RenderSceneWorldDesc&)
    -> Result<render::WorldId> {
    return Result<render::WorldId>::Err(ErrorCode::InvalidState,
                                        "Render path does not support world attachment",
                                        ErrorSubsystem::Application);
}

auto IRenderPath::DetachWorld(render::WorldId) -> Result<void> {
    return Result<void>::Err(ErrorCode::InvalidState,
                             "Render path does not support world detachment",
                             ErrorSubsystem::Application);
}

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
