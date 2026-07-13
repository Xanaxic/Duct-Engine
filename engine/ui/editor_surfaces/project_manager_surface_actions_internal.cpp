#include "engine/ui/editor_surfaces/project_manager_surface_actions_internal.h"

#include <string>
#include <string_view>

namespace duct::editor::ui::detail {

namespace {

[[nodiscard]] auto BufferText(const char* buffer, std::size_t bufferSize) -> std::string {
    std::string text;
    if (buffer == nullptr || bufferSize == 0) {
        return text;
    }

    std::size_t len = 0;
    while (len < bufferSize && buffer[len] != '\0') {
        ++len;
    }
    text.assign(buffer, len);
    return text;
}

[[nodiscard]] auto HasStableId(const ProjectManagerRowView& row) noexcept -> bool {
    return row.stableId != nullptr && row.stableId[0] != '\0';
}

[[nodiscard]] auto HasRowInput(const ProjectManagerRowInput& input) noexcept -> bool {
    return input.rowClicked || input.favoriteClicked || input.rowDoubleClicked;
}

[[nodiscard]] auto SelectedRow(const ProjectManagerSurfaceViewModel& model) noexcept
    -> const ProjectManagerRowView* {
    for (const auto& row : model.rows) {
        if (row.selected) {
            return &row;
        }
    }
    return nullptr;
}

[[nodiscard]] auto IsWritableBuffer(char* buffer, std::size_t bufferSize) noexcept -> bool {
    return buffer != nullptr && bufferSize > 0;
}

[[nodiscard]] auto RequireWritableBuffer(const char* kindName, const char* fieldName, char* buffer,
                                         std::size_t bufferSize) -> Result<void> {
    if (IsWritableBuffer(buffer, bufferSize)) {
        return Result<void>::Ok();
    }

    return Result<void>::Err(ErrorCode::InvalidData,
                             "ProjectManagerSurface " + std::string(kindName) +
                                 " dialog requires writable " + fieldName,
                             duct::ErrorSubsystem::Editor);
}

[[nodiscard]] auto ValidateDialogBuffers(const ProjectManagerDialogView& dialog) -> Result<void> {
    switch (dialog.kind) {
    case ProjectManagerDialogKind::None:
        return Result<void>::Ok();
    case ProjectManagerDialogKind::NewProject:
        if (auto r = RequireWritableBuffer("NewProject", "projectNameBuffer",
                                           dialog.projectNameBuffer, dialog.projectNameBufferSize);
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
                                     dialog.scanFolderPathBuffer, dialog.scanFolderPathBufferSize);
    case ProjectManagerDialogKind::OpenProjectPath:
        return RequireWritableBuffer("OpenProjectPath", "openProjectPathBuffer",
                                     dialog.openProjectPathBuffer,
                                     dialog.openProjectPathBufferSize);
    }

    return Result<void>::Err(ErrorCode::InvalidData, "ProjectManagerSurface dialog kind is invalid",
                             duct::ErrorSubsystem::Editor);
}

[[nodiscard]] auto ConfirmActionFor(ProjectManagerDialogKind kind) noexcept
    -> ProjectManagerActionKind {
    switch (kind) {
    case ProjectManagerDialogKind::NewProject:
        return ProjectManagerActionKind::CreateProjectConfirmed;
    case ProjectManagerDialogKind::ImportProject:
        return ProjectManagerActionKind::ImportProjectConfirmed;
    case ProjectManagerDialogKind::ScanFolder:
        return ProjectManagerActionKind::ScanFolderConfirmed;
    case ProjectManagerDialogKind::OpenProjectPath:
        return ProjectManagerActionKind::OpenPathConfirmed;
    case ProjectManagerDialogKind::None:
        break;
    }
    return ProjectManagerActionKind::None;
}

[[nodiscard]] auto BrowseActionFor(ProjectManagerDialogKind kind) noexcept
    -> ProjectManagerActionKind {
    switch (kind) {
    case ProjectManagerDialogKind::NewProject:
        return ProjectManagerActionKind::BrowseCreateParent;
    case ProjectManagerDialogKind::ImportProject:
        return ProjectManagerActionKind::BrowseImportProject;
    case ProjectManagerDialogKind::ScanFolder:
        return ProjectManagerActionKind::BrowseScanFolder;
    case ProjectManagerDialogKind::OpenProjectPath:
        return ProjectManagerActionKind::BrowseOpenProject;
    case ProjectManagerDialogKind::None:
        break;
    }
    return ProjectManagerActionKind::None;
}

} // namespace

void AppendProjectManagerAction(ProjectManagerSurfaceResult& result, ProjectManagerActionKind kind,
                                std::string_view stableId, std::string_view text) {
    if (kind == ProjectManagerActionKind::None) {
        return;
    }
    result.actions.push_back(ProjectManagerAction{
        .kind = kind,
        .stableId = std::string{stableId},
        .text = std::string{text},
    });
}

void AppendSearchChangedAction(bool edited, const char* buffer, std::size_t bufferSize,
                               ProjectManagerSurfaceResult& result) {
    if (!edited || buffer == nullptr || bufferSize == 0) {
        return;
    }
    AppendProjectManagerAction(result, ProjectManagerActionKind::SearchChanged, {},
                               BufferText(buffer, bufferSize));
}

auto ValidateProjectRowIdentity(const ProjectManagerRowView& row) -> Result<void> {
    if (!HasStableId(row)) {
        return Result<void>::Err(
            ErrorCode::InvalidData,
            "ProjectManagerSurface recent project row requires a non-empty stableId",
            duct::ErrorSubsystem::Editor);
    }
    return Result<void>::Ok();
}

auto ValidateProjectManagerSurfaceModel(const ProjectManagerSurfaceViewModel& model)
    -> Result<void> {
    std::size_t selectedCount = 0;
    for (std::size_t rowIndex = 0; rowIndex < model.rows.size(); ++rowIndex) {
        const ProjectManagerRowView& row = model.rows[rowIndex];
        if (auto identity = ValidateProjectRowIdentity(row); identity.IsErr()) {
            return identity;
        }
        if (row.selected) {
            ++selectedCount;
            if (selectedCount > 1) {
                return Result<void>::Err(
                    ErrorCode::InvalidData,
                    "ProjectManagerSurface model must not contain multiple selected rows",
                    duct::ErrorSubsystem::Editor);
            }
        }

        const std::string_view stableId = row.stableId;
        for (std::size_t previousIndex = 0; previousIndex < rowIndex; ++previousIndex) {
            const ProjectManagerRowView& previousRow = model.rows[previousIndex];
            if (stableId == std::string_view{previousRow.stableId}) {
                return Result<void>::Err(
                    ErrorCode::InvalidData,
                    "ProjectManagerSurface model must not contain duplicate row stableId values",
                    duct::ErrorSubsystem::Editor);
            }
        }
    }

    for (std::size_t filteredIndex = 0; filteredIndex < model.filteredRowIndices.size();
         ++filteredIndex) {
        const std::size_t rowIndex = model.filteredRowIndices[filteredIndex];
        if (rowIndex >= model.rows.size()) {
            return Result<void>::Err(
                ErrorCode::InvalidData,
                "ProjectManagerSurface filtered row index is outside the rows collection",
                duct::ErrorSubsystem::Editor);
        }
        for (std::size_t previousIndex = 0; previousIndex < filteredIndex; ++previousIndex) {
            if (model.filteredRowIndices[previousIndex] == rowIndex) {
                return Result<void>::Err(
                    ErrorCode::InvalidData,
                    "ProjectManagerSurface filtered row indices must not contain duplicates",
                    duct::ErrorSubsystem::Editor);
            }
        }
    }

    return ValidateDialogBuffers(model.dialog);
}

auto AppendProjectRowActions(const ProjectManagerRowView& row, const ProjectManagerRowInput& input,
                             ProjectManagerSurfaceResult& result) -> Result<void> {
    if (!HasRowInput(input)) {
        return Result<void>::Ok();
    }
    if (auto identity = ValidateProjectRowIdentity(row); identity.IsErr()) {
        return identity;
    }

    const std::string_view stableId = row.stableId;

    if (input.favoriteClicked) {
        AppendProjectManagerAction(result, ProjectManagerActionKind::ToggleFavorite, stableId);
        return Result<void>::Ok();
    }

    const bool canOpenRow = row.state == ProjectManagerRowState::Valid;
    if (input.rowDoubleClicked) {
        if (canOpenRow) {
            AppendProjectManagerAction(result, ProjectManagerActionKind::SelectRecent, stableId);
            AppendProjectManagerAction(result, ProjectManagerActionKind::OpenRecent, stableId);
        }
        return Result<void>::Ok();
    }

    if (input.rowClicked) {
        AppendProjectManagerAction(result, ProjectManagerActionKind::SelectRecent, stableId);
    }
    return Result<void>::Ok();
}

auto AppendActionColumnActions(const ProjectManagerSurfaceViewModel& model,
                               const ProjectManagerActionColumnInput& input,
                               ProjectManagerSurfaceResult& result) -> Result<void> {
    if (auto validation = ValidateProjectManagerSurfaceModel(model); validation.IsErr()) {
        return validation;
    }
    const ProjectManagerRowView* selectedRow = SelectedRow(model);

    if (input.newProjectClicked) {
        AppendProjectManagerAction(result, ProjectManagerActionKind::NewProjectRequested);
    }
    if (input.importProjectClicked) {
        AppendProjectManagerAction(result, ProjectManagerActionKind::ImportProjectRequested);
    }
    if (input.scanFolderClicked) {
        AppendProjectManagerAction(result, ProjectManagerActionKind::ScanFolderRequested);
    }
    if (input.openPathClicked) {
        AppendProjectManagerAction(result, ProjectManagerActionKind::OpenPathRequested);
    }

    if (selectedRow == nullptr) {
        if (input.resetIndexClicked && model.indexRepairAvailable) {
            AppendProjectManagerAction(result, ProjectManagerActionKind::ResetIndex);
        }
        return Result<void>::Ok();
    }

    const std::string_view stableId = selectedRow->stableId;
    const bool canOpenSelection = selectedRow->state == ProjectManagerRowState::Valid;
    if (input.editSelectedClicked && canOpenSelection) {
        AppendProjectManagerAction(result, ProjectManagerActionKind::EditSelected, stableId);
    }
    if (input.revealSelectedClicked) {
        AppendProjectManagerAction(result, ProjectManagerActionKind::RevealSelected, stableId);
    }
    if (input.refreshSelectedClicked) {
        AppendProjectManagerAction(result, ProjectManagerActionKind::RefreshSelected, stableId);
    }
    if (input.toggleFavoriteClicked) {
        AppendProjectManagerAction(result, ProjectManagerActionKind::ToggleFavorite, stableId);
    }
    if (input.removeSelectedClicked) {
        AppendProjectManagerAction(result, ProjectManagerActionKind::RemoveSelected, stableId);
    }
    if (input.resetIndexClicked && model.indexRepairAvailable) {
        AppendProjectManagerAction(result, ProjectManagerActionKind::ResetIndex);
    }
    return Result<void>::Ok();
}

void AppendModalActions(ProjectManagerDialogKind kind, const ProjectManagerModalInput& input,
                        ProjectManagerSurfaceResult& result) {
    if (input.browseClicked) {
        AppendProjectManagerAction(result, BrowseActionFor(kind));
    }
    if (input.confirmClicked) {
        AppendProjectManagerAction(result, ConfirmActionFor(kind));
    }
    if (input.cancelClicked && kind != ProjectManagerDialogKind::None) {
        AppendProjectManagerAction(result, ProjectManagerActionKind::CloseDialog);
    }
}

} // namespace duct::editor::ui::detail
