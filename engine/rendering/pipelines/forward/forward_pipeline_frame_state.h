#pragma once

#include "engine/core/error/result.h"

#include <cstdint>

namespace duct::render_pipeline_forward {

enum class PipelineFrameState : std::uint8_t {
    Ready = 0,
    FrameBegun,
    Extracted,
    GraphBuilt,
    ShutDown,
};

class PipelineFrameStateMachine final {
  public:
    [[nodiscard]] auto State() const noexcept -> PipelineFrameState { return state_; }

    [[nodiscard]] auto BeginFrame() -> Result<void>;
    [[nodiscard]] auto BeginExtract() const -> Result<void>;
    [[nodiscard]] auto CompleteExtract() -> Result<void>;
    [[nodiscard]] auto BeginBuildGraph() const -> Result<void>;
    [[nodiscard]] auto CompleteBuildGraph() -> Result<void>;
    [[nodiscard]] auto EndFrame(bool submitted) -> Result<void>;
    void Shutdown() noexcept;

  private:
    PipelineFrameState state_ = PipelineFrameState::Ready;
};

} // namespace duct::render_pipeline_forward
