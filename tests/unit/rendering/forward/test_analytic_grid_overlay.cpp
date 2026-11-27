#include "engine/rendering/overlays/analytic_grid_overlay.h"

#include "engine/rendering/frame_graph/frame_graph.h"
#include "engine/rendering/frame_graph/frame_graph_compile_plan.h"
#include "engine/rendering/render_core/render_graph_semantics.h"
#include "engine/rendering/rhi/rhi_resource_desc.h"
#include "engine/rendering/shader_system/shader_library.h"
#include "tests/shared/rendering/mock_rhi_device.h"

#include <gtest/gtest.h>

#include <array>
#include <cstdint>
#include <cstring>
#include <string>
#include <utility>
#include <vector>

#ifndef DUCT_SHADER_PACKAGE_ROOT
#define DUCT_SHADER_PACKAGE_ROOT "../../../../shaders"
#endif

namespace {

using duct::frame_graph::Graph;
using duct::frame_graph::ResourceHandle;
using duct::frame_graph::UseKind;
using duct::render_overlays::AnalyticGridConfig;
using duct::render_overlays::AnalyticGridPass;
using duct::rhi::ResourceState;
using duct::tests::rendering::MockDevice;

[[nodiscard]] auto MakeDisplayColorDesc() -> duct::frame_graph::TextureDesc {
    return duct::frame_graph::TextureDesc{
        .width = 1280,
        .height = 720,
        .usage = duct::rhi::TextureUsage::ColorAttachment,
        .format = duct::rhi::Format::R8G8B8A8_UNorm,
        .debugName = "test_viewport_color",
    };
}

[[nodiscard]] auto MakeSceneDepthDesc() -> duct::frame_graph::TextureDesc {
    return duct::frame_graph::TextureDesc{
        .width = 1280,
        .height = 720,
        .usage = duct::rhi::TextureUsage::DepthStencilAttachment,
        .format = duct::rhi::Format::D32_SFloat,
        .debugName = "test_scene_depth",
    };
}

[[nodiscard]] auto TestOverlayIdentity() -> duct::render::GraphBindingIdentity {
    return duct::render::GraphBindingIdentity{
        .frameSerial = duct::render::FrameSerial{.value = 1},
        .outputId = duct::render::OutputId{"editor.viewport"},
    };
}

[[nodiscard]] auto MakeDisplayColorBinding(const duct::frame_graph::Builder& builder,
                                           duct::frame_graph::ResourceHandle resource)
    -> duct::render::ColorGraphBinding {
    return duct::render::ColorGraphBinding{
        .texture =
            {
                .identity = TestOverlayIdentity(),
                .scope = builder.GetScope(),
                .resource = resource,
                .extent = {.width = 1280, .height = 720},
                .format = duct::rhi::Format::R8G8B8A8_UNorm,
                .sampleCount = 1,
            },
        .colorDomain = duct::render::ColorDomain::DisplayAcesUnorm,
    };
}

[[nodiscard]] auto MakeSceneDepthBinding(const duct::frame_graph::Builder& builder,
                                         duct::frame_graph::ResourceHandle resource)
    -> duct::render::DepthGraphBinding {
    return duct::render::DepthGraphBinding{
        .texture =
            {
                .identity = TestOverlayIdentity(),
                .scope = builder.GetScope(),
                .resource = resource,
                .extent = {.width = 1280, .height = 720},
                .format = duct::rhi::Format::D32_SFloat,
                .sampleCount = 1,
            },
        .depthConvention = duct::render::DepthConvention::ZeroToOneLessCompare,
    };
}

void AddInputs(Graph& graph, ResourceHandle color, ResourceHandle depth) {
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

TEST(AnalyticGridOverlay, CreateAndShutdownPairDeviceResources) {
    MockDevice device;
    auto shaderLibraryResult = duct::shader::Library::LoadFromPackageRoot(DUCT_SHADER_PACKAGE_ROOT);
    ASSERT_TRUE(shaderLibraryResult.IsOk()) << shaderLibraryResult.GetError().Message();
    auto shaderLibrary = std::move(shaderLibraryResult).Unwrap();
    auto pass = AnalyticGridPass::Create(duct::render_overlays::AnalyticGridPassCreateDesc{
        .device = &device,
        .shaderLibrary = &shaderLibrary,
    });
    ASSERT_TRUE(pass.IsOk()) << pass.GetError().Message();
    ASSERT_EQ(device.GetShaderCount(), 2U);
    ASSERT_EQ(device.GetPipelineCount(), 1U);

    pass.Unwrap()->Shutdown();

    for (std::uint32_t index = 1; index <= static_cast<std::uint32_t>(device.GetShaderCount());
         ++index) {
        EXPECT_TRUE(device.GetShaderDestroyed(index));
    }
    for (std::uint32_t index = 1; index <= static_cast<std::uint32_t>(device.GetPipelineCount());
         ++index) {
        EXPECT_TRUE(device.GetPipelineDestroyed(index));
    }
}

TEST(AnalyticGridOverlay, RejectsInvalidConfig) {
    AnalyticGridConfig config;

    config.minorSpacing = 0.0F;
    EXPECT_TRUE(duct::render_overlays::ValidateAnalyticGridConfig(config).IsErr());
    config.minorSpacing = 1.0F;

    config.majorLineEvery = 0;
    EXPECT_TRUE(duct::render_overlays::ValidateAnalyticGridConfig(config).IsErr());
    config.majorLineEvery = 10;

    config.fadeStart = config.halfExtent;
    EXPECT_TRUE(duct::render_overlays::ValidateAnalyticGridConfig(config).IsErr());
    config.fadeStart = 350.0F;

    config.axisUColor.x = 1.5F;
    EXPECT_TRUE(duct::render_overlays::ValidateAnalyticGridConfig(config).IsErr());
}

TEST(AnalyticGridOverlay, RequiresViewportColor) {
    MockDevice device;
    auto shaderLibraryResult = duct::shader::Library::LoadFromPackageRoot(DUCT_SHADER_PACKAGE_ROOT);
    ASSERT_TRUE(shaderLibraryResult.IsOk()) << shaderLibraryResult.GetError().Message();
    auto shaderLibrary = std::move(shaderLibraryResult).Unwrap();
    auto pass = AnalyticGridPass::Create(duct::render_overlays::AnalyticGridPassCreateDesc{
        .device = &device,
        .shaderLibrary = &shaderLibrary,
    });
    ASSERT_TRUE(pass.IsOk()) << pass.GetError().Message();
    Graph graph;
    const std::array configs{duct::render_overlays::AnalyticGridViewConfig{
        TestOverlayIdentity().outputId, AnalyticGridConfig{}}};
    ASSERT_TRUE(pass.Unwrap()->SetConfigs(configs).IsOk());
    duct::render::OverlayFrameContext context{.frameGraph = graph,
                                              .expectedIdentity = TestOverlayIdentity()};

    auto build = pass.Unwrap()->Build(context);

    ASSERT_TRUE(build.IsErr());
    EXPECT_EQ(build.GetError().Code(), duct::ErrorCode::InvalidData);
    pass.Unwrap()->Shutdown();
}

TEST(AnalyticGridOverlay, DeclaresViewportColorAndDepthReadAttachments) {
    MockDevice device;
    auto shaderLibraryResult = duct::shader::Library::LoadFromPackageRoot(DUCT_SHADER_PACKAGE_ROOT);
    ASSERT_TRUE(shaderLibraryResult.IsOk()) << shaderLibraryResult.GetError().Message();
    auto shaderLibrary = std::move(shaderLibraryResult).Unwrap();
    auto pass = AnalyticGridPass::Create(duct::render_overlays::AnalyticGridPassCreateDesc{
        .device = &device,
        .shaderLibrary = &shaderLibrary,
    });
    ASSERT_TRUE(pass.IsOk()) << pass.GetError().Message();

    const std::array configs{duct::render_overlays::AnalyticGridViewConfig{
        TestOverlayIdentity().outputId, AnalyticGridConfig{}}};
    ASSERT_TRUE(pass.Unwrap()->SetConfigs(configs).IsOk());

    Graph graph;
    auto& builder = graph.GetBuilder();
    auto color = builder.CreateTexture(MakeDisplayColorDesc());
    ASSERT_TRUE(color.IsOk()) << color.GetError().Message();
    auto depth = builder.CreateTexture(MakeSceneDepthDesc());
    ASSERT_TRUE(depth.IsOk()) << depth.GetError().Message();
    AddInputs(graph, color.Unwrap(), depth.Unwrap());

    duct::render::OverlayFrameContext context{
        .frameGraph = graph,
        .expectedIdentity = TestOverlayIdentity(),
        .sceneDepth = MakeSceneDepthBinding(graph.GetBuilder(), depth.Unwrap()),
        .displayColor = MakeDisplayColorBinding(graph.GetBuilder(), color.Unwrap()),
        .viewProjectionMatrix = duct::math::float4x4::Identity(),
    };

    auto build = pass.Unwrap()->Build(context);
    ASSERT_TRUE(build.IsOk()) << build.GetError().Message();
    auto compile = graph.Compile();
    ASSERT_TRUE(compile.IsOk()) << compile.GetError().Message();
    auto planResult = graph.GetCompilePlan();
    ASSERT_TRUE(planResult.IsOk()) << planResult.GetError().Message();
    const auto& plan = planResult.Unwrap().get();
    ASSERT_EQ(plan.passes.size(), 2U);
    const auto& overlay = plan.passes[1];
    EXPECT_EQ(overlay.name, "analytic_grid_overlay/editor.viewport");
    ASSERT_EQ(device.GetGraphicsPipelineFormats().size(), 1U);
    EXPECT_EQ(device.GetGraphicsPipelineFormats().front(), duct::rhi::Format::R8G8B8A8_UNorm);

    const auto colorAttachments = duct::frame_graph::GetColorAttachments(overlay);
    ASSERT_EQ(colorAttachments.size(), 1U);
    EXPECT_EQ(colorAttachments[0].resource, color.Unwrap());
    EXPECT_EQ(colorAttachments[0].state, ResourceState::ColorAttachment);
    EXPECT_EQ(colorAttachments[0].loadOp, duct::rhi::LoadOp::Load);
    EXPECT_EQ(colorAttachments[0].storeOp, duct::rhi::StoreOp::Store);

    const auto depthAttachments = duct::frame_graph::GetDepthAttachments(overlay);
    ASSERT_EQ(depthAttachments.size(), 1U);
    EXPECT_EQ(depthAttachments[0].resource, depth.Unwrap());
    EXPECT_EQ(depthAttachments[0].kind, UseKind::DepthReadAttachment);
    EXPECT_EQ(depthAttachments[0].state, ResourceState::DepthRead);
    EXPECT_EQ(depthAttachments[0].loadOp, duct::rhi::LoadOp::Load);
    EXPECT_EQ(depthAttachments[0].storeOp, duct::rhi::StoreOp::None);

    pass.Unwrap()->Shutdown();

    for (std::uint32_t index = 1; index <= static_cast<std::uint32_t>(device.GetPipelineCount());
         ++index) {
        EXPECT_TRUE(device.GetPipelineDestroyed(index));
    }
    for (std::uint32_t index = 1; index <= static_cast<std::uint32_t>(device.GetShaderCount());
         ++index) {
        EXPECT_TRUE(device.GetShaderDestroyed(index));
    }
}

TEST(AnalyticGridOverlay, RejectsSceneLinearColorAsViewportColor) {
    MockDevice device;
    auto shaderLibraryResult = duct::shader::Library::LoadFromPackageRoot(DUCT_SHADER_PACKAGE_ROOT);
    ASSERT_TRUE(shaderLibraryResult.IsOk()) << shaderLibraryResult.GetError().Message();
    auto shaderLibrary = std::move(shaderLibraryResult).Unwrap();
    auto pass = AnalyticGridPass::Create(duct::render_overlays::AnalyticGridPassCreateDesc{
        .device = &device,
        .shaderLibrary = &shaderLibrary,
    });
    ASSERT_TRUE(pass.IsOk()) << pass.GetError().Message();

    const std::array configs{duct::render_overlays::AnalyticGridViewConfig{
        TestOverlayIdentity().outputId, AnalyticGridConfig{}}};
    ASSERT_TRUE(pass.Unwrap()->SetConfigs(configs).IsOk());

    Graph graph;
    auto& builder = graph.GetBuilder();
    auto color = builder.CreateTexture(MakeDisplayColorDesc());
    ASSERT_TRUE(color.IsOk()) << color.GetError().Message();
    auto depth = builder.CreateTexture(MakeSceneDepthDesc());
    ASSERT_TRUE(depth.IsOk()) << depth.GetError().Message();
    AddInputs(graph, color.Unwrap(), depth.Unwrap());

    auto displayColor = MakeDisplayColorBinding(graph.GetBuilder(), color.Unwrap());
    displayColor.colorDomain = duct::render::ColorDomain::SceneLinearHdr;
    duct::render::OverlayFrameContext context{
        .frameGraph = graph,
        .expectedIdentity = TestOverlayIdentity(),
        .sceneDepth = MakeSceneDepthBinding(graph.GetBuilder(), depth.Unwrap()),
        .displayColor = displayColor,
        .viewProjectionMatrix = duct::math::float4x4::Identity(),
    };

    auto build = pass.Unwrap()->Build(context);
    ASSERT_TRUE(build.IsErr());
    EXPECT_NE(std::string(build.GetError().Message()).find("color domain"), std::string::npos);
    pass.Unwrap()->Shutdown();
}

TEST(AnalyticGridOverlay, RequiresMatchingFrameGraphResourceFormats) {
    MockDevice device;
    auto shaderLibraryResult = duct::shader::Library::LoadFromPackageRoot(DUCT_SHADER_PACKAGE_ROOT);
    ASSERT_TRUE(shaderLibraryResult.IsOk()) << shaderLibraryResult.GetError().Message();
    auto shaderLibrary = std::move(shaderLibraryResult).Unwrap();
    auto pass = AnalyticGridPass::Create(duct::render_overlays::AnalyticGridPassCreateDesc{
        .device = &device,
        .shaderLibrary = &shaderLibrary,
    });
    ASSERT_TRUE(pass.IsOk()) << pass.GetError().Message();

    const std::array configs{duct::render_overlays::AnalyticGridViewConfig{
        TestOverlayIdentity().outputId, AnalyticGridConfig{}}};
    ASSERT_TRUE(pass.Unwrap()->SetConfigs(configs).IsOk());

    Graph graph;
    auto& builder = graph.GetBuilder();
    auto color = builder.CreateTexture(MakeDisplayColorDesc());
    ASSERT_TRUE(color.IsOk()) << color.GetError().Message();
    auto depth = builder.CreateTexture(MakeSceneDepthDesc());
    ASSERT_TRUE(depth.IsOk()) << depth.GetError().Message();
    AddInputs(graph, color.Unwrap(), depth.Unwrap());

    auto displayColor = MakeDisplayColorBinding(graph.GetBuilder(), color.Unwrap());
    displayColor.texture.format = duct::rhi::Format::B8G8R8A8_UNorm;
    duct::render::OverlayFrameContext context{
        .frameGraph = graph,
        .expectedIdentity = TestOverlayIdentity(),
        .sceneDepth = MakeSceneDepthBinding(graph.GetBuilder(), depth.Unwrap()),
        .displayColor = displayColor,
        .viewProjectionMatrix = duct::math::float4x4::Identity(),
    };

    auto mismatched = context;
    mismatched.sceneDepth->texture.extent.width -= 1;
    auto extentError = pass.Unwrap()->Build(mismatched);
    ASSERT_TRUE(extentError.IsErr());
    EXPECT_NE(extentError.GetError().Message().find("matching single-sample"), std::string::npos);
    auto multisampled = context;
    multisampled.sceneDepth->texture.sampleCount = 4;
    auto sampleError = pass.Unwrap()->Build(multisampled);
    ASSERT_TRUE(sampleError.IsErr());
    EXPECT_NE(sampleError.GetError().Message().find("matching single-sample"), std::string::npos);
    auto build = pass.Unwrap()->Build(context);
    EXPECT_TRUE(build.IsErr());
    EXPECT_NE(std::string(build.GetError().Message()).find("format does not match"),
              std::string::npos);
    pass.Unwrap()->Shutdown();
}

} // namespace

TEST(AnalyticGridOverlay, SharedPipelineCapturesIndependentAxisPlanesForTwoViews) {
    duct::tests::rendering::MockCommandList commands;
    MockDevice device;
    auto library = duct::shader::Library::LoadFromPackageRoot(DUCT_SHADER_PACKAGE_ROOT);
    ASSERT_TRUE(library.IsOk());
    auto created =
        AnalyticGridPass::Create({.device = &device, .shaderLibrary = &library.Unwrap()});
    ASSERT_TRUE(created.IsOk());
    auto pass = std::move(created).Unwrap();
    Graph graph;
    auto& builder = graph.GetBuilder();
    AnalyticGridConfig frontConfig;
    frontConfig.plane = duct::render_overlays::GridPlane::XY;
    frontConfig.planeOffset = 2.0F;
    AnalyticGridConfig backConfig;
    backConfig.plane = duct::render_overlays::GridPlane::ZY;
    backConfig.planeOffset = -3.0F;
    const std::array configs{
        duct::render_overlays::AnalyticGridViewConfig{{"grid.front"}, frontConfig},
        duct::render_overlays::AnalyticGridViewConfig{{"grid.back"}, backConfig}};
    ASSERT_TRUE(pass->SetConfigs(configs).IsOk());
    for (const std::string id : {"grid.front", "grid.back"}) {
        const auto color = builder.CreateTexture(MakeDisplayColorDesc()).Unwrap();
        const auto depth = builder.CreateTexture(MakeSceneDepthDesc()).Unwrap();
        ASSERT_TRUE(builder
                        .BeginPass("scene/" + id, duct::frame_graph::PassType::Graphics,
                                   [](duct::frame_graph::ExecuteContext&) {
                                       return duct::Result<void>::Ok();
                                   })
                        .IsOk());
        ASSERT_TRUE(
            builder.SetColorAttachment(color, duct::rhi::LoadOp::Clear, duct::rhi::StoreOp::Store)
                .IsOk());
        ASSERT_TRUE(
            builder.SetDepthAttachment(depth, duct::rhi::LoadOp::Clear, duct::rhi::StoreOp::Store)
                .IsOk());
        auto colorBinding = MakeDisplayColorBinding(builder, color);
        auto depthBinding = MakeSceneDepthBinding(builder, depth);
        colorBinding.texture.identity.outputId = {id};
        depthBinding.texture.identity.outputId = {id};
        duct::render::OverlayFrameContext context{.frameGraph = graph,
                                                  .expectedIdentity = colorBinding.texture.identity,
                                                  .sceneDepth = depthBinding,
                                                  .displayColor = colorBinding};
        auto built = pass->Build(context);
        ASSERT_TRUE(built.IsOk()) << built.GetError().Message();
        ASSERT_TRUE(builder
                        .BeginPass("consume/" + id, duct::frame_graph::PassType::Graphics,
                                   [](duct::frame_graph::ExecuteContext&) {
                                       return duct::Result<void>::Ok();
                                   },
                                   {.hasSideEffects = true})
                        .IsOk());
        ASSERT_TRUE(builder
                        .Read(color, duct::rhi::ResourceState::ShaderRead,
                              duct::frame_graph::FrameAccessStage::FragmentShader,
                              duct::frame_graph::FrameQueueIntent::Graphics)
                        .IsOk());
    }
    // MockDevice counts the shared pipeline layout and graphics PSO in one handle namespace.
    EXPECT_EQ(device.GetPipelineCount(), 2U);
    ASSERT_TRUE(graph.Compile().IsOk());
    duct::frame_graph::Physicalization physical;
    for (const auto& resource : builder.GetResourceDeclarations()) {
        auto texture = device.CreateTexture({.width = resource.desc.width,
                                             .height = resource.desc.height,
                                             .format = resource.desc.format,
                                             .usage = resource.desc.usage});
        ASSERT_TRUE(texture.IsOk());
        physical.textureHandles.emplace(resource.handle, texture.Unwrap());
    }
    auto executed = graph.Execute(device, commands, physical);
    ASSERT_TRUE(executed.IsOk()) << executed.GetError().Message();
    ASSERT_EQ(commands.recordedPushConstants.size(), 2U);
    EXPECT_NE(commands.recordedPushConstants[0], commands.recordedPushConstants[1]);
    // The shader ABI is mat4, originExtent, spacingFadeLine, packedColors, cameraPosition.
    std::array<float, 32> frontConstants{};
    std::array<float, 32> backConstants{};
    ASSERT_EQ(commands.recordedPushConstants[0].size(), sizeof(frontConstants));
    ASSERT_EQ(commands.recordedPushConstants[1].size(), sizeof(backConstants));
    std::memcpy(frontConstants.data(), commands.recordedPushConstants[0].data(),
                sizeof(frontConstants));
    std::memcpy(backConstants.data(), commands.recordedPushConstants[1].data(),
                sizeof(backConstants));
    EXPECT_FLOAT_EQ(frontConstants[18], 2.0F); // XY normal is Z.
    EXPECT_FLOAT_EQ(backConstants[16], -3.0F); // ZY normal is X.
    EXPECT_FLOAT_EQ(frontConstants[31], 1.0F); // Shader selects XY.
    EXPECT_FLOAT_EQ(backConstants[31], 2.0F);  // Shader selects ZY.
    graph.Reset();
    for (const auto& [resource, texture] : physical.textureHandles) {
        device.DestroyTexture(texture);
    }
    pass->Shutdown();
}

TEST(AnalyticGridOverlay, ReplacingTableRemovesDisappearedViewAndRequiresItsOwnConfig) {
    MockDevice device;
    auto library = duct::shader::Library::LoadFromPackageRoot(DUCT_SHADER_PACKAGE_ROOT);
    ASSERT_TRUE(library.IsOk());
    auto created =
        AnalyticGridPass::Create({.device = &device, .shaderLibrary = &library.Unwrap()});
    ASSERT_TRUE(created.IsOk());
    auto pass = std::move(created).Unwrap();
    AnalyticGridConfig config;
    config.visible = false;
    const std::array configs{
        duct::render_overlays::AnalyticGridViewConfig{{"grid.configured"}, config}};
    ASSERT_TRUE(pass->SetConfigs(configs).IsOk());
    Graph graph;
    duct::render::OverlayFrameContext context{
        .frameGraph = graph,
        .expectedIdentity = TestOverlayIdentity(),
    };

    auto built = pass->Build(context);

    ASSERT_TRUE(built.IsErr());
    EXPECT_EQ(built.GetError().Code(), duct::ErrorCode::InvalidState);
    EXPECT_NE(std::string(built.GetError().Message()).find("editor.viewport"), std::string::npos);
    context.expectedIdentity.outputId = {"grid.configured"};
    ASSERT_TRUE(pass->Build(context).IsOk());
    ASSERT_TRUE(pass->SetConfigs({}).IsOk());
    auto removed = pass->Build(context);
    ASSERT_TRUE(removed.IsErr());
    EXPECT_EQ(removed.GetError().Code(), duct::ErrorCode::InvalidState);
    pass->Shutdown();
}
