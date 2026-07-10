#include "engine/ui/editor_surfaces/project_manager_surface.h"

#include "engine/ui/dgui/dgui_context.h"
#include "engine/ui/dgui/dgui_widgets.h"
#include "engine/ui/editor_surfaces/project_manager_responsive.h"
#include "engine/ui/editor_surfaces/project_manager_surface_actions_internal.h"
#include "engine/ui/editor_widgets/duct_button.h"
#include "engine/ui/editor_widgets/duct_feedback.h"
#include "engine/ui/editor_widgets/duct_panel_shell.h"
#include "engine/ui/editor_widgets/duct_project_widgets.h"
#include "engine/ui/imgui_theme/generated/editor_icon_roles.generated.h"

#include <imgui.h>

#include <algorithm>
#include <cctype>
#include <cstddef>
#include <cstring>
#include <string>
#include <string_view>

namespace duct::editor::ui {

namespace {

constexpr float kModalContentWidth = 420.0F;
constexpr const char* kNewProjectModalId = "New Project##manager_new";
constexpr const char* kImportModalId = "Import Project##manager_import";
constexpr const char* kScanModalId = "Scan Folder##manager_scan";
constexpr const char* kOpenPathModalId = "Open Project##manager_open";

[[nodiscard]] auto ToRowState(ProjectManagerRowState state) noexcept
    -> editor_widgets::DuctProjectRowState {
    switch (state) {
    case ProjectManagerRowState::Missing:
        return editor_widgets::DuctProjectRowState::Missing;
    case ProjectManagerRowState::Corrupt:
        return editor_widgets::DuctProjectRowState::Corrupt;
    case ProjectManagerRowState::Valid:
        break;
    }
    return editor_widgets::DuctProjectRowState::Valid;
}

[[nodiscard]] auto ToFeedbackKind(ProjectManagerBannerKind kind) noexcept
    -> editor_widgets::DuctFeedbackKind {
    switch (kind) {
    case ProjectManagerBannerKind::Warning:
        return editor_widgets::DuctFeedbackKind::Warning;
    case ProjectManagerBannerKind::Error:
        return editor_widgets::DuctFeedbackKind::Error;
    case ProjectManagerBannerKind::Info:
        break;
    }
    return editor_widgets::DuctFeedbackKind::Info;
}

[[nodiscard]] auto SafeText(const char* text) noexcept -> const char* {
    return text != nullptr ? text : "";
}

[[nodiscard]] auto TextView(const char* text) noexcept -> std::string_view {
    return SafeText(text);
}

[[nodiscard]] auto ToLowerAscii(std::string_view value) -> std::string {
    std::string out{value};
    std::transform(out.begin(), out.end(), out.begin(),
                   [](unsigned char ch) { return static_cast<char>(std::tolower(ch)); });
    return out;
}

[[nodiscard]] auto MatchesSearch(const ProjectManagerRowView& row, std::string_view needleLower)
    -> bool {
    if (needleLower.empty()) {
        return true;
    }
    const std::string display = ToLowerAscii(TextView(row.displayName));
    if (display.find(needleLower) != std::string::npos) {
        return true;
    }
    const std::string path = ToLowerAscii(TextView(row.path));
    return path.find(needleLower) != std::string::npos;
}

[[nodiscard]] auto DrawProjectList(const ui_runtime::UiDrawContext& ui,
                                   const ProjectManagerSurfaceViewModel& model,
                                   const std::string& searchNeedle,
                                   ProjectManagerSurfaceResult& result) -> Result<void> {
    if (model.rows.empty()) {
        const float rowWidth = ImGui::GetContentRegionAvail().x;
        auto empty = editor_widgets::DuctEmptyState(
            ui, editor_widgets::DuctEmptyStateDesc{
                    .title = "No recent projects",
                    .detail = "Use New Project, Import, or Open to get started.",
                    .width = rowWidth,
                });
        if (empty.IsErr()) {
            return Result<void>::Err(empty.GetError(), std::string(empty.GetMessage()));
        }
        return Result<void>::Ok();
    }

    std::size_t matchCount = 0;
    for (const auto& row : model.rows) {
        if (!MatchesSearch(row, searchNeedle)) {
            continue;
        }
        ++matchCount;
        const std::string rowId{row.stableId};
        const bool isValid = row.state == ProjectManagerRowState::Valid;

        ImGui::PushID(rowId.c_str());
        const float rowWidth = ImGui::GetContentRegionAvail().x;
        auto rowResult = editor_widgets::DuctProjectRow(
            ui, editor_widgets::DuctProjectRowDesc{
                    .displayName = SafeText(row.displayName),
                    .path = SafeText(row.path),
                    .state = ToRowState(row.state),
                    .favorite = row.favorite,
                    .lastOpenedText = SafeText(row.lastOpenedText),
                    .selected = row.selected,
                    .disabled = false,
                    .favoriteActionId = editor_widgets::DuctWidgetActionId{1},
                    .width = std::max(0.0F, rowWidth - 56.0F),
                });
        if (rowResult.IsErr()) {
            ImGui::PopID();
            return Result<void>::Err(rowResult.GetError(), std::string(rowResult.GetMessage()));
        }
        const auto unwrapped = rowResult.Unwrap();
        const bool favoriteClicked = editor_widgets::IsValid(unwrapped.clickedActionId);
        const bool rowDoubleClicked =
            unwrapped.hovered && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left);
        const auto rowActions =
            detail::AppendProjectRowActions(row,
                                            detail::ProjectManagerRowInput{
                                                .rowClicked = unwrapped.clicked,
                                                .favoriteClicked = favoriteClicked,
                                                .rowDoubleClicked = rowDoubleClicked,
                                            },
                                            result);
        if (rowActions.IsErr()) {
            ImGui::PopID();
            return Result<void>::Err(rowActions.GetError(), std::string(rowActions.GetMessage()));
        }
        if (favoriteClicked || (rowDoubleClicked && isValid)) {
            ImGui::PopID();
            break;
        }
        ImGui::PopID();
    }

    if (matchCount == 0) {
        ImGui::TextDisabled("No projects match your search.");
    }
    return Result<void>::Ok();
}

[[nodiscard]] auto DrawActionColumn(const ui_runtime::UiDrawContext& ui,
                                    const ProjectManagerSurfaceViewModel& model,
                                    ProjectManagerSurfaceResult& result) -> Result<void> {
    const float columnWidth = ImGui::GetContentRegionAvail().x;
    const auto emit = [&](const char* label, editor_widgets::DuctButtonVariant variant,
                          bool disabled, bool& clickedOut) -> Result<void> {
        auto button = editor_widgets::DuctTextButton(
            ui, editor_widgets::DuctButtonDesc{
                    .label = label,
                    .variant = variant,
                    .state = disabled ? editor_widgets::DuctButtonStateFlags::Disabled
                                      : editor_widgets::DuctButtonStateFlags::None,
                    .width = columnWidth,
                });
        if (button.IsErr()) {
            return Result<void>::Err(button.GetError(), std::string(button.GetMessage()));
        }
        clickedOut = !disabled && button.Unwrap().clicked;
        return Result<void>::Ok();
    };

    bool newClicked = false;
    bool importClicked = false;
    bool scanClicked = false;
    bool openPathClicked = false;
    if (auto r = emit("New Project", editor_widgets::DuctButtonVariant::Primary, false, newClicked);
        r.IsErr()) {
        return r;
    }
    if (auto r = emit("Import", editor_widgets::DuctButtonVariant::Secondary, false, importClicked);
        r.IsErr()) {
        return r;
    }
    if (auto r = emit("Scan", editor_widgets::DuctButtonVariant::Secondary, false, scanClicked);
        r.IsErr()) {
        return r;
    }
    if (auto r =
            emit("Open Path", editor_widgets::DuctButtonVariant::Secondary, false, openPathClicked);
        r.IsErr()) {
        return r;
    }
    if (newClicked) {
        ImGui::OpenPopup(kNewProjectModalId);
    }
    if (importClicked) {
        ImGui::OpenPopup(kImportModalId);
    }
    if (scanClicked) {
        ImGui::OpenPopup(kScanModalId);
    }
    if (openPathClicked) {
        ImGui::OpenPopup(kOpenPathModalId);
    }

    ImGui::Separator();

    const bool hasSelection = !model.rows.empty() && [&model] {
        for (const auto& row : model.rows) {
            if (row.selected) {
                return true;
            }
        }
        return false;
    }();
    const auto* selectedRow = [&model]() -> const ProjectManagerRowView* {
        for (const auto& row : model.rows) {
            if (row.selected) {
                return &row;
            }
        }
        return nullptr;
    }();
    const bool canOpenSelection = hasSelection && selectedRow != nullptr &&
                                  selectedRow->state == ProjectManagerRowState::Valid;

    bool editClicked = false;
    bool revealClicked = false;
    bool refreshClicked = false;
    bool favoriteClicked = false;
    bool removeClicked = false;
    if (auto r = emit("Edit", editor_widgets::DuctButtonVariant::Primary, !canOpenSelection,
                      editClicked);
        r.IsErr()) {
        return r;
    }
    if (auto r = emit("Reveal", editor_widgets::DuctButtonVariant::Secondary, !hasSelection,
                      revealClicked);
        r.IsErr()) {
        return r;
    }
    if (auto r = emit("Refresh", editor_widgets::DuctButtonVariant::Secondary, !hasSelection,
                      refreshClicked);
        r.IsErr()) {
        return r;
    }
    const char* favoriteLabel = (selectedRow != nullptr && selectedRow->favorite) ? "Unpin" : "Pin";
    if (auto r = emit(favoriteLabel, editor_widgets::DuctButtonVariant::Secondary, !hasSelection,
                      favoriteClicked);
        r.IsErr()) {
        return r;
    }
    if (auto r =
            emit("Remove", editor_widgets::DuctButtonVariant::Danger, !hasSelection, removeClicked);
        r.IsErr()) {
        return r;
    }

    bool resetClicked = false;
    if (model.indexRepairAvailable) {
        ImGui::Separator();
        if (auto r =
                emit("Reset Index", editor_widgets::DuctButtonVariant::Danger, false, resetClicked);
            r.IsErr()) {
            return r;
        }
    }

    auto actions = detail::AppendActionColumnActions(model,
                                                     detail::ProjectManagerActionColumnInput{
                                                         .newProjectClicked = newClicked,
                                                         .importProjectClicked = importClicked,
                                                         .scanFolderClicked = scanClicked,
                                                         .openPathClicked = openPathClicked,
                                                         .editSelectedClicked = editClicked,
                                                         .revealSelectedClicked = revealClicked,
                                                         .refreshSelectedClicked = refreshClicked,
                                                         .toggleFavoriteClicked = favoriteClicked,
                                                         .removeSelectedClicked = removeClicked,
                                                         .resetIndexClicked = resetClicked,
                                                     },
                                                     result);
    if (actions.IsErr()) {
        return Result<void>::Err(actions.GetError(), std::string(actions.GetMessage()));
    }
    return Result<void>::Ok();
}

struct ModalPathFieldDesc {
    const char* label = nullptr;
    const char* inputId = nullptr;
    const char* browseId = nullptr;
};

[[nodiscard]] auto DrawModalPathField(const ModalPathFieldDesc& field, char* buffer,
                                      std::size_t bufferSize, ProjectManagerSurfaceResult& result,
                                      ProjectManagerDialogKind dialogKind) -> Result<void> {
    ImGui::TextUnformatted(field.label);
    ImGui::SetNextItemWidth(std::max(0.0F, kModalContentWidth - 96.0F));
    ImGui::InputText(field.inputId, buffer, bufferSize);
    ImGui::SameLine();
    ImGui::PushID(field.browseId);
    const bool browseClicked = ImGui::Button("Browse");
    ImGui::PopID();
    if (browseClicked) {
        detail::AppendModalActions(dialogKind,
                                   detail::ProjectManagerModalInput{.browseClicked = true}, result);
    }
    return Result<void>::Ok();
}

[[nodiscard]] auto DrawModals(const ui_runtime::UiDrawContext& ui,
                              ProjectManagerSurfaceViewModel& model,
                              ProjectManagerSurfaceResult& result) -> Result<void> {
    if (model.dialog.kind == ProjectManagerDialogKind::NewProject) {
        ImGui::OpenPopup(kNewProjectModalId);
    } else if (model.dialog.kind == ProjectManagerDialogKind::ImportProject) {
        ImGui::OpenPopup(kImportModalId);
    } else if (model.dialog.kind == ProjectManagerDialogKind::ScanFolder) {
        ImGui::OpenPopup(kScanModalId);
    } else if (model.dialog.kind == ProjectManagerDialogKind::OpenProjectPath) {
        ImGui::OpenPopup(kOpenPathModalId);
    }

    ImGui::SetNextWindowSize(ImVec2{kModalContentWidth + 32.0F, 0.0F}, ImGuiCond_Appearing);
    if (ImGui::BeginPopupModal(kNewProjectModalId, nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
        ImGui::TextUnformatted("Project name");
        ImGui::SetNextItemWidth(kModalContentWidth);
        if (model.dialog.projectNameBuffer != nullptr && model.dialog.projectNameBufferSize > 0) {
            ImGui::InputText("##modal_project_name", model.dialog.projectNameBuffer,
                             model.dialog.projectNameBufferSize);
        }
        if (auto field = DrawModalPathField(ModalPathFieldDesc{.label = "Parent folder",
                                                               .inputId = "##modal_parent_folder",
                                                               .browseId = "modal_browse_parent"},
                                            model.dialog.parentFolderBuffer,
                                            model.dialog.parentFolderBufferSize, result,
                                            ProjectManagerDialogKind::NewProject);
            field.IsErr()) {
            ImGui::EndPopup();
            return field;
        }
        ImGui::Separator();
        auto createButton = editor_widgets::DuctTextButton(
            ui, editor_widgets::DuctButtonDesc{
                    .label = "Create",
                    .variant = editor_widgets::DuctButtonVariant::Primary,
                });
        if (createButton.IsErr()) {
            ImGui::EndPopup();
            return Result<void>::Err(createButton.GetError(),
                                     std::string(createButton.GetMessage()));
        }
        if (createButton.Unwrap().clicked) {
            detail::AppendModalActions(ProjectManagerDialogKind::NewProject,
                                       detail::ProjectManagerModalInput{.confirmClicked = true},
                                       result);
            ImGui::CloseCurrentPopup();
        }
        ImGui::SameLine();
        if (ImGui::Button("Cancel")) {
            detail::AppendModalActions(ProjectManagerDialogKind::NewProject,
                                       detail::ProjectManagerModalInput{.cancelClicked = true},
                                       result);
            ImGui::CloseCurrentPopup();
        }
        ImGui::EndPopup();
    }

    ImGui::SetNextWindowSize(ImVec2{kModalContentWidth + 32.0F, 0.0F}, ImGuiCond_Appearing);
    if (ImGui::BeginPopupModal(kImportModalId, nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
        if (auto field = DrawModalPathField(ModalPathFieldDesc{.label = "Project path (.ductproj)",
                                                               .inputId = "##modal_import_path",
                                                               .browseId = "modal_browse_import"},
                                            model.dialog.importProjectPathBuffer,
                                            model.dialog.importProjectPathBufferSize, result,
                                            ProjectManagerDialogKind::ImportProject);
            field.IsErr()) {
            ImGui::EndPopup();
            return field;
        }
        ImGui::Separator();
        auto importButton = editor_widgets::DuctTextButton(
            ui, editor_widgets::DuctButtonDesc{
                    .label = "Import",
                    .variant = editor_widgets::DuctButtonVariant::Primary,
                });
        if (importButton.IsErr()) {
            ImGui::EndPopup();
            return Result<void>::Err(importButton.GetError(),
                                     std::string(importButton.GetMessage()));
        }
        if (importButton.Unwrap().clicked) {
            detail::AppendModalActions(ProjectManagerDialogKind::ImportProject,
                                       detail::ProjectManagerModalInput{.confirmClicked = true},
                                       result);
            ImGui::CloseCurrentPopup();
        }
        ImGui::SameLine();
        if (ImGui::Button("Cancel")) {
            detail::AppendModalActions(ProjectManagerDialogKind::ImportProject,
                                       detail::ProjectManagerModalInput{.cancelClicked = true},
                                       result);
            ImGui::CloseCurrentPopup();
        }
        ImGui::EndPopup();
    }

    ImGui::SetNextWindowSize(ImVec2{kModalContentWidth + 32.0F, 0.0F}, ImGuiCond_Appearing);
    if (ImGui::BeginPopupModal(kScanModalId, nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
        if (auto field = DrawModalPathField(ModalPathFieldDesc{.label = "Scan folder",
                                                               .inputId = "##modal_scan_folder",
                                                               .browseId = "modal_browse_scan"},
                                            model.dialog.scanFolderPathBuffer,
                                            model.dialog.scanFolderPathBufferSize, result,
                                            ProjectManagerDialogKind::ScanFolder);
            field.IsErr()) {
            ImGui::EndPopup();
            return field;
        }
        ImGui::Separator();
        auto scanButton = editor_widgets::DuctTextButton(
            ui, editor_widgets::DuctButtonDesc{
                    .label = "Scan",
                    .variant = editor_widgets::DuctButtonVariant::Primary,
                });
        if (scanButton.IsErr()) {
            ImGui::EndPopup();
            return Result<void>::Err(scanButton.GetError(), std::string(scanButton.GetMessage()));
        }
        if (scanButton.Unwrap().clicked) {
            detail::AppendModalActions(ProjectManagerDialogKind::ScanFolder,
                                       detail::ProjectManagerModalInput{.confirmClicked = true},
                                       result);
            ImGui::CloseCurrentPopup();
        }
        ImGui::SameLine();
        if (ImGui::Button("Cancel")) {
            detail::AppendModalActions(ProjectManagerDialogKind::ScanFolder,
                                       detail::ProjectManagerModalInput{.cancelClicked = true},
                                       result);
            ImGui::CloseCurrentPopup();
        }
        ImGui::EndPopup();
    }

    ImGui::SetNextWindowSize(ImVec2{kModalContentWidth + 32.0F, 0.0F}, ImGuiCond_Appearing);
    if (ImGui::BeginPopupModal(kOpenPathModalId, nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
        if (auto field = DrawModalPathField(ModalPathFieldDesc{.label = "Project path (.ductproj)",
                                                               .inputId = "##modal_open_path",
                                                               .browseId = "modal_browse_open"},
                                            model.dialog.openProjectPathBuffer,
                                            model.dialog.openProjectPathBufferSize, result,
                                            ProjectManagerDialogKind::OpenProjectPath);
            field.IsErr()) {
            ImGui::EndPopup();
            return field;
        }
        ImGui::Separator();
        auto openButton = editor_widgets::DuctTextButton(
            ui, editor_widgets::DuctButtonDesc{
                    .label = "Open",
                    .variant = editor_widgets::DuctButtonVariant::Primary,
                });
        if (openButton.IsErr()) {
            ImGui::EndPopup();
            return Result<void>::Err(openButton.GetError(), std::string(openButton.GetMessage()));
        }
        if (openButton.Unwrap().clicked) {
            detail::AppendModalActions(ProjectManagerDialogKind::OpenProjectPath,
                                       detail::ProjectManagerModalInput{.confirmClicked = true},
                                       result);
            ImGui::CloseCurrentPopup();
        }
        ImGui::SameLine();
        if (ImGui::Button("Cancel")) {
            detail::AppendModalActions(ProjectManagerDialogKind::OpenProjectPath,
                                       detail::ProjectManagerModalInput{.cancelClicked = true},
                                       result);
            ImGui::CloseCurrentPopup();
        }
        ImGui::EndPopup();
    }
    return Result<void>::Ok();
}

} // namespace

auto DrawProjectManagerSurface(const ui_runtime::UiDrawContext& ui,
                               ProjectManagerSurfaceViewModel& model)
    -> Result<ProjectManagerSurfaceResult> {
    if (auto validation = detail::ValidateProjectManagerSurfaceModel(model); validation.IsErr()) {
        return Result<ProjectManagerSurfaceResult>::Err(validation.GetError(),
                                                        std::string(validation.GetMessage()));
    }

    ProjectManagerSurfaceResult result;

    const float contentWidth = ImGui::GetContentRegionAvail().x;
    auto responsive = ResolveProjectManagerResponsiveLayout(contentWidth);
    if (responsive.IsErr()) {
        return Result<ProjectManagerSurfaceResult>::Err(responsive.GetError(),
                                                        std::string(responsive.GetMessage()));
    }
    const auto responsiveLayout = responsive.Unwrap();
    auto header = editor_widgets::DuctPanelHeader(
        ui, editor_widgets::DuctPanelHeaderDesc{
                .title = SafeText(model.title),
                .subtitle = SafeText(model.subtitle),
                .hasLeadingIcon = true,
                .leadingIconRole = imgui_theme::EditorIconRole::DuctLogo,
                .width = contentWidth,
            });
    if (header.IsErr()) {
        return Result<ProjectManagerSurfaceResult>::Err(header.GetError(),
                                                        std::string(header.GetMessage()));
    }

    for (const auto& banner : model.banners) {
        auto bannerResult =
            editor_widgets::DuctFeedbackBanner(ui, editor_widgets::DuctFeedbackBannerDesc{
                                                       .kind = ToFeedbackKind(banner.kind),
                                                       .message = SafeText(banner.message),
                                                       .width = contentWidth,
                                                   });
        if (bannerResult.IsErr()) {
            return Result<ProjectManagerSurfaceResult>::Err(bannerResult.GetError(),
                                                            std::string(bannerResult.GetMessage()));
        }
    }

    auto dguiContext = dgui::BeginDguiFrame(ui);
    if (dguiContext.IsErr()) {
        return Result<ProjectManagerSurfaceResult>::Err(dguiContext.GetError(),
                                                        std::string(dguiContext.GetMessage()));
    }
    auto search = dgui::SearchBox(dguiContext.Unwrap(), dgui::DguiSearchBoxDesc{
                                                            .label = "Search projects",
                                                            .buffer = model.searchBuffer,
                                                            .bufferSize = model.searchBufferSize,
                                                            .placeholder = "Search projects",
                                                            .width = contentWidth,
                                                        });
    if (search.IsErr()) {
        return Result<ProjectManagerSurfaceResult>::Err(search.GetError(),
                                                        std::string(search.GetMessage()));
    }
    detail::AppendSearchChangedAction(ImGui::IsItemEdited(), model.searchBuffer,
                                      model.searchBufferSize, result);

    ImGui::Separator();

    const std::string searchNeedle = ToLowerAscii(TextView(model.searchText));
    const float bodyHeight = ImGui::GetContentRegionAvail().y;
    const ImVec2 bodyMin = ImGui::GetCursorScreenPos();
    Result<void> listResult = Result<void>::Ok();
    const float actionColumnWidth = responsiveLayout.detailWidth;
    const float listWidth = responsiveLayout.detailIsDrawer
                                ? contentWidth
                                : std::max(0.0F, contentWidth - actionColumnWidth - 8.0F);
    if (ImGui::BeginChild("manager_project_list", ImVec2{listWidth, bodyHeight},
                          ImGuiChildFlags_Borders)) {
        listResult = DrawProjectList(ui, model, searchNeedle, result);
    }
    ImGui::EndChild();
    if (listResult.IsErr()) {
        return Result<ProjectManagerSurfaceResult>::Err(listResult.GetError(),
                                                        std::string(listResult.GetMessage()));
    }

    if (responsiveLayout.detailIsDrawer && model.detailDrawerOpen != nullptr) {
        for (const auto& action : result.actions) {
            if (action.kind == ProjectManagerActionKind::SelectRecent) {
                *model.detailDrawerOpen = true;
                break;
            }
        }
    }

    Result<void> columnResult = Result<void>::Ok();
    if (!responsiveLayout.detailIsDrawer) {
        ImGui::SameLine();
        if (ImGui::BeginChild("manager_action_column", ImVec2{actionColumnWidth, bodyHeight})) {
            columnResult = DrawActionColumn(ui, model, result);
        }
        ImGui::EndChild();
    } else if (model.detailDrawerOpen != nullptr && *model.detailDrawerOpen) {
        ImDrawList* drawList = ImGui::GetWindowDrawList();
        const ImVec2 bodyMax{bodyMin.x + contentWidth, bodyMin.y + bodyHeight};
        const ImVec2 drawerMin{bodyMax.x - actionColumnWidth, bodyMin.y};
        drawList->AddRectFilled(bodyMin, drawerMin, IM_COL32(0, 0, 0, 150));
        ImGui::SetCursorScreenPos(bodyMin);
        if (ImGui::InvisibleButton("manager_detail_drawer_mask",
                                   ImVec2{drawerMin.x - bodyMin.x, bodyHeight})) {
            *model.detailDrawerOpen = false;
        }
        ImGui::SetCursorScreenPos(drawerMin);
        if (ImGui::BeginChild("manager_detail_drawer", ImVec2{actionColumnWidth, bodyHeight},
                              ImGuiChildFlags_Borders)) {
            if (ImGui::Button("Close##manager_detail_drawer")) {
                *model.detailDrawerOpen = false;
            }
            ImGui::Separator();
            columnResult = DrawActionColumn(ui, model, result);
        }
        ImGui::EndChild();
    }
    if (columnResult.IsErr()) {
        return Result<ProjectManagerSurfaceResult>::Err(columnResult.GetError(),
                                                        std::string(columnResult.GetMessage()));
    }

    auto modalResult = DrawModals(ui, model, result);
    if (modalResult.IsErr()) {
        return Result<ProjectManagerSurfaceResult>::Err(modalResult.GetError(),
                                                        std::string(modalResult.GetMessage()));
    }

    return Result<ProjectManagerSurfaceResult>::Ok(std::move(result));
}

} // namespace duct::editor::ui
