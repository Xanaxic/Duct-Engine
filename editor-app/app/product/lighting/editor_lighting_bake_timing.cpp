#include "editor-app/app/product/editor_lighting_bake_timing.h"

#include <algorithm>
#include <numeric>
#include <utility>

namespace duct::editor {

void LightingBakeTiming::Begin(std::uint64_t nowNs) {
    active_ = Run{{Period{.name = "Total", .startNs = nowNs}}, {}};
}

void LightingBakeTiming::Stage(std::string_view name, std::uint64_t nowNs) {
    if (!active_)
        return;
    auto& periods = active_->periods;
    if (periods.size() > 1) {
        if (periods.back().name == name)
            return;
        periods.back().endNs = nowNs;
    }
    periods.push_back({.name = std::string(name), .startNs = nowNs});
    CollectReports();
}

void LightingBakeTiming::Finish(std::uint64_t nowNs) {
    if (!active_)
        return;
    for (auto& period : active_->periods)
        if (!period.endNs)
            period.endNs = nowNs;
    finishing_.push_back(std::move(*active_));
    active_.reset();
    CollectReports();
}

void LightingBakeTiming::Cancel() noexcept {
    active_.reset();
}

auto LightingBakeTiming::Active() const noexcept -> bool {
    return active_.has_value();
}

auto LightingBakeTiming::StartedNs() const noexcept -> std::optional<std::uint64_t> {
    return active_ ? std::optional{active_->periods.front().startNs} : std::nullopt;
}

void LightingBakeTiming::RecordFrame(const std::optional<app::FrameTiming>& frame) {
    frameSourcePresent_ = frame.has_value();
    if (!frame) {
        CollectReports(true);
        return;
    }
    if (frame->frameSerial <= lastFrameSerial_)
        return;
    lastFrameSerial_ = frame->frameSerial;
    completedThroughNs_ = frame->startNs + frame->intervalNs;
    const auto append = [&](Run& run) {
        const auto& total = run.periods.front();
        if (completedThroughNs_ > total.startNs && (!total.endNs || frame->startNs < *total.endNs))
            run.frames.push_back(*frame);
    };
    if (active_)
        append(*active_);
    for (auto& run : finishing_)
        append(run);
    CollectReports();
}

void LightingBakeTiming::CollectReports(bool unavailable) {
    unavailable |= !frameSourcePresent_;
    const auto collect = [&](Run& run) {
        for (std::size_t i = 1; i <= run.periods.size(); ++i) {
            // Emit stages before Total when the publication frame completes them together.
            auto& period = run.periods[i % run.periods.size()];
            if (period.reported || !period.endNs ||
                (!unavailable && completedThroughNs_ < *period.endNs))
                continue;
            LightingBakeTimingReport report{
                .stage = period.name, .startNs = period.startNs, .endNs = *period.endNs};
            std::vector<double> samples;
            auto coveredThrough = period.startNs;
            bool covered = !unavailable;
            for (const auto& frame : run.frames) {
                const auto endNs = frame.startNs + frame.intervalNs;
                if (endNs <= period.startNs || frame.startNs >= *period.endNs)
                    continue;
                covered &= frame.startNs <= coveredThrough;
                coveredThrough = endNs;
                // Keep the entire interval, including portions outside the Bake/stage.
                samples.push_back(static_cast<double>(frame.intervalNs) / 1e6);
            }
            if (covered && coveredThrough >= *period.endNs && !samples.empty()) {
                const double mean =
                    std::accumulate(samples.begin(), samples.end(), 0.0) / samples.size();
                std::ranges::sort(samples);
                report.frames = LightingBakeFrameStatistics{
                    .count = samples.size(),
                    .meanMs = mean,
                    .p99Ms = samples[(samples.size() * 99 + 99) / 100 - 1],
                    .maxMs = samples.back()};
            }
            reports_.push_back(std::move(report));
            period.reported = true;
        }
    };
    if (active_)
        collect(*active_);
    for (auto& run : finishing_)
        collect(run);
    std::erase_if(finishing_, [](const auto& run) { return run.periods.front().reported; });
}

auto LightingBakeTiming::TakeReports() -> std::vector<LightingBakeTimingReport> {
    return std::exchange(reports_, {});
}

} // namespace duct::editor
