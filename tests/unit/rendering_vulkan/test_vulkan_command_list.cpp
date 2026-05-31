#include "engine/rendering/vulkan/vk_command_list.h"

#include <cassert>
#include <cmath>
#include <limits>
#include <utility>
#include <vector>

namespace {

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
using duct::rhi::vulkan::detail::ValidateDepthAttachment;
using duct::rhi::vulkan::detail::ValidateRenderingPipelineCompatibility;
using duct::rhi::vulkan::detail::ValidateRenderingInfo;

// ── Pending layout tests (unchanged from Batch 25) ───────────────

void TestPendingLayoutLookupReturnsEmptyWhenTextureIsAbsent() {
    const std::vector<std::pair<TextureHandle, VkImageLayout>> layouts{
        {TextureHandle{1, 1}, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL},
    };

    const auto result = FindLatestPendingTextureLayout(layouts, TextureHandle{2, 1});
    assert(!result.has_value());
}

void TestPendingLayoutLookupReturnsNewestLayoutForTexture() {
    const TextureHandle texture{7, 1};
    const std::vector<std::pair<TextureHandle, VkImageLayout>> layouts{
        {texture, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL},
        {TextureHandle{8, 1}, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL},
        {texture, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL},
    };

    const auto result = FindLatestPendingTextureLayout(layouts, texture);
    assert(result.has_value());
    assert(*result == VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
}

void TestPendingLayoutLookupRespectsHandleGeneration() {
    const TextureHandle texture{4, 2};
    const std::vector<std::pair<TextureHandle, VkImageLayout>> layouts{
        {TextureHandle{4, 1}, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL},
    };

    const auto result = FindLatestPendingTextureLayout(layouts, texture);
    assert(!result.has_value());
}

// ── DepthAspectForFormat tests ────────────────────────────────────

void TestDepthAspectForDepthFormat() {
    assert(DepthAspectForFormat(Format::D32_SFloat) == VK_IMAGE_ASPECT_DEPTH_BIT);
}

void TestDepthAspectForColorFormat() {
    assert(DepthAspectForFormat(Format::R16G16B16A16_SFloat) == VK_IMAGE_ASPECT_COLOR_BIT);
    assert(DepthAspectForFormat(Format::B8G8R8A8_UNorm) == VK_IMAGE_ASPECT_COLOR_BIT);
    assert(DepthAspectForFormat(Format::Undefined) == VK_IMAGE_ASPECT_COLOR_BIT);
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

void TestValidateRenderingInfo_ColorOnlyPasses() {
    const auto info = MakeValidColorInfo();
    assert(ValidateRenderingInfo(info).IsOk());
}

void TestValidateRenderingInfo_ColorAttachmentDepthFormatFails() {
    auto info = MakeValidColorInfo();
    info.colorAttachment.format = Format::D32_SFloat;
    assert(ValidateRenderingInfo(info).IsErr());
}

void TestValidateRenderingInfo_ColorFinalStateDepthAttachmentFails() {
    auto info = MakeValidColorInfo();
    info.colorAttachment.finalState = ResourceState::DepthAttachment;
    assert(ValidateRenderingInfo(info).IsErr());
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
    info.depthAttachment.storeOp = StoreOp::DontCare;
    info.depthAttachment.finalState = ResourceState::DepthAttachment;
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

void TestValidateDepthAttachment_SwapchainTargetFails() {
    auto info = MakeValidDepthInfo();
    info.depthAttachment.target.kind = RenderingAttachmentTargetKind::Swapchain;
    auto ti = MakeValidDepthTextureInfo();
    assert(ValidateDepthAttachment(info, ti).IsErr());
}

void TestValidateDepthAttachment_MissingDepthUsageFails() {
    auto info = MakeValidDepthInfo();
    auto ti = MakeValidDepthTextureInfo();
    ti.usage = TextureUsage::ColorAttachment; // wrong usage
    assert(ValidateDepthAttachment(info, ti).IsErr());
}

void TestValidateDepthAttachment_MixedDepthUsageFails() {
    auto info = MakeValidDepthInfo();
    auto ti = MakeValidDepthTextureInfo();
    ti.usage = TextureUsage::DepthStencilAttachment | TextureUsage::Sampled;
    assert(ValidateDepthAttachment(info, ti).IsErr());
}

void TestValidateDepthAttachment_FormatMismatchFails() {
    auto info = MakeValidDepthInfo();
    auto ti = MakeValidDepthTextureInfo();
    ti.format = Format::R16G16B16A16_SFloat; // mismatch
    assert(ValidateDepthAttachment(info, ti).IsErr());
}

void TestValidateDepthAttachment_NonDepthFormatFails() {
    auto info = MakeValidDepthInfo();
    info.depthAttachment.format = Format::R16G16B16A16_SFloat; // not a depth format
    auto ti = MakeValidDepthTextureInfo();
    ti.format = Format::R16G16B16A16_SFloat;
    assert(ValidateDepthAttachment(info, ti).IsErr());
}

void TestValidateDepthAttachment_ExtentOverflowFails() {
    auto info = MakeValidDepthInfo();
    info.renderWidth = 2000; // exceeds texture width
    auto ti = MakeValidDepthTextureInfo();
    assert(ValidateDepthAttachment(info, ti).IsErr());
}

void TestValidateDepthAttachment_ClearDepthNaNFails() {
    auto info = MakeValidDepthInfo();
    info.depthAttachment.clearDepth = std::numeric_limits<float>::quiet_NaN();
    auto ti = MakeValidDepthTextureInfo();
    assert(ValidateDepthAttachment(info, ti).IsErr());
}

void TestValidateDepthAttachment_ClearDepthInfFails() {
    auto info = MakeValidDepthInfo();
    info.depthAttachment.clearDepth = std::numeric_limits<float>::infinity();
    auto ti = MakeValidDepthTextureInfo();
    assert(ValidateDepthAttachment(info, ti).IsErr());
}

void TestValidateDepthAttachment_ClearDepthNegativeFails() {
    auto info = MakeValidDepthInfo();
    info.depthAttachment.clearDepth = -0.1f;
    auto ti = MakeValidDepthTextureInfo();
    assert(ValidateDepthAttachment(info, ti).IsErr());
}

void TestValidateDepthAttachment_ClearDepthAboveOneFails() {
    auto info = MakeValidDepthInfo();
    info.depthAttachment.clearDepth = 1.1f;
    auto ti = MakeValidDepthTextureInfo();
    assert(ValidateDepthAttachment(info, ti).IsErr());
}

void TestValidateDepthAttachment_FinalStateShaderReadFails() {
    auto info = MakeValidDepthInfo();
    info.depthAttachment.finalState = ResourceState::ShaderRead;
    auto ti = MakeValidDepthTextureInfo();
    assert(ValidateDepthAttachment(info, ti).IsErr());
}

void TestValidateDepthAttachment_FinalStatePresentFails() {
    auto info = MakeValidDepthInfo();
    info.depthAttachment.finalState = ResourceState::Present;
    auto ti = MakeValidDepthTextureInfo();
    assert(ValidateDepthAttachment(info, ti).IsErr());
}

void TestValidateDepthAttachment_ValidPasses() {
    auto info = MakeValidDepthInfo();
    auto ti = MakeValidDepthTextureInfo();
    assert(ValidateDepthAttachment(info, ti).IsOk());
}

// ── ValidateRenderingPipelineCompatibility tests ─────────────────

void TestValidatePipelineCompatibility_ColorOnlyPasses() {
    assert(ValidateRenderingPipelineCompatibility(VK_FORMAT_R16G16B16A16_SFLOAT, false,
                                                  VK_FORMAT_UNDEFINED,
                                                  VK_FORMAT_R16G16B16A16_SFLOAT,
                                                  VK_FORMAT_UNDEFINED)
               .IsOk());
}

void TestValidatePipelineCompatibility_ColorMismatchFails() {
    assert(ValidateRenderingPipelineCompatibility(VK_FORMAT_R16G16B16A16_SFLOAT, false,
                                                  VK_FORMAT_UNDEFINED,
                                                  VK_FORMAT_B8G8R8A8_UNORM,
                                                  VK_FORMAT_UNDEFINED)
               .IsErr());
}

void TestValidatePipelineCompatibility_DepthPassWithDepthPipelinePasses() {
    assert(ValidateRenderingPipelineCompatibility(VK_FORMAT_R16G16B16A16_SFLOAT, true,
                                                  VK_FORMAT_D32_SFLOAT,
                                                  VK_FORMAT_R16G16B16A16_SFLOAT,
                                                  VK_FORMAT_D32_SFLOAT)
               .IsOk());
}

void TestValidatePipelineCompatibility_DepthPassWithColorOnlyPipelineFails() {
    assert(ValidateRenderingPipelineCompatibility(VK_FORMAT_R16G16B16A16_SFLOAT, true,
                                                  VK_FORMAT_D32_SFLOAT,
                                                  VK_FORMAT_R16G16B16A16_SFLOAT,
                                                  VK_FORMAT_UNDEFINED)
               .IsErr());
}

void TestValidatePipelineCompatibility_ColorPassWithDepthPipelineFails() {
    assert(ValidateRenderingPipelineCompatibility(VK_FORMAT_R16G16B16A16_SFLOAT, false,
                                                  VK_FORMAT_UNDEFINED,
                                                  VK_FORMAT_R16G16B16A16_SFLOAT,
                                                  VK_FORMAT_D32_SFLOAT)
               .IsErr());
}

void TestValidatePipelineCompatibility_DepthFormatMismatchFails() {
    assert(ValidateRenderingPipelineCompatibility(VK_FORMAT_R16G16B16A16_SFLOAT, true,
                                                  VK_FORMAT_D32_SFLOAT,
                                                  VK_FORMAT_R16G16B16A16_SFLOAT,
                                                  VK_FORMAT_D16_UNORM)
               .IsErr());
}

} // namespace

int main() {
    // Pending layout tests (Batch 25)
    TestPendingLayoutLookupReturnsEmptyWhenTextureIsAbsent();
    TestPendingLayoutLookupReturnsNewestLayoutForTexture();
    TestPendingLayoutLookupRespectsHandleGeneration();
    // Depth aspect helper tests
    TestDepthAspectForDepthFormat();
    TestDepthAspectForColorFormat();
    // ValidateRenderingInfo tests
    TestValidateRenderingInfo_ColorOnlyPasses();
    TestValidateRenderingInfo_ColorAttachmentDepthFormatFails();
    TestValidateRenderingInfo_ColorFinalStateDepthAttachmentFails();
    // ValidateDepthAttachment tests
    TestValidateDepthAttachment_SwapchainTargetFails();
    TestValidateDepthAttachment_MissingDepthUsageFails();
    TestValidateDepthAttachment_MixedDepthUsageFails();
    TestValidateDepthAttachment_FormatMismatchFails();
    TestValidateDepthAttachment_NonDepthFormatFails();
    TestValidateDepthAttachment_ExtentOverflowFails();
    TestValidateDepthAttachment_ClearDepthNaNFails();
    TestValidateDepthAttachment_ClearDepthInfFails();
    TestValidateDepthAttachment_ClearDepthNegativeFails();
    TestValidateDepthAttachment_ClearDepthAboveOneFails();
    TestValidateDepthAttachment_FinalStateShaderReadFails();
    TestValidateDepthAttachment_FinalStatePresentFails();
    TestValidateDepthAttachment_ValidPasses();
    // ValidateRenderingPipelineCompatibility tests
    TestValidatePipelineCompatibility_ColorOnlyPasses();
    TestValidatePipelineCompatibility_ColorMismatchFails();
    TestValidatePipelineCompatibility_DepthPassWithDepthPipelinePasses();
    TestValidatePipelineCompatibility_DepthPassWithColorOnlyPipelineFails();
    TestValidatePipelineCompatibility_ColorPassWithDepthPipelineFails();
    TestValidatePipelineCompatibility_DepthFormatMismatchFails();
    return 0;
}
