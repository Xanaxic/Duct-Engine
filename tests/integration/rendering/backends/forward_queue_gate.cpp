#include "forward_queue_gate.h"

#include "engine/core/error/result_macros.h"
#include "tests/shared/rendering/presentation_clear_frame.h"

#if defined(DUCT_FORWARD_PIPELINE_TEST_BACKEND_D3D12)
#include "tests/shared/rendering/d3d12_device_test_access.h"
#else
#include "engine/rendering/vulkan/vk_buffer.h"
#include "engine/rendering/vulkan/vk_command_list.h"
#include "engine/rendering/vulkan/vk_device.h"
#endif

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <mutex>
#include <thread>

namespace duct::tests::rendering {

// D3D12 has a host-signallable queue fence. On Vulkan, use bounded GPU work instead:
// host-signalling a VkEvent a pending command buffer waits on is not legal.
struct PendingForwardSubmission::Impl {
  public:
    explicit Impl(duct::rhi::Device& device) : device_(device) {}

    ~Impl() {
        Open();
        if (watchdog_.joinable())
            watchdog_.join();
#if !defined(DUCT_FORWARD_PIPELINE_TEST_BACKEND_D3D12)
        if (scratch_.IsValid()) {
            device_.WaitIdle();
            device_.DestroyBuffer(scratch_);
        }
#endif
    }

    auto Record(duct::rhi::CommandList& commands) -> duct::Result<void> {
        using namespace duct;
#if defined(DUCT_FORWARD_PIPELINE_TEST_BACKEND_D3D12)
        (void)commands;
        using rhi::d3d12::DeviceTestAccess;
        auto& backend = static_cast<rhi::d3d12::Device&>(device_);
        if (FAILED(DeviceTestAccess::NativeDevice(backend).CreateFence(0, D3D12_FENCE_FLAG_NONE,
                                                                       IID_PPV_ARGS(&gate_))) ||
            FAILED(DeviceTestAccess::GraphicsQueue(backend).Wait(gate_.Get(), 1))) {
            return Result<void>::Err(ErrorCode::BackendFailure, "D3D12 pressure fence gate failed",
                                     ErrorSubsystem::Rendering);
        }
        watchdog_ = std::jthread([this] {
            std::unique_lock lock(mutex_);
            if (!notified_.wait_for(lock, std::chrono::milliseconds(750),
                                    [&] { return opened_; })) {
                expired_ = true;
                Signal();
            }
        });
#else
        auto& backend = static_cast<rhi::vulkan::Device&>(device_);
        DUCT_TRY_ASSIGN(auto buffer, backend.GetBuffer(scratch_));
        const auto command = static_cast<rhi::vulkan::CommandList&>(commands).GetVkCommandBuffer();
        const VkMemoryBarrier order{.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER,
                                    .srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT,
                                    .dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT};
        // Bound the allocation to 32 MiB. Repeated writes keep a Graphics frontier pending
        // without relying on an unsupported timeline semaphore or consuming desktop VRAM.
        for (std::uint32_t pass = 0; pass < 256; ++pass) {
            if (pass)
                vkCmdPipelineBarrier(command, VK_PIPELINE_STAGE_TRANSFER_BIT,
                                     VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 1, &order, 0, nullptr, 0,
                                     nullptr);
            vkCmdFillBuffer(command, buffer.get().GetVkBuffer(), 0, VK_WHOLE_SIZE, pass);
        }
#endif
        return Result<void>::Ok();
    }

    auto Submit(rhi::PresentationTargetHandle target) -> Result<void> {
#if !defined(DUCT_FORWARD_PIPELINE_TEST_BACKEND_D3D12)
        DUCT_TRY_ASSIGN(scratch_, device_.CreateBuffer({.size = 32U * 1024U * 1024U,
                                                        .usage = rhi::BufferUsage::TransferDst,
                                                        .memoryUsage = rhi::MemoryUsage::GpuOnly,
                                                        .debugName = "pressure frontier fixture"}));
#endif
        DUCT_TRY_ASSIGN(auto active, BeginPresentationFrame(device_, target));
        rhi::CommandList* commands = nullptr;
        const auto record = [&]() -> Result<void> {
            DUCT_TRY_ASSIGN(commands, device_.BeginCommandList());
            DUCT_TRY(commands->Begin());
            DUCT_TRY(Record(*commands));
            const auto& acquired = active.acquired.front();
            rhi::RenderingInfo render;
            render.colorAttachment.target.kind =
                rhi::RenderingAttachmentTargetKind::PresentationTarget;
            render.colorAttachment.target.presentationTarget = target;
            render.colorAttachment.format = acquired.info.colorFormat;
            render.colorAttachment.loadOp = rhi::LoadOp::Clear;
            render.colorAttachment.storeOp = rhi::StoreOp::Store;
            render.colorAttachment.finalState = rhi::ResourceState::Present;
            render.renderWidth = acquired.info.width;
            render.renderHeight = acquired.info.height;
            DUCT_TRY(commands->BeginRendering(render));
            DUCT_TRY(commands->EndRendering());
            return commands->End();
        };
        auto recorded = record();
        if (recorded.IsErr()) {
            Open();
            auto error = std::move(recorded).TakeError();
            auto aborted = device_.AbortPresentationBatch(std::move(active.batch));
            if (aborted.IsErr())
                error = std::move(error).WithRelated(std::move(aborted).TakeError());
            return Result<void>::Err(std::move(error));
        }
        return ConsumeSubmitAndPresentOutcome(
            device_.SubmitAndPresent(std::move(active.batch), *commands));
    }

    void Open() {
        {
            std::lock_guard lock(mutex_);
            Signal();
        }
        notified_.notify_one();
    }

    [[nodiscard]] auto Expired() const -> bool { return expired_.load(); }
    [[nodiscard]] auto SignalSucceeded() const -> bool { return signalSucceeded_.load(); }

  private:
    void Signal() {
#if defined(DUCT_FORWARD_PIPELINE_TEST_BACKEND_D3D12)
        if (!gate_ || opened_)
            return;
        signalSucceeded_ = SUCCEEDED(gate_->Signal(1));
#else
        signalSucceeded_ = scratch_.IsValid();
#endif
        opened_ = true;
    }

    duct::rhi::Device& device_;
#if defined(DUCT_FORWARD_PIPELINE_TEST_BACKEND_D3D12)
    Microsoft::WRL::ComPtr<ID3D12Fence> gate_;
#else
    rhi::BufferHandle scratch_;
#endif
    std::mutex mutex_;
    std::condition_variable notified_;
    bool opened_ = false;
    std::atomic_bool expired_ = false;
    std::atomic_bool signalSucceeded_ = false;
    std::jthread watchdog_;
};

PendingForwardSubmission::PendingForwardSubmission(rhi::Device& device)
    : impl_(std::make_unique<Impl>(device)) {}
PendingForwardSubmission::~PendingForwardSubmission() = default;

auto PendingForwardSubmission::Submit(rhi::PresentationTargetHandle target) -> Result<void> {
    return impl_->Submit(target);
}
void PendingForwardSubmission::Open() {
    impl_->Open();
}
auto PendingForwardSubmission::Expired() const -> bool {
    return impl_->Expired();
}
auto PendingForwardSubmission::SignalSucceeded() const -> bool {
    return impl_->SignalSucceeded();
}

} // namespace duct::tests::rendering
