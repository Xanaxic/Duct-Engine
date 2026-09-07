#pragma once

#include "engine/core/error/result.h"
#include "engine/rendering/rhi/rhi_handles.h"
#include "engine/rendering/rhi/rhi_types.h"
#include "engine/rendering/shader_system/shader_types.h"

#include <memory>

namespace duct::rhi {
class RHICommandList;
class RHIDevice;
} // namespace duct::rhi

namespace duct::render_pipeline_forward {

class HdriSkyPass final {
  public:
    static auto Create(rhi::RHIDevice& device, const shader::ShaderPackage& vertexPackage,
                       const shader::ShaderPackage& fragmentPackage,
                       rhi::PipelineHandle pipelineLayout, rhi::Format colorFormat,
                       rhi::Format depthFormat) -> Result<std::unique_ptr<HdriSkyPass>>;

    ~HdriSkyPass();

    HdriSkyPass(const HdriSkyPass&) = delete;
    auto operator=(const HdriSkyPass&) -> HdriSkyPass& = delete;
    HdriSkyPass(HdriSkyPass&&) = delete;
    auto operator=(HdriSkyPass&&) -> HdriSkyPass& = delete;

    [[nodiscard]] auto Record(rhi::RHICommandList& commandList) -> Result<void>;

  private:
    HdriSkyPass() noexcept = default;
    void Destroy() noexcept;

    rhi::RHIDevice* device_ = nullptr;
    rhi::ShaderHandle vertexShader_{};
    rhi::ShaderHandle fragmentShader_{};
    rhi::PipelineHandle pipeline_{};
};

} // namespace duct::render_pipeline_forward
