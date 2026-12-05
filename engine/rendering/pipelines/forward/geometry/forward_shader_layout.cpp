#include "engine/rendering/pipelines/forward/forward_shader_layout.h"
#include "engine/core/error/result_macros.h"
#include "engine/rendering/shader_system/shader_library.h"

#include "engine/core/error/error_code.h"
#include "engine/rendering/rhi/rhi_bind_group.h"
#include "engine/rendering/rhi/rhi_device.h"
#include "engine/rendering/rhi/rhi_shader.h"

#include <algorithm>
#include <string>
#include <vector>

namespace duct::render_pipeline_forward {

auto LoadShaderModule(rhi::Device& device, const shader::Package& package, const char* debugName)
    -> Result<rhi::ShaderHandle> {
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

void MergeShaderReflection(shader::Reflection& merged, const shader::Reflection& next) {
    for (const shader::ResourceBinding& resource : next.resources) {
        auto existing = std::find_if(merged.resources.begin(), merged.resources.end(),
                                     [&resource](const shader::ResourceBinding& candidate) {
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
    for (const shader::PushConstantRange& range : next.pushConstants) {
        auto existing = std::find_if(merged.pushConstants.begin(), merged.pushConstants.end(),
                                     [&range](const shader::PushConstantRange& candidate) {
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

auto AlignUniformBindingRange(rhi::Device& device, std::uint64_t byteSize) noexcept
    -> std::uint64_t {
    const std::uint64_t alignment =
        device.GetFeatureProfile().limits.dynamicUniformBufferOffsetAlignment;
    if (alignment <= 1 || byteSize == 0) {
        return byteSize;
    }
    const std::uint64_t remainder = byteSize % alignment;
    return remainder == 0 ? byteSize : byteSize + (alignment - remainder);
}

auto FindLayoutGroup(const shader::PipelineLayoutDescriptor& layout, std::string_view name)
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

auto CreateBindGroupLayout(rhi::Device& device, const shader::PipelineLayoutGroup& group,
                           const char* debugName) -> Result<rhi::BindGroupLayoutHandle> {
    std::vector<rhi::BindGroupLayoutEntry> entries;
    entries.reserve(group.resources.size());
    for (const shader::ResourceBinding& resource : group.resources) {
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

auto ForwardComputeProgram::Ensure(rhi::Device& device, const shader::Library& shaders,
                                   const char* name) -> Result<void> {
    if (pipeline.IsValid())
        return Result<void>::Ok();
    DUCT_TRY_ASSIGN(
        const auto package,
        shaders.FindVariantStage({.shader = {name}, .variant = "default", .entryPoint = {"main"}},
                                 shader::Stage::Compute, device.GetBackend()));
    const auto descriptor = shader::BuildPipelineLayoutDescriptor(package.reflection);
    DUCT_TRY_ASSIGN(const auto group, FindLayoutGroup(descriptor, "PostprocessInput"));
    if (!bindings.IsValid()) {
        DUCT_TRY_ASSIGN(bindings, CreateBindGroupLayout(device, *group, name));
    }
    if (!layout.IsValid()) {
        DUCT_TRY_ASSIGN(layout, device.CreatePipelineLayout(
                                    {.bindGroupLayouts = {&bindings, 1}, .debugName = name}));
    }
    if (!shader.IsValid()) {
        DUCT_TRY_ASSIGN(shader, LoadShaderModule(device, package, name));
    }
    DUCT_TRY_ASSIGN(pipeline,
                    device.CreateComputePipeline(
                        {.computeShader = shader, .pipelineLayout = layout, .debugName = name}));
    return Result<void>::Ok();
}

void ForwardComputeProgram::Destroy(rhi::Device& device) noexcept {
    if (pipeline.IsValid())
        device.DestroyComputePipeline(pipeline);
    if (layout.IsValid())
        device.DestroyPipelineLayout(layout);
    if (bindings.IsValid())
        device.DestroyBindGroupLayout(bindings);
    if (shader.IsValid())
        device.DestroyShaderModule(shader);
    *this = {};
}

} // namespace duct::render_pipeline_forward
