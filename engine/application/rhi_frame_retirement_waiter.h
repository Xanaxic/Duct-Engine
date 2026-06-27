#pragma once

#include "engine/application/render_path.h"
#include "engine/rendering/render_core/render_frame_lifecycle.h"

#include <vector>

namespace duct::rhi {
class RHIDevice;
} // namespace duct::rhi

namespace duct::app {

class RhiFrameRetirementWaiter final : public render::IFrameRetirementWaiter {
  public:
    void SetDevice(rhi::RHIDevice* device) noexcept;

    [[nodiscard]] auto TrackSubmittedFrame(render::RenderFrameSerial serial,
                                           RenderFrameResourceContext context) -> Result<void>;

    [[nodiscard]] auto WaitForFrameRetirement(render::RenderFrameSerial serial)
        -> Result<void> override;

    void Reset() noexcept;

  private:
    struct PendingFrame {
        render::RenderFrameSerial serial{};
        RenderFrameResourceContext context{};
    };

    rhi::RHIDevice* device_ = nullptr;
    std::vector<PendingFrame> pendingFrames_;
};

} // namespace duct::app
