#pragma once

#include "engine/core/error/result.h"

#include <cstdint>

namespace duct::render_pipeline_forward {

enum class ForwardPipelineFrameState : std::uint8_t {
    Ready = 0,
    FrameBegun,
    Extracted,
    GraphBuilt,
    ShutDown,
};

class ForwardPipelineFrameStateMachine final {
  public:
    [[nodiscard]] auto State() const noexcept -> ForwardPipelineFrameState { return state_; }

    [[nodiscard]] auto BeginFrame() -> Result<void>;
    [[nodiscard]] auto BeginExtract() const -> Result<void>;
    [[nodiscard]] auto CompleteExtract() -> Result<void>;
    [[nodiscard]] auto BeginBuildGraph() const -> Result<void>;
    [[nodiscard]] auto CompleteBuildGraph() -> Result<void>;
    [[nodiscard]] auto EndFrame(bool submitted) -> Result<void>;
    void Shutdown() noexcept;

  private:
    ForwardPipelineFrameState state_ = ForwardPipelineFrameState::Ready;
};

} // namespace duct::render_pipeline_forward
