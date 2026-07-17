#include "engine/ui/editor_surfaces/project_manager_surface.h"

#include "engine/ui/editor_surfaces/project_list_projection_internal.h"
#include "engine/ui/editor_surfaces/project_manager_surface_actions_internal.h"
#include "engine/ui/editor_surfaces/project_manager_surface_controls.h"
#include "engine/ui/editor_surfaces/project_manager_surface_layout.h"
#include "engine/ui/editor_surfaces/project_manager_surface_style.h"

#include "engine/core/error/error_code.h"
#include "engine/ui/dgui/dgui_canvas.h"
#include "engine/ui/dgui/dgui_controls.h"
#include "engine/ui/ui_runtime/ui_icon_registry.h"
#include "engine/ui/ui_theme/generated/editor_icon_roles.generated.h"
#include "engine/ui/ui_theme/ui_theme.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <cfloat>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <iterator>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace duct::editor {

namespace {

using TagTone = ProjectManagerTagTone;
using ButtonTone = ProjectManagerButtonTone;
using ButtonContentLayout = ProjectManagerButtonContentLayout;
using ButtonIconTone = ProjectManagerButtonIconTone;

constexpr char kSettingsModalId[] = "Settings##pm_visual_settings_modal";
constexpr char kNewProjectModalId[] = "New Project##pm_visual_new_project_modal";
constexpr char kSaveTemplateModalId[] = "Save as Template##pm_visual_save_template_modal";
constexpr char kConfirmationModalId[] = "Confirm##pm_visual_confirmation_modal";
constexpr char kStartupErrorModalId[] = "Project Error##pm_visual_startup_error_modal";
constexpr char kOperationFeedbackModalId[] =
    "Project Manager Feedback##pm_operation_feedback_modal";
constexpr float kProjectManagerChromeLogoSize = 48.0F;
constexpr float kProjectManagerChromeWordmarkWidth = 112.0F;
constexpr float kProjectManagerChromeWordmarkHeight = 20.0F;
constexpr float kProjectManagerChromeBrandInset = 6.0F;
constexpr float kProjectManagerChromeButtonWidth = 46.0F;
constexpr float kProjectManagerChromeIconSize = 20.0F;

struct DrawContext {
    const dgui::DguiContext* dgui = nullptr;
    mutable dgui::DguiCanvas canvas{};
    ProjectManagerSurfaceColors colors{};
    ProjectManagerSurfaceFonts fonts{};
};

[[nodiscard]] auto Controls(const DrawContext& context) noexcept -> ProjectManagerCanvasContext {
    return ProjectManagerCanvasContext{
        .dgui = context.dgui,
        .canvas = context.canvas,
        .icons = *context.dgui->Ui()->icons,
        .colors = context.colors,
        .fonts = context.fonts,
    };
}

[[nodiscard]] auto MakeDrawContext(dgui::DguiFrame& frame, const ProjectManagerSurfaceFonts& fonts)
    -> Result<DrawContext> {
    const dgui::DguiContext& context = frame.Context();
    if (!dgui::HasActiveWindow(context)) {
        return Result<DrawContext>::Err(ErrorCode::InvalidData,
                                        "ProjectManager surface requires a DGUI window",
                                        duct::ErrorSubsystem::Editor);
    }
    if (context.Ui() == nullptr || context.Ui()->icons == nullptr ||
        !context.Ui()->icons->IsInitialized()) {
        return Result<DrawContext>::Err(ErrorCode::InvalidData,
                                        "ProjectManager surface requires icon registry",
                                        duct::ErrorSubsystem::Editor);
    }

    auto colors = ResolveProjectManagerSurfaceColors(*context.Ui()->theme);
    if (colors.IsErr()) {
        return Result<DrawContext>::Err(std::move(colors).TakeError());
    }

    if (!fonts.heading.handle.IsValid() || !fonts.ui.handle.IsValid() ||
        !fonts.small.handle.IsValid() || fonts.heading.sizePx <= 0.0F || fonts.ui.sizePx <= 0.0F ||
        fonts.small.sizePx <= 0.0F) {
        return Result<DrawContext>::Err(ErrorCode::InvalidData,
                                        "ProjectManager surface runtime is incomplete",
                                        duct::ErrorSubsystem::Editor);
    }

    auto canvas = dgui::DguiCanvas::Create(frame);
    if (canvas.IsErr()) {
        return Result<DrawContext>::Err(std::move(canvas).TakeError());
    }

    return Result<DrawContext>::Ok(DrawContext{
        .dgui = &context,
        .canvas = std::move(canvas).Unwrap(),
        .colors = colors.Unwrap(),
        .fonts = fonts,
    });
}

[[nodiscard]] auto Min(const dgui::DguiVec2& origin, const ProjectManagerRect& rect) noexcept
    -> dgui::DguiVec2 {
    return dgui::DguiVec2{origin.x + rect.x, origin.y + rect.y};
}

[[nodiscard]] auto Max(const dgui::DguiVec2& origin, const ProjectManagerRect& rect) noexcept
    -> dgui::DguiVec2 {
    return dgui::DguiVec2{origin.x + rect.x + rect.width, origin.y + rect.y + rect.height};
}

[[nodiscard]] auto TextSize(const ui_theme::UiFontBinding& font, std::string_view text) noexcept
    -> dgui::DguiVec2 {
    auto measured = dgui::MeasureText(font, text);
    return measured.IsOk() ? measured.Unwrap() : dgui::DguiVec2{};
}

[[nodiscard]] auto SnapTextPosition(const dgui::DguiCanvas& canvas,
                                    const dgui::DguiVec2& pos) noexcept -> dgui::DguiVec2 {
    const float value = canvas.FramebufferScale();
    return dgui::DguiVec2{std::round(pos.x * value) / value, std::round(pos.y * value) / value};
}

auto Text(dgui::DguiCanvas& canvas, const ui_theme::UiFontBinding& font, const dgui::DguiVec2& pos,
          dgui::DguiColor color, std::string_view text) noexcept -> void {
    canvas.AddText(font, SnapTextPosition(canvas, pos), color, text).Unwrap();
}

auto ClippedText(dgui::DguiCanvas& canvas, const ui_theme::UiFontBinding& font,
                 const dgui::DguiVec2& pos, dgui::DguiColor color, std::string_view text,
                 const dgui::DguiVec2& clipMin, const dgui::DguiVec2& clipMax) noexcept -> void {
    canvas.AddTextClipped(font, SnapTextPosition(canvas, pos), color, text, clipMin, clipMax)
        .Unwrap();
}

[[nodiscard]] auto OpenPopup(const DrawContext& context, std::string_view id) -> Result<void> {
    auto opened = dgui::OpenPopup(*context.dgui, id);
    if (opened.IsErr()) {
        return Result<void>::Err(std::move(opened).TakeError());
    }
    return Result<void>::Ok();
}

[[nodiscard]] auto CloseCurrentPopup(const DrawContext& context) -> Result<void> {
    auto closed = dgui::CloseCurrentPopup(*context.dgui);
    if (closed.IsErr()) {
        return Result<void>::Err(std::move(closed).TakeError());
    }
    return Result<void>::Ok();
}

[[nodiscard]] auto IsPopupOpen(const DrawContext& context, std::string_view id) -> Result<bool> {
    auto open = dgui::IsPopupOpen(*context.dgui, id);
    if (open.IsErr()) {
        return Result<bool>::Err(std::move(open).TakeError());
    }
    return open;
}

[[nodiscard]] auto SetCanvasCursor(const DrawContext& context, dgui::DguiVec2 position)
    -> Result<void> {
    return dgui::SetCursorScreenPosition(*context.dgui, position);
}

[[nodiscard]] auto SetCanvasWindowPlacement(const DrawContext& context, dgui::DguiVec2 position,
                                            dgui::DguiVec2 size) -> Result<void> {
    auto placed = dgui::SetNextWindowPosition(*context.dgui, position);
    if (placed.IsErr()) {
        return placed;
    }
    return dgui::SetNextWindowSize(*context.dgui, size);
}

[[nodiscard]] auto AddCanvasDummy(const DrawContext& context, dgui::DguiVec2 size) -> Result<void> {
    return dgui::Dummy(*context.dgui, size);
}

template <typename Scope> void CloseDguiScope(Scope& scope, Result<void>& result) {
    auto ended = scope.End();
    if (result.IsOk() && ended.IsErr()) {
        result = Result<void>::Err(std::move(ended).TakeError());
    }
}

[[nodiscard]] auto ValidateChromeDesc(const ProjectManagerChromeDesc& desc,
                                      dgui::DguiVec2 windowSize) -> Result<void> {
    if (!std::isfinite(desc.height) || desc.height <= 0.0F || desc.height > windowSize.y) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "ProjectManager surface chrome height must fit the window",
                                 duct::ErrorSubsystem::Editor);
    }
    if (windowSize.x <= kProjectManagerChromeButtonWidth * 3.0F || windowSize.y <= desc.height) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "ProjectManager surface chrome requires a non-empty window",
                                 duct::ErrorSubsystem::Editor);
    }
    return Result<void>::Ok();
}

void CloseDguiScope(dgui::DguiPopupScope& scope, Result<void>& result) {
    if (!scope.IsActive()) {
        return;
    }
    auto ended = scope.End();
    if (result.IsOk() && ended.IsErr()) {
        result = Result<void>::Err(std::move(ended).TakeError());
    }
}

[[nodiscard]] auto EscapePressed(const DrawContext& context) -> Result<dgui::DguiKeyPressResult> {
    return dgui::KeyPressed(*context.dgui, dgui::DguiKey::Escape);
}

[[nodiscard]] auto Icon(const DrawContext& context, ui_theme::EditorIconRole role,
                        const dgui::DguiVec2& min, const dgui::DguiVec2& max, dgui::DguiColor tint)
    -> Result<void> {
    auto icon = context.dgui->Ui()->icons->Icon(role);
    if (icon.IsErr()) {
        return duct::PropagateError(std::move(icon).TakeError(), "ProjectManager surface icon");
    }
    const auto desc = icon.Unwrap();
    context.canvas
        .AddImage(desc.texture, min, max,
                  dgui::DguiUvRect{
                      .u0 = desc.uv.u0, .v0 = desc.uv.v0, .u1 = desc.uv.u1, .v1 = desc.uv.v1},
                  tint)
        .Unwrap();
    return Result<void>::Ok();
}

[[nodiscard]] auto DrawChromeButton(const DrawContext& context, const char* stableId,
                                    ui_theme::EditorIconRole icon, const dgui::DguiVec2& min,
                                    float height, dgui::DguiColor hoverColor) -> Result<bool> {
    const dgui::DguiVec2 max{min.x + kProjectManagerChromeButtonWidth, min.y + height};
    auto hit = context.canvas.HitTarget(dgui::DguiHitTargetDesc{
        .id = dgui::DguiId{.value = stableId},
        .rect = dgui::DguiRect{.min = min, .max = max},
    });
    if (hit.IsErr()) {
        return Result<bool>::Err(std::move(hit).TakeError());
    }
    const auto hitResult = hit.Unwrap();
    if (hitResult.hovered) {
        context.canvas.AddRectFilled(min, max, hoverColor).Unwrap();
    }
    const dgui::DguiVec2 iconMin{
        min.x + (kProjectManagerChromeButtonWidth - kProjectManagerChromeIconSize) * 0.5F,
        min.y + (height - kProjectManagerChromeIconSize) * 0.5F};
    auto drawn = Icon(context, icon, iconMin,
                      dgui::DguiVec2{iconMin.x + kProjectManagerChromeIconSize,
                                     iconMin.y + kProjectManagerChromeIconSize},
                      hitResult.hovered ? context.colors.text : context.colors.secondary);
    if (drawn.IsErr()) {
        return Result<bool>::Err(std::move(drawn).TakeError());
    }
    return Result<bool>::Ok(hitResult.pressed);
}

[[nodiscard]] auto Button(const DrawContext& context, const char* id, std::string_view label,
                          ui_theme::EditorIconRole role, const dgui::DguiVec2& min,
                          const dgui::DguiVec2& max, ButtonTone tone,
                          ButtonContentLayout contentLayout = ButtonContentLayout::Centered,
                          ButtonIconTone iconTone = ButtonIconTone::Inherit, bool drawIcon = true)
    -> Result<bool> {
    return DrawProjectManagerButton(Controls(context), ProjectManagerButtonDesc{
                                                           .stableId = id,
                                                           .label = label,
                                                           .iconRole = role,
                                                           .min = min,
                                                           .max = max,
                                                           .tone = tone,
                                                           .contentLayout = contentLayout,
                                                           .iconTone = iconTone,
                                                           .drawIcon = drawIcon,
                                                       });
}

[[nodiscard]] auto TextButton(const DrawContext& context, const char* id, std::string_view label,
                              const dgui::DguiVec2& min, const dgui::DguiVec2& max, ButtonTone tone,
                              bool enabled = true) -> Result<bool> {
    return DrawProjectManagerTextButton(Controls(context), ProjectManagerTextButtonDesc{
                                                               .stableId = id,
                                                               .label = label,
                                                               .min = min,
                                                               .max = max,
                                                               .tone = tone,
                                                               .enabled = enabled,
                                                           });
}

void CopyPreviewBuffer(char* destination, std::size_t capacity, std::string_view source) {
    if (capacity == 0) {
        return;
    }
    const std::size_t count = std::min(capacity - 1, source.size());
    std::copy_n(source.data(), count, destination);
    destination[count] = '\0';
}

void DrawEmptyState(const DrawContext& context, std::string_view title,
                    std::string_view detailLine1, std::string_view detailLine2,
                    const dgui::DguiVec2& min, const dgui::DguiVec2& max) noexcept {
    constexpr float kTitleToDetailGap = 12.0F;
    constexpr float kDetailLineGap = 4.0F;
    const dgui::DguiVec2 titleSize = TextSize(context.fonts.ui, title);
    const dgui::DguiVec2 detailLine1Size = TextSize(context.fonts.small, detailLine1);
    const dgui::DguiVec2 detailLine2Size =
        detailLine2.empty() ? dgui::DguiVec2{} : TextSize(context.fonts.small, detailLine2);
    const float detailHeight =
        detailLine1Size.y + (detailLine2.empty() ? 0.0F : kDetailLineGap + detailLine2Size.y);
    const float blockHeight = titleSize.y + kTitleToDetailGap + detailHeight;
    const float blockTop = min.y + (max.y - min.y - blockHeight) * 0.5F;

    Text(context.canvas, context.fonts.ui,
         dgui::DguiVec2{min.x + (max.x - min.x - titleSize.x) * 0.5F, blockTop},
         context.colors.text, title);
    const float detailTop = blockTop + titleSize.y + kTitleToDetailGap;
    Text(context.canvas, context.fonts.small,
         dgui::DguiVec2{min.x + (max.x - min.x - detailLine1Size.x) * 0.5F, detailTop},
         context.colors.secondary, detailLine1);
    if (!detailLine2.empty()) {
        Text(context.canvas, context.fonts.small,
             dgui::DguiVec2{min.x + (max.x - min.x - detailLine2Size.x) * 0.5F,
                            detailTop + detailLine1Size.y + kDetailLineGap},
             context.colors.secondary, detailLine2);
    }
}

void OpenNewProjectModal(const ProjectManagerContentView& content,
                         ProjectManagerSurfaceState& state, int templateIndex) {
    if (!state.newProjectInitialized) {
        state.newProjectLocation = state.settingsProjectLocation;
        state.newProjectInitialized = true;
    }
    state.newProjectTemplateIndex =
        std::clamp(templateIndex, 0, static_cast<int>(content.templates.size()) - 1);
    state.newProjectOpen = true;
}

void OpenSaveTemplateModal(const ProjectManagerContentView& content,
                           ProjectManagerSurfaceState& state, int sourceProjectIndex) {
    state.saveTemplateSourceProjectIndex =
        std::clamp(sourceProjectIndex, 0, static_cast<int>(content.projects.size()) - 1);
    const ProjectManagerProjectView& source =
        content.projects[static_cast<std::size_t>(state.saveTemplateSourceProjectIndex)];
    const std::string defaultName = std::string(source.name) + " Template";
    CopyPreviewBuffer(state.saveTemplateName, sizeof(state.saveTemplateName), defaultName);
    state.saveTemplateDescription[0] = '\0';
    state.saveTemplateIncludeContent = true;
    state.saveTemplateIncludeConfig = true;
    state.saveTemplateIncludeDefaultScene = true;
    state.saveTemplateOpen = true;
}

void OpenConfirmationModal(ProjectManagerSurfaceState& state,
                           ProjectManagerConfirmation confirmation, int index) {
    state.pendingConfirmation = confirmation;
    state.pendingConfirmationIndex = index;
    state.confirmationOpen = true;
}

void ClearConfirmation(ProjectManagerSurfaceState& state) {
    state.pendingConfirmation = ProjectManagerConfirmation::None;
    state.pendingConfirmationIndex = 0;
    state.confirmationOpen = false;
}

[[nodiscard]] auto IsBlank(std::string_view value) noexcept -> bool {
    return std::all_of(value.begin(), value.end(), [](char character) {
        return std::isspace(static_cast<unsigned char>(character)) != 0;
    });
}

[[nodiscard]] auto HasInvalidProjectNameCharacter(std::string_view value) noexcept -> bool {
    constexpr std::string_view kInvalidCharacters = R"(<>:"/\|?*)";
    return std::any_of(value.begin(), value.end(), [kInvalidCharacters](char character) {
        const auto code = static_cast<unsigned char>(character);
        return code < 32 || kInvalidCharacters.find(character) != std::string_view::npos;
    });
}

[[nodiscard]] auto ContainsAsciiCaseInsensitive(std::string_view text,
                                                std::string_view query) noexcept -> bool {
    if (query.empty()) {
        return true;
    }
    return std::search(text.begin(), text.end(), query.begin(), query.end(),
                       [](char left, char right) {
                           return std::tolower(static_cast<unsigned char>(left)) ==
                                  std::tolower(static_cast<unsigned char>(right));
                       }) != text.end();
}

[[nodiscard]] auto TemplateMatches(const ProjectManagerTemplateView& item, int filter,
                                   std::string_view query) noexcept -> bool {
    const bool sourceMatches =
        filter == 0 || (filter == 1 && item.source == ProjectManagerTemplateSource::BuiltIn) ||
        (filter == 2 && item.source == ProjectManagerTemplateSource::Custom);
    return sourceMatches && (ContainsAsciiCaseInsensitive(item.name, query) ||
                             ContainsAsciiCaseInsensitive(item.category, query));
}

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
                               const dgui::DguiVec2& min, float width) {
    DrawProjectManagerSectionHeader(Controls(context), label, min, width);
}

void DrawSettingsRowLabel(const DrawContext& context, std::string_view label,
                          const dgui::DguiVec2& min, const dgui::DguiVec2& max, float controlLeft) {
    DrawProjectManagerRowLabel(Controls(context), label, min, max, controlLeft);
}

[[nodiscard]] auto DrawSettingsSelect(const DrawContext& context, const char* id,
                                      std::span<const char* const> items, int& selectedIndex,
                                      const dgui::DguiVec2& min, const dgui::DguiVec2& max)
    -> Result<void> {
    return DrawProjectManagerSelect(Controls(context), id, items, selectedIndex, min, max);
}

[[nodiscard]] auto DrawProjectLocationControl(const DrawContext& context, const char* id,
                                              std::string& value, const dgui::DguiVec2& min,
                                              const dgui::DguiVec2& max)
    -> Result<ProjectManagerPathFieldResult> {
    return DrawProjectManagerPathField(Controls(context), id, value, min, max);
}

[[nodiscard]] auto DrawNewProjectInput(const DrawContext& context, const char* id, char* buffer,
                                       std::size_t bufferSize, const dgui::DguiVec2& min,
                                       const dgui::DguiVec2& max) -> Result<void> {
    return DrawProjectManagerTextField(Controls(context), id, buffer, bufferSize, min, max);
}

[[nodiscard]] auto DrawPreviewMultilineInput(const DrawContext& context, const char* id,
                                             char* buffer, std::size_t bufferSize,
                                             const dgui::DguiVec2& min, const dgui::DguiVec2& max)
    -> Result<void> {
    return DrawProjectManagerMultilineField(Controls(context), id, buffer, bufferSize, min, max);
}

auto DrawTemplateContentToggle(const DrawContext& context, const char* id, std::string_view label,
                               bool& value, bool required, const dgui::DguiVec2& min,
                               const dgui::DguiVec2& max) -> Result<void> {
    return DrawProjectManagerCheckboxRow(Controls(context), id, label, value, required, min, max);
}

auto DrawSettingsToggle(const DrawContext& context, const char* id, bool& value,
                        const dgui::DguiVec2& min, const dgui::DguiVec2& max) -> Result<void> {
    return DrawProjectManagerToggle(Controls(context), id, value, min, max);
}

[[nodiscard]] auto DrawSettingsModal(const DrawContext& context, const dgui::DguiVec2& origin,
                                     const dgui::DguiVec2& canvasSize,
                                     ProjectManagerSurfaceState& state,
                                     ProjectManagerSurfaceResult& surfaceResult) -> Result<void> {
    auto layoutResult = ResolveProjectManagerSettingsModalLayout(canvasSize.x, canvasSize.y);
    if (layoutResult.IsErr()) {
        return Result<void>::Err(std::move(layoutResult).TakeError());
    }
    const auto layout = layoutResult.Unwrap();
    const dgui::DguiVec2 modalPos{origin.x + layout.modal.x, origin.y + layout.modal.y};
    auto modalPlacement = SetCanvasWindowPlacement(
        context, modalPos, dgui::DguiVec2{layout.modal.width, layout.modal.height});
    if (modalPlacement.IsErr()) {
        return modalPlacement;
    }
    auto modalStyleResult =
        dgui::DguiStyleScope::Begin(*context.dgui, dgui::DguiStyleScopeDesc{
                                                       .preset = dgui::DguiStylePreset::ModalPopup,
                                                       .padding = dgui::DguiVec2{0.0F, 0.0F},
                                                       .firstColor = context.colors.modal,
                                                       .secondColor = context.colors.popupBorder,
                                                       .thirdColor = context.colors.dimOverlay,
                                                   });
    if (modalStyleResult.IsErr()) {
        return Result<void>::Err(std::move(modalStyleResult).TakeError());
    }
    auto modalStyle = std::move(modalStyleResult).Unwrap();
    if (state.settingsOpen) {
        auto opened = OpenPopup(context, kSettingsModalId);
        if (opened.IsErr()) {
            return opened;
        }
    }
    auto result = Result<void>::Ok();
    auto modalScopeResult =
        dgui::DguiPopupScope::BeginModal(*context.dgui, dgui::DguiPopupDesc{
                                                            .stableId = kSettingsModalId,
                                                            .noCollapse = true,
                                                            .autoResize = false,
                                                            .applyDefaultModalStyle = false,
                                                        });
    if (modalScopeResult.IsErr()) {
        return Result<void>::Err(std::move(modalScopeResult).TakeError());
    }
    auto modalScope = std::move(modalScopeResult).Unwrap();
    if (modalScope.IsVisible()) {
        const DrawContext& modalContext = context;

        const dgui::DguiVec2 min = context.canvas.WindowPosition();
        const dgui::DguiVec2 max{min.x + layout.modal.width, min.y + layout.modal.height};
        const dgui::DguiVec2 headerMax{max.x, min.y + layout.header.height};
        const dgui::DguiVec2 footerMin{min.x, max.y - layout.footer.height};

        const dgui::DguiVec2 titleSize = TextSize(context.fonts.heading, "Settings");
        auto header = DrawProjectManagerModalHeader(
            Controls(modalContext),
            ProjectManagerModalHeaderDesc{
                .closeStableId = "pm.settings.close_header",
                .title = "Settings",
                .min = min,
                .max = max,
                .headerMax = headerMax,
                .titlePos =
                    dgui::DguiVec2{min.x + 20.0F,
                                   min.y + (layout.header.height - titleSize.y) * 0.5F - 1.0F},
                .headerLineY = headerMax.y - 1.0F,
                .fillBody = false,
            });
        if (header.IsErr()) {
            return Result<void>::Err(std::move(header).TakeError());
        }
        auto escape = EscapePressed(context);
        if (escape.IsErr()) {
            return Result<void>::Err(std::move(escape).TakeError());
        }
        if (header.Unwrap().closeClicked || escape.Unwrap().pressed) {
            state.settingsOpen = false;
            auto closed = CloseCurrentPopup(context);
            if (closed.IsErr()) {
                return closed;
            }
        }

        const dgui::DguiVec2 contentMin{min.x, headerMax.y};
        auto cursor = SetCanvasCursor(context, contentMin);
        if (cursor.IsErr()) {
            return cursor;
        }
        auto childStyleResult = dgui::DguiStyleScope::Begin(
            *context.dgui, dgui::DguiStyleScopeDesc{
                               .preset = dgui::DguiStylePreset::ChildList,
                               .padding = dgui::DguiVec2{0.0F, 0.0F},
                               .firstColor = context.colors.modal,
                               .secondColor = context.colors.modalSidebar,
                               .thirdColor = context.colors.modalAccent,
                               .fourthColor = context.colors.modalAccentHover,
                           });
        if (childStyleResult.IsErr()) {
            return Result<void>::Err(std::move(childStyleResult).TakeError());
        }
        auto childStyle = std::move(childStyleResult).Unwrap();
        auto childScopeResult = dgui::DguiChildScope::Begin(
            *context.dgui, dgui::DguiChildDesc{
                               .stableId = "pm.settings.content",
                               .size = dgui::DguiVec2{layout.content.width, layout.content.height},
                               .border = false,
                           });
        if (childScopeResult.IsErr()) {
            return Result<void>::Err(std::move(childScopeResult).TakeError());
        }
        auto childScope = std::move(childScopeResult).Unwrap();
        if (childScope.IsVisible()) {

            const dgui::DguiVec2 childOrigin = context.canvas.WindowPosition();
            const float rowLeft = childOrigin.x + layout.contentPadding;
            const float rowRight =
                childOrigin.x + layout.content.width - layout.contentPadding - 10.0F;
            const float controlLeft = rowRight - layout.controlWidth;
            float y = childOrigin.y + 18.0F;

            constexpr float kSectionHeight = 34.0F;
            constexpr float kSectionGap = 14.0F;
            constexpr float kControlInsetY = 3.0F;
            const auto drawRowChrome = [&](std::string_view label) {
                const dgui::DguiVec2 rowMin{rowLeft, y};
                const dgui::DguiVec2 rowMax{rowRight, y + layout.rowHeight};
                DrawSettingsRowLabel(modalContext, label, rowMin, rowMax, controlLeft);
                return std::pair{dgui::DguiVec2{controlLeft, y + kControlInsetY},
                                 dgui::DguiVec2{rowRight, y + layout.rowHeight - kControlInsetY}};
            };

            constexpr std::array<const char*, 3> kLanguages{"System Default", "English",
                                                            "Chinese (Simplified)"};
            constexpr std::array<const char*, 6> kDisplayScales{"Auto (100%)", "100%", "125%",
                                                                "150%",        "175%", "200%"};
            constexpr std::array<const char*, 2> kStartupBehaviors{"Show Project Manager",
                                                                   "Open Last Project"};
            constexpr std::array<const char*, 2> kUpdateChannels{"Stable", "Preview"};

            DrawSettingsSectionHeader(modalContext, "General", dgui::DguiVec2{rowLeft, y},
                                      rowRight - rowLeft);
            y += kSectionHeight;
            auto languageRect = drawRowChrome("Language");
            auto language =
                DrawSettingsSelect(modalContext, "pm_settings_language", kLanguages,
                                   state.settingsLanguage, languageRect.first, languageRect.second);
            if (language.IsErr()) {
                result = Result<void>::Err(std::move(language).TakeError());
            }
            y += layout.rowHeight;
            auto scaleRect = drawRowChrome("Display Scale");
            auto scale =
                DrawSettingsSelect(modalContext, "pm_settings_scale", kDisplayScales,
                                   state.settingsDisplayScale, scaleRect.first, scaleRect.second);
            if (result.IsOk() && scale.IsErr()) {
                result = Result<void>::Err(std::move(scale).TakeError());
            }
            y += layout.rowHeight + kSectionGap;

            DrawSettingsSectionHeader(modalContext, "Projects", dgui::DguiVec2{rowLeft, y},
                                      rowRight - rowLeft);
            y += kSectionHeight;
            auto locationRect = drawRowChrome("Default Project Location");
            auto location = DrawProjectLocationControl(modalContext, "settings_project_location",
                                                       state.settingsProjectLocation,
                                                       locationRect.first, locationRect.second);
            if (result.IsOk() && location.IsErr()) {
                result = Result<void>::Err(std::move(location).TakeError());
            } else if (result.IsOk()) {
                detail::AppendProjectManagerBrowseIntent(
                    location.Unwrap(), ProjectManagerBrowseTarget::DefaultLocation, surfaceResult);
            }
            y += layout.rowHeight;
            auto startupRect = drawRowChrome("On Launch");
            auto startup = DrawSettingsSelect(modalContext, "pm_settings_startup",
                                              kStartupBehaviors, state.settingsStartupBehavior,
                                              startupRect.first, startupRect.second);
            if (result.IsOk() && startup.IsErr()) {
                result = Result<void>::Err(std::move(startup).TakeError());
            }
            y += layout.rowHeight + kSectionGap;

            DrawSettingsSectionHeader(modalContext, "Updates", dgui::DguiVec2{rowLeft, y},
                                      rowRight - rowLeft);
            y += kSectionHeight;
            auto automaticRect = drawRowChrome("Check Automatically");
            auto automatic = DrawSettingsToggle(modalContext, "pm.settings.check_automatically",
                                                state.settingsCheckUpdatesAutomatically,
                                                automaticRect.first, automaticRect.second);
            if (result.IsOk() && automatic.IsErr()) {
                result = Result<void>::Err(std::move(automatic).TakeError());
            }
            y += layout.rowHeight;
            auto channelRect = drawRowChrome("Update Channel");
            auto channel = DrawSettingsSelect(modalContext, "pm_settings_update_channel",
                                              kUpdateChannels, state.settingsUpdateChannel,
                                              channelRect.first, channelRect.second);
            if (result.IsOk() && channel.IsErr()) {
                result = Result<void>::Err(std::move(channel).TakeError());
            }
            y += layout.rowHeight + 18.0F;
            auto scrollCursor = SetCanvasCursor(context, dgui::DguiVec2{childOrigin.x, y});
            if (scrollCursor.IsErr()) {
                result = scrollCursor;
            } else {
                auto dummy = AddCanvasDummy(context, dgui::DguiVec2{1.0F, 1.0F});
                if (dummy.IsErr()) {
                    result = dummy;
                }
            }
        }
        CloseDguiScope(childScope, result);
        CloseDguiScope(childStyle, result);

        DrawProjectManagerModalFooter(Controls(modalContext), footerMin, max);
        const dgui::DguiVec2 closeButtonMax{max.x - 20.0F, max.y - 11.0F};
        const dgui::DguiVec2 closeButtonMin{closeButtonMax.x - 116.0F, closeButtonMax.y - 42.0F};
        auto closeButton = Button(modalContext, "pm_settings_close_footer", "Close",
                                  ui_theme::EditorIconRole::ChromeClose, closeButtonMin,
                                  closeButtonMax, ButtonTone::Secondary,
                                  ButtonContentLayout::Centered, ButtonIconTone::Inherit, false);
        if (result.IsOk() && closeButton.IsErr()) {
            result = Result<void>::Err(std::move(closeButton).TakeError());
        } else if (closeButton.IsOk() && closeButton.Unwrap()) {
            state.settingsOpen = false;
            auto closed = CloseCurrentPopup(context);
            if (closed.IsErr()) {
                result = closed;
            }
        }
    }
    CloseDguiScope(modalScope, result);
    CloseDguiScope(modalStyle, result);
    auto popupOpen = IsPopupOpen(context, kSettingsModalId);
    if (popupOpen.IsErr()) {
        return Result<void>::Err(std::move(popupOpen).TakeError());
    }
    if (!popupOpen.Unwrap()) {
        state.settingsOpen = false;
    }
    return result;
}

[[nodiscard]] auto DrawNewProjectModal(const DrawContext& context, const dgui::DguiVec2& origin,
                                       const dgui::DguiVec2& canvasSize,
                                       const ProjectManagerContentView& content,
                                       ProjectManagerSurfaceState& state,
                                       ProjectManagerSurfaceResult& surfaceResult) -> Result<void> {
    state.newProjectTemplateIndex = std::clamp(state.newProjectTemplateIndex, 0,
                                               static_cast<int>(content.templates.size()) - 1);
    const ProjectManagerTemplateView& selectedTemplate =
        content.templates[static_cast<std::size_t>(state.newProjectTemplateIndex)];
    float preferredRightColumnWidth = kProjectManagerNewProjectRightColumnWidth;
    preferredRightColumnWidth =
        std::max(preferredRightColumnWidth,
                 TextSize(context.fonts.small, selectedTemplate.descriptionLine1).x + 8.0F);
    preferredRightColumnWidth =
        std::max(preferredRightColumnWidth,
                 TextSize(context.fonts.small, selectedTemplate.descriptionLine2).x + 8.0F);
    for (const std::string_view include : selectedTemplate.includes) {
        preferredRightColumnWidth =
            std::max(preferredRightColumnWidth, TextSize(context.fonts.small, include).x + 21.0F);
    }
    auto layoutResult = ResolveProjectManagerNewProjectModalLayout(canvasSize.x, canvasSize.y,
                                                                   preferredRightColumnWidth);
    if (layoutResult.IsErr()) {
        return Result<void>::Err(std::move(layoutResult).TakeError());
    }
    const auto layout = layoutResult.Unwrap();
    const dgui::DguiVec2 modalPos{origin.x + layout.modal.x, origin.y + layout.modal.y};
    auto modalPlacement = SetCanvasWindowPlacement(
        context, modalPos, dgui::DguiVec2{layout.modal.width, layout.modal.height});
    if (modalPlacement.IsErr()) {
        return modalPlacement;
    }
    auto modalStyleResult =
        dgui::DguiStyleScope::Begin(*context.dgui, dgui::DguiStyleScopeDesc{
                                                       .preset = dgui::DguiStylePreset::ModalPopup,
                                                       .padding = dgui::DguiVec2{0.0F, 0.0F},
                                                       .firstColor = context.colors.modal,
                                                       .secondColor = context.colors.popupBorder,
                                                       .thirdColor = context.colors.dimOverlay,
                                                   });
    if (modalStyleResult.IsErr()) {
        return Result<void>::Err(std::move(modalStyleResult).TakeError());
    }
    auto modalStyle = std::move(modalStyleResult).Unwrap();
    if (state.newProjectOpen) {
        auto opened = OpenPopup(context, kNewProjectModalId);
        if (opened.IsErr()) {
            return opened;
        }
    }
    auto result = Result<void>::Ok();
    auto modalScopeResult =
        dgui::DguiPopupScope::BeginModal(*context.dgui, dgui::DguiPopupDesc{
                                                            .stableId = kNewProjectModalId,
                                                            .noCollapse = true,
                                                            .autoResize = false,
                                                            .applyDefaultModalStyle = false,
                                                        });
    if (modalScopeResult.IsErr()) {
        return Result<void>::Err(std::move(modalScopeResult).TakeError());
    }
    auto modalScope = std::move(modalScopeResult).Unwrap();
    if (modalScope.IsVisible()) {
        bool nameMissing = false;
        bool nameInvalid = false;
        bool locationMissing = false;
        bool locationInvalid = false;
        const DrawContext& modalContext = context;

        const dgui::DguiVec2 min = context.canvas.WindowPosition();
        const dgui::DguiVec2 max{min.x + layout.modal.width, min.y + layout.modal.height};
        const dgui::DguiVec2 headerMax{max.x, min.y + layout.header.height};
        const dgui::DguiVec2 footerMin{min.x, max.y - layout.footer.height};

        auto header = DrawProjectManagerModalHeader(
            Controls(modalContext), ProjectManagerModalHeaderDesc{
                                        .closeStableId = "pm.new_project.close_header",
                                        .title = "New Project",
                                        .min = min,
                                        .max = max,
                                        .headerMax = headerMax,
                                        .titlePos = dgui::DguiVec2{min.x + 20.0F, min.y + 17.0F},
                                    });
        if (header.IsErr()) {
            return Result<void>::Err(std::move(header).TakeError());
        }
        auto escape = EscapePressed(context);
        if (escape.IsErr()) {
            return Result<void>::Err(std::move(escape).TakeError());
        }
        if (header.Unwrap().closeClicked || escape.Unwrap().pressed) {
            state.newProjectOpen = false;
            auto closed = CloseCurrentPopup(context);
            if (closed.IsErr()) {
                return closed;
            }
        }

        const dgui::DguiVec2 contentMin{min.x, headerMax.y};
        auto cursor = SetCanvasCursor(context, contentMin);
        if (cursor.IsErr()) {
            return cursor;
        }
        auto childStyleResult = dgui::DguiStyleScope::Begin(
            *context.dgui, dgui::DguiStyleScopeDesc{
                               .preset = dgui::DguiStylePreset::ChildList,
                               .padding = dgui::DguiVec2{0.0F, 0.0F},
                               .firstColor = context.colors.modal,
                               .secondColor = context.colors.modalSidebar,
                               .thirdColor = context.colors.modalAccent,
                               .fourthColor = context.colors.modalAccentHover,
                           });
        if (childStyleResult.IsErr()) {
            return Result<void>::Err(std::move(childStyleResult).TakeError());
        }
        auto childStyle = std::move(childStyleResult).Unwrap();
        auto childScopeResult = dgui::DguiChildScope::Begin(
            *context.dgui, dgui::DguiChildDesc{
                               .stableId = "pm.new_project.content",
                               .size = dgui::DguiVec2{layout.content.width, layout.content.height},
                               .border = false,
                           });
        if (childScopeResult.IsErr()) {
            return Result<void>::Err(std::move(childScopeResult).TakeError());
        }
        auto childScope = std::move(childScopeResult).Unwrap();
        if (childScope.IsVisible()) {

            const dgui::DguiVec2 childOrigin = context.canvas.WindowPosition();
            const dgui::DguiVec2 leftMin{childOrigin.x + layout.contentPadding,
                                         childOrigin.y + layout.contentPadding};
            const dgui::DguiVec2 rightMin{leftMin.x + layout.leftColumn.width + 28.0F, leftMin.y};
            const float leftRight = leftMin.x + layout.leftColumn.width;
            const float rightRight = rightMin.x + layout.rightColumn.width;
            const float dividerX = leftRight + 14.0F;
            modalContext.canvas
                .AddLine(dgui::DguiVec2{dividerX, leftMin.y},
                         dgui::DguiVec2{dividerX, footerMin.y - 20.0F}, context.colors.border)
                .Unwrap();

            Text(modalContext.canvas, context.fonts.small, leftMin, context.colors.secondary,
                 "Project Name");
            const dgui::DguiVec2 nameInputMin{leftMin.x, leftMin.y + 25.0F};
            const dgui::DguiVec2 nameInputMax{leftRight, nameInputMin.y + 44.0F};
            auto nameInput =
                DrawNewProjectInput(modalContext, "new_project_name", state.newProjectName,
                                    sizeof(state.newProjectName), nameInputMin, nameInputMax);
            if (result.IsOk() && nameInput.IsErr()) {
                result = Result<void>::Err(std::move(nameInput).TakeError());
            }

            const bool draftCurrent =
                content.createDraft.sourceProjectName == state.newProjectName &&
                content.createDraft.sourceParentLocation == state.newProjectLocation;
            nameMissing = draftCurrent && content.createDraft.projectNameState ==
                                              ProjectManagerDraftFieldState::Missing;
            nameInvalid = draftCurrent && content.createDraft.projectNameState ==
                                              ProjectManagerDraftFieldState::Invalid;
            if (nameMissing || nameInvalid) {
                Text(modalContext.canvas, context.fonts.small,
                     dgui::DguiVec2{leftMin.x, nameInputMax.y + 7.0F}, context.colors.error,
                     nameMissing ? "Enter a project name" : "Choose a valid project name");
            }

            const float locationLabelY = leftMin.y + 106.0F;
            Text(modalContext.canvas, context.fonts.small,
                 dgui::DguiVec2{leftMin.x, locationLabelY}, context.colors.secondary, "Location");
            const dgui::DguiVec2 locationMin{leftMin.x, locationLabelY + 25.0F};
            const dgui::DguiVec2 locationMax{leftRight, locationMin.y + 44.0F};
            auto location =
                DrawProjectLocationControl(modalContext, "new_project_location",
                                           state.newProjectLocation, locationMin, locationMax);
            if (result.IsOk() && location.IsErr()) {
                result = Result<void>::Err(std::move(location).TakeError());
            } else if (result.IsOk()) {
                detail::AppendProjectManagerBrowseIntent(
                    location.Unwrap(), ProjectManagerBrowseTarget::NewProjectLocation,
                    surfaceResult);
            }
            const bool locationDraftCurrent =
                content.createDraft.sourceProjectName == state.newProjectName &&
                content.createDraft.sourceParentLocation == state.newProjectLocation;
            locationMissing = locationDraftCurrent && content.createDraft.parentLocationState ==
                                                          ProjectManagerDraftFieldState::Missing;
            locationInvalid = locationDraftCurrent && content.createDraft.parentLocationState ==
                                                          ProjectManagerDraftFieldState::Invalid;
            if (locationMissing || locationInvalid) {
                Text(modalContext.canvas, context.fonts.small,
                     dgui::DguiVec2{leftMin.x, locationMax.y + 7.0F}, context.colors.error,
                     locationMissing ? "Choose a project location"
                                     : "Choose a valid project location");
            }

            const float pathLabelY = leftMin.y + 212.0F;
            Text(modalContext.canvas, context.fonts.small, dgui::DguiVec2{leftMin.x, pathLabelY},
                 context.colors.secondary, "Project Path");
            const dgui::DguiVec2 pathMin{leftMin.x, pathLabelY + 25.0F};
            const dgui::DguiVec2 pathMax{leftRight, pathMin.y + 46.0F};
            modalContext.canvas.AddRectFilled(pathMin, pathMax, context.colors.pathField, 4.0F)
                .Unwrap();
            modalContext.canvas.AddRect(pathMin, pathMax, context.colors.border, 4.0F).Unwrap();
            const bool pathDraftCurrent =
                content.createDraft.sourceProjectName == state.newProjectName &&
                content.createDraft.sourceParentLocation == state.newProjectLocation;
            const std::string_view projectPath =
                pathDraftCurrent ? content.createDraft.displayPath : std::string_view{};
            ClippedText(modalContext.canvas, context.fonts.ui,
                        dgui::DguiVec2{pathMin.x + 12.0F, pathMin.y + 14.0F},
                        context.colors.secondary, projectPath,
                        dgui::DguiVec2{pathMin.x + 12.0F, pathMin.y},
                        dgui::DguiVec2{pathMax.x - 12.0F, pathMax.y});
            Text(modalContext.canvas, context.fonts.small,
                 dgui::DguiVec2{leftMin.x, pathMax.y + 12.0F}, context.colors.muted,
                 "Project files will be created in this folder.");

            const auto templateNames = SelectNames(content.templates);
            Text(modalContext.canvas, context.fonts.small, rightMin, context.colors.secondary,
                 "Template");
            const dgui::DguiVec2 templateSelectMin{rightMin.x, rightMin.y + 25.0F};
            const dgui::DguiVec2 templateSelectMax{rightRight, templateSelectMin.y + 44.0F};
            auto selected = DrawSettingsSelect(modalContext, "pm_new_project_template",
                                               templateNames, state.newProjectTemplateIndex,
                                               templateSelectMin, templateSelectMax);
            if (result.IsOk() && selected.IsErr()) {
                result = selected;
            }

            const ProjectManagerTemplateView& currentTemplate =
                content.templates[static_cast<std::size_t>(state.newProjectTemplateIndex)];
            Text(modalContext.canvas, context.fonts.ui,
                 dgui::DguiVec2{rightMin.x, rightMin.y + 92.0F}, context.colors.text,
                 currentTemplate.name);
            Text(modalContext.canvas, context.fonts.small,
                 dgui::DguiVec2{rightMin.x, rightMin.y + 119.0F}, context.colors.accent,
                 currentTemplate.category);
            ClippedText(modalContext.canvas, context.fonts.small,
                        dgui::DguiVec2{rightMin.x, rightMin.y + 151.0F}, context.colors.secondary,
                        currentTemplate.descriptionLine1,
                        dgui::DguiVec2{rightMin.x, rightMin.y + 151.0F},
                        dgui::DguiVec2{rightRight, rightMin.y + 170.0F});
            ClippedText(modalContext.canvas, context.fonts.small,
                        dgui::DguiVec2{rightMin.x, rightMin.y + 171.0F}, context.colors.secondary,
                        currentTemplate.descriptionLine2,
                        dgui::DguiVec2{rightMin.x, rightMin.y + 171.0F},
                        dgui::DguiVec2{rightRight, rightMin.y + 190.0F});
            Text(modalContext.canvas, context.fonts.small,
                 dgui::DguiVec2{rightMin.x, rightMin.y + 207.0F}, context.colors.secondary,
                 "Compatible Engine");
            const dgui::DguiVec2 engineSize =
                TextSize(context.fonts.small, currentTemplate.engineVersion);
            Text(modalContext.canvas, context.fonts.small,
                 dgui::DguiVec2{rightRight - engineSize.x, rightMin.y + 207.0F},
                 context.colors.text, currentTemplate.engineVersion);
            modalContext.canvas
                .AddLine(dgui::DguiVec2{rightMin.x, rightMin.y + 236.0F},
                         dgui::DguiVec2{rightRight, rightMin.y + 236.0F}, context.colors.border)
                .Unwrap();
            Text(modalContext.canvas, context.fonts.ui,
                 dgui::DguiVec2{rightMin.x, rightMin.y + 253.0F}, context.colors.text, "Includes");
            float includeY = rightMin.y + 282.0F;
            for (std::size_t index = 0; index < currentTemplate.includes.size(); ++index) {
                modalContext.canvas
                    .AddRectFilled(dgui::DguiVec2{rightMin.x, includeY + 6.0F},
                                   dgui::DguiVec2{rightMin.x + 4.0F, includeY + 10.0F},
                                   context.colors.accent, 1.0F)
                    .Unwrap();
                ClippedText(modalContext.canvas, context.fonts.small,
                            dgui::DguiVec2{rightMin.x + 13.0F, includeY}, context.colors.secondary,
                            currentTemplate.includes[index],
                            dgui::DguiVec2{rightMin.x + 13.0F, includeY},
                            dgui::DguiVec2{rightRight, includeY + 18.0F});
                includeY += 24.0F;
            }
            auto scrollCursor =
                SetCanvasCursor(context, dgui::DguiVec2{childOrigin.x, childOrigin.y + 405.0F});
            if (scrollCursor.IsErr()) {
                result = scrollCursor;
            } else {
                auto dummy = AddCanvasDummy(context, dgui::DguiVec2{1.0F, 1.0F});
                if (dummy.IsErr()) {
                    result = dummy;
                }
            }
        }
        CloseDguiScope(childScope, result);
        CloseDguiScope(childStyle, result);

        DrawProjectManagerModalFooter(Controls(modalContext), footerMin, max);
        const ProjectManagerTemplateView& footerTemplate =
            content.templates[static_cast<std::size_t>(state.newProjectTemplateIndex)];
        const std::string footerSummary = std::string(content.summary.newProjectEngineText) +
                                          "  ·  " + std::string(footerTemplate.name);
        ClippedText(modalContext.canvas, context.fonts.small,
                    dgui::DguiVec2{min.x + 20.0F, footerMin.y + 24.0F}, context.colors.secondary,
                    footerSummary, dgui::DguiVec2{min.x + 20.0F, footerMin.y},
                    dgui::DguiVec2{max.x - 226.0F, max.y});

        const dgui::DguiVec2 createMax{max.x - 20.0F, max.y - 11.0F};
        const dgui::DguiVec2 createMin{createMax.x - 104.0F, createMax.y - 42.0F};
        const dgui::DguiVec2 cancelMax{createMin.x - 8.0F, createMax.y};
        const dgui::DguiVec2 cancelMin{cancelMax.x - 88.0F, createMin.y};
        const bool createEnabled = IsProjectManagerCreateDraftReady(
            content.createDraft, state.newProjectName, state.newProjectLocation);
        auto cancel = TextButton(modalContext, "pm_new_project_cancel", "Cancel", cancelMin,
                                 cancelMax, ButtonTone::Secondary);
        auto create = TextButton(modalContext, "pm_new_project_create", "Create", createMin,
                                 createMax, ButtonTone::Primary, createEnabled);
        if (cancel.IsErr() || create.IsErr()) {
            auto& error = cancel.IsErr() ? cancel : create;
            return Result<void>::Err(std::move(error).TakeError());
        }
        const bool cancelClicked = cancel.Unwrap();
        const bool createClicked = create.Unwrap();
        auto appended = detail::AppendProjectManagerCreateProjectIntent(createClicked, content,
                                                                        state, surfaceResult);
        if (appended.IsErr()) {
            return appended;
        }
        if (cancelClicked || createClicked) {
            state.newProjectOpen = false;
            auto closed = CloseCurrentPopup(context);
            if (closed.IsErr()) {
                return closed;
            }
        }
    }
    CloseDguiScope(modalScope, result);
    CloseDguiScope(modalStyle, result);
    auto popupOpen = IsPopupOpen(context, kNewProjectModalId);
    if (popupOpen.IsErr()) {
        return Result<void>::Err(std::move(popupOpen).TakeError());
    }
    if (!popupOpen.Unwrap()) {
        state.newProjectOpen = false;
    }
    return result;
}

[[nodiscard]] auto
DrawSaveTemplateModal(const DrawContext& context, const dgui::DguiVec2& origin,
                      const dgui::DguiVec2& canvasSize, const ProjectManagerContentView& content,
                      ProjectManagerSurfaceState& state, ProjectManagerSurfaceResult& surfaceResult)
    -> Result<void> {
    auto layoutResult = ResolveProjectManagerSaveTemplateModalLayout(canvasSize.x, canvasSize.y);
    if (layoutResult.IsErr()) {
        return Result<void>::Err(std::move(layoutResult).TakeError());
    }
    const auto layout = layoutResult.Unwrap();
    state.saveTemplateSourceProjectIndex = std::clamp(
        state.saveTemplateSourceProjectIndex, 0, static_cast<int>(content.projects.size()) - 1);

    const dgui::DguiVec2 modalPos{origin.x + layout.modal.x, origin.y + layout.modal.y};
    auto modalPlacement = SetCanvasWindowPlacement(
        context, modalPos, dgui::DguiVec2{layout.modal.width, layout.modal.height});
    if (modalPlacement.IsErr()) {
        return modalPlacement;
    }
    auto modalStyleResult =
        dgui::DguiStyleScope::Begin(*context.dgui, dgui::DguiStyleScopeDesc{
                                                       .preset = dgui::DguiStylePreset::ModalPopup,
                                                       .padding = dgui::DguiVec2{0.0F, 0.0F},
                                                       .firstColor = context.colors.modal,
                                                       .secondColor = context.colors.popupBorder,
                                                       .thirdColor = context.colors.dimOverlay,
                                                   });
    if (modalStyleResult.IsErr()) {
        return Result<void>::Err(std::move(modalStyleResult).TakeError());
    }
    auto modalStyle = std::move(modalStyleResult).Unwrap();
    if (state.saveTemplateOpen) {
        auto opened = OpenPopup(context, kSaveTemplateModalId);
        if (opened.IsErr()) {
            return opened;
        }
    }
    auto result = Result<void>::Ok();
    auto modalScopeResult =
        dgui::DguiPopupScope::BeginModal(*context.dgui, dgui::DguiPopupDesc{
                                                            .stableId = kSaveTemplateModalId,
                                                            .noCollapse = true,
                                                            .autoResize = false,
                                                            .applyDefaultModalStyle = false,
                                                        });
    if (modalScopeResult.IsErr()) {
        return Result<void>::Err(std::move(modalScopeResult).TakeError());
    }
    auto modalScope = std::move(modalScopeResult).Unwrap();
    if (modalScope.IsVisible()) {
        bool nameMissing = false;
        bool nameInvalid = false;
        const DrawContext& modalContext = context;

        const dgui::DguiVec2 min = context.canvas.WindowPosition();
        const dgui::DguiVec2 max{min.x + layout.modal.width, min.y + layout.modal.height};
        const dgui::DguiVec2 headerMax{max.x, min.y + layout.header.height};
        const dgui::DguiVec2 footerMin{min.x, max.y - layout.footer.height};

        auto header = DrawProjectManagerModalHeader(
            Controls(modalContext), ProjectManagerModalHeaderDesc{
                                        .closeStableId = "pm.save_template.close_header",
                                        .title = "Save as Template",
                                        .min = min,
                                        .max = max,
                                        .headerMax = headerMax,
                                        .titlePos = dgui::DguiVec2{min.x + 20.0F, min.y + 17.0F},
                                    });
        if (header.IsErr()) {
            return Result<void>::Err(std::move(header).TakeError());
        }
        auto escape = EscapePressed(context);
        if (escape.IsErr()) {
            return Result<void>::Err(std::move(escape).TakeError());
        }
        if (header.Unwrap().closeClicked || escape.Unwrap().pressed) {
            state.saveTemplateOpen = false;
            auto closed = CloseCurrentPopup(context);
            if (closed.IsErr()) {
                return closed;
            }
        }

        const dgui::DguiVec2 contentMin{min.x, headerMax.y};
        auto cursor = SetCanvasCursor(context, contentMin);
        if (cursor.IsErr()) {
            return cursor;
        }
        auto childStyleResult = dgui::DguiStyleScope::Begin(
            *context.dgui, dgui::DguiStyleScopeDesc{
                               .preset = dgui::DguiStylePreset::ChildList,
                               .padding = dgui::DguiVec2{0.0F, 0.0F},
                               .firstColor = context.colors.modal,
                               .secondColor = context.colors.modalSidebar,
                               .thirdColor = context.colors.modalAccent,
                               .fourthColor = context.colors.modalAccentHover,
                           });
        if (childStyleResult.IsErr()) {
            return Result<void>::Err(std::move(childStyleResult).TakeError());
        }
        auto childStyle = std::move(childStyleResult).Unwrap();
        auto childScopeResult = dgui::DguiChildScope::Begin(
            *context.dgui, dgui::DguiChildDesc{
                               .stableId = "pm.save_template.content",
                               .size = dgui::DguiVec2{layout.content.width, layout.content.height},
                               .border = false,
                           });
        if (childScopeResult.IsErr()) {
            return Result<void>::Err(std::move(childScopeResult).TakeError());
        }
        auto childScope = std::move(childScopeResult).Unwrap();
        if (childScope.IsVisible()) {

            const dgui::DguiVec2 childOrigin = context.canvas.WindowPosition();
            const dgui::DguiVec2 leftMin{childOrigin.x + layout.contentPadding,
                                         childOrigin.y + layout.contentPadding};
            const dgui::DguiVec2 rightMin{leftMin.x + layout.leftColumn.width + 28.0F, leftMin.y};
            const float leftRight = leftMin.x + layout.leftColumn.width;
            const float rightRight = rightMin.x + layout.rightColumn.width;
            const float dividerX = leftRight + 14.0F;
            modalContext.canvas
                .AddLine(dgui::DguiVec2{dividerX, leftMin.y},
                         dgui::DguiVec2{dividerX, footerMin.y - 20.0F}, context.colors.border)
                .Unwrap();

            const auto projectNames = SelectNames(content.projects);
            Text(modalContext.canvas, context.fonts.small, leftMin, context.colors.secondary,
                 "Source Project");
            const dgui::DguiVec2 sourceMin{leftMin.x, leftMin.y + 25.0F};
            const dgui::DguiVec2 sourceMax{leftRight, sourceMin.y + 44.0F};
            auto source =
                DrawSettingsSelect(modalContext, "pm_save_template_source", projectNames,
                                   state.saveTemplateSourceProjectIndex, sourceMin, sourceMax);
            if (source.IsErr()) {
                result = source;
            }
            const ProjectManagerProjectView& selectedProject =
                content.projects[static_cast<std::size_t>(state.saveTemplateSourceProjectIndex)];
            ClippedText(modalContext.canvas, context.fonts.small,
                        dgui::DguiVec2{leftMin.x, sourceMax.y + 9.0F}, context.colors.muted,
                        selectedProject.path, dgui::DguiVec2{leftMin.x, sourceMax.y},
                        dgui::DguiVec2{leftRight, sourceMax.y + 28.0F});

            const float nameLabelY = leftMin.y + 108.0F;
            Text(modalContext.canvas, context.fonts.small, dgui::DguiVec2{leftMin.x, nameLabelY},
                 context.colors.secondary, "Template Name");
            const dgui::DguiVec2 nameMin{leftMin.x, nameLabelY + 25.0F};
            const dgui::DguiVec2 nameMax{leftRight, nameMin.y + 44.0F};
            auto nameInput =
                DrawNewProjectInput(modalContext, "save_template_name", state.saveTemplateName,
                                    sizeof(state.saveTemplateName), nameMin, nameMax);
            if (result.IsOk() && nameInput.IsErr()) {
                result = Result<void>::Err(std::move(nameInput).TakeError());
            }
            const std::string_view templateName = state.saveTemplateName;
            nameMissing = templateName.empty() || IsBlank(templateName);
            nameInvalid = !nameMissing && HasInvalidProjectNameCharacter(templateName);
            if (nameMissing || nameInvalid) {
                Text(modalContext.canvas, context.fonts.small,
                     dgui::DguiVec2{leftMin.x, nameMax.y + 7.0F}, context.colors.error,
                     nameMissing ? "Enter a template name"
                                 : "Template name contains invalid path characters");
            }

            const float descriptionLabelY = leftMin.y + 216.0F;
            Text(modalContext.canvas, context.fonts.small,
                 dgui::DguiVec2{leftMin.x, descriptionLabelY}, context.colors.secondary,
                 "Description");
            const dgui::DguiVec2 descriptionMin{leftMin.x, descriptionLabelY + 25.0F};
            const dgui::DguiVec2 descriptionMax{leftRight, descriptionMin.y + 96.0F};
            auto descriptionInput = DrawPreviewMultilineInput(
                modalContext, "save_template_description", state.saveTemplateDescription,
                sizeof(state.saveTemplateDescription), descriptionMin, descriptionMax);
            if (result.IsOk() && descriptionInput.IsErr()) {
                result = Result<void>::Err(std::move(descriptionInput).TakeError());
            }

            DrawSettingsSectionHeader(modalContext, "Template Contents", rightMin,
                                      layout.rightColumn.width);
            float toggleY = rightMin.y + 42.0F;
            constexpr float kToggleHeight = 46.0F;
            const auto recordToggleError = [&result](Result<void>&& toggle) {
                if (result.IsOk() && toggle.IsErr()) {
                    result = Result<void>::Err(std::move(toggle).TakeError());
                }
            };
            recordToggleError(DrawTemplateContentToggle(
                modalContext, "pm.save_template.include_content", "Content",
                state.saveTemplateIncludeContent, false, dgui::DguiVec2{rightMin.x, toggleY},
                dgui::DguiVec2{rightRight, toggleY + kToggleHeight}));
            toggleY += kToggleHeight;
            recordToggleError(DrawTemplateContentToggle(
                modalContext, "pm.save_template.include_config", "Config",
                state.saveTemplateIncludeConfig, false, dgui::DguiVec2{rightMin.x, toggleY},
                dgui::DguiVec2{rightRight, toggleY + kToggleHeight}));
            toggleY += kToggleHeight;
            recordToggleError(DrawTemplateContentToggle(
                modalContext, "pm.save_template.include_default_scene", "Default Scene",
                state.saveTemplateIncludeDefaultScene, false, dgui::DguiVec2{rightMin.x, toggleY},
                dgui::DguiVec2{rightRight, toggleY + kToggleHeight}));
            toggleY += kToggleHeight;
            bool manifestIncluded = true;
            recordToggleError(DrawTemplateContentToggle(
                modalContext, "pm.save_template.include_project_manifest", "Project Manifest",
                manifestIncluded, true, dgui::DguiVec2{rightMin.x, toggleY},
                dgui::DguiVec2{rightRight, toggleY + kToggleHeight}));

            const float detailsY = toggleY + kToggleHeight + 24.0F;
            Text(modalContext.canvas, context.fonts.small, dgui::DguiVec2{rightMin.x, detailsY},
                 context.colors.secondary, "Template Type");
            const dgui::DguiVec2 typeSize = TextSize(context.fonts.small, "Custom");
            Text(modalContext.canvas, context.fonts.small,
                 dgui::DguiVec2{rightRight - typeSize.x, detailsY}, context.colors.accent,
                 "Custom");
            Text(modalContext.canvas, context.fonts.small,
                 dgui::DguiVec2{rightMin.x, detailsY + 32.0F}, context.colors.secondary,
                 "Compatible Engine");
            const dgui::DguiVec2 engineSize =
                TextSize(context.fonts.small, content.summary.customTemplateEngineText);
            Text(modalContext.canvas, context.fonts.small,
                 dgui::DguiVec2{rightRight - engineSize.x, detailsY + 32.0F}, context.colors.text,
                 content.summary.customTemplateEngineText);
            auto scrollCursor =
                SetCanvasCursor(context, dgui::DguiVec2{childOrigin.x, childOrigin.y + 425.0F});
            if (scrollCursor.IsErr()) {
                result = scrollCursor;
            } else {
                auto dummy = AddCanvasDummy(context, dgui::DguiVec2{1.0F, 1.0F});
                if (dummy.IsErr()) {
                    result = dummy;
                }
            }
        }
        CloseDguiScope(childScope, result);
        CloseDguiScope(childStyle, result);

        DrawProjectManagerModalFooter(Controls(modalContext), footerMin, max);
        constexpr float kTextButtonHorizontalPadding = 5.0F;
        auto cancelWidthResult = ResolveProjectManagerTextButtonWidth(
            88.0F, TextSize(context.fonts.ui, "Cancel").x, kTextButtonHorizontalPadding);
        if (cancelWidthResult.IsErr()) {
            return Result<void>::Err(std::move(cancelWidthResult).TakeError());
        }
        auto saveWidthResult = ResolveProjectManagerTextButtonWidth(
            132.0F, TextSize(context.fonts.ui, "Save Template").x, kTextButtonHorizontalPadding);
        if (saveWidthResult.IsErr()) {
            return Result<void>::Err(std::move(saveWidthResult).TakeError());
        }

        const dgui::DguiVec2 saveMax{max.x - 20.0F, max.y - 11.0F};
        const dgui::DguiVec2 saveMin{saveMax.x - saveWidthResult.Unwrap(), saveMax.y - 42.0F};
        const dgui::DguiVec2 cancelMax{saveMin.x - 8.0F, saveMax.y};
        const dgui::DguiVec2 cancelMin{cancelMax.x - cancelWidthResult.Unwrap(), saveMin.y};
        const std::string footerSummary = std::string("Custom Template  ·  ") +
                                          std::string(content.summary.customTemplateEngineText);
        ClippedText(modalContext.canvas, context.fonts.small,
                    dgui::DguiVec2{min.x + 20.0F, footerMin.y + 24.0F}, context.colors.secondary,
                    footerSummary, dgui::DguiVec2{min.x + 20.0F, footerMin.y},
                    dgui::DguiVec2{cancelMin.x - 8.0F, max.y});

        const bool saveEnabled = !nameMissing && !nameInvalid;
        auto cancel = TextButton(modalContext, "pm_save_template_cancel", "Cancel", cancelMin,
                                 cancelMax, ButtonTone::Secondary);
        auto save = TextButton(modalContext, "pm_save_template_save", "Save Template", saveMin,
                               saveMax, ButtonTone::Primary, saveEnabled);
        if (cancel.IsErr() || save.IsErr()) {
            auto& error = cancel.IsErr() ? cancel : save;
            return Result<void>::Err(std::move(error).TakeError());
        }
        const bool cancelClicked = cancel.Unwrap();
        const bool saveClicked = save.Unwrap();
        auto appended = detail::AppendProjectManagerSaveTemplateIntent(saveClicked, content, state,
                                                                       surfaceResult);
        if (appended.IsErr()) {
            return appended;
        }
        if (cancelClicked || saveClicked) {
            state.saveTemplateOpen = false;
            auto closed = CloseCurrentPopup(context);
            if (closed.IsErr()) {
                return closed;
            }
        }
    }
    CloseDguiScope(modalScope, result);
    CloseDguiScope(modalStyle, result);
    auto popupOpen = IsPopupOpen(context, kSaveTemplateModalId);
    if (popupOpen.IsErr()) {
        return Result<void>::Err(std::move(popupOpen).TakeError());
    }
    if (!popupOpen.Unwrap()) {
        state.saveTemplateOpen = false;
    }
    return result;
}

[[nodiscard]] auto
DrawConfirmationModal(const DrawContext& context, const dgui::DguiVec2& origin,
                      const dgui::DguiVec2& canvasSize, const ProjectManagerContentView& content,
                      ProjectManagerSurfaceState& state, ProjectManagerSurfaceResult& surfaceResult)
    -> Result<void> {
    const bool removeProject =
        state.pendingConfirmation == ProjectManagerConfirmation::RemoveProject;
    const bool deleteTemplate =
        state.pendingConfirmation == ProjectManagerConfirmation::DeleteCustomTemplate;
    const bool resetRecent =
        state.pendingConfirmation == ProjectManagerConfirmation::ResetRecentProjects;
    if (!removeProject && !deleteTemplate && !resetRecent) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "ProjectManager confirmation kind is invalid",
                                 duct::ErrorSubsystem::Editor);
    }
    const char* title = removeProject    ? "Remove Project"
                        : deleteTemplate ? "Delete Template"
                                         : "Reset Recent List";
    const char* dangerLabel = removeProject    ? "Remove"
                              : deleteTemplate ? "Delete Template"
                                               : "Reset";

    std::string question;
    if (removeProject) {
        const int index = std::clamp(state.pendingConfirmationIndex, 0,
                                     static_cast<int>(content.projects.size()) - 1);
        question = std::string("Remove \"") +
                   std::string(content.projects[static_cast<std::size_t>(index)].name) +
                   "\" from the project list?";
    } else if (deleteTemplate) {
        const int index = std::clamp(state.pendingConfirmationIndex, 0,
                                     static_cast<int>(content.templates.size()) - 1);
        question = std::string("Delete \"") +
                   std::string(content.templates[static_cast<std::size_t>(index)].name) + "\"?";
    } else {
        question = "Reset the recent projects list?";
    }

    constexpr float kConfirmationHorizontalPadding = 20.0F;
    constexpr float kTextButtonHorizontalPadding = 5.0F;
    constexpr float kFooterButtonGap = 8.0F;
    std::array<std::string_view, 3> descriptionLines{};
    std::size_t descriptionLineCount = 0;
    float descriptionTopOffset = 45.0F;
    if (removeProject) {
        descriptionLines = {
            "The project files will remain on disk.", "You can add the project again later.", {}};
        descriptionLineCount = 2;
        descriptionTopOffset = 49.0F;
    } else if (deleteTemplate) {
        descriptionLines = {"This removes the template and its template files.",
                            "The source project and projects created from this template",
                            "will not be affected."};
        descriptionLineCount = 3;
    } else {
        descriptionLines = {"This replaces the unreadable list with an empty recent projects list.",
                            "Project files on disk will not be changed.",
                            {}};
        descriptionLineCount = 2;
    }

    auto cancelWidthResult = ResolveProjectManagerTextButtonWidth(
        88.0F, TextSize(context.fonts.ui, "Cancel").x, kTextButtonHorizontalPadding);
    if (cancelWidthResult.IsErr()) {
        return Result<void>::Err(std::move(cancelWidthResult).TakeError());
    }
    const float minimumDangerWidth = removeProject || resetRecent ? 96.0F : 132.0F;
    auto dangerWidthResult = ResolveProjectManagerTextButtonWidth(
        minimumDangerWidth, TextSize(context.fonts.ui, dangerLabel).x,
        kTextButtonHorizontalPadding);
    if (dangerWidthResult.IsErr()) {
        return Result<void>::Err(std::move(dangerWidthResult).TakeError());
    }

    float preferredModalWidth =
        TextSize(context.fonts.ui, question).x + kConfirmationHorizontalPadding * 2.0F;
    for (std::size_t index = 0; index < descriptionLineCount; ++index) {
        preferredModalWidth =
            std::max(preferredModalWidth, TextSize(context.fonts.small, descriptionLines[index]).x +
                                              kConfirmationHorizontalPadding * 2.0F);
    }
    preferredModalWidth =
        std::max(preferredModalWidth, kConfirmationHorizontalPadding + cancelWidthResult.Unwrap() +
                                          kFooterButtonGap + dangerWidthResult.Unwrap() +
                                          kConfirmationHorizontalPadding);
    auto layoutResult = ResolveProjectManagerConfirmationModalLayout(canvasSize.x, canvasSize.y,
                                                                     preferredModalWidth);
    if (layoutResult.IsErr()) {
        return Result<void>::Err(std::move(layoutResult).TakeError());
    }
    const auto layout = layoutResult.Unwrap();

    const dgui::DguiVec2 modalPos{origin.x + layout.modal.x, origin.y + layout.modal.y};
    auto modalPlacement = SetCanvasWindowPlacement(
        context, modalPos, dgui::DguiVec2{layout.modal.width, layout.modal.height});
    if (modalPlacement.IsErr()) {
        return modalPlacement;
    }
    auto modalStyleResult =
        dgui::DguiStyleScope::Begin(*context.dgui, dgui::DguiStyleScopeDesc{
                                                       .preset = dgui::DguiStylePreset::ModalPopup,
                                                       .padding = dgui::DguiVec2{0.0F, 0.0F},
                                                       .firstColor = context.colors.modal,
                                                       .secondColor = context.colors.popupBorder,
                                                       .thirdColor = context.colors.dimOverlay,
                                                   });
    if (modalStyleResult.IsErr()) {
        return Result<void>::Err(std::move(modalStyleResult).TakeError());
    }
    auto modalStyle = std::move(modalStyleResult).Unwrap();
    if (state.confirmationOpen) {
        auto opened = OpenPopup(context, kConfirmationModalId);
        if (opened.IsErr()) {
            return opened;
        }
    }
    auto result = Result<void>::Ok();
    auto modalScopeResult =
        dgui::DguiPopupScope::BeginModal(*context.dgui, dgui::DguiPopupDesc{
                                                            .stableId = kConfirmationModalId,
                                                            .noCollapse = true,
                                                            .autoResize = false,
                                                            .applyDefaultModalStyle = false,
                                                        });
    if (modalScopeResult.IsErr()) {
        return Result<void>::Err(std::move(modalScopeResult).TakeError());
    }
    auto modalScope = std::move(modalScopeResult).Unwrap();
    if (modalScope.IsVisible()) {
        const DrawContext& modalContext = context;

        const dgui::DguiVec2 min = context.canvas.WindowPosition();
        const dgui::DguiVec2 max{min.x + layout.modal.width, min.y + layout.modal.height};
        const dgui::DguiVec2 headerMax{max.x, min.y + layout.header.height};
        const dgui::DguiVec2 footerMin{min.x, max.y - layout.footer.height};

        auto header = DrawProjectManagerModalHeader(
            Controls(modalContext), ProjectManagerModalHeaderDesc{
                                        .closeStableId = "pm.confirmation.close_header",
                                        .title = title,
                                        .min = min,
                                        .max = max,
                                        .headerMax = headerMax,
                                        .titlePos = dgui::DguiVec2{min.x + 20.0F, min.y + 17.0F},
                                    });
        if (header.IsErr()) {
            return Result<void>::Err(std::move(header).TakeError());
        }

        ClippedText(modalContext.canvas, context.fonts.ui,
                    dgui::DguiVec2{min.x + kConfirmationHorizontalPadding, headerMax.y + 17.0F},
                    context.colors.text, question,
                    dgui::DguiVec2{min.x + kConfirmationHorizontalPadding, headerMax.y},
                    dgui::DguiVec2{max.x - kConfirmationHorizontalPadding, footerMin.y});
        for (std::size_t index = 0; index < descriptionLineCount; ++index) {
            const float textY =
                headerMax.y + descriptionTopOffset + static_cast<float>(index) * 20.0F;
            ClippedText(modalContext.canvas, context.fonts.small,
                        dgui::DguiVec2{min.x + kConfirmationHorizontalPadding, textY},
                        context.colors.secondary, descriptionLines[index],
                        dgui::DguiVec2{min.x + kConfirmationHorizontalPadding, headerMax.y},
                        dgui::DguiVec2{max.x - kConfirmationHorizontalPadding, footerMin.y});
        }

        DrawProjectManagerModalFooter(Controls(modalContext), footerMin, max);
        const dgui::DguiVec2 dangerMax{max.x - 20.0F, max.y - 11.0F};
        const dgui::DguiVec2 dangerMin{dangerMax.x - dangerWidthResult.Unwrap(),
                                       dangerMax.y - 42.0F};
        const dgui::DguiVec2 cancelMax{dangerMin.x - kFooterButtonGap, dangerMax.y};
        const dgui::DguiVec2 cancelMin{cancelMax.x - cancelWidthResult.Unwrap(), dangerMin.y};
        auto cancel = TextButton(modalContext, "pm_confirmation_cancel", "Cancel", cancelMin,
                                 cancelMax, ButtonTone::Secondary);
        auto confirm = TextButton(modalContext, "pm_confirmation_confirm", dangerLabel, dangerMin,
                                  dangerMax, ButtonTone::Danger);
        if (cancel.IsErr() || confirm.IsErr()) {
            auto& error = cancel.IsErr() ? cancel : confirm;
            return Result<void>::Err(std::move(error).TakeError());
        }
        auto escape = EscapePressed(context);
        if (escape.IsErr()) {
            return Result<void>::Err(std::move(escape).TakeError());
        }
        const bool confirmClicked = confirm.Unwrap();
        auto appended = detail::AppendProjectManagerConfirmationIntent(confirmClicked, content,
                                                                       state, surfaceResult);
        if (appended.IsErr()) {
            return appended;
        }
        if (header.Unwrap().closeClicked || escape.Unwrap().pressed || cancel.Unwrap() ||
            confirmClicked) {
            ClearConfirmation(state);
            auto closed = CloseCurrentPopup(context);
            if (closed.IsErr()) {
                return closed;
            }
        }
    }
    CloseDguiScope(modalScope, result);
    CloseDguiScope(modalStyle, result);
    auto popupOpen = IsPopupOpen(context, kConfirmationModalId);
    if (popupOpen.IsErr()) {
        return Result<void>::Err(std::move(popupOpen).TakeError());
    }
    if (!popupOpen.Unwrap()) {
        state.confirmationOpen = false;
    }
    return result;
}

[[nodiscard]] auto DrawFeedbackModal(const DrawContext& context, const dgui::DguiVec2& origin,
                                     const dgui::DguiVec2& canvasSize,
                                     ProjectManagerOperationFeedbackView feedback, bool startup,
                                     ProjectManagerSurfaceState& state) -> Result<void> {
    if (feedback.title.empty() || feedback.summary.empty()) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "ProjectManager feedback modal requires a title and message",
                                 duct::ErrorSubsystem::Editor);
    }
    bool& open = startup ? state.startupErrorOpen : state.operationFeedbackOpen;
    const char* popupId = startup ? kStartupErrorModalId : kOperationFeedbackModalId;
    auto layoutResult = ResolveProjectManagerStartupErrorModalLayout(canvasSize.x, canvasSize.y);
    if (layoutResult.IsErr()) {
        return Result<void>::Err(std::move(layoutResult).TakeError());
    }
    const auto layout = layoutResult.Unwrap();
    const dgui::DguiVec2 modalPos{origin.x + layout.modal.x, origin.y + layout.modal.y};
    auto modalPlacement = SetCanvasWindowPlacement(
        context, modalPos, dgui::DguiVec2{layout.modal.width, layout.modal.height});
    if (modalPlacement.IsErr()) {
        return modalPlacement;
    }
    auto modalStyleResult =
        dgui::DguiStyleScope::Begin(*context.dgui, dgui::DguiStyleScopeDesc{
                                                       .preset = dgui::DguiStylePreset::ModalPopup,
                                                       .padding = dgui::DguiVec2{0.0F, 0.0F},
                                                       .firstColor = context.colors.modal,
                                                       .secondColor = context.colors.popupBorder,
                                                       .thirdColor = context.colors.dimOverlay,
                                                   });
    if (modalStyleResult.IsErr()) {
        return Result<void>::Err(std::move(modalStyleResult).TakeError());
    }
    auto modalStyle = std::move(modalStyleResult).Unwrap();
    if (open) {
        auto opened = OpenPopup(context, popupId);
        if (opened.IsErr()) {
            return opened;
        }
    }

    auto result = Result<void>::Ok();
    auto modalScopeResult =
        dgui::DguiPopupScope::BeginModal(*context.dgui, dgui::DguiPopupDesc{
                                                            .stableId = popupId,
                                                            .noCollapse = true,
                                                            .autoResize = false,
                                                            .applyDefaultModalStyle = false,
                                                        });
    if (modalScopeResult.IsErr()) {
        return Result<void>::Err(std::move(modalScopeResult).TakeError());
    }
    auto modalScope = std::move(modalScopeResult).Unwrap();
    if (modalScope.IsVisible()) {
        const dgui::DguiVec2 min = context.canvas.WindowPosition();
        const dgui::DguiVec2 max{min.x + layout.modal.width, min.y + layout.modal.height};
        const dgui::DguiVec2 headerMax{max.x, min.y + layout.header.height};
        const dgui::DguiVec2 footerMin{min.x, max.y - layout.footer.height};
        auto header = DrawProjectManagerModalHeader(
            Controls(context), ProjectManagerModalHeaderDesc{
                                   .closeStableId = startup ? "pm.startup_error.close_header"
                                                            : "pm.operation_feedback.close_header",
                                   .title = feedback.title,
                                   .min = min,
                                   .max = max,
                                   .headerMax = headerMax,
                                   .titlePos = dgui::DguiVec2{min.x + 20.0F, min.y + 17.0F},
                               });
        if (header.IsErr()) {
            return Result<void>::Err(std::move(header).TakeError());
        }
        const dgui::DguiVec2 summaryPos{
            min.x + layout.summary.x - layout.modal.x,
            feedback.detail.empty() ? headerMax.y + 27.0F
                                    : min.y + layout.summary.y - layout.modal.y,
        };
        const dgui::DguiVec2 summaryMax{summaryPos.x + layout.summary.width,
                                        summaryPos.y + layout.summary.height};
        ClippedText(context.canvas, context.fonts.ui, summaryPos, context.colors.text,
                    feedback.summary, summaryPos, summaryMax);
        if (!feedback.detail.empty()) {
            const dgui::DguiVec2 detailMin{min.x + layout.detail.x - layout.modal.x,
                                           min.y + layout.detail.y - layout.modal.y};
            const dgui::DguiVec2 detailMax{detailMin.x + layout.detail.width,
                                           detailMin.y + layout.detail.height};
            constexpr float kDetailRounding = 4.0F;
            constexpr float kDetailPadding = 10.0F;
            context.canvas
                .AddRectFilled(detailMin, detailMax, context.colors.modalSidebarInset,
                               kDetailRounding)
                .Unwrap();
            context.canvas
                .AddRect(detailMin, detailMax, context.colors.popupBorder, kDetailRounding)
                .Unwrap();

            auto cursor = SetCanvasCursor(context, dgui::DguiVec2{detailMin.x + kDetailPadding,
                                                                  detailMin.y + kDetailPadding});
            if (cursor.IsErr()) {
                return cursor;
            }
            auto detailStyleResult = dgui::DguiStyleScope::Begin(
                *context.dgui, dgui::DguiStyleScopeDesc{
                                   .preset = dgui::DguiStylePreset::ChildList,
                                   .padding = dgui::DguiVec2{0.0F, 0.0F},
                                   .firstColor = context.colors.modalSidebarInset,
                                   .secondColor = context.colors.scrollbarTrack,
                                   .thirdColor = context.colors.scrollbarGrab,
                                   .fourthColor = context.colors.modalAccentHover,
                               });
            if (detailStyleResult.IsErr()) {
                return Result<void>::Err(std::move(detailStyleResult).TakeError());
            }
            auto detailStyle = std::move(detailStyleResult).Unwrap();
            auto detailResult = Result<void>::Ok();
            auto detailScopeResult = dgui::DguiChildScope::Begin(
                *context.dgui,
                dgui::DguiChildDesc{
                    .stableId =
                        startup ? "pm.startup_error.detail" : "pm.operation_feedback.detail",
                    .size = dgui::DguiVec2{layout.detail.width - kDetailPadding * 2.0F,
                                           layout.detail.height - kDetailPadding * 2.0F},
                    .border = false,
                    .resetScrollToTop = !startup && state.operationFeedbackDetailScrollResetPending,
                });
            if (detailScopeResult.IsErr()) {
                return Result<void>::Err(std::move(detailScopeResult).TakeError());
            }
            if (!startup) {
                state.operationFeedbackDetailScrollResetPending = false;
            }
            auto detailScope = std::move(detailScopeResult).Unwrap();
            if (detailScope.IsVisible()) {
                detailResult =
                    dgui::TextWrapped(*context.dgui, feedback.detail, ui_theme::UiFontRole::Ui);
            }
            CloseDguiScope(detailScope, detailResult);
            CloseDguiScope(detailStyle, detailResult);
            if (detailResult.IsErr()) {
                return detailResult;
            }
        }

        DrawProjectManagerModalFooter(Controls(context), footerMin, max);
        const dgui::DguiVec2 continueMax{max.x - 20.0F, max.y - 11.0F};
        const bool canReset =
            feedback.recovery == ProjectManagerRecoveryAction::ResetRecentProjects;
        const std::string_view continueLabel =
            startup ? "Back to Projects" : (canReset ? "Reset Recent List" : "Dismiss");
        constexpr float kTextButtonHorizontalPadding = 12.0F;
        auto continueWidthResult = ResolveProjectManagerTextButtonWidth(
            startup ? 168.0F : (canReset ? 184.0F : 96.0F),
            TextSize(context.fonts.ui, continueLabel).x, kTextButtonHorizontalPadding);
        if (continueWidthResult.IsErr()) {
            return Result<void>::Err(std::move(continueWidthResult).TakeError());
        }
        const float continueWidth = continueWidthResult.Unwrap();
        const dgui::DguiVec2 continueMin{continueMax.x - continueWidth, continueMax.y - 42.0F};
        auto continueButton = TextButton(
            context, startup ? "pm_startup_error_continue" : "pm_operation_feedback_primary",
            continueLabel, continueMin, continueMax, ButtonTone::Primary);
        if (continueButton.IsErr()) {
            return Result<void>::Err(std::move(continueButton).TakeError());
        }
        bool dismissClicked = false;
        if (!startup && canReset) {
            const dgui::DguiVec2 dismissMax{continueMin.x - 8.0F, continueMax.y};
            auto dismissWidthResult = ResolveProjectManagerTextButtonWidth(
                88.0F, TextSize(context.fonts.ui, "Dismiss").x, kTextButtonHorizontalPadding);
            if (dismissWidthResult.IsErr()) {
                return Result<void>::Err(std::move(dismissWidthResult).TakeError());
            }
            const dgui::DguiVec2 dismissMin{dismissMax.x - dismissWidthResult.Unwrap(),
                                            continueMin.y};
            auto dismiss = TextButton(context, "pm_operation_feedback_dismiss", "Dismiss",
                                      dismissMin, dismissMax, ButtonTone::Secondary);
            if (dismiss.IsErr()) {
                return Result<void>::Err(std::move(dismiss).TakeError());
            }
            dismissClicked = dismiss.Unwrap();
        }
        auto escape = EscapePressed(context);
        if (escape.IsErr()) {
            return Result<void>::Err(std::move(escape).TakeError());
        }
        if (!startup && canReset && continueButton.Unwrap()) {
            OpenConfirmationModal(state, ProjectManagerConfirmation::ResetRecentProjects, -1);
        }
        if (header.Unwrap().closeClicked || escape.Unwrap().pressed || continueButton.Unwrap() ||
            dismissClicked) {
            open = false;
            auto closed = CloseCurrentPopup(context);
            if (closed.IsErr()) {
                return closed;
            }
        }
    }
    CloseDguiScope(modalScope, result);
    CloseDguiScope(modalStyle, result);
    auto popupOpen = IsPopupOpen(context, popupId);
    if (popupOpen.IsErr()) {
        return Result<void>::Err(std::move(popupOpen).TakeError());
    }
    if (!popupOpen.Unwrap()) {
        open = false;
    }
    return result;
}

[[nodiscard]] auto DrawNavigation(const DrawContext& context, const dgui::DguiVec2& origin,
                                  const ProjectManagerSurfaceLayout& layout,
                                  ProjectManagerSurfaceState& state) -> Result<void> {
    const dgui::DguiVec2 min = Min(origin, layout.navigation);
    const dgui::DguiVec2 max = Max(origin, layout.navigation);
    constexpr ProjectManagerNavigationTabDesc kTabs[] = {
        {"pm_visual_projects", "Projects", 150.0F, 0},
        {"pm_visual_templates", "Templates", 146.0F, 1},
    };
    auto navigation =
        DrawProjectManagerNavigation(Controls(context), ProjectManagerNavigationDesc{
                                                            .min = min,
                                                            .max = max,
                                                            .tabs = kTabs,
                                                            .outerMargin = layout.outerMargin,
                                                            .activeTab = state.activeTab,
                                                        });
    if (navigation.IsErr()) {
        return Result<void>::Err(std::move(navigation).TakeError());
    }
    state.activeTab = navigation.Unwrap().activeTab;
    if (navigation.Unwrap().settingsClicked) {
        state.settingsOpen = true;
    }
    return Result<void>::Ok();
}

[[nodiscard]] auto DrawProjectToolbar(const DrawContext& context, const dgui::DguiVec2& origin,
                                      const ProjectManagerSurfaceLayout& layout,
                                      const ProjectManagerContentView& content,
                                      ProjectManagerSurfaceState& state,
                                      ProjectManagerSurfaceResult& surfaceResult) -> Result<void> {
    const dgui::DguiVec2 min = Min(origin, layout.toolbar);
    const dgui::DguiVec2 max = Max(origin, layout.toolbar);
    const ProjectManagerToolbarActionDesc actions[] = {
        {.stableId = "pm_visual_new",
         .label = "New Project",
         .iconRole = ui_theme::EditorIconRole::ProjectManagerNewProject,
         .width = 164.0F,
         .iconTone = ButtonIconTone::Accent,
         .enabled = content.capabilities.newProject},
        {.stableId = "pm_visual_import",
         .label = "Import",
         .iconRole = ui_theme::EditorIconRole::ProjectManagerImport,
         .width = 124.0F,
         .enabled = content.capabilities.importProject},
        {.stableId = "pm_visual_scan",
         .label = content.scanInProgress ? "Cancel Scan" : "Scan Folder",
         .iconRole = ui_theme::EditorIconRole::ProjectManagerScanFolder,
         .width = 164.0F,
         .enabled = content.scanInProgress || content.capabilities.scanFolder},
    };
    auto toolbar = DrawProjectManagerProjectToolbar(
        Controls(context), ProjectManagerProjectToolbarDesc{
                               .min = min,
                               .max = max,
                               .actions = actions,
                               .responsiveClass = layout.responsiveClass,
                               .outerMargin = layout.outerMargin,
                               .searchBuffer = state.searchBuffer,
                               .searchBufferSize = sizeof(state.searchBuffer),
                               .sortPreset = state.sortPreset,
                               .sortItems = content.projectSortItems,
                           });
    if (toolbar.IsErr()) {
        return Result<void>::Err(std::move(toolbar).TakeError());
    }
    state.sortPreset = toolbar.Unwrap().sortPreset;
    detail::AppendProjectManagerToolbarIntents(toolbar.Unwrap(), content.scanInProgress,
                                               surfaceResult);
    if (toolbar.Unwrap().firstActionClicked) {
        OpenNewProjectModal(content, state, 0);
    }
    return Result<void>::Ok();
}

[[nodiscard]] auto DrawTemplateToolbar(const DrawContext& context, const dgui::DguiVec2& origin,
                                       const ProjectManagerSurfaceLayout& layout,
                                       ProjectManagerSurfaceState& state) -> Result<void> {
    const dgui::DguiVec2 min = Min(origin, layout.toolbar);
    const dgui::DguiVec2 max = Max(origin, layout.toolbar);
    auto toolbar = DrawProjectManagerTemplateToolbar(
        Controls(context), ProjectManagerTemplateToolbarDesc{
                               .min = min,
                               .max = max,
                               .responsiveClass = layout.responsiveClass,
                               .searchBuffer = state.templateSearchBuffer,
                               .searchBufferSize = sizeof(state.templateSearchBuffer),
                               .filter = state.templateFilter,
                           });
    if (toolbar.IsErr()) {
        return Result<void>::Err(std::move(toolbar).TakeError());
    }
    state.templateFilter = toolbar.Unwrap().filter;
    return Result<void>::Ok();
}

[[nodiscard]] auto DrawProjectRow(const DrawContext& context,
                                  const ProjectManagerSurfaceLayout& layout,
                                  const dgui::DguiVec2& min, const dgui::DguiVec2& max,
                                  const ProjectManagerProjectView& project, std::size_t index,
                                  ProjectManagerSurfaceState& state) -> Result<void> {
    std::array<ProjectManagerTagDesc, 4> tags{};
    for (std::size_t tagIndex = 0; tagIndex < project.tags.size(); ++tagIndex) {
        tags[tagIndex] = ProjectManagerTagDesc{
            .label = project.tags[tagIndex].label,
            .tone = project.tags[tagIndex].tone,
        };
    }
    auto row = DrawProjectManagerProjectRow(
        Controls(context),
        ProjectManagerProjectRowDesc{
            .stableId = project.stableId.data(),
            .name = project.name,
            .path = project.path,
            .meta = project.meta,
            .status = project.status,
            .statusTone = project.statusTone,
            .tags = std::span<const ProjectManagerTagDesc>{tags.data(), project.tags.size()},
            .min = min,
            .max = max,
            .responsiveClass = layout.responsiveClass,
            .thumbnailSize = layout.thumbnailSize,
            .favorite = project.favorite,
            .missingPath = project.missingPath,
            .selected = state.selectedIndex == static_cast<int>(index),
            .showLowPriorityMeta = layout.showLowPriorityMeta,
        });
    if (row.IsErr()) {
        return Result<void>::Err(std::move(row).TakeError());
    }
    if (row.Unwrap().clicked) {
        state.selectedIndex = static_cast<int>(index);
        if (layout.detailIsDrawer) {
            state.detailDrawerOpen = true;
        }
    }
    return Result<void>::Ok();
}

[[nodiscard]] auto DrawProjectList(const DrawContext& context, const dgui::DguiVec2& origin,
                                   const ProjectManagerSurfaceLayout& layout,
                                   const ProjectManagerContentView& content,
                                   std::span<const std::size_t> visible,
                                   ProjectManagerSurfaceState& state) -> Result<void> {
    const dgui::DguiVec2 min = Min(origin, layout.projectList);
    const dgui::DguiVec2 max = Max(origin, layout.projectList);
    DrawProjectManagerPanelFrame(Controls(context), min, max, false);
    auto cursor = SetCanvasCursor(context, min);
    if (cursor.IsErr()) {
        return cursor;
    }
    auto childStyleResult = dgui::DguiStyleScope::Begin(
        *context.dgui, dgui::DguiStyleScopeDesc{
                           .preset = dgui::DguiStylePreset::ChildList,
                           .padding = dgui::DguiVec2{0.0F, 0.0F},
                           .firstColor = context.colors.modal,
                           .secondColor = context.colors.modalSidebarInset,
                           .thirdColor = context.colors.scrollbarGrab,
                           .fourthColor = context.colors.modalAccentHover,
                       });
    if (childStyleResult.IsErr()) {
        return Result<void>::Err(std::move(childStyleResult).TakeError());
    }
    auto childStyle = std::move(childStyleResult).Unwrap();
    auto result = Result<void>::Ok();
    auto childScopeResult = dgui::DguiChildScope::Begin(
        *context.dgui, dgui::DguiChildDesc{
                           .stableId = "pm_visual_project_list",
                           .size = dgui::DguiVec2{max.x - min.x, max.y - min.y},
                           .border = false,
                           .verticalScrollbarSemanticTarget = "pm.project_list.scrollbar.thumb",
                       });
    if (childScopeResult.IsErr()) {
        return Result<void>::Err(std::move(childScopeResult).TakeError());
    }
    auto childScope = std::move(childScopeResult).Unwrap();
    if (childScope.IsVisible()) {
        const DrawContext& child = context;
        if (visible.empty()) {
            if (content.projects.empty()) {
                DrawEmptyState(context, "No recent projects",
                               "Create a new project or import an existing",
                               ".ductproj file to get started.", min, max);
            } else {
                DrawEmptyState(context, "No matching projects",
                               "Try a different project name or path.", {}, min, max);
            }
        }
        for (const std::size_t sourceIndex : visible) {
            const dgui::DguiVec2 rowMin = context.canvas.CursorScreenPosition();
            const float width = context.canvas.ContentRegionAvailable().x;
            const dgui::DguiVec2 rowMax{rowMin.x + width, rowMin.y + layout.projectRowHeight};
            auto row = DrawProjectRow(child, layout, rowMin, rowMax, content.projects[sourceIndex],
                                      sourceIndex, state);
            if (row.IsErr()) {
                result = Result<void>::Err(std::move(row).TakeError());
                break;
            }
            auto dummy = AddCanvasDummy(context, dgui::DguiVec2{0.0F, layout.projectRowGap});
            if (dummy.IsErr()) {
                result = dummy;
                break;
            }
        }
    }
    CloseDguiScope(childScope, result);
    CloseDguiScope(childStyle, result);
    return result;
}

[[nodiscard]] auto DrawDetailPanel(const DrawContext& context, const dgui::DguiVec2& origin,
                                   const ProjectManagerSurfaceLayout& layout,
                                   const ProjectManagerContentView& content,
                                   ProjectManagerSurfaceState& state,
                                   ProjectManagerSurfaceResult& surfaceResult) -> Result<void> {
    if (layout.detailIsDrawer && !state.detailDrawerOpen) {
        return Result<void>::Ok();
    }
    const dgui::DguiVec2 min = Min(origin, layout.detailPanel);
    const dgui::DguiVec2 max = Max(origin, layout.detailPanel);
    if (content.projects.empty() || state.selectedIndex < 0) {
        DrawProjectManagerPanelFrame(Controls(context), min, max);
        if (content.projects.empty()) {
            DrawEmptyState(context, "No project selected", "Project details will appear here.", {},
                           min, max);
        } else {
            DrawEmptyState(context, "No project selected",
                           "Choose a visible project to view details.", {}, min, max);
        }
        return Result<void>::Ok();
    }
    const int selected =
        std::clamp(state.selectedIndex, 0, static_cast<int>(content.projects.size()) - 1);
    const ProjectManagerProjectView& project = content.projects[static_cast<std::size_t>(selected)];
    auto detail = DrawProjectManagerProjectDetail(
        Controls(context), ProjectManagerProjectDetailDesc{
                               .name = project.name,
                               .path = project.path,
                               .engineVersion = project.engineVersion,
                               .created = project.created,
                               .lastEdited = project.lastEdited,
                               .projectType = project.projectType,
                               .min = min,
                               .max = max,
                               .drawerMaskMin = dgui::DguiVec2{origin.x, min.y},
                               .drawerMaskMax = dgui::DguiVec2{min.x, max.y},
                               .drawer = layout.detailIsDrawer,
                               .openProjectEnabled = content.capabilities.openProject,
                               .openProjectFolderEnabled = content.capabilities.openProjectFolder,
                               .duplicateProjectEnabled = content.capabilities.duplicateProject,
                               .saveTemplateEnabled = content.capabilities.saveProjectAsTemplate,
                               .renameProjectEnabled = content.capabilities.renameProject,
                               .removeProjectEnabled = content.capabilities.removeProject,
                           });
    if (detail.IsErr()) {
        return Result<void>::Err(std::move(detail).TakeError());
    }
    if (detail.Unwrap().closeDrawer) {
        state.detailDrawerOpen = false;
    }
    detail::AppendProjectManagerProjectDetailIntents(detail.Unwrap(), project.stableId,
                                                     surfaceResult);
    if (detail.Unwrap().saveTemplateClicked) {
        OpenSaveTemplateModal(content, state, selected);
    }
    if (detail.Unwrap().removeProjectClicked) {
        OpenConfirmationModal(state, ProjectManagerConfirmation::RemoveProject, selected);
    }
    return Result<void>::Ok();
}

[[nodiscard]] auto DrawTemplateCard(const DrawContext& context,
                                    const ProjectManagerSurfaceLayout& layout,
                                    const dgui::DguiVec2& min, const dgui::DguiVec2& max,
                                    float previewHeight, const ProjectManagerTemplateView& item,
                                    std::size_t index, ProjectManagerSurfaceState& state)
    -> Result<void> {
    std::array<ProjectManagerTagDesc, 2> tags{};
    for (std::size_t tagIndex = 0; tagIndex < item.tags.size(); ++tagIndex) {
        tags[tagIndex] = ProjectManagerTagDesc{
            .label = item.tags[tagIndex].label,
            .tone = item.tags[tagIndex].tone,
        };
    }
    auto card = DrawProjectManagerTemplateCard(
        Controls(context),
        ProjectManagerTemplateCardDesc{
            .stableId = item.stableId.data(),
            .name = item.name,
            .descriptionLine1 = item.descriptionLine1,
            .descriptionLine2 = item.descriptionLine2,
            .tags = std::span<const ProjectManagerTagDesc>{tags.data(), item.tags.size()},
            .min = min,
            .max = max,
            .previewHeight = previewHeight,
            .selected = state.selectedTemplateIndex == static_cast<int>(index),
        });
    if (card.IsErr()) {
        return Result<void>::Err(std::move(card).TakeError());
    }
    if (card.Unwrap().clicked) {
        state.selectedTemplateIndex = static_cast<int>(index);
        if (layout.detailIsDrawer) {
            state.detailDrawerOpen = true;
        }
    }
    return Result<void>::Ok();
}

[[nodiscard]] auto DrawTemplateList(const DrawContext& context, const dgui::DguiVec2& origin,
                                    const ProjectManagerSurfaceLayout& layout,
                                    const ProjectManagerContentView& content,
                                    ProjectManagerSurfaceState& state,
                                    std::span<const std::size_t> visible) -> Result<void> {
    const dgui::DguiVec2 min = Min(origin, layout.projectList);
    const dgui::DguiVec2 max = Max(origin, layout.projectList);
    DrawProjectManagerPanelFrame(Controls(context), min, max);

    auto cursor = SetCanvasCursor(context, min);
    if (cursor.IsErr()) {
        return cursor;
    }
    auto childStyleResult = dgui::DguiStyleScope::Begin(
        *context.dgui, dgui::DguiStyleScopeDesc{
                           .preset = dgui::DguiStylePreset::ChildList,
                           .padding = dgui::DguiVec2{12.0F, 12.0F},
                           .firstColor = context.colors.modal,
                           .secondColor = context.colors.modalSidebarInset,
                           .thirdColor = context.colors.scrollbarGrab,
                           .fourthColor = context.colors.modalAccentHover,
                       });
    if (childStyleResult.IsErr()) {
        return Result<void>::Err(std::move(childStyleResult).TakeError());
    }
    auto childStyle = std::move(childStyleResult).Unwrap();
    auto result = Result<void>::Ok();
    auto childScopeResult = dgui::DguiChildScope::Begin(
        *context.dgui, dgui::DguiChildDesc{
                           .stableId = "pm_visual_template_list",
                           .size = dgui::DguiVec2{max.x - min.x, max.y - min.y},
                           .border = false,
                       });
    if (childScopeResult.IsErr()) {
        return Result<void>::Err(std::move(childScopeResult).TakeError());
    }
    auto childScope = std::move(childScopeResult).Unwrap();
    if (childScope.IsVisible()) {
        const DrawContext& child = context;

        const dgui::DguiVec2 gridOrigin = context.canvas.CursorScreenPosition();
        constexpr float kCardGap = 10.0F;
        const int columns =
            layout.responsiveClass == ui::ProjectManagerResponsiveClass::Wide ? 3 : 2;
        const float availableWidth = context.canvas.ContentRegionAvailable().x;
        const float cardWidth = (availableWidth - kCardGap * static_cast<float>(columns - 1)) /
                                static_cast<float>(columns);
        auto previewHeight = ResolveProjectManagerTemplatePreviewHeight(cardWidth - 20.0F);
        if (previewHeight.IsErr()) {
            result = Result<void>::Err(std::move(previewHeight).TakeError());
        } else {
            const float cardHeight = previewHeight.Unwrap() + 140.0F;
            for (std::size_t visibleIndex = 0; visibleIndex < visible.size(); ++visibleIndex) {
                const int column =
                    static_cast<int>(visibleIndex % static_cast<std::size_t>(columns));
                const int row = static_cast<int>(visibleIndex / static_cast<std::size_t>(columns));
                const dgui::DguiVec2 cardMin{
                    gridOrigin.x + static_cast<float>(column) * (cardWidth + kCardGap),
                    gridOrigin.y + static_cast<float>(row) * (cardHeight + kCardGap)};
                const dgui::DguiVec2 cardMax{cardMin.x + cardWidth, cardMin.y + cardHeight};
                const std::size_t itemIndex = visible[visibleIndex];
                auto card =
                    DrawTemplateCard(child, layout, cardMin, cardMax, previewHeight.Unwrap(),
                                     content.templates[itemIndex], itemIndex, state);
                if (card.IsErr()) {
                    result = Result<void>::Err(std::move(card).TakeError());
                    break;
                }
            }
            if (visible.empty()) {
                DrawProjectManagerCenteredMessage(
                    Controls(child), "No matching templates",
                    dgui::DguiVec2{gridOrigin.x, gridOrigin.y + 48.0F},
                    dgui::DguiVec2{gridOrigin.x + availableWidth, gridOrigin.y + 48.0F});
            }
            const std::size_t rowCount = (visible.size() + static_cast<std::size_t>(columns) - 1U) /
                                         static_cast<std::size_t>(columns);
            auto scrollCursor = SetCanvasCursor(context, gridOrigin);
            if (scrollCursor.IsErr()) {
                result = scrollCursor;
            } else {
                auto dummy = AddCanvasDummy(
                    context, dgui::DguiVec2{availableWidth, static_cast<float>(rowCount) *
                                                                (cardHeight + kCardGap)});
                if (dummy.IsErr()) {
                    result = dummy;
                }
            }
        }
    }
    CloseDguiScope(childScope, result);
    CloseDguiScope(childStyle, result);
    return result;
}

[[nodiscard]] auto DrawTemplateDetailPanel(const DrawContext& context, const dgui::DguiVec2& origin,
                                           const ProjectManagerSurfaceLayout& layout,
                                           const ProjectManagerContentView& content,
                                           ProjectManagerSurfaceState& state,
                                           const ProjectManagerTemplateView* item,
                                           ProjectManagerSurfaceResult& surfaceResult)
    -> Result<void> {
    if (layout.detailIsDrawer && !state.detailDrawerOpen) {
        return Result<void>::Ok();
    }
    const dgui::DguiVec2 min = Min(origin, layout.detailPanel);
    const dgui::DguiVec2 max = Max(origin, layout.detailPanel);
    auto detail = DrawProjectManagerTemplateDetail(
        Controls(context),
        ProjectManagerTemplateDetailDesc{
            .name = item == nullptr ? std::string_view{} : item->name,
            .category = item == nullptr ? std::string_view{} : item->category,
            .descriptionLine1 = item == nullptr ? std::string_view{} : item->descriptionLine1,
            .descriptionLine2 = item == nullptr ? std::string_view{} : item->descriptionLine2,
            .engineVersion = item == nullptr ? std::string_view{} : item->engineVersion,
            .includes = item == nullptr ? std::span<const std::string_view>{} : item->includes,
            .min = min,
            .max = max,
            .drawerMaskMin = dgui::DguiVec2{origin.x, min.y},
            .drawerMaskMax = dgui::DguiVec2{min.x, max.y},
            .hasTemplate = item != nullptr,
            .customTemplate =
                item != nullptr && item->source == ProjectManagerTemplateSource::Custom,
            .drawer = layout.detailIsDrawer,
            .createProjectEnabled = content.capabilities.createProject,
            .openTemplateFolderEnabled = content.capabilities.openTemplateFolder,
            .deleteTemplateEnabled = content.capabilities.deleteTemplate,
        });
    if (detail.IsErr()) {
        return Result<void>::Err(std::move(detail).TakeError());
    }
    if (detail.Unwrap().closeDrawer) {
        state.detailDrawerOpen = false;
    }
    if (detail.Unwrap().openTemplateFolderClicked) {
        if (item == nullptr) {
            return Result<void>::Err(
                ErrorCode::InvalidData,
                "ProjectManager surface template folder action requires a selected template",
                duct::ErrorSubsystem::Editor);
        }
        detail::AppendProjectManagerTemplateDetailIntents(detail.Unwrap(), item->stableId,
                                                          surfaceResult);
    }
    if (detail.Unwrap().createProjectClicked) {
        OpenNewProjectModal(content, state, state.selectedTemplateIndex);
    }
    if (detail.Unwrap().deleteTemplateClicked) {
        OpenConfirmationModal(state, ProjectManagerConfirmation::DeleteCustomTemplate,
                              state.selectedTemplateIndex);
    }
    return Result<void>::Ok();
}

[[nodiscard]] auto DrawTemplates(const DrawContext& context, const dgui::DguiVec2& origin,
                                 const ProjectManagerSurfaceLayout& layout,
                                 const ProjectManagerContentView& content,
                                 ProjectManagerSurfaceState& state,
                                 ProjectManagerSurfaceResult& surfaceResult) -> Result<void> {
    state.selectedTemplateIndex =
        std::clamp(state.selectedTemplateIndex, 0, static_cast<int>(content.templates.size()) - 1);
    std::vector<std::size_t> visible;
    visible.reserve(content.templates.size());
    for (std::size_t index = 0; index < content.templates.size(); ++index) {
        if (TemplateMatches(content.templates[index], state.templateFilter,
                            state.templateSearchBuffer)) {
            visible.push_back(index);
        }
    }

    const auto selected = static_cast<std::size_t>(state.selectedTemplateIndex);
    const bool selectedVisible =
        std::find(visible.begin(), visible.end(), selected) != visible.end();
    if (!selectedVisible && !visible.empty()) {
        state.selectedTemplateIndex = static_cast<int>(visible.front());
    }
    const ProjectManagerTemplateView* detail =
        visible.empty() ? nullptr
                        : &content.templates[static_cast<std::size_t>(state.selectedTemplateIndex)];

    auto list = DrawTemplateList(context, origin, layout, content, state, visible);
    if (list.IsErr()) {
        return list;
    }
    return DrawTemplateDetailPanel(context, origin, layout, content, state, detail, surfaceResult);
}

[[nodiscard]] auto DrawStatusBar(const DrawContext& context, const dgui::DguiVec2& origin,
                                 const ProjectManagerSurfaceLayout& layout,
                                 const ProjectManagerSummaryView& summary,
                                 const ProjectManagerCapabilityView& capabilities,
                                 const ProjectManagerSurfaceState& state,
                                 ProjectManagerSurfaceResult& surfaceResult) -> Result<void> {
    const dgui::DguiVec2 min = Min(origin, layout.statusBar);
    const dgui::DguiVec2 max = Max(origin, layout.statusBar);
    auto status = DrawProjectManagerStatusBar(
        Controls(context), ProjectManagerStatusBarDesc{
                               .min = min,
                               .max = max,
                               .responsiveClass = layout.responsiveClass,
                               .outerMargin = layout.outerMargin,
                               .activeTab = state.activeTab,
                               .engineText = summary.statusEngineText,
                               .projectCountText = summary.projectCountText,
                               .lastScanText = summary.lastScanText,
                               .updateActionLabel = summary.updateActionLabel,
                               .templateCountText = summary.templateCountText,
                               .updateActionEnabled = capabilities.checkForUpdates,
                           });
    if (status.IsErr()) {
        return Result<void>::Err(std::move(status).TakeError());
    }
    detail::AppendProjectManagerStatusBarIntents(status.Unwrap(), surfaceResult);
    return Result<void>::Ok();
}

} // namespace

auto DrawProjectManagerChrome(dgui::DguiFrame& frame, const ProjectManagerSurfaceFonts& fonts,
                              const ProjectManagerChromeDesc& desc)
    -> Result<ProjectManagerChromeResult> {
    auto contextResult = MakeDrawContext(frame, fonts);
    if (contextResult.IsErr()) {
        return Result<ProjectManagerChromeResult>::Err(std::move(contextResult).TakeError());
    }
    const DrawContext context = std::move(contextResult).Unwrap();
    const dgui::DguiVec2 windowOrigin = context.canvas.WindowPosition();
    const dgui::DguiVec2 windowSize = context.canvas.WindowSize();
    auto valid = ValidateChromeDesc(desc, windowSize);
    if (valid.IsErr()) {
        return Result<ProjectManagerChromeResult>::Err(std::move(valid).TakeError());
    }

    const dgui::DguiVec2 chromeMax{windowOrigin.x + windowSize.x, windowOrigin.y + desc.height};
    context.canvas.AddRectFilled(windowOrigin, chromeMax, context.colors.chrome).Unwrap();
    context.canvas
        .AddLine(dgui::DguiVec2{windowOrigin.x, chromeMax.y},
                 dgui::DguiVec2{chromeMax.x, chromeMax.y}, context.colors.border)
        .Unwrap();

    const float brandX = windowOrigin.x + kProjectManagerChromeBrandInset;
    auto logo = Icon(context, ui_theme::EditorIconRole::DuctLogo,
                     dgui::DguiVec2{brandX, windowOrigin.y + 8.0F},
                     dgui::DguiVec2{brandX + kProjectManagerChromeLogoSize,
                                    windowOrigin.y + 8.0F + kProjectManagerChromeLogoSize},
                     0xFFFFFFFFU);
    if (logo.IsErr()) {
        return Result<ProjectManagerChromeResult>::Err(std::move(logo).TakeError());
    }
    const dgui::DguiVec2 wordmarkMin{brandX + 58.0F, windowOrigin.y + 22.0F};
    auto wordmark = Icon(context, ui_theme::EditorIconRole::DuctWordmark, wordmarkMin,
                         dgui::DguiVec2{wordmarkMin.x + kProjectManagerChromeWordmarkWidth,
                                        wordmarkMin.y + kProjectManagerChromeWordmarkHeight},
                         0xFFFFFFFFU);
    if (wordmark.IsErr()) {
        return Result<ProjectManagerChromeResult>::Err(std::move(wordmark).TakeError());
    }
    Text(context.canvas, context.fonts.ui, dgui::DguiVec2{brandX + 192.0F, windowOrigin.y + 22.0F},
         context.colors.secondary, "Project Manager");

    const float buttonY = windowOrigin.y;
    const float closeX = windowOrigin.x + windowSize.x - kProjectManagerChromeButtonWidth;
    const float maximizeX = closeX - kProjectManagerChromeButtonWidth;
    const float minimizeX = maximizeX - kProjectManagerChromeButtonWidth;

    ProjectManagerChromeResult result{};
    auto minimize = DrawChromeButton(
        context, "pm.chrome.minimize", ui_theme::EditorIconRole::ChromeMinimize,
        dgui::DguiVec2{minimizeX, buttonY}, desc.height, context.colors.controlHover);
    if (minimize.IsErr()) {
        return Result<ProjectManagerChromeResult>::Err(std::move(minimize).TakeError());
    }
    result.minimize = minimize.Unwrap();

    auto maximize = DrawChromeButton(context, "pm.chrome.maximize",
                                     desc.maximized ? ui_theme::EditorIconRole::ChromeUnmaximize
                                                    : ui_theme::EditorIconRole::ChromeMaximize,
                                     dgui::DguiVec2{maximizeX, buttonY}, desc.height,
                                     context.colors.controlHover);
    if (maximize.IsErr()) {
        return Result<ProjectManagerChromeResult>::Err(std::move(maximize).TakeError());
    }
    result.maximizeOrRestore = maximize.Unwrap();

    auto close =
        DrawChromeButton(context, "pm.chrome.close", ui_theme::EditorIconRole::ChromeClose,
                         dgui::DguiVec2{closeX, buttonY}, desc.height, context.colors.dangerHover);
    if (close.IsErr()) {
        return Result<ProjectManagerChromeResult>::Err(std::move(close).TakeError());
    }
    result.close = close.Unwrap();
    return Result<ProjectManagerChromeResult>::Ok(result);
}

auto DrawProjectManagerSurface(dgui::DguiFrame& frame, const ProjectManagerSurfaceFonts& fonts,
                               const ProjectManagerContentView& content,
                               ProjectManagerSurfaceState& state,
                               std::optional<ProjectManagerStartupErrorView> startupError,
                               float contentTopInset,
                               std::optional<ProjectManagerOperationFeedbackView> operationFeedback)
    -> Result<ProjectManagerSurfaceResult> {
    if (auto validation = ValidateProjectManagerContentView(content); validation.IsErr()) {
        return Result<ProjectManagerSurfaceResult>::Err(std::move(validation).TakeError());
    }
    auto contextResult = MakeDrawContext(frame, fonts);
    if (contextResult.IsErr()) {
        return Result<ProjectManagerSurfaceResult>::Err(std::move(contextResult).TakeError());
    }
    const DrawContext context = std::move(contextResult).Unwrap();
    const dgui::DguiVec2 windowOrigin = context.canvas.WindowPosition();
    const dgui::DguiVec2 windowSize = context.canvas.WindowSize();
    if (!std::isfinite(contentTopInset) || contentTopInset < 0.0F ||
        contentTopInset >= windowSize.y) {
        return Result<ProjectManagerSurfaceResult>::Err(
            ErrorCode::InvalidData, "ProjectManager surface content inset is invalid",
            duct::ErrorSubsystem::Editor);
    }
    const dgui::DguiVec2 origin{windowOrigin.x, windowOrigin.y + contentTopInset};
    const dgui::DguiVec2 size{windowSize.x, windowSize.y - contentTopInset};
    auto layoutResult = ResolveProjectManagerSurfaceLayout(size.x, size.y);
    if (layoutResult.IsErr()) {
        return Result<ProjectManagerSurfaceResult>::Err(std::move(layoutResult).TakeError());
    }
    const auto layout = layoutResult.Unwrap();
    state.activeTab = std::clamp(state.activeTab, 0, 1);
    if (content.projects.empty()) {
        state.selectedIndex = -1;
        state.detailDrawerOpen = false;
    } else {
        state.selectedIndex =
            std::clamp(state.selectedIndex, 0, static_cast<int>(content.projects.size()) - 1);
    }
    ProjectManagerSurfaceResult surfaceResult{};

    context.canvas
        .AddRectFilled(origin, dgui::DguiVec2{origin.x + size.x, origin.y + size.y},
                       context.colors.canvas)
        .Unwrap();
    auto navigation = DrawNavigation(context, origin, layout, state);
    if (navigation.IsErr()) {
        return Result<ProjectManagerSurfaceResult>::Err(std::move(navigation).TakeError());
    }
    auto toolbar = state.activeTab == 0
                       ? DrawProjectToolbar(context, origin, layout, content, state, surfaceResult)
                       : DrawTemplateToolbar(context, origin, layout, state);
    if (toolbar.IsErr()) {
        return Result<ProjectManagerSurfaceResult>::Err(std::move(toolbar).TakeError());
    }
    if (state.activeTab == 0) {
        auto projection = ResolveProjectManagerProjectProjection(
            content.projects, state.searchBuffer, state.sortPreset, state.selectedIndex);
        if (projection.IsErr()) {
            return Result<ProjectManagerSurfaceResult>::Err(std::move(projection).TakeError());
        }
        state.selectedIndex = projection.Unwrap().selectedSourceIndex;
        auto list = DrawProjectList(context, origin, layout, content,
                                    projection.Unwrap().visibleSourceIndices, state);
        if (list.IsErr()) {
            return Result<ProjectManagerSurfaceResult>::Err(std::move(list).TakeError());
        }
        auto detail = DrawDetailPanel(context, origin, layout, content, state, surfaceResult);
        if (detail.IsErr()) {
            return Result<ProjectManagerSurfaceResult>::Err(std::move(detail).TakeError());
        }
    } else {
        auto templates = DrawTemplates(context, origin, layout, content, state, surfaceResult);
        if (templates.IsErr()) {
            return Result<ProjectManagerSurfaceResult>::Err(std::move(templates).TakeError());
        }
    }
    auto status = DrawStatusBar(context, origin, layout, content.summary, content.capabilities,
                                state, surfaceResult);
    if (status.IsErr()) {
        return Result<ProjectManagerSurfaceResult>::Err(std::move(status).TakeError());
    }
    // The DGUI modal contract deliberately allows one active modal at a time.
    // Do not probe inactive modal IDs while another one is visible: that would
    // look like a replacement request to the runtime even though no visual
    // replacement is intended.
    const bool feedbackOpenAtDispatch = state.startupErrorOpen || state.operationFeedbackOpen;
    if (state.startupErrorOpen) {
        if (!startupError.has_value()) {
            return Result<ProjectManagerSurfaceResult>::Err(
                ErrorCode::InvalidData,
                "ProjectManager startup error state requires presentation data",
                duct::ErrorSubsystem::Editor);
        }
        auto startup = DrawFeedbackModal(context, origin, size,
                                         ProjectManagerOperationFeedbackView{
                                             .title = "Project Couldn't Open",
                                             .summary = startupError->summary,
                                             .detail = startupError->detail,
                                         },
                                         true, state);
        if (startup.IsErr()) {
            return Result<ProjectManagerSurfaceResult>::Err(std::move(startup).TakeError());
        }
    } else if (state.operationFeedbackOpen) {
        if (!operationFeedback.has_value()) {
            return Result<ProjectManagerSurfaceResult>::Err(
                ErrorCode::InvalidData,
                "ProjectManager operation feedback state requires presentation data",
                duct::ErrorSubsystem::Editor);
        }
        auto feedback = DrawFeedbackModal(context, origin, size, *operationFeedback, false, state);
        if (feedback.IsErr()) {
            return Result<ProjectManagerSurfaceResult>::Err(std::move(feedback).TakeError());
        }
    } else if (state.settingsOpen) {
        auto settings = DrawSettingsModal(context, origin, size, state, surfaceResult);
        if (settings.IsErr()) {
            return Result<ProjectManagerSurfaceResult>::Err(std::move(settings).TakeError());
        }
    }
    if (!feedbackOpenAtDispatch && state.newProjectOpen) {
        auto newProject = DrawNewProjectModal(context, origin, size, content, state, surfaceResult);
        if (newProject.IsErr()) {
            return Result<ProjectManagerSurfaceResult>::Err(std::move(newProject).TakeError());
        }
    }
    if (!feedbackOpenAtDispatch && state.saveTemplateOpen) {
        auto saveTemplate =
            DrawSaveTemplateModal(context, origin, size, content, state, surfaceResult);
        if (saveTemplate.IsErr()) {
            return Result<ProjectManagerSurfaceResult>::Err(std::move(saveTemplate).TakeError());
        }
    }
    if (!feedbackOpenAtDispatch && state.confirmationOpen) {
        auto confirmation =
            DrawConfirmationModal(context, origin, size, content, state, surfaceResult);
        if (confirmation.IsErr()) {
            return Result<ProjectManagerSurfaceResult>::Err(std::move(confirmation).TakeError());
        }
    }
    return Result<ProjectManagerSurfaceResult>::Ok(std::move(surfaceResult));
}

} // namespace duct::editor
