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

enum class MaterialWorkspaceView : std::uint8_t {
    Graph,
    Preview,
};

enum class MaterialWorkspaceTool : std::uint8_t {
    Select,
    Connect,
    Parameter,
    Texture,
    Math,
    Comment,
};

inline constexpr std::size_t kMaterialWorkspaceToolCount = 6;

enum class MaterialWorkspaceOption : std::uint8_t {
    LivePreview,
    TwoSided,
};

struct MaterialNodeModel {
    std::string_view stableId{};
    std::string_view title{};
    std::string_view subtitle{};
    std::string_view status{};
    std::string_view type{};
    std::string_view preview{};
    std::span<const std::string_view> detailLines{};
};

struct MaterialNodeCategoryModel {
    std::string_view label{};
    std::string_view count{};
};

struct MaterialParameterModel {
    std::string_view label{};
    std::string_view value{};
};

struct MaterialWorkspaceModel {
    std::string_view materialName{};
    std::string_view toolbarStatus{};
    std::string_view compileStatus{};
    std::string_view graphStats{};
    std::string_view domain{};
    std::string_view blendMode{};
    MaterialWorkspaceView view = MaterialWorkspaceView::Graph;
    MaterialWorkspaceTool tool = MaterialWorkspaceTool::Select;
    std::string_view selectedNodeId{};
    std::span<const MaterialNodeCategoryModel> nodeCategories{};
    std::span<const MaterialNodeModel> nodes{};
    std::span<const MaterialParameterModel> parameters{};
    bool livePreview = true;
    bool twoSided = false;
};

struct MaterialWorkspaceLayout {
    dgui::Rect contextToolbar{};
    dgui::Rect toolRail{};
    dgui::Rect contextDeck{};
    dgui::Rect viewport{};
    dgui::Rect viewportToolbar{};
    dgui::Rect parameters{};
    dgui::Rect inspector{};
};

struct MaterialWorkspaceFonts {
    ui_theme::UiFontBinding panelTitle{};
    ui_theme::UiFontBinding body{};
    ui_theme::UiFontBinding annotation{};
};

struct MaterialWorkspaceStyle {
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

struct MaterialWorkspaceDesc {
    MaterialWorkspaceLayout layout{};
    MaterialWorkspaceModel model{};
    MaterialWorkspaceFonts fonts{};
    MaterialWorkspaceStyle style{};
    SurfaceAvailability availability{};
    ui_runtime::UiLayoutScale uiScale;
    bool interactionEnabled = true;
};

struct SetMaterialWorkspaceViewIntent {
    MaterialWorkspaceView view = MaterialWorkspaceView::Graph;
};

struct SetMaterialWorkspaceToolIntent {
    MaterialWorkspaceTool tool = MaterialWorkspaceTool::Select;
};

struct SelectMaterialNodeIntent {
    std::string stableId;
};

struct SetMaterialWorkspaceOptionIntent {
    MaterialWorkspaceOption option = MaterialWorkspaceOption::LivePreview;
    bool enabled = false;
};

using MaterialWorkspaceIntent =
    std::variant<SetMaterialWorkspaceViewIntent, SetMaterialWorkspaceToolIntent,
                 SelectMaterialNodeIntent, SetMaterialWorkspaceOptionIntent>;

struct MaterialWorkspaceResult {
    std::vector<MaterialWorkspaceIntent> intents;
};

struct MaterialPaneSurfaceMetrics {
    float toolRailWidth = 33.0F;
    float paneGap = 4.0F;
    float documentToolbarHeight = 28.0F;
};

struct MaterialPaneSurfaceDesc {
    dgui::Rect contentRect{};
    MaterialWorkspaceModel model{};
    MaterialWorkspaceFonts fonts{};
    MaterialWorkspaceStyle style{};
    SurfaceAvailability availability{};
    MaterialPaneSurfaceMetrics metrics{};
    ui_runtime::UiLayoutScale uiScale;
    bool interactionEnabled = true;
};

[[nodiscard]] auto IsValidMaterialWorkspaceView(MaterialWorkspaceView view) noexcept
    -> bool;
[[nodiscard]] auto IsValidMaterialWorkspaceTool(MaterialWorkspaceTool tool) noexcept
    -> bool;
[[nodiscard]] auto ValidateMaterialWorkspaceModel(const MaterialWorkspaceModel& model)
    -> Result<void>;
[[nodiscard]] auto DrawMaterialContextBar(dgui::Canvas& canvas,
                                                const dgui::Context& dguiContext,
                                                const MaterialPaneSurfaceDesc& desc)
    -> Result<MaterialWorkspaceResult>;
[[nodiscard]] auto DrawMaterialToolboxPane(dgui::Canvas& canvas,
                                                 dgui::Canvas& foregroundCanvas,
                                                 const dgui::Context& dguiContext,
                                                 const MaterialPaneSurfaceDesc& desc)
    -> Result<MaterialWorkspaceResult>;
[[nodiscard]] auto DrawMaterialGraphPane(dgui::Canvas& canvas,
                                               const dgui::Context& dguiContext,
                                               const MaterialPaneSurfaceDesc& desc)
    -> Result<MaterialWorkspaceResult>;
[[nodiscard]] auto DrawMaterialPreviewPane(dgui::Canvas& canvas,
                                                 const dgui::Context& dguiContext,
                                                 const MaterialPaneSurfaceDesc& desc)
    -> Result<MaterialWorkspaceResult>;
[[nodiscard]] auto DrawMaterialParametersPane(dgui::Canvas& canvas,
                                                    const dgui::Context& dguiContext,
                                                    const MaterialPaneSurfaceDesc& desc)
    -> Result<MaterialWorkspaceResult>;
[[nodiscard]] auto DrawMaterialNodeInspectorPane(dgui::Canvas& canvas,
                                                       const dgui::Context& dguiContext,
                                                       const MaterialPaneSurfaceDesc& desc)
    -> Result<MaterialWorkspaceResult>;
[[nodiscard]] auto DrawMaterialWorkspace(dgui::Canvas& canvas,
                                               dgui::Canvas& foregroundCanvas,
                                               const dgui::Context& dguiContext,
                                               const MaterialWorkspaceDesc& desc)
    -> Result<MaterialWorkspaceResult>;

} // namespace duct::editor
