#pragma once

#include "engine/application/cpu_scope_timing.h"
#include "engine/application/frame_timing.h"
#include "engine/application/gpu_frame_timing.h"
#include "engine/rendering/render_core/residency_metrics.h"
#include "engine/ui/editor_surfaces/editor_profiler_surface.h"

#include <deque>
#include <memory>
#include <optional>
#include <string>

namespace duct::editor {

// Product-owned rolling history. Snapshots keep frame nodes immutable across late publications.
class ProfilerModel {
  public:
    using FrameHistory = std::deque<std::shared_ptr<const profiler::Frame>>;
    static constexpr std::size_t kCapacity = 1000;
    void Observe(std::optional<app::FrameTiming> cpu, const app::GpuFrameTiming& gpu,
                 std::string_view mode,
                 std::optional<app::CpuScopeFrameTiming> scopes = std::nullopt);
    void TogglePause();
    void ObserveMaterialStreaming(const render::MaterialStreamingMetrics& metrics) noexcept;
    void RefreshView(double deltaSeconds, const profiler::State& state);
    [[nodiscard]] auto Paused() const noexcept -> bool { return paused_; }
    [[nodiscard]] auto Frames() const noexcept -> const FrameHistory&;
    // Borrowed projection; use before the next Project/Observe/RefreshView/TogglePause call.
    [[nodiscard]] auto Project(const profiler::State& state, std::string_view backend) const
        -> const profiler::Model&;
    [[nodiscard]] auto RecentStats() const -> profiler::Overlay;

  private:
    void CaptureView();
    struct Snapshot {
        FrameHistory frames;
        std::string mode;
        profiler::GpuStatus gpuStatus;
        std::uint64_t version = 0;
        render::MaterialStreamingMetrics streaming{};
    };
    struct ProjectionKey {
        std::uint64_t version;
        profiler::Range range;
        bool cpuStatistics;
        friend auto operator==(const ProjectionKey&, const ProjectionKey&) -> bool = default;
    };
    FrameHistory live_;
    render::MaterialStreamingMetrics streaming_{};
    std::optional<Snapshot> view_;
    double refreshSeconds_ = 0;
    double axisCeilingMs_ = 16.67, lowerAxisSeconds_ = 0;
    bool paused_ = false;
    std::string mode_, previousMode_;
    std::uint64_t lastCpuSerial_ = 0, lastGpuSerial_ = 0, lastScopeSerial_ = 0;
    bool discardFirst_ = true;
    profiler::GpuStatus gpuStatus_ = profiler::GpuStatus::Unavailable;
    std::uint64_t version_ = 0, liveVersion_ = 0;
    mutable std::optional<ProjectionKey> projectionKey_;
    mutable profiler::Model projection_;
};

} // namespace duct::editor
