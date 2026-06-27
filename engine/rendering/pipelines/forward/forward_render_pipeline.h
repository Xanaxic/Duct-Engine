#pragma once

#include "engine/rendering/render_core/render_pipeline.h"

#include <memory>

namespace duct::render_pipeline_forward {

inline const render::RenderPipelineId kForwardRenderPipelineId{"duct.forward"};

class ForwardRenderPipeline final : public render::IRenderPipeline {
  public:
    [[nodiscard]] auto PipelineId() const noexcept -> render::RenderPipelineId override;
    [[nodiscard]] auto CreateInstance(const render::RenderPipelineCreateContext& context)
        -> Result<std::unique_ptr<render::RenderPipelineInstance>> override;
};

} // namespace duct::render_pipeline_forward
