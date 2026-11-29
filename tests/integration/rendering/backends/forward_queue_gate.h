#pragma once

#include "engine/core/error/result.h"
#include "engine/rendering/rhi/rhi_handles.h"

#include <memory>

namespace duct::rhi {
class Device;
} // namespace duct::rhi

namespace duct::tests::rendering {

// Test-only native queue gate. Open it before the fixture's ordinary readback wait.
class PendingForwardSubmission {
  public:
    explicit PendingForwardSubmission(rhi::Device& device);
    ~PendingForwardSubmission();

    [[nodiscard]] auto Submit(rhi::PresentationTargetHandle target) -> Result<void>;
    void Open();
    [[nodiscard]] auto Expired() const -> bool;
    [[nodiscard]] auto SignalSucceeded() const -> bool;

  private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace duct::tests::rendering
