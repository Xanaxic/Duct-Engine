#include "engine/platform/platform.h"
#include "engine/platform/window.h"
#include "engine/rendering/rhi/rhi_device.h"
#include "tests/shared/rendering/presentation_clear_frame.h"
#include "tests/shared/rendering/required_validation_diagnostics_guard.h"

#if defined(DUCT_RESOURCE_TEST_D3D12)
#include "engine/rendering/d3d12/d3d12_device_internal.h"
#ifdef CreateWindow
#undef CreateWindow
#endif
#else
#include "engine/rendering/vulkan/vk_device_internal.h"
#endif

#include <gtest/gtest.h>

// The seam reaches the existing backend failure boundary without adding a product fault API.
#if defined(DUCT_RESOURCE_TEST_D3D12)
namespace duct::rhi::d3d12 {
struct DeviceTestAccess {
    static void LoseTracking(Device& device) {
        device.impl_->deviceLostTracker_.RecordTrackingFailure(
            "Controlled tracking failure", [&device] { return device.impl_->WaitForGpu(); });
    }
    static auto RemoveNativeDevice(Device& device) -> HRESULT {
        Microsoft::WRL::ComPtr<ID3D12Device5> native;
        const HRESULT query = device.impl_->device_.As(&native);
        if (FAILED(query)) {
            return query;
        }
        native->RemoveDevice();
        return device.impl_->device_->GetDeviceRemovedReason();
    }
};
} // namespace duct::rhi::d3d12
#else
namespace duct::rhi::vulkan {
struct DeviceTestAccess {
    static void LoseTracking(Device& device) {
        device.impl_->RecordTrackingFailure("Controlled tracking failure");
    }
};
} // namespace duct::rhi::vulkan
#endif

namespace {
using namespace duct;

#if defined(DUCT_RESOURCE_TEST_D3D12)
namespace backend = rhi::d3d12;
constexpr auto kBackend = rhi::Backend::D3D12;
constexpr auto kSurface = platform::WindowSurfaceIntent::NativeHandleOnly;
#else
namespace backend = rhi::vulkan;
constexpr auto kBackend = rhi::Backend::Vulkan;
constexpr auto kSurface = platform::WindowSurfaceIntent::VulkanSurface;
#endif

class RhiDeviceLoss : public testing::Test {
  protected:
    void SetUp() override {
        auto platform = platform::Platform::Create({.appName = "Device loss contract"});
        ASSERT_TRUE(platform.IsOk()) << platform.GetError().Message();
        platform_.emplace(std::move(platform).Unwrap());
        auto window = platform_->CreateWindow(
            {.title = "Device loss contract",
             .width = 64,
             .height = 64,
             .surfaceIntent = kSurface,
             .initialVisibility = platform::WindowInitialVisibility::Deferred});
        ASSERT_TRUE(window.IsOk()) << window.GetError().Message();
        window_.emplace(std::move(window).Unwrap());
        rhi::Config config;
        config.preferredBackend = kBackend;
        config.validationPolicy = rhi::ValidationPolicy::Required;
        auto created = rhi::CreateDevice(config, *window_);
        ASSERT_TRUE(created.IsOk()) << created.GetError().Message();
        auto result = std::move(created).Unwrap();
        target_ = result.primaryPresentationTarget;
        device_ = std::move(result.device);
        diagnostics_ = device_->GetValidationDiagnostics();
        ASSERT_NE(diagnostics_, nullptr);
        const auto report = diagnostics_->CaptureReport();
        ASSERT_TRUE(tests::rendering::HasRequiredValidationFacilities(report, kBackend));
        ASSERT_EQ(report.warningCount, 0U);
        ASSERT_EQ(report.errorCount, 0U);
        ASSERT_EQ(report.corruptionCount, 0U);
        ASSERT_EQ(report.droppedMessageCount, 0U);
        ASSERT_FALSE(report.overflowed);
    }

    void TearDown() override {
        device_.reset();
        if (diagnostics_) {
            EXPECT_TRUE(diagnostics_->CaptureReport().finalized);
        }
    }

    auto BackendDevice() -> backend::Device& { return static_cast<backend::Device&>(*device_); }

    std::optional<platform::Platform> platform_;
    std::optional<platform::Window> window_;
    std::unique_ptr<rhi::Device> device_;
    rhi::PresentationTargetHandle target_;
    rhi::ValidationDiagnosticsHandle diagnostics_;
};

TEST_F(RhiDeviceLoss, TrackingFailureDrainsAndNotifiesOnceBeforeResourceCleanup) {
    auto submitted = tests::rendering::SubmitPresentationClearFrame(
        *device_, target_, rhi::ClearColor{0.1F, 0.2F, 0.3F, 1.0F});
    ASSERT_TRUE(submitted.IsOk()) << submitted.GetError().Message();
    auto created = device_->CreateBuffer(
        {.size = 64, .usage = rhi::BufferUsage::Vertex, .memoryUsage = rhi::MemoryUsage::CpuToGpu});
    ASSERT_TRUE(created.IsOk()) << created.GetError().Message();
    const auto buffer = created.Unwrap();
    std::uint32_t notifications = 0;
    auto observer = device_->RegisterDeviceLostObserver([&](const rhi::DeviceLostInfo& info) {
        EXPECT_EQ(info.error, ErrorCode::DeviceLost);
        EXPECT_TRUE(device_->IsDeviceLost());
        device_->DestroyBuffer(buffer);
        ++notifications;
    });
    ASSERT_TRUE(observer.IsOk()) << observer.GetError().Message();
    backend::DeviceTestAccess::LoseTracking(BackendDevice());
    backend::DeviceTestAccess::LoseTracking(BackendDevice());
    EXPECT_TRUE(device_->IsDeviceLost());
    EXPECT_EQ(notifications, 1U);
    // Logical destruction may enqueue native retirement. Service it through the existing
    // idle path before taking a leak snapshot; the controlled failure leaves the GPU healthy.
    device_->WaitIdle();
    EXPECT_FALSE(device_->CaptureResourceLeakReport().HasLeaks());
    auto rejected = device_->CreateBuffer({.size = 64, .usage = rhi::BufferUsage::Vertex});
    ASSERT_TRUE(rejected.IsErr());
    EXPECT_EQ(rejected.GetError().Code(), ErrorCode::DeviceLost);
    device_->UnregisterDeviceLostObserver(observer.Unwrap());
    device_.reset();
    const auto report = diagnostics_->CaptureReport();
    EXPECT_TRUE(report.finalized);
    EXPECT_TRUE(report.IsClean()) << tests::rendering::FormatValidationDiagnosticsReport(report);
}

TEST_F(RhiDeviceLoss, GraphicsPipelineReportsDeviceLossBeforeInvalidDescription) {
    backend::DeviceTestAccess::LoseTracking(BackendDevice());
    ASSERT_TRUE(device_->IsDeviceLost());

    auto rejected = device_->CreateGraphicsPipeline(rhi::GraphicsPipelineDesc{});
    ASSERT_TRUE(rejected.IsErr());
    EXPECT_EQ(rejected.GetError().Code(), ErrorCode::DeviceLost);
}

TEST_F(RhiDeviceLoss, CreateEntriesReportDeviceLossBeforeInvalidDescription) {
    backend::DeviceTestAccess::LoseTracking(BackendDevice());
    ASSERT_TRUE(device_->IsDeviceLost());

    auto rejectedCompute = device_->CreateComputePipeline(rhi::ComputePipelineDesc{});
    ASSERT_TRUE(rejectedCompute.IsErr());
    EXPECT_EQ(rejectedCompute.GetError().Code(), ErrorCode::DeviceLost);

    rhi::SamplerDesc invalidSampler;
    invalidSampler.minFilter = static_cast<rhi::FilterMode>(255);
    auto rejectedSampler = device_->CreateSampler(invalidSampler);
    ASSERT_TRUE(rejectedSampler.IsErr());
    EXPECT_EQ(rejectedSampler.GetError().Code(), ErrorCode::DeviceLost);

    auto rejectedLayout = device_->CreateBindGroupLayout(rhi::BindGroupLayoutDesc{});
    ASSERT_TRUE(rejectedLayout.IsErr());
    EXPECT_EQ(rejectedLayout.GetError().Code(), ErrorCode::DeviceLost);
}

#if defined(DUCT_RESOURCE_TEST_D3D12)
TEST_F(RhiDeviceLoss, NativeRemovalIsObservedThroughTheProductionWaitPath) {
    std::uint32_t notifications = 0;
    auto observer = device_->RegisterDeviceLostObserver([&](const rhi::DeviceLostInfo& info) {
        EXPECT_EQ(info.error, ErrorCode::DeviceLost);
        EXPECT_NE(info.message.find("GetDeviceRemovedReason"), std::string::npos);
        ++notifications;
    });
    ASSERT_TRUE(observer.IsOk()) << observer.GetError().Message();
    // Actual runtime removal, not a fabricated HRESULT passed to the tracker.
    EXPECT_EQ(backend::DeviceTestAccess::RemoveNativeDevice(BackendDevice()),
              DXGI_ERROR_DEVICE_REMOVED);
    device_->WaitIdle();
    EXPECT_TRUE(device_->IsDeviceLost());
    EXPECT_EQ(notifications, 1U);
    device_->WaitIdle();
    EXPECT_EQ(notifications, 1U);
    device_->UnregisterDeviceLostObserver(observer.Unwrap());
    // Removal diagnostics are expected; this case does not claim a clean validation workload.
    device_.reset();
    const auto report = diagnostics_->CaptureReport();
    EXPECT_TRUE(report.finalized);
    EXPECT_FALSE(report.overflowed);
}
#endif
} // namespace
