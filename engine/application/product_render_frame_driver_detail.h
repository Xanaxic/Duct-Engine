#pragma once

#include "engine/core/error/result.h"

namespace duct::rhi {
class RHIDevice;
}

namespace duct::app {

struct EngineContext;
class IRenderPath;

namespace product_render_runtime::detail {

// Application remains the public ownership entry point. This borrowed-service seam is limited to
// lifecycle/RHI outcome tests that cannot construct platform-owned Application state.
[[nodiscard]] auto RunProductRenderFrame(rhi::RHIDevice& device, IRenderPath& renderPath,
                                         EngineContext& context) -> Result<void>;

} // namespace product_render_runtime::detail
} // namespace duct::app
