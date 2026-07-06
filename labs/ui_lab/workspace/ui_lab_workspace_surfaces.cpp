#include "labs/ui_lab/workspace/ui_lab_workspace_surfaces.h"

#include "engine/ui/dgui/dgui_draw.h"
#include "engine/ui/dgui/dgui_widgets.h"
#include "engine/ui/editor_widgets/duct_button.h"
#include "engine/ui/editor_widgets/duct_feedback.h"
#include "engine/ui/editor_widgets/duct_panel_shell.h"
#include "engine/ui/editor_widgets/duct_project_widgets.h"

#include <imgui.h>

#include <algorithm>
#include <array>
#include <cstddef>
#include <string>
#include <string_view>

namespace duct::ui_lab {

namespace {

constexpr float kLauncherActionColumnWidth = 184.0F;
constexpr float kLauncherModalContentWidth = 460.0F;
constexpr const char* kLabNewProjectModalId = "New Project##ui_lab_launcher_new";
constexpr const char* kLabImportModalId = "Import Project##ui_lab_launcher_import";
constexpr const char* kLabScanModalId = "Scan Folder##ui_lab_launcher_scan";
constexpr const char* kLabOpenPathModalId = "Open Project##ui_lab_launcher_open";

[[nodiscard]] auto ToRect(const ImVec2& min, const ImVec2& size) noexcept -> dgui::DguiRect {
    return dgui::DguiRect{
        .min = dgui::DguiVec2{.x = min.x, .y = min.y},
        .max = dgui::DguiVec2{.x = min.x + size.x, .y = min.y + size.y},
    };
}

void RecordButton(UiLabWorkspaceState& workspace, const char* surface, const char* action,
                  const char* detail = "") {
    if (ImGui::Button(action)) {
        workspace.actions.Record(surface, action, detail);
    }
}

void DrawFixtureSummary(const UiLabWorkspaceFixture& fixture) {
    ImGui::Text("Project: %s", fixture.hasProject ? fixture.projectName.c_str() : "<none>");
    ImGui::Text("Scene: %s", fixture.sceneName.c_str());
    ImGui::Text("Dirty: %s", fixture.documentDirty ? "yes" : "no");
    ImGui::Text("Save As: %s", fixture.saveAsRequired ? "required" : "not required");
}

struct LabProjectRow {
    const char* name = nullptr;
    const char* path = nullptr;
    editor_widgets::DuctProjectRowState state = editor_widgets::DuctProjectRowState::Valid;
    const char* lastOpened = nullptr;
};

constexpr std::array<LabProjectRow, 4> kLauncherRows{{
    LabProjectRow{
        .name = "DuctLabProject",
        .path = "D:\\DuctLab\\Projects\\DuctLabProject\\DuctLabProject.ductproj",
        .state = editor_widgets::DuctProjectRowState::Valid,
        .lastOpened = "Today",
    },
    LabProjectRow{
        .name = "MissingProject",
        .path = "D:\\DuctLab\\Missing\\MissingProject.ductproj",
        .state = editor_widgets::DuctProjectRowState::Missing,
        .lastOpened = "Missing on disk",
    },
    LabProjectRow{
        .name = "CorruptIndexFixture",
        .path = "D:\\DuctLab\\Corrupt\\CorruptIndexFixture.ductproj",
        .state = editor_widgets::DuctProjectRowState::Corrupt,
        .lastOpened = "Corrupt manifest",
    },
    LabProjectRow{
        .name = "LongPathVisualStress",
        .path = "D:\\DuctLab\\Projects\\Very\\Long\\Nested\\Path\\That\\Should\\Clip\\Cleanly\\LongPathVisualStress.ductproj",
        .state = editor_widgets::DuctProjectRowState::Valid,
        .lastOpened = "Yesterday",
    },
}};

[[nodiscard]] auto ContainsText(std::string_view haystack, std::string_view needle) -> bool {
    if (needle.empty()) {
        return true;
    }
    return haystack.find(needle) != std::string_view::npos;
}

void RecordLauncherAction(UiLabWorkspaceState& workspace, const char* action,
                          const char* detail = "") {
    workspace.actions.Record("launcher", action, detail);
    workspace.diagnostic = std::string("Project Launcher mock action: ") + action;
}

[[nodiscard]] auto DrawLauncherBanner(UiLabWorkspaceSurfaceContext& context,
                                      editor_widgets::DuctFeedbackKind kind, const char* message)
    -> Result<void> {
    auto banner = editor_widgets::DuctFeedbackBanner(
        context.ui, editor_widgets::DuctFeedbackBannerDesc{
                        .kind = kind,
                        .message = message,
                        .width = ImGui::GetContentRegionAvail().x,
                    });
    if (banner.IsErr()) {
        return Result<void>::Err(banner.GetError(), std::string(banner.GetMessage()));
    }
    return Result<void>::Ok();
}

[[nodiscard]] auto DrawLauncherButton(UiLabWorkspaceSurfaceContext& context, const char* label,
                                      editor_widgets::DuctButtonVariant variant, bool disabled,
                                      bool& clickedOut) -> Result<void> {
    auto button = editor_widgets::DuctTextButton(
        context.ui, editor_widgets::DuctButtonDesc{
                        .label = label,
                        .variant = variant,
                        .state = disabled ? editor_widgets::DuctButtonStateFlags::Disabled
                                          : editor_widgets::DuctButtonStateFlags::None,
                        .width = ImGui::GetContentRegionAvail().x,
                    });
    if (button.IsErr()) {
        return Result<void>::Err(button.GetError(), std::string(button.GetMessage()));
    }
    clickedOut = !disabled && button.Unwrap().clicked;
    return Result<void>::Ok();
}

[[nodiscard]] auto DrawLauncherProjectList(UiLabWorkspaceSurfaceContext& context,
                                           std::string_view searchNeedle) -> Result<void> {
    auto& launcher = context.workspace.launcher;
    if (context.workspace.fixture.blockingDiagnostic) {
        ImGui::TextWrapped(
            "Recent projects are unavailable until the index is repaired. Use Reset Index in "
            "the action column to rebuild it.");
        return Result<void>::Ok();
    }

    const float rowWidth = ImGui::GetContentRegionAvail().x;
    std::size_t matchCount = 0;
    for (std::size_t i = 0; i < kLauncherRows.size(); ++i) {
        const auto& entry = kLauncherRows[i];
        if (!ContainsText(entry.name, searchNeedle) && !ContainsText(entry.path, searchNeedle)) {
            continue;
        }
        ++matchCount;
        ImGui::PushID(static_cast<int>(i));
        auto row = editor_widgets::DuctProjectRow(
            context.ui, editor_widgets::DuctProjectRowDesc{
                            .displayName = entry.name,
                            .path = entry.path,
                            .state = entry.state,
                            .favorite = launcher.favorites[i],
                            .lastOpenedText = entry.lastOpened,
                            .selected = launcher.selectedRow == static_cast<std::int32_t>(i),
                            .disabled = false,
                            .favoriteActionId = editor_widgets::DuctWidgetActionId{1},
                            .width = std::max(0.0F, rowWidth - 56.0F),
                        });
        if (row.IsErr()) {
            ImGui::PopID();
            return Result<void>::Err(row.GetError(), std::string(row.GetMessage()));
        }
        const auto result = row.Unwrap();
        if (editor_widgets::IsValid(result.clickedActionId)) {
            launcher.favorites[i] = !launcher.favorites[i];
            RecordLauncherAction(context.workspace, launcher.favorites[i] ? "Pin" : "Unpin",
                                 entry.name);
        }
        if (result.clicked) {
            launcher.selectedRow = static_cast<std::int32_t>(i);
            RecordLauncherAction(context.workspace, "Select", entry.name);
        }
        if (result.hovered && entry.state == editor_widgets::DuctProjectRowState::Valid &&
            ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) {
            launcher.selectedRow = static_cast<std::int32_t>(i);
            RecordLauncherAction(context.workspace, "Open Recent", entry.name);
        }
        ImGui::PopID();
    }

    if (matchCount == 0) {
        auto empty = editor_widgets::DuctEmptyState(
            context.ui, editor_widgets::DuctEmptyStateDesc{
                            .iconRole = imgui_theme::EditorIconRole::SearchFolder,
                            .title = "No projects match your search",
                            .detail = "Clear the filter or try another project name.",
                            .width = rowWidth,
                        });
        if (empty.IsErr()) {
            return Result<void>::Err(empty.GetError(), std::string(empty.GetMessage()));
        }
    }
    return Result<void>::Ok();
}

[[nodiscard]] auto SelectedLauncherRow(const UiLabProjectLauncherMockState& launcher)
    -> const LabProjectRow* {
    if (launcher.selectedRow < 0 ||
        launcher.selectedRow >= static_cast<std::int32_t>(kLauncherRows.size())) {
        return nullptr;
    }
    return &kLauncherRows[static_cast<std::size_t>(launcher.selectedRow)];
}

[[nodiscard]] auto DrawLauncherActionColumn(UiLabWorkspaceSurfaceContext& context) -> Result<void> {
    auto& launcher = context.workspace.launcher;
    const auto* selected = SelectedLauncherRow(launcher);
    const bool hasSelection = selected != nullptr;
    const bool canOpenSelection =
        hasSelection && selected->state == editor_widgets::DuctProjectRowState::Valid;

    bool newClicked = false;
    bool importClicked = false;
    bool scanClicked = false;
    bool openPathClicked = false;
    if (auto r = DrawLauncherButton(context, "New Project",
                                    editor_widgets::DuctButtonVariant::Primary, false,
                                    newClicked);
        r.IsErr()) {
        return r;
    }
    if (auto r = DrawLauncherButton(context, "Import",
                                    editor_widgets::DuctButtonVariant::Secondary, false,
                                    importClicked);
        r.IsErr()) {
        return r;
    }
    if (auto r =
            DrawLauncherButton(context, "Scan", editor_widgets::DuctButtonVariant::Secondary,
                               false, scanClicked);
        r.IsErr()) {
        return r;
    }
    if (auto r = DrawLauncherButton(context, "Open Path",
                                    editor_widgets::DuctButtonVariant::Secondary, false,
                                    openPathClicked);
        r.IsErr()) {
        return r;
    }
    if (newClicked) {
        ImGui::OpenPopup(kLabNewProjectModalId);
    }
    if (importClicked) {
        ImGui::OpenPopup(kLabImportModalId);
    }
    if (scanClicked) {
        ImGui::OpenPopup(kLabScanModalId);
    }
    if (openPathClicked) {
        ImGui::OpenPopup(kLabOpenPathModalId);
    }

    ImGui::Separator();

    bool editClicked = false;
    bool revealClicked = false;
    bool refreshClicked = false;
    bool favoriteClicked = false;
    bool removeClicked = false;
    if (auto r = DrawLauncherButton(context, "Edit", editor_widgets::DuctButtonVariant::Primary,
                                    !canOpenSelection, editClicked);
        r.IsErr()) {
        return r;
    }
    if (auto r = DrawLauncherButton(context, "Reveal",
                                    editor_widgets::DuctButtonVariant::Secondary, !hasSelection,
                                    revealClicked);
        r.IsErr()) {
        return r;
    }
    if (auto r = DrawLauncherButton(context, "Refresh",
                                    editor_widgets::DuctButtonVariant::Secondary, !hasSelection,
                                    refreshClicked);
        r.IsErr()) {
        return r;
    }
    const bool selectedFavorite =
        hasSelection && launcher.favorites[static_cast<std::size_t>(launcher.selectedRow)];
    if (auto r =
            DrawLauncherButton(context, selectedFavorite ? "Unpin" : "Pin",
                               editor_widgets::DuctButtonVariant::Secondary, !hasSelection,
                               favoriteClicked);
        r.IsErr()) {
        return r;
    }
    if (auto r = DrawLauncherButton(context, "Remove", editor_widgets::DuctButtonVariant::Danger,
                                    !hasSelection, removeClicked);
        r.IsErr()) {
        return r;
    }

    if (editClicked) {
        RecordLauncherAction(context.workspace, "Edit", selected->name);
    }
    if (revealClicked) {
        RecordLauncherAction(context.workspace, "Reveal", selected->path);
    }
    if (refreshClicked) {
        RecordLauncherAction(context.workspace, "Refresh", selected->name);
    }
    if (favoriteClicked) {
        const auto index = static_cast<std::size_t>(launcher.selectedRow);
        launcher.favorites[index] = !launcher.favorites[index];
        RecordLauncherAction(context.workspace, launcher.favorites[index] ? "Pin" : "Unpin",
                             selected->name);
    }
    if (removeClicked) {
        RecordLauncherAction(context.workspace, "Remove", selected->name);
    }

    if (context.workspace.fixture.blockingDiagnostic) {
        ImGui::Separator();
        bool resetClicked = false;
        if (auto r = DrawLauncherButton(context, "Reset Index",
                                        editor_widgets::DuctButtonVariant::Danger, false,
                                        resetClicked);
            r.IsErr()) {
            return r;
        }
        if (resetClicked) {
            RecordLauncherAction(context.workspace, "Reset Index", "mock corrupt index repair");
        }
    }

    return Result<void>::Ok();
}

template <std::size_t Size>
void DrawLauncherMockPathField(UiLabWorkspaceState& workspace, const char* label,
                               const char* inputId, const char* browseAction,
                               std::array<char, Size>& buffer) {
    ImGui::TextUnformatted(label);
    ImGui::SetNextItemWidth(std::max(0.0F, kLauncherModalContentWidth - 96.0F));
    ImGui::InputText(inputId, buffer.data(), buffer.size());
    ImGui::SameLine();
    if (ImGui::Button("Browse")) {
        RecordLauncherAction(workspace, browseAction, "mock native dialog");
    }
}

[[nodiscard]] auto DrawLauncherMockPrimaryButton(UiLabWorkspaceSurfaceContext& context,
                                                 const char* label) -> Result<bool> {
    auto button = editor_widgets::DuctTextButton(
        context.ui, editor_widgets::DuctButtonDesc{
                        .label = label,
                        .variant = editor_widgets::DuctButtonVariant::Primary,
                    });
    if (button.IsErr()) {
        return Result<bool>::Err(button.GetError(), std::string(button.GetMessage()));
    }
    return Result<bool>::Ok(button.Unwrap().clicked);
}

[[nodiscard]] auto DrawLauncherModals(UiLabWorkspaceSurfaceContext& context) -> Result<void> {
    auto& launcher = context.workspace.launcher;
    ImGui::SetNextWindowSize(ImVec2{kLauncherModalContentWidth + 32.0F, 0.0F},
                             ImGuiCond_Appearing);
    if (ImGui::BeginPopupModal(kLabNewProjectModalId, nullptr,
                               ImGuiWindowFlags_AlwaysAutoResize)) {
        ImGui::TextUnformatted("Project name");
        ImGui::SetNextItemWidth(kLauncherModalContentWidth);
        ImGui::InputText("##ui_lab_modal_project_name", launcher.newProjectName.data(),
                         launcher.newProjectName.size());
        DrawLauncherMockPathField(context.workspace, "Parent folder", "##ui_lab_modal_parent",
                                  "Browse Create Parent", launcher.newProjectParent);
        ImGui::Separator();
        auto createClicked = DrawLauncherMockPrimaryButton(context, "Create");
        if (createClicked.IsErr()) {
            ImGui::EndPopup();
            return Result<void>::Err(createClicked.GetError(),
                                     std::string(createClicked.GetMessage()));
        }
        if (createClicked.Unwrap()) {
            RecordLauncherAction(context.workspace, "Create Project",
                                 launcher.newProjectName.data());
            ImGui::CloseCurrentPopup();
        }
        ImGui::SameLine();
        if (ImGui::Button("Cancel")) {
            ImGui::CloseCurrentPopup();
        }
        ImGui::EndPopup();
    }

    ImGui::SetNextWindowSize(ImVec2{kLauncherModalContentWidth + 32.0F, 0.0F},
                             ImGuiCond_Appearing);
    if (ImGui::BeginPopupModal(kLabImportModalId, nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
        DrawLauncherMockPathField(context.workspace, "Project path (.ductproj)",
                                  "##ui_lab_modal_import", "Browse Import",
                                  launcher.importProjectPath);
        ImGui::Separator();
        auto importClicked = DrawLauncherMockPrimaryButton(context, "Import");
        if (importClicked.IsErr()) {
            ImGui::EndPopup();
            return Result<void>::Err(importClicked.GetError(),
                                     std::string(importClicked.GetMessage()));
        }
        if (importClicked.Unwrap()) {
            RecordLauncherAction(context.workspace, "Import Project",
                                 launcher.importProjectPath.data());
            ImGui::CloseCurrentPopup();
        }
        ImGui::SameLine();
        if (ImGui::Button("Cancel")) {
            ImGui::CloseCurrentPopup();
        }
        ImGui::EndPopup();
    }

    ImGui::SetNextWindowSize(ImVec2{kLauncherModalContentWidth + 32.0F, 0.0F},
                             ImGuiCond_Appearing);
    if (ImGui::BeginPopupModal(kLabScanModalId, nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
        DrawLauncherMockPathField(context.workspace, "Scan folder", "##ui_lab_modal_scan",
                                  "Browse Scan", launcher.scanFolderPath);
        ImGui::Separator();
        auto scanClicked = DrawLauncherMockPrimaryButton(context, "Scan");
        if (scanClicked.IsErr()) {
            ImGui::EndPopup();
            return Result<void>::Err(scanClicked.GetError(),
                                     std::string(scanClicked.GetMessage()));
        }
        if (scanClicked.Unwrap()) {
            RecordLauncherAction(context.workspace, "Scan Folder", launcher.scanFolderPath.data());
            ImGui::CloseCurrentPopup();
        }
        ImGui::SameLine();
        if (ImGui::Button("Cancel")) {
            ImGui::CloseCurrentPopup();
        }
        ImGui::EndPopup();
    }

    ImGui::SetNextWindowSize(ImVec2{kLauncherModalContentWidth + 32.0F, 0.0F},
                             ImGuiCond_Appearing);
    if (ImGui::BeginPopupModal(kLabOpenPathModalId, nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
        DrawLauncherMockPathField(context.workspace, "Project path (.ductproj)",
                                  "##ui_lab_modal_open", "Browse Open",
                                  launcher.openProjectPath);
        ImGui::Separator();
        auto openClicked = DrawLauncherMockPrimaryButton(context, "Open");
        if (openClicked.IsErr()) {
            ImGui::EndPopup();
            return Result<void>::Err(openClicked.GetError(),
                                     std::string(openClicked.GetMessage()));
        }
        if (openClicked.Unwrap()) {
            RecordLauncherAction(context.workspace, "Open Path", launcher.openProjectPath.data());
            ImGui::CloseCurrentPopup();
        }
        ImGui::SameLine();
        if (ImGui::Button("Cancel")) {
            ImGui::CloseCurrentPopup();
        }
        ImGui::EndPopup();
    }

    return Result<void>::Ok();
}

} // namespace

auto DrawDefaultLauncherWorkspaceSurface(UiLabWorkspaceSurfaceContext& context) -> Result<void> {
    auto header = editor_widgets::DuctPanelHeader(
        context.ui, editor_widgets::DuctPanelHeaderDesc{
                        .title = "Project Launcher",
                        .subtitle = "Open a recent project or enter a project path.",
                        .hasLeadingIcon = true,
                        .leadingIconRole = imgui_theme::EditorIconRole::DuctLogo,
                        .width = ImGui::GetContentRegionAvail().x,
                    });
    if (header.IsErr()) {
        return Result<void>::Err(header.GetError(), std::string(header.GetMessage()));
    }

    if (context.workspace.fixture.blockingDiagnostic) {
        auto banner = DrawLauncherBanner(context, editor_widgets::DuctFeedbackKind::Error,
                                         context.workspace.fixture.diagnostic.c_str());
        if (banner.IsErr()) {
            return banner;
        }
    } else if (!context.workspace.diagnostic.empty()) {
        auto banner = DrawLauncherBanner(context, editor_widgets::DuctFeedbackKind::Info,
                                         context.workspace.diagnostic.c_str());
        if (banner.IsErr()) {
            return banner;
        }
    }

    auto dguiContext = dgui::BeginDguiFrame(context.ui);
    if (dguiContext.IsErr()) {
        return Result<void>::Err(dguiContext.GetError(), std::string(dguiContext.GetMessage()));
    }
    auto search =
        dgui::SearchBox(dguiContext.Unwrap(), dgui::DguiSearchBoxDesc{
                                                  .label = "Search projects",
                                                  .buffer = context.workspace.launcher.search.data(),
                                                  .bufferSize =
                                                      context.workspace.launcher.search.size(),
                                                  .placeholder = "Search projects",
                                                  .width = ImGui::GetContentRegionAvail().x,
                                              });
    if (search.IsErr()) {
        return Result<void>::Err(search.GetError(), std::string(search.GetMessage()));
    }

    ImGui::Separator();
    const float contentWidth = ImGui::GetContentRegionAvail().x;
    const float bodyHeight = std::max(280.0F, ImGui::GetContentRegionAvail().y);
    Result<void> listResult = Result<void>::Ok();
    if (ImGui::BeginChild("ui_lab_launcher_project_list",
                          ImVec2{std::max(0.0F, contentWidth - kLauncherActionColumnWidth - 8.0F),
                                 bodyHeight},
                          ImGuiChildFlags_Borders)) {
        listResult =
            DrawLauncherProjectList(context, context.workspace.launcher.search.data());
    }
    ImGui::EndChild();
    if (listResult.IsErr()) {
        return listResult;
    }

    ImGui::SameLine();

    Result<void> columnResult = Result<void>::Ok();
    if (ImGui::BeginChild("ui_lab_launcher_action_column",
                          ImVec2{kLauncherActionColumnWidth, bodyHeight})) {
        columnResult = DrawLauncherActionColumn(context);
    }
    ImGui::EndChild();
    if (columnResult.IsErr()) {
        return columnResult;
    }

    auto modals = DrawLauncherModals(context);
    if (modals.IsErr()) {
        return modals;
    }
    return Result<void>::Ok();
}

auto DrawDefaultWorkspaceViewportSlot(UiLabWorkspaceSurfaceContext& context) -> Result<void> {
    const auto& fixture = context.workspace.fixture;
    const ImVec2 pos = ImGui::GetCursorScreenPos();
    const ImVec2 size{ImGui::GetContentRegionAvail().x, 180.0F};
    ImGui::Dummy(size);
    if (context.dgui != nullptr) {
        const dgui::DguiRect rect = ToRect(pos, size);
        auto surface =
            dgui::DrawSurface(*context.dgui, dgui::DguiSurfaceDesc{
                                                 .rect = rect,
                                                 .surface = dgui::DguiSurfaceRole::AppBg,
                                                 .stroke = dgui::DguiStrokeRole::Accent,
                                                 .radius = context.dgui->style.metrics.radiusSm,
                                             });
        if (surface.IsErr()) {
            return surface;
        }
        const char* label = fixture.viewportTextureAvailable ? "Viewport texture fixture"
                                                             : "Missing viewport texture fixture";
        auto text = dgui::DrawTextClipped(*context.dgui, rect, dgui::DguiTextRole::Muted, label,
                                          dgui::DguiTextAlign::Center);
        if (text.IsErr()) {
            return text;
        }
    } else {
        ImDrawList* drawList = ImGui::GetWindowDrawList();
        drawList->AddRectFilled(pos, ImVec2{pos.x + size.x, pos.y + size.y},
                                IM_COL32(12, 14, 18, 255), 3.0F);
    }
    return Result<void>::Ok();
}

auto DrawDefaultEditorWorkspaceSurface(UiLabWorkspaceSurfaceContext& context) -> Result<void> {
    auto& workspace = context.workspace;
    ImGui::SeparatorText("Editor Workspace Experiment");
    DrawFixtureSummary(workspace.fixture);
    if (workspace.fixture.blockingDiagnostic) {
        ImGui::TextWrapped("%s", workspace.fixture.diagnostic.c_str());
    }

    if (ImGui::Button("Save")) {
        workspace.actions.Record("editor", "Save", workspace.fixture.sceneName);
        if (workspace.fixture.saveAsRequired) {
            workspace.diagnostic = "Save requested; Save As is required by the fixture.";
        } else {
            workspace.fixture.documentDirty = false;
            workspace.diagnostic.clear();
        }
    }
    ImGui::SameLine();
    if (ImGui::Button("Save As")) {
        workspace.actions.Record("editor", "Save As", workspace.fixture.sceneName);
        workspace.fixture.saveAsRequired = false;
        workspace.fixture.documentDirty = false;
        workspace.diagnostic.clear();
    }
    ImGui::SameLine();
    if (ImGui::Button("Discard")) {
        workspace.actions.Record("editor", "Discard", workspace.fixture.sceneName);
        workspace.fixture.documentDirty = false;
    }
    ImGui::SameLine();
    if (ImGui::Button("Cancel Close")) {
        workspace.actions.Record("editor", "Cancel Close", workspace.fixture.sceneName);
    }

    return (context.viewportSlot != nullptr ? context.viewportSlot
                                            : DrawDefaultWorkspaceViewportSlot)(context);
}

auto DrawDefaultChromeWorkspaceSurface(UiLabWorkspaceSurfaceContext& context) -> Result<void> {
    auto& workspace = context.workspace;
    ImGui::SeparatorText("Window Chrome Experiment");
    ImGui::Text("Mode: %s",
                workspace.fixture.customChrome ? "Custom editor chrome" : "Native decorated");
    if (workspace.fixture.dpiChromeRestartRequired) {
        ImGui::TextWrapped("%s", workspace.fixture.diagnostic.c_str());
    }

    const ImVec2 origin = ImGui::GetCursorScreenPos();
    const ImVec2 size{ImGui::GetContentRegionAvail().x, 112.0F};
    ImDrawList* drawList = ImGui::GetWindowDrawList();
    drawList->AddRectFilled(origin, ImVec2{origin.x + size.x, origin.y + size.y},
                            IM_COL32(22, 25, 30, 255), 4.0F);
    drawList->AddRectFilled(origin, ImVec2{origin.x + size.x, origin.y + 30.0F},
                            IM_COL32(38, 43, 50, 255), 4.0F);
    drawList->AddText(ImVec2{origin.x + 10.0F, origin.y + 8.0F}, IM_COL32(210, 218, 230, 255),
                      "drag/caption region");
    const float buttonY = origin.y + 4.0F;
    const std::array<const char*, 3> buttons{{"_", "[]", "x"}};
    for (std::size_t i = 0; i < buttons.size(); ++i) {
        const float x = origin.x + size.x - 116.0F + (static_cast<float>(i) * 38.0F);
        drawList->AddRectFilled(ImVec2{x, buttonY}, ImVec2{x + 34.0F, buttonY + 22.0F},
                                IM_COL32(53, 60, 70, 255), 3.0F);
        drawList->AddText(ImVec2{x + 10.0F, buttonY + 4.0F}, IM_COL32(230, 235, 242, 255),
                          buttons[i]);
    }
    ImGui::Dummy(size);

    RecordButton(workspace, "chrome", "Minimize", "mock window command");
    ImGui::SameLine();
    RecordButton(workspace, "chrome", "Maximize", "mock window command");
    ImGui::SameLine();
    RecordButton(workspace, "chrome", "Close", "mock dirty close request");

    const char* checklistLabels[] = {
        "DWM shadow visible",
        "rounded corners preserved",
        "snap/tile still opens",
        "caption drag works",
        "edge resize works",
        "min/max/close dispatches commands",
        "native dialog is window-modal",
    };
    for (std::size_t i = 0; i < workspace.manualGate.checklist.size(); ++i) {
        ImGui::Checkbox(checklistLabels[i], &workspace.manualGate.checklist[i]);
    }
    ImGui::InputTextMultiline("Manual gate notes", workspace.manualGate.notes.data(),
                              workspace.manualGate.notes.size(), ImVec2{-1.0F, 54.0F});
    return Result<void>::Ok();
}

} // namespace duct::ui_lab
