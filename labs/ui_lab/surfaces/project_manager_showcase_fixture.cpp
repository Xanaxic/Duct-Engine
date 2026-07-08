#include "labs/ui_lab/surfaces/project_manager_showcase_fixture.h"

#include "engine/ui/editor_widgets/duct_button.h"
#include "engine/ui/editor_widgets/duct_project_card.h"
#include "engine/ui/editor_widgets/duct_tab_bar.h"
#include "labs/ui_lab/ui_lab_app_state.h"

#include <imgui.h>

#include <array>
#include <cstddef>
#include <string>

namespace duct::ui_lab {

namespace {

namespace ew = duct::editor_widgets;

struct ShowcaseTag {
    const char* label;
    ew::DuctBadgeKind kind;
};

struct ShowcaseRow {
    const char* name;
    const char* path;
    const char* meta;
    std::array<ShowcaseTag, 3> tags;
    std::size_t tagCount;
    const char* statusLabel;   // nullptr => no status badge
    ew::DuctBadgeKind statusKind;
    bool favorite;
    // Detail-panel metadata.
    const char* engineVersion;
    const char* created;
    const char* lastEdited;
    const char* projectType;
};

// Mirrors the target mockup: five rows spanning Valid / Needs-Upgrade / Missing.
constexpr std::array<ShowcaseRow, 5> kShowcaseRows{{
    ShowcaseRow{
        .name = "FFT Ocean",
        .path = "D:\\Projects\\FFTOcean\\FFTOcean.ductproj",
        .meta = "Last opened 2 hours ago",
        .tags = {{{"C++", ew::DuctBadgeKind::Tech},
                  {"Vulkan", ew::DuctBadgeKind::Info},
                  {"WPF", ew::DuctBadgeKind::Neutral}}},
        .tagCount = 3,
        .statusLabel = nullptr,
        .statusKind = ew::DuctBadgeKind::Warning,
        .favorite = true,
        .engineVersion = "0.1.0-dev",
        .created = "2026-05-14",
        .lastEdited = "2026-07-08",
        .projectType = "Simulation",
    },
    ShowcaseRow{
        .name = "Material Lab",
        .path = "D:\\Projects\\MaterialLab\\MaterialLab.ductproj",
        .meta = "Last opened yesterday",
        .tags = {{{"C++", ew::DuctBadgeKind::Tech},
                  {"Vulkan", ew::DuctBadgeKind::Info},
                  {}}},
        .tagCount = 2,
        .statusLabel = "Needs Upgrade",
        .statusKind = ew::DuctBadgeKind::Warning,
        .favorite = false,
        .engineVersion = "0.0.9",
        .created = "2026-03-02",
        .lastEdited = "2026-07-06",
        .projectType = "Rendering",
    },
    ShowcaseRow{
        .name = "Duct Sandbox",
        .path = "D:\\Projects\\Sandbox\\Sandbox.ductproj",
        .meta = "Last opened 3 days ago",
        .tags = {{{"C++", ew::DuctBadgeKind::Tech}, {}, {}}},
        .tagCount = 1,
        .statusLabel = nullptr,
        .statusKind = ew::DuctBadgeKind::Warning,
        .favorite = true,
        .engineVersion = "0.1.0-dev",
        .created = "2026-06-20",
        .lastEdited = "2026-07-05",
        .projectType = "Playground",
    },
    ShowcaseRow{
        .name = "Desert Test",
        .path = "D:\\Projects\\DesertTest\\DesertTest.ductproj",
        .meta = "Last opened last week",
        .tags = {{{"C++", ew::DuctBadgeKind::Tech},
                  {"Vulkan", ew::DuctBadgeKind::Info},
                  {}}},
        .tagCount = 2,
        .statusLabel = nullptr,
        .statusKind = ew::DuctBadgeKind::Warning,
        .favorite = false,
        .engineVersion = "0.1.0-dev",
        .created = "2026-04-11",
        .lastEdited = "2026-06-30",
        .projectType = "Terrain",
    },
    ShowcaseRow{
        .name = "Old Prototype",
        .path = "D:\\Archive\\OldProto\\OldProto.ductproj",
        .meta = "Missing on disk",
        .tags = {{{"C++", ew::DuctBadgeKind::Tech}, {}, {}}},
        .tagCount = 1,
        .statusLabel = "Missing files",
        .statusKind = ew::DuctBadgeKind::Error,
        .favorite = false,
        .engineVersion = "0.0.4",
        .created = "2025-11-01",
        .lastEdited = "2026-01-18",
        .projectType = "Archived",
    },
}};

constexpr std::array<const char*, 3> kSortOptions{{"Last opened", "Name", "Project type"}};

void ApplyPagePlacement(const UiLabAppState& state) {
    if (state.resetWindowLayout) {
        ImGui::SetNextWindowPos(ImVec2{340.0F, 16.0F}, ImGuiCond_Always);
        ImGui::SetNextWindowSize(ImVec2{960.0F, 620.0F}, ImGuiCond_Always);
        return;
    }
    ImGui::SetNextWindowSize(ImVec2{960.0F, 620.0F}, ImGuiCond_FirstUseEver);
}

void RecordShowcaseError(UiLabAppState& state, const char* what, const Result<void>& result) {
    if (result.IsErr() && state.diagnostics.workspace.empty()) {
        state.diagnostics.workspace = std::string(what) + ": " + std::string(result.GetMessage());
    }
}

// --- Region: tab bar (Projects / Templates + right-aligned Settings) --------
[[nodiscard]] auto DrawTabBar(ProjectManagerShowcaseState& showcase,
                              const ui_runtime::UiDrawContext& ui) -> Result<void> {
    const std::array<ew::DuctTabBarItemDesc, 2> items{{
        ew::DuctTabBarItemDesc{.itemId = ew::DuctTabBarItemId{.value = 1U}, .label = "Projects"},
        ew::DuctTabBarItemDesc{.itemId = ew::DuctTabBarItemId{.value = 2U}, .label = "Templates"},
    }};
    auto bar = ew::DuctTabBar(ui, showcase.tabs, ew::DuctTabBarDesc{.items = items});
    if (bar.IsErr()) {
        return Result<void>::Err(bar.GetError(), std::string(bar.GetMessage()));
    }

    // Right-aligned Settings button.
    const float settingsWidth = 84.0F;
    ImGui::SameLine(ImGui::GetContentRegionMax().x - settingsWidth);
    auto settings = ew::DuctTextButton(ui, ew::DuctButtonDesc{
                                               .label = "Settings",
                                               .variant = ew::DuctButtonVariant::Secondary,
                                               .width = settingsWidth,
                                           });
    if (settings.IsErr()) {
        return Result<void>::Err(settings.GetError(), std::string(settings.GetMessage()));
    }
    return Result<void>::Ok();
}

// --- Region: toolbar (New Project / Import / Scan + search + sort) ----------
[[nodiscard]] auto DrawToolbar(ProjectManagerShowcaseState& showcase,
                               const ui_runtime::UiDrawContext& ui) -> Result<void> {
    auto newProject = ew::DuctTextButton(ui, ew::DuctButtonDesc{
                                                 .label = "New Project",
                                                 .variant = ew::DuctButtonVariant::Primary,
                                             });
    if (newProject.IsErr()) {
        return Result<void>::Err(newProject.GetError(), std::string(newProject.GetMessage()));
    }
    ImGui::SameLine();
    auto import = ew::DuctTextButton(ui, ew::DuctButtonDesc{
                                             .label = "Import",
                                             .variant = ew::DuctButtonVariant::Secondary,
                                         });
    if (import.IsErr()) {
        return Result<void>::Err(import.GetError(), std::string(import.GetMessage()));
    }
    ImGui::SameLine();
    auto scan = ew::DuctTextButton(ui, ew::DuctButtonDesc{
                                           .label = "Scan Folder",
                                           .variant = ew::DuctButtonVariant::Secondary,
                                       });
    if (scan.IsErr()) {
        return Result<void>::Err(scan.GetError(), std::string(scan.GetMessage()));
    }

    // Sort combo right-aligned; search box fills the middle.
    const float sortWidth = 150.0F;
    const float rightEdge = ImGui::GetContentRegionMax().x;
    ImGui::SameLine();
    const float searchStart = ImGui::GetCursorPosX();
    const float searchWidth =
        (rightEdge - searchStart) - sortWidth - ImGui::GetStyle().ItemSpacing.x * 2.0F;
    if (searchWidth > 40.0F) {
        ImGui::SetNextItemWidth(searchWidth);
        ImGui::InputTextWithHint("##showcase_search", "Search projects", showcase.search.data(),
                                 showcase.search.size());
        ImGui::SameLine();
    }
    ImGui::SetNextItemWidth(sortWidth);
    ImGui::Combo("##showcase_sort", &showcase.sortIndex, kSortOptions.data(),
                 static_cast<int>(kSortOptions.size()));
    return Result<void>::Ok();
}

// --- Region: project card list (left column) --------------------------------
[[nodiscard]] auto DrawProjectList(ProjectManagerShowcaseState& showcase,
                                   const ui_runtime::UiDrawContext& ui,
                                   const ew::DuctProjectCardStyle* cardStyle) -> Result<void> {
    for (std::size_t i = 0; i < kShowcaseRows.size(); ++i) {
        const ShowcaseRow& row = kShowcaseRows[i];
        std::array<ew::DuctProjectCardTag, 3> tags{};
        for (std::size_t t = 0; t < row.tagCount; ++t) {
            tags[t] = ew::DuctProjectCardTag{.label = row.tags[t].label, .kind = row.tags[t].kind};
        }

        ImGui::PushID(static_cast<int>(i));
        auto card = ew::DuctProjectCard(
            ui, ew::DuctProjectCardDesc{
                    .displayName = row.name,
                    .path = row.path,
                    .metaText = row.meta,
                    .tags = std::span<const ew::DuctProjectCardTag>{tags.data(), row.tagCount},
                    .statusLabel = row.statusLabel,
                    .statusKind = row.statusKind,
                    .favorite = row.favorite,
                    .selected = showcase.selectedRow == static_cast<std::int32_t>(i),
                    .width = ImGui::GetContentRegionAvail().x,
                    .style = cardStyle,
                });
        ImGui::PopID();
        if (card.IsErr()) {
            return Result<void>::Err(card.GetError(), std::string(card.GetMessage()));
        }
        if (card.Unwrap().clicked) {
            showcase.selectedRow = static_cast<std::int32_t>(i);
        }
        ImGui::Spacing();
    }
    return Result<void>::Ok();
}

// --- Region: detail panel (right column) ------------------------------------
[[nodiscard]] auto DrawDetailButton(const ui_runtime::UiDrawContext& ui, const char* label,
                                    ew::DuctButtonVariant variant, float width) -> Result<void> {
    auto button = ew::DuctTextButton(ui, ew::DuctButtonDesc{
                                             .label = label,
                                             .variant = variant,
                                             .width = width,
                                         });
    if (button.IsErr()) {
        return Result<void>::Err(button.GetError(), std::string(button.GetMessage()));
    }
    return Result<void>::Ok();
}

void DrawMetaRow(const char* key, const char* value) {
    ImGui::TextDisabled("%s", key);
    ImGui::SameLine(150.0F);
    ImGui::TextUnformatted(value);
}

[[nodiscard]] auto DrawDetailPanel(ProjectManagerShowcaseState& showcase,
                                   const ui_runtime::UiDrawContext& ui) -> Result<void> {
    const auto index = static_cast<std::size_t>(showcase.selectedRow);
    if (index >= kShowcaseRows.size()) {
        ImGui::TextUnformatted("No project selected.");
        return Result<void>::Ok();
    }
    const ShowcaseRow& row = kShowcaseRows[index];

    ImGui::TextUnformatted(row.name);
    ImGui::TextDisabled("%s", row.path);
    ImGui::Spacing();

    const float buttonWidth = ImGui::GetContentRegionAvail().x;
    auto open = DrawDetailButton(ui, "Open Project", ew::DuctButtonVariant::Primary, buttonWidth);
    if (open.IsErr()) {
        return open;
    }
    ImGui::Spacing();

    const float halfWidth = (buttonWidth - ImGui::GetStyle().ItemSpacing.x) * 0.5F;
    struct SecondaryButton {
        const char* label;
    };
    constexpr std::array<SecondaryButton, 4> kSecondary{{
        {"Run"}, {"Open Folder"}, {"Duplicate"}, {"Rename"},
    }};
    for (std::size_t i = 0; i < kSecondary.size(); ++i) {
        ImGui::PushID(static_cast<int>(i));
        auto button =
            DrawDetailButton(ui, kSecondary[i].label, ew::DuctButtonVariant::Secondary, halfWidth);
        ImGui::PopID();
        if (button.IsErr()) {
            return button;
        }
        if (i % 2 == 0) {
            ImGui::SameLine();
        }
    }
    // Remove (danger) on its own row.
    auto remove = DrawDetailButton(ui, "Remove", ew::DuctButtonVariant::Danger, halfWidth);
    if (remove.IsErr()) {
        return remove;
    }

    ImGui::SeparatorText("Details");
    DrawMetaRow("Engine version", row.engineVersion);
    DrawMetaRow("Created", row.created);
    DrawMetaRow("Last edited", row.lastEdited);
    DrawMetaRow("Project type", row.projectType);
    return Result<void>::Ok();
}

// --- Region: status bar -----------------------------------------------------
void DrawStatusBar() {
    ImGui::Separator();
    ImGui::TextDisabled("Duct Engine 0.1.0-dev");
    ImGui::SameLine();
    const char* middle = "5 items indexed";
    const float middleWidth = ImGui::CalcTextSize(middle).x;
    ImGui::SameLine((ImGui::GetContentRegionMax().x - middleWidth) * 0.5F);
    ImGui::TextDisabled("%s", middle);
    const char* right = "Check for Updates";
    ImGui::SameLine(ImGui::GetContentRegionMax().x - ImGui::CalcTextSize(right).x);
    ImGui::TextDisabled("%s", right);
}

} // namespace

auto DrawUiLabProjectManagerShowcasePage(UiLabAppState& state, const ui_runtime::UiDrawContext& ui,
                                         const dgui::DguiContext* dgui) -> Result<void> {
    (void)dgui;
    ApplyPagePlacement(state);
    if (!ImGui::Begin("Project Manager Showcase", nullptr, ImGuiWindowFlags_NoCollapse)) {
        ImGui::End();
        return Result<void>::Ok();
    }

    ProjectManagerShowcaseState& showcase = state.showcase;

    auto tabs = DrawTabBar(showcase, ui);
    RecordShowcaseError(state, "Showcase tab bar", tabs);
    ImGui::Spacing();

    auto toolbar = DrawToolbar(showcase, ui);
    RecordShowcaseError(state, "Showcase toolbar", toolbar);
    ImGui::Spacing();

    // Reserve space for the status bar below the split columns.
    const float statusBarHeight = ImGui::GetFrameHeightWithSpacing();
    const float splitHeight =
        ImGui::GetContentRegionAvail().y - statusBarHeight - ImGui::GetStyle().ItemSpacing.y;
    const float listWidth = ImGui::GetContentRegionAvail().x * 0.62F;

    if (ImGui::BeginChild("showcase_list", ImVec2{listWidth, splitHeight})) {
        auto list = DrawProjectList(showcase, ui, &state.inspector.cardStyle);
        RecordShowcaseError(state, "Showcase project list", list);
    }
    ImGui::EndChild();

    ImGui::SameLine();

    if (ImGui::BeginChild("showcase_detail", ImVec2{0.0F, splitHeight}, ImGuiChildFlags_Borders)) {
        auto detail = DrawDetailPanel(showcase, ui);
        RecordShowcaseError(state, "Showcase detail panel", detail);
    }
    ImGui::EndChild();

    DrawStatusBar();

    ImGui::End();
    return Result<void>::Ok();
}

} // namespace duct::ui_lab
