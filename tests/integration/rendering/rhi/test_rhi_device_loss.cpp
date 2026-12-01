#include "engine/core/error/result_macros.h"
#include "engine/platform/platform.h"
#include "engine/platform/window.h"
#include "engine/rendering/rhi/rhi_device.h"
#include "tests/shared/rendering/presentation_clear_frame.h"
#include "tests/shared/rendering/required_validation_diagnostics_guard.h"

#if defined(DUCT_RESOURCE_TEST_D3D12)
#include "tests/shared/rendering/d3d12_device_test_access.h"
#ifdef CreateWindow
#undef CreateWindow
#endif
#else
#include "engine/rendering/vulkan/vk_device_internal.h"
#endif

#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <cstddef>
#include <functional>
#include <thread>
#include <vector>

// The seam reaches the existing backend failure boundary without adding a product fault API.
#if !defined(DUCT_RESOURCE_TEST_D3D12)
namespace duct::rhi::vulkan {
struct DeviceTestAccess {
    static auto WorkQueue(Device& device, GpuQueueClass channel) noexcept -> VkQueue {
        VkQueue queue = VK_NULL_HANDLE;
        vkGetDeviceQueue(device.GetVkDevice(), device.WorkQueueFamily(channel), 0, &queue);
        return queue;
    }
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

// Use a native wait-only gate to control completion order without GPU load or sleep assumptions.
struct NativeQueueGate {
    std::function<void()> release;
    ~NativeQueueGate() { Open(); }
    void Open() {
        if (release)
            std::exchange(release, {})();
    }
};

class RhiQueueRetirement : public RhiDeviceLoss {
  protected:
    void Block(rhi::GpuQueueClass channel, NativeQueueGate& gate) {
        auto& device = BackendDevice();
#if defined(DUCT_RESOURCE_TEST_D3D12)
        Microsoft::WRL::ComPtr<ID3D12Fence> fence;
        ASSERT_TRUE(SUCCEEDED(backend::DeviceTestAccess::NativeDevice(device).CreateFence(
            0, D3D12_FENCE_FLAG_NONE, IID_PPV_ARGS(fence.GetAddressOf()))));
        ASSERT_TRUE(
            SUCCEEDED(backend::DeviceTestAccess::WorkQueue(device, channel).Wait(fence.Get(), 1)));
        gate.release = [this, fence = std::move(fence)] {
            EXPECT_TRUE(SUCCEEDED(fence->Signal(1)));
            device_->WaitIdle();
        };
#else
        const auto native = device.GetVkDevice();
        const VkSemaphoreTypeCreateInfo timeline{.sType =
                                                     VK_STRUCTURE_TYPE_SEMAPHORE_TYPE_CREATE_INFO,
                                                 .semaphoreType = VK_SEMAPHORE_TYPE_TIMELINE};
        const VkSemaphoreCreateInfo desc{.sType = VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO,
                                         .pNext = &timeline};
        VkSemaphore semaphore = VK_NULL_HANDLE;
        ASSERT_EQ(vkCreateSemaphore(native, &desc, nullptr, &semaphore), VK_SUCCESS);
        gate.release = [this, native, semaphore] {
            const VkSemaphoreSignalInfo signal{.sType = VK_STRUCTURE_TYPE_SEMAPHORE_SIGNAL_INFO,
                                               .semaphore = semaphore,
                                               .value = 1};
            EXPECT_EQ(vkSignalSemaphore(native, &signal), VK_SUCCESS);
            device_->WaitIdle();
            vkDestroySemaphore(native, semaphore, nullptr);
        };
        const VkSemaphoreSubmitInfo wait{.sType = VK_STRUCTURE_TYPE_SEMAPHORE_SUBMIT_INFO,
                                         .semaphore = semaphore,
                                         .value = 1,
                                         .stageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT};
        const VkSubmitInfo2 submit{.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO_2,
                                   .waitSemaphoreInfoCount = 1,
                                   .pWaitSemaphoreInfos = &wait};
        ASSERT_EQ(vkQueueSubmit2(backend::DeviceTestAccess::WorkQueue(device, channel), 1, &submit,
                                 VK_NULL_HANDLE),
                  VK_SUCCESS);
#endif
    }

    auto SubmitCopy(rhi::GpuQueueClass channel, rhi::BufferHandle staging, std::uint32_t rowPitch,
                    rhi::TextureHandle texture) -> Result<rhi::QueuePoint> {
        using namespace rhi;
        DUCT_TRY_ASSIGN(auto* list, device_->AcquireQueueCommandList(channel));
        auto result = [&]() -> Result<rhi::SubmitQueueBatchOutcome> {
            DUCT_TRY(list->Begin());
            const bool vulkan = device_->GetBackend() == Backend::Vulkan;
            const bool common = !vulkan && channel == GpuQueueClass::Copy;
            if (!common) {
                const ResourceBarrierDesc barrier{
                    .texture = {.kind = RenderingAttachmentTargetKind::Texture, .texture = texture},
                    .before = vulkan ? ResourceState::Undefined : ResourceState::Common,
                    .after = ResourceState::CopyDst};
                DUCT_TRY(list->TransitionResources(std::span{&barrier, 1}));
            }
            DUCT_TRY(list->CopyBufferToTexture(staging, 0, rowPitch, texture,
                                               {.width = 16, .height = 16}));
            DUCT_TRY(list->End());
            return device_->SubmitQueueBatch(channel, std::span{&list, 1}, {});
        }();
        if (result.IsErr()) {
            (void)device_->DiscardQueueCommandList(*list);
            return Result<rhi::QueuePoint>::Err(std::move(result).TakeError());
        }
        auto outcome = std::move(result).Unwrap();
        if (auto* terminal = std::get_if<UntrackableSubmission>(&outcome))
            return Result<rhi::QueuePoint>::Err(std::move(*terminal).TakeError());
        return Result<rhi::QueuePoint>::Ok(std::get<QueuePoint>(outcome));
    }
};

TEST_F(RhiQueueRetirement, IndependentQueueCompletionDoesNotReleaseAnInFlightTexture) {
    using namespace rhi;
    const auto topology = device_->GetQueueTopology();
    if (topology.Resolve(GpuQueueClass::Copy) == GpuQueueClass::Graphics) {
        EXPECT_FALSE(device_->GetFeatureProfile().supportsDedicatedCopyQueue);
        return; // Folded queues have no independent completion order.
    }
    const auto pitch = static_cast<std::uint32_t>(std::max<std::uint64_t>(
        64, device_->GetFeatureProfile().limits.textureUploadRowPitchAlignment));
    const auto staging = device_->CreateBuffer({.size = pitch * 16,
                                                .usage = BufferUsage::TransferSrc,
                                                .memoryUsage = MemoryUsage::CpuToGpu,
                                                .persistentHostWrite = true});
    ASSERT_TRUE(staging.IsOk()) << FormatError(staging.GetError());
    ASSERT_TRUE(
        device_
            ->WriteBuffer(staging.Unwrap(), 0, std::vector<std::byte>(pitch * 16, std::byte{0x34}))
            .IsOk());
    for (const auto blocked : {GpuQueueClass::Copy, GpuQueueClass::Graphics}) {
        SCOPED_TRACE(QueueIndex(blocked));
        const auto free =
            blocked == GpuQueueClass::Copy ? GpuQueueClass::Graphics : GpuQueueClass::Copy;
        const TextureDesc desc{.width = 16,
                               .height = 16,
                               .format = Format::R8G8B8A8_UNorm,
                               .usage = TextureUsage::TransferDst | TextureUsage::Sampled};
        const auto heldImage = device_->CreateTexture(desc);
        const auto freeImage = device_->CreateTexture(desc);
        ASSERT_TRUE(heldImage.IsOk()) << FormatError(heldImage.GetError());
        ASSERT_TRUE(freeImage.IsOk()) << FormatError(freeImage.GetError());
        NativeQueueGate gate;
        ASSERT_NO_FATAL_FAILURE(Block(blocked, gate));
        const auto held = SubmitCopy(blocked, staging.Unwrap(), pitch, heldImage.Unwrap());
        ASSERT_TRUE(held.IsOk()) << FormatError(held.GetError());
        const auto other = SubmitCopy(free, staging.Unwrap(), pitch, freeImage.Unwrap());
        ASSERT_TRUE(other.IsOk()) << FormatError(other.GetError());
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(10);
        bool otherRetired = false;
        do {
            const auto done = device_->PollCompletedFrontier();
            ASSERT_TRUE(done.IsOk()) << FormatError(done.GetError());
            ASSERT_FALSE(Completed(done.Unwrap(), FrontierAt(held.Unwrap())));
            otherRetired = Completed(done.Unwrap(), FrontierAt(other.Unwrap()));
            if (!otherRetired)
                std::this_thread::yield();
        } while (!otherRetired && std::chrono::steady_clock::now() < deadline);
        ASSERT_TRUE(otherRetired);
        device_->DestroyTexture(heldImage.Unwrap());
        EXPECT_FALSE(device_->IsTextureReleased(heldImage.Unwrap()));
        gate.Open();
        EXPECT_TRUE(device_->IsTextureReleased(heldImage.Unwrap()));
        device_->DestroyTexture(freeImage.Unwrap());
    }
    device_->DestroyBuffer(staging.Unwrap());
    device_->WaitIdle();
    EXPECT_FALSE(device_->CaptureResourceLeakReport().HasLeaks());
    device_.reset();
    const auto report = diagnostics_->CaptureReport();
    EXPECT_TRUE(report.IsClean()) << tests::rendering::FormatValidationDiagnosticsReport(report);
}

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
TEST_F(RhiDeviceLoss, NativeFenceRemovalSentinelDoesNotRetireQueueWork) {
    using namespace rhi;
    const auto channel = device_->GetQueueTopology().Resolve(GpuQueueClass::Copy);
    const auto acquired = device_->AcquireQueueCommandList(channel);
    ASSERT_TRUE(acquired.IsOk()) << FormatError(acquired.GetError());
    auto* list = acquired.Unwrap();
    ASSERT_TRUE(list->Begin().IsOk());
    ASSERT_TRUE(list->End().IsOk());
    const auto submitted = device_->SubmitQueueBatch(channel, std::span{&list, 1}, {});
    ASSERT_TRUE(submitted.IsOk()) << FormatError(submitted.GetError());
    const auto* point = std::get_if<QueuePoint>(&submitted.Unwrap());
    ASSERT_NE(point, nullptr);
    ASSERT_EQ(backend::DeviceTestAccess::RemoveNativeDevice(BackendDevice()),
              DXGI_ERROR_DEVICE_REMOVED);
    const auto polled = device_->PollCompletedFrontier();
    ASSERT_TRUE(polled.IsErr());
    EXPECT_EQ(polled.GetError().Code(), ErrorCode::DeviceLost);
    EXPECT_FALSE(device_->IsFrontierRetired(FrontierAt(*point)));
    EXPECT_TRUE(device_->IsDeviceLost());
}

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
