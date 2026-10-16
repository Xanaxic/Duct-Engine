#pragma once

#include "engine/application/render_frame_completion.h"
#include "engine/application/render_path_runtime_contract.h"
#include "engine/core/error/result.h"

namespace duct::rhi {
class Device;
}

namespace duct::app {

struct EngineContext;
class GpuFrameTimer;
struct FrameTiming;

namespace product_render_runtime::detail {

// Application remains the public ownership entry point. This borrowed-service seam is limited to
// lifecycle/RHI outcome tests that cannot construct platform-owned Application state.
[[nodiscard]] auto RunFrame(rhi::Device& device, RenderPathRuntimeContract& renderPathRuntime,
                            EngineContext& context, GpuFrameTimer* timer = nullptr,
                            FrameTiming* frameTiming = nullptr) -> Result<FrameOutcome>;

} // namespace product_render_runtime::detail
} // namespace duct::app
