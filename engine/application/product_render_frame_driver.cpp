#include "product_render_frame_driver.h"

#include "engine/application/internal/application_internal.h"
#include "engine/application/internal/render_frame_transaction.h"
#include "engine/application/memory_sampling.h"
#include "engine/application/product_render_frame_driver_detail.h"

#include "engine/core/error/error_code.h"
#include "engine/rendering/gpu_runtime/gpu_runtime.h"

#include <chrono>
#include <utility>

namespace duct::app::product_render_runtime {

namespace {

constexpr auto kGpuLedgerSampleInterval = std::chrono::seconds(1);

void FillGpuLedgerReadings(memory_sampling::Sample& sample,
                           const gpu_runtime::LedgerSnapshot& ledger,
                           const gpu_runtime::LocalVramBudget& local) {
    sample.gpu.allocationCount = ledger.runtimeAllocationCount;
    sample.gpu.allocationLive = ledger.runtimeAllocationLiveCount;
    sample.gpu.allocationRetiring = ledger.runtimeAllocationRetiringCount;
    sample.gpu.allocationLiveBytes = ledger.liveRuntimeAllocationBytes;
    sample.gpu.committedMirrorCount = ledger.committedRhiResourceMirrorCount;
    sample.gpu.committedMirrorBytes = ledger.committedRhiMirrorBytes;
    sample.gpu.descriptorLive = ledger.descriptorLiveCount;
    sample.gpu.descriptorRetired = ledger.descriptorRetiredCount;
    sample.gpu.bindlessLive = ledger.bindlessLiveCount;
    sample.gpu.bindlessRetired = ledger.bindlessRetiredCount;
    sample.gpu.uploadTicketCount = ledger.uploadTicketCount;
    sample.gpu.readbackTicketCount = ledger.readbackTicketCount;
    sample.gpu.stagingRecordCount = ledger.stagingRingRecordCount;
    sample.gpu.stagingRecordCapacity = ledger.stagingRingRecordCapacity;
    sample.gpu.stagingInFlightBytes = ledger.stagingRingInFlightBytes;
    sample.gpu.stagingRingCapacityBytes = ledger.stagingRingCapacityBytes;
    sample.gpu.readbackQueueInFlightBytes = ledger.readbackQueueInFlightBytes;
    sample.gpu.pressureLevel = local.pressure;
    sample.gpu.budgetRevision = local.revision;
    if (local.available) {
        sample.gpu.localBudgetBytes = local.budgetBytes;
        sample.gpu.localUsageBytes = local.usageBytes;
        sample.gpu.localHeadroomBytes = local.growthHeadroomBytes;
    }
}

// Captures the GPU ledger at most once per second on the owner thread. CaptureLedgerSnapshot takes
// the runtime mutex and walks the live records; the 1 Hz gate keeps that hold off the per-frame
// path. Sampling runs after the frame's CollectRetired safe point so retiring counts show what is
// still in flight instead of what the frame is about to collect. No try-lock fallback: a missing
// runtime is recorded as unavailable rather than silently skipped.
void SampleGpuLedgerIfDue(memory_sampling::Sampler& sampler, gpu_runtime::Runtime* gpuRuntime,
                          rhi::Device& device,
                          std::chrono::steady_clock::time_point& nextSampleTime) {
    if (!sampler.Enabled()) {
        return;
    }
    const auto now = std::chrono::steady_clock::now();
    if (now < nextSampleTime) {
        return;
    }
    nextSampleTime = now + kGpuLedgerSampleInterval;

    memory_sampling::Sample sample;
    sample.deviceLost = device.IsDeviceLost();
    if (gpuRuntime != nullptr) {
        FillGpuLedgerReadings(sample, gpuRuntime->CaptureLedgerSnapshot(),
                              gpuRuntime->GetLocalVramBudget());
    }
    sampler.Submit(sample);
}

} // namespace

auto detail::RunFrame(rhi::Device& device, RenderPathRuntimeContract& renderPathRuntime,
                      EngineContext& context, GpuFrameTimer* timer, FrameTiming* frameTiming)
    -> Result<FrameOutcome> {
    if (auto* gpu = context.gpuRuntime; gpu != nullptr) {
        gpu->RefreshMemoryBudgetIfDue(std::chrono::steady_clock::now());
        if (!device.IsDeviceLost())
            gpu->CollectRetired();
    }
    auto transaction =
        RenderFrameTransaction::Begin(device, renderPathRuntime, context, timer, frameTiming);
    if (transaction.IsErr()) {
        return Result<FrameOutcome>::Err(std::move(transaction).TakeError());
    }
    auto completion = std::move(transaction).Unwrap().Run();
    if (completion.IsErr()) {
        return completion;
    }

    if (auto* supplemental = renderPathRuntime.SupplementalPresentation();
        supplemental != nullptr) {
        auto retirement = supplemental->ServiceSupplementalRetirements(context);
        if (retirement.IsErr()) {
            return Result<FrameOutcome>::Err(
                std::move(retirement)
                    .TakeError()
                    .WithContext("Supplemental presentation runtime retirement safe point failed"));
        }
    }
    return completion;
}

auto RenderOneFrame(Application& app, float deltaSeconds) -> Result<FrameOutcome> {
    auto& impl = *app.impl_;
    if (!impl.rhiDevice_) {
        return Result<FrameOutcome>::Ok(FrameNoDevice{});
    }
    if (!impl.renderPathRuntime_) {
        return Result<FrameOutcome>::Err(ErrorCode::InvalidData,
                                         "Product render frame requires an explicit render path",
                                         ErrorSubsystem::Application);
    }
    auto context = impl.BuildEngineContext();
    context.renderDeltaSeconds = deltaSeconds;
    auto outcome = detail::RunFrame(
        *impl.rhiDevice_, *impl.renderPathRuntime_, context, impl.gpuFrameTimer_.get(),
        impl.currentFrameTiming_ ? &*impl.currentFrameTiming_ : nullptr);
    SampleGpuLedgerIfDue(impl.memorySampler_, impl.runtimeState_->gpuRuntime.get(),
                         *impl.rhiDevice_, impl.nextGpuMemorySampleTime_);
    return outcome;
}

} // namespace duct::app::product_render_runtime

namespace duct::app {
auto Application::GetFrameTiming() const noexcept -> std::optional<FrameTiming> {
    return impl_ ? impl_->latestFrameTiming_ : std::nullopt;
}

auto Application::Impl::GetFrameTiming() const noexcept -> std::optional<FrameTiming> {
    return latestFrameTiming_;
}

auto Application::GetCpuScopeTiming() const noexcept -> std::optional<CpuScopeFrameTiming> {
    return impl_ ? impl_->latestCpuScopeTiming_ : std::nullopt;
}
auto Application::Impl::GetCpuScopeTiming() const noexcept -> std::optional<CpuScopeFrameTiming> {
    return latestCpuScopeTiming_;
}
void Application::Impl::SetCpuScopeRecordingEnabled(bool enabled) noexcept {
    if (cpuScopeRecorder_)
        cpuScopeRecorder_->SetEnabled(enabled);
}
void Application::SetCpuScopeRecordingEnabled(bool enabled) noexcept {
    if (impl_)
        impl_->SetCpuScopeRecordingEnabled(enabled);
}

auto Application::Impl::GetGpuFrameTiming() const noexcept -> const GpuFrameTiming& {
    static const GpuFrameTiming kUnavailable;
    return gpuFrameTimer_ ? gpuFrameTimer_->Latest() : kUnavailable;
}

auto Application::GetGpuFrameTiming() const noexcept -> const GpuFrameTiming& {
    static const GpuFrameTiming kUnavailable;
    return impl_ && impl_->gpuFrameTimer_ ? impl_->gpuFrameTimer_->Latest() : kUnavailable;
}
} // namespace duct::app
