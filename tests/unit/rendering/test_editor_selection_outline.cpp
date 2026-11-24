#include "engine/rendering/frame_graph/frame_graph.h"
#include "engine/rendering/overlays/editor_selection_outline.h"
#include "engine/rendering/render_core/object_mask.h"
#include "engine/rendering/render_core/render_graph_semantics.h"
#include "engine/rendering/shader_system/shader_library.h"
#include "tests/shared/rendering/mock_rhi_device.h"

#include <gtest/gtest.h>

#include <array>
#include <cstdint>
#include <cstring>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace {

constexpr float kSelectedClassThreshold = 0.5F;
constexpr float kReferenceDepthBias = 0.0005F;

[[nodiscard]] auto TestOverlayIdentity() -> duct::render::GraphBindingIdentity {
    return duct::render::GraphBindingIdentity{
        .frameSerial = duct::render::FrameSerial{.value = 1},
        .outputId = duct::render::OutputId{"editor.viewport"},
    };
}

[[nodiscard]] auto MakeSceneColorBinding(const duct::frame_graph::Builder& builder,
                                         duct::frame_graph::ResourceHandle resource,
                                         std::uint32_t extent = 64)
    -> duct::render::ColorGraphBinding {
    return duct::render::ColorGraphBinding{
        .texture =
            {
                .identity = TestOverlayIdentity(),
                .scope = builder.GetScope(),
                .resource = resource,
                .extent = {.width = extent, .height = extent},
                .format = duct::rhi::Format::R16G16B16A16_SFloat,
                .sampleCount = 1,
            },
        .colorDomain = duct::render::ColorDomain::SceneLinearHdr,
    };
}

[[nodiscard]] auto MakeSceneDepthBinding(const duct::frame_graph::Builder& builder,
                                         duct::frame_graph::ResourceHandle resource,
                                         std::uint32_t extent = 64)
    -> duct::render::DepthGraphBinding {
    return duct::render::DepthGraphBinding{
        .texture =
            {
                .identity = TestOverlayIdentity(),
                .scope = builder.GetScope(),
                .resource = resource,
                .extent = {.width = extent, .height = extent},
                .format = duct::rhi::Format::D32_SFloat,
                .sampleCount = 1,
            },
        .depthConvention = duct::render::DepthConvention::ZeroToOneLessCompare,
    };
}

[[nodiscard]] auto MakeDisplayColorBinding(const duct::frame_graph::Builder& builder,
                                           duct::frame_graph::ResourceHandle resource,
                                           std::uint32_t extent = 64)
    -> duct::render::ColorGraphBinding {
    return duct::render::ColorGraphBinding{
        .texture =
            {
                .identity = TestOverlayIdentity(),
                .scope = builder.GetScope(),
                .resource = resource,
                .extent = {.width = extent, .height = extent},
                .format = duct::rhi::Format::R8G8B8A8_UNorm,
                .sampleCount = 1,
            },
        .colorDomain = duct::render::ColorDomain::DisplayAcesUnorm,
    };
}

[[nodiscard]] auto
MakeObjectMaskBindings(const duct::frame_graph::Builder& builder,
                       duct::frame_graph::ResourceHandle depth,
                       duct::frame_graph::ResourceHandle selectionClass,
                       duct::render::GraphBindingIdentity identity = TestOverlayIdentity(),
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
                .depthConvention = duct::render::DepthConvention::ZeroToOneLessCompare,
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

[[nodiscard]] auto CreateMaskTextures(duct::frame_graph::Builder& builder) -> duct::Result<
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
    return builder
        .CreateTexture({
            .width = 64,
            .height = 64,
            .usage = duct::rhi::TextureUsage::ColorAttachment | duct::rhi::TextureUsage::Sampled,
            .format = duct::rhi::Format::R8G8B8A8_UNorm,
            .debugName = "TestSelectionClass",
        })
        .Map([&](auto selectionClass) { return std::pair{depth.Unwrap(), selectionClass}; });
}

[[nodiscard]] auto HasNamedPass(const duct::frame_graph::Builder& builder, std::string_view name)
    -> bool {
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
                                                const duct::frame_graph::Builder& builder)
    -> duct::Result<duct::frame_graph::Physicalization> {
    duct::frame_graph::Physicalization physicalization;
    for (const auto& resource : builder.GetResourceDeclarations()) {
        if (resource.kind != duct::frame_graph::ResourceKind::TransientTexture) {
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
            return duct::Result<duct::frame_graph::Physicalization>::Err(
                std::move(texture).TakeError());
        }
        physicalization.textureHandles.emplace(resource.handle, texture.Unwrap());
    }
    return duct::Result<duct::frame_graph::Physicalization>::Ok(std::move(physicalization));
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
    auto shaderLibrary = duct::shader::Library::LoadFromPackageRoot(DUCT_SHADER_PACKAGE_ROOT);
    ASSERT_TRUE(shaderLibrary.IsOk()) << shaderLibrary.GetError().Message();
    auto pass = duct::render_overlays::EditorSelectionOutlinePass::Create(
        {.device = &device, .shaderLibrary = &shaderLibrary.Unwrap()});
    ASSERT_TRUE(pass.IsOk()) << pass.GetError().Message();

    duct::frame_graph::Graph graph;
    duct::render::OverlayFrameContext context{
        .frameGraph = graph,
        .expectedIdentity = TestOverlayIdentity(),
    };
    ASSERT_TRUE(
        pass.Unwrap()->Build(context, duct::render::OverlayPhase::SceneColorBeforeTonemap).IsOk());
    ASSERT_TRUE(pass.Unwrap()
                    ->Build(context, duct::render::OverlayPhase::ViewportColorAfterTonemap)
                    .IsOk());
    EXPECT_TRUE(graph.GetBuilder().GetDeclarations().empty());
    EXPECT_FALSE(pass.Unwrap()->FrameDiagnostics().consumedObjectMask);
    pass.Unwrap()->Shutdown();
}

TEST(EditorSelectionOutline, CreateAndShutdownPairDeviceResources) {
    duct::tests::rendering::MockDevice device;
    auto shaderLibrary = duct::shader::Library::LoadFromPackageRoot(DUCT_SHADER_PACKAGE_ROOT);
    ASSERT_TRUE(shaderLibrary.IsOk()) << shaderLibrary.GetError().Message();
    auto pass = duct::render_overlays::EditorSelectionOutlinePass::Create(
        {.device = &device, .shaderLibrary = &shaderLibrary.Unwrap()});
    ASSERT_TRUE(pass.IsOk()) << pass.GetError().Message();
    ASSERT_EQ(device.GetShaderCount(), 2U);
    ASSERT_EQ(device.GetPipelineCount(), 1U);

    pass.Unwrap()->Shutdown();

    EXPECT_TRUE(device.GetSamplerDestroyed(1));
    EXPECT_TRUE(device.GetLayoutDestroyed(1));
    for (std::uint32_t index = 1; index <= static_cast<std::uint32_t>(device.GetShaderCount());
         ++index) {
        EXPECT_TRUE(device.GetShaderDestroyed(index));
    }
    for (std::uint32_t index = 1; index <= static_cast<std::uint32_t>(device.GetPipelineCount());
         ++index) {
        EXPECT_TRUE(device.GetPipelineDestroyed(index));
    }
    EXPECT_EQ(device.GetAllocateBindGroupCount(), 0U);
}

TEST(EditorSelectionOutline, CompositeConsumesTypedObjectMaskBindings) {
    duct::tests::rendering::MockDevice device;
    auto shaderLibrary = duct::shader::Library::LoadFromPackageRoot(DUCT_SHADER_PACKAGE_ROOT);
    ASSERT_TRUE(shaderLibrary.IsOk()) << shaderLibrary.GetError().Message();
    auto pass = duct::render_overlays::EditorSelectionOutlinePass::Create(
        {.device = &device, .shaderLibrary = &shaderLibrary.Unwrap()});
    ASSERT_TRUE(pass.IsOk()) << pass.GetError().Message();

    duct::frame_graph::Graph graph;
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

    duct::render::OverlayFrameContext context{
        .frameGraph = graph,
        .expectedIdentity = TestOverlayIdentity(),
        .sceneColor = MakeSceneColorBinding(graph.GetBuilder(), sceneColor.Unwrap()),
        .sceneDepth = MakeSceneDepthBinding(graph.GetBuilder(), sceneDepth.Unwrap()),
        .displayColor = MakeDisplayColorBinding(graph.GetBuilder(), viewportColor.Unwrap()),
        .objectMask =
            MakeObjectMaskBindings(graph.GetBuilder(), producedMask.first, producedMask.second),
        .frameSlot = 0,
        .framesInFlight = 2,
        .sceneDepthJitterUv = {-.25F / 64.F, .375F / 64.F},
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
    ASSERT_TRUE(
        pass.Unwrap()->Build(context, duct::render::OverlayPhase::SceneColorBeforeTonemap).IsOk());
    ASSERT_TRUE(pass.Unwrap()
                    ->Build(context, duct::render::OverlayPhase::ViewportColorAfterTonemap)
                    .IsOk());
    EXPECT_TRUE(HasNamedPass(builder, "editor_selection_outline/editor.viewport"));
    EXPECT_FALSE(HasNamedPass(builder, "editor_selection_mask"));
    EXPECT_FALSE(HasNamedPass(builder, "indexed_object_mask"));
    EXPECT_TRUE(pass.Unwrap()->FrameDiagnostics().consumedObjectMask);
    namespace fg = duct::frame_graph;
    ASSERT_TRUE(builder
                    .BeginPass("read viewport color", fg::PassType::Compute,
                               [](fg::ExecuteContext&) { return duct::Result<void>::Ok(); },
                               {.hasSideEffects = true})
                    .IsOk());
    ASSERT_TRUE(builder
                    .Read(viewportColor.Unwrap(), duct::rhi::ResourceState::ShaderRead,
                          fg::FrameAccessStage::ComputeShader, fg::FrameQueueIntent::Graphics)
                    .IsOk());
    ASSERT_TRUE(graph.Compile().IsOk());

    auto physicalization = PhysicalizeTransientTextures(device, builder);
    ASSERT_TRUE(physicalization.IsOk()) << physicalization.GetError().Message();
    duct::tests::rendering::MockCommandList commandList;
    auto executed = graph.Execute(device, commandList, physicalization.Unwrap());
    ASSERT_TRUE(executed.IsOk()) << executed.GetError().Message();
    ASSERT_EQ(commandList.recordedPushConstants.size(), 1U);
    const auto& bytes = commandList.recordedPushConstants.front();
    ASSERT_EQ(bytes.size(), 64U);
    std::array<float, 4> jitter{};
    std::memcpy(jitter.data(), bytes.data() + 48, sizeof(jitter));
    EXPECT_EQ(jitter, (std::array{-.25F / 64.F, .375F / 64.F, 0.F, 0.F}));
    pass.Unwrap()->Shutdown();

    for (std::uint32_t index = 1; index <= static_cast<std::uint32_t>(device.GetShaderCount());
         ++index) {
        EXPECT_TRUE(device.GetShaderDestroyed(index));
    }
    for (std::uint32_t index = 1; index <= static_cast<std::uint32_t>(device.GetPipelineCount());
         ++index) {
        EXPECT_TRUE(device.GetPipelineDestroyed(index));
    }
    EXPECT_TRUE(device.GetSamplerDestroyed(1));
    EXPECT_TRUE(device.GetBindGroupFreed(1));
    EXPECT_TRUE(device.GetBindGroupFreed(2));
}

TEST(EditorSelectionOutline, WrongFrameSerialMaskBindingsFail) {
    duct::tests::rendering::MockDevice device;
    auto shaderLibrary = duct::shader::Library::LoadFromPackageRoot(DUCT_SHADER_PACKAGE_ROOT);
    ASSERT_TRUE(shaderLibrary.IsOk()) << shaderLibrary.GetError().Message();
    auto pass = duct::render_overlays::EditorSelectionOutlinePass::Create(
        {.device = &device, .shaderLibrary = &shaderLibrary.Unwrap()});
    ASSERT_TRUE(pass.IsOk()) << pass.GetError().Message();

    duct::frame_graph::Graph graph;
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
    duct::render::OverlayFrameContext context{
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
        pass.Unwrap()->Build(context, duct::render::OverlayPhase::ViewportColorAfterTonemap);
    ASSERT_TRUE(composite.IsErr());
    EXPECT_NE(std::string(composite.GetError().Message()).find("frame serial"), std::string::npos);
    EXPECT_FALSE(HasNamedPass(builder, "editor_selection_outline/editor.viewport"));
    EXPECT_FALSE(pass.Unwrap()->FrameDiagnostics().consumedObjectMask);
    pass.Unwrap()->Shutdown();
}

TEST(EditorSelectionOutline, CompositeRejectsSceneLinearDisplayColor) {
    duct::tests::rendering::MockDevice device;
    auto shaderLibrary = duct::shader::Library::LoadFromPackageRoot(DUCT_SHADER_PACKAGE_ROOT);
    ASSERT_TRUE(shaderLibrary.IsOk()) << shaderLibrary.GetError().Message();
    auto pass = duct::render_overlays::EditorSelectionOutlinePass::Create(
        {.device = &device, .shaderLibrary = &shaderLibrary.Unwrap()});
    ASSERT_TRUE(pass.IsOk()) << pass.GetError().Message();

    duct::frame_graph::Graph graph;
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
    display.colorDomain = duct::render::ColorDomain::SceneLinearHdr;
    duct::render::OverlayFrameContext context{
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
        pass.Unwrap()->Build(context, duct::render::OverlayPhase::ViewportColorAfterTonemap);
    ASSERT_TRUE(composite.IsErr());
    EXPECT_NE(std::string(composite.GetError().Message()).find("color domain"), std::string::npos);
    EXPECT_FALSE(HasNamedPass(builder, "editor_selection_outline/editor.viewport"));
    pass.Unwrap()->Shutdown();
}

TEST(EditorSelectionOutline, FrameGraphAccessFailureDoesNotPublishComposite) {
    duct::tests::rendering::MockDevice device;
    auto shaderLibrary = duct::shader::Library::LoadFromPackageRoot(DUCT_SHADER_PACKAGE_ROOT);
    ASSERT_TRUE(shaderLibrary.IsOk()) << shaderLibrary.GetError().Message();
    auto pass = duct::render_overlays::EditorSelectionOutlinePass::Create(
        {.device = &device, .shaderLibrary = &shaderLibrary.Unwrap()});
    ASSERT_TRUE(pass.IsOk()) << pass.GetError().Message();

    duct::frame_graph::Graph graph;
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

    duct::render::OverlayFrameContext context{
        .frameGraph = graph,
        .expectedIdentity = TestOverlayIdentity(),
        .sceneDepth = MakeSceneDepthBinding(graph.GetBuilder(), sceneDepth.Unwrap()),
        .displayColor = MakeDisplayColorBinding(graph.GetBuilder(), viewportColor.Unwrap()),
        .objectMask = MakeObjectMaskBindings(graph.GetBuilder(), 9001, 9002),
        .frameSlot = 0,
        .framesInFlight = 2,
    };
    auto composite =
        pass.Unwrap()->Build(context, duct::render::OverlayPhase::ViewportColorAfterTonemap);
    ASSERT_TRUE(composite.IsErr());
    EXPECT_FALSE(HasNamedPass(builder, "editor_selection_outline/editor.viewport"));
    EXPECT_FALSE(pass.Unwrap()->FrameDiagnostics().consumedObjectMask);
    pass.Unwrap()->Shutdown();
}

TEST(EditorSelectionOutline, SharedPipelineBindsEachViewMaskSeparatelyInOneGraph) {
    duct::tests::rendering::MockCommandList commands;
    duct::tests::rendering::MockDevice device;
    auto library = duct::shader::Library::LoadFromPackageRoot(DUCT_SHADER_PACKAGE_ROOT);
    ASSERT_TRUE(library.IsOk());
    auto created = duct::render_overlays::EditorSelectionOutlinePass::Create(
        {.device = &device, .shaderLibrary = &library.Unwrap()});
    ASSERT_TRUE(created.IsOk());
    auto pass = std::move(created).Unwrap();
    duct::frame_graph::Graph graph;
    auto& builder = graph.GetBuilder();
    std::vector<duct::render::ObjectMaskBindings> masks;
    for (std::uint32_t index = 0; index < 2; ++index) {
        const std::string id = index == 0 ? "outline.front" : "outline.back";
        const auto sceneDepth =
            builder
                .CreateTexture({.width = 64,
                                .height = 64,
                                .usage = duct::rhi::TextureUsage::DepthStencilAttachment |
                                         duct::rhi::TextureUsage::Sampled,
                                .format = duct::rhi::Format::D32_SFloat})
                .Unwrap();
        const auto color = builder
                               .CreateTexture({.width = 64,
                                               .height = 64,
                                               .usage = duct::rhi::TextureUsage::ColorAttachment |
                                                        duct::rhi::TextureUsage::Sampled,
                                               .format = duct::rhi::Format::R8G8B8A8_UNorm})
                               .Unwrap();
        const auto mask = CreateMaskTextures(builder).Unwrap();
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
            builder
                .SetDepthAttachment(sceneDepth, duct::rhi::LoadOp::Clear, duct::rhi::StoreOp::Store)
                .IsOk());
        ASSERT_TRUE(builder
                        .BeginPass("mask/" + id, duct::frame_graph::PassType::Graphics,
                                   [](duct::frame_graph::ExecuteContext&) {
                                       return duct::Result<void>::Ok();
                                   })
                        .IsOk());
        ASSERT_TRUE(builder
                        .SetColorAttachment(mask.second, duct::rhi::LoadOp::Clear,
                                            duct::rhi::StoreOp::Store)
                        .IsOk());
        ASSERT_TRUE(
            builder
                .SetDepthAttachment(mask.first, duct::rhi::LoadOp::Clear, duct::rhi::StoreOp::Store)
                .IsOk());
        auto depthBinding = MakeSceneDepthBinding(builder, sceneDepth);
        auto colorBinding = MakeDisplayColorBinding(builder, color);
        depthBinding.texture.identity.outputId = {id};
        colorBinding.texture.identity.outputId = {id};
        auto bindings =
            MakeObjectMaskBindings(builder, mask.first, mask.second, colorBinding.texture.identity);
        masks.push_back(bindings);
        duct::render::OverlayFrameContext context{.frameGraph = graph,
                                                  .expectedIdentity = colorBinding.texture.identity,
                                                  .sceneDepth = depthBinding,
                                                  .displayColor = colorBinding,
                                                  .objectMask = bindings,
                                                  .frameSlot = 1,
                                                  .framesInFlight = 2,
                                                  .viewIndex = index,
                                                  .viewCount = 2};
        auto built = pass->Build(context, duct::render::OverlayPhase::ViewportColorAfterTonemap);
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
    auto physical = PhysicalizeTransientTextures(device, builder);
    ASSERT_TRUE(physical.IsOk());
    auto executed = graph.Execute(device, commands, physical.Unwrap());
    ASSERT_TRUE(executed.IsOk()) << executed.GetError().Message();
    ASSERT_EQ(commands.recordedBindGroups.size(), 2U);
    EXPECT_NE(commands.recordedBindGroups[0], commands.recordedBindGroups[1]);
    for (std::size_t index = 0; index < masks.size(); ++index) {
        const auto& writes = device.GetBindGroupWrites(commands.recordedBindGroups[index]);
        ASSERT_EQ(writes.size(), 3U);
        EXPECT_EQ(writes[1].image.texture, physical.Unwrap().textureHandles.at(
                                               masks[index].selectionDepth.texture.resource));
        EXPECT_EQ(writes[2].image.texture,
                  physical.Unwrap().textureHandles.at(masks[index].selectionClass.resource));
    }
    graph.Reset();
    for (const auto& [resource, texture] : physical.Unwrap().textureHandles) {
        device.DestroyTexture(texture);
    }
    pass->Shutdown();
}
