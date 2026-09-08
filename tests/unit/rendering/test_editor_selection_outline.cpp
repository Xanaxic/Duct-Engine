#include "engine/rendering/frame_graph/frame_graph.h"
#include "engine/rendering/overlays/editor_selection_outline.h"
#include "engine/rendering/render_core/object_mask.h"
#include "engine/rendering/render_core/render_graph_semantics.h"
#include "engine/rendering/shader_system/shader_library.h"
#include "tests/shared/rendering/mock_rhi_device.h"

#include <gtest/gtest.h>

#include <array>
#include <cstdint>
#include <string>
#include <string_view>
#include <utility>

namespace {

constexpr float kSelectedClassThreshold = 0.5F;
constexpr float kReferenceDepthBias = 0.0005F;

[[nodiscard]] auto TestOverlayIdentity() -> duct::render::RenderGraphBindingIdentity {
    return duct::render::RenderGraphBindingIdentity{
        .frameSerial = duct::render::RenderFrameSerial{.value = 1},
        .outputId = duct::render::RenderOutputId{"editor.viewport"},
    };
}

[[nodiscard]] auto MakeSceneColorBinding(const duct::frame_graph::FrameGraphBuilder& builder,
                                         duct::frame_graph::ResourceHandle resource,
                                         std::uint32_t extent = 64)
    -> duct::render::RenderColorGraphBinding {
    return duct::render::RenderColorGraphBinding{
        .texture =
            {
                .identity = TestOverlayIdentity(),
                .scope = builder.GetScope(),
                .resource = resource,
                .extent = {.width = extent, .height = extent},
                .format = duct::rhi::Format::R16G16B16A16_SFloat,
                .sampleCount = 1,
            },
        .colorDomain = duct::render::RenderColorDomain::SceneLinearHdr,
    };
}

[[nodiscard]] auto MakeSceneDepthBinding(const duct::frame_graph::FrameGraphBuilder& builder,
                                         duct::frame_graph::ResourceHandle resource,
                                         std::uint32_t extent = 64)
    -> duct::render::RenderDepthGraphBinding {
    return duct::render::RenderDepthGraphBinding{
        .texture =
            {
                .identity = TestOverlayIdentity(),
                .scope = builder.GetScope(),
                .resource = resource,
                .extent = {.width = extent, .height = extent},
                .format = duct::rhi::Format::D32_SFloat,
                .sampleCount = 1,
            },
        .depthConvention = duct::render::RenderDepthConvention::ZeroToOneLessCompare,
    };
}

[[nodiscard]] auto MakeDisplayColorBinding(const duct::frame_graph::FrameGraphBuilder& builder,
                                           duct::frame_graph::ResourceHandle resource,
                                           std::uint32_t extent = 64)
    -> duct::render::RenderColorGraphBinding {
    return duct::render::RenderColorGraphBinding{
        .texture =
            {
                .identity = TestOverlayIdentity(),
                .scope = builder.GetScope(),
                .resource = resource,
                .extent = {.width = extent, .height = extent},
                .format = duct::rhi::Format::R8G8B8A8_UNorm,
                .sampleCount = 1,
            },
        .colorDomain = duct::render::RenderColorDomain::DisplayAcesUnorm,
    };
}

[[nodiscard]] auto
MakeObjectMaskBindings(const duct::frame_graph::FrameGraphBuilder& builder,
                       duct::frame_graph::ResourceHandle depth,
                       duct::frame_graph::ResourceHandle selectionClass,
                       duct::render::RenderGraphBindingIdentity identity = TestOverlayIdentity(),
                       std::uint32_t extent = 64) -> duct::render::ObjectMaskBindings {
    return duct::render::ObjectMaskBindings{
        .identity = identity,
        .selectionDepth =
            {
                .texture =
                    {
                        .identity = identity,
                        .scope = builder.GetScope(),
                        .resource = depth,
                        .extent = {.width = extent, .height = extent},
                        .format = duct::rhi::Format::D32_SFloat,
                        .sampleCount = 1,
                    },
                .depthConvention = duct::render::RenderDepthConvention::ZeroToOneLessCompare,
            },
        .selectionClass =
            {
                .identity = identity,
                .scope = builder.GetScope(),
                .resource = selectionClass,
                .extent = {.width = extent, .height = extent},
                .format = duct::rhi::Format::R8G8B8A8_UNorm,
                .sampleCount = 1,
            },
        .extent = {.width = extent, .height = extent},
        .valid = true,
    };
}

[[nodiscard]] auto CreateMaskTextures(duct::frame_graph::FrameGraphBuilder& builder)
    -> duct::Result<
        std::pair<duct::frame_graph::ResourceHandle, duct::frame_graph::ResourceHandle>> {
    auto depth = builder.CreateTexture({
        .width = 64,
        .height = 64,
        .usage = duct::rhi::TextureUsage::DepthStencilAttachment | duct::rhi::TextureUsage::Sampled,
        .format = duct::rhi::Format::D32_SFloat,
        .debugName = "TestSelectionDepth",
    });
    if (depth.IsErr()) {
        return duct::Result<std::pair<duct::frame_graph::ResourceHandle,
                                      duct::frame_graph::ResourceHandle>>::Err(std::move(depth)
                                                                                   .TakeError());
    }
    auto selectionClass = builder.CreateTexture({
        .width = 64,
        .height = 64,
        .usage = duct::rhi::TextureUsage::ColorAttachment | duct::rhi::TextureUsage::Sampled,
        .format = duct::rhi::Format::R8G8B8A8_UNorm,
        .debugName = "TestSelectionClass",
    });
    if (selectionClass.IsErr()) {
        return duct::Result<
            std::pair<duct::frame_graph::ResourceHandle, duct::frame_graph::ResourceHandle>>::
            Err(std::move(selectionClass).TakeError());
    }
    return duct::
        Result<std::pair<duct::frame_graph::ResourceHandle, duct::frame_graph::ResourceHandle>>::Ok(
            {depth.Unwrap(), selectionClass.Unwrap()});
}

[[nodiscard]] auto HasNamedPass(const duct::frame_graph::FrameGraphBuilder& builder,
                                std::string_view name) -> bool {
    for (const auto& declaration : builder.GetDeclarations()) {
        if (declaration.name == name) {
            return true;
        }
    }
    return false;
}

struct SelectionOutlineReferenceNeighbor {
    float selectionClass = 0.0F;
    float sceneDepth = 1.0F;
    float selectionDepth = 1.0F;
};

enum class SelectionOutlineReferenceResult : std::uint8_t {
    None,
    Visible,
    Occluded,
};

// Test-side specification fixture. This does not execute or replace the production GPU shader.
[[nodiscard]] auto EvaluateSelectionOutlineReference(
    float centerSelectionClass,
    const std::array<SelectionOutlineReferenceNeighbor, 4>& visibleRadiusNeighbors,
    const std::array<SelectionOutlineReferenceNeighbor, 4>& occludedRadiusNeighbors,
    float depthBias) noexcept -> SelectionOutlineReferenceResult {
    if (centerSelectionClass >= kSelectedClassThreshold) {
        return SelectionOutlineReferenceResult::None;
    }
    for (const auto& neighbor : visibleRadiusNeighbors) {
        if (neighbor.selectionClass >= kSelectedClassThreshold &&
            neighbor.selectionDepth <= neighbor.sceneDepth + depthBias) {
            return SelectionOutlineReferenceResult::Visible;
        }
    }
    for (const auto& neighbor : occludedRadiusNeighbors) {
        if (neighbor.selectionClass >= kSelectedClassThreshold &&
            neighbor.selectionDepth > neighbor.sceneDepth + depthBias) {
            return SelectionOutlineReferenceResult::Occluded;
        }
    }
    return SelectionOutlineReferenceResult::None;
}

[[nodiscard]] auto PhysicalizeTransientTextures(duct::tests::rendering::MockDevice& device,
                                                const duct::frame_graph::FrameGraphBuilder& builder)
    -> duct::Result<duct::frame_graph::FrameGraphPhysicalization> {
    duct::frame_graph::FrameGraphPhysicalization physicalization;
    for (const auto& resource : builder.GetResourceDeclarations()) {
        if (resource.kind != duct::frame_graph::FrameGraphResourceKind::TransientTexture) {
            continue;
        }
        auto texture = device.CreateTexture({
            .width = resource.desc.width,
            .height = resource.desc.height,
            .depth = resource.desc.depth,
            .mipLevels = resource.desc.mipLevels,
            .arrayLayers = resource.desc.arrayLayers,
            .format = resource.desc.format,
            .dimension = resource.desc.dimension,
            .usage = resource.desc.usage,
            .samples = resource.desc.samples,
            .optimizedClearValue = resource.desc.optimizedClearValue,
            .debugName = resource.name.c_str(),
        });
        if (texture.IsErr()) {
            return duct::Result<duct::frame_graph::FrameGraphPhysicalization>::Err(
                std::move(texture).TakeError());
        }
        physicalization.textureHandles.emplace(resource.handle, texture.Unwrap());
    }
    return duct::Result<duct::frame_graph::FrameGraphPhysicalization>::Ok(
        std::move(physicalization));
}

} // namespace

TEST(EditorSelectionOutline, ReferenceRejectsSelectedCenterAndEmptyNeighborhood) {
    std::array<SelectionOutlineReferenceNeighbor, 4> emptyNeighbors{};

    EXPECT_EQ(EvaluateSelectionOutlineReference(1.0F, emptyNeighbors, emptyNeighbors,
                                                kReferenceDepthBias),
              SelectionOutlineReferenceResult::None);
    EXPECT_EQ(EvaluateSelectionOutlineReference(0.0F, emptyNeighbors, emptyNeighbors,
                                                kReferenceDepthBias),
              SelectionOutlineReferenceResult::None);
}

TEST(EditorSelectionOutline, ReferencePairsDepthPerRadiusAndPrefersVisibleEdge) {
    std::array<SelectionOutlineReferenceNeighbor, 4> visibleRadiusNeighbors{};
    std::array<SelectionOutlineReferenceNeighbor, 4> occludedRadiusNeighbors{};
    visibleRadiusNeighbors[1] = {
        .selectionClass = 1.0F,
        .sceneDepth = 0.5F,
        .selectionDepth = 0.5004F,
    };
    occludedRadiusNeighbors[2] = {
        .selectionClass = 1.0F,
        .sceneDepth = 0.5F,
        .selectionDepth = 0.6F,
    };

    EXPECT_EQ(EvaluateSelectionOutlineReference(0.0F, visibleRadiusNeighbors,
                                                occludedRadiusNeighbors, kReferenceDepthBias),
              SelectionOutlineReferenceResult::Visible);

    visibleRadiusNeighbors[1] = {};
    EXPECT_EQ(EvaluateSelectionOutlineReference(0.0F, visibleRadiusNeighbors,
                                                occludedRadiusNeighbors, kReferenceDepthBias),
              SelectionOutlineReferenceResult::Occluded);
}

TEST(EditorSelectionOutline, EmptyObjectMaskBuildsNoCompositeGpuWork) {
    duct::tests::rendering::MockDevice device;
    auto shaderLibrary = duct::shader::ShaderLibrary::LoadFromPackageRoot(DUCT_SHADER_PACKAGE_ROOT);
    ASSERT_TRUE(shaderLibrary.IsOk()) << shaderLibrary.GetError().Message();
    auto pass = duct::render_overlays::EditorSelectionOutlinePass::Create(
        {.device = &device, .shaderLibrary = &shaderLibrary.Unwrap()});
    ASSERT_TRUE(pass.IsOk()) << pass.GetError().Message();

    duct::frame_graph::FrameGraph graph;
    duct::render::RenderOverlayFrameContext context{
        .frameGraph = graph,
        .expectedIdentity = TestOverlayIdentity(),
    };
    ASSERT_TRUE(pass.Unwrap()
                    ->Build(context, duct::render::RenderOverlayPhase::SceneColorBeforeTonemap)
                    .IsOk());
    ASSERT_TRUE(pass.Unwrap()
                    ->Build(context, duct::render::RenderOverlayPhase::ViewportColorAfterTonemap)
                    .IsOk());
    EXPECT_TRUE(graph.GetBuilder().GetDeclarations().empty());
    EXPECT_FALSE(pass.Unwrap()->FrameDiagnostics().consumedObjectMask);
    pass.Unwrap()->Shutdown();
}

TEST(EditorSelectionOutline, CompositeConsumesTypedObjectMaskBindings) {
    duct::tests::rendering::MockDevice device;
    auto shaderLibrary = duct::shader::ShaderLibrary::LoadFromPackageRoot(DUCT_SHADER_PACKAGE_ROOT);
    ASSERT_TRUE(shaderLibrary.IsOk()) << shaderLibrary.GetError().Message();
    auto pass = duct::render_overlays::EditorSelectionOutlinePass::Create(
        {.device = &device, .shaderLibrary = &shaderLibrary.Unwrap()});
    ASSERT_TRUE(pass.IsOk()) << pass.GetError().Message();

    duct::frame_graph::FrameGraph graph;
    auto& builder = graph.GetBuilder();
    auto sceneColor = builder.CreateTexture({
        .width = 64,
        .height = 64,
        .usage = duct::rhi::TextureUsage::ColorAttachment,
        .format = duct::rhi::Format::R16G16B16A16_SFloat,
        .debugName = "TestSceneColor",
    });
    ASSERT_TRUE(sceneColor.IsOk()) << sceneColor.GetError().Message();
    auto sceneDepth = builder.CreateTexture({
        .width = 64,
        .height = 64,
        .usage = duct::rhi::TextureUsage::DepthStencilAttachment | duct::rhi::TextureUsage::Sampled,
        .format = duct::rhi::Format::D32_SFloat,
        .debugName = "TestSceneDepth",
    });
    ASSERT_TRUE(sceneDepth.IsOk()) << sceneDepth.GetError().Message();
    auto viewportColor = builder.CreateTexture({
        .width = 64,
        .height = 64,
        .usage = duct::rhi::TextureUsage::ColorAttachment | duct::rhi::TextureUsage::Sampled,
        .format = duct::rhi::Format::R8G8B8A8_UNorm,
        .debugName = "TestViewportColor",
    });
    ASSERT_TRUE(viewportColor.IsOk()) << viewportColor.GetError().Message();
    auto maskTextures = CreateMaskTextures(builder);
    ASSERT_TRUE(maskTextures.IsOk()) << maskTextures.GetError().Message();
    const auto producedMask = maskTextures.Unwrap();
    ASSERT_TRUE(
        builder
            .BeginPass("scene_color", duct::frame_graph::PassType::Graphics,
                       [](duct::frame_graph::ExecuteContext&) { return duct::Result<void>::Ok(); })
            .IsOk());
    ASSERT_TRUE(builder
                    .SetColorAttachment(sceneColor.Unwrap(), duct::rhi::LoadOp::Clear,
                                        duct::rhi::StoreOp::Store)
                    .IsOk());
    ASSERT_TRUE(builder
                    .SetDepthAttachment(sceneDepth.Unwrap(), duct::rhi::LoadOp::Clear,
                                        duct::rhi::StoreOp::Store)
                    .IsOk());
    ASSERT_TRUE(
        builder
            .BeginPass("produce_object_mask", duct::frame_graph::PassType::Graphics,
                       [](duct::frame_graph::ExecuteContext&) { return duct::Result<void>::Ok(); })
            .IsOk());
    ASSERT_TRUE(builder
                    .SetColorAttachment(producedMask.second, duct::rhi::LoadOp::Clear,
                                        duct::rhi::StoreOp::Store)
                    .IsOk());
    ASSERT_TRUE(builder
                    .SetDepthAttachment(producedMask.first, duct::rhi::LoadOp::Clear,
                                        duct::rhi::StoreOp::Store)
                    .IsOk());

    duct::render::RenderOverlayFrameContext context{
        .frameGraph = graph,
        .expectedIdentity = TestOverlayIdentity(),
        .sceneColor = MakeSceneColorBinding(graph.GetBuilder(), sceneColor.Unwrap()),
        .sceneDepth = MakeSceneDepthBinding(graph.GetBuilder(), sceneDepth.Unwrap()),
        .displayColor = MakeDisplayColorBinding(graph.GetBuilder(), viewportColor.Unwrap()),
        .objectMask =
            MakeObjectMaskBindings(graph.GetBuilder(), producedMask.first, producedMask.second),
        .frameSlot = 0,
        .framesInFlight = 2,
    };

    ASSERT_TRUE(
        builder
            .BeginPass("tonemap", duct::frame_graph::PassType::Graphics,
                       [](duct::frame_graph::ExecuteContext&) { return duct::Result<void>::Ok(); })
            .IsOk());
    ASSERT_TRUE(builder
                    .SetColorAttachment(viewportColor.Unwrap(), duct::rhi::LoadOp::Clear,
                                        duct::rhi::StoreOp::Store)
                    .IsOk());
    ASSERT_TRUE(pass.Unwrap()
                    ->Build(context, duct::render::RenderOverlayPhase::SceneColorBeforeTonemap)
                    .IsOk());
    ASSERT_TRUE(pass.Unwrap()
                    ->Build(context, duct::render::RenderOverlayPhase::ViewportColorAfterTonemap)
                    .IsOk());
    EXPECT_TRUE(HasNamedPass(builder, "editor_selection_outline"));
    EXPECT_FALSE(HasNamedPass(builder, "editor_selection_mask"));
    EXPECT_FALSE(HasNamedPass(builder, "indexed_object_mask"));
    EXPECT_TRUE(pass.Unwrap()->FrameDiagnostics().consumedObjectMask);
    ASSERT_TRUE(graph.Compile().IsOk());

    auto physicalization = PhysicalizeTransientTextures(device, builder);
    ASSERT_TRUE(physicalization.IsOk()) << physicalization.GetError().Message();
    duct::tests::rendering::MockCommandList commandList;
    auto executed = graph.Execute(device, commandList, physicalization.Unwrap());
    ASSERT_TRUE(executed.IsOk()) << executed.GetError().Message();
    pass.Unwrap()->Shutdown();
}

TEST(EditorSelectionOutline, WrongFrameSerialMaskBindingsFail) {
    duct::tests::rendering::MockDevice device;
    auto shaderLibrary = duct::shader::ShaderLibrary::LoadFromPackageRoot(DUCT_SHADER_PACKAGE_ROOT);
    ASSERT_TRUE(shaderLibrary.IsOk()) << shaderLibrary.GetError().Message();
    auto pass = duct::render_overlays::EditorSelectionOutlinePass::Create(
        {.device = &device, .shaderLibrary = &shaderLibrary.Unwrap()});
    ASSERT_TRUE(pass.IsOk()) << pass.GetError().Message();

    duct::frame_graph::FrameGraph graph;
    auto& builder = graph.GetBuilder();
    auto sceneDepth = builder.CreateTexture({
        .width = 64,
        .height = 64,
        .usage = duct::rhi::TextureUsage::DepthStencilAttachment | duct::rhi::TextureUsage::Sampled,
        .format = duct::rhi::Format::D32_SFloat,
        .debugName = "TestSceneDepth",
    });
    ASSERT_TRUE(sceneDepth.IsOk()) << sceneDepth.GetError().Message();
    auto viewportColor = builder.CreateTexture({
        .width = 64,
        .height = 64,
        .usage = duct::rhi::TextureUsage::ColorAttachment | duct::rhi::TextureUsage::Sampled,
        .format = duct::rhi::Format::R8G8B8A8_UNorm,
        .debugName = "TestViewportColor",
    });
    ASSERT_TRUE(viewportColor.IsOk()) << viewportColor.GetError().Message();
    auto maskTextures = CreateMaskTextures(builder);
    ASSERT_TRUE(maskTextures.IsOk()) << maskTextures.GetError().Message();

    auto wrongIdentity = TestOverlayIdentity();
    wrongIdentity.frameSerial.value = 99;
    duct::render::RenderOverlayFrameContext context{
        .frameGraph = graph,
        .expectedIdentity = TestOverlayIdentity(),
        .sceneDepth = MakeSceneDepthBinding(graph.GetBuilder(), sceneDepth.Unwrap()),
        .displayColor = MakeDisplayColorBinding(graph.GetBuilder(), viewportColor.Unwrap()),
        .objectMask = MakeObjectMaskBindings(graph.GetBuilder(), maskTextures.Unwrap().first,
                                             maskTextures.Unwrap().second, wrongIdentity),
        .frameSlot = 0,
        .framesInFlight = 2,
    };
    auto composite =
        pass.Unwrap()->Build(context, duct::render::RenderOverlayPhase::ViewportColorAfterTonemap);
    ASSERT_TRUE(composite.IsErr());
    EXPECT_NE(std::string(composite.GetError().Message()).find("frame serial"), std::string::npos);
    EXPECT_FALSE(HasNamedPass(builder, "editor_selection_outline"));
    EXPECT_FALSE(pass.Unwrap()->FrameDiagnostics().consumedObjectMask);
    pass.Unwrap()->Shutdown();
}

TEST(EditorSelectionOutline, CompositeRejectsSceneLinearDisplayColor) {
    duct::tests::rendering::MockDevice device;
    auto shaderLibrary = duct::shader::ShaderLibrary::LoadFromPackageRoot(DUCT_SHADER_PACKAGE_ROOT);
    ASSERT_TRUE(shaderLibrary.IsOk()) << shaderLibrary.GetError().Message();
    auto pass = duct::render_overlays::EditorSelectionOutlinePass::Create(
        {.device = &device, .shaderLibrary = &shaderLibrary.Unwrap()});
    ASSERT_TRUE(pass.IsOk()) << pass.GetError().Message();

    duct::frame_graph::FrameGraph graph;
    auto& builder = graph.GetBuilder();
    auto sceneDepth = builder.CreateTexture({
        .width = 64,
        .height = 64,
        .usage = duct::rhi::TextureUsage::DepthStencilAttachment | duct::rhi::TextureUsage::Sampled,
        .format = duct::rhi::Format::D32_SFloat,
        .debugName = "TestSceneDepth",
    });
    ASSERT_TRUE(sceneDepth.IsOk()) << sceneDepth.GetError().Message();
    auto viewportColor = builder.CreateTexture({
        .width = 64,
        .height = 64,
        .usage = duct::rhi::TextureUsage::ColorAttachment | duct::rhi::TextureUsage::Sampled,
        .format = duct::rhi::Format::R8G8B8A8_UNorm,
        .debugName = "TestViewportColor",
    });
    ASSERT_TRUE(viewportColor.IsOk()) << viewportColor.GetError().Message();
    auto maskTextures = CreateMaskTextures(builder);
    ASSERT_TRUE(maskTextures.IsOk()) << maskTextures.GetError().Message();

    auto display = MakeDisplayColorBinding(graph.GetBuilder(), viewportColor.Unwrap());
    display.colorDomain = duct::render::RenderColorDomain::SceneLinearHdr;
    duct::render::RenderOverlayFrameContext context{
        .frameGraph = graph,
        .expectedIdentity = TestOverlayIdentity(),
        .sceneDepth = MakeSceneDepthBinding(graph.GetBuilder(), sceneDepth.Unwrap()),
        .displayColor = display,
        .objectMask = MakeObjectMaskBindings(graph.GetBuilder(), maskTextures.Unwrap().first,
                                             maskTextures.Unwrap().second),
        .frameSlot = 0,
        .framesInFlight = 2,
    };
    auto composite =
        pass.Unwrap()->Build(context, duct::render::RenderOverlayPhase::ViewportColorAfterTonemap);
    ASSERT_TRUE(composite.IsErr());
    EXPECT_NE(std::string(composite.GetError().Message()).find("color domain"), std::string::npos);
    EXPECT_FALSE(HasNamedPass(builder, "editor_selection_outline"));
    pass.Unwrap()->Shutdown();
}

TEST(EditorSelectionOutline, FrameGraphAccessFailureDoesNotPublishComposite) {
    duct::tests::rendering::MockDevice device;
    auto shaderLibrary = duct::shader::ShaderLibrary::LoadFromPackageRoot(DUCT_SHADER_PACKAGE_ROOT);
    ASSERT_TRUE(shaderLibrary.IsOk()) << shaderLibrary.GetError().Message();
    auto pass = duct::render_overlays::EditorSelectionOutlinePass::Create(
        {.device = &device, .shaderLibrary = &shaderLibrary.Unwrap()});
    ASSERT_TRUE(pass.IsOk()) << pass.GetError().Message();

    duct::frame_graph::FrameGraph graph;
    auto& builder = graph.GetBuilder();
    auto sceneDepth = builder.CreateTexture({
        .width = 64,
        .height = 64,
        .usage = duct::rhi::TextureUsage::DepthStencilAttachment | duct::rhi::TextureUsage::Sampled,
        .format = duct::rhi::Format::D32_SFloat,
        .debugName = "TestSceneDepth",
    });
    ASSERT_TRUE(sceneDepth.IsOk()) << sceneDepth.GetError().Message();
    auto viewportColor = builder.CreateTexture({
        .width = 64,
        .height = 64,
        .usage = duct::rhi::TextureUsage::ColorAttachment | duct::rhi::TextureUsage::Sampled,
        .format = duct::rhi::Format::R8G8B8A8_UNorm,
        .debugName = "TestViewportColor",
    });
    ASSERT_TRUE(viewportColor.IsOk()) << viewportColor.GetError().Message();

    duct::render::RenderOverlayFrameContext context{
        .frameGraph = graph,
        .expectedIdentity = TestOverlayIdentity(),
        .sceneDepth = MakeSceneDepthBinding(graph.GetBuilder(), sceneDepth.Unwrap()),
        .displayColor = MakeDisplayColorBinding(graph.GetBuilder(), viewportColor.Unwrap()),
        .objectMask = MakeObjectMaskBindings(graph.GetBuilder(), 9001, 9002),
        .frameSlot = 0,
        .framesInFlight = 2,
    };
    auto composite =
        pass.Unwrap()->Build(context, duct::render::RenderOverlayPhase::ViewportColorAfterTonemap);
    ASSERT_TRUE(composite.IsErr());
    EXPECT_FALSE(HasNamedPass(builder, "editor_selection_outline"));
    EXPECT_FALSE(pass.Unwrap()->FrameDiagnostics().consumedObjectMask);
    pass.Unwrap()->Shutdown();
}
