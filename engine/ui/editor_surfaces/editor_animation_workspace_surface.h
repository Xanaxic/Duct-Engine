#pragma once
#include "engine/ui/ui_runtime/ui_scale_environment.h"

#include "engine/core/error/result.h"
#include "engine/ui/dgui/dgui_canvas.h"
#include "engine/ui/editor_surfaces/editor_context_toolbar_surface.h"
#include "engine/ui/editor_surfaces/editor_surface_availability.h"
#include "engine/ui/ui_theme/ui_theme_tokens.h"

#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

namespace duct::editor::animation {

enum class WorkspaceView : std::uint8_t {
    DopeSheet,
    CurveEditor,
};

enum class WorkspaceTool : std::uint8_t {
    Select,
    Move,
    Rotate,
    Scale,
    Key,
    Curve,
};

inline constexpr std::size_t kWorkspaceToolCount = 6;

enum class TransportState : std::uint8_t {
    Stopped,
    Playing,
    Paused,
};

enum class TransportAction : std::uint8_t {
    Play,
    Pause,
    Stop,
};

enum class WorkspaceOption : std::uint8_t {
    AutoKey,
    FrameSnap,
};

struct TrackModel {
    std::string_view stableId{};
    std::string_view label{};
    std::string_view type{};
    std::span<const std::uint32_t> keyframes{};
};

struct WorkspaceModel {
    std::string_view clipName{};
    std::string_view rigName{};
    std::string_view interpolation{};
    WorkspaceView view = WorkspaceView::DopeSheet;
    WorkspaceTool tool = WorkspaceTool::Select;
    TransportState transport = TransportState::Stopped;
    std::uint32_t framesPerSecond = 30;
    std::uint32_t firstFrame = 0;
    std::uint32_t lastFrame = 0;
    std::uint32_t currentFrame = 0;
    std::string_view selectedTrackId{};
    std::span<const TrackModel> tracks{};
    bool autoKey = true;
    bool frameSnap = true;
};

struct WorkspaceLayout {
    dgui::Rect contextToolbar{};
    dgui::Rect toolRail{};
    dgui::Rect contextDeck{};
    dgui::Rect viewport{};
    dgui::Rect viewportToolbar{};
    dgui::Rect tracks{};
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
    dgui::Color chrome = 0;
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
    dgui::Color accentBorder = 0;
    dgui::Color surfaceSelected = 0;
    dgui::Color shadow = 0;
    dgui::Color success = 0;
    dgui::Color warning = 0;
    dgui::Color error = 0;
    dgui::Color previewCanvas = 0;
    dgui::Color rigBoneOuter = 0;
    dgui::Color rigBoneInner = 0;
    dgui::Color curveX = 0;
    dgui::Color curveY = 0;
    dgui::Color curveZ = 0;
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

struct SetWorkspaceViewIntent {
    WorkspaceView view = WorkspaceView::DopeSheet;
};

struct SetWorkspaceToolIntent {
    WorkspaceTool tool = WorkspaceTool::Select;
};

struct SelectTrackIntent {
    std::string stableId;
};

struct SelectKeyIntent {
    std::string trackId;
    std::uint32_t frame = 0;
};

struct RequestTransportIntent {
    TransportAction action = TransportAction::Play;
};

struct SetWorkspaceOptionIntent {
    WorkspaceOption option = WorkspaceOption::AutoKey;
    bool enabled = false;
};

using WorkspaceIntent =
    std::variant<SetWorkspaceViewIntent, SetWorkspaceToolIntent, SelectTrackIntent, SelectKeyIntent,
                 RequestTransportIntent, SetWorkspaceOptionIntent>;

struct WorkspaceResult {
    std::vector<WorkspaceIntent> intents;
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

[[nodiscard]] auto IsValidWorkspaceView(WorkspaceView view) noexcept -> bool;
[[nodiscard]] auto IsValidWorkspaceTool(WorkspaceTool tool) noexcept -> bool;
[[nodiscard]] auto IsValidTransportState(TransportState state) noexcept -> bool;
[[nodiscard]] auto ValidateWorkspaceModel(const WorkspaceModel& model) -> Result<void>;
[[nodiscard]] auto DrawContextBar(dgui::Canvas& canvas, const dgui::Context& dguiContext,
                                  const PaneSurfaceDesc& desc) -> Result<WorkspaceResult>;
[[nodiscard]] auto DrawToolboxPane(dgui::Canvas& canvas, dgui::Canvas& foregroundCanvas,
                                   const dgui::Context& dguiContext, const PaneSurfaceDesc& desc)
    -> Result<WorkspaceResult>;
[[nodiscard]] auto DrawRigPreviewPane(dgui::Canvas& canvas, const dgui::Context& dguiContext,
                                      const PaneSurfaceDesc& desc) -> Result<WorkspaceResult>;
[[nodiscard]] auto DrawTrackListPane(dgui::Canvas& canvas, const dgui::Context& dguiContext,
                                     const PaneSurfaceDesc& desc) -> Result<WorkspaceResult>;
[[nodiscard]] auto DrawTimelinePane(dgui::Canvas& canvas, const dgui::Context& dguiContext,
                                    const PaneSurfaceDesc& desc) -> Result<WorkspaceResult>;
[[nodiscard]] auto DrawCurveEditorPane(dgui::Canvas& canvas, const dgui::Context& dguiContext,
                                       const PaneSurfaceDesc& desc) -> Result<WorkspaceResult>;
[[nodiscard]] auto DrawKeyInspectorPane(dgui::Canvas& canvas, const dgui::Context& dguiContext,
                                        const PaneSurfaceDesc& desc) -> Result<WorkspaceResult>;
[[nodiscard]] auto DrawWorkspace(dgui::Canvas& canvas, dgui::Canvas& foregroundCanvas,
                                 const dgui::Context& dguiContext, const WorkspaceDesc& desc)
    -> Result<WorkspaceResult>;

} // namespace duct::editor::animation
