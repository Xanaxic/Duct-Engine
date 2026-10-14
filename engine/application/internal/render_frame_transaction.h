#pragma once

#include "engine/application/render_frame_completion.h"
#include "engine/core/error/result.h"

#include <memory>

namespace duct::rhi {
class Device;
}

namespace duct::app {

struct EngineContext;
class GpuFrameTimer;
class RenderPathRuntimeContract;

namespace product_render_runtime::detail {

// One product-frame integration transaction. Move-only ownership prevents two coordinators from
// attempting to terminalize the same RHI/lifecycle/physicalization state.
class RenderFrameTransaction final {
  public:
    [[nodiscard]] static auto Begin(rhi::Device& device,
                                    RenderPathRuntimeContract& renderPathRuntime,
                                    EngineContext& context, GpuFrameTimer* timer = nullptr)
        -> Result<RenderFrameTransaction>;

    ~RenderFrameTransaction();
    RenderFrameTransaction(RenderFrameTransaction&&) noexcept;
    auto operator=(RenderFrameTransaction&&) noexcept -> RenderFrameTransaction&;

    RenderFrameTransaction(const RenderFrameTransaction&) = delete;
    auto operator=(const RenderFrameTransaction&) -> RenderFrameTransaction& = delete;

    [[nodiscard]] auto Run() -> Result<FrameOutcome>;

  private:
    struct Impl;

    explicit RenderFrameTransaction(std::unique_ptr<Impl> impl) noexcept;

    std::unique_ptr<Impl> impl_;
};

} // namespace product_render_runtime::detail
} // namespace duct::app
