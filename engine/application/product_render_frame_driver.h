#pragma once

#include "engine/core/error/result.h"

namespace duct::app {

class Application;
struct EngineContext;
class IRenderPath;

} // namespace duct::app

namespace duct::rhi {
class RHIDevice;
}

namespace duct::app {

namespace product_render_runtime {

[[nodiscard]] auto RenderOneFrame(Application& app) -> Result<void>;
[[nodiscard]] auto RenderOneFrame(rhi::RHIDevice& device, IRenderPath& renderPath,
                                  EngineContext& context) -> Result<void>;

} // namespace product_render_runtime
} // namespace duct::app
