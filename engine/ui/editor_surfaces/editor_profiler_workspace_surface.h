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

namespace duct::editor {

enum class ProfilerDomain : std::uint8_t {
    Cpu,
    Gpu,
    Memory,
};

enum class ProfilerWorkspaceTool : std::uint8_t {
    Frame,
    Cpu,
    Gpu,
    DrawCalls,
    Memory,
    Events,
};

inline constexpr std::size_t kProfilerWorkspaceToolCount = 6;

enum class ProfilerCaptureState : std::uint8_t {
    Captured,
    Capturing,
};

enum class ProfilerCaptureAction : std::uint8_t {
    Start,
    Stop,
};

struct ProfilerFrameSampleModel {
    std::uint64_t frameId = 0;
    float normalizedValue = 0.0F;
};

struct ProfilerLaneBlockModel {
    float normalizedStart = 0.0F;
    float normalizedWidth = 0.0F;
};

struct ProfilerLaneModel {
    std::string_view stableId{};
    std::string_view label{};
    std::span<const ProfilerLaneBlockModel> blocks{};
};

struct ProfilerMetricRowModel {
    std::string_view stableId{};
    std::string_view label{};
    std::string_view value{};
};

struct ProfilerWorkspaceModel {
    ProfilerDomain domain = ProfilerDomain::Cpu;
    ProfilerWorkspaceTool tool = ProfilerWorkspaceTool::Frame;
    ProfilerCaptureState captureState = ProfilerCaptureState::Captured;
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
    std::span<const ProfilerFrameSampleModel> frames{};
    std::span<const ProfilerLaneModel> lanes{};
    std::span<const ProfilerMetricRowModel> hotspots{};
    std::span<const ProfilerMetricRowModel> frameTotals{};
};

struct ProfilerWorkspaceLayout {
    dgui::Rect contextToolbar{};
    dgui::Rect toolRail{};
    dgui::Rect contextDeck{};
    dgui::Rect viewport{};
    dgui::Rect viewportToolbar{};
    dgui::Rect hotspots{};
    dgui::Rect inspector{};
};

struct ProfilerWorkspaceFonts {
    ui_theme::UiFontBinding panelTitle{};
    ui_theme::UiFontBinding body{};
    ui_theme::UiFontBinding annotation{};
};

struct ProfilerWorkspaceStyle {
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

struct ProfilerWorkspaceDesc {
    ProfilerWorkspaceLayout layout{};
    ProfilerWorkspaceModel model{};
    ProfilerWorkspaceFonts fonts{};
    ProfilerWorkspaceStyle style{};
    SurfaceAvailability availability{};
    ui_runtime::UiLayoutScale uiScale;
    bool interactionEnabled = true;
};

struct ProfilerPaneSurfaceMetrics {
    float toolRailWidth = 33.0F;
    float paneGap = 4.0F;
    float documentToolbarHeight = 28.0F;
};

struct ProfilerPaneSurfaceDesc {
    dgui::Rect contentRect{};
    ProfilerWorkspaceModel model{};
    ProfilerWorkspaceFonts fonts{};
    ProfilerWorkspaceStyle style{};
    SurfaceAvailability availability{};
    ProfilerPaneSurfaceMetrics metrics{};
    ui_runtime::UiLayoutScale uiScale;
    bool interactionEnabled = true;
};

struct SetProfilerDomainIntent {
    ProfilerDomain domain = ProfilerDomain::Cpu;
};

struct SetProfilerWorkspaceToolIntent {
    ProfilerWorkspaceTool tool = ProfilerWorkspaceTool::Frame;
};

struct RequestProfilerCaptureIntent {
    ProfilerCaptureAction action = ProfilerCaptureAction::Start;
};

struct SelectProfilerFrameIntent {
    std::uint64_t frameId = 0;
};

using ProfilerWorkspaceIntent =
    std::variant<SetProfilerDomainIntent, SetProfilerWorkspaceToolIntent,
                 RequestProfilerCaptureIntent, SelectProfilerFrameIntent>;

struct ProfilerWorkspaceResult {
    std::vector<ProfilerWorkspaceIntent> intents;
};

[[nodiscard]] auto IsValidProfilerDomain(ProfilerDomain domain) noexcept -> bool;
[[nodiscard]] auto IsValidProfilerWorkspaceTool(ProfilerWorkspaceTool tool) noexcept
    -> bool;
[[nodiscard]] auto IsValidProfilerCaptureState(ProfilerCaptureState state) noexcept
    -> bool;
[[nodiscard]] auto ValidateProfilerWorkspaceModel(const ProfilerWorkspaceModel& model)
    -> Result<void>;
[[nodiscard]] auto DrawProfilerContextBar(dgui::Canvas& canvas,
                                                const dgui::Context& dguiContext,
                                                const ProfilerPaneSurfaceDesc& desc)
    -> Result<ProfilerWorkspaceResult>;
[[nodiscard]] auto DrawProfilerToolboxPane(dgui::Canvas& canvas,
                                                 dgui::Canvas& foregroundCanvas,
                                                 const dgui::Context& dguiContext,
                                                 const ProfilerPaneSurfaceDesc& desc)
    -> Result<ProfilerWorkspaceResult>;
[[nodiscard]] auto DrawProfilerFrameGraphPane(dgui::Canvas& canvas,
                                                    const dgui::Context& dguiContext,
                                                    const ProfilerPaneSurfaceDesc& desc)
    -> Result<ProfilerWorkspaceResult>;
[[nodiscard]] auto DrawProfilerThreadTimelinePane(dgui::Canvas& canvas,
                                                        const dgui::Context& dguiContext,
                                                        const ProfilerPaneSurfaceDesc& desc)
    -> Result<ProfilerWorkspaceResult>;
[[nodiscard]] auto DrawProfilerHotspotsPane(dgui::Canvas& canvas,
                                                  const dgui::Context& dguiContext,
                                                  const ProfilerPaneSurfaceDesc& desc)
    -> Result<ProfilerWorkspaceResult>;
[[nodiscard]] auto DrawProfilerFrameInspectorPane(dgui::Canvas& canvas,
                                                        const dgui::Context& dguiContext,
                                                        const ProfilerPaneSurfaceDesc& desc)
    -> Result<ProfilerWorkspaceResult>;
[[nodiscard]] auto DrawProfilerWorkspace(dgui::Canvas& canvas,
                                               dgui::Canvas& foregroundCanvas,
                                               const dgui::Context& dguiContext,
                                               const ProfilerWorkspaceDesc& desc)
    -> Result<ProfilerWorkspaceResult>;

} // namespace duct::editor
