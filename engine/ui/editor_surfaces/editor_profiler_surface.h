#pragma once

#include "engine/core/profiler/profile_owner.h"
#include "engine/ui/dgui/dgui_canvas.h"
#include "engine/ui/dgui/dgui_controls.h"
#include "engine/ui/ui_runtime/ui_scale_environment.h"

#include <array>
#include <cstdint>
#include <map>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace duct::editor::profiler {

enum class GpuStatus { Unavailable, Waiting, Ready };
enum class Bound { None, Present, Cpu, Gpu };
struct Wait {
    double startMs = 0, durationMs = 0;
};
struct Pass {
    std::string name;
    duct::profiler::Owner owner = duct::profiler::Owner::Scene;
    double startMs = 0, durationMs = 0;
    std::string displayName;
};
struct GpuFrame {
    double startMs = 0, durationMs = 0, unattributedMs = 0;
    bool calibrated = false, truncated = false;
    std::uint32_t passLimit = 0;
    std::vector<Pass> passes{};
    std::string queueSummary;
};
struct CpuScope {
    std::string name;
    std::uint32_t thread = 0, depth = 0;
    double startMs = 0, durationMs = 0, selfMs = 0;
    duct::profiler::Owner owner = duct::profiler::Owner::Scene;
};
struct Frame {
    std::uint64_t serial = 0;
    double startMs = 0, intervalMs = 0;
    std::optional<double> workMs{};
    std::array<Wait, 2> waits{};
    std::optional<GpuFrame> gpu{};
    std::vector<CpuScope> scopes{};
    bool cpuTruncated = false;
    std::uint32_t cpuScopeLimit = 0;
    bool cpuReady = false;
    // Absolute bounds, derived once when the model copies scope records (including cross-frame
    // scopes).
    double scopeStartMs = 0, scopeEndMs = 0;
};
enum class EventKind { CpuFrame, Wait, GpuFrame, Pass, Scope };
struct EventId {
    std::uint64_t serial = 0;
    EventKind kind = EventKind::CpuFrame;
    std::size_t index = 0;
    friend auto operator==(const EventId&, const EventId&) -> bool = default;
};
struct Event {
    EventId id;
    std::string name;
    double startMs = 0, durationMs = 0, displayMs = 0;
    std::optional<duct::profiler::Owner> owner;
    std::uint32_t thread = 0, depth = 0;
    double selfMs = 0;
};
struct Range {
    std::uint64_t first = 0, last = 0;
    friend auto operator==(const Range&, const Range&) -> bool = default;
};
struct Row {
    std::string name;
    duct::profiler::Owner owner = duct::profiler::Owner::Scene;
    double avg = 0, p50 = 0, p99 = 0, max = 0, share = 0;
    std::size_t frameCount = 0;
    std::vector<EventId> instances{};
    EventId maximum{};
    std::uint32_t thread = 0;
    double exclAvg = 0;
};
struct Stats {
    double intervalMs = 0;
    std::optional<double> workMs, gpuMs;
    double gpuP99 = 0;
    Row unattributed;
    std::array<Row, 2> owners;
    bool truncated = false;
    std::uint32_t minPassLimit = 0, maxPassLimit = 0;
    std::size_t ownerFrameCount = 0;
};
struct Overlay {
    Stats stats;
    Bound bound = Bound::None;
};
enum class TrackFilter { All, Cpu, Gpu };
enum class SortColumn { Pass, Owner, Avg, P99, Max, Share };
enum class CpuSortColumn { Scope, Thread, Incl, Excl, Max, Calls };
struct ScopeIdentity {
    std::string name;
    std::uint32_t thread = 0;
    friend auto operator==(const ScopeIdentity&, const ScopeIdentity&) -> bool = default;
};
struct CpuTrack {
    std::uint32_t thread = 0, depth = 0;
};
enum class Gesture {
    None,
    Upper,
    Sidebar,
    Details,
    FramesHeight,
    TrackWidth,
    FrameSelection,
    FramePan,
    TimelinePan
};
struct State {
    std::optional<Range> selection;
    std::optional<std::uint64_t> timelineSerial;
    std::optional<EventId> event;
    std::string selectedPass, search;
    std::optional<ScopeIdentity> selectedScope;
    bool cpuTab = false, cpuAscending = false;
    CpuSortColumn cpuSort = CpuSortColumn::Excl;
    std::optional<std::size_t> searchIndex;
    TrackFilter filter = TrackFilter::All;
    SortColumn sort = SortColumn::Avg;
    bool ascending = false, gpuCollapsed = false;
    double axisStartMs = 0, axisSpanMs = 0;
    float visibleFrames = 1000;
    double frameEnd = 0;
    float upperRatio = .52F, sidebarWidth = 420, detailsRatio = .60F;
    float framesHeight = 132, trackWidth = 180;
    float tableScroll = 0, trackScroll = 0;
    float detailsScroll = 0;
    Gesture gesture = Gesture::None;
    dgui::Vec2 anchor{};
    double gestureValue = 0;
    std::uint64_t gestureFrame = 0;
    bool focused = false, focusSearch = false;
    [[nodiscard]] auto HasSelection() const noexcept -> bool {
        return selection || timelineSerial || event || !selectedPass.empty() || selectedScope;
    }
};
struct Model {
    std::vector<const Frame*> frames;
    std::vector<const Frame*> displayFrames;
    std::vector<Row> rows;
    std::vector<std::string> passRows;
    Range range;
    Stats stats;
    std::string_view mode, backend;
    GpuStatus gpuStatus = GpuStatus::Unavailable;
    bool paused = false;
    double axisCeilingMs = 16.67;
    std::vector<Row> cpuRows;
    std::array<double, 2> cpuOwners{};
    std::array<double, 2> cpuOwnerMax{};
    std::size_t cpuOwnerFrameCount = 0;
    std::size_t rangeFrameCount = 0;
    std::array<std::vector<EventId>, 3> frameInstances;
    std::vector<CpuTrack> cpuTracks;
    bool cpuTruncated = false;
    std::uint32_t cpuScopeLimit = 0;
    std::map<std::string, std::string> passDisplayNames;
    std::string materialStreaming;
};
struct Geometry {
    dgui::Rect toolbar, viewport, hotspots, details, frames, timeline;
    std::array<dgui::Rect, 5> splitters;
};
struct DrawDesc {
    dgui::Rect rect;
    const Model* model = nullptr;
    State state{};
    dgui::InputState input{};
    float deltaSeconds = 0;
    ui_runtime::LayoutScale scale;
    bool interactionEnabled = true;
    bool keyboardFocused = false;
    dgui::Canvas* tooltipCanvas = nullptr;
};
struct DrawResult {
    State state;
    Geometry geometry{};
    bool togglePause = false;
};

[[nodiscard]] auto Classify(const Frame& frame) noexcept -> Bound;
[[nodiscard]] auto Events(const Frame& frame) -> std::vector<Event>;
[[nodiscard]] auto EventAt(const Frame& frame, EventId id) -> std::optional<Event>;
[[nodiscard]] auto SolveGeometry(dgui::Rect rect, const State& state,
                                 ui_runtime::LayoutScale scale) noexcept -> Geometry;
[[nodiscard]] auto Draw(dgui::Canvas& canvas, const dgui::Context& context, DrawDesc desc)
    -> Result<DrawResult>;
[[nodiscard]] auto DrawStatsOverlay(dgui::Canvas& canvas, const dgui::Context& context,
                                    dgui::Rect viewport, const Overlay& model,
                                    ui_runtime::LayoutScale scale) -> Result<void>;

} // namespace duct::editor::profiler
