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

enum class EditorProfilerDomain : std::uint8_t {
    Cpu,
    Gpu,
    Memory,
};

enum class EditorProfilerWorkspaceTool : std::uint8_t {
    Frame,
    Cpu,
    Gpu,
    DrawCalls,
    Memory,
    Events,
};

inline constexpr std::size_t kEditorProfilerWorkspaceToolCount = 6;

enum class EditorProfilerCaptureState : std::uint8_t {
    Captured,
    Capturing,
};

enum class EditorProfilerCaptureAction : std::uint8_t {
    Start,
    Stop,
};

struct EditorProfilerFrameSampleModel {
    std::uint64_t frameId = 0;
    float normalizedValue = 0.0F;
};

struct EditorProfilerLaneBlockModel {
    float normalizedStart = 0.0F;
    float normalizedWidth = 0.0F;
};

struct EditorProfilerLaneModel {
    std::string_view stableId{};
    std::string_view label{};
    std::span<const EditorProfilerLaneBlockModel> blocks{};
};

struct EditorProfilerMetricRowModel {
    std::string_view stableId{};
    std::string_view label{};
    std::string_view value{};
};

struct EditorProfilerWorkspaceModel {
    EditorProfilerDomain domain = EditorProfilerDomain::Cpu;
    EditorProfilerWorkspaceTool tool = EditorProfilerWorkspaceTool::Frame;
    EditorProfilerCaptureState captureState = EditorProfilerCaptureState::Captured;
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
    std::span<const EditorProfilerFrameSampleModel> frames{};
    std::span<const EditorProfilerLaneModel> lanes{};
    std::span<const EditorProfilerMetricRowModel> hotspots{};
    std::span<const EditorProfilerMetricRowModel> frameTotals{};
};

struct EditorProfilerWorkspaceLayout {
    dgui::DguiRect contextToolbar{};
    dgui::DguiRect toolRail{};
    dgui::DguiRect contextDeck{};
    dgui::DguiRect viewport{};
    dgui::DguiRect viewportToolbar{};
    dgui::DguiRect hotspots{};
    dgui::DguiRect inspector{};
};

struct EditorProfilerWorkspaceFonts {
    ui_theme::UiFontBinding panelTitle{};
    ui_theme::UiFontBinding body{};
    ui_theme::UiFontBinding annotation{};
};

struct EditorProfilerWorkspaceStyle {
    dgui::DguiColor canvas = 0;
    dgui::DguiColor panel = 0;
    dgui::DguiColor toolbar = 0;
    dgui::DguiColor contextToolbar = 0;
    dgui::DguiColor raised = 0;
    dgui::DguiColor raisedHover = 0;
    dgui::DguiColor inset = 0;
    dgui::DguiColor popup = 0;
    dgui::DguiColor border = 0;
    dgui::DguiColor borderStrong = 0;
    dgui::DguiColor divider = 0;
    dgui::DguiColor text = 0;
    dgui::DguiColor textSecondary = 0;
    dgui::DguiColor textMuted = 0;
    dgui::DguiColor accent = 0;
    dgui::DguiColor accentHigh = 0;
    dgui::DguiColor surfaceSelected = 0;
    dgui::DguiColor shadow = 0;
    dgui::DguiColor success = 0;
    dgui::DguiColor warning = 0;
    dgui::DguiColor graphCanvas = 0;
    dgui::DguiColor cpuBar = 0;
    dgui::DguiColor gpuBar = 0;
    dgui::DguiColor memoryBar = 0;
    std::array<dgui::DguiColor, 5> laneColors{};
};

struct EditorProfilerWorkspaceDesc {
    EditorProfilerWorkspaceLayout layout{};
    EditorProfilerWorkspaceModel model{};
    EditorProfilerWorkspaceFonts fonts{};
    EditorProfilerWorkspaceStyle style{};
    EditorSurfaceAvailability availability{};
    ui_runtime::UiLayoutScale uiScale;
    bool interactionEnabled = true;
};

struct EditorProfilerPaneSurfaceMetrics {
    float toolRailWidth = 33.0F;
    float paneGap = 4.0F;
    float documentToolbarHeight = 28.0F;
};

struct EditorProfilerPaneSurfaceDesc {
    dgui::DguiRect contentRect{};
    EditorProfilerWorkspaceModel model{};
    EditorProfilerWorkspaceFonts fonts{};
    EditorProfilerWorkspaceStyle style{};
    EditorSurfaceAvailability availability{};
    EditorProfilerPaneSurfaceMetrics metrics{};
    ui_runtime::UiLayoutScale uiScale;
    bool interactionEnabled = true;
};

struct EditorSetProfilerDomainIntent {
    EditorProfilerDomain domain = EditorProfilerDomain::Cpu;
};

struct EditorSetProfilerWorkspaceToolIntent {
    EditorProfilerWorkspaceTool tool = EditorProfilerWorkspaceTool::Frame;
};

struct EditorRequestProfilerCaptureIntent {
    EditorProfilerCaptureAction action = EditorProfilerCaptureAction::Start;
};

struct EditorSelectProfilerFrameIntent {
    std::uint64_t frameId = 0;
};

using EditorProfilerWorkspaceIntent =
    std::variant<EditorSetProfilerDomainIntent, EditorSetProfilerWorkspaceToolIntent,
                 EditorRequestProfilerCaptureIntent, EditorSelectProfilerFrameIntent>;

struct EditorProfilerWorkspaceResult {
    std::vector<EditorProfilerWorkspaceIntent> intents;
};

[[nodiscard]] auto IsValidEditorProfilerDomain(EditorProfilerDomain domain) noexcept -> bool;
[[nodiscard]] auto IsValidEditorProfilerWorkspaceTool(EditorProfilerWorkspaceTool tool) noexcept
    -> bool;
[[nodiscard]] auto IsValidEditorProfilerCaptureState(EditorProfilerCaptureState state) noexcept
    -> bool;
[[nodiscard]] auto ValidateEditorProfilerWorkspaceModel(const EditorProfilerWorkspaceModel& model)
    -> Result<void>;
[[nodiscard]] auto DrawEditorProfilerContextBar(dgui::DguiCanvas& canvas,
                                                const dgui::DguiContext& dguiContext,
                                                const EditorProfilerPaneSurfaceDesc& desc)
    -> Result<EditorProfilerWorkspaceResult>;
[[nodiscard]] auto DrawEditorProfilerToolboxPane(dgui::DguiCanvas& canvas,
                                                 dgui::DguiCanvas& foregroundCanvas,
                                                 const dgui::DguiContext& dguiContext,
                                                 const EditorProfilerPaneSurfaceDesc& desc)
    -> Result<EditorProfilerWorkspaceResult>;
[[nodiscard]] auto DrawEditorProfilerFrameGraphPane(dgui::DguiCanvas& canvas,
                                                    const dgui::DguiContext& dguiContext,
                                                    const EditorProfilerPaneSurfaceDesc& desc)
    -> Result<EditorProfilerWorkspaceResult>;
[[nodiscard]] auto DrawEditorProfilerThreadTimelinePane(dgui::DguiCanvas& canvas,
                                                        const dgui::DguiContext& dguiContext,
                                                        const EditorProfilerPaneSurfaceDesc& desc)
    -> Result<EditorProfilerWorkspaceResult>;
[[nodiscard]] auto DrawEditorProfilerHotspotsPane(dgui::DguiCanvas& canvas,
                                                  const dgui::DguiContext& dguiContext,
                                                  const EditorProfilerPaneSurfaceDesc& desc)
    -> Result<EditorProfilerWorkspaceResult>;
[[nodiscard]] auto DrawEditorProfilerFrameInspectorPane(dgui::DguiCanvas& canvas,
                                                        const dgui::DguiContext& dguiContext,
                                                        const EditorProfilerPaneSurfaceDesc& desc)
    -> Result<EditorProfilerWorkspaceResult>;
[[nodiscard]] auto DrawEditorProfilerWorkspace(dgui::DguiCanvas& canvas,
                                               dgui::DguiCanvas& foregroundCanvas,
                                               const dgui::DguiContext& dguiContext,
                                               const EditorProfilerWorkspaceDesc& desc)
    -> Result<EditorProfilerWorkspaceResult>;

} // namespace duct::editor
