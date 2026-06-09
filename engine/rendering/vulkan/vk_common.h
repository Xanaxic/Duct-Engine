#pragma once

#include "engine/core/error/error_code.h"
#include "engine/core/error/result.h"
#include "engine/core/log/log.h"
#include "engine/rendering/rhi/rhi_descriptor.h"
#include "engine/rendering/rhi/rhi_pipeline.h"
#include "engine/rendering/rhi/rhi_rendering.h"
#include "engine/rendering/rhi/rhi_resource_desc.h"
#include "engine/rendering/rhi/rhi_types.h"

#include <vulkan/vulkan.h>

#include <cstdint>
#include <optional>
#include <string>

namespace duct::rhi::vulkan {

// Convert VkResult to Result-compatible ErrorCode.
[[nodiscard]] inline auto VkResultToErrorCode(VkResult result) -> ErrorCode {
    switch (result) {
    case VK_ERROR_OUT_OF_HOST_MEMORY:
    case VK_ERROR_OUT_OF_DEVICE_MEMORY:
        return ErrorCode::OutOfGPUMemory;
    case VK_ERROR_DEVICE_LOST:
        return ErrorCode::DeviceLost;
    case VK_ERROR_OUT_OF_POOL_MEMORY:
        return ErrorCode::DescriptorPoolExhausted;
    default:
        return ErrorCode::Unknown;
    }
}

// Build an error message for a failed Vulkan call.
[[nodiscard]] inline auto BuildVkErrorMessage(const char* operation, VkResult result)
    -> std::string {
    return std::string("[Vulkan] ") + operation +
           " failed: VkResult=" + std::to_string(static_cast<int>(result));
}

// Check a VkResult and return an ErrorInfo on failure.
// Callers construct their own Result<T>::Err from this.
[[nodiscard]] inline auto CheckVkResult(VkResult result, const char* operation)
    -> std::optional<ErrorInfo> {
    if (result != VK_SUCCESS) {
        return ErrorInfo{VkResultToErrorCode(result), BuildVkErrorMessage(operation, result)};
    }
    return std::nullopt;
}

// ── Memory ───────────────────────────────────────────────────────

// Find a memory type index that supports memoryTypeBits AND has ALL requiredProperties.
// Shared by vk_buffer.cpp and vk_texture.cpp.
[[nodiscard]] inline auto FindMemoryType(VkPhysicalDevice physicalDevice,
                                         std::uint32_t memoryTypeBits,
                                         VkMemoryPropertyFlags requiredProperties)
    -> Result<std::uint32_t> {
    VkPhysicalDeviceMemoryProperties memProperties{};
    vkGetPhysicalDeviceMemoryProperties(physicalDevice, &memProperties);

    for (std::uint32_t i = 0; i < memProperties.memoryTypeCount; ++i) {
        const bool bitsMatch = (memoryTypeBits & (1u << i)) != 0;
        const bool propsMatch =
            (memProperties.memoryTypes[i].propertyFlags & requiredProperties) == requiredProperties;
        if (bitsMatch && propsMatch) {
            return Result<std::uint32_t>::Ok(i);
        }
    }

    return Result<std::uint32_t>::Err(ErrorCode::OutOfGPUMemory,
                                      "Failed to find suitable memory type");
}

// ── Debug naming ─────────────────────────────────────────────────

// Best-effort debug object naming via VK_EXT_debug_utils.
// Shared by vk_buffer, vk_texture, vk_sampler, vk_pipeline, vk_shader, vk_descriptor.
inline void SetDebugObjectName(VkDevice device, VkObjectType objectType,
                               std::uint64_t objectHandle, const char* name) noexcept {
    if (!name || !device || objectHandle == 0)
        return;

    auto func = reinterpret_cast<PFN_vkSetDebugUtilsObjectNameEXT>(
        vkGetDeviceProcAddr(device, "vkSetDebugUtilsObjectNameEXT"));
    if (!func)
        return;

    VkDebugUtilsObjectNameInfoEXT nameInfo{};
    nameInfo.sType        = VK_STRUCTURE_TYPE_DEBUG_UTILS_OBJECT_NAME_INFO_EXT;
    nameInfo.objectType   = objectType;
    nameInfo.objectHandle = objectHandle;
    nameInfo.pObjectName  = name;
    func(device, &nameInfo);
}

// ── RHI → Vulkan enum conversions (backend-private) ──────────────

[[nodiscard]] inline VkAttachmentLoadOp ToVkLoadOp(LoadOp op) {
    switch (op) {
    case LoadOp::Load:
        return VK_ATTACHMENT_LOAD_OP_LOAD;
    case LoadOp::Clear:
        return VK_ATTACHMENT_LOAD_OP_CLEAR;
    case LoadOp::DontCare:
        return VK_ATTACHMENT_LOAD_OP_DONT_CARE;
    }
    return VK_ATTACHMENT_LOAD_OP_DONT_CARE;
}

[[nodiscard]] inline VkAttachmentStoreOp ToVkStoreOp(StoreOp op) {
    switch (op) {
    case StoreOp::Store:
        return VK_ATTACHMENT_STORE_OP_STORE;
    case StoreOp::DontCare:
        return VK_ATTACHMENT_STORE_OP_DONT_CARE;
    }
    return VK_ATTACHMENT_STORE_OP_STORE;
}

[[nodiscard]] inline VkFormat ToVkFormat(Format format) noexcept {
    switch (format) {
    case Format::B8G8R8A8_UNorm:
        return VK_FORMAT_B8G8R8A8_UNORM;
    case Format::R8G8B8A8_UNorm:
        return VK_FORMAT_R8G8B8A8_UNORM;
    case Format::B8G8R8A8_SRGB:
        return VK_FORMAT_B8G8R8A8_SRGB;
    case Format::R8G8B8A8_SRGB:
        return VK_FORMAT_R8G8B8A8_SRGB;
    case Format::R16G16B16A16_SFloat:
        return VK_FORMAT_R16G16B16A16_SFLOAT;
    case Format::D32_SFloat:
        return VK_FORMAT_D32_SFLOAT;
    case Format::D16_UNorm:
        return VK_FORMAT_D16_UNORM;
    case Format::Undefined:
        break;
    }
    return VK_FORMAT_UNDEFINED;
}

[[nodiscard]] inline VkImageLayout ToVkImageLayout(ResourceState state) noexcept {
    switch (state) {
    case ResourceState::Undefined:
        return VK_IMAGE_LAYOUT_UNDEFINED;
    case ResourceState::CopySrc:
        return VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
    case ResourceState::CopyDst:
        return VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
    case ResourceState::ColorAttachment:
        return VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
    case ResourceState::ShaderRead:
        return VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    case ResourceState::Present:
        return VK_IMAGE_LAYOUT_PRESENT_SRC_KHR;
    case ResourceState::DepthAttachment:
        return VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;
    case ResourceState::VertexBuffer:
    case ResourceState::IndexBuffer:
        break;
    }
    return VK_IMAGE_LAYOUT_UNDEFINED;
}

// synchronization2 stage mask for a given image layout.
// 1:1 semantic equivalent of PipelineStageForLayout using VkPipelineStageFlags2.
[[nodiscard]] inline VkPipelineStageFlags2
PipelineStageForLayout2(VkImageLayout layout) noexcept {
    switch (layout) {
    case VK_IMAGE_LAYOUT_UNDEFINED:
        return VK_PIPELINE_STAGE_2_NONE;
    case VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL:
        return VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT;
    case VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL:
        return VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT;
    case VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL:
    case VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL:
        // Strict 1:1 of classic VK_PIPELINE_STAGE_TRANSFER_BIT (= copy+blit+resolve+clear).
        // Could be tightened to VK_PIPELINE_STAGE_2_COPY_BIT once all transfer paths are
        // confirmed copy-only, but the layout key alone does not guarantee that.
        return VK_PIPELINE_STAGE_2_ALL_TRANSFER_BIT;
    case VK_IMAGE_LAYOUT_PRESENT_SRC_KHR:
        return VK_PIPELINE_STAGE_2_NONE;
    case VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL:
        return VK_PIPELINE_STAGE_2_EARLY_FRAGMENT_TESTS_BIT |
               VK_PIPELINE_STAGE_2_LATE_FRAGMENT_TESTS_BIT;
    default:
        return VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT;
    }
}

// synchronization2 access mask for a given image layout.
// 1:1 semantic equivalent of AccessMaskForLayout using VkAccessFlags2.
[[nodiscard]] inline VkAccessFlags2 AccessMaskForLayout2(VkImageLayout layout) noexcept {
    switch (layout) {
    case VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL:
        return VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT;
    case VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL:
        return VK_ACCESS_2_SHADER_READ_BIT;
    case VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL:
        return VK_ACCESS_2_TRANSFER_WRITE_BIT;
    case VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL:
        return VK_ACCESS_2_TRANSFER_READ_BIT;
    case VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL:
        return VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_READ_BIT |
               VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT;
    default:
        return VK_ACCESS_2_NONE;
    }
}

// Classic (pre-sync2) helpers — kept for reference; not used by backend barriers.
[[nodiscard]] inline VkPipelineStageFlags PipelineStageForLayout(VkImageLayout layout) noexcept {
    switch (layout) {
    case VK_IMAGE_LAYOUT_UNDEFINED:
        return VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT;
    case VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL:
        return VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
    case VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL:
        return VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT;
    case VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL:
    case VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL:
        return VK_PIPELINE_STAGE_TRANSFER_BIT;
    case VK_IMAGE_LAYOUT_PRESENT_SRC_KHR:
        return VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT;
    default:
        return VK_PIPELINE_STAGE_ALL_COMMANDS_BIT;
    }
}

[[nodiscard]] inline VkAccessFlags AccessMaskForLayout(VkImageLayout layout) noexcept {
    switch (layout) {
    case VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL:
        return VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
    case VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL:
        return VK_ACCESS_SHADER_READ_BIT;
    case VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL:
        return VK_ACCESS_TRANSFER_WRITE_BIT;
    case VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL:
        return VK_ACCESS_TRANSFER_READ_BIT;
    default:
        return 0;
    }
}

[[nodiscard]] inline VkFormat ToVkVertexFormat(VertexFormat fmt) {
    switch (fmt) {
    case VertexFormat::Float32:
        return VK_FORMAT_R32_SFLOAT;
    case VertexFormat::Float32x2:
        return VK_FORMAT_R32G32_SFLOAT;
    case VertexFormat::Float32x3:
        return VK_FORMAT_R32G32B32_SFLOAT;
    case VertexFormat::Float32x4:
        return VK_FORMAT_R32G32B32A32_SFLOAT;
    default:
        return VK_FORMAT_UNDEFINED;
    }
}

[[nodiscard]] inline VkPrimitiveTopology ToVkTopology(PrimitiveTopology topo) {
    switch (topo) {
    case PrimitiveTopology::TriangleList:
        return VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
    case PrimitiveTopology::LineList:
        return VK_PRIMITIVE_TOPOLOGY_LINE_LIST;
    }
    return VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
}

[[nodiscard]] inline VkShaderStageFlagBits ToVkShaderStage(ShaderStage stage) {
    switch (stage) {
    case ShaderStage::Vertex:
        return VK_SHADER_STAGE_VERTEX_BIT;
    case ShaderStage::Fragment:
        return VK_SHADER_STAGE_FRAGMENT_BIT;
    case ShaderStage::Compute:
        return VK_SHADER_STAGE_COMPUTE_BIT;
    }
    return VK_SHADER_STAGE_VERTEX_BIT;
}

[[nodiscard]] inline auto ToVkShaderStageFlags(ShaderStageMask stages) -> VkShaderStageFlags {
    VkShaderStageFlags flags = 0;
    if (HasAnyFlag(stages, ShaderStageMask::Vertex)) {
        flags |= VK_SHADER_STAGE_VERTEX_BIT;
    }
    if (HasAnyFlag(stages, ShaderStageMask::Fragment)) {
        flags |= VK_SHADER_STAGE_FRAGMENT_BIT;
    }
    if (HasAnyFlag(stages, ShaderStageMask::Compute)) {
        flags |= VK_SHADER_STAGE_COMPUTE_BIT;
    }
    return flags;
}

// Convert RHI CompareOp to Vulkan VkCompareOp.
// Shared by vk_sampler.cpp and the depth pipeline path.
[[nodiscard]] inline VkCompareOp ConvertCompareOp(CompareOp op) noexcept {
    switch (op) {
    case CompareOp::Never:
        return VK_COMPARE_OP_NEVER;
    case CompareOp::Less:
        return VK_COMPARE_OP_LESS;
    case CompareOp::Equal:
        return VK_COMPARE_OP_EQUAL;
    case CompareOp::LessOrEqual:
        return VK_COMPARE_OP_LESS_OR_EQUAL;
    case CompareOp::Greater:
        return VK_COMPARE_OP_GREATER;
    case CompareOp::NotEqual:
        return VK_COMPARE_OP_NOT_EQUAL;
    case CompareOp::GreaterOrEqual:
        return VK_COMPARE_OP_GREATER_OR_EQUAL;
    case CompareOp::Always:
        return VK_COMPARE_OP_ALWAYS;
    }
    return VK_COMPARE_OP_NEVER;
}

// Convert RHI BlendFactor to VkBlendFactor.
[[nodiscard]] inline VkBlendFactor ToVkBlendFactor(BlendFactor factor) noexcept {
    switch (factor) {
    case BlendFactor::Zero:
        return VK_BLEND_FACTOR_ZERO;
    case BlendFactor::One:
        return VK_BLEND_FACTOR_ONE;
    case BlendFactor::SrcAlpha:
        return VK_BLEND_FACTOR_SRC_ALPHA;
    case BlendFactor::OneMinusSrcAlpha:
        return VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
    case BlendFactor::DstAlpha:
        return VK_BLEND_FACTOR_DST_ALPHA;
    case BlendFactor::OneMinusDstAlpha:
        return VK_BLEND_FACTOR_ONE_MINUS_DST_ALPHA;
    case BlendFactor::SrcColor:
        return VK_BLEND_FACTOR_SRC_COLOR;
    case BlendFactor::OneMinusSrcColor:
        return VK_BLEND_FACTOR_ONE_MINUS_SRC_COLOR;
    case BlendFactor::DstColor:
        return VK_BLEND_FACTOR_DST_COLOR;
    case BlendFactor::OneMinusDstColor:
        return VK_BLEND_FACTOR_ONE_MINUS_DST_COLOR;
    }
    return VK_BLEND_FACTOR_ZERO;
}

// Convert RHI BlendOp to VkBlendOp.
[[nodiscard]] inline VkBlendOp ToVkBlendOp(BlendOp op) noexcept {
    switch (op) {
    case BlendOp::Add:
        return VK_BLEND_OP_ADD;
    case BlendOp::Subtract:
        return VK_BLEND_OP_SUBTRACT;
    case BlendOp::ReverseSubtract:
        return VK_BLEND_OP_REVERSE_SUBTRACT;
    case BlendOp::Min:
        return VK_BLEND_OP_MIN;
    case BlendOp::Max:
        return VK_BLEND_OP_MAX;
    }
    return VK_BLEND_OP_ADD;
}

// Build a VkPipelineColorBlendAttachmentState from a RHI ColorBlendState.
[[nodiscard]] inline VkPipelineColorBlendAttachmentState
ToVkColorBlendAttachment(const ColorBlendState& blend) noexcept {
    VkPipelineColorBlendAttachmentState state{};
    state.blendEnable = blend.blendEnable ? VK_TRUE : VK_FALSE;
    state.srcColorBlendFactor = ToVkBlendFactor(blend.srcColorBlendFactor);
    state.dstColorBlendFactor = ToVkBlendFactor(blend.dstColorBlendFactor);
    state.colorBlendOp = ToVkBlendOp(blend.colorBlendOp);
    state.srcAlphaBlendFactor = ToVkBlendFactor(blend.srcAlphaBlendFactor);
    state.dstAlphaBlendFactor = ToVkBlendFactor(blend.dstAlphaBlendFactor);
    state.alphaBlendOp = ToVkBlendOp(blend.alphaBlendOp);
    state.colorWriteMask = VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT |
                           VK_COLOR_COMPONENT_B_BIT | VK_COLOR_COMPONENT_A_BIT;
    return state;
}

} // namespace duct::rhi::vulkan

// DUCT_VK_CHECK: for functions returning Result<void>.
// Returns Result<void>::Err on Vulkan error.
#define DUCT_VK_CHECK(operation)                                                                   \
    do {                                                                                           \
        const VkResult _vkResult = (operation);                                                    \
        if (_vkResult != VK_SUCCESS) {                                                             \
            return ::duct::Result<void>::Err(                                                      \
                ::duct::rhi::vulkan::VkResultToErrorCode(_vkResult),                               \
                ::duct::rhi::vulkan::BuildVkErrorMessage(#operation, _vkResult));                  \
        }                                                                                          \
    } while (false)

// DUCT_VK_CHECK_RET: for functions returning Result<T> (non-void).
// Usage: DUCT_VK_CHECK_RET(vkCall(), MyType);
// Returns Result<MyType>::Err on Vulkan error.
#define DUCT_VK_CHECK_RET(operation, ReturnType)                                                   \
    do {                                                                                           \
        const VkResult _vkResult = (operation);                                                    \
        if (_vkResult != VK_SUCCESS) {                                                             \
            return ::duct::Result<ReturnType>::Err(                                                \
                ::duct::rhi::vulkan::VkResultToErrorCode(_vkResult),                               \
                ::duct::rhi::vulkan::BuildVkErrorMessage(#operation, _vkResult));                  \
        }                                                                                          \
    } while (false)
