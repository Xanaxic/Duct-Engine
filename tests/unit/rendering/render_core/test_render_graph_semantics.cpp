#include "engine/rendering/frame_graph/frame_graph.h"
#include "engine/rendering/render_core/object_mask.h"
#include "engine/rendering/render_core/render_graph_semantics.h"
#include "engine/rendering/render_core/render_output_texture.h"

#include <gtest/gtest.h>

#include <optional>
#include <string>

namespace {

using duct::render::ObjectMaskBindings;
using duct::render::RenderColorDomain;
using duct::render::RenderColorGraphBinding;
using duct::render::RenderDepthConvention;
using duct::render::RenderDepthGraphBinding;
using duct::render::RenderGraphBindingIdentity;
using duct::render::RenderOutputTexture;
using duct::render::RequireColorBinding;
using duct::render::RequireDepthBinding;
using duct::render::RequireObjectMaskBindings;
using duct::render::ValidateGraphTextureMatchesBinding;

[[nodiscard]] auto MakeIdentity() -> RenderGraphBindingIdentity {
    return RenderGraphBindingIdentity{
        .frameSerial = duct::render::RenderFrameSerial{.value = 7},
        .outputId = duct::render::RenderOutputId{"editor.viewport"},
    };
}

[[nodiscard]] auto MakeSceneColor(const RenderGraphBindingIdentity& identity,
                                  duct::frame_graph::ResourceHandle resource)
    -> RenderColorGraphBinding {
    return RenderColorGraphBinding{
        .texture =
            {
                .identity = identity,
                .resource = resource,
                .extent = {.width = 1280, .height = 720},
                .format = duct::rhi::Format::R16G16B16A16_SFloat,
                .sampleCount = 1,
            },
        .colorDomain = RenderColorDomain::SceneLinearHdr,
    };
}

TEST(RenderGraphSemantics, MissingRequiredColorBindingFails) {
    const auto identity = MakeIdentity();
    auto missing = RequireColorBinding(std::optional<RenderColorGraphBinding>{}, identity,
                                       RenderColorDomain::SceneLinearHdr, "SceneColor");
    ASSERT_TRUE(missing.IsErr());
    EXPECT_NE(std::string(missing.GetError().Message()).find("SceneColor is required"),
              std::string::npos);
}

TEST(RenderGraphSemantics, WrongFrameOrOutputIdentityFails) {
    const auto identity = MakeIdentity();
    auto binding = MakeSceneColor(identity, 1);
    binding.texture.identity.frameSerial.value = 8;
    auto wrongFrame =
        RequireColorBinding(binding, identity, RenderColorDomain::SceneLinearHdr, "SceneColor");
    ASSERT_TRUE(wrongFrame.IsErr());
    EXPECT_NE(std::string(wrongFrame.GetError().Message()).find("frame serial"), std::string::npos);

    binding.texture.identity = identity;
    binding.texture.identity.outputId = duct::render::RenderOutputId{"editor.swapchain"};
    auto wrongOutput =
        RequireColorBinding(binding, identity, RenderColorDomain::SceneLinearHdr, "SceneColor");
    ASSERT_TRUE(wrongOutput.IsErr());
    EXPECT_NE(std::string(wrongOutput.GetError().Message()).find("output identity"),
              std::string::npos);
}

TEST(RenderGraphSemantics, WrongColorDomainFails) {
    const auto identity = MakeIdentity();
    auto binding = MakeSceneColor(identity, 1);
    binding.colorDomain = RenderColorDomain::DisplayAcesUnorm;
    auto wrongDomain =
        RequireColorBinding(binding, identity, RenderColorDomain::SceneLinearHdr, "SceneColor");
    ASSERT_TRUE(wrongDomain.IsErr());
    EXPECT_NE(std::string(wrongDomain.GetError().Message()).find("color domain"),
              std::string::npos);
    EXPECT_NE(std::string(wrongDomain.GetError().Message()).find("display ACES UNORM"),
              std::string::npos);
}

TEST(RenderGraphSemantics, FormatAndSampleMismatchFail) {
    const auto identity = MakeIdentity();
    auto binding = MakeSceneColor(identity, 1);
    auto wrongFormat = RequireColorBinding(binding, identity, RenderColorDomain::SceneLinearHdr,
                                           duct::rhi::Format::R8G8B8A8_UNorm, 1, "SceneColor");
    ASSERT_TRUE(wrongFormat.IsErr());
    EXPECT_NE(std::string(wrongFormat.GetError().Message()).find("format does not match"),
              std::string::npos);

    auto wrongSamples =
        RequireColorBinding(binding, identity, RenderColorDomain::SceneLinearHdr,
                            duct::rhi::Format::R16G16B16A16_SFloat, 4, "SceneColor");
    ASSERT_TRUE(wrongSamples.IsErr());
    EXPECT_NE(std::string(wrongSamples.GetError().Message()).find("sample count does not match"),
              std::string::npos);
}

TEST(RenderGraphSemantics, MatchingSceneColorAndDepthSucceed) {
    const auto identity = MakeIdentity();
    auto color = MakeSceneColor(identity, 3);
    auto accepted = RequireColorBinding(color, identity, RenderColorDomain::SceneLinearHdr,
                                        duct::rhi::Format::R16G16B16A16_SFloat, 1, "SceneColor");
    ASSERT_TRUE(accepted.IsOk()) << accepted.GetError().Message();

    RenderDepthGraphBinding depth{
        .texture =
            {
                .identity = identity,
                .resource = 4,
                .extent = {.width = 1280, .height = 720},
                .format = duct::rhi::Format::D32_SFloat,
                .sampleCount = 1,
            },
        .depthConvention = RenderDepthConvention::ZeroToOneLessCompare,
    };
    auto depthAccepted =
        RequireDepthBinding(depth, identity, RenderDepthConvention::ZeroToOneLessCompare,
                            duct::rhi::Format::D32_SFloat, 1, "SceneDepth");
    ASSERT_TRUE(depthAccepted.IsOk()) << depthAccepted.GetError().Message();
}

TEST(RenderGraphSemantics, GraphDeclarationMismatchFails) {
    const auto identity = MakeIdentity();
    duct::frame_graph::FrameGraph graph;
    auto created = graph.GetBuilder().CreateTexture(duct::frame_graph::FrameGraphTextureDesc{
        .width = 1280,
        .height = 720,
        .usage = duct::rhi::TextureUsage::ColorAttachment,
        .samples = 1,
        .format = duct::rhi::Format::R16G16B16A16_SFloat,
        .debugName = "SceneColor",
    });
    ASSERT_TRUE(created.IsOk()) << created.GetError().Message();
    auto binding = MakeSceneColor(identity, created.Unwrap());
    binding.texture.scope = graph.GetBuilder().GetScope();
    binding.texture.sampleCount = 4;
    auto mismatch =
        ValidateGraphTextureMatchesBinding(graph.GetBuilder(), binding.texture, "SceneColor");
    ASSERT_TRUE(mismatch.IsErr());
    EXPECT_NE(std::string(mismatch.GetError().Message()).find("sample count"), std::string::npos);
}

TEST(RenderOutputTexture, ValidRequiresCompleteRecord) {
    RenderOutputTexture empty;
    EXPECT_FALSE(duct::render::IsValid(empty));

    RenderOutputTexture output{
        .texture = duct::rhi::TextureHandle{1, 1},
        .extent = {.width = 640, .height = 360},
        .format = duct::rhi::Format::R8G8B8A8_UNorm,
        .generation = 2,
    };
    EXPECT_TRUE(duct::render::IsValid(output));
}

[[nodiscard]] auto MakeObjectMask(const RenderGraphBindingIdentity& identity)
    -> ObjectMaskBindings {
    return ObjectMaskBindings{
        .identity = identity,
        .selectionDepth =
            {
                .texture =
                    {
                        .identity = identity,
                        .resource = 8,
                        .extent = {.width = 1280, .height = 720},
                        .format = duct::rhi::Format::D32_SFloat,
                        .sampleCount = 1,
                    },
                .depthConvention = RenderDepthConvention::ZeroToOneLessCompare,
            },
        .selectionClass =
            {
                .identity = identity,
                .resource = 9,
                .extent = {.width = 1280, .height = 720},
                .format = duct::rhi::Format::R8G8B8A8_UNorm,
                .sampleCount = 1,
            },
        .extent = {.width = 1280, .height = 720},
        .valid = true,
    };
}

TEST(RenderGraphSemantics, MissingOrInvalidObjectMaskFails) {
    const auto identity = MakeIdentity();
    auto missing =
        RequireObjectMaskBindings(std::optional<ObjectMaskBindings>{}, identity, "ObjectMask");
    ASSERT_TRUE(missing.IsErr());
    EXPECT_NE(std::string(missing.GetError().Message()).find("ObjectMask is required"),
              std::string::npos);

    auto invalid = MakeObjectMask(identity);
    invalid.valid = false;
    auto rejected = RequireObjectMaskBindings(invalid, identity, "ObjectMask");
    ASSERT_TRUE(rejected.IsErr());
}

TEST(RenderGraphSemantics, WrongFrameOrOutputObjectMaskFails) {
    const auto identity = MakeIdentity();
    auto mask = MakeObjectMask(identity);
    mask.identity.frameSerial.value = 8;
    auto wrongFrame = RequireObjectMaskBindings(mask, identity, "ObjectMask");
    ASSERT_TRUE(wrongFrame.IsErr());
    EXPECT_NE(std::string(wrongFrame.GetError().Message()).find("frame serial"), std::string::npos);

    mask.identity = identity;
    mask.identity.outputId = duct::render::RenderOutputId{"editor.swapchain"};
    auto wrongOutput = RequireObjectMaskBindings(mask, identity, "ObjectMask");
    ASSERT_TRUE(wrongOutput.IsErr());
    EXPECT_NE(std::string(wrongOutput.GetError().Message()).find("output identity"),
              std::string::npos);
}

} // namespace

TEST(RenderGraphSemantics, ForeignGraphWithIdenticalShapeAndHandleIsRejected) {
    duct::frame_graph::FrameGraph first;
    duct::frame_graph::FrameGraph second;
    duct::frame_graph::FrameGraphTextureDesc desc{.width = 1280,
                                                  .height = 720,
                                                  .usage = duct::rhi::TextureUsage::ColorAttachment,
                                                  .samples = 1,
                                                  .format = duct::rhi::Format::R16G16B16A16_SFloat,
                                                  .debugName = "SceneColor"};
    auto resource = first.GetBuilder().CreateTexture(desc);
    ASSERT_TRUE(resource.IsOk());
    auto foreign = second.GetBuilder().CreateTexture(desc);
    ASSERT_TRUE(foreign.IsOk());
    ASSERT_EQ(resource.Unwrap(), foreign.Unwrap());
    auto binding = MakeSceneColor(MakeIdentity(), resource.Unwrap());
    binding.texture.scope = first.GetBuilder().GetScope();
    ASSERT_TRUE(
        ValidateGraphTextureMatchesBinding(first.GetBuilder(), binding.texture, "SceneColor")
            .IsOk());
    EXPECT_TRUE(
        ValidateGraphTextureMatchesBinding(second.GetBuilder(), binding.texture, "SceneColor")
            .IsErr());
    ASSERT_TRUE(first.GetBuilder().CreateTexture(desc).IsOk());
    ASSERT_TRUE(
        ValidateGraphTextureMatchesBinding(first.GetBuilder(), binding.texture, "SceneColor")
            .IsOk());
    ASSERT_TRUE(
        first.GetBuilder()
            .BeginPass("appended", duct::frame_graph::PassType::Graphics,
                       [](duct::frame_graph::ExecuteContext&) { return duct::Result<void>::Ok(); })
            .IsOk());
    EXPECT_TRUE(
        ValidateGraphTextureMatchesBinding(first.GetBuilder(), binding.texture, "SceneColor")
            .IsOk());
    auto moved = std::move(first);
    EXPECT_FALSE(first.GetBuilder().GetScope().IsValid());
    EXPECT_TRUE(
        ValidateGraphTextureMatchesBinding(moved.GetBuilder(), binding.texture, "SceneColor")
            .IsOk());
    first = std::move(moved);
    first.Reset();
    ASSERT_EQ(first.GetBuilder().CreateTexture(desc).Unwrap(), resource.Unwrap());
    EXPECT_TRUE(
        ValidateGraphTextureMatchesBinding(first.GetBuilder(), binding.texture, "SceneColor")
            .IsErr());
}
