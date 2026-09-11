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

namespace duct::editor::project_manager {

inline constexpr char kSettingsModalId[] = "Settings##pm_visual_settings_modal";
inline constexpr char kNewProjectModalId[] = "New Project##pm_visual_new_project_modal";
inline constexpr char kSaveTemplateModalId[] = "Save as Template##pm_visual_save_template_modal";
inline constexpr char kConfirmationModalId[] = "Confirm##pm_visual_confirmation_modal";
inline constexpr char kStartupErrorModalId[] = "Project Error##pm_visual_startup_error_modal";
inline constexpr char kOperationFeedbackModalId[] =
    "Project Manager Feedback##pm_operation_feedback_modal";
inline constexpr float kChromeLogoSize = 48.0F;
inline constexpr float kChromeWordmarkWidth = 112.0F;
inline constexpr float kChromeWordmarkHeight = 20.0F;
inline constexpr float kChromeBrandInset = 6.0F;
inline constexpr float kChromeButtonWidth = 46.0F;

struct DrawContext {
    const dgui::Context* dgui = nullptr;
    dgui::Frame* frame = nullptr;
    mutable dgui::Canvas canvas{};
    SurfaceColors colors{};
    SurfaceFonts fonts{};
    ui_runtime::LayoutScale uiScale;
};

[[nodiscard]] inline auto Scaled(const DrawContext& context, float value) noexcept -> float {
    return value * context.uiScale.Value();
}

[[nodiscard]] inline auto Scaled(const CanvasContext& context, float value) noexcept -> float {
    return value * context.uiScale.Value();
}

[[nodiscard]] inline auto ScaleLayout(SurfaceLayout layout, ui_runtime::LayoutScale scale) noexcept
    -> SurfaceLayout {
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

[[nodiscard]] inline auto ScaleLayout(TemplateToolbarLayout layout,
                                      ui_runtime::LayoutScale scale) noexcept
    -> TemplateToolbarLayout {
    layout.allFilter = ScaleRect(layout.allFilter, scale);
    layout.builtInFilter = ScaleRect(layout.builtInFilter, scale);
    layout.customFilter = ScaleRect(layout.customFilter, scale);
    layout.search = ScaleRect(layout.search, scale);
    return layout;
}

[[nodiscard]] inline auto ScaleLayout(SettingsModalLayout layout,
                                      ui_runtime::LayoutScale scale) noexcept
    -> SettingsModalLayout {
    layout.modal = ScaleRect(layout.modal, scale);
    layout.header = ScaleRect(layout.header, scale);
    layout.content = ScaleRect(layout.content, scale);
    layout.footer = ScaleRect(layout.footer, scale);
    layout.contentPadding *= scale.Value();
    layout.controlWidth *= scale.Value();
    layout.rowHeight *= scale.Value();
    return layout;
}

[[nodiscard]] inline auto ScaleLayout(NewProjectModalLayout layout,
                                      ui_runtime::LayoutScale scale) noexcept
    -> NewProjectModalLayout {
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

[[nodiscard]] inline auto ScaleLayout(SaveTemplateModalLayout layout,
                                      ui_runtime::LayoutScale scale) noexcept
    -> SaveTemplateModalLayout {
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

[[nodiscard]] inline auto ScaleLayout(ConfirmationModalLayout layout,
                                      ui_runtime::LayoutScale scale) noexcept
    -> ConfirmationModalLayout {
    layout.modal = ScaleRect(layout.modal, scale);
    layout.header = ScaleRect(layout.header, scale);
    layout.content = ScaleRect(layout.content, scale);
    layout.footer = ScaleRect(layout.footer, scale);
    return layout;
}

[[nodiscard]] inline auto ScaleLayout(FeedbackModalLayout layout,
                                      ui_runtime::LayoutScale scale) noexcept
    -> FeedbackModalLayout {
    layout.modal = ScaleRect(layout.modal, scale);
    layout.header = ScaleRect(layout.header, scale);
    layout.content = ScaleRect(layout.content, scale);
    layout.footer = ScaleRect(layout.footer, scale);
    layout.summary = ScaleRect(layout.summary, scale);
    layout.detail = ScaleRect(layout.detail, scale);
    return layout;
}

[[nodiscard]] inline auto ScaleLayout(TemplateDetailActionsLayout layout,
                                      ui_runtime::LayoutScale scale) noexcept
    -> TemplateDetailActionsLayout {
    layout.create = ScaleRect(layout.create, scale);
    layout.openFolder = ScaleRect(layout.openFolder, scale);
    layout.deleteTemplate = ScaleRect(layout.deleteTemplate, scale);
    layout.compatibleEngineY *= scale.Value();
    return layout;
}

[[nodiscard]] auto Controls(const DrawContext& context) noexcept -> CanvasContext;
[[nodiscard]] auto MakeDrawContext(dgui::Frame& frame, const SurfaceFonts& fonts)
    -> Result<DrawContext>;
[[nodiscard]] auto BindCurrentWindow(const DrawContext& parent) -> Result<DrawContext>;
[[nodiscard]] auto Min(const dgui::Vec2& origin, const Rect& rect) noexcept -> dgui::Vec2;
[[nodiscard]] auto Max(const dgui::Vec2& origin, const Rect& rect) noexcept -> dgui::Vec2;
[[nodiscard]] auto TextSize(const ui_theme::FontBinding& font, std::string_view text) noexcept
    -> dgui::Vec2;
[[nodiscard]] auto Text(dgui::Canvas& canvas, const ui_theme::FontBinding& font,
                        const dgui::Vec2& pos, dgui::Color color, std::string_view text)
    -> Result<void>;
[[nodiscard]] auto ClippedText(dgui::Canvas& canvas, const ui_theme::FontBinding& font,
                               const dgui::Vec2& pos, dgui::Color color, std::string_view text,
                               const dgui::Vec2& clipMin, const dgui::Vec2& clipMax)
    -> Result<void>;

[[nodiscard]] auto OpenPopup(const DrawContext& context, std::string_view id) -> Result<void>;
[[nodiscard]] auto CloseCurrentPopup(const DrawContext& context) -> Result<void>;
[[nodiscard]] auto IsPopupOpen(const DrawContext& context, std::string_view id) -> Result<bool>;
[[nodiscard]] auto SetCanvasCursor(const DrawContext& context, dgui::Vec2 position) -> Result<void>;
[[nodiscard]] auto SetCanvasWindowPlacement(const DrawContext& context, dgui::Vec2 position,
                                            dgui::Vec2 size) -> Result<void>;
[[nodiscard]] auto AddCanvasDummy(const DrawContext& context, dgui::Vec2 size) -> Result<void>;

template <typename Scope> void CloseDguiScope(Scope& scope, Result<void>& result) {
    auto ended = scope.End();
    if (result.IsOk() && ended.IsErr()) {
        result = Result<void>::Err(std::move(ended).TakeError());
    }
}

[[nodiscard]] auto ValidateChromeDesc(const ChromeDesc& desc, dgui::Vec2 windowSize)
    -> Result<void>;
void CloseDguiScope(dgui::PopupScope& scope, Result<void>& result);
[[nodiscard]] auto EscapePressed(const DrawContext& context) -> Result<dgui::KeyPressResult>;
[[nodiscard]] auto Icon(const DrawContext& context, ui_theme::EditorIconRole role,
                        const dgui::Vec2& min, const dgui::Vec2& max, dgui::Color tint)
    -> Result<void>;
[[nodiscard]] auto DrawStructuredModalShell(const DrawContext& context, const char* closeStableId,
                                            std::string_view title, const dgui::Vec2& min,
                                            const dgui::Vec2& max, const dgui::Vec2& headerMax,
                                            const dgui::Vec2& footerMin,
                                            float headerDividerOffsetY = 0.0F)
    -> Result<editor_widgets::StructuredModalResult>;
[[nodiscard]] auto ActionButton(const DrawContext& context, const char* id, std::string_view label,
                                ui_theme::EditorIconRole role, const dgui::Vec2& min,
                                const dgui::Vec2& max, editor_widgets::ActionSemantics semantics,
                                ButtonContentLayout contentLayout = ButtonContentLayout::Centered,
                                bool drawIcon = true) -> Result<bool>;
[[nodiscard]] auto TextAction(const DrawContext& context, const char* id, std::string_view label,
                              const dgui::Vec2& min, const dgui::Vec2& max,
                              editor_widgets::ActionSemantics semantics, bool enabled = true)
    -> Result<bool>;

void CopyPreviewBuffer(char* destination, std::size_t capacity, std::string_view source);
[[nodiscard]] auto DrawEmptyState(const DrawContext& context, std::string_view title,
                                  std::string_view detailLine1, std::string_view detailLine2,
                                  const dgui::Vec2& min, const dgui::Vec2& max) -> Result<void>;
void OpenNewProjectModal(const ContentView& content, SurfaceState& state, int templateIndex);
void OpenSaveTemplateModal(const ContentView& content, SurfaceState& state, int sourceProjectIndex);
void OpenConfirmationModal(SurfaceState& state, Confirmation confirmation, int index);
void ClearConfirmation(SurfaceState& state);
[[nodiscard]] auto IsBlank(std::string_view value) noexcept -> bool;
[[nodiscard]] auto HasInvalidProjectNameCharacter(std::string_view value) noexcept -> bool;
[[nodiscard]] auto ContainsAsciiCaseInsensitive(std::string_view text,
                                                std::string_view query) noexcept -> bool;
[[nodiscard]] auto TemplateMatches(const TemplateView& item, int filter,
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

[[nodiscard]] auto DrawSettingsSectionHeader(const DrawContext& context, std::string_view label,
                                             const dgui::Vec2& min, float width) -> Result<void>;
[[nodiscard]] auto DrawSettingsRowLabel(const DrawContext& context, std::string_view label,
                                        const dgui::Vec2& min, const dgui::Vec2& max,
                                        float controlLeft) -> Result<void>;
[[nodiscard]] auto DrawSettingsSelect(const DrawContext& context, const char* id,
                                      std::span<const char* const> items, int& selectedIndex,
                                      const dgui::Vec2& min, const dgui::Vec2& max) -> Result<void>;
[[nodiscard]] auto DrawProjectLocationControl(const DrawContext& context, const char* id,
                                              std::string& value, const dgui::Vec2& min,
                                              const dgui::Vec2& max) -> Result<PathFieldResult>;
[[nodiscard]] auto DrawNewProjectInput(const DrawContext& context, const char* id, char* buffer,
                                       std::size_t bufferSize, const dgui::Vec2& min,
                                       const dgui::Vec2& max) -> Result<void>;
[[nodiscard]] auto DrawPreviewMultilineInput(const DrawContext& context, const char* id,
                                             char* buffer, std::size_t bufferSize,
                                             const dgui::Vec2& min, const dgui::Vec2& max)
    -> Result<void>;
[[nodiscard]] auto DrawTemplateContentToggle(const DrawContext& context, const char* id,
                                             std::string_view label, bool& value, bool required,
                                             const dgui::Vec2& min, const dgui::Vec2& max)
    -> Result<void>;
[[nodiscard]] auto DrawSettingsToggle(const DrawContext& context, const char* id, bool& value,
                                      const dgui::Vec2& min, const dgui::Vec2& max) -> Result<void>;

[[nodiscard]] auto DrawSettingsModal(const DrawContext& context, const dgui::Vec2& origin,
                                     const dgui::Vec2& canvasSize, SurfaceState& state,
                                     SurfaceResult& surfaceResult) -> Result<void>;
[[nodiscard]] auto DrawNewProjectModal(const DrawContext& context, const dgui::Vec2& origin,
                                       const dgui::Vec2& canvasSize, const ContentView& content,
                                       SurfaceState& state, SurfaceResult& surfaceResult)
    -> Result<void>;
[[nodiscard]] auto DrawSaveTemplateModal(const DrawContext& context, const dgui::Vec2& origin,
                                         const dgui::Vec2& canvasSize, const ContentView& content,
                                         SurfaceState& state, SurfaceResult& surfaceResult)
    -> Result<void>;
[[nodiscard]] auto DrawConfirmationModal(const DrawContext& context, const dgui::Vec2& origin,
                                         const dgui::Vec2& canvasSize, const ContentView& content,
                                         SurfaceState& state, SurfaceResult& surfaceResult)
    -> Result<void>;
[[nodiscard]] auto DrawFeedbackModal(const DrawContext& context, const dgui::Vec2& origin,
                                     const dgui::Vec2& canvasSize, OperationFeedbackView feedback,
                                     bool startup, SurfaceState& state,
                                     SurfaceResult& surfaceResult) -> Result<void>;
[[nodiscard]] auto ComposeNavigation(const DrawContext& context, const dgui::Vec2& origin,
                                     const SurfaceLayout& layout, SurfaceState& state)
    -> Result<void>;
[[nodiscard]] auto ComposeProjectToolbar(const DrawContext& context, const dgui::Vec2& origin,
                                         const SurfaceLayout& layout, const ContentView& content,
                                         SurfaceState& state, SurfaceResult& surfaceResult)
    -> Result<void>;
[[nodiscard]] auto ComposeTemplateToolbar(const DrawContext& context, const dgui::Vec2& origin,
                                          const SurfaceLayout& layout, SurfaceState& state)
    -> Result<void>;
[[nodiscard]] auto DrawProjectList(const DrawContext& context, const dgui::Vec2& origin,
                                   const SurfaceLayout& layout, const ContentView& content,
                                   std::span<const std::size_t> visible, SurfaceState& state)
    -> Result<void>;
[[nodiscard]] auto DrawDetailPanel(const DrawContext& context, const dgui::Vec2& origin,
                                   const SurfaceLayout& layout, const ContentView& content,
                                   SurfaceState& state, SurfaceResult& surfaceResult)
    -> Result<void>;
[[nodiscard]] auto DrawTemplates(const DrawContext& context, const dgui::Vec2& origin,
                                 const SurfaceLayout& layout, const ContentView& content,
                                 SurfaceState& state, SurfaceResult& surfaceResult) -> Result<void>;
[[nodiscard]] auto ComposeStatusBar(const DrawContext& context, const dgui::Vec2& origin,
                                    const SurfaceLayout& layout, const SummaryView& summary,
                                    const CapabilityView& capabilities, const SurfaceState& state,
                                    SurfaceResult& surfaceResult) -> Result<void>;

} // namespace duct::editor::project_manager
