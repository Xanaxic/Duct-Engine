#include "engine/rendering/rhi/rhi_command_list.h"
#include "engine/rendering/rhi/rhi_rendering.h"

#include <gtest/gtest.h>

namespace {

TEST(RhiDescriptors, ViewportDefaults) {
    const duct::rhi::Viewport vp;
    EXPECT_TRUE(vp.x == 0.0f);
    EXPECT_TRUE(vp.y == 0.0f);
    EXPECT_TRUE(vp.width == 0.0f);
    EXPECT_TRUE(vp.height == 0.0f);
    EXPECT_TRUE(vp.minDepth == 0.0f);
    EXPECT_TRUE(vp.maxDepth == 1.0f);
}

TEST(RhiDescriptors, ViewportCustom) {
    const duct::rhi::Viewport vp{100.0f, 200.0f, 800.0f, 600.0f, 0.1f, 0.9f};
    EXPECT_TRUE(vp.x == 100.0f);
    EXPECT_TRUE(vp.y == 200.0f);
    EXPECT_TRUE(vp.width == 800.0f);
    EXPECT_TRUE(vp.height == 600.0f);
    EXPECT_TRUE(vp.minDepth == 0.1f);
    EXPECT_TRUE(vp.maxDepth == 0.9f);
}

TEST(RhiDescriptors, ScissorRectDefaults) {
    const duct::rhi::ScissorRect rect;
    EXPECT_TRUE(rect.x == 0);
    EXPECT_TRUE(rect.y == 0);
    EXPECT_TRUE(rect.width == 0);
    EXPECT_TRUE(rect.height == 0);
}

TEST(RhiDescriptors, ScissorRectCustom) {
    const duct::rhi::ScissorRect rect{10, 20, 800, 600};
    EXPECT_TRUE(rect.x == 10);
    EXPECT_TRUE(rect.y == 20);
    EXPECT_TRUE(rect.width == 800);
    EXPECT_TRUE(rect.height == 600);
}

TEST(RhiDescriptors, RenderingInfoDefaults) {
    const duct::rhi::RenderingInfo info;
    EXPECT_TRUE(info.renderWidth == 0);
    EXPECT_TRUE(info.renderHeight == 0);
    EXPECT_TRUE(info.colorAttachment.target.kind ==
                duct::rhi::RenderingAttachmentTargetKind::Swapchain);
    EXPECT_TRUE(!info.colorAttachment.target.texture.IsValid());
    EXPECT_TRUE(info.colorAttachment.format == duct::rhi::Format::Undefined);
    EXPECT_TRUE(info.colorAttachment.finalState == duct::rhi::ResourceState::Present);
}

TEST(RhiDescriptors, RenderingInfoCustom) {
    const duct::rhi::RenderingInfo info{
        .colorAttachment =
            {
                .format = duct::rhi::Format::B8G8R8A8_UNorm,
                .clearColor = {0.1f, 0.2f, 0.3f, 1.0f},
            },
        .renderWidth = 1920,
        .renderHeight = 1080,
    };
    EXPECT_TRUE(info.renderWidth == 1920);
    EXPECT_TRUE(info.renderHeight == 1080);
    EXPECT_TRUE(info.colorAttachment.format == duct::rhi::Format::B8G8R8A8_UNorm);
}

TEST(RhiDescriptors, RenderingInfoTextureTarget) {
    const duct::rhi::TextureHandle texture{4, 1};
    const duct::rhi::RenderingInfo info{
        .colorAttachment =
            {
                .target = {.kind = duct::rhi::RenderingAttachmentTargetKind::Texture,
                           .texture = texture},
                .format = duct::rhi::Format::R16G16B16A16_SFloat,
                .finalState = duct::rhi::ResourceState::ShaderRead,
            },
        .renderWidth = 1280,
        .renderHeight = 720,
    };
    EXPECT_TRUE(info.colorAttachment.target.kind ==
                duct::rhi::RenderingAttachmentTargetKind::Texture);
    EXPECT_TRUE(info.colorAttachment.target.texture == texture);
    EXPECT_TRUE(info.colorAttachment.finalState == duct::rhi::ResourceState::ShaderRead);
    EXPECT_TRUE(info.colorAttachment.format == duct::rhi::Format::R16G16B16A16_SFloat);
}

TEST(RhiDescriptors, RenderingDepthAttachmentDefaults) {
    const duct::rhi::RenderingDepthAttachment depth;
    EXPECT_TRUE(depth.format == duct::rhi::Format::Undefined);
    EXPECT_TRUE(depth.clearDepth == 1.0f);
    EXPECT_TRUE(depth.loadOp == duct::rhi::LoadOp::Clear);
    EXPECT_TRUE(depth.storeOp == duct::rhi::StoreOp::DontCare);
    EXPECT_TRUE(depth.finalState == duct::rhi::ResourceState::DepthAttachment);
}

TEST(RhiDescriptors, RenderingInfoHasDepthDefaultsFalse) {
    const duct::rhi::RenderingInfo info;
    EXPECT_TRUE(!info.hasDepth);
    // Existing color defaults preserved.
    EXPECT_TRUE(info.renderWidth == 0);
    EXPECT_TRUE(info.renderHeight == 0);
    EXPECT_TRUE(info.colorAttachment.target.kind ==
                duct::rhi::RenderingAttachmentTargetKind::Swapchain);
    EXPECT_TRUE(info.colorAttachment.format == duct::rhi::Format::Undefined);
    EXPECT_TRUE(info.colorAttachment.finalState == duct::rhi::ResourceState::Present);
}

} // namespace
