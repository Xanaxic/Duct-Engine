#include "editor_lighting_bake_trace.h"

#include "engine/core/log/log.h"

#include <algorithm>
#include <cstdlib>
#include <string>
#include <string_view>

namespace duct::editor {
namespace {
constexpr log::Category kCategory{"BakeProfile"};

auto PassGroup(std::string_view name) -> std::string {
    constexpr std::string_view probePrefix = "Probe bake/";
    if (name.starts_with(probePrefix)) {
        const auto suffix = name.substr(probePrefix.size());
        const auto op = suffix.substr(0, suffix.find('/'));
        if (op == "0" || op == "1" || op == "7")
            return "probe_placement";
        if (op == "2" || op == "3")
            return "probe_geometry";
        if (op == "4" || op == "5" || op == "8")
            return "probe_transport";
        return "probe_pack";
    }
    if (name == "Probe upload" || name == "Probe readback")
        return "probe_transfer";

    if (name.starts_with("lighting_bake_capture_face/"))
        return "capture_copy";
    if (name.starts_with("lighting_bake/")) {
        if (name.ends_with("/write_reflection"))
            return "reflection_output_copy";
        if (name.starts_with("lighting_bake/validation_readback/"))
            return "reflection_validation_copy";
        const auto operation = name.substr(name.find_last_of('/') + 1);
        if (operation == "validate")
            return "reflection_validate";
        if (operation == "filter")
            return "reflection_filter";
        if (operation == "pack")
            return "reflection_pack";
        return "bake_other";
    }
    const bool capture = name.find("/reflection_capture.") != std::string_view::npos;
    return std::string(capture ? "capture/" : "viewport/") +
           std::string(name.substr(0, name.find('/')));
}
} // namespace

auto LightingBakeTrace::FromEnvironment() -> Result<LightingBakeTrace> {
    bool enabled = false;
#if defined(_MSC_VER) && defined(_WIN32)
    char* value = nullptr;
    std::size_t length = 0;
    if (_dupenv_s(&value, &length, "DUCT_BAKE_PROFILE") != 0)
        return Result<LightingBakeTrace>::Err(ErrorCode::PlatformFailure,
                                              "Cannot read Bake profiling request",
                                              ErrorSubsystem::Editor);
    enabled = value && std::string_view(value) == "1";
    std::free(value);
#else
    if (const auto* value = std::getenv("DUCT_BAKE_PROFILE"))
        enabled = std::string_view(value) == "1";
#endif
    return Result<LightingBakeTrace>::Ok(LightingBakeTrace{enabled});
}

auto LightingBakeTrace::PrepareFrame(std::optional<std::uint64_t> bakeStartedNs,
                                     std::optional<LightingBakeTraceFrame> capture,
                                     std::uint64_t nowNs) -> bool {
    selected_.reset();
    if (!enabled_)
        return false;
    if (bakeStartedNs != activeBake_) {
        if (bakeStartedNs) {
            seen_.clear();
            finishedAtNs_.reset();
        } else {
            finishedAtNs_ = nowNs;
        }
        activeBake_ = bakeStartedNs;
    }
    if (!activeBake_ || !capture)
        return false;
    const auto& frame = *capture;
    const auto third =
        frame.totalProbes == 0 ? 0U : (std::min)(2U, frame.completedProbes * 3 / frame.totalProbes);
    auto& seen = seen_[{frame.stage, frame.size, third}];
    ++seen;
    // Arm the existing recorder one frame before eight selected frames in each progress third.
    if (seen > 4 && seen <= 12)
        selected_ = frame;
    return seen >= 4 && seen <= 12;
}

void LightingBakeTrace::SubmitFrame(std::uint64_t serial) {
    if (!selected_)
        return;
    if (samples_.size() == kFrameCapacity) {
        samples_.erase(samples_.begin());
        ++discardedFrames_;
    }
    samples_.try_emplace(serial, Sample{.capture = *selected_, .bakeStartedNs = *activeBake_});
    selected_.reset();
}

auto LightingBakeTrace::Observe(std::optional<app::FrameTiming> cpu, const app::GpuFrameTiming& gpu,
                                std::optional<app::CpuScopeFrameTiming> scopes) -> Result<void> {
    if (!enabled_ || samples_.empty())
        return Result<void>::Ok();
    if (cpu) {
        const auto found = samples_.find(cpu->frameSerial);
        if (found != samples_.end() && !found->second.cpu) {
            auto& sample = found->second;
            sample.cpu = cpu;
            sample.scopesAvailable = scopes && scopes->frameSerial == cpu->frameSerial;
            if (sample.scopesAvailable)
                for (const auto& thread : scopes->threads) {
                    sample.droppedScopes += thread.dropped;
                    for (const auto& scope : thread.scopes)
                        sample.scopes.push_back({thread.thread, scope});
                }
        }
    }
    if (gpu.status == app::GpuTimingStatus::Unavailable) {
        for (auto& [serial, sample] : samples_)
            if (!sample.gpu)
                sample.gpu = gpu;
    } else if (gpu.status == app::GpuTimingStatus::Ready) {
        const auto found = samples_.find(gpu.frameSerial);
        if (found != samples_.end() && !found->second.gpu)
            found->second.gpu = gpu;
    }
    // Never print detailed rows during Bake or in its last overlapping frame. The next normal
    // CPU boundary and the GPU's normal retirement watermark suffice; no waits or publication gate.
    const bool gpuReachedTail =
        gpu.status == app::GpuTimingStatus::Unavailable ||
        (gpu.status == app::GpuTimingStatus::Ready && gpu.frameSerial >= samples_.rbegin()->first);
    if (!activeBake_ && finishedAtNs_ && cpu && cpu->startNs + cpu->intervalNs >= *finishedAtNs_ &&
        gpuReachedTail)
        return WriteSamples();
    return Result<void>::Ok();
}

auto LightingBakeTrace::WriteSamples() -> Result<void> {
    for (const auto& [frameSerial, sample] : samples_) {
        const auto serial = static_cast<unsigned long long>(frameSerial);
        const auto& capture = sample.capture;
        DUCT_LOG_INFO(kCategory,
                      "submit frame=%llu bake_start_ns=%llu stage=%u size=%u faces=%u "
                      "probes=%u/%u batch_wait=%u",
                      serial, static_cast<unsigned long long>(sample.bakeStartedNs), capture.stage,
                      capture.size, capture.faces, capture.completedProbes, capture.totalProbes,
                      static_cast<unsigned>(capture.waitingForBatch));
        if (sample.cpu) {
            const auto& cpu = *sample.cpu;
            DUCT_LOG_INFO(kCategory,
                          "cpu frame=%llu start_ns=%llu interval_ns=%llu "
                          "wait_available=%u wait_ns=%llu",
                          serial, static_cast<unsigned long long>(cpu.startNs),
                          static_cast<unsigned long long>(cpu.intervalNs),
                          static_cast<unsigned>(cpu.WaitNs().has_value()),
                          static_cast<unsigned long long>(cpu.WaitNs().value_or(0)));
        } else {
            DUCT_LOG_INFO(kCategory, "cpu frame=%llu available=0", serial);
        }
        struct ScopeTotal {
            std::uint64_t duration = 0, self = 0;
            std::size_t count = 0;
        };
        std::map<std::tuple<std::uint32_t, std::uint32_t, std::string_view>, ScopeTotal> scopes;
        std::vector<std::uint64_t> passCpuNs;
        for (const auto& scope : sample.scopes) {
            const auto duration = scope.data.endNs - scope.data.beginNs;
            auto& total = scopes[{scope.thread, scope.data.depth, scope.data.name}];
            total.duration += duration;
            total.self += scope.data.SelfNs();
            ++total.count;
            // Graph::Execute completes these scopes in the same order as GPU pass metadata.
            if (scope.thread == 0 && std::string_view(scope.data.name) == "Record frame graph pass")
                passCpuNs.push_back(duration);
        }
        for (const auto& [key, total] : scopes)
            DUCT_LOG_INFO(kCategory,
                          "scope_summary frame=%llu thread=%u depth=%u count=%zu duration_ns=%llu "
                          "self_ns=%llu name=\"%s\"",
                          serial, std::get<0>(key), std::get<1>(key), total.count,
                          static_cast<unsigned long long>(total.duration),
                          static_cast<unsigned long long>(total.self), std::get<2>(key).data());
        DUCT_LOG_INFO(kCategory, "cpu_scopes frame=%llu available=%u dropped=%llu", serial,
                      static_cast<unsigned>(sample.scopesAvailable),
                      static_cast<unsigned long long>(sample.droppedScopes));
        if (sample.gpu && sample.gpu->status == app::GpuTimingStatus::Ready) {
            const auto& gpu = *sample.gpu;
            DUCT_LOG_INFO(kCategory,
                          "gpu frame=%llu available=1 calibrated=%u start_cpu_ns=%llu "
                          "duration_ns=%.3f unattributed_ns=%.3f truncated=%u passes=%zu",
                          serial, static_cast<unsigned>(gpu.gpuStartCpuNs.has_value()),
                          static_cast<unsigned long long>(gpu.gpuStartCpuNs.value_or(0)),
                          gpu.frameGpuNs, gpu.unattributedGpuNs,
                          static_cast<unsigned>(gpu.truncated), gpu.passes.size());
            struct PassTotal {
                double gpuNs = 0;
                std::uint64_t cpuNs = 0;
                std::size_t count = 0;
            };
            const bool multiQueue = gpu.queues[1].batchCount || gpu.queues[2].batchCount;
            if (multiQueue) {
                for (std::size_t lane = 0; lane < gpu.queues.size(); ++lane) {
                    const auto& queue = gpu.queues[lane];
                    if (!queue.batchCount)
                        continue;
                    const auto name =
                        app::GpuTimingQueueName(static_cast<rhi::GpuQueueClass>(lane));
                    const auto measured = queue.measuredPassNs
                                              ? std::to_string(*queue.measuredPassNs)
                                              : "unavailable";
                    const auto deviation = queue.calibrationDeviationNs
                                               ? std::to_string(*queue.calibrationDeviationNs)
                                               : "unavailable";
                    DUCT_LOG_INFO(
                        kCategory,
                        "gpu_queue frame=%llu queue=%s batches=%u passes=%u waits=%u "
                        "signals=%u measured_pass_ns=%s deviation_ns=%s fallback=\"%.*s\"",
                        serial, name.data(), queue.batchCount, queue.passCount,
                        queue.timelineWaitCount, queue.signalCount, measured.c_str(),
                        deviation.c_str(), static_cast<int>(queue.fallbackReason.size()),
                        queue.fallbackReason.empty() ? "" : queue.fallbackReason.data());
                }
                if (gpu.multiQueueSpanNs && gpu.overlapNs)
                    DUCT_LOG_INFO(kCategory, "gpu_coverage frame=%llu span_ns=%.3f overlap_ns=%.3f",
                                  serial, *gpu.multiQueueSpanNs, *gpu.overlapNs);
            }
            const bool cpuPassesAvailable = sample.scopesAvailable && sample.droppedScopes == 0 &&
                                            !multiQueue && !gpu.truncated &&
                                            passCpuNs.size() == gpu.passes.size();
            std::map<std::string, PassTotal> groups;
            for (std::size_t i = 0; i < gpu.passes.size(); ++i) {
                const auto& pass = gpu.passes[i];
                auto& total = groups[PassGroup(pass.name)];
                total.gpuNs += pass.gpuNs;
                if (cpuPassesAvailable)
                    total.cpuNs += passCpuNs[i];
                ++total.count;
            }
            for (const auto& [name, total] : groups)
                DUCT_LOG_INFO(kCategory,
                              "pass_group frame=%llu count=%zu gpu_ns=%.3f cpu_available=%u "
                              "cpu_ns=%llu name=\"%s\"",
                              serial, total.count, total.gpuNs,
                              static_cast<unsigned>(cpuPassesAvailable),
                              static_cast<unsigned long long>(total.cpuNs), name.c_str());
        } else {
            DUCT_LOG_INFO(kCategory, "gpu frame=%llu available=0", serial);
        }
    }
    DUCT_LOG_INFO(kCategory, "export frames=%zu discarded_frames=%llu after_bake=1",
                  samples_.size(), static_cast<unsigned long long>(discardedFrames_));
    samples_.clear();
    discardedFrames_ = 0;
    finishedAtNs_.reset();
    return log::Flush();
}

} // namespace duct::editor
