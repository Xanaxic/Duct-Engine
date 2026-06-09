#include "render_path.h"

namespace duct::app {

auto IRenderPath::HandleEvent(EngineContext& /*engine*/,
                              const platform::Event& /*event*/) -> Result<EventRouteResult> {
    return Result<EventRouteResult>::Ok(EventRouteResult::PassThrough);
}

} // namespace duct::app
