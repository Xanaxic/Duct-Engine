#pragma once

#include "engine/application/render_path.h"
#include "engine/rendering/render_core/render_frame_lifecycle.h"

#include <vector>

namespace duct::rhi {
class Device;
} // namespace duct::rhi

namespace duct::app {

class RhiFrameRetirementWaiter final : public render::IFrameRetirementWaiter {
  public:
    void SetDevice(rhi::Device* device) noexcept;

    [[nodiscard]] auto TrackSubmittedFrame(render::FrameSerial serial,
                                           FrameResourceContext context) -> Result<void>;

    [[nodiscard]] auto WaitForFrameRetirement(render::FrameSerial serial)
        -> Result<void> override;

    void Reset() noexcept;

  private:
    struct PendingFrame {
        render::FrameSerial serial{};
        FrameResourceContext context{};
    };

    rhi::Device* device_ = nullptr;
    std::vector<PendingFrame> pendingFrames_;
};

} // namespace duct::app
