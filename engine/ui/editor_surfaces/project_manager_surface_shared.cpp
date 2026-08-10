#include "engine/ui/editor_surfaces/project_manager_surface_internal.h"

#include "engine/core/error/error_code.h"
#include "engine/ui/ui_runtime/ui_icon_registry.h"
#include "engine/ui/ui_theme/generated/editor_icon_roles.generated.h"
#include "engine/ui/ui_theme/ui_theme.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstddef>
#include <string>
#include <string_view>
#include <utility>

namespace duct::editor::detail {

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

[[nodiscard]] auto
DrawStructuredModalShell(const DrawContext& context, const char* closeStableId,
                         std::string_view title, const dgui::DguiVec2& min,
                         const dgui::DguiVec2& max, const dgui::DguiVec2& headerMax,
                         const dgui::DguiVec2& footerMin, float headerDividerOffsetY)
    -> Result<editor_widgets::DuctStructuredModalResult> {
    return editor_widgets::DuctStructuredModal(
        *context.dgui, context.canvas,
        {
            .id = {.value = closeStableId},
            .title = title,
            .modalRect = {.min = min, .max = max},
            .headerRect = {.min = min, .max = headerMax},
            .bodyRect = {.min = {.x = min.x, .y = headerMax.y},
                         .max = {.x = max.x, .y = footerMin.y}},
            .footerRect = {.min = footerMin, .max = max},
            .headerDividerOffsetY = headerDividerOffsetY,
        });
}

[[nodiscard]] auto ActionButton(const DrawContext& context, const char* id, std::string_view label,
                                ui_theme::EditorIconRole role, const dgui::DguiVec2& min,
                                const dgui::DguiVec2& max, ButtonTone tone,
                                ButtonContentLayout contentLayout, bool drawIcon) -> Result<bool> {
    return DrawProjectManagerActionButton(Controls(context), ProjectManagerActionButtonDesc{
                                                                 .stableId = id,
                                                                 .label = label,
                                                                 .iconRole = role,
                                                                 .min = min,
                                                                 .max = max,
                                                                 .tone = tone,
                                                                 .contentLayout = contentLayout,
                                                                 .drawIcon = drawIcon,
                                                             });
}

[[nodiscard]] auto TextAction(const DrawContext& context, const char* id, std::string_view label,
                              const dgui::DguiVec2& min, const dgui::DguiVec2& max, ButtonTone tone,
                              bool enabled, editor_widgets::DuctButtonDangerEmphasis dangerEmphasis)
    -> Result<bool> {
    return DrawProjectManagerTextAction(Controls(context), ProjectManagerTextActionDesc{
                                                               .stableId = id,
                                                               .label = label,
                                                               .min = min,
                                                               .max = max,
                                                               .tone = tone,
                                                               .dangerEmphasis = dangerEmphasis,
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

} // namespace duct::editor::detail
