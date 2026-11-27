#include "engine/rendering/frame_graph/frame_graph.h"
#include "engine/rendering/rhi/rhi_timestamp.h"
#include "tests/shared/rendering/gpu_test_helpers.h"
#include "tests/shared/rendering/presentation_clear_frame.h"

#include <gtest/gtest.h>

#include <array>
#include <string>
#include <vector>

TEST(GpuTimestamps, TwoGraphPassesFitInsideTheRetiredFrameRange) {
    using namespace duct;
#ifdef DUCT_TIMESTAMP_TEST_D3D12
    constexpr auto kBackend = rhi::Backend::D3D12;
    constexpr auto kSurface = platform::WindowSurfaceIntent::NativeHandleOnly;
#else
    constexpr auto kBackend = rhi::Backend::Vulkan;
    constexpr auto kSurface = platform::WindowSurfaceIntent::VulkanSurface;
#endif
    auto setup =
        tests::rendering::CreateGpuWindowTestContext({.windowTitle = "Duct timestamp integration",
                                                      .width = 320,
                                                      .height = 240,
                                                      .preferredBackend = kBackend,
                                                      .surfaceIntent = kSurface});
    if (setup.status == tests::rendering::GpuWindowSetupStatus::Skip) {
        GTEST_SKIP() << setup.message;
    }
    ASSERT_EQ(setup.status, tests::rendering::GpuWindowSetupStatus::Ready) << setup.message;
    auto& device = *setup.context.device;
    const auto& limits = device.GetFeatureProfile().limits;
    ASSERT_TRUE(limits.timestampQueries) << "P0 stop condition: GPU timestamps unavailable";
    ASSERT_GT(limits.timestampPeriodNs, 0.0);
    ASSERT_GT(limits.timestampValidBits, 0U);
    auto poolResult = device.CreateTimestampQueryPool({.count = 6, .debugName = "Two pass test"});
    ASSERT_TRUE(poolResult.IsOk()) << FormatError(poolResult.GetError());
    const auto pool = poolResult.Unwrap();
    auto begin =
        tests::rendering::BeginPresentationFrame(device, setup.context.primaryPresentationTarget);
    ASSERT_TRUE(begin.IsOk()) << FormatError(begin.GetError());
    auto active = std::move(begin).Unwrap();
    auto listResult = device.BeginCommandList();
    ASSERT_TRUE(listResult.IsOk()) << FormatError(listResult.GetError());
    auto& list = *listResult.Unwrap();
    ASSERT_TRUE(list.Begin().IsOk());
    ASSERT_TRUE(list.ResetTimestamps(pool, 0, 6).IsOk());
    ASSERT_TRUE(list.WriteTimestamp(pool, 0).IsOk());

    frame_graph::Graph graph;
    const auto acquired = active.acquired.front();
    auto imported = graph.GetBuilder().ImportPresentationTarget(
        "timestamp.presentation", acquired.target, acquired.info, active.frame);
    ASSERT_TRUE(imported.IsOk()) << FormatError(imported.GetError());
    const auto resource = imported.Unwrap();
    for (const auto* name : {"first_clear", "second_clear"}) {
        ASSERT_TRUE(graph.GetBuilder()
                        .BeginPass(name, frame_graph::PassType::Graphics,
                                   [resource, info = acquired.info](
                                       frame_graph::ExecuteContext& context) -> Result<void> {
                                       auto target = context.ResolvePresentationTarget(
                                           resource, frame_graph::FrameAccessIntent::Write);
                                       if (target.IsErr()) {
                                           return PropagateError(std::move(target).TakeError());
                                       }
                                       rhi::RenderingInfo rendering{};
                                       rendering.colorAttachment.target.kind =
                                           rhi::RenderingAttachmentTargetKind::PresentationTarget;
                                       rendering.colorAttachment.target.presentationTarget =
                                           target.Unwrap();
                                       rendering.colorAttachment.format = info.colorFormat;
                                       rendering.colorAttachment.loadOp = rhi::LoadOp::Clear;
                                       rendering.colorAttachment.storeOp = rhi::StoreOp::Store;
                                       rendering.colorAttachment.finalState =
                                           rhi::ResourceState::Present;
                                       rendering.renderWidth = info.width;
                                       rendering.renderHeight = info.height;
                                       rendering.transitionPolicy =
                                           rhi::RenderingTransitionPolicy::External;
                                       auto recorded =
                                           context.commandList.BeginRendering(rendering);
                                       if (recorded.IsErr()) {
                                           return recorded;
                                       }
                                       return context.commandList.EndRendering();
                                   },
                                   {.hasSideEffects = true})
                        .IsOk());
        ASSERT_TRUE(graph.GetBuilder()
                        .SetColorAttachment(resource, rhi::LoadOp::Clear, rhi::StoreOp::Store)
                        .IsOk());
    }
    ASSERT_TRUE(graph.Compile().IsOk());
    std::vector<frame_graph::PassTimingMetadata> names;
    bool truncated = false;
    frame_graph::PassTimestamps timing{
        .pool = pool, .first = 0, .passLimit = 2, .passes = &names, .truncated = &truncated};
    auto execute = graph.Execute(device, list, {}, &timing);
    ASSERT_TRUE(execute.IsOk()) << FormatError(execute.GetError());
    ASSERT_EQ(names.size(), 2U);
    EXPECT_FALSE(truncated);
    ASSERT_TRUE(list.WriteTimestamp(pool, 5).IsOk());
    ASSERT_TRUE(list.ResolveTimestamps(pool, 0, 6).IsOk());
    ASSERT_TRUE(list.End().IsOk());

    std::array<std::uint64_t, 6> ticks{99, 99, 99, 99, 99, 99};
    auto early = device.ReadTimestamps(pool, 0, 6, ticks);
    ASSERT_TRUE(early.IsOk()) << FormatError(early.GetError());
    EXPECT_FALSE(early.Unwrap());
    EXPECT_EQ(ticks, (std::array<std::uint64_t, 6>{99, 99, 99, 99, 99, 99}));
    auto submit = tests::rendering::ConsumeSubmitAndPresentOutcome(
        device.SubmitAndPresent(std::move(active.batch), list));
    ASSERT_TRUE(submit.IsOk()) << FormatError(submit.GetError());
    ASSERT_TRUE(device.WaitForFrameCompletion(active.frame).IsOk());
    auto ready = device.ReadTimestamps(pool, 0, 6, ticks);
    ASSERT_TRUE(ready.IsOk()) << FormatError(ready.GetError());
    ASSERT_TRUE(ready.Unwrap());
    std::array<std::uint64_t, 6> relative;
    for (std::size_t index = 0; index < ticks.size(); ++index) {
        relative[index] =
            rhi::TimestampDeltaTicks(ticks[0], ticks[index], limits.timestampValidBits);
        if (index > 0) {
            EXPECT_GE(relative[index], relative[index - 1]);
        }
    }
    const auto passSum = (relative[2] - relative[1]) + (relative[4] - relative[3]);
    EXPECT_LE(passSum, relative[5]);
    const double unattributed = static_cast<double>(relative[5]) - static_cast<double>(passSum);
    EXPECT_GE(unattributed, 0.0);
    device.DestroyTimestampQueryPool(pool);
}
