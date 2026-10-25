#include "editor_profiler_model.h"

#include <algorithm>
#include <cmath>
#include <map>
#include <numeric>
#include <tuple>

namespace duct::editor {
namespace {
constexpr double kNsPerMs = 1'000'000.0;

// Samples are sorted once by the projection that owns them.
auto Percentile(std::span<const double> values, double quantile) -> double {
    if (values.empty())
        return 0;
    const auto rank = static_cast<std::size_t>(std::ceil(values.size() * quantile));
    return values[std::max(std::size_t{1}, rank) - 1];
}
auto Average(const std::vector<double>& values) -> double {
    return values.empty() ? 0 : std::accumulate(values.begin(), values.end(), 0.0) / values.size();
}
auto Summarize(std::span<const profiler::Frame* const> frames,
               std::vector<profiler::Row>* rows = nullptr) -> profiler::Stats {
    profiler::Stats stats;
    std::vector<double> intervals, work, gpu, missing;
    std::map<std::string, profiler::Row> groups;
    std::map<std::string, std::vector<double>> durations;
    std::array<std::vector<double>, 2> ownerFrames;
    double gpuTotal = 0, ownerGpuTotal = 0;
    for (const auto* frame : frames) {
        intervals.push_back(frame->intervalMs);
        if (frame->workMs)
            work.push_back(*frame->workMs);
        if (!frame->gpu)
            continue;
        gpu.push_back(frame->gpu->durationMs);
        gpuTotal += frame->gpu->durationMs;
        missing.push_back(frame->gpu->unattributedMs);
        stats.truncated |= frame->gpu->truncated;
        if (frame->gpu->truncated && frame->gpu->passLimit) {
            const auto limit = frame->gpu->passLimit;
            stats.minPassLimit = stats.minPassLimit ? std::min(stats.minPassLimit, limit) : limit;
            stats.maxPassLimit = std::max(stats.maxPassLimit, limit);
        }
        std::array<double, 2> ownerTimes{};
        for (std::size_t index = 0; index < frame->gpu->passes.size(); ++index) {
            const auto& pass = frame->gpu->passes[index];
            auto& row = groups[pass.name];
            row.name = pass.name;
            row.owner = pass.owner;
            const profiler::EventId id{frame->serial, profiler::EventKind::Pass, index};
            if (row.instances.empty() || row.instances.back().serial != frame->serial)
                ++row.frameCount;
            if (row.instances.empty() || pass.durationMs > row.max) {
                row.max = pass.durationMs;
                row.maximum = id;
            }
            row.instances.push_back(id);
            durations[pass.name].push_back(pass.durationMs);
            row.share += pass.durationMs;
            ownerTimes[pass.owner == duct::profiler::Owner::Editor ? 1 : 0] += pass.durationMs;
        }
        if (!frame->gpu->truncated) {
            for (std::size_t i = 0; i < ownerTimes.size(); ++i)
                ownerFrames[i].push_back(ownerTimes[i]);
            ownerGpuTotal += frame->gpu->durationMs;
            ++stats.ownerFrameCount;
        }
    }
    stats.intervalMs = Average(intervals);
    if (!work.empty())
        stats.workMs = Average(work);
    if (!gpu.empty())
        stats.gpuMs = Average(gpu);
    std::ranges::sort(gpu);
    std::ranges::sort(missing);
    stats.gpuP99 = Percentile(gpu, .99);
    stats.unattributed.name = "Unattributed";
    stats.unattributed.avg = Average(missing);
    stats.unattributed.p99 = Percentile(missing, .99);
    stats.unattributed.max =
        missing.empty() ? 0 : *std::max_element(missing.begin(), missing.end());
    stats.unattributed.share =
        gpuTotal ? std::accumulate(missing.begin(), missing.end(), 0.0) / gpuTotal * 100 : 0;
    stats.owners[0].name = "Scene total";
    stats.owners[1].name = "Editor total";
    for (std::size_t i = 0; i < ownerFrames.size(); ++i) {
        auto& samples = ownerFrames[i];
        auto& total = stats.owners[i];
        std::ranges::sort(samples);
        total.avg = Average(samples);
        total.p99 = Percentile(samples, .99);
        total.max = samples.empty() ? 0 : samples.back();
        total.share = ownerGpuTotal ? std::accumulate(samples.begin(), samples.end(), 0.0) /
                                          ownerGpuTotal * 100
                                    : 0;
    }
    for (auto& [name, row] : groups) {
        auto& samples = durations.at(name);
        std::ranges::sort(samples);
        row.avg = Average(samples);
        row.p50 = Percentile(samples, .5);
        row.p99 = Percentile(samples, .99);
        row.share = gpuTotal ? row.share / gpuTotal * 100 : 0;
        if (rows)
            rows->push_back(std::move(row));
    }
    return stats;
}
} // namespace

void ProfilerModel::Observe(std::optional<app::FrameTiming> cpu, const app::GpuFrameTiming& gpu,
                            std::string_view mode, std::optional<app::CpuScopeFrameTiming> scopes) {
    if (mode_ != mode) {
        live_.clear();
        mode_ = mode;
        discardFirst_ = true;
        liveVersion_ = ++version_;
    }
    // CPU publication is one loop boundary behind the current editor mode. Do not relabel the
    // old mode's last frame, nor consume the first-new-record discard with that old record.
    if (cpu && cpu->frameSerial > lastCpuSerial_) {
        lastCpuSerial_ = cpu->frameSerial;
        if (previousMode_.empty() || previousMode_ == mode) {
            if (discardFirst_) {
                discardFirst_ = false;
            } else {
                profiler::Frame frame{.serial = cpu->frameSerial,
                                      .startMs = cpu->startNs / kNsPerMs,
                                      .intervalMs = cpu->intervalNs / kNsPerMs};
                if (const auto work = cpu->WorkNs())
                    frame.workMs = *work / kNsPerMs;
                if (cpu->waits) {
                    for (std::size_t i = 0; i < 2; ++i)
                        frame.waits[i] = {(*cpu->waits)[i].offsetNs / kNsPerMs,
                                          (*cpu->waits)[i].durationNs / kNsPerMs};
                }
                if (live_.size() == kCapacity)
                    live_.pop_front();
                live_.push_back(std::move(frame));
                liveVersion_ = ++version_;
            }
        }
    }
    previousMode_ = mode;
    if (scopes && scopes->frameSerial > lastScopeSerial_) {
        lastScopeSerial_ = scopes->frameSerial;
        const auto frame = std::ranges::find(live_, scopes->frameSerial, &profiler::Frame::serial);
        if (frame != live_.end()) {
            frame->cpuReady = true;
            frame->cpuScopeLimit = scopes->scopeLimit;
            liveVersion_ = ++version_;
            for (const auto& thread : scopes->threads) {
                frame->cpuTruncated |= thread.dropped != 0;
                for (const auto& scope : thread.scopes)
                    frame->scopes.push_back({scope.name, thread.thread, scope.depth,
                                             static_cast<double>(scope.beginNs) / kNsPerMs,
                                             (scope.endNs - scope.beginNs) / kNsPerMs,
                                             scope.SelfNs() / kNsPerMs, scope.owner});
            }
            if (!frame->scopes.empty()) {
                frame->scopeStartMs = frame->scopes.front().startMs;
                frame->scopeEndMs = frame->scopeStartMs;
                for (const auto& scope : frame->scopes) {
                    frame->scopeStartMs = std::min(frame->scopeStartMs, scope.startMs);
                    frame->scopeEndMs =
                        std::max(frame->scopeEndMs, scope.startMs + scope.durationMs);
                }
            }
        }
    }
    const auto gpuStatus =
        gpu.status == app::GpuTimingStatus::Unavailable ? profiler::GpuStatus::Unavailable
        : gpu.status == app::GpuTimingStatus::Waiting   ? profiler::GpuStatus::Waiting
                                                        : profiler::GpuStatus::Ready;
    if (gpuStatus_ != gpuStatus) {
        gpuStatus_ = gpuStatus;
        liveVersion_ = ++version_;
    }
    if (gpu.status != app::GpuTimingStatus::Ready || gpu.frameSerial <= lastGpuSerial_)
        return;
    lastGpuSerial_ = gpu.frameSerial;
    const auto found = std::ranges::find(live_, gpu.frameSerial, &profiler::Frame::serial);
    if (found == live_.end())
        return;
    profiler::GpuFrame resolved{
        .startMs = gpu.gpuStartCpuNs ? *gpu.gpuStartCpuNs / kNsPerMs - found->startMs : 0,
        .durationMs = gpu.frameGpuNs / kNsPerMs,
        .unattributedMs = gpu.unattributedGpuNs / kNsPerMs,
        .calibrated = gpu.gpuStartCpuNs.has_value(),
        .truncated = gpu.truncated,
        .passLimit = gpu.passLimit};
    for (const auto& pass : gpu.passes)
        resolved.passes.push_back({pass.name, pass.owner, pass.startNs / kNsPerMs,
                                   pass.gpuNs / kNsPerMs, pass.displayName});
    found->gpu = std::move(resolved);
    liveVersion_ = ++version_;
}

void ProfilerModel::TogglePause() {
    paused_ = !paused_;
    if (!paused_ && view_ && view_->mode != mode_) {
        axisCeilingMs_ = 16.67;
        lowerAxisSeconds_ = 0;
    }
    view_.emplace(Snapshot{live_, mode_, gpuStatus_, ++version_});
    refreshSeconds_ = 0;
}
void ProfilerModel::RefreshView(double deltaSeconds, const profiler::State& state) {
    if (paused_)
        return;
    const bool modeChanged = view_ && view_->mode != mode_;
    if (modeChanged) {
        axisCeilingMs_ = 16.67;
        lowerAxisSeconds_ = 0;
    }
    double maximum = 0;
    const double end = state.frameEnd ? state.frameEnd : live_.empty() ? 0 : live_.back().serial;
    for (const auto& frame : live_)
        if (frame.serial > end - state.visibleFrames && frame.serial <= end)
            maximum = std::max({maximum, frame.workMs.value_or(frame.intervalMs),
                                frame.gpu ? frame.gpu->durationMs : 0});
    double ceiling = 133.33;
    for (const auto level : {16.67, 33.33, 66.67, 133.33})
        if (maximum <= level) {
            ceiling = level;
            break;
        }
    if (ceiling > axisCeilingMs_) {
        axisCeilingMs_ = ceiling;
        lowerAxisSeconds_ = 0;
    } else if (ceiling < axisCeilingMs_) {
        lowerAxisSeconds_ += deltaSeconds;
        if (lowerAxisSeconds_ >= 2) {
            axisCeilingMs_ = ceiling;
            lowerAxisSeconds_ = 0;
        }
    } else
        lowerAxisSeconds_ = 0;
    refreshSeconds_ += deltaSeconds;
    const auto chosen =
        state.selection ? std::optional{state.selection->first} : state.timelineSerial;
    const bool choiceOutsideSnapshot =
        chosen && view_ &&
        (view_->frames.empty() || *chosen < view_->frames.front().serial ||
         *chosen > view_->frames.back().serial);
    const bool choiceEvicted =
        chosen &&
        (live_.empty() || *chosen < live_.front().serial || *chosen > live_.back().serial ||
         (state.selection && state.selection->last < live_.front().serial));
    if (!view_ || modeChanged || choiceOutsideSnapshot || choiceEvicted ||
        (!state.HasSelection() && refreshSeconds_ >= .25)) {
        view_.emplace(Snapshot{live_, mode_, gpuStatus_, ++version_});
        refreshSeconds_ = 0;
    }
}
auto ProfilerModel::Frames() const noexcept -> const std::deque<profiler::Frame>& {
    return paused_ ? view_->frames : live_;
}
auto ProfilerModel::Project(const profiler::State& state, std::string_view backend) const
    -> const profiler::Model& {
    auto& model = projection_;
    model.mode = view_ ? view_->mode : mode_;
    model.backend = backend;
    model.gpuStatus = view_ ? view_->gpuStatus : gpuStatus_;
    model.paused = Paused();
    model.axisCeilingMs = axisCeilingMs_;
    const auto& history = view_ ? view_->frames : live_;
    const auto end = state.frameEnd == 0 ? (history.empty() ? 0 : history.back().serial)
                                         : static_cast<std::uint64_t>(state.frameEnd);
    const auto visible = static_cast<std::uint64_t>(state.visibleFrames);
    const auto selected =
        state.selection.value_or(profiler::Range{end > visible ? end - visible + 1 : 0, end});
    const bool cpuStatistics = state.cpuTab || state.selectedScope ||
                               (state.event && state.event->kind == profiler::EventKind::Scope);
    const ProjectionKey key{view_ ? view_->version : liveVersion_, selected, cpuStatistics};
    if (!projectionKey_ || *projectionKey_ != key) {
        model.displayFrames.clear();
        model.rows.clear();
        model.cpuRows.clear();
        model.cpuTracks.clear();
        model.passRows.clear();
        model.passDisplayNames.clear();
        model.range = {};
        model.cpuOwners = {};
        model.cpuOwnerMax = {};
        model.cpuOwnerFrameCount = 0;
        model.cpuTruncated = false;
        model.cpuScopeLimit = 0;
        for (auto& instances : model.frameInstances)
            instances.clear();
        std::vector<const profiler::Frame*> range;
        std::map<std::string, std::pair<double, std::size_t>> starts;
        for (const auto& frame : history) {
            model.displayFrames.push_back(&frame);
            if (frame.serial >= selected.first && frame.serial <= selected.last)
                range.push_back(&frame);
            if (frame.gpu)
                for (const auto& pass : frame.gpu->passes) {
                    auto& sum = starts[pass.name];
                    sum.first += pass.startMs;
                    ++sum.second;
                    model.passDisplayNames.try_emplace(pass.name, pass.displayName);
                }
        }
        std::map<std::string, std::size_t> displayNameCounts;
        for (const auto& [name, displayName] : model.passDisplayNames)
            ++displayNameCounts[displayName];
        for (auto& [name, displayName] : model.passDisplayNames)
            if (displayNameCounts.at(displayName) > 1)
                displayName += " · " + name;
        if (!range.empty())
            model.range = {range.front()->serial, range.back()->serial};
        model.stats = Summarize(range, &model.rows);
        model.rangeFrameCount = range.size();
        struct CpuSamples {
            profiler::Row row;
            std::vector<double> durations;
            double selfSum = 0;
        };
        std::map<std::pair<std::string, std::uint32_t>, CpuSamples> cpuGroups;
        for (const auto* frame : range) {
            model.cpuTruncated |= frame->cpuTruncated;
            if (frame->cpuTruncated)
                model.cpuScopeLimit = std::max(model.cpuScopeLimit, frame->cpuScopeLimit);
            model.frameInstances[0].push_back({frame->serial, profiler::EventKind::CpuFrame, 0});
            if (frame->workMs)
                for (std::size_t i = 0; i < frame->waits.size(); ++i)
                    model.frameInstances[1].push_back(
                        {frame->serial, profiler::EventKind::Wait, i});
            if (frame->gpu)
                model.frameInstances[2].push_back(
                    {frame->serial, profiler::EventKind::GpuFrame, 0});
            std::array<double, 2> ownerTimes{};
            for (std::size_t index = 0; cpuStatistics && index < frame->scopes.size(); ++index) {
                const auto& scope = frame->scopes[index];
                auto& group = cpuGroups[{scope.name, scope.thread}];
                auto& row = group.row;
                row.name = scope.name;
                row.thread = scope.thread;
                row.owner = scope.owner;
                const profiler::EventId id{frame->serial, profiler::EventKind::Scope, index};
                if (row.instances.empty() || row.instances.back().serial != frame->serial)
                    ++row.frameCount;
                if (row.instances.empty() || scope.durationMs > row.max) {
                    row.max = scope.durationMs;
                    row.maximum = id;
                }
                row.instances.push_back(id);
                group.durations.push_back(scope.durationMs);
                group.selfSum += scope.selfMs;
                ownerTimes[scope.owner == duct::profiler::Owner::Editor ? 1 : 0] += scope.selfMs;
            }
            if (cpuStatistics && frame->cpuReady && !frame->cpuTruncated) {
                for (std::size_t i = 0; i < ownerTimes.size(); ++i) {
                    model.cpuOwners[i] += ownerTimes[i];
                    model.cpuOwnerMax[i] = std::max(model.cpuOwnerMax[i], ownerTimes[i]);
                }
                ++model.cpuOwnerFrameCount;
            }
        }
        if (model.cpuOwnerFrameCount)
            for (auto& total : model.cpuOwners)
                total /= model.cpuOwnerFrameCount;
        for (auto& [identity, group] : cpuGroups) {
            auto& row = group.row;
            std::ranges::sort(group.durations);
            row.avg = Average(group.durations);
            row.exclAvg = group.selfSum / group.durations.size();
            row.p50 = Percentile(group.durations, .5);
            row.p99 = Percentile(group.durations, .99);
            const auto start = [&](const profiler::EventId& id) {
                const auto frame =
                    std::ranges::lower_bound(model.displayFrames, id.serial, {},
                                             [](const auto* value) { return value->serial; });
                return (*frame)->scopes[id.index].startMs;
            };
            std::ranges::sort(row.instances, [&](const auto& a, const auto& b) {
                return std::tuple{start(a), a.serial, a.index} <
                       std::tuple{start(b), b.serial, b.index};
            });
            model.cpuRows.push_back(std::move(row));
        }
        std::map<std::uint32_t, std::uint32_t> depths;
        for (const auto& frame : history)
            for (const auto& scope : frame.scopes)
                depths[scope.thread] = std::max(depths[scope.thread], scope.depth);
        for (const auto [thread, depth] : depths)
            model.cpuTracks.push_back({thread, depth});
        for (const auto& [name, value] : starts)
            model.passRows.push_back(name);
        std::ranges::sort(model.passRows, [&](const auto& a, const auto& b) {
            const auto av = starts.at(a), bv = starts.at(b);
            return av.first / av.second != bv.first / bv.second
                       ? av.first / av.second < bv.first / bv.second
                       : a < b;
        });
        projectionKey_ = key;
    }
    model.frames.clear();
    model.frames.reserve(kCapacity);
    for (const auto& frame : Frames()) {
        const profiler::Frame* overview = &frame;
        const bool pinned = state.selection ? frame.serial >= state.selection->first &&
                                                  frame.serial <= state.selection->last
                                            : state.event && frame.serial == state.event->serial;
        if (pinned) {
            const auto saved =
                std::ranges::lower_bound(history, frame.serial, {}, &profiler::Frame::serial);
            if (saved != history.end() && saved->serial == frame.serial)
                overview = &*saved;
        }
        model.frames.push_back(overview);
    }
    return model;
}
auto ProfilerModel::RecentStats() const -> profiler::Overlay {
    profiler::Overlay result;
    std::size_t count = 0, workCount = 0, gpuCount = 0;
    double work = 0, gpu = 0;
    for (std::size_t i = live_.size() > 60 ? live_.size() - 60 : 0; i < live_.size(); ++i) {
        const auto& frame = live_[i];
        result.stats.intervalMs += frame.intervalMs;
        ++count;
        if (frame.workMs) {
            work += *frame.workMs;
            ++workCount;
        }
        if (frame.gpu) {
            gpu += frame.gpu->durationMs;
            ++gpuCount;
        }
    }
    if (count)
        result.stats.intervalMs /= count;
    if (workCount)
        result.stats.workMs = work / workCount;
    if (gpuCount)
        result.stats.gpuMs = gpu / gpuCount;
    profiler::Frame average{.intervalMs = result.stats.intervalMs, .workMs = result.stats.workMs};
    if (result.stats.gpuMs)
        average.gpu.emplace(profiler::GpuFrame{.durationMs = *result.stats.gpuMs});
    result.bound = profiler::Classify(average);
    return result;
}
} // namespace duct::editor
