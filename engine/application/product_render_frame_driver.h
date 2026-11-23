#pragma once

#include "engine/application/render_frame_completion.h"
#include "engine/core/error/result.h"

namespace duct::app {

class Application;

namespace product_render_runtime {

[[nodiscard]] auto RenderOneFrame(Application& app, float deltaSeconds) -> Result<FrameOutcome>;

} // namespace product_render_runtime
} // namespace duct::app
