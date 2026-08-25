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

namespace duct::editor {

enum class EditorAnimationWorkspaceView : std::uint8_t {
    DopeSheet,
    CurveEditor,
};

enum class EditorAnimationWorkspaceTool : std::uint8_t {
    Select,
    Move,
    Rotate,
    Scale,
    Key,
    Curve,
};

inline constexpr std::size_t kEditorAnimationWorkspaceToolCount = 6;

enum class EditorAnimationTransportState : std::uint8_t {
    Stopped,
    Playing,
    Paused,
};

enum class EditorAnimationTransportAction : std::uint8_t {
    Play,
    Pause,
    Stop,
};

enum class EditorAnimationWorkspaceOption : std::uint8_t {
    AutoKey,
    FrameSnap,
};

struct EditorAnimationTrackModel {
    std::string_view stableId{};
    std::string_view label{};
    std::string_view type{};
    std::span<const std::uint32_t> keyframes{};
};

struct EditorAnimationWorkspaceModel {
    std::string_view clipName{};
    std::string_view rigName{};
    std::string_view interpolation{};
    EditorAnimationWorkspaceView view = EditorAnimationWorkspaceView::DopeSheet;
    EditorAnimationWorkspaceTool tool = EditorAnimationWorkspaceTool::Select;
    EditorAnimationTransportState transport = EditorAnimationTransportState::Stopped;
    std::uint32_t framesPerSecond = 30;
    std::uint32_t firstFrame = 0;
    std::uint32_t lastFrame = 0;
    std::uint32_t currentFrame = 0;
    std::string_view selectedTrackId{};
    std::span<const EditorAnimationTrackModel> tracks{};
    bool autoKey = true;
    bool frameSnap = true;
};

struct EditorAnimationWorkspaceLayout {
    dgui::DguiRect contextToolbar{};
    dgui::DguiRect toolRail{};
    dgui::DguiRect contextDeck{};
    dgui::DguiRect viewport{};
    dgui::DguiRect viewportToolbar{};
    dgui::DguiRect tracks{};
    dgui::DguiRect inspector{};
};

struct EditorAnimationWorkspaceFonts {
    ui_theme::UiFontBinding panelTitle{};
    ui_theme::UiFontBinding body{};
    ui_theme::UiFontBinding annotation{};
};

struct EditorAnimationWorkspaceStyle {
    dgui::DguiColor canvas = 0;
    dgui::DguiColor panel = 0;
    dgui::DguiColor chrome = 0;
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
    dgui::DguiColor accentBorder = 0;
    dgui::DguiColor surfaceSelected = 0;
    dgui::DguiColor shadow = 0;
    dgui::DguiColor success = 0;
    dgui::DguiColor warning = 0;
    dgui::DguiColor error = 0;
    dgui::DguiColor previewCanvas = 0;
    dgui::DguiColor rigBoneOuter = 0;
    dgui::DguiColor rigBoneInner = 0;
    dgui::DguiColor curveX = 0;
    dgui::DguiColor curveY = 0;
    dgui::DguiColor curveZ = 0;
};

struct EditorAnimationWorkspaceDesc {
    EditorAnimationWorkspaceLayout layout{};
    EditorAnimationWorkspaceModel model{};
    EditorAnimationWorkspaceFonts fonts{};
    EditorAnimationWorkspaceStyle style{};
    EditorSurfaceAvailability availability{};
    ui_runtime::UiLayoutScale uiScale;
    bool interactionEnabled = true;
};

struct EditorSetAnimationWorkspaceViewIntent {
    EditorAnimationWorkspaceView view = EditorAnimationWorkspaceView::DopeSheet;
};

struct EditorSetAnimationWorkspaceToolIntent {
    EditorAnimationWorkspaceTool tool = EditorAnimationWorkspaceTool::Select;
};

struct EditorSelectAnimationTrackIntent {
    std::string stableId;
};

struct EditorSelectAnimationKeyIntent {
    std::string trackId;
    std::uint32_t frame = 0;
};

struct EditorRequestAnimationTransportIntent {
    EditorAnimationTransportAction action = EditorAnimationTransportAction::Play;
};

struct EditorSetAnimationWorkspaceOptionIntent {
    EditorAnimationWorkspaceOption option = EditorAnimationWorkspaceOption::AutoKey;
    bool enabled = false;
};

using EditorAnimationWorkspaceIntent =
    std::variant<EditorSetAnimationWorkspaceViewIntent, EditorSetAnimationWorkspaceToolIntent,
                 EditorSelectAnimationTrackIntent, EditorSelectAnimationKeyIntent,
                 EditorRequestAnimationTransportIntent, EditorSetAnimationWorkspaceOptionIntent>;

struct EditorAnimationWorkspaceResult {
    std::vector<EditorAnimationWorkspaceIntent> intents;
};

struct EditorAnimationPaneSurfaceMetrics {
    float toolRailWidth = 33.0F;
    float paneGap = 4.0F;
    float documentToolbarHeight = 28.0F;
};

struct EditorAnimationPaneSurfaceDesc {
    dgui::DguiRect contentRect{};
    EditorAnimationWorkspaceModel model{};
    EditorAnimationWorkspaceFonts fonts{};
    EditorAnimationWorkspaceStyle style{};
    EditorSurfaceAvailability availability{};
    EditorAnimationPaneSurfaceMetrics metrics{};
    ui_runtime::UiLayoutScale uiScale;
    bool interactionEnabled = true;
};

[[nodiscard]] auto IsValidEditorAnimationWorkspaceView(EditorAnimationWorkspaceView view) noexcept
    -> bool;
[[nodiscard]] auto IsValidEditorAnimationWorkspaceTool(EditorAnimationWorkspaceTool tool) noexcept
    -> bool;
[[nodiscard]] auto
IsValidEditorAnimationTransportState(EditorAnimationTransportState state) noexcept -> bool;
[[nodiscard]] auto ValidateEditorAnimationWorkspaceModel(const EditorAnimationWorkspaceModel& model)
    -> Result<void>;
[[nodiscard]] auto DrawEditorAnimationContextBar(dgui::DguiCanvas& canvas,
                                                 const dgui::DguiContext& dguiContext,
                                                 const EditorAnimationPaneSurfaceDesc& desc)
    -> Result<EditorAnimationWorkspaceResult>;
[[nodiscard]] auto DrawEditorAnimationToolboxPane(dgui::DguiCanvas& canvas,
                                                  dgui::DguiCanvas& foregroundCanvas,
                                                  const dgui::DguiContext& dguiContext,
                                                  const EditorAnimationPaneSurfaceDesc& desc)
    -> Result<EditorAnimationWorkspaceResult>;
[[nodiscard]] auto DrawEditorAnimationRigPreviewPane(dgui::DguiCanvas& canvas,
                                                     const dgui::DguiContext& dguiContext,
                                                     const EditorAnimationPaneSurfaceDesc& desc)
    -> Result<EditorAnimationWorkspaceResult>;
[[nodiscard]] auto DrawEditorAnimationTrackListPane(dgui::DguiCanvas& canvas,
                                                    const dgui::DguiContext& dguiContext,
                                                    const EditorAnimationPaneSurfaceDesc& desc)
    -> Result<EditorAnimationWorkspaceResult>;
[[nodiscard]] auto DrawEditorAnimationTimelinePane(dgui::DguiCanvas& canvas,
                                                   const dgui::DguiContext& dguiContext,
                                                   const EditorAnimationPaneSurfaceDesc& desc)
    -> Result<EditorAnimationWorkspaceResult>;
[[nodiscard]] auto DrawEditorAnimationCurveEditorPane(dgui::DguiCanvas& canvas,
                                                      const dgui::DguiContext& dguiContext,
                                                      const EditorAnimationPaneSurfaceDesc& desc)
    -> Result<EditorAnimationWorkspaceResult>;
[[nodiscard]] auto DrawEditorAnimationKeyInspectorPane(dgui::DguiCanvas& canvas,
                                                       const dgui::DguiContext& dguiContext,
                                                       const EditorAnimationPaneSurfaceDesc& desc)
    -> Result<EditorAnimationWorkspaceResult>;
[[nodiscard]] auto DrawEditorAnimationWorkspace(dgui::DguiCanvas& canvas,
                                                dgui::DguiCanvas& foregroundCanvas,
                                                const dgui::DguiContext& dguiContext,
                                                const EditorAnimationWorkspaceDesc& desc)
    -> Result<EditorAnimationWorkspaceResult>;

} // namespace duct::editor
