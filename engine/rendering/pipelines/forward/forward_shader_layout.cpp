#include "engine/rendering/pipelines/forward/forward_shader_layout.h"

#include "engine/core/error/error_code.h"
#include "engine/rendering/rhi/rhi_bind_group.h"
#include "engine/rendering/rhi/rhi_device.h"
#include "engine/rendering/rhi/rhi_shader.h"

#include <algorithm>
#include <string>
#include <vector>

namespace duct::render_pipeline_forward {

auto LoadForwardShaderModule(rhi::RHIDevice& device, const shader::ShaderPackage& package,
                             const char* debugName) -> Result<rhi::ShaderHandle> {
    auto stage = shader::ToRhiShaderStage(package.stage);
    if (stage.IsErr()) {
        return Result<rhi::ShaderHandle>::Err(std::move(stage).TakeError());
    }
    rhi::ShaderModuleDesc desc;
    desc.format = package.bytecode.format;
    desc.stage = stage.Unwrap();
    desc.bytecode = package.bytecode.bytes;
    desc.entryPoint = package.entryPoint.value.c_str();
    desc.debugName = debugName;
    return device.CreateShaderModule(desc);
}

void MergeForwardShaderReflection(shader::ShaderReflection& merged,
                                  const shader::ShaderReflection& next) {
    for (const shader::ShaderResourceBinding& resource : next.resources) {
        auto existing = std::find_if(merged.resources.begin(), merged.resources.end(),
                                     [&resource](const shader::ShaderResourceBinding& candidate) {
                                         return candidate.group == resource.group &&
                                                candidate.slot == resource.slot &&
                                                candidate.name == resource.name &&
                                                candidate.type == resource.type &&
                                                candidate.count == resource.count;
                                     });
        if (existing == merged.resources.end()) {
            merged.resources.push_back(resource);
        } else {
            existing->stages = existing->stages | resource.stages;
        }
    }
    for (const shader::ShaderPushConstantRange& range : next.pushConstants) {
        auto existing = std::find_if(merged.pushConstants.begin(), merged.pushConstants.end(),
                                     [&range](const shader::ShaderPushConstantRange& candidate) {
                                         return candidate.name == range.name &&
                                                candidate.offset == range.offset &&
                                                candidate.size == range.size;
                                     });
        if (existing == merged.pushConstants.end()) {
            merged.pushConstants.push_back(range);
        } else {
            existing->stages = existing->stages | range.stages;
        }
    }
    if (!next.vertexInput.attributes.empty()) {
        merged.vertexInput = next.vertexInput;
    }
}

auto AlignForwardUniformBindingRange(rhi::RHIDevice& device, std::uint64_t byteSize) noexcept
    -> std::uint64_t {
    const std::uint64_t alignment =
        device.GetFeatureProfile().limits.dynamicUniformBufferOffsetAlignment;
    if (alignment <= 1 || byteSize == 0) {
        return byteSize;
    }
    const std::uint64_t remainder = byteSize % alignment;
    return remainder == 0 ? byteSize : byteSize + (alignment - remainder);
}

auto FindForwardLayoutGroup(const shader::PipelineLayoutDescriptor& layout, std::string_view name)
    -> Result<const shader::PipelineLayoutGroup*> {
    auto it = std::find_if(
        layout.groups.begin(), layout.groups.end(),
        [name](const shader::PipelineLayoutGroup& group) { return group.group.value == name; });
    if (it == layout.groups.end()) {
        return Result<const shader::PipelineLayoutGroup*>::Err(
            ErrorCode::InvalidData,
            "shader reflection is missing required pipeline layout group: " + std::string(name),
            duct::ErrorSubsystem::Rendering);
    }
    return Result<const shader::PipelineLayoutGroup*>::Ok(&*it);
}

auto CreateForwardBindGroupLayout(rhi::RHIDevice& device, const shader::PipelineLayoutGroup& group,
                                  const char* debugName) -> Result<rhi::BindGroupLayoutHandle> {
    std::vector<rhi::BindGroupLayoutEntry> entries;
    entries.reserve(group.resources.size());
    for (const shader::ShaderResourceBinding& resource : group.resources) {
        entries.push_back(rhi::BindGroupLayoutEntry{
            .binding = resource.slot,
            .type = resource.type,
            .stages = resource.stages,
            .count = resource.count,
        });
    }
    rhi::BindGroupLayoutDesc desc;
    desc.bindings = entries;
    desc.debugName = debugName;
    return device.CreateBindGroupLayout(desc);
}

} // namespace duct::render_pipeline_forward
