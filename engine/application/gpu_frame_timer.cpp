#include "engine/application/gpu_frame_timer.h"

#include "engine/core/error/assert.h"
#include "engine/core/error/result_macros.h"
#include "engine/core/log/log.h"
#include "engine/core/profiler/profiler.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <filesystem>
#include <iomanip>
#include <utility>

#ifdef DUCT_ENABLE_PROFILING
#include <client/TracyProfiler.hpp>
#include <tracy/TracyC.h>
#endif

namespace duct::app {

namespace {
auto TimingCapturePath() -> std::filesystem::path {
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
    return path;
}

auto OpenTimingCapture(const std::filesystem::path& path) -> Result<std::ofstream> {
    if (path.empty())
        return Result<std::ofstream>::Ok(std::ofstream{});
    std::ofstream output(path, std::ios::app | std::ios::ate);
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
    const auto path = TimingCapturePath();
    DUCT_TRY_ASSIGN(timer->capture_, OpenTimingCapture(path));
    if (!path.empty()) {
        timer->queueCapturePath_ = path;
        timer->queueCapturePath_ += ".queues.csv";
    }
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
    for (const auto pool : batchPools_)
        if (pool.IsValid())
            device_.DestroyTimestampQueryPool(pool);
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
    if (latest_.queues[1].batchCount || latest_.queues[2].batchCount)
        CaptureQueues(observed);
    if (!capture_) {
        DUCT_LOG_WARN(log::Category{"GpuTiming"}, "GPU timing CSV write failed; capture stopped");
        capture_.close();
    }
}

void GpuFrameTimer::CaptureQueues(std::int64_t observed) {
    if (queueCapturePath_.empty())
        return;
    if (!queueCapture_.is_open()) {
        queueCapture_.open(queueCapturePath_, std::ios::app | std::ios::ate);
        if (queueCapture_.tellp() == 0)
            queueCapture_ << "observed_cpu_ns,frame_serial,queue,batches,passes,timeline_waits,"
                             "signals,timestamps,valid_bits,period_ns,deviation_ns,"
                             "measured_pass_ns,multi_queue_span_ns,overlap_ns,fallback\n";
        queueCapture_ << std::setprecision(17);
    }
    const auto field = [this](const auto& value) {
        if (value)
            queueCapture_ << *value;
        queueCapture_ << ',';
    };
    for (std::size_t lane = 0; lane < latest_.queues.size(); ++lane) {
        const auto& queue = latest_.queues[lane];
        if (!queue.batchCount)
            continue;
        queueCapture_ << observed << ',' << latest_.frameSerial << ','
                      << GpuTimingQueueName(static_cast<rhi::GpuQueueClass>(lane)) << ','
                      << queue.batchCount << ',' << queue.passCount << ','
                      << queue.timelineWaitCount << ',' << queue.signalCount << ','
                      << queue.timestamps.supported << ',' << queue.timestamps.validBits << ','
                      << queue.timestamps.periodNs << ',';
        field(queue.calibrationDeviationNs);
        field(queue.measuredPassNs);
        field(latest_.multiQueueSpanNs);
        field(latest_.overlapNs);
        queueCapture_ << queue.fallbackReason << '\n';
    }
    if (!queueCapture_) {
        DUCT_LOG_WARN(log::Category{"GpuTiming"},
                      "GPU queue timing CSV write failed; capture stopped");
        queueCapture_.close();
        queueCapturePath_.clear();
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

void GpuFrameTimer::InitializeBatchTrace(rhi::GpuQueueClass queue, const rhi::TimestampClock& clock,
                                         rhi::TimestampCapabilities caps) {
    auto& context = tracyQueues_[rhi::QueueIndex(queue)];
    if (context)
        return;
    const auto id = tracy::GetGpuCtxCounter().fetch_add(1);
    DUCT_ASSERT(id != 255, "Tracy GPU context ID capacity exhausted");
    DUCT_ASSERT(slots_.size() * kBatchQueryCapacity <= 65536,
                "Tracy query IDs must fit the auxiliary timestamp pool");
    context = TracyClock{.cpuNs = clock.cpuNs, .ticks = clock.gpuTicks, .context = id};
    ___tracy_emit_gpu_new_context_serial(
        {.gpuTime = 0,
         .period = static_cast<float>(caps.periodNs),
         .context = id,
         .flags = 1,
         .type = static_cast<std::uint8_t>(device_.GetBackend() == rhi::Backend::Vulkan
                                               ? tracy::GpuContextType::Vulkan
                                               : tracy::GpuContextType::Direct3D12)});
    const auto name = GpuTimingQueueName(queue);
    ___tracy_emit_gpu_context_name_serial(
        {.context = id, .name = name.data(), .len = static_cast<std::uint16_t>(name.size())});
}

void GpuFrameTimer::TraceBatch(const Batch& batch, std::span<const std::uint64_t> ticks,
                               rhi::TimestampCapabilities caps) {
    if (!batch.clock)
        return;
    auto& context = *tracyQueues_[rhi::QueueIndex(batch.queue)];
    const auto offset = [&](auto base, auto tick) {
        return static_cast<std::int64_t>(
            std::llround(rhi::TimestampOffsetNs(base, tick, caps) / caps.periodNs));
    };
    const auto anchor = context.unwrappedTicks + offset(context.ticks, batch.clock->gpuTicks);
    if (context.cpuNs != batch.clock->cpuNs) {
        ___tracy_emit_gpu_calibration_serial(
            {.gpuTime = anchor,
             .cpuDelta = static_cast<std::int64_t>(batch.clock->cpuNs) -
                         static_cast<std::int64_t>(context.cpuNs),
             .context = context.context});
    }
    context.cpuNs = batch.clock->cpuNs;
    context.ticks = batch.clock->gpuTicks;
    context.unwrappedTicks = anchor;
    for (std::size_t i = 0; i < batch.passes.size(); ++i) {
        const auto& name = batch.passes[i].name;
        const auto tick = 1 + 2 * i;
        const auto query = static_cast<std::uint16_t>(batch.first + tick);
        const auto location =
            ___tracy_alloc_srcloc_name(__LINE__, __FILE__, sizeof(__FILE__) - 1, __func__,
                                       sizeof(__func__) - 1, name.data(), name.size(), 0);
        ___tracy_emit_gpu_zone_begin_alloc_serial(
            {.srcloc = location, .queryId = query, .context = context.context});
        ___tracy_emit_gpu_zone_end_serial(
            {.queryId = static_cast<std::uint16_t>(query + 1), .context = context.context});
        for (std::uint16_t boundary = 0; boundary < 2; ++boundary)
            ___tracy_emit_gpu_time_serial(
                {.gpuTime = anchor + offset(context.ticks, ticks[tick + boundary]),
                 .queryId = static_cast<std::uint16_t>(query + boundary),
                 .context = context.context});
    }
}
#endif

auto GpuFrameTimer::PrepareFrame(rhi::FrameResourceContext frame) -> Result<void> {
    DUCT_ASSERT(frame.frameSlot < slots_.size(), "GPU timer uses the device frame slot");
    auto& slot = slots_[frame.frameSlot];
    const auto first = rhi::TimestampSegmentFirst(frame.frameSlot, kPassCapacity);
    const auto caps = device_.GetTimestampCapabilities(rhi::GpuQueueClass::Graphics);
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
                rhi::TimestampDeltaTicks(ticks_[0], ticks_[count - 1], caps.validBits);
            completed.frameGpuNs = static_cast<double>(frameTicks) * caps.periodNs;
            std::array<std::pair<std::uint64_t, std::uint64_t>, kPassCapacity> intervals;
            std::size_t intervalCount = 0;
            for (std::size_t index = 0; index < slot.passes.size(); ++index) {
                const auto begin = 1 + 2 * index;
                const auto start =
                    rhi::TimestampDeltaTicks(ticks_[0], ticks_[begin], caps.validBits);
                const auto end =
                    rhi::TimestampDeltaTicks(ticks_[0], ticks_[begin + 1], caps.validBits);
                if (start > frameTicks || end > frameTicks) {
                    return Result<void>::Err(ErrorCode::BackendFailure,
                                             "GPU pass times exceed the measured frame range",
                                             ErrorSubsystem::Rendering);
                }
                // Native Vulkan has returned inverted markers inside a valid frame.
                // Omit that sample; modulo subtraction would turn it into a counter wrap.
                if (end < start) {
                    completed.truncated = true;
                    continue;
                }
                intervals[intervalCount++] = {start, end};
                const auto passNs = static_cast<double>(end - start) * caps.periodNs;
                completed.passes.push_back({
                    .name = slot.passes[index].name,
                    .gpuNs = passNs,
                    .startNs = static_cast<double>(start) * caps.periodNs,
                    .owner = slot.passes[index].owner,
                    .displayName = slot.passes[index].displayName,
                });
            }
            // Marker intervals can overlap within a graphics frame. Attribute the union, not
            // the sum, while retaining each pass's measured duration in the capture.
            const auto measured = std::span(intervals).first(intervalCount);
            std::ranges::sort(measured);
            auto unattributedTicks = frameTicks;
            std::uint64_t lastEnd = 0;
            for (const auto& [start, end] : measured) {
                if (end > lastEnd) {
                    unattributedTicks -= end - std::max(start, lastEnd);
                    lastEnd = end;
                }
            }
            completed.unattributedGpuNs = static_cast<double>(unattributedTicks) * caps.periodNs;
            GpuBatchTiming main{.durationNs = completed.frameGpuNs};
            if (slot.clock) {
                main.startCpuNs = static_cast<double>(slot.clock->cpuNs) +
                                  rhi::TimestampOffsetNs(slot.clock->gpuTicks, ticks_[0], caps);
                main.deviationNs = slot.clock->deviationNs;
                completed.gpuStartCpuNs = static_cast<std::uint64_t>(*main.startCpuNs);
            }
            completed.queues = slot.queues;
            auto& graphics = completed.queues[rhi::QueueIndex(rhi::GpuQueueClass::Graphics)];
            if (!completed.passes.empty())
                graphics.measuredPassNs = completed.frameGpuNs - completed.unattributedGpuNs;
            if (slot.clock)
                graphics.calibrationDeviationNs = slot.clock->deviationNs;
            else
                graphics.fallbackReason = "calibration unavailable";
            if (!slot.batches.empty())
                DUCT_TRY(CollectBatches(slot, completed, std::move(main)));
            latest_ = std::move(completed);
            CaptureLatest();
        }
    }
    slot.serial = frame.frameSerial;
    slot.passes.clear();
    slot.batches.clear();
    slot.batchQueries = {};
    slot.queues = {};
    slot.queues[rhi::QueueIndex(rhi::GpuQueueClass::Graphics)].timestamps = caps;
    slot.truncated = false;
    slot.recorded = false;
    return Result<void>::Ok();
}

auto GpuFrameTimer::BeginFrame(rhi::FrameResourceContext frame, rhi::CommandList& commandList)
    -> Result<frame_graph::PassTimestamps> {
    auto& slot = slots_[frame.frameSlot];
    if (slot.serial != frame.frameSerial)
        DUCT_TRY(PrepareFrame(frame));
    const auto first = rhi::TimestampSegmentFirst(frame.frameSlot, kPassCapacity);
    const auto passLimit = profiler::IsRecording() ? kPassCapacity : kDefaultPassLimit;
    const auto length = rhi::TimestampSegmentLength(passLimit);
    auto calibration = device_.ReadTimestampClock();
    if (calibration.IsErr() && calibration.GetError().Code() != ErrorCode::InvalidData) {
        return Result<frame_graph::PassTimestamps>::Err(std::move(calibration).TakeError());
    }
    slot.clock = calibration.IsOk() ? std::optional{calibration.Unwrap()} : std::nullopt;
    slot.passLimit = passLimit;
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
    DUCT_TRY(commandList.WriteTimestamp(pool_, first + count - 1));
    DUCT_TRY(commandList.ResolveTimestamps(pool_, first, count));
    return Result<void>::Ok();
}

auto GpuFrameTimer::BeginBatch(rhi::FrameResourceContext frame,
                               const frame_graph::QueueBatch& entry, rhi::CommandList& commandList)
    -> Result<std::optional<frame_graph::PassTimestamps>> {
    using R = Result<std::optional<frame_graph::PassTimestamps>>;
    auto& slot = slots_[frame.frameSlot];
    DUCT_ASSERT(entry.batchId == slot.batches.size(), "Timestamp ranges follow native batch order");
    auto& batch = slot.batches.emplace_back();
    batch.queue = entry.queue;
    batch.passCount = static_cast<std::uint32_t>(entry.passes.size());
    const auto lane = rhi::QueueIndex(entry.queue);
    auto& summary = slot.queues[lane];
    summary.timestamps = device_.GetTimestampCapabilities(entry.queue);
    if (!summary.timestamps.supported) {
        summary.fallbackReason = "queue timestamp queries unavailable";
        return R::Ok(std::nullopt);
    }
    auto& used = slot.batchQueries[lane];
    if (kBatchQueryCapacity - used < 2) {
        summary.fallbackReason = "timestamp range capacity exhausted";
        return R::Ok(std::nullopt);
    }
    auto& pool = batchPools_[lane];
    if (!pool.IsValid()) {
        DUCT_TRY_ASSIGN(
            pool, device_.CreateTimestampQueryPool({
                      .count = static_cast<std::uint32_t>(slots_.size()) * kBatchQueryCapacity,
                      .debugName = "Product auxiliary batch timestamps",
                      .queue = entry.queue,
                  }));
    }
    if (summary.timestamps.calibrationAvailable) {
        auto calibration = device_.ReadTimestampClock(entry.queue);
        if (calibration.IsOk())
            batch.clock = calibration.Unwrap();
        else if (calibration.GetError().Code() != ErrorCode::InvalidData)
            return R::Err(std::move(calibration).TakeError());
    }
    if (!batch.clock)
        summary.fallbackReason = "calibration unavailable";
#ifdef DUCT_ENABLE_PROFILING
    if (batch.clock)
        InitializeBatchTrace(entry.queue, *batch.clock, summary.timestamps);
#endif
    batch.first = frame.frameSlot * kBatchQueryCapacity + used;
    batch.passLimit = (std::min)(batch.passCount, (kBatchQueryCapacity - used - 2) / 2);
    batch.truncated = batch.passLimit < batch.passCount;
    const auto length = rhi::TimestampSegmentLength(batch.passLimit);
    used += length;
    batch.sampled = true;
    DUCT_TRY(commandList.ResetTimestamps(pool, batch.first, length));
    DUCT_TRY(commandList.WriteTimestamp(pool, batch.first));
    return R::Ok(frame_graph::PassTimestamps{
        .pool = pool,
        .first = batch.first,
        .passLimit = batch.passLimit,
        .passes = &batch.passes,
        .truncated = &batch.truncated,
    });
}

auto GpuFrameTimer::EndBatch(rhi::FrameResourceContext frame, rhi::CommandList& commandList)
    -> Result<void> {
    const auto& batch = slots_[frame.frameSlot].batches.back();
    if (!batch.sampled)
        return Result<void>::Ok();
    const auto pool = batchPools_[rhi::QueueIndex(batch.queue)];
    const auto count = rhi::TimestampSegmentLength(static_cast<std::uint32_t>(batch.passes.size()));
    DUCT_TRY(commandList.WriteTimestamp(pool, batch.first + count - 1));
    return commandList.ResolveTimestamps(pool, batch.first, count);
}

void GpuFrameTimer::CommitBatch(rhi::FrameResourceContext frame, std::uint32_t id,
                                rhi::QueuePoint point, std::uint32_t timelineWaits) noexcept {
    auto& slot = slots_[frame.frameSlot];
    auto& batch = slot.batches[id];
    DUCT_ASSERT(batch.queue == point.queue,
                "Timestamp batch receipt must match its recording lane");
    batch.point = point;
    auto& summary = slot.queues[rhi::QueueIndex(point.queue)];
    ++summary.batchCount;
    summary.passCount += batch.passCount;
    summary.timelineWaitCount += timelineWaits;
    ++summary.signalCount;
}

void GpuFrameTimer::CommitFrame(rhi::FrameResourceContext frame, std::uint32_t passes,
                                std::uint32_t timelineWaits) noexcept {
    auto& slot = slots_[frame.frameSlot];
    auto& summary = slot.queues[rhi::QueueIndex(rhi::GpuQueueClass::Graphics)];
    ++summary.batchCount;
    summary.passCount += passes;
    summary.timelineWaitCount += timelineWaits;
    ++summary.signalCount;
#ifdef DUCT_ENABLE_PROFILING
    if (tracyEnabled_) {
        const auto first = rhi::TimestampSegmentFirst(frame.frameSlot, kPassCapacity);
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
    slot.recorded = true;
}

auto GpuFrameTimer::CollectBatches(Slot& slot, GpuFrameTiming& completed, GpuBatchTiming main)
    -> Result<void> {
    auto comparable = main.startCpuNs.has_value();
    bool multipleQueues = false;
    for (const auto& batch : slot.batches) {
        DUCT_ASSERT(batch.point.value != 0, "Presented frames settle the full batch prefix");
        const auto lane = rhi::QueueIndex(batch.queue);
        auto& summary = completed.queues[lane];
        multipleQueues |= batch.queue != rhi::GpuQueueClass::Graphics;
        if (!batch.sampled) {
            comparable = false;
            continue;
        }
        const auto count =
            rhi::TimestampSegmentLength(static_cast<std::uint32_t>(batch.passes.size()));
        ticks_.resize((std::max)(ticks_.size(), static_cast<std::size_t>(count)));
        DUCT_TRY_ASSIGN(const auto available,
                        device_.ReadTimestamps(batchPools_[lane], batch.first, count, ticks_));
        if (!available) {
            summary.fallbackReason = "submitted timestamps unavailable";
            comparable = false;
            continue;
        }
        const auto caps = summary.timestamps;
        const auto duration = [&](std::uint64_t first, std::uint64_t last) {
            return rhi::TimestampDeltaNs(first, last, caps.validBits, caps.periodNs);
        };
        GpuBatchTiming result{.queue = batch.queue,
                              .durationNs = duration(ticks_.front(), ticks_[count - 1])};
        comparable &= batch.clock.has_value();
        if (batch.clock) {
            result.startCpuNs = static_cast<double>(batch.clock->cpuNs) +
                                rhi::TimestampOffsetNs(batch.clock->gpuTicks, ticks_[0], caps);
            result.deviationNs = batch.clock->deviationNs;
            summary.calibrationDeviationNs =
                (std::max)(summary.calibrationDeviationNs.value_or(0), result.deviationNs);
        }
        double measured = 0.0;
        for (std::size_t i = 0; i < batch.passes.size(); ++i) {
            const auto& pass = batch.passes[i];
            const auto begin = 1 + 2 * i;
            const double nanoseconds = duration(ticks_[begin], ticks_[begin + 1]);
            measured += nanoseconds;
            result.passes.push_back({.name = pass.name,
                                     .gpuNs = nanoseconds,
                                     .startNs = duration(ticks_[0], ticks_[begin]),
                                     .owner = pass.owner,
                                     .displayName = pass.displayName});
        }
#ifdef DUCT_ENABLE_PROFILING
        TraceBatch(batch, ticks_, caps);
#endif
        if (!batch.passes.empty())
            summary.measuredPassNs = summary.measuredPassNs.value_or(0.0) + measured;
        if (batch.truncated)
            summary.fallbackReason = "pass timestamp range truncated";
        completed.auxiliaryBatches.push_back(std::move(result));
    }
    if (multipleQueues && comparable) {
        completed.auxiliaryBatches.push_back(std::move(main));
        const auto coverage = MeasureGpuQueueCoverage(completed.auxiliaryBatches);
        completed.multiQueueSpanNs = coverage->spanNs;
        completed.overlapNs = coverage->overlapNs;
        completed.auxiliaryBatches.pop_back();
    }
    return Result<void>::Ok();
}

} // namespace duct::app
