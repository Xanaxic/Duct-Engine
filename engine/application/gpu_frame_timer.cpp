#include "engine/application/gpu_frame_timer.h"

#include "engine/core/error/assert.h"
#include "engine/core/error/result_macros.h"
#include "engine/core/log/log.h"
#include "engine/core/profiler/profiler.h"

#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <iomanip>

#ifdef DUCT_ENABLE_PROFILING
#include <client/TracyProfiler.hpp>
#include <tracy/TracyC.h>
#endif

namespace duct::app {

namespace {
auto OpenTimingCapture() -> Result<std::ofstream> {
    std::filesystem::path path;
#if defined(_MSC_VER) && defined(_WIN32)
    wchar_t* value = nullptr;
    std::size_t size = 0;
    if (_wdupenv_s(&value, &size, L"DUCT_GPU_TIMING_CSV") == 0 && value)
        path = value;
    std::free(value);
#else
    if (const auto* value = std::getenv("DUCT_GPU_TIMING_CSV"))
        path = value;
#endif
    if (path.empty())
        return Result<std::ofstream>::Ok(std::ofstream{});
    std::ofstream output(path, std::ios::app);
    if (!output) {
        return Result<std::ofstream>::Err(ErrorCode::PlatformFailure,
                                          "Cannot open requested GPU timing CSV",
                                          ErrorSubsystem::Application);
    }
    if (output.tellp() == 0) {
        output << "observed_cpu_ns,frame_serial,frame_gpu_ns,unattributed_gpu_ns,truncated,pass,"
                  "pass_gpu_ns\n";
    }
    output << std::setprecision(17);
    return Result<std::ofstream>::Ok(std::move(output));
}
} // namespace

auto GpuFrameTimer::Create(rhi::Device& device, std::uint32_t framesInFlight)
    -> Result<std::unique_ptr<GpuFrameTimer>> {
    if (!device.GetFeatureProfile().limits.timestampQueries) {
        DUCT_LOG_INFO(log::Category{"GpuTiming"}, "GPU timestamp timing is unavailable");
        return Result<std::unique_ptr<GpuFrameTimer>>::Ok(nullptr);
    }
    DUCT_ASSERT(framesInFlight > 0, "GPU timer requires the device frame ring");
    DUCT_TRY_ASSIGN(auto pool,
                    device.CreateTimestampQueryPool(
                        {.count = framesInFlight * rhi::TimestampSegmentLength(kPassCapacity),
                         .debugName = "Product frame timestamps"}));
    auto timer = std::unique_ptr<GpuFrameTimer>(new GpuFrameTimer(device, pool, framesInFlight));
    DUCT_TRY_ASSIGN(timer->capture_, OpenTimingCapture());
#ifdef DUCT_ENABLE_PROFILING
    DUCT_TRY(timer->InitializeTracy());
#endif
    return Result<std::unique_ptr<GpuFrameTimer>>::Ok(std::move(timer));
}

GpuFrameTimer::GpuFrameTimer(rhi::Device& device, rhi::TimestampQueryPoolHandle pool,
                             std::uint32_t framesInFlight)
    : device_(device), pool_(pool), slots_(framesInFlight),
      ticks_(rhi::TimestampSegmentLength(kPassCapacity)) {
    latest_.status = GpuTimingStatus::Waiting;
}

GpuFrameTimer::~GpuFrameTimer() {
    device_.DestroyTimestampQueryPool(pool_);
}

void GpuFrameTimer::CaptureLatest() {
    if (!capture_.is_open())
        return;
    const auto observed = std::chrono::duration_cast<std::chrono::nanoseconds>(
                              std::chrono::system_clock::now().time_since_epoch())
                              .count();
    const auto row = [&](std::string_view name, double gpuNs) {
        capture_ << observed << ',' << latest_.frameSerial << ',' << latest_.frameGpuNs << ','
                 << latest_.unattributedGpuNs << ',' << latest_.truncated << ",\"";
        for (char c : name) {
            if (c == '"')
                capture_ << '"';
            capture_ << c;
        }
        capture_ << "\"," << gpuNs << '\n';
    };
    if (latest_.passes.empty())
        row({}, 0);
    for (const auto& pass : latest_.passes)
        row(pass.name, pass.gpuNs);
    if (!capture_) {
        DUCT_LOG_WARN(log::Category{"GpuTiming"}, "GPU timing CSV write failed; capture stopped");
        capture_.close();
    }
}

#ifdef DUCT_ENABLE_PROFILING
auto GpuFrameTimer::InitializeTracy() -> Result<void> {
    auto sample = device_.ReadTimestampClock();
    if (sample.IsErr()) {
        if (sample.GetError().Code() != ErrorCode::InvalidData) {
            return Result<void>::Err(std::move(sample).TakeError());
        }
        DUCT_LOG_INFO(log::Category{"GpuTiming"}, "Tracy GPU calibration unavailable: %s",
                      FormatError(sample.GetError()).c_str());
        return Result<void>::Ok();
    }
    const auto clock = sample.Unwrap();
    tracyContext_ = tracy::GetGpuCtxCounter().fetch_add(1);
    DUCT_ASSERT(tracyContext_ != 255, "Tracy GPU context ID capacity exhausted");
    DUCT_ASSERT(slots_.size() * rhi::TimestampSegmentLength(kPassCapacity) <= 65536,
                "Tracy query IDs must fit the existing timestamp pool");
    tracyInitialCpuNs_ = clock.cpuNs;
    ___tracy_emit_gpu_new_context_serial(
        {.gpuTime = static_cast<std::int64_t>(clock.gpuTicks),
         .period = static_cast<float>(device_.GetFeatureProfile().limits.timestampPeriodNs),
         .context = tracyContext_,
         .flags = 1,
         .type = static_cast<std::uint8_t>(device_.GetBackend() == rhi::Backend::Vulkan
                                               ? tracy::GpuContextType::Vulkan
                                               : tracy::GpuContextType::Direct3D12)});
    tracyEnabled_ = true;
    return Result<void>::Ok();
}
#endif

auto GpuFrameTimer::BeginFrame(rhi::FrameResourceContext frame, rhi::CommandList& commandList)
    -> Result<frame_graph::PassTimestamps> {
    DUCT_ASSERT(frame.frameSlot < slots_.size(), "GPU timer uses the device frame slot");
    auto& slot = slots_[frame.frameSlot];
    const auto first = rhi::TimestampSegmentFirst(frame.frameSlot, kPassCapacity);
    const auto passLimit = profiler::IsRecording() ? kPassCapacity : kDefaultPassLimit;
    const auto length = rhi::TimestampSegmentLength(passLimit);
    const auto& limits = device_.GetFeatureProfile().limits;
    // BeginPresentationBatch has already retired this slot through the backend's existing fence.
    if (slot.recorded) {
        const auto count = 2 + 2 * static_cast<std::uint32_t>(slot.passes.size());
        DUCT_TRY_ASSIGN(auto ready, device_.ReadTimestamps(pool_, first, count, ticks_));
        if (ready && slot.serial > latest_.frameSerial) {
#ifdef DUCT_ENABLE_PROFILING
            if (tracyEnabled_) {
                if (latest_.frameSerial == 0) {
                    DUCT_TRY_ASSIGN(auto calibration, device_.ReadTimestampClock());
                    ___tracy_emit_gpu_calibration_serial(
                        {.gpuTime = static_cast<std::int64_t>(calibration.gpuTicks),
                         .cpuDelta =
                             static_cast<std::int64_t>(calibration.cpuNs - tracyInitialCpuNs_),
                         .context = tracyContext_});
                }
                for (std::size_t index = 0; index < slot.passes.size(); ++index) {
                    const auto begin = 1 + 2 * index;
                    ___tracy_emit_gpu_time_serial(
                        {.gpuTime = static_cast<std::int64_t>(ticks_[begin]),
                         .queryId = static_cast<std::uint16_t>(first + begin),
                         .context = tracyContext_});
                    ___tracy_emit_gpu_time_serial(
                        {.gpuTime = static_cast<std::int64_t>(ticks_[begin + 1]),
                         .queryId = static_cast<std::uint16_t>(first + begin + 1),
                         .context = tracyContext_});
                }
            }
#endif
            GpuFrameTiming completed;
            completed.status = GpuTimingStatus::Ready;
            completed.frameSerial = slot.serial;
            completed.truncated = slot.truncated;
            completed.passLimit = slot.passLimit;
            const auto frameTicks =
                rhi::TimestampDeltaTicks(ticks_[0], ticks_[count - 1], limits.timestampValidBits);
            completed.frameGpuNs = static_cast<double>(frameTicks) * limits.timestampPeriodNs;
            auto unattributedTicks = frameTicks;
            for (std::size_t index = 0; index < slot.passes.size(); ++index) {
                const auto begin = 1 + 2 * index;
                const auto passTicks = rhi::TimestampDeltaTicks(ticks_[begin], ticks_[begin + 1],
                                                                limits.timestampValidBits);
                if (passTicks > unattributedTicks) {
                    return Result<frame_graph::PassTimestamps>::Err(
                        ErrorCode::BackendFailure, "GPU pass times exceed the measured frame range",
                        ErrorSubsystem::Rendering);
                }
                unattributedTicks -= passTicks;
                const auto passNs = static_cast<double>(passTicks) * limits.timestampPeriodNs;
                completed.passes.push_back({
                    .name = slot.passes[index].name,
                    .gpuNs = passNs,
                    .startNs =
                        rhi::TimestampDeltaNs(ticks_[0], ticks_[begin], limits.timestampValidBits,
                                              limits.timestampPeriodNs),
                    .owner = slot.passes[index].owner,
                    .displayName = slot.passes[index].displayName,
                });
            }
            completed.unattributedGpuNs =
                static_cast<double>(unattributedTicks) * limits.timestampPeriodNs;
            if (slot.clock) {
                completed.gpuStartCpuNs =
                    slot.clock->cpuNs + static_cast<std::uint64_t>(rhi::TimestampDeltaNs(
                                            slot.clock->gpuTicks, ticks_[0],
                                            limits.timestampValidBits, limits.timestampPeriodNs));
            }
            latest_ = std::move(completed);
            CaptureLatest();
        }
    }
    auto calibration = device_.ReadTimestampClock();
    if (calibration.IsErr() && calibration.GetError().Code() != ErrorCode::InvalidData) {
        return Result<frame_graph::PassTimestamps>::Err(std::move(calibration).TakeError());
    }
    slot.clock = calibration.IsOk() ? std::optional{calibration.Unwrap()} : std::nullopt;
    slot.serial = frame.frameSerial;
    slot.passLimit = passLimit;
    slot.passes.clear();
    slot.truncated = false;
    slot.recorded = false;
    DUCT_TRY(commandList.ResetTimestamps(pool_, first, length));
    DUCT_TRY(commandList.WriteTimestamp(pool_, first));
    return Result<frame_graph::PassTimestamps>::Ok({
        .pool = pool_,
        .first = first,
        .passLimit = passLimit,
        .passes = &slot.passes,
        .truncated = &slot.truncated,
    });
}

auto GpuFrameTimer::EndFrame(rhi::FrameResourceContext frame, rhi::CommandList& commandList)
    -> Result<void> {
    auto& slot = slots_[frame.frameSlot];
    const auto first = rhi::TimestampSegmentFirst(frame.frameSlot, kPassCapacity);
    const auto count = 2 + 2 * static_cast<std::uint32_t>(slot.passes.size());
#ifdef DUCT_ENABLE_PROFILING
    if (tracyEnabled_) {
        // Only timestamped passes enter slot.passes; publish their complete zones here.
        for (std::size_t index = 0; index < slot.passes.size(); ++index) {
            const auto& name = slot.passes[index].name;
            const auto query = first + 1 + 2 * static_cast<std::uint32_t>(index);
            const auto location =
                ___tracy_alloc_srcloc_name(__LINE__, __FILE__, sizeof(__FILE__) - 1, __func__,
                                           sizeof(__func__) - 1, name.data(), name.size(), 0);
            ___tracy_emit_gpu_zone_begin_alloc_serial({.srcloc = location,
                                                       .queryId = static_cast<std::uint16_t>(query),
                                                       .context = tracyContext_});
            ___tracy_emit_gpu_zone_end_serial(
                {.queryId = static_cast<std::uint16_t>(query + 1), .context = tracyContext_});
        }
    }
#endif
    DUCT_TRY(commandList.WriteTimestamp(pool_, first + count - 1));
    DUCT_TRY(commandList.ResolveTimestamps(pool_, first, count));
    slot.recorded = true;
    return Result<void>::Ok();
}

} // namespace duct::app
