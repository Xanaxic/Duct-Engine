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

namespace duct::editor::material {

enum class WorkspaceView : std::uint8_t {
    Graph,
    Preview,
};

enum class WorkspaceTool : std::uint8_t {
    Select,
    Connect,
    Parameter,
    Texture,
    Math,
    Comment,
};

inline constexpr std::size_t kWorkspaceToolCount = 6;

enum class WorkspaceOption : std::uint8_t {
    LivePreview,
    TwoSided,
};

struct NodeModel {
    std::string_view stableId{};
    std::string_view title{};
    std::string_view subtitle{};
    std::string_view status{};
    std::string_view type{};
    std::string_view preview{};
    std::span<const std::string_view> detailLines{};
};

struct NodeCategoryModel {
    std::string_view label{};
    std::string_view count{};
};

struct ParameterModel {
    std::string_view label{};
    std::string_view value{};
};

struct WorkspaceModel {
    std::string_view materialName{};
    std::string_view toolbarStatus{};
    std::string_view compileStatus{};
    std::string_view graphStats{};
    std::string_view domain{};
    std::string_view blendMode{};
    WorkspaceView view = WorkspaceView::Graph;
    WorkspaceTool tool = WorkspaceTool::Select;
    std::string_view selectedNodeId{};
    std::span<const NodeCategoryModel> nodeCategories{};
    std::span<const NodeModel> nodes{};
    std::span<const ParameterModel> parameters{};
    bool livePreview = true;
    bool twoSided = false;
};

struct WorkspaceLayout {
    dgui::Rect contextToolbar{};
    dgui::Rect toolRail{};
    dgui::Rect contextDeck{};
    dgui::Rect viewport{};
    dgui::Rect viewportToolbar{};
    dgui::Rect parameters{};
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
    dgui::Color accentBorder = 0;
    dgui::Color surfaceSelected = 0;
    dgui::Color shadow = 0;
    dgui::Color success = 0;
    dgui::Color warning = 0;
    dgui::Color graphCanvas = 0;
    dgui::Color graphLink = 0;
    dgui::Color graphPin = 0;
    dgui::Color previewShadow = 0;
    dgui::Color previewSphereOuter = 0;
    dgui::Color previewSphereMid = 0;
    dgui::Color previewSphereInner = 0;
    dgui::Color previewSphereHighlight = 0;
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
    WorkspaceView view = WorkspaceView::Graph;
};

struct SetWorkspaceToolIntent {
    WorkspaceTool tool = WorkspaceTool::Select;
};

struct SelectNodeIntent {
    std::string stableId;
};

struct SetWorkspaceOptionIntent {
    WorkspaceOption option = WorkspaceOption::LivePreview;
    bool enabled = false;
};

using WorkspaceIntent = std::variant<SetWorkspaceViewIntent, SetWorkspaceToolIntent,
                                     SelectNodeIntent, SetWorkspaceOptionIntent>;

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
[[nodiscard]] auto ValidateWorkspaceModel(const WorkspaceModel& model) -> Result<void>;
[[nodiscard]] auto DrawContextBar(dgui::Canvas& canvas, const dgui::Context& dguiContext,
                                  const PaneSurfaceDesc& desc) -> Result<WorkspaceResult>;
[[nodiscard]] auto DrawToolboxPane(dgui::Canvas& canvas, dgui::Canvas& foregroundCanvas,
                                   const dgui::Context& dguiContext, const PaneSurfaceDesc& desc)
    -> Result<WorkspaceResult>;
[[nodiscard]] auto DrawGraphPane(dgui::Canvas& canvas, const dgui::Context& dguiContext,
                                 const PaneSurfaceDesc& desc) -> Result<WorkspaceResult>;
[[nodiscard]] auto DrawPreviewPane(dgui::Canvas& canvas, const dgui::Context& dguiContext,
                                   const PaneSurfaceDesc& desc) -> Result<WorkspaceResult>;
[[nodiscard]] auto DrawParametersPane(dgui::Canvas& canvas, const dgui::Context& dguiContext,
                                      const PaneSurfaceDesc& desc) -> Result<WorkspaceResult>;
[[nodiscard]] auto DrawNodeInspectorPane(dgui::Canvas& canvas, const dgui::Context& dguiContext,
                                         const PaneSurfaceDesc& desc) -> Result<WorkspaceResult>;
[[nodiscard]] auto DrawWorkspace(dgui::Canvas& canvas, dgui::Canvas& foregroundCanvas,
                                 const dgui::Context& dguiContext, const WorkspaceDesc& desc)
    -> Result<WorkspaceResult>;

} // namespace duct::editor::material
