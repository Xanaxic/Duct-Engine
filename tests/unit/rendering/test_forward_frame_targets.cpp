#include "engine/rendering/frame_graph/frame_graph.h"
#include "engine/rendering/frame_graph/frame_graph_physicalization_planner.h"
#include "engine/rendering/gpu_runtime/gpu_runtime.h"
#include "engine/rendering/pipelines/forward/forward_frame_target_manager.h"
#include "engine/rendering/pipelines/forward/traditional_geometry_backend.h"
#include "engine/rendering/render_transient_runtime/frame_graph_physicalize.h"
#include "engine/rendering/render_transient_runtime/gpu_runtime_ledger_sink.h"
#include "engine/rendering/render_transient_runtime/transient_resource_pool.h"
#include "tests/shared/rendering/mock_rhi_device.h"

#include <gtest/gtest.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <string>

namespace {

using duct::frame_graph::FrameGraph;
using duct::frame_graph::FrameGraphCompilePlan;
using duct::frame_graph::FrameGraphPhysicalizationPlan;
using duct::render_pipeline_forward::ForwardFrameTargetManager;
using duct::render_pipeline_forward::ForwardFrameTargetManagerConfig;
using duct::render_pipeline_forward::ForwardViewportOutput;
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

[[nodiscard]] auto ConfigureFrameTargets(ForwardFrameTargetManager& targets, MockDevice& device,
                                         duct::gpu_runtime::GpuRuntime& runtime)
    -> duct::Result<void> {
    const auto shaderBytes = MakeTestSpirvBytes();
    auto configure = targets.Configure(ForwardFrameTargetManagerConfig{
        .device = &device,
        .gpuRuntime = &runtime,
        .output = ForwardViewportOutput::ViewportTexture,
        .sceneColorFormat = duct::rhi::Format::R16G16B16A16_SFloat,
        .sceneDepthFormat = duct::rhi::Format::D32_SFloat,
        .viewportColorFormat = duct::rhi::Format::R8G8B8A8_UNorm,
        .sceneColorClearValue = {0.05F, 0.1F, 0.2F, 1.0F},
        .tonemapVertexShaderFormat = duct::rhi::ShaderBytecodeFormat::Spirv,
        .tonemapFragmentShaderFormat = duct::rhi::ShaderBytecodeFormat::Spirv,
        .tonemapVertexShaderBytecode = shaderBytes,
        .tonemapFragmentShaderBytecode = shaderBytes,
    });
    if (configure.IsErr()) {
        return configure;
    }
    return targets.UpdateRenderTargets(640, 360, 640, 360, duct::rhi::Format::B8G8R8A8_UNorm);
}

[[nodiscard]] auto BuildSceneTargetGraph(ForwardFrameTargetManager& targets, FrameGraph& graph)
    -> duct::Result<void> {
    auto declared = targets.DeclareSceneTargets(graph.GetBuilder());
    if (declared.IsErr()) {
        return declared;
    }
    auto& builder = graph.GetBuilder();
    auto pass = builder.BeginPass(
        "forward_scene_targets_test", duct::frame_graph::PassType::Graphics,
        [](duct::frame_graph::ExecuteContext&) { return duct::Result<void>::Ok(); },
        duct::frame_graph::FrameGraphBuilder::PassOptions{.hasSideEffects = true});
    if (pass.IsErr()) {
        return pass;
    }
    auto color = builder.SetColorAttachment(targets.SceneColorResource(), duct::rhi::LoadOp::Clear,
                                            duct::rhi::StoreOp::Store);
    if (color.IsErr()) {
        return color;
    }
    return builder.SetDepthAttachment(targets.SceneDepthResource(), duct::rhi::LoadOp::Clear,
                                      duct::rhi::StoreOp::Store);
}

[[nodiscard]] auto BuildPhysicalizationPlan(const FrameGraphCompilePlan& compilePlan,
                                            MockDevice& device)
    -> duct::Result<FrameGraphPhysicalizationPlan> {
    return duct::frame_graph::BuildPhysicalizationPlan(
        compilePlan, device,
        duct::frame_graph::FrameGraphTransientBudgetInput{
            .transientBudgetBytes = 0,
            .enableAliasing = true,
            .debugNamePrefix = "forward_frame_target_test",
        });
}

TEST(ForwardFrameTargets, DeclaresSceneColorAndDepthAsPhysicalizedTransients) {
    MockDevice device;
    auto runtimeResult = duct::gpu_runtime::GpuRuntime::Create(
        duct::gpu_runtime::GpuRuntimeCreateDesc{.device = &device});
    ASSERT_TRUE(runtimeResult.IsOk()) << runtimeResult.GetError().Message();
    auto runtime = std::move(runtimeResult).Unwrap();
    ForwardFrameTargetManager targets;
    auto configured = ConfigureFrameTargets(targets, device, runtime);
    ASSERT_TRUE(configured.IsOk()) << configured.GetError().Message();

    FrameGraph graph;
    auto built = BuildSceneTargetGraph(targets, graph);
    ASSERT_TRUE(built.IsOk()) << built.GetError().Message();
    auto compiled = graph.Compile();
    ASSERT_TRUE(compiled.IsOk()) << compiled.GetError().Message();
    auto compilePlan = graph.GetCompilePlan();
    ASSERT_TRUE(compilePlan.IsOk()) << compilePlan.GetError().Message();

    const auto& plan = compilePlan.Unwrap().get();
    const auto* sceneColor =
        duct::frame_graph::FindResourceRecord(plan, targets.SceneColorResource());
    const auto* sceneDepth =
        duct::frame_graph::FindResourceRecord(plan, targets.SceneDepthResource());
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
}

TEST(ForwardFrameTargets, BindsEachPhysicalizedSceneColorBeforeExecution) {
    MockDevice device;
    auto runtimeResult = duct::gpu_runtime::GpuRuntime::Create(
        duct::gpu_runtime::GpuRuntimeCreateDesc{.device = &device});
    ASSERT_TRUE(runtimeResult.IsOk()) << runtimeResult.GetError().Message();
    auto runtime = std::move(runtimeResult).Unwrap();
    ForwardFrameTargetManager targets;
    auto configured = ConfigureFrameTargets(targets, device, runtime);
    ASSERT_TRUE(configured.IsOk()) << configured.GetError().Message();
    auto resources = targets.EnsurePersistentTargetsAndTonemap();
    ASSERT_TRUE(resources.IsOk()) << resources.GetError().Message();

    TransientResourcePool pool;
    auto initialized = pool.Initialize(2);
    ASSERT_TRUE(initialized.IsOk()) << initialized.GetError().Message();
    GpuRuntimeLedgerSink ledger(runtime);
    auto rollbackToken = device.IssueAlreadyCompletedGpuRetirementTokenForIdleOrSynchronousWork(
        duct::rhi::GpuQueueClass::Graphics, "forward_frame_target_test_rollback");
    ASSERT_TRUE(rollbackToken.IsOk()) << rollbackToken.GetError().Message();

    for (std::uint32_t frameSlot = 0; frameSlot < 2; ++frameSlot) {
        FrameGraph graph;
        auto built = BuildSceneTargetGraph(targets, graph);
        ASSERT_TRUE(built.IsOk()) << "frame slot " << frameSlot << ": "
                                  << built.GetError().Message();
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
            duct::render::RenderFrameSlot{frameSlot}, rollbackToken.Unwrap(),
            PhysicalizePolicy{
                .enablePhysicalAliasing = true,
                .debugNamePrefix = "forward_frame_target_test",
            });
        ASSERT_TRUE(physicalized.IsOk())
            << "frame slot " << frameSlot << ": " << physicalized.GetError().Message();
        const auto sceneColor =
            physicalized.Unwrap().physicalization.textureHandles.find(targets.SceneColorResource());
        ASSERT_NE(sceneColor, physicalized.Unwrap().physicalization.textureHandles.end())
            << "frame slot " << frameSlot << " did not physicalize SceneColor";
        auto bound = targets.BindTonemapInput(sceneColor->second);
        ASSERT_TRUE(bound.IsOk()) << "frame slot " << frameSlot << ": "
                                  << bound.GetError().Message();
        EXPECT_EQ(device.GetUpdateBindGroupCount(), static_cast<std::size_t>(frameSlot + 1))
            << "Tonemap bind group was not refreshed for physicalized frame slot " << frameSlot;

        auto aborted = pool.AbortSlotResources(duct::render::RenderFrameSlot{frameSlot}, device,
                                               ledger, rollbackToken.Unwrap());
        ASSERT_TRUE(aborted.IsOk())
            << "frame slot " << frameSlot << ": " << aborted.GetError().Message();
    }

    pool.Destroy(device, ledger, rollbackToken.Unwrap());
    targets.DestroyResourcesOrFatal();
}

} // namespace
