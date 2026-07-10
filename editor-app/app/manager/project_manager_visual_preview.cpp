#include "editor-app/app/manager/project_manager_visual_preview.h"

#include "editor-app/app/manager/project_manager_visual_preview_layout.h"

#include "engine/core/error/error_code.h"
#include "engine/ui/imgui_theme/generated/editor_icon_roles.generated.h"
#include "engine/ui/imgui_theme/imgui_theme.h"
#include "engine/ui/ui_runtime/ui_icon_registry.h"

#include <imgui.h>

#include <algorithm>
#include <array>
#include <cfloat>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <string_view>

namespace duct::editor {

namespace {

enum class TagTone : std::uint8_t { Neutral, Info, Warning, Error };
enum class ButtonTone : std::uint8_t { Primary, Secondary, Danger };
enum class ButtonContentLayout : std::uint8_t { Centered, ActionColumns };
enum class ButtonIconTone : std::uint8_t { Inherit, Accent };

struct FakeTag {
    const char* label = nullptr;
    TagTone tone = TagTone::Neutral;
};

struct FakeProject {
    const char* name = nullptr;
    const char* path = nullptr;
    const char* meta = nullptr;
    const char* status = nullptr;
    TagTone statusTone = TagTone::Neutral;
    bool favorite = false;
    bool missingPath = false;
    std::array<FakeTag, 4> tags{};
    std::size_t tagCount = 0;
    const char* engineVersion = nullptr;
    const char* created = nullptr;
    const char* lastEdited = nullptr;
    const char* projectType = nullptr;
};

struct Palette {
    ImU32 canvas = 0;
    ImU32 navigation = 0;
    ImU32 toolbar = 0;
    ImU32 panel = 0;
    ImU32 card = 0;
    ImU32 cardHover = 0;
    ImU32 control = 0;
    ImU32 controlHover = 0;
    ImU32 border = 0;
    ImU32 borderStrong = 0;
    ImU32 text = 0;
    ImU32 secondary = 0;
    ImU32 muted = 0;
    ImU32 accent = 0;
    ImU32 accentHover = 0;
    ImU32 error = 0;
};

struct DrawContext {
    const ui_runtime::UiDrawContext* ui = nullptr;
    ImDrawList* drawList = nullptr;
    Palette colors{};
    ProjectManagerVisualPreviewFonts fonts{};
};

[[nodiscard]] auto U8Color(std::uint8_t r, std::uint8_t g, std::uint8_t b,
                           float alpha = 1.0F) noexcept -> ImU32 {
    return ImGui::ColorConvertFloat4ToU32(ImVec4{imgui_theme::Srgb8ChannelToLinear(r),
                                                 imgui_theme::Srgb8ChannelToLinear(g),
                                                 imgui_theme::Srgb8ChannelToLinear(b), alpha});
}

[[nodiscard]] auto U8ColorVec(std::uint8_t r, std::uint8_t g, std::uint8_t b,
                              float alpha = 1.0F) noexcept -> ImVec4 {
    return ImVec4{imgui_theme::Srgb8ChannelToLinear(r), imgui_theme::Srgb8ChannelToLinear(g),
                  imgui_theme::Srgb8ChannelToLinear(b), alpha};
}

[[nodiscard]] auto ThemeColor(const ui_runtime::UiDrawContext& ui,
                              imgui_theme::EditorColorRole role) -> Result<ImU32> {
    if (ui.theme == nullptr || ui.theme->Current() == nullptr) {
        return Result<ImU32>::Err(ErrorCode::InvalidData,
                                  "ProjectManager visual preview requires theme tokens");
    }
    auto color = imgui_theme::TryColor(*ui.theme, role);
    if (color.IsErr()) {
        return Result<ImU32>::Err(color.GetError(), std::string(color.GetMessage()));
    }
    const math::float4 value = color.Unwrap();
    return Result<ImU32>::Ok(
        ImGui::ColorConvertFloat4ToU32(ImVec4{value.x, value.y, value.z, value.w}));
}

[[nodiscard]] auto MakeDrawContext(const ui_runtime::UiDrawContext& ui,
                                   const ProjectManagerVisualPreviewFonts& fonts)
    -> Result<DrawContext> {
    if (ImGui::GetCurrentContext() == nullptr || ImGui::GetWindowDrawList() == nullptr) {
        return Result<DrawContext>::Err(ErrorCode::InvalidData,
                                        "ProjectManager visual preview requires an ImGui window");
    }
    if (ui.icons == nullptr || !ui.icons->IsInitialized()) {
        return Result<DrawContext>::Err(ErrorCode::InvalidData,
                                        "ProjectManager visual preview requires icon registry");
    }

    auto text = ThemeColor(ui, imgui_theme::EditorColorRole::TextPrimary);
    auto secondary = ThemeColor(ui, imgui_theme::EditorColorRole::TextSecondary);
    auto muted = ThemeColor(ui, imgui_theme::EditorColorRole::TextDisabled);
    auto accent = ThemeColor(ui, imgui_theme::EditorColorRole::Accent);
    auto accentHover = ThemeColor(ui, imgui_theme::EditorColorRole::AccentHovered);
    auto error = ThemeColor(ui, imgui_theme::EditorColorRole::Error);
    if (text.IsErr() || secondary.IsErr() || muted.IsErr() || accent.IsErr() ||
        accentHover.IsErr() || error.IsErr() || fonts.heading.font == nullptr ||
        fonts.ui.font == nullptr || fonts.small.font == nullptr || fonts.heading.sizePx <= 0.0F ||
        fonts.ui.sizePx <= 0.0F || fonts.small.sizePx <= 0.0F) {
        return Result<DrawContext>::Err(ErrorCode::InvalidData,
                                        "ProjectManager visual preview runtime is incomplete");
    }

    return Result<DrawContext>::Ok(DrawContext{
        .ui = &ui,
        .drawList = ImGui::GetWindowDrawList(),
        .colors =
            Palette{
                .canvas = U8Color(22, 22, 22),
                .navigation = U8Color(27, 27, 27),
                .toolbar = U8Color(24, 24, 24),
                .panel = U8Color(27, 27, 27),
                .card = U8Color(31, 31, 31),
                .cardHover = U8Color(37, 37, 37),
                .control = U8Color(38, 38, 38),
                .controlHover = U8Color(46, 46, 46),
                .border = U8Color(51, 51, 51),
                .borderStrong = U8Color(66, 66, 66),
                .text = text.Unwrap(),
                .secondary = secondary.Unwrap(),
                .muted = muted.Unwrap(),
                .accent = accent.Unwrap(),
                .accentHover = accentHover.Unwrap(),
                .error = error.Unwrap(),
            },
        .fonts = fonts,
    });
}

[[nodiscard]] auto Min(const ImVec2& origin, const ProjectManagerVisualRect& rect) noexcept
    -> ImVec2 {
    return ImVec2{origin.x + rect.x, origin.y + rect.y};
}

[[nodiscard]] auto Max(const ImVec2& origin, const ProjectManagerVisualRect& rect) noexcept
    -> ImVec2 {
    return ImVec2{origin.x + rect.x + rect.width, origin.y + rect.y + rect.height};
}

[[nodiscard]] auto TextSize(const imgui_theme::EditorFontBinding& font,
                            std::string_view text) noexcept -> ImVec2 {
    return font.font->CalcTextSizeA(font.sizePx, FLT_MAX, 0.0F, text.data(),
                                    text.data() + text.size());
}

[[nodiscard]] auto SnapTextPosition(const ImVec2& pos) noexcept -> ImVec2 {
    const ImVec2 scale = ImGui::GetIO().DisplayFramebufferScale;
    const float scaleX = scale.x > 0.0F ? scale.x : 1.0F;
    const float scaleY = scale.y > 0.0F ? scale.y : 1.0F;
    return ImVec2{std::round(pos.x * scaleX) / scaleX, std::round(pos.y * scaleY) / scaleY};
}

auto Text(ImDrawList& drawList, const imgui_theme::EditorFontBinding& font, const ImVec2& pos,
          ImU32 color, std::string_view text) noexcept -> void {
    drawList.AddText(font.font, font.sizePx, SnapTextPosition(pos), color, text.data(),
                     text.data() + text.size());
}

auto ClippedText(ImDrawList& drawList, const imgui_theme::EditorFontBinding& font,
                 const ImVec2& pos, ImU32 color, std::string_view text, const ImVec2& clipMin,
                 const ImVec2& clipMax) noexcept -> void {
    const ImVec4 clip{clipMin.x, clipMin.y, clipMax.x, clipMax.y};
    drawList.AddText(font.font, font.sizePx, SnapTextPosition(pos), color, text.data(),
                     text.data() + text.size(), 0.0F, &clip);
}

[[nodiscard]] auto Icon(const DrawContext& context, imgui_theme::EditorIconRole role,
                        const ImVec2& min, const ImVec2& max, ImU32 tint) -> Result<void> {
    auto icon = context.ui->icons->Icon(role);
    if (icon.IsErr()) {
        return Result<void>::Err(icon.GetError(), "ProjectManager visual preview icon: " +
                                                      std::string(icon.GetMessage()));
    }
    const auto desc = icon.Unwrap();
    context.drawList->AddImage(static_cast<ImTextureID>(desc.textureId), min, max,
                               ImVec2{desc.uv.u0, desc.uv.v0}, ImVec2{desc.uv.u1, desc.uv.v1},
                               tint);
    return Result<void>::Ok();
}

[[nodiscard]] auto Button(const DrawContext& context, const char* id, std::string_view label,
                          imgui_theme::EditorIconRole role, const ImVec2& min, const ImVec2& max,
                          ButtonTone tone,
                          ButtonContentLayout contentLayout = ButtonContentLayout::Centered,
                          ButtonIconTone iconTone = ButtonIconTone::Inherit) -> Result<bool> {
    ImGui::SetCursorScreenPos(min);
    ImGui::PushID(id);
    const bool clicked = ImGui::InvisibleButton("##button", ImVec2{max.x - min.x, max.y - min.y});
    const bool hovered = ImGui::IsItemHovered();
    const bool active = ImGui::IsItemActive();
    ImGui::PopID();

    ImU32 fill = hovered ? context.colors.controlHover : context.colors.control;
    ImU32 border = hovered ? context.colors.borderStrong : context.colors.border;
    ImU32 foreground = context.colors.text;
    if (tone == ButtonTone::Primary) {
        fill = hovered ? context.colors.accentHover : context.colors.accent;
        border = fill;
        foreground = U8Color(255, 255, 255);
    } else if (tone == ButtonTone::Danger) {
        foreground = context.colors.error;
        border = hovered ? context.colors.error : context.colors.border;
    }
    if (active && tone != ButtonTone::Primary) {
        fill = U8Color(31, 31, 31);
    }
    context.drawList->AddRectFilled(min, max, fill, 4.0F);
    context.drawList->AddRect(min, max, border, 4.0F);

    constexpr float kIconSize = 24.0F;
    const ImVec2 labelSize = TextSize(context.fonts.ui, label);
    float iconX = 0.0F;
    float textX = 0.0F;
    if (contentLayout == ButtonContentLayout::ActionColumns) {
        auto content = ResolveProjectManagerVisualActionContentLayout(max.x - min.x);
        if (content.IsErr()) {
            return Result<bool>::Err(content.GetError(), std::string(content.GetMessage()));
        }
        iconX = min.x + content.Unwrap().iconX;
        textX = min.x + content.Unwrap().textX;
    } else {
        constexpr float kIconTextGap = 10.0F;
        auto content = ResolveProjectManagerVisualCenteredContentLayout(max.x - min.x, kIconSize,
                                                                        kIconTextGap, labelSize.x);
        if (content.IsErr()) {
            return Result<bool>::Err(content.GetError(), std::string(content.GetMessage()));
        }
        iconX = min.x + content.Unwrap().iconX;
        textX = min.x + content.Unwrap().textX;
    }
    auto vertical =
        ResolveProjectManagerVisualButtonVerticalLayout(max.y - min.y, kIconSize, labelSize.y);
    if (vertical.IsErr()) {
        return Result<bool>::Err(vertical.GetError(), std::string(vertical.GetMessage()));
    }
    const ImVec2 iconMin{iconX, min.y + vertical.Unwrap().iconY};
    const ImU32 iconForeground =
        iconTone == ButtonIconTone::Accent ? context.colors.accent : foreground;
    auto icon = Icon(context, role, iconMin, ImVec2{iconMin.x + kIconSize, iconMin.y + kIconSize},
                     iconForeground);
    if (icon.IsErr()) {
        return Result<bool>::Err(icon.GetError(), std::string(icon.GetMessage()));
    }
    Text(*context.drawList, context.fonts.ui, ImVec2{textX, min.y + vertical.Unwrap().textY},
         foreground, label);
    return Result<bool>::Ok(clicked);
}

[[nodiscard]] auto Projects() noexcept -> std::span<const FakeProject> {
    static constexpr FakeProject kProjects[] = {
        {.name = "FFT Ocean",
         .path = R"(D:\project\FFT OCEAN)",
         .meta = "Duct 0.1.0-dev   |   Edited 2026-07-02 11:45",
         .favorite = true,
         .tags = {FakeTag{"C++"}, FakeTag{"Vulkan"}, FakeTag{"WIP", TagTone::Warning}},
         .tagCount = 3,
         .engineVersion = "0.1.0-dev",
         .created = "2026-06-18",
         .lastEdited = "2026-07-02",
         .projectType = "C++ Project"},
        {.name = "Material Lab",
         .path = R"(D:\duct\samples\material_lab)",
         .meta = "Duct 0.1.0-dev   |   Edited 2026-07-01 15:28",
         .tags = {FakeTag{"C++"}, FakeTag{"Vulkan"}, FakeTag{"Sample", TagTone::Info}},
         .tagCount = 3,
         .engineVersion = "0.1.0-dev",
         .created = "2026-06-20",
         .lastEdited = "2026-07-01",
         .projectType = "C++ Project"},
        {.name = "Duct Sandbox",
         .path = R"(D:\duct\sandbox)",
         .meta = "Duct 0.1.0-dev   |   Edited 2026-06-29 18:02",
         .tags = {FakeTag{"C++"}, FakeTag{"Vulkan"}, FakeTag{"Jolt"},
                  FakeTag{"WIP", TagTone::Warning}},
         .tagCount = 4,
         .engineVersion = "0.1.0-dev",
         .created = "2026-06-10",
         .lastEdited = "2026-06-29",
         .projectType = "C++ Project"},
        {.name = "Desert Test",
         .path = R"(D:\project\Desert Test)",
         .meta = "Duct 0.0.9   |   Edited 2026-06-20 09:11",
         .status = "Needs Upgrade",
         .statusTone = TagTone::Warning,
         .engineVersion = "0.0.9",
         .created = "2026-05-30",
         .lastEdited = "2026-06-20",
         .projectType = "C++ Project"},
        {.name = "Old Prototype",
         .path = R"(D:\backup\old_prototype)",
         .meta = "Duct 0.0.7   |   Edited 2026-05-11 22:17",
         .status = "Missing Path",
         .statusTone = TagTone::Error,
         .missingPath = true,
         .engineVersion = "0.0.7",
         .created = "2026-04-01",
         .lastEdited = "2026-05-11",
         .projectType = "C++ Project"},
    };
    return kProjects;
}

[[nodiscard]] auto BadgeColors(const DrawContext& context, TagTone tone) noexcept
    -> std::array<ImU32, 3> {
    switch (tone) {
    case TagTone::Info:
        return {U8Color(30, 46, 56), U8Color(65, 99, 120), U8Color(104, 184, 230)};
    case TagTone::Warning:
        return {U8Color(54, 40, 23), U8Color(105, 68, 26), context.colors.accent};
    case TagTone::Error:
        return {U8Color(57, 31, 30), U8Color(100, 44, 41), context.colors.error};
    case TagTone::Neutral:
        return {U8Color(35, 35, 35), context.colors.border, context.colors.secondary};
    }
    return {U8Color(35, 35, 35), context.colors.border, context.colors.secondary};
}

[[nodiscard]] auto BadgeWidth(const DrawContext& context, std::string_view label) noexcept
    -> float {
    return TextSize(context.fonts.small, label).x + 20.0F;
}

auto Badge(const DrawContext& context, std::string_view label, TagTone tone,
           const ImVec2& min) noexcept -> void {
    const auto colors = BadgeColors(context, tone);
    const float width = BadgeWidth(context, label);
    const ImVec2 max{min.x + width, min.y + 28.0F};
    context.drawList->AddRectFilled(min, max, colors[0], 4.0F);
    context.drawList->AddRect(min, max, colors[1], 4.0F);
    const ImVec2 size = TextSize(context.fonts.small, label);
    Text(*context.drawList, context.fonts.small,
         ImVec2{min.x + (width - size.x) * 0.5F, min.y + (28.0F - size.y) * 0.5F - 1.0F}, colors[2],
         label);
}

[[nodiscard]] auto DrawNavigation(const DrawContext& context, const ImVec2& origin,
                                  const ProjectManagerVisualPreviewLayout& layout,
                                  ProjectManagerVisualPreviewState& state) -> Result<void> {
    const ImVec2 min = Min(origin, layout.navigation);
    const ImVec2 max = Max(origin, layout.navigation);
    context.drawList->AddRectFilled(min, max, context.colors.navigation);
    context.drawList->AddLine(ImVec2{min.x, max.y - 1.0F}, max, U8Color(6, 6, 6));

    struct Tab {
        const char* id;
        const char* label;
        float width;
        int index;
    };
    constexpr Tab kTabs[] = {
        {"pm_visual_projects", "Projects", 150.0F, 0},
        {"pm_visual_templates", "Templates", 146.0F, 1},
    };
    float x = min.x;
    for (const Tab& tab : kTabs) {
        const ImVec2 tabMin{x, min.y};
        const ImVec2 tabMax{x + tab.width, max.y};
        ImGui::SetCursorScreenPos(tabMin);
        if (ImGui::InvisibleButton(tab.id, ImVec2{tab.width, tabMax.y - tabMin.y})) {
            state.activeTab = tab.index;
        }
        const bool hovered = ImGui::IsItemHovered();
        const bool selected = state.activeTab == tab.index;
        if (selected || hovered) {
            context.drawList->AddRectFilled(
                tabMin, tabMax, selected ? U8Color(37, 37, 37) : U8Color(42, 42, 42, 0.55F));
        }
        if (selected) {
            context.drawList->AddRectFilled(ImVec2{tabMin.x, tabMax.y - 2.0F}, tabMax,
                                            context.colors.accent);
        }
        const ImVec2 size = TextSize(context.fonts.ui, tab.label);
        Text(*context.drawList, context.fonts.ui,
             ImVec2{tabMin.x + (tab.width - size.x) * 0.5F,
                    tabMin.y + (tabMax.y - tabMin.y - size.y) * 0.5F - 1.0F},
             selected ? context.colors.accent : context.colors.secondary, tab.label);
        x += tab.width;
    }

    constexpr float kSettingsWidth = 142.0F;
    const ImVec2 settingsMin{max.x - layout.outerMargin - kSettingsWidth, min.y};
    const ImVec2 settingsMax{settingsMin.x + kSettingsWidth, max.y};
    ImGui::SetCursorScreenPos(settingsMin);
    ImGui::InvisibleButton("pm_visual_settings", ImVec2{kSettingsWidth, max.y - min.y});
    const bool settingsHovered = ImGui::IsItemHovered();
    if (settingsHovered) {
        context.drawList->AddRectFilled(settingsMin, settingsMax, U8Color(42, 42, 42, 0.7F));
    }
    constexpr float kSettingsIconSize = 24.0F;
    constexpr float kSettingsIconTextGap = 10.0F;
    const ImVec2 settingsLabelSize = TextSize(context.fonts.ui, "Settings");
    auto horizontal = ResolveProjectManagerVisualCenteredContentLayout(
        kSettingsWidth, kSettingsIconSize, kSettingsIconTextGap, settingsLabelSize.x);
    auto vertical = ResolveProjectManagerVisualButtonVerticalLayout(
        settingsMax.y - settingsMin.y, kSettingsIconSize, settingsLabelSize.y);
    if (horizontal.IsErr() || vertical.IsErr()) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "ProjectManager visual preview settings content is invalid");
    }
    const ImVec2 iconMin{settingsMin.x + horizontal.Unwrap().iconX,
                         settingsMin.y + vertical.Unwrap().iconY};
    auto icon = Icon(context, imgui_theme::EditorIconRole::ProjectManagerSettings, iconMin,
                     ImVec2{iconMin.x + kSettingsIconSize, iconMin.y + kSettingsIconSize},
                     settingsHovered ? context.colors.text : context.colors.secondary);
    if (icon.IsErr()) {
        return icon;
    }
    Text(*context.drawList, context.fonts.ui,
         ImVec2{settingsMin.x + horizontal.Unwrap().textX, settingsMin.y + vertical.Unwrap().textY},
         settingsHovered ? context.colors.text : context.colors.secondary, "Settings");
    return Result<void>::Ok();
}

[[nodiscard]] auto DrawToolbar(const DrawContext& context, const ImVec2& origin,
                               const ProjectManagerVisualPreviewLayout& layout,
                               ProjectManagerVisualPreviewState& state) -> Result<void> {
    const ImVec2 min = Min(origin, layout.toolbar);
    const ImVec2 max = Max(origin, layout.toolbar);
    context.drawList->AddRectFilled(min, max, context.colors.toolbar);

    struct Action {
        const char* id;
        const char* label;
        imgui_theme::EditorIconRole icon;
        float width;
        ButtonIconTone iconTone;
    };
    constexpr Action kActions[] = {
        {"pm_visual_new", "New Project", imgui_theme::EditorIconRole::ProjectManagerNewProject,
         164.0F, ButtonIconTone::Accent},
        {"pm_visual_import", "Import", imgui_theme::EditorIconRole::ProjectManagerImport, 124.0F,
         ButtonIconTone::Inherit},
        {"pm_visual_scan", "Scan Folder", imgui_theme::EditorIconRole::ProjectManagerScanFolder,
         164.0F, ButtonIconTone::Inherit},
    };
    constexpr float kTop = 14.0F;
    constexpr float kHeight = 48.0F;
    float x = min.x + layout.outerMargin;
    for (const Action& action : kActions) {
        auto button = Button(context, action.id, action.label, action.icon, ImVec2{x, min.y + kTop},
                             ImVec2{x + action.width, min.y + kTop + kHeight},
                             ButtonTone::Secondary, ButtonContentLayout::Centered, action.iconTone);
        if (button.IsErr()) {
            return Result<void>::Err(button.GetError(), std::string(button.GetMessage()));
        }
        x += action.width + 8.0F;
    }

    constexpr float kSortWidth = 204.0F;
    constexpr float kSearchWidth = 334.0F;
    constexpr float kSortLabelWidth = 68.0F;
    const float right = max.x - layout.outerMargin;
    const float filterTop =
        layout.responsiveClass == ui::ProjectManagerResponsiveClass::Wide ? kTop : 70.0F;
    const ImVec2 sortMin{right - kSortWidth, min.y + filterTop};
    const ImVec2 sortMax{right, sortMin.y + kHeight};
    const ImVec2 searchMax{sortMin.x - kSortLabelWidth - 12.0F, sortMax.y};
    const ImVec2 searchMin{searchMax.x - kSearchWidth, sortMin.y};

    context.drawList->AddRectFilled(searchMin, searchMax, U8Color(20, 20, 20), 4.0F);
    context.drawList->AddRect(searchMin, searchMax, context.colors.border, 4.0F);
    const ImVec2 searchIconMin{searchMin.x + 12.0F, searchMin.y + 12.0F};
    auto searchIcon =
        Icon(context, imgui_theme::EditorIconRole::ProjectManagerSearch, searchIconMin,
             ImVec2{searchIconMin.x + 24.0F, searchIconMin.y + 24.0F}, context.colors.muted);
    if (searchIcon.IsErr()) {
        return searchIcon;
    }

    ImGui::SetCursorScreenPos(ImVec2{searchMin.x + 42.0F, searchMin.y});
    ImGui::SetNextItemWidth(searchMax.x - searchMin.x - 50.0F);
    ImGui::PushFont(context.fonts.ui.font, context.fonts.ui.sizePx);
    ImGui::PushStyleVar(ImGuiStyleVar_FramePadding,
                        ImVec2{0.0F, std::max(0.0F, (kHeight - context.fonts.ui.sizePx) * 0.5F)});
    ImGui::PushStyleVar(ImGuiStyleVar_FrameBorderSize, 0.0F);
    ImGui::PushStyleColor(ImGuiCol_FrameBg, U8ColorVec(0, 0, 0, 0.0F));
    ImGui::PushStyleColor(ImGuiCol_FrameBgHovered, U8ColorVec(0, 0, 0, 0.0F));
    ImGui::PushStyleColor(ImGuiCol_FrameBgActive, U8ColorVec(0, 0, 0, 0.0F));
    ImGui::InputTextWithHint("##pm_visual_search", "Search projects...", state.searchBuffer,
                             sizeof(state.searchBuffer));
    ImGui::PopStyleColor(3);
    ImGui::PopStyleVar(2);
    ImGui::PopFont();

    const ImVec2 sortLabelSize = TextSize(context.fonts.ui, "Sort by:");
    Text(*context.drawList, context.fonts.ui,
         ImVec2{sortMin.x - kSortLabelWidth, sortMin.y + (kHeight - sortLabelSize.y) * 0.5F - 1.0F},
         context.colors.secondary, "Sort by:");

    ImGui::SetCursorScreenPos(sortMin);
    if (ImGui::InvisibleButton("pm_visual_sort", ImVec2{kSortWidth, kHeight})) {
        ImGui::OpenPopup("pm_visual_sort_popup");
    }
    const bool sortHovered = ImGui::IsItemHovered();
    context.drawList->AddRectFilled(
        sortMin, sortMax, sortHovered ? context.colors.controlHover : context.colors.control, 4.0F);
    context.drawList->AddRect(sortMin, sortMax, context.colors.border, 4.0F);
    constexpr std::array<const char*, 3> kSortItems{"Recently Edited", "Name", "Path"};
    const int sortIndex = std::clamp(state.sortPreset, 0, 2);
    Text(*context.drawList, context.fonts.ui, ImVec2{sortMin.x + 16.0F, sortMin.y + 14.0F},
         context.colors.text, kSortItems[static_cast<std::size_t>(sortIndex)]);
    auto chevron = Icon(context, imgui_theme::EditorIconRole::ProjectManagerSortChevron,
                        ImVec2{sortMax.x - 32.0F, sortMin.y + 13.0F},
                        ImVec2{sortMax.x - 10.0F, sortMin.y + 35.0F}, context.colors.secondary);
    if (chevron.IsErr()) {
        return chevron;
    }

    ImGui::SetNextWindowPos(ImVec2{sortMin.x, sortMax.y + 4.0F}, ImGuiCond_Appearing);
    ImGui::SetNextWindowSize(ImVec2{kSortWidth, 0.0F});
    ImGui::PushStyleColor(ImGuiCol_PopupBg, U8ColorVec(32, 32, 32));
    ImGui::PushStyleColor(ImGuiCol_Border, U8ColorVec(62, 62, 62));
    if (ImGui::BeginPopup("pm_visual_sort_popup")) {
        for (int i = 0; i < static_cast<int>(kSortItems.size()); ++i) {
            if (ImGui::Selectable(kSortItems[static_cast<std::size_t>(i)], state.sortPreset == i)) {
                state.sortPreset = i;
            }
        }
        ImGui::EndPopup();
    }
    ImGui::PopStyleColor(2);
    return Result<void>::Ok();
}

[[nodiscard]] auto DrawProjectRow(const DrawContext& context,
                                  const ProjectManagerVisualPreviewLayout& layout,
                                  const ImVec2& min, const ImVec2& max, std::size_t index,
                                  ProjectManagerVisualPreviewState& state) -> Result<void> {
    const FakeProject& project = Projects()[index];
    ImGui::SetCursorScreenPos(min);
    ImGui::PushID(static_cast<int>(index));
    const bool clicked =
        ImGui::InvisibleButton("##project_row", ImVec2{max.x - min.x, max.y - min.y});
    const bool hovered = ImGui::IsItemHovered();
    ImGui::PopID();
    if (clicked) {
        state.selectedIndex = static_cast<int>(index);
        if (layout.detailIsDrawer) {
            state.detailDrawerOpen = true;
        }
    }
    const bool selected = state.selectedIndex == static_cast<int>(index);
    context.drawList->AddRectFilled(min, max,
                                    hovered ? context.colors.cardHover : context.colors.card, 5.0F);
    context.drawList->AddRect(min, max, selected ? context.colors.accent : context.colors.border,
                              5.0F, 0, selected ? 1.5F : 1.0F);

    constexpr float kStarSize = 26.0F;
    const ImVec2 starMin{min.x + 16.0F, min.y + (max.y - min.y - kStarSize) * 0.5F};
    auto star = Icon(context,
                     project.favorite ? imgui_theme::EditorIconRole::ProjectManagerFavoriteFilled
                                      : imgui_theme::EditorIconRole::ProjectManagerFavoriteOutline,
                     starMin, ImVec2{starMin.x + kStarSize, starMin.y + kStarSize},
                     project.favorite ? context.colors.accent : context.colors.muted);
    if (star.IsErr()) {
        return star;
    }

    const float kThumbSize = layout.thumbnailSize;
    const ImVec2 thumbMin{min.x + 64.0F, min.y + (max.y - min.y - kThumbSize) * 0.5F};
    const ImVec2 thumbMax{thumbMin.x + kThumbSize, thumbMin.y + kThumbSize};
    context.drawList->AddRectFilled(thumbMin, thumbMax, U8Color(39, 39, 39), 4.0F);
    context.drawList->AddRect(thumbMin, thumbMax, context.colors.border, 4.0F);
    if (project.missingPath) {
        const ImVec2 folderMin{thumbMin.x + 38.0F, thumbMin.y + 38.0F};
        auto folder =
            Icon(context, imgui_theme::EditorIconRole::ProjectManagerOpenFolder, folderMin,
                 ImVec2{folderMin.x + 36.0F, folderMin.y + 36.0F}, context.colors.muted);
        if (folder.IsErr()) {
            return folder;
        }
        auto warning = Icon(context, imgui_theme::EditorIconRole::ProjectManagerMissingPath,
                            ImVec2{thumbMax.x - 28.0F, thumbMax.y - 28.0F},
                            ImVec2{thumbMax.x - 4.0F, thumbMax.y - 4.0F}, context.colors.error);
        if (warning.IsErr()) {
            return warning;
        }
    }

    const float textLeft = thumbMax.x + 24.0F;
    const float textRight = max.x - 18.0F;
    const bool wide = layout.responsiveClass == ui::ProjectManagerResponsiveClass::Wide;
    ClippedText(*context.drawList, context.fonts.heading,
                ImVec2{textLeft, min.y + (wide ? 27.0F : 20.0F)}, context.colors.text, project.name,
                ImVec2{textLeft, min.y}, ImVec2{textRight, max.y});
    ClippedText(*context.drawList, context.fonts.ui,
                ImVec2{textLeft, min.y + (wide ? 61.0F : 52.0F)}, context.colors.secondary,
                project.path, ImVec2{textLeft, min.y}, ImVec2{textRight, max.y});
    if (layout.showLowPriorityMeta) {
        ClippedText(*context.drawList, context.fonts.small, ImVec2{textLeft, min.y + 104.0F},
                    context.colors.muted, project.meta, ImVec2{textLeft, min.y},
                    ImVec2{textRight, max.y});
    }

    if (project.tagCount > 0) {
        float totalWidth = 0.0F;
        for (std::size_t i = 0; i < project.tagCount; ++i) {
            totalWidth += BadgeWidth(context, project.tags[i].label);
            if (i + 1 < project.tagCount) {
                totalWidth += 8.0F;
            }
        }
        float tagX = max.x - 18.0F - totalWidth;
        for (std::size_t i = 0; i < project.tagCount; ++i) {
            Badge(context, project.tags[i].label, project.tags[i].tone,
                  ImVec2{tagX, min.y + (wide ? 76.0F : 68.0F)});
            tagX += BadgeWidth(context, project.tags[i].label) + 8.0F;
        }
    } else if (project.status != nullptr) {
        const float width = BadgeWidth(context, project.status);
        Badge(context, project.status, project.statusTone,
              ImVec2{max.x - 18.0F - width, min.y + (wide ? 76.0F : 68.0F)});
    }
    return Result<void>::Ok();
}

[[nodiscard]] auto DrawProjectList(const DrawContext& context, const ImVec2& origin,
                                   const ProjectManagerVisualPreviewLayout& layout,
                                   ProjectManagerVisualPreviewState& state) -> Result<void> {
    const ImVec2 min = Min(origin, layout.projectList);
    const ImVec2 max = Max(origin, layout.projectList);
    context.drawList->AddRectFilled(min, max, context.colors.panel, 5.0F);
    ImGui::SetCursorScreenPos(min);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2{0.0F, 0.0F});
    ImGui::PushStyleVar(ImGuiStyleVar_ScrollbarSize, 10.0F);
    ImGui::PushStyleVar(ImGuiStyleVar_ScrollbarRounding, 6.0F);
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2{ImGui::GetStyle().ItemSpacing.x, 0.0F});
    ImGui::PushStyleColor(ImGuiCol_ChildBg, U8ColorVec(27, 27, 27));
    ImGui::PushStyleColor(ImGuiCol_ScrollbarBg, U8ColorVec(11, 11, 11));
    ImGui::PushStyleColor(ImGuiCol_ScrollbarGrab, U8ColorVec(61, 46, 30));
    ImGui::PushStyleColor(ImGuiCol_ScrollbarGrabHovered, U8ColorVec(91, 59, 25));
    auto result = Result<void>::Ok();
    if (ImGui::BeginChild("pm_visual_project_list", ImVec2{max.x - min.x, max.y - min.y}, false,
                          ImGuiWindowFlags_AlwaysVerticalScrollbar)) {
        DrawContext child = context;
        child.drawList = ImGui::GetWindowDrawList();
        for (std::size_t i = 0; i < Projects().size(); ++i) {
            const ImVec2 rowMin = ImGui::GetCursorScreenPos();
            const float width = ImGui::GetContentRegionAvail().x;
            const ImVec2 rowMax{rowMin.x + width, rowMin.y + layout.projectRowHeight};
            auto row = DrawProjectRow(child, layout, rowMin, rowMax, i, state);
            if (row.IsErr()) {
                result = Result<void>::Err(row.GetError(), std::string(row.GetMessage()));
                break;
            }
            ImGui::Dummy(ImVec2{0.0F, layout.projectRowGap});
        }
    }
    ImGui::EndChild();
    ImGui::PopStyleColor(4);
    ImGui::PopStyleVar(4);
    return result;
}

[[nodiscard]] auto DrawDetailPanel(const DrawContext& context, const ImVec2& origin,
                                   const ProjectManagerVisualPreviewLayout& layout,
                                   ProjectManagerVisualPreviewState& state) -> Result<void> {
    if (layout.detailIsDrawer && !state.detailDrawerOpen) {
        return Result<void>::Ok();
    }
    const int selected =
        std::clamp(state.selectedIndex, 0, static_cast<int>(Projects().size()) - 1);
    const FakeProject& project = Projects()[static_cast<std::size_t>(selected)];
    const ImVec2 min = Min(origin, layout.detailPanel);
    const ImVec2 max = Max(origin, layout.detailPanel);
    if (layout.detailIsDrawer) {
        const ImVec2 maskMin{origin.x, min.y};
        const ImVec2 maskMax{min.x, max.y};
        context.drawList->AddRectFilled(maskMin, maskMax, IM_COL32(0, 0, 0, 150));
        ImGui::SetCursorScreenPos(maskMin);
        if (ImGui::InvisibleButton("pm_visual_drawer_mask",
                                   ImVec2{maskMax.x - maskMin.x, maskMax.y - maskMin.y})) {
            state.detailDrawerOpen = false;
            return Result<void>::Ok();
        }
    }
    context.drawList->AddRectFilled(min, max, context.colors.panel, 5.0F);
    context.drawList->AddRect(min, max, context.colors.border, 5.0F);
    if (layout.detailIsDrawer) {
        ImGui::SetCursorScreenPos(ImVec2{max.x - 44.0F, min.y + 12.0F});
        if (ImGui::Button("X##pm_visual_close_drawer", ImVec2{28.0F, 28.0F})) {
            state.detailDrawerOpen = false;
            return Result<void>::Ok();
        }
    }

    ClippedText(*context.drawList, context.fonts.heading, ImVec2{min.x + 20.0F, min.y + 20.0F},
                context.colors.text, project.name, ImVec2{min.x + 20.0F, min.y},
                ImVec2{max.x - 20.0F, max.y});
    ClippedText(*context.drawList, context.fonts.ui, ImVec2{min.x + 20.0F, min.y + 52.0F},
                context.colors.secondary, project.path, ImVec2{min.x + 20.0F, min.y},
                ImVec2{max.x - 20.0F, max.y});
    context.drawList->AddLine(ImVec2{min.x + 20.0F, min.y + 90.0F},
                              ImVec2{max.x - 20.0F, min.y + 90.0F}, context.colors.border);

    struct Action {
        const char* id;
        const char* label;
        imgui_theme::EditorIconRole icon;
        ButtonTone tone;
    };
    constexpr Action kActions[] = {
        {"pm_visual_open", "Open Project", imgui_theme::EditorIconRole::ProjectManagerPlay,
         ButtonTone::Primary},
        {"pm_visual_run", "Run Project", imgui_theme::EditorIconRole::ProjectManagerPlay,
         ButtonTone::Secondary},
        {"pm_visual_folder", "Open Folder", imgui_theme::EditorIconRole::ProjectManagerOpenFolder,
         ButtonTone::Secondary},
        {"pm_visual_duplicate", "Duplicate", imgui_theme::EditorIconRole::ProjectManagerDuplicate,
         ButtonTone::Secondary},
        {"pm_visual_rename", "Rename", imgui_theme::EditorIconRole::ProjectManagerRename,
         ButtonTone::Secondary},
        {"pm_visual_remove", "Remove from List", imgui_theme::EditorIconRole::ProjectManagerRemove,
         ButtonTone::Danger},
    };
    const float buttonGap = (max.y - min.y) < 520.0F ? 4.0F : 10.0F;
    const float height =
        std::clamp((max.y - min.y - 110.0F - buttonGap * 5.0F - 12.0F) / 6.0F, 28.0F, 50.0F);
    float y = min.y + 110.0F;
    for (const Action& action : kActions) {
        auto button = Button(context, action.id, action.label, action.icon,
                             ImVec2{min.x + 20.0F, y}, ImVec2{max.x - 20.0F, y + height},
                             action.tone, ButtonContentLayout::ActionColumns);
        if (button.IsErr()) {
            return Result<void>::Err(button.GetError(), std::string(button.GetMessage()));
        }
        y += height + buttonGap;
    }

    const ImVec2 metadataMin{min.x + 20.0F, y + 12.0F};
    const ImVec2 metadataMax{max.x - 20.0F, std::min(max.y - 20.0F, y + 195.0F)};
    if (metadataMax.y > metadataMin.y + 40.0F) {
        context.drawList->AddRectFilled(metadataMin, metadataMax, U8Color(25, 25, 25), 2.0F);
        context.drawList->AddRect(metadataMin, metadataMax, context.colors.border, 2.0F);
        constexpr std::array<const char*, 4> kLabels{"Engine Version", "Created", "Last Edited",
                                                     "Project Type"};
        const std::array<const char*, 4> kValues{project.engineVersion, project.created,
                                                 project.lastEdited, project.projectType};
        float rowY = metadataMin.y + 18.0F;
        for (std::size_t i = 0; i < kLabels.size(); ++i) {
            Text(*context.drawList, context.fonts.small, ImVec2{metadataMin.x + 14.0F, rowY},
                 context.colors.secondary, kLabels[i]);
            const ImVec2 valueSize = TextSize(context.fonts.small, kValues[i]);
            Text(*context.drawList, context.fonts.small,
                 ImVec2{metadataMax.x - 14.0F - valueSize.x, rowY}, context.colors.secondary,
                 kValues[i]);
            rowY += 34.0F;
        }
    }
    return Result<void>::Ok();
}

auto DrawTemplates(const DrawContext& context, const ImVec2& origin,
                   const ProjectManagerVisualPreviewLayout& layout) noexcept -> void {
    const ImVec2 min{origin.x + layout.outerMargin, origin.y + layout.projectList.y};
    const ImVec2 max{origin.x + layout.statusBar.width - layout.outerMargin,
                     origin.y + layout.projectList.y + layout.projectList.height};
    context.drawList->AddRectFilled(min, max, context.colors.panel, 5.0F);
    context.drawList->AddRect(min, max, context.colors.border, 5.0F);
    Text(*context.drawList, context.fonts.heading, ImVec2{min.x + 24.0F, min.y + 24.0F},
         context.colors.text, "Templates");
    Text(*context.drawList, context.fonts.ui, ImVec2{min.x + 24.0F, min.y + 60.0F},
         context.colors.secondary,
         "Template browsing will use this visual language in a later product batch.");
}

[[nodiscard]] auto DrawStatusBar(const DrawContext& context, const ImVec2& origin,
                                 const ProjectManagerVisualPreviewLayout& layout) -> Result<void> {
    const ImVec2 min = Min(origin, layout.statusBar);
    const ImVec2 max = Max(origin, layout.statusBar);
    context.drawList->AddRectFilled(min, max, U8Color(20, 20, 20));
    context.drawList->AddLine(min, ImVec2{max.x, min.y}, context.colors.border);
    constexpr std::array<std::string_view, 3> kStatuses{
        kProjectManagerVisualStatusEngine,
        kProjectManagerVisualStatusCount,
        kProjectManagerVisualStatusScan,
    };
    float x = min.x + 24.0F;
    const std::size_t statusCount =
        layout.responsiveClass == ui::ProjectManagerResponsiveClass::Wide
            ? kStatuses.size()
            : (layout.responsiveClass == ui::ProjectManagerResponsiveClass::Compact ? 2U : 1U);
    for (std::size_t i = 0; i < statusCount; ++i) {
        const ImVec2 size = TextSize(context.fonts.small, kStatuses[i]);
        Text(*context.drawList, context.fonts.small,
             ImVec2{x, min.y + (max.y - min.y - size.y) * 0.5F - 1.0F}, context.colors.secondary,
             kStatuses[i]);
        x += size.x + 18.0F;
        if (i + 1 < statusCount) {
            context.drawList->AddLine(ImVec2{x, min.y + 14.0F}, ImVec2{x, max.y - 14.0F},
                                      context.colors.border);
            x += 18.0F;
        }
    }

    const ImVec2 updateSize = TextSize(context.fonts.ui, kProjectManagerVisualStatusUpdate);
    constexpr float kIconSize = 24.0F;
    const float groupWidth = kIconSize + 10.0F + updateSize.x;
    const ImVec2 hitMin{max.x - layout.outerMargin - groupWidth, min.y};
    ImGui::SetCursorScreenPos(hitMin);
    ImGui::InvisibleButton("pm_visual_update", ImVec2{groupWidth, max.y - min.y});
    const bool hovered = ImGui::IsItemHovered();
    const ImU32 foreground = hovered ? context.colors.text : context.colors.secondary;
    const ImVec2 iconMin{hitMin.x, min.y + (max.y - min.y - kIconSize) * 0.5F};
    auto icon = Icon(context, imgui_theme::EditorIconRole::ProjectManagerUpdate, iconMin,
                     ImVec2{iconMin.x + kIconSize, iconMin.y + kIconSize}, foreground);
    if (icon.IsErr()) {
        return icon;
    }
    Text(
        *context.drawList, context.fonts.ui,
        ImVec2{iconMin.x + kIconSize + 10.0F, min.y + (max.y - min.y - updateSize.y) * 0.5F - 1.0F},
        foreground, kProjectManagerVisualStatusUpdate);
    return Result<void>::Ok();
}

} // namespace

auto ResolveProjectManagerVisualPreviewFonts(imgui_theme::IEditorFontResolver& resolver,
                                             float dpiScale)
    -> Result<ProjectManagerVisualPreviewFonts> {
    if (dpiScale <= 0.0F) {
        return Result<ProjectManagerVisualPreviewFonts>::Err(
            ErrorCode::InvalidData, "ProjectManager visual preview dpi scale must be positive");
    }

    auto heading = resolver.ResolveFont(imgui_theme::EditorFontSpec{
        .family = "Inter", .style = "Medium", .sizePx = 24.0F * dpiScale});
    auto ui = resolver.ResolveFont(imgui_theme::EditorFontSpec{
        .family = "Inter", .style = "Regular", .sizePx = 19.0F * dpiScale});
    auto small = resolver.ResolveFont(imgui_theme::EditorFontSpec{
        .family = "Inter", .style = "Regular", .sizePx = 14.0F * dpiScale});
    if (heading.IsErr()) {
        return Result<ProjectManagerVisualPreviewFonts>::Err(
            heading.GetError(),
            "ProjectManager visual preview heading font: " + std::string(heading.GetMessage()));
    }
    if (ui.IsErr()) {
        return Result<ProjectManagerVisualPreviewFonts>::Err(
            ui.GetError(),
            "ProjectManager visual preview UI font: " + std::string(ui.GetMessage()));
    }
    if (small.IsErr()) {
        return Result<ProjectManagerVisualPreviewFonts>::Err(
            small.GetError(),
            "ProjectManager visual preview small font: " + std::string(small.GetMessage()));
    }
    return Result<ProjectManagerVisualPreviewFonts>::Ok(ProjectManagerVisualPreviewFonts{
        .heading = heading.Unwrap(), .ui = ui.Unwrap(), .small = small.Unwrap()});
}

auto DrawProjectManagerVisualPreview(const ui_runtime::UiDrawContext& ui,
                                     const ProjectManagerVisualPreviewFonts& fonts,
                                     ProjectManagerVisualPreviewState& state) -> Result<void> {
    auto contextResult = MakeDrawContext(ui, fonts);
    if (contextResult.IsErr()) {
        return Result<void>::Err(contextResult.GetError(), std::string(contextResult.GetMessage()));
    }
    const DrawContext context = contextResult.Unwrap();
    const ImVec2 origin = ImGui::GetWindowPos();
    const ImVec2 size = ImGui::GetWindowSize();
    auto layoutResult = ResolveProjectManagerVisualPreviewLayout(size.x, size.y);
    if (layoutResult.IsErr()) {
        return Result<void>::Err(layoutResult.GetError(), std::string(layoutResult.GetMessage()));
    }
    const auto layout = layoutResult.Unwrap();
    state.activeTab = std::clamp(state.activeTab, 0, 1);
    state.selectedIndex =
        std::clamp(state.selectedIndex, 0, static_cast<int>(Projects().size()) - 1);

    context.drawList->AddRectFilled(origin, ImVec2{origin.x + size.x, origin.y + size.y},
                                    context.colors.canvas);
    auto navigation = DrawNavigation(context, origin, layout, state);
    if (navigation.IsErr()) {
        return navigation;
    }
    auto toolbar = DrawToolbar(context, origin, layout, state);
    if (toolbar.IsErr()) {
        return toolbar;
    }
    if (state.activeTab == 0) {
        auto list = DrawProjectList(context, origin, layout, state);
        if (list.IsErr()) {
            return list;
        }
        auto detail = DrawDetailPanel(context, origin, layout, state);
        if (detail.IsErr()) {
            return detail;
        }
    } else {
        DrawTemplates(context, origin, layout);
    }
    return DrawStatusBar(context, origin, layout);
}

} // namespace duct::editor
