#include "engine/rendering/gpu_runtime/gpu_runtime.h"
#include "engine/rendering/render_residency/render_residency_manager.h"
#include "engine/rendering/render_residency/render_residency_state.h"
#include "tests/shared/rendering/mock_rhi_device.h"

#include <gtest/gtest.h>

#include <string_view>

namespace {

TEST(GpuRuntimeTargets, RuntimeSkeletonCompilesAgainstRhiOnlyCreateDesc) {
    duct::tests::rendering::MockDevice device;
    duct::gpu_runtime::GpuRuntimeCreateDesc desc{
        .device = &device,
        .debugName = "unit gpu runtime",
    };

    auto runtimeResult = duct::gpu_runtime::GpuRuntime::Create(desc);
    ASSERT_TRUE(runtimeResult.IsOk()) << runtimeResult.GetMessage();
    EXPECT_EQ(runtimeResult.Unwrap().GetDevice().GetBackend(), duct::rhi::Backend::Vulkan);
}

TEST(GpuRuntimeTargets, RenderResidencySkeletonExposesTypedRuntimeState) {
    duct::render_residency::RenderResidencyMetrics metrics;
    EXPECT_EQ(metrics.residentMeshCount, 0u);
    EXPECT_EQ(std::string_view(duct::render_residency::ToString(
                  duct::render_residency::RenderResidencyState::Missing)),
              std::string_view("Missing"));
}

} // namespace
