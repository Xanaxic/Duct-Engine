#include "engine/rendering/vulkan/vk_resource_state.h"

#include "engine/rendering/rhi/rhi_bind_group.h"

namespace duct::rhi::vulkan {

auto ToVkImageLayout(ResourceState state) noexcept -> VkImageLayout {
    switch (state) {
    case ResourceState::Undefined:
        return VK_IMAGE_LAYOUT_UNDEFINED;
    case ResourceState::Common:
    case ResourceState::ShaderWrite:
        return VK_IMAGE_LAYOUT_GENERAL;
    case ResourceState::CopySrc:
    case ResourceState::ResolveSrc:
        return VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
    case ResourceState::CopyDst:
    case ResourceState::ResolveDst:
        return VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
    case ResourceState::ColorAttachment:
        return VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
    case ResourceState::ShaderRead:
        return VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    case ResourceState::Present:
        return VK_IMAGE_LAYOUT_PRESENT_SRC_KHR;
    case ResourceState::DepthWrite:
        return VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;
    case ResourceState::DepthRead:
        return VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL;
    case ResourceState::VertexBuffer:
    case ResourceState::IndexBuffer:
    case ResourceState::UniformBuffer:
    case ResourceState::AccelerationStructureBuild:
    case ResourceState::AccelerationStructureRead:
    case ResourceState::AccelerationStructureScratch:
    case ResourceState::AccelerationStructureBuildInputRead:
        break;
    }
    return VK_IMAGE_LAYOUT_UNDEFINED;
}

auto PipelineStageForLayout2(VkImageLayout layout) noexcept -> VkPipelineStageFlags2 {
    switch (layout) {
    case VK_IMAGE_LAYOUT_UNDEFINED:
        return VK_PIPELINE_STAGE_2_NONE;
    case VK_IMAGE_LAYOUT_GENERAL:
        return VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT;
    case VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL:
        return VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT;
    case VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL:
        return VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT;
    case VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL:
    case VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL:
        return VK_PIPELINE_STAGE_2_ALL_TRANSFER_BIT;
    case VK_IMAGE_LAYOUT_PRESENT_SRC_KHR:
        return VK_PIPELINE_STAGE_2_NONE;
    case VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL:
    case VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL:
        return VK_PIPELINE_STAGE_2_EARLY_FRAGMENT_TESTS_BIT |
               VK_PIPELINE_STAGE_2_LATE_FRAGMENT_TESTS_BIT;
    default:
        return VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT;
    }
}

auto PipelineStageForLayout2(VkImageLayout layout, ShaderStageMask shaderReadStages) noexcept
    -> VkPipelineStageFlags2 {
    if (layout != VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL) {
        return PipelineStageForLayout2(layout);
    }
    if (shaderReadStages == ShaderStageMask::None) {
        return VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT;
    }
    VkPipelineStageFlags2 stage = 0;
    if (HasAnyFlag(shaderReadStages, ShaderStageMask::Vertex)) {
        stage |= VK_PIPELINE_STAGE_2_VERTEX_SHADER_BIT;
    }
    if (HasAnyFlag(shaderReadStages, ShaderStageMask::Fragment)) {
        stage |= VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT;
    }
    if (HasAnyFlag(shaderReadStages, ShaderStageMask::Compute)) {
        stage |= VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT;
    }
    if (stage == 0) {
        return VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT;
    }
    return stage;
}

auto AccessMaskForLayout2(VkImageLayout layout) noexcept -> VkAccessFlags2 {
    switch (layout) {
    case VK_IMAGE_LAYOUT_GENERAL:
        return VK_ACCESS_2_MEMORY_READ_BIT | VK_ACCESS_2_MEMORY_WRITE_BIT;
    case VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL:
        return VK_ACCESS_2_COLOR_ATTACHMENT_READ_BIT | VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT;
    case VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL:
        return VK_ACCESS_2_SHADER_READ_BIT;
    case VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL:
        return VK_ACCESS_2_TRANSFER_WRITE_BIT;
    case VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL:
        return VK_ACCESS_2_TRANSFER_READ_BIT;
    case VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL:
        return VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_READ_BIT |
               VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT;
    case VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL:
        return VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_READ_BIT;
    default:
        return VK_ACCESS_2_NONE;
    }
}

auto BufferBarrierScope(ResourceState state, ShaderStageMask shaderReadStages) noexcept
    -> std::pair<VkPipelineStageFlags2, VkAccessFlags2> {
    switch (state) {
    case ResourceState::AccelerationStructureBuildInputRead:
        return {VK_PIPELINE_STAGE_2_ACCELERATION_STRUCTURE_BUILD_BIT_KHR,
                VK_ACCESS_2_SHADER_READ_BIT};
    case ResourceState::AccelerationStructureScratch:
        return {VK_PIPELINE_STAGE_2_ACCELERATION_STRUCTURE_BUILD_BIT_KHR,
                VK_ACCESS_2_ACCELERATION_STRUCTURE_READ_BIT_KHR |
                    VK_ACCESS_2_ACCELERATION_STRUCTURE_WRITE_BIT_KHR};
    case ResourceState::Undefined:
        return {VK_PIPELINE_STAGE_2_NONE, VK_ACCESS_2_NONE};
    case ResourceState::CopySrc:
        return {VK_PIPELINE_STAGE_2_COPY_BIT, VK_ACCESS_2_TRANSFER_READ_BIT};
    case ResourceState::CopyDst:
        return {VK_PIPELINE_STAGE_2_COPY_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT};
    case ResourceState::ShaderWrite:
        return {VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT,
                VK_ACCESS_2_SHADER_STORAGE_READ_BIT | VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT};
    case ResourceState::ShaderRead:
        return {PipelineStageForLayout2(VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, shaderReadStages),
                VK_ACCESS_2_SHADER_STORAGE_READ_BIT};
    case ResourceState::UniformBuffer:
        return {VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT, VK_ACCESS_2_UNIFORM_READ_BIT};
    case ResourceState::VertexBuffer:
        return {VK_PIPELINE_STAGE_2_VERTEX_INPUT_BIT, VK_ACCESS_2_VERTEX_ATTRIBUTE_READ_BIT};
    case ResourceState::IndexBuffer:
        return {VK_PIPELINE_STAGE_2_VERTEX_INPUT_BIT, VK_ACCESS_2_INDEX_READ_BIT};
    default:
        return {VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT,
                VK_ACCESS_2_MEMORY_READ_BIT | VK_ACCESS_2_MEMORY_WRITE_BIT};
    }
}

} // namespace duct::rhi::vulkan
