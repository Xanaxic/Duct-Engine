#pragma once

#include "engine/core/error/result.h"
#include "engine/rendering/rhi/rhi_handles.h"
#include "engine/rendering/rhi/rhi_types.h"
#include "engine/rendering/shader_system/shader_types.h"

#include <memory>

namespace duct::rhi {
class CommandList;
class Device;
} // namespace duct::rhi

namespace duct::render_pipeline_forward {

class HdriSkyPass final {
  public:
    static auto Create(rhi::Device& device, const shader::Package& vertexPackage,
                       const shader::Package& fragmentPackage, rhi::PipelineHandle pipelineLayout,
                       rhi::Format colorFormat, rhi::Format depthFormat)
        -> Result<std::unique_ptr<HdriSkyPass>>;

    ~HdriSkyPass();

    HdriSkyPass(const HdriSkyPass&) = delete;
    auto operator=(const HdriSkyPass&) -> HdriSkyPass& = delete;
    HdriSkyPass(HdriSkyPass&&) = delete;
    auto operator=(HdriSkyPass&&) -> HdriSkyPass& = delete;

    [[nodiscard]] auto Record(rhi::CommandList& commandList, rhi::BindGroupHandle frameBindGroup,
                              rhi::BindGroupHandle environmentBindGroup) -> Result<void>;

  private:
    HdriSkyPass() noexcept = default;
    void Destroy() noexcept;

    rhi::Device* device_ = nullptr;
    rhi::ShaderHandle vertexShader_{};
    rhi::ShaderHandle fragmentShader_{};
    rhi::PipelineHandle pipelineLayout_{}; // Borrowed from GeometryPass.
    rhi::PipelineHandle pipeline_{};
};

} // namespace duct::render_pipeline_forward
