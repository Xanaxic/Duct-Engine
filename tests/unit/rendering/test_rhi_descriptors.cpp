#include "engine/rendering/rhi/rhi_command_list.h"
#include "engine/rendering/rhi/rhi_rendering.h"

#include <cassert>

namespace {

void TestViewportDefaults() {
    const duct::rhi::Viewport vp;
    assert(vp.x == 0.0f);
    assert(vp.y == 0.0f);
    assert(vp.width == 0.0f);
    assert(vp.height == 0.0f);
    assert(vp.minDepth == 0.0f);
    assert(vp.maxDepth == 1.0f);
}

void TestViewportCustom() {
    const duct::rhi::Viewport vp{100.0f, 200.0f, 800.0f, 600.0f, 0.1f, 0.9f};
    assert(vp.x == 100.0f);
    assert(vp.y == 200.0f);
    assert(vp.width == 800.0f);
    assert(vp.height == 600.0f);
    assert(vp.minDepth == 0.1f);
    assert(vp.maxDepth == 0.9f);
}

void TestScissorRectDefaults() {
    const duct::rhi::ScissorRect rect;
    assert(rect.x == 0);
    assert(rect.y == 0);
    assert(rect.width == 0);
    assert(rect.height == 0);
}

void TestScissorRectCustom() {
    const duct::rhi::ScissorRect rect{10, 20, 800, 600};
    assert(rect.x == 10);
    assert(rect.y == 20);
    assert(rect.width == 800);
    assert(rect.height == 600);
}

void TestRenderingInfoDefaults() {
    const duct::rhi::RenderingInfo info;
    assert(info.renderWidth == 0);
    assert(info.renderHeight == 0);
    assert(info.colorAttachment.target.kind ==
           duct::rhi::RenderingAttachmentTargetKind::Swapchain);
    assert(!info.colorAttachment.target.texture.IsValid());
    assert(info.colorAttachment.format == duct::rhi::Format::Undefined);
    assert(info.colorAttachment.finalState == duct::rhi::ResourceState::Present);
}

void TestRenderingInfoCustom() {
    const duct::rhi::RenderingInfo info{
        .colorAttachment = {
            .format = duct::rhi::Format::B8G8R8A8_UNorm,
            .clearColor = {0.1f, 0.2f, 0.3f, 1.0f},
        },
        .renderWidth = 1920,
        .renderHeight = 1080,
    };
    assert(info.renderWidth == 1920);
    assert(info.renderHeight == 1080);
    assert(info.colorAttachment.format == duct::rhi::Format::B8G8R8A8_UNorm);
}

void TestRenderingInfoTextureTarget() {
    const duct::rhi::TextureHandle texture{4, 1};
    const duct::rhi::RenderingInfo info{
        .colorAttachment = {
            .target = {.kind = duct::rhi::RenderingAttachmentTargetKind::Texture,
                       .texture = texture},
            .format = duct::rhi::Format::R16G16B16A16_SFloat,
            .finalState = duct::rhi::ResourceState::ShaderRead,
        },
        .renderWidth = 1280,
        .renderHeight = 720,
    };
    assert(info.colorAttachment.target.kind == duct::rhi::RenderingAttachmentTargetKind::Texture);
    assert(info.colorAttachment.target.texture == texture);
    assert(info.colorAttachment.finalState == duct::rhi::ResourceState::ShaderRead);
    assert(info.colorAttachment.format == duct::rhi::Format::R16G16B16A16_SFloat);
}

void TestRenderingDepthAttachmentDefaults() {
    const duct::rhi::RenderingDepthAttachment depth;
    assert(depth.format == duct::rhi::Format::Undefined);
    assert(depth.clearDepth == 1.0f);
    assert(depth.loadOp == duct::rhi::LoadOp::Clear);
    assert(depth.storeOp == duct::rhi::StoreOp::DontCare);
    assert(depth.finalState == duct::rhi::ResourceState::DepthAttachment);
}

void TestRenderingInfoHasDepthDefaultsFalse() {
    const duct::rhi::RenderingInfo info;
    assert(!info.hasDepth);
    // Existing color defaults preserved.
    assert(info.renderWidth == 0);
    assert(info.renderHeight == 0);
    assert(info.colorAttachment.target.kind ==
           duct::rhi::RenderingAttachmentTargetKind::Swapchain);
    assert(info.colorAttachment.format == duct::rhi::Format::Undefined);
    assert(info.colorAttachment.finalState == duct::rhi::ResourceState::Present);
}

} // namespace

int main() {
    TestViewportDefaults();
    TestViewportCustom();
    TestScissorRectDefaults();
    TestScissorRectCustom();
    TestRenderingInfoDefaults();
    TestRenderingInfoCustom();
    TestRenderingInfoTextureTarget();
    TestRenderingDepthAttachmentDefaults();
    TestRenderingInfoHasDepthDefaultsFalse();
    return 0;
}
