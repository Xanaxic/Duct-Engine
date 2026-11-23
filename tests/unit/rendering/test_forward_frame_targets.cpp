#include "engine/core/error/error_code.h"
#include "engine/rendering/frame_graph/frame_graph.h"
#include "engine/rendering/frame_graph/frame_graph_physicalization_planner.h"
#include "engine/rendering/gpu_runtime/gpu_runtime.h"
#include "engine/rendering/pipelines/forward/forward_frame_target_manager.h"
#include "engine/rendering/pipelines/forward/forward_render_pipeline.h"
#include "engine/rendering/postprocess/post_chain.h"
#include "engine/rendering/render_core/render_graph_semantics.h"
#include "engine/rendering/render_transient_runtime/frame_graph_physicalize.h"
#include "engine/rendering/render_transient_runtime/gpu_runtime_ledger_sink.h"
#include "engine/rendering/render_transient_runtime/transient_resource_pool.h"
#include "engine/rendering/rhi/rhi_presentation.h"
#include "tests/shared/rendering/mock_rhi_device.h"

#include <gtest/gtest.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <string>

#include <type_traits>
static_assert(!std::is_copy_constructible_v<duct::render_pipeline_forward::FrameTargets>);
static_assert(!std::is_copy_assignable_v<duct::render_pipeline_forward::FrameTargets>);
static_assert(!std::is_move_constructible_v<duct::render_pipeline_forward::FrameTargets>);
static_assert(!std::is_move_assignable_v<duct::render_pipeline_forward::FrameTargets>);

namespace {

using duct::frame_graph::CompilePlan;
using duct::frame_graph::Graph;
using duct::frame_graph::PhysicalizationPlan;
using duct::postprocess::PostChain;
using duct::postprocess::PostChainConfig;
using duct::render::ColorDomain;
using duct::render::GraphBindingIdentity;
using duct::render_pipeline_forward::FrameTargets;
using duct::render_pipeline_forward::FrameTargetsConfig;
using duct::render_pipeline_forward::ViewportOutput;
using duct::render_transient_runtime::GpuRuntimeLedgerSink;
using duct::render_transient_runtime::PhysicalizePolicy;
using duct::render_transient_runtime::TransientResourcePool;
using duct::tests::rendering::MockDevice;

[[nodiscard]] auto MakeTestSpirvBytes() -> std::array<std::byte, 4> {
    std::array<std::byte, 4> bytes{};
    const std::uint32_t magic = 0x07230203;
    std::memcpy(bytes.data(), &magic, sizeof(magic));
    return bytes;
}

[[nodiscard]] auto MakeIdentity() -> GraphBindingIdentity {
    return GraphBindingIdentity{
        .frameSerial = duct::render::FrameSerial{.value = 1},
        .outputId = duct::render::OutputId{"editor.viewport"},
    };
}

[[nodiscard]] auto MakeFrameResource() -> duct::rhi::FrameResourceContext {
    return duct::rhi::FrameResourceContext{
        .frameSlot = 0,
        .framesInFlight = 2,
        .frameSerial = 1,
    };
}

[[nodiscard]] auto ConfigureFrameTargets(FrameTargets& targets, MockDevice& device,
                                         duct::gpu_runtime::Runtime& runtime)
    -> duct::Result<void> {
    auto configure = targets.Configure(FrameTargetsConfig{
        .device = &device,
        .gpuRuntime = &runtime,
        .output = ViewportOutput::ViewportTexture,
        .sceneColorFormat = duct::rhi::Format::R16G16B16A16_SFloat,
        .sceneDepthFormat = duct::rhi::Format::D32_SFloat,
        .viewportColorFormat = duct::rhi::Format::R8G8B8A8_UNorm,
        .sceneColorClearValue = {0.05F, 0.1F, 0.2F, 1.0F},
    });
    if (configure.IsErr()) {
        return configure;
    }
    return targets.UpdateRenderTargets(640, 360, 1920, 1080, duct::rhi::Format::B8G8R8A8_UNorm);
}

[[nodiscard]] auto BuildSceneTargetGraph(FrameTargets& targets, Graph& graph)
    -> duct::Result<void> {
    auto declared = targets.DeclareSceneTargets(graph.GetBuilder(), MakeIdentity());
    if (declared.IsErr()) {
        return declared;
    }
    const auto sceneColor = targets.PublishedSceneColor();
    const auto sceneDepth = targets.PublishedSceneDepth();
    if (!sceneColor.has_value() || !sceneDepth.has_value()) {
        return duct::Result<void>::Err(duct::ErrorCode::InvalidState,
                                       "scene targets were not published",
                                       duct::ErrorSubsystem::Rendering);
    }
    auto& builder = graph.GetBuilder();
    auto pass = builder.BeginPass(
        "forward_scene_targets_test", duct::frame_graph::PassType::Graphics,
        [](duct::frame_graph::ExecuteContext&) { return duct::Result<void>::Ok(); },
        duct::frame_graph::Builder::PassOptions{.hasSideEffects = true});
    if (pass.IsErr()) {
        return pass;
    }
    auto color = builder.SetColorAttachment(sceneColor->texture.resource, duct::rhi::LoadOp::Clear,
                                            duct::rhi::StoreOp::Store);
    if (color.IsErr()) {
        return color;
    }
    return builder.SetDepthAttachment(sceneDepth->texture.resource, duct::rhi::LoadOp::Clear,
                                      duct::rhi::StoreOp::Store);
}

[[nodiscard]] auto BuildPhysicalizationPlan(const CompilePlan& compilePlan, MockDevice& device)
    -> duct::Result<PhysicalizationPlan> {
    return duct::frame_graph::BuildPhysicalizationPlan(
        compilePlan, device,
        duct::frame_graph::TransientBudgetInput{
            .transientBudgetBytes = 0,
            .enableAliasing = true,
            .debugNamePrefix = "forward_frame_target_test",
        });
}

TEST(ForwardFrameTargets, ConfiguresWithoutTonemapBytecode) {
    MockDevice device;
    auto runtimeResult =
        duct::gpu_runtime::Runtime::Create(duct::gpu_runtime::CreateDesc{.device = &device});
    ASSERT_TRUE(runtimeResult.IsOk()) << runtimeResult.GetError().Message();
    auto runtime = std::move(runtimeResult).Unwrap();
    FrameTargets targets;
    auto configured = ConfigureFrameTargets(targets, device, runtime);
    ASSERT_TRUE(configured.IsOk()) << configured.GetError().Message();
    auto persistent = targets.EnsurePersistentTargets();
    ASSERT_TRUE(persistent.IsOk()) << persistent.GetError().Message();
    ASSERT_TRUE(targets.PersistentOutput().has_value());
    EXPECT_TRUE(duct::render::IsValid(*targets.PersistentOutput()));
    targets.DestroyResourcesOrFatal();
}

TEST(ForwardFrameTargets, DeclaresSceneColorAndDepthAsPhysicalizedTransients) {
    MockDevice device;
    auto runtimeResult =
        duct::gpu_runtime::Runtime::Create(duct::gpu_runtime::CreateDesc{.device = &device});
    ASSERT_TRUE(runtimeResult.IsOk()) << runtimeResult.GetError().Message();
    auto runtime = std::move(runtimeResult).Unwrap();
    FrameTargets targets;
    auto configured = ConfigureFrameTargets(targets, device, runtime);
    ASSERT_TRUE(configured.IsOk()) << configured.GetError().Message();

    Graph graph;
    auto built = BuildSceneTargetGraph(targets, graph);
    ASSERT_TRUE(built.IsOk()) << built.GetError().Message();
    auto compiled = graph.Compile();
    ASSERT_TRUE(compiled.IsOk()) << compiled.GetError().Message();
    auto compilePlan = graph.GetCompilePlan();
    ASSERT_TRUE(compilePlan.IsOk()) << compilePlan.GetError().Message();

    const auto publishedColor = targets.PublishedSceneColor();
    const auto publishedDepth = targets.PublishedSceneDepth();
    ASSERT_TRUE(publishedColor.has_value());
    ASSERT_TRUE(publishedDepth.has_value());
    EXPECT_EQ(publishedColor->colorDomain, ColorDomain::SceneLinearHdr);
    EXPECT_EQ(publishedColor->texture.extent.width, 640U);
    EXPECT_EQ(publishedColor->texture.extent.height, 360U);

    const auto& plan = compilePlan.Unwrap().get();
    const auto* sceneColor =
        duct::frame_graph::FindResourceRecord(plan, publishedColor->texture.resource);
    const auto* sceneDepth =
        duct::frame_graph::FindResourceRecord(plan, publishedDepth->texture.resource);
    ASSERT_NE(sceneColor, nullptr) << "compiled Forward graph lost SceneColor";
    ASSERT_NE(sceneDepth, nullptr) << "compiled Forward graph lost SceneDepth";
    EXPECT_EQ(sceneColor->lifetime, duct::frame_graph::FrameResourceLifetime::Transient);
    EXPECT_EQ(sceneDepth->lifetime, duct::frame_graph::FrameResourceLifetime::Transient);
    EXPECT_EQ(sceneColor->textureUsage, duct::rhi::TextureUsage::ColorAttachment |
                                            duct::rhi::TextureUsage::Sampled |
                                            duct::rhi::TextureUsage::TransferSrc);
    EXPECT_EQ(sceneDepth->textureUsage,
              duct::rhi::TextureUsage::DepthStencilAttachment | duct::rhi::TextureUsage::Sampled);
    ASSERT_TRUE(sceneColor->optimizedClearValue.has_value());
    EXPECT_FLOAT_EQ(sceneColor->optimizedClearValue->color.r, 0.05F);
    EXPECT_FLOAT_EQ(sceneColor->optimizedClearValue->color.g, 0.1F);
    EXPECT_FLOAT_EQ(sceneColor->optimizedClearValue->color.b, 0.2F);
    EXPECT_FLOAT_EQ(sceneColor->optimizedClearValue->color.a, 1.0F);
    ASSERT_TRUE(sceneDepth->optimizedClearValue.has_value());
    EXPECT_FLOAT_EQ(sceneDepth->optimizedClearValue->depth, 1.0F);
    EXPECT_FALSE(sceneColor->texture.IsValid())
        << "SceneColor must not import a persistent texture";
    EXPECT_FALSE(sceneDepth->texture.IsValid())
        << "SceneDepth must not import a persistent texture";

    auto physicalizationPlan = BuildPhysicalizationPlan(plan, device);
    ASSERT_TRUE(physicalizationPlan.IsOk()) << physicalizationPlan.GetError().Message();
    EXPECT_FALSE(physicalizationPlan.Unwrap().allocations.empty())
        << "Forward SceneColor/SceneDepth must create real transient allocations";
    targets.DestroyResourcesOrFatal();
}

TEST(ForwardFrameTargets, SceneExtentStaysOnViewWhenPresentationExtentDiffers) {
    MockDevice device;
    auto runtimeResult =
        duct::gpu_runtime::Runtime::Create(duct::gpu_runtime::CreateDesc{.device = &device});
    ASSERT_TRUE(runtimeResult.IsOk()) << runtimeResult.GetError().Message();
    auto runtime = std::move(runtimeResult).Unwrap();
    FrameTargets targets;
    auto configured = ConfigureFrameTargets(targets, device, runtime);
    ASSERT_TRUE(configured.IsOk()) << configured.GetError().Message();
    auto persistent = targets.EnsurePersistentTargets();
    ASSERT_TRUE(persistent.IsOk()) << persistent.GetError().Message();

    Graph graph;
    auto declared = targets.DeclareSceneTargets(graph.GetBuilder(), MakeIdentity());
    ASSERT_TRUE(declared.IsOk()) << declared.GetError().Message();
    auto display = targets.ImportDisplayOutput(graph.GetBuilder(), MakeIdentity(),
                                               MakeFrameResource(), nullptr);
    ASSERT_TRUE(display.IsOk()) << display.GetError().Message();

    const auto sceneColor = targets.PublishedSceneColor();
    ASSERT_TRUE(sceneColor.has_value());
    EXPECT_EQ(sceneColor->texture.extent.width, 640U);
    EXPECT_EQ(sceneColor->texture.extent.height, 360U);
    EXPECT_EQ(display.Unwrap().texture.extent.width, 640U);
    EXPECT_EQ(display.Unwrap().texture.extent.height, 360U);
    EXPECT_NE(display.Unwrap().texture.extent.width, 1920U);
    EXPECT_EQ(display.Unwrap().colorDomain, ColorDomain::DisplayAcesUnorm);
    ASSERT_TRUE(targets.PersistentOutput().has_value());
    EXPECT_EQ(targets.PersistentOutput()->extent.width, 640U);
    EXPECT_EQ(targets.PersistentOutput()->extent.height, 360U);
    targets.DestroyResourcesOrFatal();
}

TEST(ForwardFrameTargets, EndFrameFalseDoesNotCommitPendingContent) {
    MockDevice device;
    auto runtimeResult =
        duct::gpu_runtime::Runtime::Create(duct::gpu_runtime::CreateDesc{.device = &device});
    ASSERT_TRUE(runtimeResult.IsOk()) << runtimeResult.GetError().Message();
    auto runtime = std::move(runtimeResult).Unwrap();
    FrameTargets targets;
    auto configured = ConfigureFrameTargets(targets, device, runtime);
    ASSERT_TRUE(configured.IsOk()) << configured.GetError().Message();
    auto persistent = targets.EnsurePersistentTargets();
    ASSERT_TRUE(persistent.IsOk()) << persistent.GetError().Message();
    const auto firstTexture = targets.PersistentOutput()->texture;

    Graph graph;
    ASSERT_TRUE(targets.DeclareSceneTargets(graph.GetBuilder(), MakeIdentity()).IsOk());
    ASSERT_TRUE(
        targets
            .ImportDisplayOutput(graph.GetBuilder(), MakeIdentity(), MakeFrameResource(), nullptr)
            .IsOk());
    targets.NotePendingDisplayContent();
    EXPECT_TRUE(targets.HasPendingContent());
    EXPECT_FALSE(targets.HasCommittedContent());

    targets.EndFrame(false);
    EXPECT_FALSE(targets.HasPendingContent());
    EXPECT_FALSE(targets.HasCommittedContent());
    EXPECT_FALSE(targets.PublishedSceneColor().has_value());
    EXPECT_FALSE(targets.PublishedDisplayColor().has_value());
    ASSERT_TRUE(targets.PersistentOutput().has_value());
    EXPECT_EQ(targets.PersistentOutput()->texture, firstTexture);

    graph.Reset();
    ASSERT_TRUE(targets.PersistentOutput().has_value());
    EXPECT_EQ(targets.PersistentOutput()->texture, firstTexture);
    targets.DestroyResourcesOrFatal();
}

TEST(ForwardFrameTargets, EndFrameTrueCommitsPendingContent) {
    MockDevice device;
    auto runtimeResult =
        duct::gpu_runtime::Runtime::Create(duct::gpu_runtime::CreateDesc{.device = &device});
    ASSERT_TRUE(runtimeResult.IsOk()) << runtimeResult.GetError().Message();
    auto runtime = std::move(runtimeResult).Unwrap();
    FrameTargets targets;
    auto configured = ConfigureFrameTargets(targets, device, runtime);
    ASSERT_TRUE(configured.IsOk()) << configured.GetError().Message();
    auto persistent = targets.EnsurePersistentTargets();
    ASSERT_TRUE(persistent.IsOk()) << persistent.GetError().Message();

    Graph graph;
    ASSERT_TRUE(targets.DeclareSceneTargets(graph.GetBuilder(), MakeIdentity()).IsOk());
    ASSERT_TRUE(
        targets
            .ImportDisplayOutput(graph.GetBuilder(), MakeIdentity(), MakeFrameResource(), nullptr)
            .IsOk());
    targets.NotePendingDisplayContent();
    targets.EndFrame(true);
    EXPECT_FALSE(targets.HasPendingContent());
    EXPECT_TRUE(targets.HasCommittedContent());
    EXPECT_FALSE(targets.PublishedSceneColor().has_value());
    targets.DestroyResourcesOrFatal();
}

TEST(ForwardFrameTargets, ResizePublishesNewGenerationWithoutInheritedContent) {
    MockDevice device;
    auto runtimeResult =
        duct::gpu_runtime::Runtime::Create(duct::gpu_runtime::CreateDesc{.device = &device});
    ASSERT_TRUE(runtimeResult.IsOk()) << runtimeResult.GetError().Message();
    auto runtime = std::move(runtimeResult).Unwrap();
    FrameTargets targets;
    auto configured = ConfigureFrameTargets(targets, device, runtime);
    ASSERT_TRUE(configured.IsOk()) << configured.GetError().Message();
    auto persistent = targets.EnsurePersistentTargets();
    ASSERT_TRUE(persistent.IsOk()) << persistent.GetError().Message();

    Graph firstGraph;
    ASSERT_TRUE(targets.DeclareSceneTargets(firstGraph.GetBuilder(), MakeIdentity()).IsOk());
    ASSERT_TRUE(targets
                    .ImportDisplayOutput(firstGraph.GetBuilder(), MakeIdentity(),
                                         MakeFrameResource(), nullptr)
                    .IsOk());
    targets.NotePendingDisplayContent();
    targets.EndFrame(true);
    ASSERT_TRUE(targets.HasCommittedContent());
    const auto firstOutput = *targets.PersistentOutput();

    auto resized =
        targets.UpdateRenderTargets(1280, 720, 1920, 1080, duct::rhi::Format::B8G8R8A8_UNorm);
    ASSERT_TRUE(resized.IsOk()) << resized.GetError().Message();
    auto recreated = targets.EnsurePersistentTargets();
    ASSERT_TRUE(recreated.IsOk()) << recreated.GetError().Message();
    const auto secondOutput = *targets.PersistentOutput();
    EXPECT_NE(secondOutput.generation, firstOutput.generation);
    EXPECT_NE(secondOutput.texture, firstOutput.texture);
    EXPECT_EQ(secondOutput.extent.width, 1280U);
    EXPECT_EQ(secondOutput.extent.height, 720U);
    EXPECT_FALSE(targets.HasCommittedContent());
    EXPECT_FALSE(targets.HasPendingContent());
    EXPECT_FALSE(targets.PublishedDisplayColor().has_value());
    targets.DestroyResourcesOrFatal();
}

TEST(ForwardFrameTargets, CreateFailureKeepsPreviousPersistentRecord) {
    MockDevice device;
    auto runtimeResult =
        duct::gpu_runtime::Runtime::Create(duct::gpu_runtime::CreateDesc{.device = &device});
    ASSERT_TRUE(runtimeResult.IsOk()) << runtimeResult.GetError().Message();
    auto runtime = std::move(runtimeResult).Unwrap();
    FrameTargets targets;
    auto configured = ConfigureFrameTargets(targets, device, runtime);
    ASSERT_TRUE(configured.IsOk()) << configured.GetError().Message();
    auto persistent = targets.EnsurePersistentTargets();
    ASSERT_TRUE(persistent.IsOk()) << persistent.GetError().Message();
    const auto firstOutput = *targets.PersistentOutput();

    auto resized =
        targets.UpdateRenderTargets(1280, 720, 1920, 1080, duct::rhi::Format::B8G8R8A8_UNorm);
    ASSERT_TRUE(resized.IsOk()) << resized.GetError().Message();
    device.SetFailNextCreateTexture(true);
    auto failed = targets.EnsurePersistentTargets();
    ASSERT_TRUE(failed.IsErr());
    const auto afterFailure = targets.PersistentOutput();
    ASSERT_TRUE(afterFailure.has_value());
    EXPECT_EQ(afterFailure->texture, firstOutput.texture);
    EXPECT_EQ(afterFailure->generation, firstOutput.generation);
    EXPECT_EQ(afterFailure->extent.width, firstOutput.extent.width);
    targets.DestroyResourcesOrFatal();
}

TEST(ForwardFrameTargets, DeviceLostDestroyResourcesAbandonsViewportColorWithoutDeviceDestroy) {
    MockDevice device;
    auto runtimeResult =
        duct::gpu_runtime::Runtime::Create(duct::gpu_runtime::CreateDesc{.device = &device});
    ASSERT_TRUE(runtimeResult.IsOk()) << runtimeResult.GetError().Message();
    auto runtime = std::move(runtimeResult).Unwrap();
    FrameTargets targets;
    auto configured = ConfigureFrameTargets(targets, device, runtime);
    ASSERT_TRUE(configured.IsOk()) << configured.GetError().Message();
    auto persistent = targets.EnsurePersistentTargets();
    ASSERT_TRUE(persistent.IsOk()) << persistent.GetError().Message();
    ASSERT_TRUE(targets.PersistentOutput().has_value());
    const auto textureIndex = targets.PersistentOutput()->texture.index;
    const auto progressBefore = device.GetLastSubmittedGpuProgress();

    device.NotifyDeviceLost();
    targets.DestroyResourcesOrFatal();

    // Abandoned instead of retired: no completed token was requested and the lost device was not
    // asked to destroy the record.
    EXPECT_EQ(device.GetLastSubmittedGpuProgress(), progressBefore);
    EXPECT_FALSE(device.GetTextureDestroyed(textureIndex));
    EXPECT_FALSE(targets.PersistentOutput().has_value());
}

TEST(ForwardFrameTargets, PostChainBindsPhysicalizedSceneColor) {
    MockDevice device;
    auto runtimeResult =
        duct::gpu_runtime::Runtime::Create(duct::gpu_runtime::CreateDesc{.device = &device});
    ASSERT_TRUE(runtimeResult.IsOk()) << runtimeResult.GetError().Message();
    auto runtime = std::move(runtimeResult).Unwrap();
    FrameTargets targets;
    auto configured = ConfigureFrameTargets(targets, device, runtime);
    ASSERT_TRUE(configured.IsOk()) << configured.GetError().Message();
    auto persistent = targets.EnsurePersistentTargets();
    ASSERT_TRUE(persistent.IsOk()) << persistent.GetError().Message();

    const auto shaderBytes = MakeTestSpirvBytes();
    PostChain postChain;
    auto postConfigured = postChain.Configure(PostChainConfig{
        .gpuRuntime = &runtime,
        .tonemapVertexShader =
            {
                .format = duct::rhi::ShaderBytecodeFormat::Spirv,
                .bytecode = shaderBytes,
                .entryPoint = "main",
            },
        .tonemapFragmentShader =
            {
                .format = duct::rhi::ShaderBytecodeFormat::Spirv,
                .bytecode = shaderBytes,
                .entryPoint = "main",
            },
    });
    ASSERT_TRUE(postConfigured.IsOk()) << postConfigured.GetError().Message();
    auto prepared = postChain.Prepare(targets.DisplayOutputFormat());
    ASSERT_TRUE(prepared.IsOk()) << prepared.GetError().Message();

    TransientResourcePool pool;
    auto initialized = pool.Initialize(2);
    ASSERT_TRUE(initialized.IsOk()) << initialized.GetError().Message();
    GpuRuntimeLedgerSink ledger(runtime);
    auto rollbackToken = device.IssueCompletedRetirementToken(duct::rhi::GpuQueueClass::Graphics,
                                                              "forward_frame_target_test_rollback");
    ASSERT_TRUE(rollbackToken.IsOk()) << rollbackToken.GetError().Message();

    for (std::uint32_t frameSlot = 0; frameSlot < 2; ++frameSlot) {
        Graph graph;
        auto built = BuildSceneTargetGraph(targets, graph);
        ASSERT_TRUE(built.IsOk()) << "frame slot " << frameSlot << ": "
                                  << built.GetError().Message();
        auto frame = MakeFrameResource();
        frame.frameSlot = frameSlot;
        const auto display =
            targets.ImportDisplayOutput(graph.GetBuilder(), MakeIdentity(), frame, nullptr);
        ASSERT_TRUE(display.IsOk()) << display.GetError().Message();
        ASSERT_TRUE(targets.PublishedSceneColor().has_value());
        const auto recorded = postChain.Build(graph, *targets.PublishedSceneColor(),
                                              display.Unwrap(), true, 1.0F, frameSlot);
        ASSERT_TRUE(recorded.IsOk()) << recorded.GetError().Message();
        auto compiled = graph.Compile();
        ASSERT_TRUE(compiled.IsOk())
            << "frame slot " << frameSlot << ": " << compiled.GetError().Message();
        auto compilePlan = graph.GetCompilePlan();
        ASSERT_TRUE(compilePlan.IsOk())
            << "frame slot " << frameSlot << ": " << compilePlan.GetError().Message();
        auto physicalizationPlan = BuildPhysicalizationPlan(compilePlan.Unwrap().get(), device);
        ASSERT_TRUE(physicalizationPlan.IsOk())
            << "frame slot " << frameSlot << ": " << physicalizationPlan.GetError().Message();

        auto physicalized = duct::render_transient_runtime::Physicalize(
            compilePlan.Unwrap().get(), physicalizationPlan.Unwrap(), pool, device, ledger,
            duct::render::FrameSlot{frameSlot}, rollbackToken.Unwrap(),
            PhysicalizePolicy{
                .enablePhysicalAliasing = true,
                .debugNamePrefix = "forward_frame_target_test",
            });
        ASSERT_TRUE(physicalized.IsOk())
            << "frame slot " << frameSlot << ": " << physicalized.GetError().Message();
        const auto publishedColor = targets.PublishedSceneColor();
        ASSERT_TRUE(publishedColor.has_value());
        const auto sceneColor = physicalized.Unwrap().physicalization.textureHandles.find(
            publishedColor->texture.resource);
        ASSERT_NE(sceneColor, physicalized.Unwrap().physicalization.textureHandles.end())
            << "frame slot " << frameSlot << " did not physicalize SceneColor";
        auto bound = postChain.BindSceneColor({"editor.viewport"}, sceneColor->second);
        ASSERT_TRUE(bound.IsOk()) << "frame slot " << frameSlot << ": "
                                  << bound.GetError().Message();
        EXPECT_EQ(device.GetUpdateBindGroupCount(), static_cast<std::size_t>(frameSlot + 1))
            << "Tonemap bind group was not refreshed for physicalized frame slot " << frameSlot;

        auto aborted = pool.AbortSlotResources(duct::render::FrameSlot{frameSlot}, device, ledger,
                                               rollbackToken.Unwrap());
        ASSERT_TRUE(aborted.IsOk())
            << "frame slot " << frameSlot << ": " << aborted.GetError().Message();
        postChain.EndFrame(false, {});
        targets.EndFrame(false);
        EXPECT_FALSE(targets.HasCommittedContent());
    }

    pool.Destroy(device, ledger, rollbackToken.Unwrap());
    postChain.DestroyResourcesOrFatal();
    targets.DestroyResourcesOrFatal();
}

} // namespace
