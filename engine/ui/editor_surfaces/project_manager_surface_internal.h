#pragma once
#include "engine/ui/ui_runtime/ui_scale_environment.h"

// Private translation-unit seam for the Project Manager surface. Product adapters must consume
// DrawProjectManagerSurface instead of including this header.

#include "engine/ui/editor_surfaces/project_manager_surface.h"

#include "engine/ui/editor_surfaces/project_manager_surface_controls.h"
#include "engine/ui/editor_surfaces/project_manager_surface_layout.h"
#include "engine/ui/editor_surfaces/project_manager_surface_style.h"

#include "engine/ui/dgui/dgui_canvas.h"
#include "engine/ui/dgui/dgui_controls.h"
#include "engine/ui/editor_widgets/duct_structured_modal.h"

#include <algorithm>
#include <cstddef>
#include <span>
#include <string_view>
#include <utility>
#include <vector>

namespace duct::editor::detail {

using TagTone = ProjectManagerTagTone;
using ButtonContentLayout = ProjectManagerButtonContentLayout;
using ButtonIconTone = ProjectManagerButtonIconTone;

inline constexpr char kSettingsModalId[] = "Settings##pm_visual_settings_modal";
inline constexpr char kNewProjectModalId[] = "New Project##pm_visual_new_project_modal";
inline constexpr char kSaveTemplateModalId[] = "Save as Template##pm_visual_save_template_modal";
inline constexpr char kConfirmationModalId[] = "Confirm##pm_visual_confirmation_modal";
inline constexpr char kStartupErrorModalId[] = "Project Error##pm_visual_startup_error_modal";
inline constexpr char kOperationFeedbackModalId[] =
    "Project Manager Feedback##pm_operation_feedback_modal";
inline constexpr float kProjectManagerChromeLogoSize = 48.0F;
inline constexpr float kProjectManagerChromeWordmarkWidth = 112.0F;
inline constexpr float kProjectManagerChromeWordmarkHeight = 20.0F;
inline constexpr float kProjectManagerChromeBrandInset = 6.0F;
inline constexpr float kProjectManagerChromeButtonWidth = 46.0F;

struct DrawContext {
    const dgui::DguiContext* dgui = nullptr;
    dgui::DguiFrame* frame = nullptr;
    mutable dgui::DguiCanvas canvas{};
    ProjectManagerSurfaceColors colors{};
    ProjectManagerSurfaceFonts fonts{};
    ui_runtime::UiLayoutScale uiScale;
};

[[nodiscard]] inline auto Scaled(const DrawContext& context, float value) noexcept -> float {
    return value * context.uiScale.Value();
}

[[nodiscard]] inline auto Scaled(const ProjectManagerCanvasContext& context, float value) noexcept
    -> float {
    return value * context.uiScale.Value();
}

[[nodiscard]] inline auto ScaleRect(ProjectManagerRect rect,
                                    ui_runtime::UiLayoutScale scale) noexcept
    -> ProjectManagerRect {
    return ScaleProjectManagerRect(rect, scale);
}

[[nodiscard]] inline auto ScaleLayout(ProjectManagerSurfaceLayout layout,
                                      ui_runtime::UiLayoutScale scale) noexcept
    -> ProjectManagerSurfaceLayout {
    layout.navigation = ScaleRect(layout.navigation, scale);
    layout.toolbar = ScaleRect(layout.toolbar, scale);
    layout.projectList = ScaleRect(layout.projectList, scale);
    layout.detailPanel = ScaleRect(layout.detailPanel, scale);
    layout.statusBar = ScaleRect(layout.statusBar, scale);
    layout.outerMargin *= scale.Value();
    layout.panelGap *= scale.Value();
    layout.projectRowHeight *= scale.Value();
    layout.projectRowGap *= scale.Value();
    layout.thumbnailSize *= scale.Value();
    return layout;
}

[[nodiscard]] inline auto ScaleLayout(ProjectManagerTemplateToolbarLayout layout,
                                      ui_runtime::UiLayoutScale scale) noexcept
    -> ProjectManagerTemplateToolbarLayout {
    layout.allFilter = ScaleRect(layout.allFilter, scale);
    layout.builtInFilter = ScaleRect(layout.builtInFilter, scale);
    layout.customFilter = ScaleRect(layout.customFilter, scale);
    layout.search = ScaleRect(layout.search, scale);
    return layout;
}

[[nodiscard]] inline auto ScaleLayout(ProjectManagerSettingsModalLayout layout,
                                      ui_runtime::UiLayoutScale scale) noexcept
    -> ProjectManagerSettingsModalLayout {
    layout.modal = ScaleRect(layout.modal, scale);
    layout.header = ScaleRect(layout.header, scale);
    layout.content = ScaleRect(layout.content, scale);
    layout.footer = ScaleRect(layout.footer, scale);
    layout.contentPadding *= scale.Value();
    layout.controlWidth *= scale.Value();
    layout.rowHeight *= scale.Value();
    return layout;
}

[[nodiscard]] inline auto ScaleLayout(ProjectManagerNewProjectModalLayout layout,
                                      ui_runtime::UiLayoutScale scale) noexcept
    -> ProjectManagerNewProjectModalLayout {
    layout.modal = ScaleRect(layout.modal, scale);
    layout.header = ScaleRect(layout.header, scale);
    layout.content = ScaleRect(layout.content, scale);
    layout.footer = ScaleRect(layout.footer, scale);
    layout.leftColumn = ScaleRect(layout.leftColumn, scale);
    layout.rightColumn = ScaleRect(layout.rightColumn, scale);
    layout.dividerX *= scale.Value();
    layout.contentPadding *= scale.Value();
    return layout;
}

[[nodiscard]] inline auto ScaleLayout(ProjectManagerSaveTemplateModalLayout layout,
                                      ui_runtime::UiLayoutScale scale) noexcept
    -> ProjectManagerSaveTemplateModalLayout {
    layout.modal = ScaleRect(layout.modal, scale);
    layout.header = ScaleRect(layout.header, scale);
    layout.content = ScaleRect(layout.content, scale);
    layout.footer = ScaleRect(layout.footer, scale);
    layout.leftColumn = ScaleRect(layout.leftColumn, scale);
    layout.rightColumn = ScaleRect(layout.rightColumn, scale);
    layout.dividerX *= scale.Value();
    layout.contentPadding *= scale.Value();
    return layout;
}

[[nodiscard]] inline auto ScaleLayout(ProjectManagerConfirmationModalLayout layout,
                                      ui_runtime::UiLayoutScale scale) noexcept
    -> ProjectManagerConfirmationModalLayout {
    layout.modal = ScaleRect(layout.modal, scale);
    layout.header = ScaleRect(layout.header, scale);
    layout.content = ScaleRect(layout.content, scale);
    layout.footer = ScaleRect(layout.footer, scale);
    return layout;
}

[[nodiscard]] inline auto ScaleLayout(ProjectManagerStartupErrorModalLayout layout,
                                      ui_runtime::UiLayoutScale scale) noexcept
    -> ProjectManagerStartupErrorModalLayout {
    layout.modal = ScaleRect(layout.modal, scale);
    layout.header = ScaleRect(layout.header, scale);
    layout.content = ScaleRect(layout.content, scale);
    layout.footer = ScaleRect(layout.footer, scale);
    layout.summary = ScaleRect(layout.summary, scale);
    layout.detail = ScaleRect(layout.detail, scale);
    return layout;
}

[[nodiscard]] inline auto ScaleLayout(ProjectManagerTemplateDetailActionsLayout layout,
                                      ui_runtime::UiLayoutScale scale) noexcept
    -> ProjectManagerTemplateDetailActionsLayout {
    layout.create = ScaleRect(layout.create, scale);
    layout.openFolder = ScaleRect(layout.openFolder, scale);
    layout.deleteTemplate = ScaleRect(layout.deleteTemplate, scale);
    layout.compatibleEngineY *= scale.Value();
    return layout;
}

[[nodiscard]] auto Controls(const DrawContext& context) noexcept -> ProjectManagerCanvasContext;
[[nodiscard]] auto MakeDrawContext(dgui::DguiFrame& frame, const ProjectManagerSurfaceFonts& fonts)
    -> Result<DrawContext>;
[[nodiscard]] auto BindDrawContextToCurrentWindow(const DrawContext& parent) -> Result<DrawContext>;
[[nodiscard]] auto Min(const dgui::DguiVec2& origin, const ProjectManagerRect& rect) noexcept
    -> dgui::DguiVec2;
[[nodiscard]] auto Max(const dgui::DguiVec2& origin, const ProjectManagerRect& rect) noexcept
    -> dgui::DguiVec2;
[[nodiscard]] auto TextSize(const ui_theme::UiFontBinding& font, std::string_view text) noexcept
    -> dgui::DguiVec2;
void Text(dgui::DguiCanvas& canvas, const ui_theme::UiFontBinding& font, const dgui::DguiVec2& pos,
          dgui::DguiColor color, std::string_view text) noexcept;
void ClippedText(dgui::DguiCanvas& canvas, const ui_theme::UiFontBinding& font,
                 const dgui::DguiVec2& pos, dgui::DguiColor color, std::string_view text,
                 const dgui::DguiVec2& clipMin, const dgui::DguiVec2& clipMax) noexcept;

[[nodiscard]] auto OpenPopup(const DrawContext& context, std::string_view id) -> Result<void>;
[[nodiscard]] auto CloseCurrentPopup(const DrawContext& context) -> Result<void>;
[[nodiscard]] auto IsPopupOpen(const DrawContext& context, std::string_view id) -> Result<bool>;
[[nodiscard]] auto SetCanvasCursor(const DrawContext& context, dgui::DguiVec2 position)
    -> Result<void>;
[[nodiscard]] auto SetCanvasWindowPlacement(const DrawContext& context, dgui::DguiVec2 position,
                                            dgui::DguiVec2 size) -> Result<void>;
[[nodiscard]] auto AddCanvasDummy(const DrawContext& context, dgui::DguiVec2 size) -> Result<void>;

template <typename Scope> void CloseDguiScope(Scope& scope, Result<void>& result) {
    auto ended = scope.End();
    if (result.IsOk() && ended.IsErr()) {
        result = Result<void>::Err(std::move(ended).TakeError());
    }
}

[[nodiscard]] auto ValidateChromeDesc(const ProjectManagerChromeDesc& desc,
                                      dgui::DguiVec2 windowSize) -> Result<void>;
void CloseDguiScope(dgui::DguiPopupScope& scope, Result<void>& result);
[[nodiscard]] auto EscapePressed(const DrawContext& context) -> Result<dgui::DguiKeyPressResult>;
[[nodiscard]] auto Icon(const DrawContext& context, ui_theme::EditorIconRole role,
                        const dgui::DguiVec2& min, const dgui::DguiVec2& max, dgui::DguiColor tint)
    -> Result<void>;
[[nodiscard]] auto
DrawStructuredModalShell(const DrawContext& context, const char* closeStableId,
                         std::string_view title, const dgui::DguiVec2& min,
                         const dgui::DguiVec2& max, const dgui::DguiVec2& headerMax,
                         const dgui::DguiVec2& footerMin, float headerDividerOffsetY = 0.0F)
    -> Result<editor_widgets::DuctStructuredModalResult>;
[[nodiscard]] auto ActionButton(const DrawContext& context, const char* id, std::string_view label,
                                ui_theme::EditorIconRole role, const dgui::DguiVec2& min,
                                const dgui::DguiVec2& max,
                                editor_widgets::DuctActionSemantics semantics,
                                ButtonContentLayout contentLayout = ButtonContentLayout::Centered,
                                bool drawIcon = true) -> Result<bool>;
[[nodiscard]] auto TextAction(const DrawContext& context, const char* id, std::string_view label,
                              const dgui::DguiVec2& min, const dgui::DguiVec2& max,
                              editor_widgets::DuctActionSemantics semantics, bool enabled = true)
    -> Result<bool>;

void CopyPreviewBuffer(char* destination, std::size_t capacity, std::string_view source);
void DrawEmptyState(const DrawContext& context, std::string_view title,
                    std::string_view detailLine1, std::string_view detailLine2,
                    const dgui::DguiVec2& min, const dgui::DguiVec2& max) noexcept;
void OpenNewProjectModal(const ProjectManagerContentView& content,
                         ProjectManagerSurfaceState& state, int templateIndex);
void OpenSaveTemplateModal(const ProjectManagerContentView& content,
                           ProjectManagerSurfaceState& state, int sourceProjectIndex);
void OpenConfirmationModal(ProjectManagerSurfaceState& state,
                           ProjectManagerConfirmation confirmation, int index);
void ClearConfirmation(ProjectManagerSurfaceState& state);
[[nodiscard]] auto IsBlank(std::string_view value) noexcept -> bool;
[[nodiscard]] auto HasInvalidProjectNameCharacter(std::string_view value) noexcept -> bool;
[[nodiscard]] auto ContainsAsciiCaseInsensitive(std::string_view text,
                                                std::string_view query) noexcept -> bool;
[[nodiscard]] auto TemplateMatches(const ProjectManagerTemplateView& item, int filter,
                                   std::string_view query) noexcept -> bool;

template <typename View>
[[nodiscard]] auto SelectNames(std::span<const View> items) -> std::vector<const char*> {
    std::vector<const char*> names;
    names.reserve(items.size());
    for (const auto& item : items) {
        names.push_back(item.name.data());
    }
    return names;
}

void DrawSettingsSectionHeader(const DrawContext& context, std::string_view label,
                               const dgui::DguiVec2& min, float width);
void DrawSettingsRowLabel(const DrawContext& context, std::string_view label,
                          const dgui::DguiVec2& min, const dgui::DguiVec2& max, float controlLeft);
[[nodiscard]] auto DrawSettingsSelect(const DrawContext& context, const char* id,
                                      std::span<const char* const> items, int& selectedIndex,
                                      const dgui::DguiVec2& min, const dgui::DguiVec2& max)
    -> Result<void>;
[[nodiscard]] auto DrawProjectLocationControl(const DrawContext& context, const char* id,
                                              std::string& value, const dgui::DguiVec2& min,
                                              const dgui::DguiVec2& max)
    -> Result<ProjectManagerPathFieldResult>;
[[nodiscard]] auto DrawNewProjectInput(const DrawContext& context, const char* id, char* buffer,
                                       std::size_t bufferSize, const dgui::DguiVec2& min,
                                       const dgui::DguiVec2& max) -> Result<void>;
[[nodiscard]] auto DrawPreviewMultilineInput(const DrawContext& context, const char* id,
                                             char* buffer, std::size_t bufferSize,
                                             const dgui::DguiVec2& min, const dgui::DguiVec2& max)
    -> Result<void>;
[[nodiscard]] auto DrawTemplateContentToggle(const DrawContext& context, const char* id,
                                             std::string_view label, bool& value, bool required,
                                             const dgui::DguiVec2& min, const dgui::DguiVec2& max)
    -> Result<void>;
[[nodiscard]] auto DrawSettingsToggle(const DrawContext& context, const char* id, bool& value,
                                      const dgui::DguiVec2& min, const dgui::DguiVec2& max)
    -> Result<void>;

[[nodiscard]] auto DrawSettingsModal(const DrawContext& context, const dgui::DguiVec2& origin,
                                     const dgui::DguiVec2& canvasSize,
                                     ProjectManagerSurfaceState& state,
                                     ProjectManagerSurfaceResult& surfaceResult) -> Result<void>;
[[nodiscard]] auto DrawNewProjectModal(const DrawContext& context, const dgui::DguiVec2& origin,
                                       const dgui::DguiVec2& canvasSize,
                                       const ProjectManagerContentView& content,
                                       ProjectManagerSurfaceState& state,
                                       ProjectManagerSurfaceResult& surfaceResult) -> Result<void>;
[[nodiscard]] auto
DrawSaveTemplateModal(const DrawContext& context, const dgui::DguiVec2& origin,
                      const dgui::DguiVec2& canvasSize, const ProjectManagerContentView& content,
                      ProjectManagerSurfaceState& state, ProjectManagerSurfaceResult& surfaceResult)
    -> Result<void>;
[[nodiscard]] auto
DrawConfirmationModal(const DrawContext& context, const dgui::DguiVec2& origin,
                      const dgui::DguiVec2& canvasSize, const ProjectManagerContentView& content,
                      ProjectManagerSurfaceState& state, ProjectManagerSurfaceResult& surfaceResult)
    -> Result<void>;
[[nodiscard]] auto DrawFeedbackModal(const DrawContext& context, const dgui::DguiVec2& origin,
                                     const dgui::DguiVec2& canvasSize,
                                     ProjectManagerOperationFeedbackView feedback, bool startup,
                                     ProjectManagerSurfaceState& state,
                                     ProjectManagerSurfaceResult& surfaceResult) -> Result<void>;
[[nodiscard]] auto DrawNavigation(const DrawContext& context, const dgui::DguiVec2& origin,
                                  const ProjectManagerSurfaceLayout& layout,
                                  ProjectManagerSurfaceState& state) -> Result<void>;
[[nodiscard]] auto DrawProjectToolbar(const DrawContext& context, const dgui::DguiVec2& origin,
                                      const ProjectManagerSurfaceLayout& layout,
                                      const ProjectManagerContentView& content,
                                      ProjectManagerSurfaceState& state,
                                      ProjectManagerSurfaceResult& surfaceResult) -> Result<void>;
[[nodiscard]] auto DrawTemplateToolbar(const DrawContext& context, const dgui::DguiVec2& origin,
                                       const ProjectManagerSurfaceLayout& layout,
                                       ProjectManagerSurfaceState& state) -> Result<void>;
[[nodiscard]] auto DrawProjectList(const DrawContext& context, const dgui::DguiVec2& origin,
                                   const ProjectManagerSurfaceLayout& layout,
                                   const ProjectManagerContentView& content,
                                   std::span<const std::size_t> visible,
                                   ProjectManagerSurfaceState& state) -> Result<void>;
[[nodiscard]] auto DrawDetailPanel(const DrawContext& context, const dgui::DguiVec2& origin,
                                   const ProjectManagerSurfaceLayout& layout,
                                   const ProjectManagerContentView& content,
                                   ProjectManagerSurfaceState& state,
                                   ProjectManagerSurfaceResult& surfaceResult) -> Result<void>;
[[nodiscard]] auto DrawTemplates(const DrawContext& context, const dgui::DguiVec2& origin,
                                 const ProjectManagerSurfaceLayout& layout,
                                 const ProjectManagerContentView& content,
                                 ProjectManagerSurfaceState& state,
                                 ProjectManagerSurfaceResult& surfaceResult) -> Result<void>;
[[nodiscard]] auto DrawStatusBar(const DrawContext& context, const dgui::DguiVec2& origin,
                                 const ProjectManagerSurfaceLayout& layout,
                                 const ProjectManagerSummaryView& summary,
                                 const ProjectManagerCapabilityView& capabilities,
                                 const ProjectManagerSurfaceState& state,
                                 ProjectManagerSurfaceResult& surfaceResult) -> Result<void>;

} // namespace duct::editor::detail
