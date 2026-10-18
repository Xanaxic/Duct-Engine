#include "engine/rendering/vulkan/vk_command_list.h"
#include "engine/rendering/vulkan/vk_common.h"
#include "engine/rendering/vulkan/vk_descriptor_binder.h"
#include "engine/rendering/vulkan/vk_device.h"
#include "engine/rendering/vulkan/vk_resource_state.h"

#include <array>
#include <cmath>
#include <gtest/gtest.h>
#include <limits>
#include <utility>
#include <vector>

namespace {

using duct::rhi::BindGroupLayoutHandle;
using duct::rhi::Format;
using duct::rhi::LoadOp;
using duct::rhi::RenderingAttachmentTargetKind;
using duct::rhi::RenderingInfo;
using duct::rhi::ResourceState;
using duct::rhi::StoreOp;
using duct::rhi::TextureHandle;
using duct::rhi::TextureInfo;
using duct::rhi::TextureUsage;
using duct::rhi::vulkan::detail::DepthAspectForFormat;
using duct::rhi::vulkan::detail::FindLatestPendingTextureLayout;
using duct::rhi::vulkan::detail::ValidateBindGroupLayoutSlot;
using duct::rhi::vulkan::detail::ValidateDepthAttachment;
using duct::rhi::vulkan::detail::ValidatePipelineAttachmentFormats;
using duct::rhi::vulkan::detail::ValidateRenderingInfo;

// ── Pending layout tests ─────────────────────────────────────

TEST(VulkanCommandList, PendingLayoutLookupReturnsEmptyWhenTextureIsAbsent) {
    const std::vector<std::pair<TextureHandle, VkImageLayout>> layouts{
        {TextureHandle{1, 1}, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL},
    };

    const auto result = FindLatestPendingTextureLayout(layouts, TextureHandle{2, 1});
    EXPECT_TRUE(!result.has_value());
}

TEST(VulkanCommandList, PendingLayoutLookupReturnsNewestLayoutForTexture) {
    const TextureHandle texture{7, 1};
    const std::vector<std::pair<TextureHandle, VkImageLayout>> layouts{
        {texture, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL},
        {TextureHandle{8, 1}, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL},
        {texture, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL},
    };

    const auto result = FindLatestPendingTextureLayout(layouts, texture);
    EXPECT_TRUE(result.has_value());
    EXPECT_TRUE(*result == VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
}

TEST(VulkanCommandList, PendingLayoutLookupRespectsHandleGeneration) {
    const TextureHandle texture{4, 2};
    const std::vector<std::pair<TextureHandle, VkImageLayout>> layouts{
        {TextureHandle{4, 1}, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL},
    };

    const auto result = FindLatestPendingTextureLayout(layouts, texture);
    EXPECT_TRUE(!result.has_value());
}

// ── Bind group layout compatibility tests ────────────────────────

TEST(VulkanCommandList, ValidateBindGroupLayoutSlotCompatibilityRejectsLayoutMismatch) {
    const BindGroupLayoutHandle layoutA{1, 1};
    const BindGroupLayoutHandle layoutB{2, 1};
    const std::array<BindGroupLayoutHandle, 1> pipelineLayoutSlots{layoutA};

    const auto result = ValidateBindGroupLayoutSlot(pipelineLayoutSlots, 0, layoutB);

    EXPECT_TRUE(result.IsErr());
}

TEST(VulkanCommandList, ValidateBindGroupLayoutSlotCompatibilityAcceptsMatchingSlot) {
    const BindGroupLayoutHandle layoutA{1, 1};
    const BindGroupLayoutHandle layoutB{2, 1};
    const std::array<BindGroupLayoutHandle, 2> pipelineLayoutSlots{layoutA, layoutB};

    const auto result = ValidateBindGroupLayoutSlot(pipelineLayoutSlots, 1, layoutB);

    EXPECT_TRUE(result.IsOk());
}

TEST(VulkanCommandList, ValidateBindGroupLayoutSlotCompatibilityRejectsGroupIndexOutOfRange) {
    const BindGroupLayoutHandle layoutA{1, 1};
    const std::array<BindGroupLayoutHandle, 1> pipelineLayoutSlots{layoutA};

    const auto result = ValidateBindGroupLayoutSlot(pipelineLayoutSlots, 1, layoutA);

    EXPECT_TRUE(result.IsErr());
}

// ── DepthAspectForFormat tests ────────────────────────────────────

TEST(VulkanCommandList, DepthAspectForDepthFormat) {
    EXPECT_TRUE(DepthAspectForFormat(Format::D32_SFloat) == VK_IMAGE_ASPECT_DEPTH_BIT);
}

TEST(VulkanCommandList, DepthAspectForColorFormat) {
    EXPECT_TRUE(DepthAspectForFormat(Format::R16G16B16A16_SFloat) == VK_IMAGE_ASPECT_COLOR_BIT);
    EXPECT_TRUE(DepthAspectForFormat(Format::B8G8R8A8_UNorm) == VK_IMAGE_ASPECT_COLOR_BIT);
    EXPECT_TRUE(DepthAspectForFormat(Format::Undefined) == VK_IMAGE_ASPECT_COLOR_BIT);
}

// ── ValidateRenderingInfo tests ─────────────────────────────────

static RenderingInfo MakeValidColorInfo() {
    RenderingInfo info{};
    info.renderWidth = 1280;
    info.renderHeight = 720;
    info.colorAttachment.format = Format::R16G16B16A16_SFloat;
    info.colorAttachment.finalState = ResourceState::Present;
    return info;
}

TEST(VulkanCommandList, ValidateRenderingInfo_ColorOnlyPasses) {
    const auto info = MakeValidColorInfo();
    EXPECT_TRUE(ValidateRenderingInfo(info).IsOk());
}

TEST(VulkanCommandList, DepthOnlyDoesNotRequireColorAttachment) {
    auto info = MakeValidColorInfo();
    info.hasColor = false;
    info.hasDepth = true;
    info.colorAttachment = {};
    EXPECT_TRUE(ValidateRenderingInfo(info).IsOk());
}

TEST(VulkanCommandList, RenderingWithoutAttachmentsIsRejected) {
    auto info = MakeValidColorInfo();
    info.hasColor = false;
    const auto result = ValidateRenderingInfo(info);
    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError().Code(), duct::ErrorCode::InvalidData);
}

TEST(VulkanCommandList, ValidateRenderingInfo_ColorAttachmentDepthFormatFails) {
    auto info = MakeValidColorInfo();
    info.colorAttachment.format = Format::D32_SFloat;
    EXPECT_TRUE(ValidateRenderingInfo(info).IsErr());
}

TEST(VulkanCommandList, ValidateRenderingInfo_ColorFinalStateDepthAttachmentFails) {
    auto info = MakeValidColorInfo();
    info.colorAttachment.finalState = ResourceState::DepthWrite;
    EXPECT_TRUE(ValidateRenderingInfo(info).IsErr());
}

// ── ValidateDepthAttachment tests ────────────────────────────────

// Build a valid RenderingInfo + TextureInfo pair for depth.
static RenderingInfo MakeValidDepthInfo() {
    RenderingInfo info{};
    info.renderWidth = 1280;
    info.renderHeight = 720;
    info.hasDepth = true;
    info.depthAttachment.target.kind = RenderingAttachmentTargetKind::Texture;
    info.depthAttachment.target.texture = TextureHandle{1, 1};
    info.depthAttachment.format = Format::D32_SFloat;
    info.depthAttachment.clearDepth = 1.0f;
    info.depthAttachment.loadOp = LoadOp::Clear;
    info.depthAttachment.storeOp = StoreOp::None;
    info.depthAttachment.finalState = ResourceState::DepthWrite;
    return info;
}

static TextureInfo MakeValidDepthTextureInfo() {
    TextureInfo ti{};
    ti.width = 1280;
    ti.height = 720;
    ti.format = Format::D32_SFloat;
    ti.usage = TextureUsage::DepthStencilAttachment;
    return ti;
}

TEST(VulkanCommandList, ValidateDepthAttachment_PresentationTargetFails) {
    auto info = MakeValidDepthInfo();
    info.depthAttachment.target.kind = RenderingAttachmentTargetKind::PresentationTarget;
    info.depthAttachment.target.presentationTarget = duct::rhi::PresentationTargetHandle{0, 1};
    auto ti = MakeValidDepthTextureInfo();
    EXPECT_TRUE(ValidateDepthAttachment(info, ti).IsErr());
}

TEST(VulkanCommandList, ValidateDepthAttachment_MissingDepthUsageFails) {
    auto info = MakeValidDepthInfo();
    auto ti = MakeValidDepthTextureInfo();
    ti.usage = TextureUsage::ColorAttachment; // wrong usage
    EXPECT_TRUE(ValidateDepthAttachment(info, ti).IsErr());
}

TEST(VulkanCommandList, ValidateDepthAttachment_DepthAndSampledUsageIsValid) {
    auto info = MakeValidDepthInfo();
    auto ti = MakeValidDepthTextureInfo();
    ti.usage = TextureUsage::DepthStencilAttachment | TextureUsage::Sampled;
    EXPECT_TRUE(ValidateDepthAttachment(info, ti).IsOk());
}

TEST(VulkanCommandList, ValidateDepthAttachment_FormatMismatchFails) {
    auto info = MakeValidDepthInfo();
    auto ti = MakeValidDepthTextureInfo();
    ti.format = Format::R16G16B16A16_SFloat; // mismatch
    EXPECT_TRUE(ValidateDepthAttachment(info, ti).IsErr());
}

TEST(VulkanCommandList, ValidateDepthAttachment_NonDepthFormatFails) {
    auto info = MakeValidDepthInfo();
    info.depthAttachment.format = Format::R16G16B16A16_SFloat; // not a depth format
    auto ti = MakeValidDepthTextureInfo();
    ti.format = Format::R16G16B16A16_SFloat;
    EXPECT_TRUE(ValidateDepthAttachment(info, ti).IsErr());
}

TEST(VulkanCommandList, ValidateDepthAttachment_ExtentOverflowFails) {
    auto info = MakeValidDepthInfo();
    info.renderWidth = 2000; // exceeds texture width
    auto ti = MakeValidDepthTextureInfo();
    EXPECT_TRUE(ValidateDepthAttachment(info, ti).IsErr());
}

TEST(VulkanCommandList, ValidateDepthAttachment_ClearDepthNaNFails) {
    auto info = MakeValidDepthInfo();
    info.depthAttachment.clearDepth = std::numeric_limits<float>::quiet_NaN();
    auto ti = MakeValidDepthTextureInfo();
    EXPECT_TRUE(ValidateDepthAttachment(info, ti).IsErr());
}

TEST(VulkanCommandList, ValidateDepthAttachment_ClearDepthInfFails) {
    auto info = MakeValidDepthInfo();
    info.depthAttachment.clearDepth = std::numeric_limits<float>::infinity();
    auto ti = MakeValidDepthTextureInfo();
    EXPECT_TRUE(ValidateDepthAttachment(info, ti).IsErr());
}

TEST(VulkanCommandList, ValidateDepthAttachment_ClearDepthNegativeFails) {
    auto info = MakeValidDepthInfo();
    info.depthAttachment.clearDepth = -0.1f;
    auto ti = MakeValidDepthTextureInfo();
    EXPECT_TRUE(ValidateDepthAttachment(info, ti).IsErr());
}

TEST(VulkanCommandList, ValidateDepthAttachment_ClearDepthAboveOneFails) {
    auto info = MakeValidDepthInfo();
    info.depthAttachment.clearDepth = 1.1f;
    auto ti = MakeValidDepthTextureInfo();
    EXPECT_TRUE(ValidateDepthAttachment(info, ti).IsErr());
}

TEST(VulkanCommandList, ValidateDepthAttachment_FinalStateShaderReadFails) {
    auto info = MakeValidDepthInfo();
    info.depthAttachment.finalState = ResourceState::ShaderRead;
    auto ti = MakeValidDepthTextureInfo();
    EXPECT_TRUE(ValidateDepthAttachment(info, ti).IsErr());
}

TEST(VulkanCommandList, ValidateDepthAttachment_FinalStatePresentFails) {
    auto info = MakeValidDepthInfo();
    info.depthAttachment.finalState = ResourceState::Present;
    auto ti = MakeValidDepthTextureInfo();
    EXPECT_TRUE(ValidateDepthAttachment(info, ti).IsErr());
}

TEST(VulkanCommandList, ValidateDepthAttachment_ReadOnlyDepthPasses) {
    auto info = MakeValidDepthInfo();
    info.depthAttachment.finalState = ResourceState::DepthRead;
    info.depthAttachment.loadOp = LoadOp::Load;
    info.depthAttachment.storeOp = StoreOp::None;
    auto ti = MakeValidDepthTextureInfo();

    EXPECT_TRUE(ValidateDepthAttachment(info, ti).IsOk());
}

TEST(VulkanCommandList, ValidateDepthAttachment_ReadOnlyDepthRejectsWrites) {
    auto info = MakeValidDepthInfo();
    info.depthAttachment.finalState = ResourceState::DepthRead;
    info.depthAttachment.loadOp = LoadOp::Clear;
    info.depthAttachment.storeOp = StoreOp::None;
    auto ti = MakeValidDepthTextureInfo();
    EXPECT_TRUE(ValidateDepthAttachment(info, ti).IsErr());

    info.depthAttachment.loadOp = LoadOp::Load;
    info.depthAttachment.storeOp = StoreOp::Store;
    EXPECT_TRUE(ValidateDepthAttachment(info, ti).IsErr());
}

TEST(VulkanCommandList, ValidateDepthAttachment_ValidPasses) {
    auto info = MakeValidDepthInfo();
    auto ti = MakeValidDepthTextureInfo();
    EXPECT_TRUE(ValidateDepthAttachment(info, ti).IsOk());
}

// ── ValidateRenderingPipelineCompatibility tests ─────────────────

TEST(VulkanCommandList, ValidatePipelineCompatibility_ColorOnlyPasses) {
    EXPECT_TRUE(
        ValidatePipelineAttachmentFormats(VK_FORMAT_R16G16B16A16_SFLOAT, false, VK_FORMAT_UNDEFINED,
                                          VK_FORMAT_R16G16B16A16_SFLOAT, VK_FORMAT_UNDEFINED)
            .IsOk());
}

TEST(VulkanCommandList, ValidatePipelineCompatibility_ColorMismatchFails) {
    EXPECT_TRUE(ValidatePipelineAttachmentFormats(VK_FORMAT_R16G16B16A16_SFLOAT, false,
                                                  VK_FORMAT_UNDEFINED, VK_FORMAT_B8G8R8A8_UNORM,
                                                  VK_FORMAT_UNDEFINED)
                    .IsErr());
}

TEST(VulkanCommandList, ValidatePipelineCompatibility_DepthPassWithDepthPipelinePasses) {
    EXPECT_TRUE(
        ValidatePipelineAttachmentFormats(VK_FORMAT_R16G16B16A16_SFLOAT, true, VK_FORMAT_D32_SFLOAT,
                                          VK_FORMAT_R16G16B16A16_SFLOAT, VK_FORMAT_D32_SFLOAT)
            .IsOk());
}

TEST(VulkanCommandList, ValidatePipelineCompatibility_DepthPassWithColorOnlyPipelineFails) {
    EXPECT_TRUE(
        ValidatePipelineAttachmentFormats(VK_FORMAT_R16G16B16A16_SFLOAT, true, VK_FORMAT_D32_SFLOAT,
                                          VK_FORMAT_R16G16B16A16_SFLOAT, VK_FORMAT_UNDEFINED)
            .IsErr());
}

TEST(VulkanCommandList, ValidatePipelineCompatibility_ColorPassWithDepthPipelineFails) {
    EXPECT_TRUE(
        ValidatePipelineAttachmentFormats(VK_FORMAT_R16G16B16A16_SFLOAT, false, VK_FORMAT_UNDEFINED,
                                          VK_FORMAT_R16G16B16A16_SFLOAT, VK_FORMAT_D32_SFLOAT)
            .IsErr());
}

TEST(VulkanCommandList, ValidatePipelineCompatibility_DepthFormatMismatchFails) {
    EXPECT_TRUE(
        ValidatePipelineAttachmentFormats(VK_FORMAT_R16G16B16A16_SFLOAT, true, VK_FORMAT_D32_SFLOAT,
                                          VK_FORMAT_R16G16B16A16_SFLOAT, VK_FORMAT_D16_UNORM)
            .IsErr());
}

} // namespace

TEST(VulkanCommandList, ReadOnlyDepthRejectsDiscardAndMapsNoStore) {
    auto info = MakeValidDepthInfo();
    auto ti = MakeValidDepthTextureInfo();
    info.depthAttachment.finalState = ResourceState::DepthRead;
    info.depthAttachment.loadOp = LoadOp::Load;
    info.depthAttachment.storeOp = StoreOp::DontCare;
    EXPECT_TRUE(ValidateDepthAttachment(info, ti).IsErr());
    info.depthAttachment.storeOp = StoreOp::None;
    info.depthAttachment.loadOp = LoadOp::DontCare;
    EXPECT_TRUE(ValidateDepthAttachment(info, ti).IsErr());
    EXPECT_EQ(duct::rhi::vulkan::ToVkStoreOp(StoreOp::None), VK_ATTACHMENT_STORE_OP_NONE);
}

TEST(VulkanResourceState, ShaderReadStageFollowsMaskAndDefaultsToFragment) {
    using duct::rhi::ShaderStageMask;
    using duct::rhi::vulkan::PipelineStageForLayout2;
    const auto layout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    EXPECT_EQ(PipelineStageForLayout2(layout), VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT);
    EXPECT_EQ(PipelineStageForLayout2(layout, ShaderStageMask::Fragment),
              VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT);
    EXPECT_EQ(PipelineStageForLayout2(layout, ShaderStageMask::None),
              VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT);
    EXPECT_EQ(PipelineStageForLayout2(layout, ShaderStageMask::Vertex),
              VK_PIPELINE_STAGE_2_VERTEX_SHADER_BIT);
    EXPECT_EQ(PipelineStageForLayout2(layout, ShaderStageMask::Compute),
              VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT);
    EXPECT_EQ(
        PipelineStageForLayout2(VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, ShaderStageMask::Vertex),
        VK_PIPELINE_STAGE_2_ALL_TRANSFER_BIT);
}
