#pragma once

#include "engine/core/error/result.h"
#include "engine/rendering/rhi/rhi_handles.h"
#include "engine/rendering/shader_system/shader_types.h"

#include <cstdint>
#include <string_view>

namespace duct::rhi {
class Device;
}

namespace duct::render_pipeline_forward {

[[nodiscard]] auto LoadForwardShaderModule(rhi::Device& device,
                                           const shader::ShaderPackage& package,
                                           const char* debugName) -> Result<rhi::ShaderHandle>;

void MergeForwardShaderReflection(shader::ShaderReflection& merged,
                                  const shader::ShaderReflection& next);

[[nodiscard]] auto AlignForwardUniformBindingRange(rhi::Device& device,
                                                   std::uint64_t byteSize) noexcept -> std::uint64_t;

[[nodiscard]] auto FindForwardLayoutGroup(const shader::PipelineLayoutDescriptor& layout,
                                          std::string_view name)
    -> Result<const shader::PipelineLayoutGroup*>;

[[nodiscard]] auto CreateForwardBindGroupLayout(rhi::Device& device,
                                                const shader::PipelineLayoutGroup& group,
                                                const char* debugName)
    -> Result<rhi::BindGroupLayoutHandle>;

} // namespace duct::render_pipeline_forward
