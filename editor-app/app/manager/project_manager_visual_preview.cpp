#include "editor-app/app/manager/project_manager_visual_preview.h"

#include "engine/core/error/error_code.h"
#include "engine/ui/dgui/dgui_context.h"
#include "engine/ui/dgui/dgui_draw.h"
#include "engine/ui/dgui/dgui_widgets.h"
#include "engine/ui/editor_widgets/duct_badge.h"
#include "engine/ui/editor_widgets/duct_button.h"
#include "engine/ui/editor_widgets/duct_panel_shell.h"
#include "engine/ui/editor_widgets/duct_project_card.h"
#include "engine/ui/editor_widgets/duct_shell_chrome.h"
#include "engine/ui/imgui_theme/generated/editor_icon_roles.generated.h"
#include "engine/ui/imgui_theme/imgui_theme.h"

#include <imgui.h>

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <string>

namespace duct::editor {

namespace {

struct FakeTag {
    const char* label = nullptr;
    editor_widgets::DuctBadgeKind kind = editor_widgets::DuctBadgeKind::Tech;
};

struct FakeProject {
    const char* name = nullptr;
    const char* path = nullptr;
    const char* meta = nullptr;
    const char* statusLabel = nullptr;
    editor_widgets::DuctBadgeKind statusKind = editor_widgets::DuctBadgeKind::Neutral;
    bool favorite = false;
    std::array<FakeTag, 4> tags{};
    std::size_t tagCount = 0;
    const char* engineVersion = nullptr;
    const char* created = nullptr;
    const char* lastEdited = nullptr;
    const char* projectType = nullptr;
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

[[nodiscard]] auto StyleColorWithAlpha(ImGuiCol role, float alpha) noexcept -> ImU32 {
    ImVec4 color = ImGui::GetStyleColorVec4(role);
    color.w *= alpha;
    return ImGui::ColorConvertFloat4ToU32(color);
}

constexpr float kNavigationBandHeight = 46.0F;

[[nodiscard]] auto NavigationBandColor() noexcept -> ImU32 {
    return U8Color(27, 27, 27, 1.0F);
}

[[nodiscard]] auto NavigationBandColorVec() noexcept -> ImVec4 {
    return U8ColorVec(27, 27, 27, 1.0F);
}

auto DrawNavigationTab(ImDrawList& drawList, const ImVec2& min, const ImVec2& max,
                       const char* label, bool active, bool hovered) noexcept -> void {
    const ImU32 activeFill = U8Color(36, 36, 36, 0.94F);
    const ImU32 hoverFill = U8Color(40, 40, 40, 0.50F);
    const ImU32 activeBorder = U8Color(235, 238, 240, 0.13F);
    const ImU32 inactiveText = U8Color(194, 194, 194, hovered ? 0.98F : 0.86F);
    const ImU32 accent = ImGui::GetColorU32(ImGuiCol_CheckMark);
    const float lineHeight = 2.0F;

    if (active) {
        drawList.AddRectFilled(min, max, activeFill);
        drawList.AddRect(min, ImVec2{max.x, max.y - lineHeight}, activeBorder);
        drawList.AddLine(ImVec2{min.x + 1.0F, min.y + 1.0F}, ImVec2{max.x - 1.0F, min.y + 1.0F},
                         U8Color(255, 255, 255, 0.07F));
        drawList.AddRectFilled(ImVec2{min.x, max.y - lineHeight}, max, accent);
    } else if (hovered) {
        drawList.AddRectFilled(min, max, hoverFill);
    }

    const ImVec2 textSize = ImGui::CalcTextSize(label);
    const ImVec2 textPos{min.x + (max.x - min.x - textSize.x) * 0.5F,
                         min.y + (max.y - min.y - textSize.y) * 0.5F - 1.0F};
    drawList.AddText(textPos, active ? accent : inactiveText, label);
}

[[nodiscard]] auto DrawNavigationBand(const ui_runtime::UiDrawContext& ui,
                                      ProjectManagerVisualPreviewState& state) -> Result<void> {
    auto dgui = dgui::BeginDguiFrame(ui);
    if (dgui.IsErr()) {
        return Result<void>::Err(dgui.GetError(), std::string(dgui.GetMessage()));
    }

    constexpr float kProjectsWidth = 146.0F;
    constexpr float kTemplatesWidth = 144.0F;
    constexpr float kSettingsRightPadding = 28.0F;
    constexpr float kSettingsIconSize = 20.0F;
    constexpr float kSettingsGap = 10.0F;
    constexpr float kSettingsHorizontalPadding = 13.0F;

    const ImVec2 cursorMin = ImGui::GetCursorScreenPos();
    const ImVec2 windowMin = ImGui::GetWindowPos();
    const ImVec2 windowSize = ImGui::GetWindowSize();
    const float bandWidth = ImGui::GetWindowSize().x;
    const ImVec2 bandMin{windowMin.x, windowMin.y};
    const ImVec2 bandMax{bandMin.x + bandWidth, bandMin.y + kNavigationBandHeight};
    ImDrawList* drawList = ImGui::GetWindowDrawList();

    const ImVec2 projectsMin{cursorMin.x, bandMin.y};
    const ImVec2 projectsMax{projectsMin.x + kProjectsWidth, bandMax.y};
    const ImVec2 templatesMin{projectsMax.x, bandMin.y};
    const ImVec2 templatesMax{templatesMin.x + kTemplatesWidth, bandMax.y};

    const char* settingsLabel = "Settings";
    const ImVec2 settingsTextSize = ImGui::CalcTextSize(settingsLabel);
    const float settingsWidth =
        kSettingsIconSize + kSettingsGap + settingsTextSize.x + kSettingsHorizontalPadding * 2.0F;
    const float settingsHeight = 32.0F;
    const ImVec2 settingsMin{bandMax.x - kSettingsRightPadding - settingsWidth,
                             bandMin.y + (kNavigationBandHeight - settingsHeight) * 0.5F};
    const ImVec2 settingsMax{settingsMin.x + settingsWidth, settingsMin.y + settingsHeight};

    bool projectsHovered = false;
    bool templatesHovered = false;
    bool settingsHovered = false;

    ImGui::SetCursorScreenPos(projectsMin);
    if (ImGui::InvisibleButton("##pm_visual_nav_projects",
                               ImVec2{kProjectsWidth, kNavigationBandHeight})) {
        state.activeTab = 0;
    }
    projectsHovered = ImGui::IsItemHovered();

    ImGui::SetCursorScreenPos(templatesMin);
    if (ImGui::InvisibleButton("##pm_visual_nav_templates",
                               ImVec2{kTemplatesWidth, kNavigationBandHeight})) {
        state.activeTab = 1;
    }
    templatesHovered = ImGui::IsItemHovered();

    ImGui::SetCursorScreenPos(settingsMin);
    ImGui::InvisibleButton("##pm_visual_nav_settings", ImVec2{settingsWidth, settingsHeight});
    settingsHovered = ImGui::IsItemHovered();

    drawList->AddRectFilled(bandMin, bandMax, NavigationBandColor());
    drawList->AddRectFilled(ImVec2{windowMin.x, bandMax.y},
                            ImVec2{windowMin.x + windowSize.x, windowMin.y + windowSize.y},
                            NavigationBandColor());
    drawList->AddLine(ImVec2{bandMin.x, bandMin.y + 1.0F}, ImVec2{bandMax.x, bandMin.y + 1.0F},
                      U8Color(255, 255, 255, 0.055F));
    drawList->AddLine(ImVec2{bandMin.x, bandMax.y - 1.0F}, ImVec2{bandMax.x, bandMax.y - 1.0F},
                      U8Color(0, 0, 0, 0.58F));
    drawList->AddLine(ImVec2{bandMin.x, bandMin.y}, ImVec2{bandMin.x, bandMax.y},
                      U8Color(255, 255, 255, 0.035F));
    drawList->AddLine(ImVec2{bandMin.x, bandMax.y - 2.0F}, ImVec2{bandMax.x, bandMax.y - 2.0F},
                      U8Color(255, 255, 255, 0.035F));
    drawList->AddLine(ImVec2{bandMin.x, bandMax.y}, ImVec2{bandMax.x, bandMax.y},
                      U8Color(0, 0, 0, 0.68F));

    DrawNavigationTab(*drawList, projectsMin, projectsMax, "Projects", state.activeTab == 0,
                      projectsHovered);
    DrawNavigationTab(*drawList, templatesMin, templatesMax, "Templates", state.activeTab == 1,
                      templatesHovered);

    if (settingsHovered) {
        drawList->AddRectFilled(settingsMin, settingsMax, U8Color(255, 255, 255, 0.085F), 6.0F);
    }

    const ImVec2 iconMin{settingsMin.x + kSettingsHorizontalPadding,
                         settingsMin.y + (settingsHeight - kSettingsIconSize) * 0.5F};
    const dgui::DguiRect iconRect{
        .min = dgui::DguiVec2{.x = iconMin.x, .y = iconMin.y},
        .max =
            dgui::DguiVec2{.x = iconMin.x + kSettingsIconSize, .y = iconMin.y + kSettingsIconSize},
    };
    auto icon = dgui::DrawIcon(
        dgui.Unwrap(), imgui_theme::EditorIconRole::ProjectManagerSettings, iconRect,
        settingsHovered ? dgui::DguiTextRole::Primary : dgui::DguiTextRole::Secondary);
    if (icon.IsErr()) {
        return Result<void>::Err(icon.GetError(),
                                 std::string("ProjectManager navigation settings icon failed: ") +
                                     std::string(icon.GetMessage()));
    }

    const ImU32 settingsText =
        settingsHovered ? StyleColorWithAlpha(ImGuiCol_Text, 0.92F) : U8Color(192, 192, 192, 0.84F);
    const ImVec2 settingsTextPos{
        iconMin.x + kSettingsIconSize + kSettingsGap,
        settingsMin.y + (settingsHeight - settingsTextSize.y) * 0.5F - 1.0F,
    };
    drawList->AddText(settingsTextPos, settingsText, settingsLabel);

    ImGui::SetCursorScreenPos(ImVec2{cursorMin.x, bandMax.y});
    return Result<void>::Ok();
}

[[nodiscard]] auto FakeProjects() noexcept -> std::span<const FakeProject> {
    static constexpr FakeProject kProjects[] = {
        FakeProject{
            .name = "FFT Ocean",
            .path = R"(D:\project\FFT OCEAN)",
            .meta = "Duct 0.1.0-dev  |  Edited 2026-07-02 11:45",
            .favorite = true,
            .tags =
                {
                    FakeTag{"C++", editor_widgets::DuctBadgeKind::Tech},
                    FakeTag{"Vulkan", editor_widgets::DuctBadgeKind::Tech},
                    FakeTag{"WIP", editor_widgets::DuctBadgeKind::Warning},
                },
            .tagCount = 3,
            .engineVersion = "0.1.0-dev",
            .created = "2026-06-18",
            .lastEdited = "2026-07-02",
            .projectType = "C++ Project",
        },
        FakeProject{
            .name = "Material Lab",
            .path = R"(D:\duct\samples\material_lab)",
            .meta = "Duct 0.1.0-dev  |  Edited 2026-07-01 15:28",
            .tags =
                {
                    FakeTag{"C++", editor_widgets::DuctBadgeKind::Tech},
                    FakeTag{"Vulkan", editor_widgets::DuctBadgeKind::Tech},
                    FakeTag{"Sample", editor_widgets::DuctBadgeKind::Info},
                },
            .tagCount = 3,
            .engineVersion = "0.1.0-dev",
            .created = "2026-06-20",
            .lastEdited = "2026-07-01",
            .projectType = "C++ Project",
        },
        FakeProject{
            .name = "Duct Sandbox",
            .path = R"(D:\duct\sandbox)",
            .meta = "Duct 0.1.0-dev  |  Edited 2026-06-29 18:02",
            .tags =
                {
                    FakeTag{"C++", editor_widgets::DuctBadgeKind::Tech},
                    FakeTag{"Vulkan", editor_widgets::DuctBadgeKind::Tech},
                    FakeTag{"Jolt", editor_widgets::DuctBadgeKind::Tech},
                    FakeTag{"WIP", editor_widgets::DuctBadgeKind::Warning},
                },
            .tagCount = 4,
            .engineVersion = "0.1.0-dev",
            .created = "2026-06-10",
            .lastEdited = "2026-06-29",
            .projectType = "C++ Project",
        },
        FakeProject{
            .name = "Desert Test",
            .path = R"(D:\project\Desert Test)",
            .meta = "Duct 0.0.9  |  Edited 2026-06-20 09:11",
            .statusLabel = "Needs Upgrade",
            .statusKind = editor_widgets::DuctBadgeKind::Warning,
            .tags = {},
            .tagCount = 0,
            .engineVersion = "0.0.9",
            .created = "2026-05-30",
            .lastEdited = "2026-06-20",
            .projectType = "C++ Project",
        },
        FakeProject{
            .name = "Old Prototype",
            .path = R"(D:\backup\old_prototype)",
            .meta = "Duct 0.0.7  |  Edited 2026-05-11 22:17",
            .statusLabel = "Missing Path",
            .statusKind = editor_widgets::DuctBadgeKind::Error,
            .tags = {},
            .tagCount = 0,
            .engineVersion = "0.0.7",
            .created = "2026-04-01",
            .lastEdited = "2026-05-11",
            .projectType = "C++ Project",
        },
    };
    return kProjects;
}

[[nodiscard]] auto DrawTopChrome(const ui_runtime::UiDrawContext& ui,
                                 ProjectManagerVisualPreviewState& state) -> Result<void> {
    auto navigation = DrawNavigationBand(ui, state);
    if (navigation.IsErr()) {
        return navigation;
    }

    ImGui::Dummy(ImVec2{0.0F, 14.0F});

    auto newProject = editor_widgets::DuctTextButton(
        ui, editor_widgets::DuctButtonDesc{
                .label = "New Project",
                .variant = editor_widgets::DuctButtonVariant::Secondary,
                .width = 112.0F,
            });
    if (newProject.IsErr()) {
        return Result<void>::Err(newProject.GetError(), std::string(newProject.GetMessage()));
    }
    ImGui::SameLine();
    auto importProject = editor_widgets::DuctTextButton(
        ui, editor_widgets::DuctButtonDesc{
                .label = "Import",
                .variant = editor_widgets::DuctButtonVariant::Secondary,
                .width = 84.0F,
            });
    if (importProject.IsErr()) {
        return Result<void>::Err(importProject.GetError(), std::string(importProject.GetMessage()));
    }
    ImGui::SameLine();
    auto scanFolder = editor_widgets::DuctTextButton(
        ui, editor_widgets::DuctButtonDesc{
                .label = "Scan Folder",
                .variant = editor_widgets::DuctButtonVariant::Secondary,
                .width = 108.0F,
            });
    if (scanFolder.IsErr()) {
        return Result<void>::Err(scanFolder.GetError(), std::string(scanFolder.GetMessage()));
    }

    ImGui::SameLine(0.0F, 24.0F);
    auto dgui = dgui::BeginDguiFrame(ui);
    if (dgui.IsErr()) {
        return Result<void>::Err(dgui.GetError(), std::string(dgui.GetMessage()));
    }
    ImGui::SetNextItemWidth(240.0F);
    auto search = dgui::SearchBox(dgui.Unwrap(), dgui::DguiSearchBoxDesc{
                                                     .label = "pm_visual_search",
                                                     .buffer = state.searchBuffer,
                                                     .bufferSize = sizeof(state.searchBuffer),
                                                     .placeholder = "Search projects...",
                                                     .width = 240.0F,
                                                 });
    if (search.IsErr()) {
        return Result<void>::Err(search.GetError(), std::string(search.GetMessage()));
    }

    ImGui::SameLine();
    ImGui::TextUnformatted("Sort by:");
    ImGui::SameLine();
    ImGui::SetNextItemWidth(140.0F);
    const char* sortItems[] = {"Recently Edited", "Name", "Path"};
    ImGui::Combo("##pm_visual_sort", &state.sortPreset, sortItems, IM_ARRAYSIZE(sortItems));
    return Result<void>::Ok();
}

[[nodiscard]] auto DrawProjectCards(const ui_runtime::UiDrawContext& ui,
                                    ProjectManagerVisualPreviewState& state) -> Result<void> {
    const auto projects = FakeProjects();
    editor_widgets::DuctProjectCardStyle cardStyle{
        .thumbnailInset = 0.92F,
        .rowGapRatio = 0.55F,
        .minHeightRows = 3.4F,
        .accentWidthScale = 2.0F,
    };

    for (std::size_t i = 0; i < projects.size(); ++i) {
        const FakeProject& project = projects[i];
        editor_widgets::DuctProjectCardTag tags[4]{};
        for (std::size_t t = 0; t < project.tagCount; ++t) {
            tags[t] = editor_widgets::DuctProjectCardTag{
                .label = project.tags[t].label,
                .kind = project.tags[t].kind,
            };
        }

        ImGui::PushID(static_cast<int>(i));
        auto card = editor_widgets::DuctProjectCard(
            ui,
            editor_widgets::DuctProjectCardDesc{
                .displayName = project.name,
                .path = project.path,
                .metaText = project.meta,
                .tags = std::span<const editor_widgets::DuctProjectCardTag>{tags, project.tagCount},
                .statusLabel = project.statusLabel,
                .statusKind = project.statusKind,
                .hasThumbnail = false,
                .favorite = project.favorite,
                .selected = state.selectedIndex == static_cast<int>(i),
                .width = ImGui::GetContentRegionAvail().x,
                .style = &cardStyle,
            });
        ImGui::PopID();
        if (card.IsErr()) {
            return Result<void>::Err(card.GetError(), std::string(card.GetMessage()));
        }
        if (card.Unwrap().clicked) {
            state.selectedIndex = static_cast<int>(i);
        }
        ImGui::Dummy(ImVec2{0.0F, 8.0F});
    }
    return Result<void>::Ok();
}

[[nodiscard]] auto DrawDetailPanel(const ui_runtime::UiDrawContext& ui,
                                   const ProjectManagerVisualPreviewState& state) -> Result<void> {
    const auto projects = FakeProjects();
    const int index = std::clamp(state.selectedIndex, 0, static_cast<int>(projects.size()) - 1);
    const FakeProject& project = projects[static_cast<std::size_t>(index)];

    ImGui::TextUnformatted(project.name);
    ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled));
    ImGui::TextWrapped("%s", project.path);
    ImGui::PopStyleColor();
    ImGui::Spacing();

    const float buttonWidth = ImGui::GetContentRegionAvail().x;
    auto openProject = editor_widgets::DuctTextButton(
        ui, editor_widgets::DuctButtonDesc{
                .label = "Open Project",
                .variant = editor_widgets::DuctButtonVariant::Primary,
                .width = buttonWidth,
                .height = 36.0F,
            });
    if (openProject.IsErr()) {
        return Result<void>::Err(openProject.GetError(), std::string(openProject.GetMessage()));
    }
    ImGui::Spacing();

    const char* secondary[] = {"Run Project", "Open Folder", "Duplicate", "Rename"};
    for (const char* label : secondary) {
        auto button = editor_widgets::DuctTextButton(
            ui, editor_widgets::DuctButtonDesc{
                    .label = label,
                    .variant = editor_widgets::DuctButtonVariant::Secondary,
                    .width = buttonWidth,
                    .height = 32.0F,
                });
        if (button.IsErr()) {
            return Result<void>::Err(button.GetError(), std::string(button.GetMessage()));
        }
        ImGui::Spacing();
    }

    auto remove =
        editor_widgets::DuctTextButton(ui, editor_widgets::DuctButtonDesc{
                                               .label = "Remove from List",
                                               .variant = editor_widgets::DuctButtonVariant::Danger,
                                               .width = buttonWidth,
                                               .height = 32.0F,
                                           });
    if (remove.IsErr()) {
        return Result<void>::Err(remove.GetError(), std::string(remove.GetMessage()));
    }

    ImGui::Spacing();
    ImGui::Separator();
    ImGui::Spacing();
    ImGui::Text("Engine Version    %s", project.engineVersion);
    ImGui::Text("Created           %s", project.created);
    ImGui::Text("Last Edited       %s", project.lastEdited);
    ImGui::Text("Project Type      %s", project.projectType);
    return Result<void>::Ok();
}

[[nodiscard]] auto DrawStatusBar(const ui_runtime::UiDrawContext& ui) -> Result<void> {
    auto metrics = editor_widgets::DuctShellBarMetricsFor(
        ui,
        editor_widgets::DuctShellBarMetricsDesc{.kind = editor_widgets::DuctShellBarKind::Status});
    if (metrics.IsErr()) {
        return Result<void>::Err(metrics.GetError(), std::string(metrics.GetMessage()));
    }
    auto bar =
        editor_widgets::DuctShellBar(ui, editor_widgets::DuctShellBarDesc{
                                             .stableLabel = "pm_visual_status",
                                             .kind = editor_widgets::DuctShellBarKind::Status,
                                             .width = ImGui::GetContentRegionAvail().x,
                                             .height = metrics.Unwrap().height,
                                         });
    if (bar.IsErr()) {
        return Result<void>::Err(bar.GetError(), std::string(bar.GetMessage()));
    }

    const auto shell = bar.Unwrap();
    ImGui::SetCursorScreenPos(ImVec2{shell.contentX, shell.contentY});
    ImGui::BeginChild("pm_visual_status_content", ImVec2{shell.contentWidth, shell.contentHeight},
                      false, ImGuiWindowFlags_NoScrollbar);
    ImGui::TextUnformatted("Duct Engine 0.1.0-dev");
    ImGui::SameLine(0.0F, 18.0F);
    ImGui::TextUnformatted("5 projects indexed");
    ImGui::SameLine(0.0F, 18.0F);
    ImGui::TextUnformatted("Visual preview  |  fake data only");
    ImGui::SameLine(ImGui::GetWindowContentRegionMax().x - 150.0F);
    ImGui::TextUnformatted("Check for Updates");
    ImGui::EndChild();
    return Result<void>::Ok();
}

} // namespace

auto DrawProjectManagerVisualPreview(const ui_runtime::UiDrawContext& ui,
                                     ProjectManagerVisualPreviewState& state) -> Result<void> {
    if (ImGui::GetCurrentContext() == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "ProjectManager visual preview requires a live ImGui context");
    }

    // Title brand lives in the OS custom chrome bar (logo + wordmark). Content
    // starts with tabs / toolbar under that bar.
    auto top = DrawTopChrome(ui, state);
    if (top.IsErr()) {
        return top;
    }
    ImGui::Separator();
    ImGui::Spacing();

    auto statusMetrics = editor_widgets::DuctShellBarMetricsFor(
        ui,
        editor_widgets::DuctShellBarMetricsDesc{.kind = editor_widgets::DuctShellBarKind::Status});
    if (statusMetrics.IsErr()) {
        return Result<void>::Err(statusMetrics.GetError(), std::string(statusMetrics.GetMessage()));
    }
    const float statusHeight = statusMetrics.Unwrap().height + 8.0F;
    const float bodyHeight = std::max(180.0F, ImGui::GetContentRegionAvail().y - statusHeight);
    constexpr float kDetailWidth = 280.0F;
    const float listWidth =
        std::max(240.0F, ImGui::GetContentRegionAvail().x - kDetailWidth - 12.0F);

    ImGui::PushStyleColor(ImGuiCol_ChildBg, NavigationBandColorVec());
    if (state.activeTab == 1) {
        if (ImGui::BeginChild("pm_visual_templates", ImVec2{0.0F, bodyHeight}, true)) {
            auto empty = editor_widgets::DuctEmptyState(
                ui, editor_widgets::DuctEmptyStateDesc{
                        .title = "Templates",
                        .detail = "Visual placeholder only. Template browsing is not wired yet.",
                        .width = ImGui::GetContentRegionAvail().x,
                    });
            if (empty.IsErr()) {
                ImGui::EndChild();
                ImGui::PopStyleColor();
                return Result<void>::Err(empty.GetError(), std::string(empty.GetMessage()));
            }
        }
        ImGui::EndChild();
    } else {
        if (ImGui::BeginChild("pm_visual_list", ImVec2{listWidth, bodyHeight}, true)) {
            auto cards = DrawProjectCards(ui, state);
            if (cards.IsErr()) {
                ImGui::EndChild();
                ImGui::PopStyleColor();
                return cards;
            }
        }
        ImGui::EndChild();

        ImGui::SameLine();
        if (ImGui::BeginChild("pm_visual_detail", ImVec2{kDetailWidth, bodyHeight}, true,
                              ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse)) {
            auto detail = DrawDetailPanel(ui, state);
            if (detail.IsErr()) {
                ImGui::EndChild();
                ImGui::PopStyleColor();
                return detail;
            }
        }
        ImGui::EndChild();
    }
    ImGui::PopStyleColor();

    ImGui::Spacing();
    return DrawStatusBar(ui);
}

} // namespace duct::editor
