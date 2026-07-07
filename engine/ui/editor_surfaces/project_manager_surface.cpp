#include "engine/ui/editor_surfaces/project_manager_surface.h"

#include "engine/ui/dgui/dgui_context.h"
#include "engine/ui/dgui/dgui_widgets.h"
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

constexpr float kActionColumnWidth = 168.0F;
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

void RecordAction(ProjectManagerSurfaceResult& result, ProjectManagerActionKind kind,
                  std::string_view stableId = {}, std::string_view text = {}) {
    result.actions.push_back(ProjectManagerAction{
        .kind = kind,
        .stableId = std::string{stableId},
        .text = std::string{text},
    });
}

void CopyBufferToText(const char* buffer, std::size_t bufferSize, std::string& text) {
    text.clear();
    if (buffer == nullptr || bufferSize == 0) {
        return;
    }
    std::size_t len = 0;
    while (len < bufferSize && buffer[len] != '\0') {
        ++len;
    }
    text.assign(buffer, len);
}

[[nodiscard]] auto DrawProjectList(const ui_runtime::UiDrawContext& ui,
                                   const ProjectManagerSurfaceViewModel& model,
                                   const std::string& searchNeedle,
                                   ProjectManagerSurfaceResult& result) -> Result<void> {
    if (model.rows.empty()) {
        const float rowWidth = ImGui::GetContentRegionAvail().x;
        auto empty = editor_widgets::DuctEmptyState(
            ui, editor_widgets::DuctEmptyStateDesc{
                    .iconRole = imgui_theme::EditorIconRole::DuctLogo,
                    .hasIcon = true,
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
        const std::string rowId{SafeText(row.stableId)};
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
        if (editor_widgets::IsValid(unwrapped.clickedActionId)) {
            RecordAction(result, ProjectManagerActionKind::ToggleFavorite, TextView(row.stableId));
            ImGui::PopID();
            break;
        }
        if (unwrapped.clicked) {
            RecordAction(result, ProjectManagerActionKind::SelectRecent, TextView(row.stableId));
        }
        if (unwrapped.hovered && isValid && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) {
            RecordAction(result, ProjectManagerActionKind::SelectRecent, TextView(row.stableId));
            RecordAction(result, ProjectManagerActionKind::OpenRecent, TextView(row.stableId));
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
        RecordAction(result, ProjectManagerActionKind::NewProjectRequested);
        ImGui::OpenPopup(kNewProjectModalId);
    }
    if (importClicked) {
        RecordAction(result, ProjectManagerActionKind::ImportProjectRequested);
        ImGui::OpenPopup(kImportModalId);
    }
    if (scanClicked) {
        RecordAction(result, ProjectManagerActionKind::ScanFolderRequested);
        ImGui::OpenPopup(kScanModalId);
    }
    if (openPathClicked) {
        RecordAction(result, ProjectManagerActionKind::OpenPathRequested);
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

    if (editClicked && selectedRow != nullptr) {
        RecordAction(result, ProjectManagerActionKind::EditSelected,
                     TextView(selectedRow->stableId));
    }
    if (revealClicked && selectedRow != nullptr) {
        RecordAction(result, ProjectManagerActionKind::RevealSelected,
                     TextView(selectedRow->stableId));
    }
    if (refreshClicked && selectedRow != nullptr) {
        RecordAction(result, ProjectManagerActionKind::RefreshSelected,
                     TextView(selectedRow->stableId));
    }
    if (favoriteClicked && selectedRow != nullptr) {
        RecordAction(result, ProjectManagerActionKind::ToggleFavorite,
                     TextView(selectedRow->stableId));
    }
    if (removeClicked && selectedRow != nullptr) {
        RecordAction(result, ProjectManagerActionKind::RemoveSelected,
                     TextView(selectedRow->stableId));
    }

    if (model.indexRepairAvailable) {
        ImGui::Separator();
        bool resetClicked = false;
        if (auto r =
                emit("Reset Index", editor_widgets::DuctButtonVariant::Danger, false, resetClicked);
            r.IsErr()) {
            return r;
        }
        if (resetClicked) {
            RecordAction(result, ProjectManagerActionKind::ResetIndex);
        }
    }
    return Result<void>::Ok();
}

struct ModalPathFieldDesc {
    const char* label = nullptr;
    const char* inputId = nullptr;
    const char* browseId = nullptr;
};

[[nodiscard]] auto IsWritableBuffer(char* buffer, std::size_t bufferSize) noexcept -> bool {
    return buffer != nullptr && bufferSize > 0;
}

[[nodiscard]] auto RequireWritableBuffer(const char* kindName, const char* fieldName, char* buffer,
                                         std::size_t bufferSize) -> Result<void> {
    if (IsWritableBuffer(buffer, bufferSize)) {
        return Result<void>::Ok();
    }

    return Result<void>::Err(
        ErrorCode::InvalidData,
        "ProjectManagerSurface " + std::string(kindName) + " dialog requires writable " +
            fieldName);
}

[[nodiscard]] auto ValidateDialogBuffers(const ProjectManagerDialogView& dialog) -> Result<void> {
    switch (dialog.kind) {
    case ProjectManagerDialogKind::None:
        return Result<void>::Ok();
    case ProjectManagerDialogKind::NewProject:
        if (auto r = RequireWritableBuffer("NewProject", "projectNameBuffer",
                                           dialog.projectNameBuffer,
                                           dialog.projectNameBufferSize);
            r.IsErr()) {
            return r;
        }
        return RequireWritableBuffer("NewProject", "parentFolderBuffer", dialog.parentFolderBuffer,
                                     dialog.parentFolderBufferSize);
    case ProjectManagerDialogKind::ImportProject:
        return RequireWritableBuffer("ImportProject", "importProjectPathBuffer",
                                     dialog.importProjectPathBuffer,
                                     dialog.importProjectPathBufferSize);
    case ProjectManagerDialogKind::ScanFolder:
        return RequireWritableBuffer("ScanFolder", "scanFolderPathBuffer",
                                     dialog.scanFolderPathBuffer,
                                     dialog.scanFolderPathBufferSize);
    case ProjectManagerDialogKind::OpenProjectPath:
        return RequireWritableBuffer("OpenProjectPath", "openProjectPathBuffer",
                                     dialog.openProjectPathBuffer,
                                     dialog.openProjectPathBufferSize);
    }

    return Result<void>::Err(ErrorCode::InvalidData,
                             "ProjectManagerSurface dialog kind is invalid");
}

[[nodiscard]] auto DrawModalPathField(const ModalPathFieldDesc& field, char* buffer,
                                      std::size_t bufferSize, ProjectManagerSurfaceResult& result,
                                      ProjectManagerActionKind browseAction) -> Result<void> {
    ImGui::TextUnformatted(field.label);
    ImGui::SetNextItemWidth(std::max(0.0F, kModalContentWidth - 96.0F));
    ImGui::InputText(field.inputId, buffer, bufferSize);
    ImGui::SameLine();
    ImGui::PushID(field.browseId);
    const bool browseClicked = ImGui::Button("Browse");
    ImGui::PopID();
    if (browseClicked) {
        RecordAction(result, browseAction);
    }
    return Result<void>::Ok();
}

[[nodiscard]] auto DrawModals(const ui_runtime::UiDrawContext& ui,
                              ProjectManagerSurfaceViewModel& model,
                              ProjectManagerSurfaceResult& result) -> Result<void> {
    if (auto buffers = ValidateDialogBuffers(model.dialog); buffers.IsErr()) {
        return buffers;
    }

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
                                            ProjectManagerActionKind::BrowseCreateParent);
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
            RecordAction(result, ProjectManagerActionKind::CreateProjectConfirmed);
            ImGui::CloseCurrentPopup();
        }
        ImGui::SameLine();
        if (ImGui::Button("Cancel")) {
            RecordAction(result, ProjectManagerActionKind::CloseDialog);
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
                                            ProjectManagerActionKind::BrowseImportProject);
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
            RecordAction(result, ProjectManagerActionKind::ImportProjectConfirmed);
            ImGui::CloseCurrentPopup();
        }
        ImGui::SameLine();
        if (ImGui::Button("Cancel")) {
            RecordAction(result, ProjectManagerActionKind::CloseDialog);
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
                                            ProjectManagerActionKind::BrowseScanFolder);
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
            RecordAction(result, ProjectManagerActionKind::ScanFolderConfirmed);
            ImGui::CloseCurrentPopup();
        }
        ImGui::SameLine();
        if (ImGui::Button("Cancel")) {
            RecordAction(result, ProjectManagerActionKind::CloseDialog);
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
                                            ProjectManagerActionKind::BrowseOpenProject);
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
            RecordAction(result, ProjectManagerActionKind::OpenPathConfirmed);
            ImGui::CloseCurrentPopup();
        }
        ImGui::SameLine();
        if (ImGui::Button("Cancel")) {
            RecordAction(result, ProjectManagerActionKind::CloseDialog);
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
    ProjectManagerSurfaceResult result;

    const float contentWidth = ImGui::GetContentRegionAvail().x;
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
    if (ImGui::IsItemEdited() && model.searchBuffer != nullptr && model.searchBufferSize > 0) {
        std::string newText;
        CopyBufferToText(model.searchBuffer, model.searchBufferSize, newText);
        RecordAction(result, ProjectManagerActionKind::SearchChanged, {}, newText);
    }

    ImGui::Separator();

    const std::string searchNeedle = ToLowerAscii(TextView(model.searchText));
    const float bodyHeight = ImGui::GetContentRegionAvail().y;
    Result<void> listResult = Result<void>::Ok();
    if (ImGui::BeginChild(
            "manager_project_list",
            ImVec2{std::max(0.0F, contentWidth - kActionColumnWidth - 8.0F), bodyHeight},
            ImGuiChildFlags_Borders)) {
        listResult = DrawProjectList(ui, model, searchNeedle, result);
    }
    ImGui::EndChild();
    if (listResult.IsErr()) {
        return Result<ProjectManagerSurfaceResult>::Err(listResult.GetError(),
                                                        std::string(listResult.GetMessage()));
    }

    ImGui::SameLine();

    Result<void> columnResult = Result<void>::Ok();
    if (ImGui::BeginChild("manager_action_column", ImVec2{kActionColumnWidth, bodyHeight})) {
        columnResult = DrawActionColumn(ui, model, result);
    }
    ImGui::EndChild();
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
