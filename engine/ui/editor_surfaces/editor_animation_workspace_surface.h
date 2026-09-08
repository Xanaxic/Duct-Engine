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

enum class AnimationWorkspaceView : std::uint8_t {
    DopeSheet,
    CurveEditor,
};

enum class AnimationWorkspaceTool : std::uint8_t {
    Select,
    Move,
    Rotate,
    Scale,
    Key,
    Curve,
};

inline constexpr std::size_t kAnimationWorkspaceToolCount = 6;

enum class AnimationTransportState : std::uint8_t {
    Stopped,
    Playing,
    Paused,
};

enum class AnimationTransportAction : std::uint8_t {
    Play,
    Pause,
    Stop,
};

enum class AnimationWorkspaceOption : std::uint8_t {
    AutoKey,
    FrameSnap,
};

struct AnimationTrackModel {
    std::string_view stableId{};
    std::string_view label{};
    std::string_view type{};
    std::span<const std::uint32_t> keyframes{};
};

struct AnimationWorkspaceModel {
    std::string_view clipName{};
    std::string_view rigName{};
    std::string_view interpolation{};
    AnimationWorkspaceView view = AnimationWorkspaceView::DopeSheet;
    AnimationWorkspaceTool tool = AnimationWorkspaceTool::Select;
    AnimationTransportState transport = AnimationTransportState::Stopped;
    std::uint32_t framesPerSecond = 30;
    std::uint32_t firstFrame = 0;
    std::uint32_t lastFrame = 0;
    std::uint32_t currentFrame = 0;
    std::string_view selectedTrackId{};
    std::span<const AnimationTrackModel> tracks{};
    bool autoKey = true;
    bool frameSnap = true;
};

struct AnimationWorkspaceLayout {
    dgui::Rect contextToolbar{};
    dgui::Rect toolRail{};
    dgui::Rect contextDeck{};
    dgui::Rect viewport{};
    dgui::Rect viewportToolbar{};
    dgui::Rect tracks{};
    dgui::Rect inspector{};
};

struct AnimationWorkspaceFonts {
    ui_theme::UiFontBinding panelTitle{};
    ui_theme::UiFontBinding body{};
    ui_theme::UiFontBinding annotation{};
};

struct AnimationWorkspaceStyle {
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

struct AnimationWorkspaceDesc {
    AnimationWorkspaceLayout layout{};
    AnimationWorkspaceModel model{};
    AnimationWorkspaceFonts fonts{};
    AnimationWorkspaceStyle style{};
    SurfaceAvailability availability{};
    ui_runtime::UiLayoutScale uiScale;
    bool interactionEnabled = true;
};

struct SetAnimationWorkspaceViewIntent {
    AnimationWorkspaceView view = AnimationWorkspaceView::DopeSheet;
};

struct SetAnimationWorkspaceToolIntent {
    AnimationWorkspaceTool tool = AnimationWorkspaceTool::Select;
};

struct SelectAnimationTrackIntent {
    std::string stableId;
};

struct SelectAnimationKeyIntent {
    std::string trackId;
    std::uint32_t frame = 0;
};

struct RequestAnimationTransportIntent {
    AnimationTransportAction action = AnimationTransportAction::Play;
};

struct SetAnimationWorkspaceOptionIntent {
    AnimationWorkspaceOption option = AnimationWorkspaceOption::AutoKey;
    bool enabled = false;
};

using AnimationWorkspaceIntent =
    std::variant<SetAnimationWorkspaceViewIntent, SetAnimationWorkspaceToolIntent,
                 SelectAnimationTrackIntent, SelectAnimationKeyIntent,
                 RequestAnimationTransportIntent, SetAnimationWorkspaceOptionIntent>;

struct AnimationWorkspaceResult {
    std::vector<AnimationWorkspaceIntent> intents;
};

struct AnimationPaneSurfaceMetrics {
    float toolRailWidth = 33.0F;
    float paneGap = 4.0F;
    float documentToolbarHeight = 28.0F;
};

struct AnimationPaneSurfaceDesc {
    dgui::Rect contentRect{};
    AnimationWorkspaceModel model{};
    AnimationWorkspaceFonts fonts{};
    AnimationWorkspaceStyle style{};
    SurfaceAvailability availability{};
    AnimationPaneSurfaceMetrics metrics{};
    ui_runtime::UiLayoutScale uiScale;
    bool interactionEnabled = true;
};

[[nodiscard]] auto IsValidAnimationWorkspaceView(AnimationWorkspaceView view) noexcept
    -> bool;
[[nodiscard]] auto IsValidAnimationWorkspaceTool(AnimationWorkspaceTool tool) noexcept
    -> bool;
[[nodiscard]] auto
IsValidAnimationTransportState(AnimationTransportState state) noexcept -> bool;
[[nodiscard]] auto ValidateAnimationWorkspaceModel(const AnimationWorkspaceModel& model)
    -> Result<void>;
[[nodiscard]] auto DrawAnimationContextBar(dgui::Canvas& canvas,
                                                 const dgui::Context& dguiContext,
                                                 const AnimationPaneSurfaceDesc& desc)
    -> Result<AnimationWorkspaceResult>;
[[nodiscard]] auto DrawAnimationToolboxPane(dgui::Canvas& canvas,
                                                  dgui::Canvas& foregroundCanvas,
                                                  const dgui::Context& dguiContext,
                                                  const AnimationPaneSurfaceDesc& desc)
    -> Result<AnimationWorkspaceResult>;
[[nodiscard]] auto DrawAnimationRigPreviewPane(dgui::Canvas& canvas,
                                                     const dgui::Context& dguiContext,
                                                     const AnimationPaneSurfaceDesc& desc)
    -> Result<AnimationWorkspaceResult>;
[[nodiscard]] auto DrawAnimationTrackListPane(dgui::Canvas& canvas,
                                                    const dgui::Context& dguiContext,
                                                    const AnimationPaneSurfaceDesc& desc)
    -> Result<AnimationWorkspaceResult>;
[[nodiscard]] auto DrawAnimationTimelinePane(dgui::Canvas& canvas,
                                                   const dgui::Context& dguiContext,
                                                   const AnimationPaneSurfaceDesc& desc)
    -> Result<AnimationWorkspaceResult>;
[[nodiscard]] auto DrawAnimationCurveEditorPane(dgui::Canvas& canvas,
                                                      const dgui::Context& dguiContext,
                                                      const AnimationPaneSurfaceDesc& desc)
    -> Result<AnimationWorkspaceResult>;
[[nodiscard]] auto DrawAnimationKeyInspectorPane(dgui::Canvas& canvas,
                                                       const dgui::Context& dguiContext,
                                                       const AnimationPaneSurfaceDesc& desc)
    -> Result<AnimationWorkspaceResult>;
[[nodiscard]] auto DrawAnimationWorkspace(dgui::Canvas& canvas,
                                                dgui::Canvas& foregroundCanvas,
                                                const dgui::Context& dguiContext,
                                                const AnimationWorkspaceDesc& desc)
    -> Result<AnimationWorkspaceResult>;

} // namespace duct::editor
