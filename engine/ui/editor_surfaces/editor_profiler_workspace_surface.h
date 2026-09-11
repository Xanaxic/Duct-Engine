#pragma once
#include "engine/ui/ui_runtime/ui_scale_environment.h"

#include "engine/core/error/result.h"
#include "engine/ui/dgui/dgui_canvas.h"
#include "engine/ui/editor_surfaces/editor_context_toolbar_surface.h"
#include "engine/ui/editor_surfaces/editor_surface_availability.h"
#include "engine/ui/ui_theme/ui_theme_tokens.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

namespace duct::editor::profiler {

enum class Domain : std::uint8_t {
    Cpu,
    Gpu,
    Memory,
};

enum class WorkspaceTool : std::uint8_t {
    Frame,
    Cpu,
    Gpu,
    DrawCalls,
    Memory,
    Events,
};

inline constexpr std::size_t kWorkspaceToolCount = 6;

enum class CaptureState : std::uint8_t {
    Captured,
    Capturing,
};

enum class CaptureAction : std::uint8_t {
    Start,
    Stop,
};

struct FrameSampleModel {
    std::uint64_t frameId = 0;
    float normalizedValue = 0.0F;
};

struct LaneBlockModel {
    float normalizedStart = 0.0F;
    float normalizedWidth = 0.0F;
};

struct LaneModel {
    std::string_view stableId{};
    std::string_view label{};
    std::span<const LaneBlockModel> blocks{};
};

struct MetricRowModel {
    std::string_view stableId{};
    std::string_view label{};
    std::string_view value{};
};

struct WorkspaceModel {
    Domain domain = Domain::Cpu;
    WorkspaceTool tool = WorkspaceTool::Frame;
    CaptureState captureState = CaptureState::Captured;
    std::uint64_t selectedFrameId = 0;
    std::string_view target{};
    std::string_view captureWindow{};
    std::string_view filterHint{};
    std::string_view liveStatus{};
    std::string_view capturedStatus{};
    std::string_view toolbarBudget{};
    std::string_view graphTitle{};
    std::string_view graphBudget{};
    std::span<const std::string_view> sessionBudgets{};
    std::span<const FrameSampleModel> frames{};
    std::span<const LaneModel> lanes{};
    std::span<const MetricRowModel> hotspots{};
    std::span<const MetricRowModel> frameTotals{};
};

struct WorkspaceLayout {
    dgui::Rect contextToolbar{};
    dgui::Rect toolRail{};
    dgui::Rect contextDeck{};
    dgui::Rect viewport{};
    dgui::Rect viewportToolbar{};
    dgui::Rect hotspots{};
    dgui::Rect inspector{};
};

struct WorkspaceFonts {
    ui_theme::FontBinding panelTitle{};
    ui_theme::FontBinding body{};
    ui_theme::FontBinding annotation{};
};

struct WorkspaceStyle {
    dgui::Color canvas = 0;
    dgui::Color panel = 0;
    dgui::Color toolbar = 0;
    dgui::Color contextToolbar = 0;
    dgui::Color raised = 0;
    dgui::Color raisedHover = 0;
    dgui::Color inset = 0;
    dgui::Color popup = 0;
    dgui::Color border = 0;
    dgui::Color borderStrong = 0;
    dgui::Color divider = 0;
    dgui::Color text = 0;
    dgui::Color textSecondary = 0;
    dgui::Color textMuted = 0;
    dgui::Color accent = 0;
    dgui::Color accentHigh = 0;
    dgui::Color surfaceSelected = 0;
    dgui::Color shadow = 0;
    dgui::Color success = 0;
    dgui::Color warning = 0;
    dgui::Color graphCanvas = 0;
    dgui::Color cpuBar = 0;
    dgui::Color gpuBar = 0;
    dgui::Color memoryBar = 0;
    std::array<dgui::Color, 5> laneColors{};
};

struct WorkspaceDesc {
    WorkspaceLayout layout{};
    WorkspaceModel model{};
    WorkspaceFonts fonts{};
    WorkspaceStyle style{};
    SurfaceAvailability availability{};
    ui_runtime::LayoutScale uiScale;
    bool interactionEnabled = true;
};

struct PaneSurfaceMetrics {
    float toolRailWidth = 33.0F;
    float paneGap = 4.0F;
    float documentToolbarHeight = 28.0F;
};

struct PaneSurfaceDesc {
    dgui::Rect contentRect{};
    WorkspaceModel model{};
    WorkspaceFonts fonts{};
    WorkspaceStyle style{};
    SurfaceAvailability availability{};
    PaneSurfaceMetrics metrics{};
    ui_runtime::LayoutScale uiScale;
    bool interactionEnabled = true;
};

struct SetDomainIntent {
    Domain domain = Domain::Cpu;
};

struct SetWorkspaceToolIntent {
    WorkspaceTool tool = WorkspaceTool::Frame;
};

struct RequestCaptureIntent {
    CaptureAction action = CaptureAction::Start;
};

struct SelectFrameIntent {
    std::uint64_t frameId = 0;
};

using WorkspaceIntent =
    std::variant<SetDomainIntent, SetWorkspaceToolIntent, RequestCaptureIntent, SelectFrameIntent>;

struct WorkspaceResult {
    std::vector<WorkspaceIntent> intents;
};

[[nodiscard]] auto IsValidDomain(Domain domain) noexcept -> bool;
[[nodiscard]] auto IsValidWorkspaceTool(WorkspaceTool tool) noexcept -> bool;
[[nodiscard]] auto IsValidCaptureState(CaptureState state) noexcept -> bool;
[[nodiscard]] auto ValidateWorkspaceModel(const WorkspaceModel& model) -> Result<void>;
[[nodiscard]] auto DrawContextBar(dgui::Canvas& canvas, const dgui::Context& dguiContext,
                                  const PaneSurfaceDesc& desc) -> Result<WorkspaceResult>;
[[nodiscard]] auto DrawToolboxPane(dgui::Canvas& canvas, dgui::Canvas& foregroundCanvas,
                                   const dgui::Context& dguiContext, const PaneSurfaceDesc& desc)
    -> Result<WorkspaceResult>;
[[nodiscard]] auto DrawFrameGraphPane(dgui::Canvas& canvas, const dgui::Context& dguiContext,
                                      const PaneSurfaceDesc& desc) -> Result<WorkspaceResult>;
[[nodiscard]] auto DrawThreadTimelinePane(dgui::Canvas& canvas, const dgui::Context& dguiContext,
                                          const PaneSurfaceDesc& desc) -> Result<WorkspaceResult>;
[[nodiscard]] auto DrawHotspotsPane(dgui::Canvas& canvas, const dgui::Context& dguiContext,
                                    const PaneSurfaceDesc& desc) -> Result<WorkspaceResult>;
[[nodiscard]] auto DrawFrameInspectorPane(dgui::Canvas& canvas, const dgui::Context& dguiContext,
                                          const PaneSurfaceDesc& desc) -> Result<WorkspaceResult>;
[[nodiscard]] auto DrawWorkspace(dgui::Canvas& canvas, dgui::Canvas& foregroundCanvas,
                                 const dgui::Context& dguiContext, const WorkspaceDesc& desc)
    -> Result<WorkspaceResult>;

} // namespace duct::editor::profiler
