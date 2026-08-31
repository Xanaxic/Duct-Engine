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

enum class EditorMaterialWorkspaceView : std::uint8_t {
    Graph,
    Preview,
};

enum class EditorMaterialWorkspaceTool : std::uint8_t {
    Select,
    Connect,
    Parameter,
    Texture,
    Math,
    Comment,
};

inline constexpr std::size_t kEditorMaterialWorkspaceToolCount = 6;

enum class EditorMaterialWorkspaceOption : std::uint8_t {
    LivePreview,
    TwoSided,
};

struct EditorMaterialNodeModel {
    std::string_view stableId{};
    std::string_view title{};
    std::string_view subtitle{};
    std::string_view status{};
    std::string_view type{};
    std::string_view preview{};
    std::span<const std::string_view> detailLines{};
};

struct EditorMaterialNodeCategoryModel {
    std::string_view label{};
    std::string_view count{};
};

struct EditorMaterialParameterModel {
    std::string_view label{};
    std::string_view value{};
};

struct EditorMaterialWorkspaceModel {
    std::string_view materialName{};
    std::string_view toolbarStatus{};
    std::string_view compileStatus{};
    std::string_view graphStats{};
    std::string_view domain{};
    std::string_view blendMode{};
    EditorMaterialWorkspaceView view = EditorMaterialWorkspaceView::Graph;
    EditorMaterialWorkspaceTool tool = EditorMaterialWorkspaceTool::Select;
    std::string_view selectedNodeId{};
    std::span<const EditorMaterialNodeCategoryModel> nodeCategories{};
    std::span<const EditorMaterialNodeModel> nodes{};
    std::span<const EditorMaterialParameterModel> parameters{};
    bool livePreview = true;
    bool twoSided = false;
};

struct EditorMaterialWorkspaceLayout {
    dgui::DguiRect contextToolbar{};
    dgui::DguiRect toolRail{};
    dgui::DguiRect contextDeck{};
    dgui::DguiRect viewport{};
    dgui::DguiRect viewportToolbar{};
    dgui::DguiRect parameters{};
    dgui::DguiRect inspector{};
};

struct EditorMaterialWorkspaceFonts {
    ui_theme::UiFontBinding panelTitle{};
    ui_theme::UiFontBinding body{};
    ui_theme::UiFontBinding annotation{};
};

struct EditorMaterialWorkspaceStyle {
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
    dgui::DguiColor accentBorder = 0;
    dgui::DguiColor surfaceSelected = 0;
    dgui::DguiColor shadow = 0;
    dgui::DguiColor success = 0;
    dgui::DguiColor warning = 0;
    dgui::DguiColor graphCanvas = 0;
    dgui::DguiColor graphLink = 0;
    dgui::DguiColor graphPin = 0;
    dgui::DguiColor previewShadow = 0;
    dgui::DguiColor previewSphereOuter = 0;
    dgui::DguiColor previewSphereMid = 0;
    dgui::DguiColor previewSphereInner = 0;
    dgui::DguiColor previewSphereHighlight = 0;
};

struct EditorMaterialWorkspaceDesc {
    EditorMaterialWorkspaceLayout layout{};
    EditorMaterialWorkspaceModel model{};
    EditorMaterialWorkspaceFonts fonts{};
    EditorMaterialWorkspaceStyle style{};
    EditorSurfaceAvailability availability{};
    ui_runtime::UiLayoutScale uiScale;
    bool interactionEnabled = true;
};

struct EditorSetMaterialWorkspaceViewIntent {
    EditorMaterialWorkspaceView view = EditorMaterialWorkspaceView::Graph;
};

struct EditorSetMaterialWorkspaceToolIntent {
    EditorMaterialWorkspaceTool tool = EditorMaterialWorkspaceTool::Select;
};

struct EditorSelectMaterialNodeIntent {
    std::string stableId;
};

struct EditorSetMaterialWorkspaceOptionIntent {
    EditorMaterialWorkspaceOption option = EditorMaterialWorkspaceOption::LivePreview;
    bool enabled = false;
};

using EditorMaterialWorkspaceIntent =
    std::variant<EditorSetMaterialWorkspaceViewIntent, EditorSetMaterialWorkspaceToolIntent,
                 EditorSelectMaterialNodeIntent, EditorSetMaterialWorkspaceOptionIntent>;

struct EditorMaterialWorkspaceResult {
    std::vector<EditorMaterialWorkspaceIntent> intents;
};

struct EditorMaterialPaneSurfaceMetrics {
    float toolRailWidth = 33.0F;
    float paneGap = 4.0F;
    float documentToolbarHeight = 28.0F;
};

struct EditorMaterialPaneSurfaceDesc {
    dgui::DguiRect contentRect{};
    EditorMaterialWorkspaceModel model{};
    EditorMaterialWorkspaceFonts fonts{};
    EditorMaterialWorkspaceStyle style{};
    EditorSurfaceAvailability availability{};
    EditorMaterialPaneSurfaceMetrics metrics{};
    ui_runtime::UiLayoutScale uiScale;
    bool interactionEnabled = true;
};

[[nodiscard]] auto IsValidEditorMaterialWorkspaceView(EditorMaterialWorkspaceView view) noexcept
    -> bool;
[[nodiscard]] auto IsValidEditorMaterialWorkspaceTool(EditorMaterialWorkspaceTool tool) noexcept
    -> bool;
[[nodiscard]] auto ValidateEditorMaterialWorkspaceModel(const EditorMaterialWorkspaceModel& model)
    -> Result<void>;
[[nodiscard]] auto DrawEditorMaterialContextBar(dgui::DguiCanvas& canvas,
                                                const dgui::DguiContext& dguiContext,
                                                const EditorMaterialPaneSurfaceDesc& desc)
    -> Result<EditorMaterialWorkspaceResult>;
[[nodiscard]] auto DrawEditorMaterialToolboxPane(dgui::DguiCanvas& canvas,
                                                 dgui::DguiCanvas& foregroundCanvas,
                                                 const dgui::DguiContext& dguiContext,
                                                 const EditorMaterialPaneSurfaceDesc& desc)
    -> Result<EditorMaterialWorkspaceResult>;
[[nodiscard]] auto DrawEditorMaterialGraphPane(dgui::DguiCanvas& canvas,
                                               const dgui::DguiContext& dguiContext,
                                               const EditorMaterialPaneSurfaceDesc& desc)
    -> Result<EditorMaterialWorkspaceResult>;
[[nodiscard]] auto DrawEditorMaterialPreviewPane(dgui::DguiCanvas& canvas,
                                                 const dgui::DguiContext& dguiContext,
                                                 const EditorMaterialPaneSurfaceDesc& desc)
    -> Result<EditorMaterialWorkspaceResult>;
[[nodiscard]] auto DrawEditorMaterialParametersPane(dgui::DguiCanvas& canvas,
                                                    const dgui::DguiContext& dguiContext,
                                                    const EditorMaterialPaneSurfaceDesc& desc)
    -> Result<EditorMaterialWorkspaceResult>;
[[nodiscard]] auto DrawEditorMaterialNodeInspectorPane(dgui::DguiCanvas& canvas,
                                                       const dgui::DguiContext& dguiContext,
                                                       const EditorMaterialPaneSurfaceDesc& desc)
    -> Result<EditorMaterialWorkspaceResult>;
[[nodiscard]] auto DrawEditorMaterialWorkspace(dgui::DguiCanvas& canvas,
                                               dgui::DguiCanvas& foregroundCanvas,
                                               const dgui::DguiContext& dguiContext,
                                               const EditorMaterialWorkspaceDesc& desc)
    -> Result<EditorMaterialWorkspaceResult>;

} // namespace duct::editor
