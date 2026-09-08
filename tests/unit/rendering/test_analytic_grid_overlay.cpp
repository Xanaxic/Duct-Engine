#include "engine/rendering/overlays/analytic_grid_overlay.h"

#include "engine/rendering/frame_graph/frame_graph.h"
#include "engine/rendering/frame_graph/frame_graph_compile_plan.h"
#include "engine/rendering/render_core/render_graph_semantics.h"
#include "engine/rendering/rhi/rhi_resource_desc.h"
#include "engine/rendering/shader_system/shader_library.h"
#include "tests/shared/rendering/mock_rhi_device.h"

#include <gtest/gtest.h>

#include <string>
#include <utility>

#ifndef DUCT_SHADER_PACKAGE_ROOT
#define DUCT_SHADER_PACKAGE_ROOT "../../../../shaders"
#endif

namespace {

using duct::frame_graph::FrameGraph;
using duct::frame_graph::FrameGraphUseKind;
using duct::frame_graph::FrameResourceState;
using duct::frame_graph::ResourceHandle;
using duct::render_overlays::AnalyticGridOverlayConfig;
using duct::render_overlays::AnalyticGridOverlayPass;
using duct::tests::rendering::MockDevice;

[[nodiscard]] auto MakeSceneColorDesc() -> duct::frame_graph::FrameGraphTextureDesc {
    return duct::frame_graph::FrameGraphTextureDesc{
        .width = 1280,
        .height = 720,
        .usage = duct::rhi::TextureUsage::ColorAttachment,
        .format = duct::rhi::Format::R16G16B16A16_SFloat,
        .debugName = "test_scene_color",
    };
}

[[nodiscard]] auto MakeSceneDepthDesc() -> duct::frame_graph::FrameGraphTextureDesc {
    return duct::frame_graph::FrameGraphTextureDesc{
        .width = 1280,
        .height = 720,
        .usage = duct::rhi::TextureUsage::DepthStencilAttachment,
        .format = duct::rhi::Format::D32_SFloat,
        .debugName = "test_scene_depth",
    };
}

[[nodiscard]] auto TestOverlayIdentity() -> duct::render::RenderGraphBindingIdentity {
    return duct::render::RenderGraphBindingIdentity{
        .frameSerial = duct::render::RenderFrameSerial{.value = 1},
        .outputId = duct::render::RenderOutputId{"editor.viewport"},
    };
}

[[nodiscard]] auto MakeSceneColorBinding(const duct::frame_graph::FrameGraphBuilder& builder,
                                         duct::frame_graph::ResourceHandle resource)
    -> duct::render::RenderColorGraphBinding {
    return duct::render::RenderColorGraphBinding{
        .texture =
            {
                .identity = TestOverlayIdentity(),
                .scope = builder.GetScope(),
                .resource = resource,
                .extent = {.width = 1280, .height = 720},
                .format = duct::rhi::Format::R16G16B16A16_SFloat,
                .sampleCount = 1,
            },
        .colorDomain = duct::render::RenderColorDomain::SceneLinearHdr,
    };
}

[[nodiscard]] auto MakeSceneDepthBinding(const duct::frame_graph::FrameGraphBuilder& builder,
                                         duct::frame_graph::ResourceHandle resource)
    -> duct::render::RenderDepthGraphBinding {
    return duct::render::RenderDepthGraphBinding{
        .texture =
            {
                .identity = TestOverlayIdentity(),
                .scope = builder.GetScope(),
                .resource = resource,
                .extent = {.width = 1280, .height = 720},
                .format = duct::rhi::Format::D32_SFloat,
                .sampleCount = 1,
            },
        .depthConvention = duct::render::RenderDepthConvention::ZeroToOneLessCompare,
    };
}

void AddScenePass(FrameGraph& graph, ResourceHandle color, ResourceHandle depth) {
    auto& builder = graph.GetBuilder();
    auto pass = builder.BeginPass("scene_color", duct::frame_graph::PassType::Graphics,
                                  [](duct::frame_graph::ExecuteContext&) -> duct::Result<void> {
                                      return duct::Result<void>::Ok();
                                  });
    ASSERT_TRUE(pass.IsOk()) << pass.GetError().Message();
    auto colorAttachment =
        builder.SetColorAttachment(color, duct::rhi::LoadOp::Clear, duct::rhi::StoreOp::Store);
    ASSERT_TRUE(colorAttachment.IsOk()) << colorAttachment.GetError().Message();
    auto depthAttachment =
        builder.SetDepthAttachment(depth, duct::rhi::LoadOp::Clear, duct::rhi::StoreOp::Store);
    ASSERT_TRUE(depthAttachment.IsOk()) << depthAttachment.GetError().Message();
}

TEST(AnalyticGridOverlay, RejectsInvalidConfig) {
    AnalyticGridOverlayConfig config;

    config.minorSpacing = 0.0F;
    EXPECT_TRUE(duct::render_overlays::ValidateAnalyticGridOverlayConfig(config).IsErr());
    config.minorSpacing = 1.0F;

    config.majorLineEvery = 0;
    EXPECT_TRUE(duct::render_overlays::ValidateAnalyticGridOverlayConfig(config).IsErr());
    config.majorLineEvery = 10;

    config.fadeStart = config.halfExtent;
    EXPECT_TRUE(duct::render_overlays::ValidateAnalyticGridOverlayConfig(config).IsErr());
    config.fadeStart = 350.0F;

    config.axisXColor.x = 1.5F;
    EXPECT_TRUE(duct::render_overlays::ValidateAnalyticGridOverlayConfig(config).IsErr());
}

TEST(AnalyticGridOverlay, RejectsPostTonemapPhase) {
    MockDevice device;
    auto shaderLibraryResult =
        duct::shader::ShaderLibrary::LoadFromPackageRoot(DUCT_SHADER_PACKAGE_ROOT);
    ASSERT_TRUE(shaderLibraryResult.IsOk()) << shaderLibraryResult.GetError().Message();
    auto shaderLibrary = std::move(shaderLibraryResult).Unwrap();
    auto pass =
        AnalyticGridOverlayPass::Create(duct::render_overlays::AnalyticGridOverlayPassCreateDesc{
            .device = &device,
            .shaderLibrary = &shaderLibrary,
        });
    ASSERT_TRUE(pass.IsOk()) << pass.GetError().Message();
    FrameGraph graph;
    duct::render::RenderOverlayFrameContext context{.frameGraph = graph};

    auto build =
        pass.Unwrap()->Build(context, duct::render::RenderOverlayPhase::ViewportColorAfterTonemap);

    ASSERT_TRUE(build.IsErr());
    EXPECT_EQ(build.GetError().Code(), duct::ErrorCode::InvalidData);
    pass.Unwrap()->Shutdown();
}

TEST(AnalyticGridOverlay, DeclaresSceneColorAndDepthReadAttachments) {
    MockDevice device;
    auto shaderLibraryResult =
        duct::shader::ShaderLibrary::LoadFromPackageRoot(DUCT_SHADER_PACKAGE_ROOT);
    ASSERT_TRUE(shaderLibraryResult.IsOk()) << shaderLibraryResult.GetError().Message();
    auto shaderLibrary = std::move(shaderLibraryResult).Unwrap();
    auto pass =
        AnalyticGridOverlayPass::Create(duct::render_overlays::AnalyticGridOverlayPassCreateDesc{
            .device = &device,
            .shaderLibrary = &shaderLibrary,
        });
    ASSERT_TRUE(pass.IsOk()) << pass.GetError().Message();

    FrameGraph graph;
    auto& builder = graph.GetBuilder();
    auto color = builder.CreateTexture(MakeSceneColorDesc());
    ASSERT_TRUE(color.IsOk()) << color.GetError().Message();
    auto depth = builder.CreateTexture(MakeSceneDepthDesc());
    ASSERT_TRUE(depth.IsOk()) << depth.GetError().Message();
    AddScenePass(graph, color.Unwrap(), depth.Unwrap());

    duct::render::RenderOverlayFrameContext context{
        .frameGraph = graph,
        .expectedIdentity = TestOverlayIdentity(),
        .sceneColor = MakeSceneColorBinding(graph.GetBuilder(), color.Unwrap()),
        .sceneDepth = MakeSceneDepthBinding(graph.GetBuilder(), depth.Unwrap()),
        .viewProjectionMatrix = duct::math::float4x4::Identity(),
    };

    auto build =
        pass.Unwrap()->Build(context, duct::render::RenderOverlayPhase::SceneColorBeforeTonemap);
    ASSERT_TRUE(build.IsOk()) << build.GetError().Message();
    auto compile = graph.Compile();
    ASSERT_TRUE(compile.IsOk()) << compile.GetError().Message();
    auto planResult = graph.GetCompilePlan();
    ASSERT_TRUE(planResult.IsOk()) << planResult.GetError().Message();
    const auto& plan = planResult.Unwrap().get();
    ASSERT_EQ(plan.passes.size(), 2U);
    const auto& overlay = plan.passes[1];
    EXPECT_EQ(overlay.name, "analytic_grid_overlay");

    const auto colorAttachments = duct::frame_graph::GetColorAttachments(overlay);
    ASSERT_EQ(colorAttachments.size(), 1U);
    EXPECT_EQ(colorAttachments[0].resource, color.Unwrap());
    EXPECT_EQ(colorAttachments[0].state, FrameResourceState::ColorAttachment);
    EXPECT_EQ(colorAttachments[0].loadOp, duct::rhi::LoadOp::Load);
    EXPECT_EQ(colorAttachments[0].storeOp, duct::rhi::StoreOp::Store);

    const auto depthAttachments = duct::frame_graph::GetDepthAttachments(overlay);
    ASSERT_EQ(depthAttachments.size(), 1U);
    EXPECT_EQ(depthAttachments[0].resource, depth.Unwrap());
    EXPECT_EQ(depthAttachments[0].kind, FrameGraphUseKind::DepthReadAttachment);
    EXPECT_EQ(depthAttachments[0].state, FrameResourceState::DepthRead);
    EXPECT_EQ(depthAttachments[0].loadOp, duct::rhi::LoadOp::Load);
    EXPECT_EQ(depthAttachments[0].storeOp, duct::rhi::StoreOp::None);

    pass.Unwrap()->Shutdown();
}

TEST(AnalyticGridOverlay, RejectsDisplayColorBoundAsSceneColor) {
    MockDevice device;
    auto shaderLibraryResult =
        duct::shader::ShaderLibrary::LoadFromPackageRoot(DUCT_SHADER_PACKAGE_ROOT);
    ASSERT_TRUE(shaderLibraryResult.IsOk()) << shaderLibraryResult.GetError().Message();
    auto shaderLibrary = std::move(shaderLibraryResult).Unwrap();
    auto pass =
        AnalyticGridOverlayPass::Create(duct::render_overlays::AnalyticGridOverlayPassCreateDesc{
            .device = &device,
            .shaderLibrary = &shaderLibrary,
        });
    ASSERT_TRUE(pass.IsOk()) << pass.GetError().Message();

    FrameGraph graph;
    auto& builder = graph.GetBuilder();
    auto color = builder.CreateTexture(MakeSceneColorDesc());
    ASSERT_TRUE(color.IsOk()) << color.GetError().Message();
    auto depth = builder.CreateTexture(MakeSceneDepthDesc());
    ASSERT_TRUE(depth.IsOk()) << depth.GetError().Message();
    AddScenePass(graph, color.Unwrap(), depth.Unwrap());

    auto sceneColor = MakeSceneColorBinding(graph.GetBuilder(), color.Unwrap());
    sceneColor.colorDomain = duct::render::RenderColorDomain::DisplayAcesUnorm;
    duct::render::RenderOverlayFrameContext context{
        .frameGraph = graph,
        .expectedIdentity = TestOverlayIdentity(),
        .sceneColor = sceneColor,
        .sceneDepth = MakeSceneDepthBinding(graph.GetBuilder(), depth.Unwrap()),
        .viewProjectionMatrix = duct::math::float4x4::Identity(),
    };

    auto build =
        pass.Unwrap()->Build(context, duct::render::RenderOverlayPhase::SceneColorBeforeTonemap);
    ASSERT_TRUE(build.IsErr());
    EXPECT_NE(std::string(build.GetError().Message()).find("color domain"), std::string::npos);
    pass.Unwrap()->Shutdown();
}

TEST(AnalyticGridOverlay, RequiresMatchingFrameGraphResourceFormats) {
    MockDevice device;
    auto shaderLibraryResult =
        duct::shader::ShaderLibrary::LoadFromPackageRoot(DUCT_SHADER_PACKAGE_ROOT);
    ASSERT_TRUE(shaderLibraryResult.IsOk()) << shaderLibraryResult.GetError().Message();
    auto shaderLibrary = std::move(shaderLibraryResult).Unwrap();
    auto pass =
        AnalyticGridOverlayPass::Create(duct::render_overlays::AnalyticGridOverlayPassCreateDesc{
            .device = &device,
            .shaderLibrary = &shaderLibrary,
        });
    ASSERT_TRUE(pass.IsOk()) << pass.GetError().Message();

    FrameGraph graph;
    auto& builder = graph.GetBuilder();
    auto color = builder.CreateTexture(MakeSceneColorDesc());
    ASSERT_TRUE(color.IsOk()) << color.GetError().Message();
    auto depth = builder.CreateTexture(MakeSceneDepthDesc());
    ASSERT_TRUE(depth.IsOk()) << depth.GetError().Message();
    AddScenePass(graph, color.Unwrap(), depth.Unwrap());

    auto sceneColor = MakeSceneColorBinding(graph.GetBuilder(), color.Unwrap());
    sceneColor.texture.format = duct::rhi::Format::R8G8B8A8_UNorm;
    duct::render::RenderOverlayFrameContext context{
        .frameGraph = graph,
        .expectedIdentity = TestOverlayIdentity(),
        .sceneColor = sceneColor,
        .sceneDepth = MakeSceneDepthBinding(graph.GetBuilder(), depth.Unwrap()),
        .viewProjectionMatrix = duct::math::float4x4::Identity(),
    };

    auto build =
        pass.Unwrap()->Build(context, duct::render::RenderOverlayPhase::SceneColorBeforeTonemap);
    EXPECT_TRUE(build.IsErr());
    EXPECT_NE(std::string(build.GetError().Message()).find("format does not match"),
              std::string::npos);
    pass.Unwrap()->Shutdown();
}

} // namespace
