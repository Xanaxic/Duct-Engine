#pragma once
#include "engine/core/error/result.h"
#include "engine/rendering/rhi/rhi_bind_group.h"
#include "engine/rendering/rhi/rhi_presentation.h"
#include <memory>

namespace duct::rhi {
class Device;
class CommandList;
} // namespace duct::rhi
namespace duct::shader {
class Library;
}
namespace duct::render_pipeline_forward {
// Analytic instanced spheres borrow the view's resident GI atlases and frame binding.
class IrradianceProbePreviewPass final {
  public:
    [[nodiscard]] static auto Create(rhi::Device& device, const shader::Library& shaders,
                                     rhi::BindGroupLayoutHandle frameLayout, rhi::Format color,
                                     rhi::Format depth)
        -> Result<std::unique_ptr<IrradianceProbePreviewPass>>;
    ~IrradianceProbePreviewPass();
    IrradianceProbePreviewPass(const IrradianceProbePreviewPass&) = delete;
    auto operator=(const IrradianceProbePreviewPass&) -> IrradianceProbePreviewPass& = delete;
    [[nodiscard]] auto Record(rhi::CommandList& commands, rhi::BindGroupHandle frame,
                              std::uint32_t count) -> Result<void>;

  private:
    IrradianceProbePreviewPass() = default;
    rhi::Device* device_ = nullptr;
    rhi::PipelineHandle layout_{}, pipeline_{};
    rhi::ShaderHandle vertex_{}, fragment_{};
};
} // namespace duct::render_pipeline_forward
