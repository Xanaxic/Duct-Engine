#include "editor_settings_surface.h"

#include "engine/core/error/result_macros.h"
#include "engine/ui/dgui/dgui_controls.h"
#include "engine/ui/dgui/dgui_frame.h"
#include "engine/ui/dgui/dgui_input.h"
#include "engine/ui/editor_widgets/duct_button.h"
#include "engine/ui/editor_widgets/duct_compact_divider.h"
#include "engine/ui/editor_widgets/duct_number_field.h"
#include "engine/ui/editor_widgets/duct_raised_surface.h"
#include "engine/ui/editor_widgets/duct_row.h"
#include "engine/ui/editor_widgets/duct_scrollbar.h"
#include "engine/ui/editor_widgets/duct_search_field.h"
#include "engine/ui/editor_widgets/duct_segmented_control.h"
#include "engine/ui/editor_widgets/duct_structured_modal.h"
#include "engine/ui/editor_widgets/duct_tooltip.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <ranges>

namespace duct::editor::settings {
namespace {

using Color = ui_theme::ColorRole;
using Font = ui_theme::FontRole;
constexpr std::array kPages{Page::Rendering, Page::Project, Page::General, Page::Viewport};
constexpr std::array<std::string_view, kPages.size()> kNavLabels{"Rendering", "Project", "General",
                                                                 "Viewport"};
constexpr std::array kNavIcons{
    ui_theme::EditorIconRole::EditorShading, ui_theme::EditorIconRole::EditorProject,
    ui_theme::EditorIconRole::EditorSettings, ui_theme::EditorIconRole::EditorViewportLayout};
constexpr float kRowHeight = 35;
constexpr float kSearchRowHeight = 42;
constexpr float kHeadingHeight = 27;
constexpr float kSectionGap = 10;
constexpr float kControlHeight = 28;

auto Box(float x, float y, float w, float h) -> dgui::Rect {
    return {{x, y}, {x + w, y + h}};
}

auto IsProject(Page page) -> bool {
    return page == Page::Rendering || page == Page::Project;
}

auto Contains(dgui::Rect rect, dgui::Vec2 point) -> bool {
    return point.x >= rect.min.x && point.x < rect.max.x && point.y >= rect.min.y &&
           point.y < rect.max.y;
}

auto TextLine(const dgui::Context& ctx, dgui::Canvas& canvas, dgui::Rect rect,
              std::string_view text, Font role = Font::Small, Color tone = Color::TextPrimary,
              bool centered = false) -> Result<void> {
    if (text.empty())
        return Result<void>::Ok();
    DUCT_TRY_ASSIGN(const auto font, ctx.ResolveFont(role));
    DUCT_TRY_ASSIGN(const auto color, ctx.ResolveColor(tone));
    DUCT_TRY_ASSIGN(const auto size, canvas.MeasureText(font, text));
    const float x = centered ? rect.min.x + (rect.Width() - size.x) * 0.5F : rect.min.x;
    return canvas.AddTextClipped(font, {x, rect.min.y + (rect.Height() - size.y) * 0.5F}, color,
                                 text, rect.min, rect.max);
}

auto Tag(const dgui::Context& ctx, dgui::Canvas& canvas, dgui::Rect rect, std::string_view label,
         Color fillRole, Color borderRole, Color textRole, float scale) -> Result<void> {
    DUCT_TRY_ASSIGN(const auto fill, ctx.ResolveColor(fillRole));
    DUCT_TRY_ASSIGN(const auto border, ctx.ResolveColor(borderRole));
    DUCT_TRY(canvas.AddRectFilled(rect.min, rect.max, fill, 3 * scale));
    DUCT_TRY(canvas.AddRect(rect.min, rect.max, border, 3 * scale));
    return TextLine(ctx, canvas, rect, label, Font::Annotation, textRole, true);
}

struct HoverHint {
    dgui::Rect rect{};
    std::string_view label{};
    std::string_view message{};
};

auto Hint(const dgui::Context& ctx, const dgui::InputState& input, dgui::Rect rect, dgui::Id id,
          std::string_view label, std::string_view message, HoverHint& hint) -> Result<void> {
    if (message.empty())
        return Result<void>::Ok();
    DUCT_TRY_ASSIGN(const bool ready,
                    editor_widgets::TooltipReady(ctx, id,
                                                 input.pointerPositionValid &&
                                                     Contains(rect, input.pointerPosition)));
    if (ready)
        hint = {.rect = rect, .label = label, .message = message};
    return Result<void>::Ok();
}

auto DrawField(const dgui::Context& ctx, dgui::Canvas& canvas, const FieldModel& field,
               dgui::Rect row, const dgui::InputState& input, bool searching, bool projectOpen,
               bool escape, bool enter, ui_runtime::LayoutScale scale, DrawResult& result,
               bool& cancelledEdit, HoverHint& hint) -> Result<void> {
    const float s = scale.Value();
    const bool disabled = IsProject(field.page) && !projectOpen;
    const auto id = "editor.settings.field." + std::to_string(static_cast<int>(field.field));
    const float controlX = row.min.x + std::min(184 * s, row.Width() * 0.37F);
    const float railRight = row.max.x - 24 * s;
    const bool canShowRestart = field.field == Field::VSync || field.field == Field::Backend;
    const auto* choiceModel = std::get_if<Choice>(&field.control);
    const auto* textModel = std::get_if<Text>(&field.control);
    const float available = railRight - controlX - (canShowRestart ? 60 : 7) * s;
    const float width = choiceModel           ? (choiceModel->segmented ? 168 : 180) * s
                        : !textModel          ? 112 * s
                        : textModel->editable ? 210 * s
                                              : available;
    const float valueRight = controlX + std::min(width, available);
    const float resetX = valueRight + (field.restart ? 60.0F : 6.0F) * s;
    const auto label =
        Box(row.min.x, row.min.y, controlX - row.min.x - 10 * s, searching ? 24 * s : row.Height());
    const auto value = Box(controlX, row.min.y + (row.Height() - kControlHeight * s) * 0.5F,
                           valueRight - controlX, kControlHeight * s);
    // The group already names anti-aliasing; search results need the standalone field name.
    const auto caption = !searching && field.field == Field::AntiAliasing ? "Method" : field.label;
    DUCT_TRY(TextLine(ctx, canvas, label, caption, Font::Small,
                      disabled ? Color::TextDisabled : Color::TextSecondary));
    if (searching)
        DUCT_TRY(TextLine(ctx, canvas, Box(label.min.x, label.max.y - 1 * s, label.Width(), 13 * s),
                          PageLabel(field.page), Font::Body, Color::TextSecondary));
    if (value.Width() <= 8 * s)
        return Result<void>::Ok();

    if (const auto* choice = std::get_if<Choice>(&field.control)) {
        if (choice->segmented) {
            // The only segmented field is the approved binary AA choice.
            std::array<editor_widgets::SegmentOption, 2> segments{};
            for (std::size_t i = 0; i < segments.size(); ++i)
                segments[i] = {.id = choice->options[i].id,
                               .label = choice->options[i].label,
                               .selected = i == choice->selected};
            DUCT_TRY_ASSIGN(const auto font, ctx.ResolveFont(Font::Small));
            DUCT_TRY_ASSIGN(const auto picked, editor_widgets::SegmentedControl(
                                                   ctx, canvas, {id}, value, font, segments,
                                                   disabled, Color::SurfaceInset));
            if (picked.pressed)
                result.change = Edit{field.field, *picked.pressed};
        } else {
            DUCT_TRY_ASSIGN(
                const auto picked,
                editor_widgets::Select(ctx, canvas,
                                       {.id = {id},
                                        .rect = value,
                                        .options = choice->options,
                                        .selectedOption = choice->options[choice->selected].id,
                                        .fontRole = Font::Small,
                                        .disabled = disabled,
                                        .inset = true}));
            if (picked.committedOption) {
                const auto option = std::ranges::find_if(choice->options, [&](const auto& item) {
                    return item.id.value == picked.committedOption->value;
                });
                if (option != choice->options.end())
                    result.change = Edit{
                        field.field, static_cast<std::size_t>(option - choice->options.begin())};
            }
        }
    } else if (const auto* number = std::get_if<Number>(&field.control)) {
        DUCT_TRY_ASSIGN(const auto edit,
                        editor_widgets::NumberField(ctx, canvas,
                                                    {.id = {id},
                                                     .rect = value,
                                                     .value = number->value,
                                                     .precision = number->precision,
                                                     .step = number->step,
                                                     .minimum = number->minimum,
                                                     .maximum = number->maximum,
                                                     .font = Font::Small,
                                                     .disabled = disabled,
                                                     .displaySuffix = number->suffix,
                                                     .formChrome = true}));
        cancelledEdit |= edit.cancelled || (escape && edit.textEditing);
        if (edit.committed)
            result.change = Edit{field.field, static_cast<float>(edit.value)};
    } else {
        const auto& text = std::get<Text>(field.control);
        if (text.editable && !disabled) {
            DUCT_TRY_ASSIGN(const bool hovered, dgui::QueryPointerHover(ctx, value));
            DUCT_TRY(editor_widgets::DrawFormFieldSurface(ctx, canvas, value, 4 * s, hovered,
                                                          Color::SurfaceInset));
            if (!result.view.nameDraft)
                result.view.nameDraft = text.value;
            DUCT_TRY(dgui::SetCursorScreenPosition(ctx, value.min));
            DUCT_TRY_ASSIGN(auto style, dgui::StyleScope::Begin(
                                            ctx, {.preset = dgui::StylePreset::TransparentInput,
                                                  .padding = {6 * s, 6 * s}}));
            DUCT_TRY_ASSIGN(const auto edit, dgui::TextInput(ctx, {.id = {id},
                                                                   .value = &*result.view.nameDraft,
                                                                   .font = Font::Small,
                                                                   .width = value.Width()}));
            DUCT_TRY(style.End());
            if (edit.active)
                DUCT_TRY(editor_widgets::DrawFormFieldFocus(ctx, canvas, value, 4 * s));
            if (escape && (edit.active || edit.deactivated)) {
                result.view.nameDraft.reset();
                cancelledEdit = true;
            } else if (enter && edit.deactivated && *result.view.nameDraft != text.value) {
                result.change = Edit{field.field, std::move(*result.view.nameDraft)};
                result.view.nameDraft.reset();
            } else if (!edit.active) {
                result.view.nameDraft.reset();
            }
        } else if (!text.value.empty()) {
            DUCT_TRY_ASSIGN(const auto font, ctx.ResolveFont(Font::Small));
            DUCT_TRY_ASSIGN(const auto size, canvas.MeasureText(font, text.value));
            DUCT_TRY_ASSIGN(const auto paper, ctx.ResolveColor(Color::SurfaceReadout));
            const float pad = 5 * s;
            const auto strip =
                Box(value.min.x, value.min.y + 3 * s, std::min(value.Width(), size.x + 2 * pad),
                    value.Height() - 6 * s);
            DUCT_TRY(canvas.AddRectFilled(strip.min, strip.max, paper, 2 * s));
            DUCT_TRY(
                TextLine(ctx, canvas,
                         Box(strip.min.x + pad, strip.min.y, strip.Width() - pad, strip.Height()),
                         text.value, Font::Small, Color::TextOnReadout));
        }
    }

    if (field.canReset && !disabled) {
        const auto resetId = id + ".reset";
        const auto resetRect = Box(resetX, value.min.y, 24 * s, value.Height());
        DUCT_TRY_ASSIGN(
            const auto reset,
            editor_widgets::Button(ctx, canvas,
                                   {.id = {resetId},
                                    .rect = resetRect,
                                    .kind = editor_widgets::ButtonKind::AssetToolbar,
                                    .semantics = {.role = editor_widgets::ActionRole::Utility},
                                    .presentation = editor_widgets::ButtonPresentation::Icon,
                                    .iconRole = ui_theme::EditorIconRole::EditorUndo,
                                    .scale = scale}));
        if (reset.clicked)
            result.change = ResetField{field.field};
        DUCT_TRY(Hint(ctx, input, resetRect, {resetId}, "Reset to Default", "Restore this setting.",
                      hint));
    }
    if (field.restart)
        DUCT_TRY(Tag(ctx, canvas,
                     Box(value.max.x + 8 * s, value.min.y + (value.Height() - 18 * s) * 0.5F,
                         46 * s, 18 * s),
                     "Restart", Color::TagWarningFill, Color::TagWarningBorder,
                     Color::TagWarningText, s));
    const std::string_view reason =
        disabled ? "Open a project to change project settings." : field.tooltip;
    const auto hintId = id + ".hint";
    DUCT_TRY(Hint(ctx, input, Box(row.min.x, row.min.y, resetX - row.min.x, row.Height()), {hintId},
                  field.label, reason, hint));
    return Result<void>::Ok();
}

} // namespace

auto PageLabel(Page page) -> std::string_view {
    switch (page) {
    case Page::Rendering:
        return "Project / Rendering";
    case Page::Project:
        return "Project / Project";
    case Page::General:
        return "Editor / General";
    case Page::Viewport:
        return "Editor / Viewport";
    }
    return {};
}

auto Matches(const FieldModel& field, std::string_view query) -> bool {
    const auto contains = [](std::string_view text, std::string_view word) {
        return !std::ranges::search(text, word, [](unsigned char a, unsigned char b) {
                    return std::tolower(a) == std::tolower(b);
                }).empty();
    };
    const auto space = [](unsigned char c) { return std::isspace(c) != 0; };
    while (!query.empty()) {
        if (space(query.front())) {
            query.remove_prefix(1);
            continue;
        }
        const auto count =
            static_cast<std::size_t>(std::ranges::find_if(query, space) - query.begin());
        const auto word = query.substr(0, count);
        const auto* choice = std::get_if<Choice>(&field.control);
        if (!contains(field.label, word) && !contains(field.group, word) &&
            !contains(PageLabel(field.page), word) &&
            !(choice && std::ranges::any_of(choice->options, [&](const auto& option) {
                  return contains(option.label, word);
              })))
            return false;
        query.remove_prefix(count);
    }
    return true;
}

auto Draw(dgui::Frame& frame, dgui::Rect host, const Model& model, const ViewState& view,
          dgui::Color modalDim) -> Result<DrawResult> {
    constexpr std::string_view kPopupId = "editor.settings";
    const auto& ctx = frame.Context();
    DUCT_TRY_ASSIGN(const auto scale, ctx.LayoutScale());
    const float s = scale.Value();
    const float width = std::min(732 * s, host.Width() - 16 * s);
    const float height = std::min(398 * s, host.Height() - 16 * s);
    DrawResult result{.view = view};
    if (width < 240 * s || height < 120 * s)
        return Result<DrawResult>::Ok(std::move(result));

    DUCT_TRY(dgui::SetNextWindowPosition(
        ctx, {host.min.x + (host.Width() - width) / 2, host.min.y + (host.Height() - height) / 2}));
    DUCT_TRY(dgui::SetNextWindowSize(ctx, {width, height}));
    DUCT_TRY(dgui::OpenPopup(ctx, kPopupId));
    DUCT_TRY_ASSIGN(const auto transparent, ctx.ResolveColor(Color::OverlayTransparent));
    DUCT_TRY_ASSIGN(auto modalStyle,
                    dgui::StyleScope::Begin(ctx, {.preset = dgui::StylePreset::ModalPopup,
                                                  .padding = {0, 0},
                                                  .firstColor = transparent,
                                                  .secondColor = transparent,
                                                  .thirdColor = modalDim,
                                                  .popupRounding = 6 * s}));
    DUCT_TRY_ASSIGN(auto popup,
                    dgui::PopupScope::BeginModal(ctx, {.stableId = kPopupId,
                                                       .title = "Settings",
                                                       .noResize = true,
                                                       .noMove = true,
                                                       .noScrollbar = true,
                                                       .noScrollWithMouse = true,
                                                       .closeOnEscape = false,
                                                       .applyDefaultModalStyle = false}));
    if (!popup.IsVisible())
        return Result<DrawResult>::Ok(std::move(result));

    DUCT_TRY_ASSIGN(auto canvas, dgui::Canvas::Create(frame));
    const auto origin = canvas.WindowPosition();
    const auto modal = Box(origin.x, origin.y, width, height);
    DUCT_TRY_ASSIGN(const auto regions,
                    editor_widgets::ResolveStructuredModalRegions(modal, 44 * s, 44 * s));
    const auto& body = regions.bodyRect;
    const auto& footer = regions.footerRect;
    const float sideWidth = std::min(156 * s, width * 0.32F);
    const auto sidebar = Box(body.min.x, body.min.y, sideWidth, body.Height());
    DUCT_TRY_ASSIGN(const auto shell,
                    editor_widgets::StructuredModal(ctx, canvas,
                                                    {.id = {"editor.settings.shell"},
                                                     .title = "Settings",
                                                     .titleFontRole = Font::Ui,
                                                     .modalRect = modal,
                                                     .headerRect = regions.headerRect,
                                                     .bodyRect = body,
                                                     .footerRect = footer,
                                                     .sidebarRect = sidebar}));
    DUCT_TRY_ASSIGN(const auto input, dgui::QueryInputState(ctx));
    DUCT_TRY_ASSIGN(const auto escape, dgui::KeyPressed(ctx, dgui::Key::Escape, false));
    DUCT_TRY_ASSIGN(const auto enter, dgui::KeyPressed(ctx, dgui::Key::Enter, false));

    const float searchWidth = std::min(214 * s, width * 0.47F);
    const auto searchRect = Box(shell.geometry.closeButtonRect.min.x - searchWidth - 8 * s,
                                origin.y + 8 * s, searchWidth, 28 * s);
    DUCT_TRY_ASSIGN(const auto search, editor_widgets::SearchField(
                                           ctx, canvas,
                                           {.id = {"editor.settings.search"},
                                            .rect = searchRect,
                                            .kind = editor_widgets::SearchFieldKind::ModalHeader,
                                            .placeholder = "Search Settings",
                                            .value = &result.view.query,
                                            .font = Font::Small,
                                            .scale = scale,
                                            .trailingWidth = 22 * s}));
    if (!result.view.query.empty()) {
        DUCT_TRY_ASSIGN(
            const auto clear,
            editor_widgets::Button(
                ctx, canvas,
                {.id = {"editor.settings.search.clear"},
                 .rect = Box(searchRect.max.x - 25 * s, searchRect.min.y, 25 * s, 28 * s),
                 .kind = editor_widgets::ButtonKind::AssetToolbar,
                 .semantics = {.role = editor_widgets::ActionRole::Utility},
                 .presentation = editor_widgets::ButtonPresentation::Icon,
                 .iconRole = ui_theme::EditorIconRole::ChromeClose,
                 .scale = scale}));
        if (clear.clicked)
            result.view.query.clear();
        // Escape first leaves the search field; retain the current filter.
        if (escape.pressed && (search.input.active || search.input.deactivated))
            result.view.query = view.query;
    }

    float navY = sidebar.min.y + 14 * s;
    DUCT_TRY_ASSIGN(auto navClip, canvas.BeginClipScope(
                                      {.min = sidebar.min, .max = sidebar.max, .intersect = true}));
    for (std::size_t i = 0; i < kPages.size(); ++i) {
        if (i == 0 || i == 2) {
            if (i != 0)
                navY += 15 * s;
            DUCT_TRY(TextLine(
                ctx, canvas, Box(sidebar.min.x + 14 * s, navY, sideWidth - 24 * s, 20 * s),
                i == 0 ? "PROJECT" : "EDITOR", Font::PanelTitleStrong, Color::TextSecondary));
            navY += 23 * s;
        }
        const auto rect = Box(sidebar.min.x + 7 * s, navY, sideWidth - 14 * s, 32 * s);
        const auto navId = "editor.settings.nav." + std::to_string(i);
        DUCT_TRY_ASSIGN(const auto item,
                        editor_widgets::Row(ctx, canvas,
                                            {.id = {navId},
                                             .rect = rect,
                                             .primaryActionRect = rect,
                                             .kind = editor_widgets::RowKind::Navigation,
                                             .selected = kPages[i] == model.page,
                                             .scale = scale}));
        if (item.interaction.pressed) {
            result.selectedPage = kPages[i];
            result.view = {};
        }
        const bool selected = kPages[i] == model.page;
        DUCT_TRY_ASSIGN(const auto tint,
                        ctx.ResolveColor(selected ? Color::Accent : Color::TextSecondary));
        const auto icon = Box(rect.min.x + 10 * s, rect.min.y + 8 * s, 16 * s, 16 * s);
        DUCT_TRY(canvas.AddIcon(kNavIcons[i], icon.min, icon.max, tint));
        DUCT_TRY(TextLine(
            ctx, canvas, Box(rect.min.x + 34 * s, rect.min.y, rect.Width() - 38 * s, rect.Height()),
            kNavLabels[i], Font::Small, selected ? Color::TextPrimary : Color::TextSecondary));
        navY += 34 * s;
    }
    DUCT_TRY(navClip.End());

    const Page active = result.selectedPage.value_or(model.page);
    if (result.view.query != view.query)
        result.view.scroll = 0;
    const bool searching = !result.view.query.empty();
    auto fields = model.fields | std::views::filter([&](const auto& field) {
                      return searching ? Matches(field, result.view.query) : field.page == active;
                  });
    const auto content = Box(sidebar.max.x + 22 * s, body.min.y + 12 * s,
                             body.max.x - sidebar.max.x - 48 * s, body.Height() - 24 * s);
    const float rowHeight = (searching ? kSearchRowHeight : kRowHeight) * s;
    float contentHeight = 0;
    std::string_view group;
    for (const auto& field : fields) {
        if (!searching && group != field.group)
            contentHeight += (kHeadingHeight + (group.empty() ? 0 : kSectionGap)) * s;
        group = field.group;
        contentHeight += rowHeight;
    }
    const float maxOffset = std::max(0.0F, contentHeight - content.Height());
    float offset = result.view.scroll * s;
    if (input.pointerPositionValid && Contains(body, input.pointerPosition))
        offset -= input.scrollDelta.y * rowHeight;
    offset = std::clamp(offset, 0.0F, maxOffset);
    bool cancelledEdit = search.input.active || search.input.deactivated;
    HoverHint hint;
    if (content.Width() > 0 && content.Height() > 0) {
        DUCT_TRY_ASSIGN(
            auto clip,
            canvas.BeginClipScope({.min = content.min, .max = content.max, .intersect = true}));
        group = {};
        float y = content.min.y - offset;
        for (const auto& field : fields) {
            if (!searching && group != field.group) {
                if (!group.empty())
                    y += kSectionGap * s;
                DUCT_TRY(editor_widgets::DrawFormGroupHeading(
                    ctx, canvas, Box(content.min.x, y, content.Width(), kHeadingHeight * s),
                    field.group, !group.empty()));
                y += kHeadingHeight * s;
            }
            group = field.group;
            if (y + rowHeight > content.min.y && y < content.max.y)
                DUCT_TRY(DrawField(ctx, canvas, field,
                                   Box(content.min.x, y, content.Width(), rowHeight), input,
                                   searching, model.projectOpen, escape.pressed, enter.pressed,
                                   scale, result, cancelledEdit, hint));
            y += rowHeight;
        }
        if (searching && contentHeight == 0)
            DUCT_TRY(TextLine(ctx, canvas,
                              Box(content.min.x, content.min.y, content.Width(), rowHeight),
                              "No Results", Font::Body, Color::TextSecondary));
        DUCT_TRY(clip.End());
        if (maxOffset > 0) {
            DUCT_TRY_ASSIGN(
                const auto scroll,
                editor_widgets::Scrollbar(
                    ctx, canvas,
                    {.id = {"editor.settings.scroll"},
                     .rect = Box(body.max.x - 11 * s, content.min.y, 11 * s, content.Height()),
                     .kind = editor_widgets::ScrollbarKind::Inspector,
                     .contentHeight = contentHeight,
                     .offset = offset,
                     .dragDeltaY = input.pointerDelta.y,
                     .scale = scale}));
            offset = scroll.offset;
        }
    }
    result.view.scroll = offset / s;

    const float buttonY = footer.min.y + 7 * s;
    DUCT_TRY_ASSIGN(
        const auto reset,
        editor_widgets::Button(ctx, canvas,
                               {.id = {"editor.settings.reset_page"},
                                .rect = Box(footer.min.x + 14 * s, buttonY, 104 * s, 30 * s),
                                .presentation = editor_widgets::ButtonPresentation::IconAndText,
                                .label = "Reset Page",
                                .iconRole = ui_theme::EditorIconRole::EditorUndo,
                                .fontRole = Font::Small,
                                .disabled = !model.canResetPage || result.selectedPage.has_value(),
                                .raised = true,
                                .scale = scale}));
    DUCT_TRY_ASSIGN(const auto close, editor_widgets::Button(ctx, canvas,
                                                             {.id = {"editor.settings.close"},
                                                              .rect = Box(footer.max.x - 98 * s,
                                                                          buttonY, 84 * s, 30 * s),
                                                              .label = "Close",
                                                              .fontRole = Font::Small,
                                                              .raised = true,
                                                              .scale = scale}));
    if (reset.clicked)
        result.change = ResetPage{};
    if (!model.error.empty()) {
        const auto error = Box(footer.min.x + 130 * s, buttonY + 4 * s, 83 * s, 20 * s);
        DUCT_TRY(Tag(ctx, canvas, error, "Save Failed", Color::TagErrorFill, Color::TagErrorBorder,
                     Color::TagErrorText, s));
        DUCT_TRY(Hint(ctx, input, error, {"editor.settings.error"}, {}, model.error, hint));
    }
    if (!hint.message.empty()) {
        const auto tooltip =
            hint.label.empty()
                ? editor_widgets::TooltipDesc{.title = hint.message, .wrapTitle = true}
                : editor_widgets::TooltipDesc{.title = hint.label, .hint = hint.message};
        DUCT_TRY(
            editor_widgets::DrawStandardTooltip(ctx, canvas, tooltip, hint.rect, modal, scale));
    }
    result.close = shell.closeClicked || close.clicked || (escape.pressed && !cancelledEdit);
    if (result.close)
        DUCT_TRY(dgui::CloseCurrentPopup(ctx));
    DUCT_TRY(popup.End());
    DUCT_TRY(modalStyle.End());
    return Result<DrawResult>::Ok(std::move(result));
}

} // namespace duct::editor::settings
