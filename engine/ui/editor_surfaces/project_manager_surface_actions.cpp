#include "engine/ui/editor_surfaces/project_manager_surface_actions.h"

#include <string>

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

[[nodiscard]] auto SelectedRow(const ProjectManagerSurfaceViewModel& model) noexcept
    -> const ProjectManagerRowView* {
    for (const auto& row : model.rows) {
        if (row.selected) {
            return &row;
        }
    }
    return nullptr;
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

void AppendProjectRowActions(const ProjectManagerRowView& row, const ProjectManagerRowInput& input,
                             ProjectManagerSurfaceResult& result) {
    const std::string_view stableId = row.stableId != nullptr ? row.stableId : "";

    if (input.favoriteClicked) {
        AppendProjectManagerAction(result, ProjectManagerActionKind::ToggleFavorite, stableId);
        return;
    }

    const bool canOpenRow = row.state == ProjectManagerRowState::Valid;
    if (input.rowDoubleClicked) {
        if (canOpenRow) {
            AppendProjectManagerAction(result, ProjectManagerActionKind::SelectRecent, stableId);
            AppendProjectManagerAction(result, ProjectManagerActionKind::OpenRecent, stableId);
        }
        return;
    }

    if (input.rowClicked) {
        AppendProjectManagerAction(result, ProjectManagerActionKind::SelectRecent, stableId);
    }
}

void AppendActionColumnActions(const ProjectManagerSurfaceViewModel& model,
                               const ProjectManagerActionColumnInput& input,
                               ProjectManagerSurfaceResult& result) {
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

    const ProjectManagerRowView* selectedRow = SelectedRow(model);
    if (selectedRow == nullptr) {
        if (input.resetIndexClicked && model.indexRepairAvailable) {
            AppendProjectManagerAction(result, ProjectManagerActionKind::ResetIndex);
        }
        return;
    }

    const std::string_view stableId = selectedRow->stableId != nullptr ? selectedRow->stableId : "";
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
