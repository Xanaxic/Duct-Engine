#pragma once

#include "engine/core/error/result.h"

namespace duct::app {

class Application;

namespace product_render_runtime {

[[nodiscard]] auto RenderOneFrame(Application& app) -> Result<void>;

} // namespace product_render_runtime
} // namespace duct::app
