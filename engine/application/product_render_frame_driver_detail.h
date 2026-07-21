#pragma once

#include "engine/application/render_frame_completion.h"
#include "engine/application/render_path_runtime_contract.h"
#include "engine/core/error/result.h"

namespace duct::rhi {
class RHIDevice;
}

namespace duct::app {

struct EngineContext;

namespace product_render_runtime::detail {

// Application remains the public ownership entry point. This borrowed-service seam is limited to
// lifecycle/RHI outcome tests that cannot construct platform-owned Application state.
[[nodiscard]] auto RunProductRenderFrame(rhi::RHIDevice& device,
                                         RenderPathRuntimeContract& renderPathRuntime,
                                         EngineContext& context) -> Result<RenderFrameCompletion>;

} // namespace product_render_runtime::detail
} // namespace duct::app
