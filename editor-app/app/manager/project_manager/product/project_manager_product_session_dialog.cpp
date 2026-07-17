#include "project_manager_product_session.h"

#include "editor-app/app/manager/project_manager_dialogs.h"

#include "engine/core/io/path_codec.h"

#include <utility>

namespace duct::editor {

auto ProjectManagerProductSession::HandleIntent(ProjectManagerRequestImportProject,
                                                const ProjectManagerActionContext& context)
    -> Result<ProjectManagerProductEffect> {
    if (controller_.IndexState() == ProjectManagerIndexState::IndexError) {
        RecordIndexRecoveryRequired();
        return Result<ProjectManagerProductEffect>::Ok(std::monostate{});
    }
    return BeginNativeDialog(ProjectManagerPendingDialogKind::ImportProject, context);
}

auto ProjectManagerProductSession::HandleIntent(ProjectManagerRequestScanFolder,
                                                const ProjectManagerActionContext& context)
    -> Result<ProjectManagerProductEffect> {
    if (controller_.IndexState() == ProjectManagerIndexState::IndexError) {
        RecordIndexRecoveryRequired();
        return Result<ProjectManagerProductEffect>::Ok(std::monostate{});
    }
    return BeginNativeDialog(ProjectManagerPendingDialogKind::ScanFolder, context);
}

auto ProjectManagerProductSession::HandleIntent(ProjectManagerBrowseProjectLocation action,
                                                const ProjectManagerActionContext& context)
    -> Result<ProjectManagerProductEffect> {
    const auto kind = action.target == ProjectManagerBrowseTarget::DefaultLocation
                          ? ProjectManagerPendingDialogKind::BrowseDefaultLocation
                          : ProjectManagerPendingDialogKind::BrowseNewProjectLocation;
    return BeginNativeDialog(kind, context);
}

auto ProjectManagerProductSession::BeginNativeDialog(ProjectManagerPendingDialogKind kind,
                                                     const ProjectManagerActionContext& context)
    -> Result<ProjectManagerProductEffect> {
    if (DecideProjectManagerDialogBegin(pendingDialog_.has_value()) ==
        ProjectManagerDialogBeginDecision::Busy) {
        RecordFeedback("Dialog Already Open", "Finish or cancel the current dialog first.", {});
        return Result<ProjectManagerProductEffect>::Ok(std::monostate{});
    }
    if (context.ownerWindow == nullptr) {
        return Result<ProjectManagerProductEffect>::Err(
            ErrorCode::InvalidData, "ProjectManager native dialog requires an owner window",
            ErrorSubsystem::Editor);
    }

    const std::string_view initialLocationText =
        kind == ProjectManagerPendingDialogKind::BrowseNewProjectLocation
            ? context.newProjectLocation
            : context.defaultLocation;
    auto initialLocation = io::PathFromUtf8(initialLocationText);
    if (initialLocation.IsErr()) {
        RecordFailure("Project Dialog Failed", initialLocation.GetError());
        return Result<ProjectManagerProductEffect>::Ok(std::monostate{});
    }
    const std::filesystem::path initialDirectory = std::move(initialLocation).Unwrap();
    Result<platform::NativeDialogOperation> operation = [&]() {
        switch (kind) {
        case ProjectManagerPendingDialogKind::ImportProject:
            return platform::BeginOpenFileDialog(
                BuildImportProjectDialogDesc(context.ownerWindow, initialDirectory));
        case ProjectManagerPendingDialogKind::ScanFolder:
            return platform::BeginSelectFolderDialog(
                BuildScanProjectFolderDialogDesc(context.ownerWindow, initialDirectory));
        case ProjectManagerPendingDialogKind::BrowseDefaultLocation:
            return platform::BeginSelectFolderDialog(
                BuildBrowseProjectLocationDialogDesc(context.ownerWindow, initialDirectory));
        case ProjectManagerPendingDialogKind::BrowseNewProjectLocation:
            return platform::BeginSelectFolderDialog(
                BuildBrowseProjectLocationDialogDesc(context.ownerWindow, initialDirectory));
        }
        return Result<platform::NativeDialogOperation>::Err(
            ErrorCode::InvalidData, "ProjectManager native dialog kind is invalid",
            ErrorSubsystem::Editor);
    }();
    if (operation.IsErr()) {
        RecordFailure("Project Dialog Failed", operation.GetError());
        return Result<ProjectManagerProductEffect>::Ok(std::monostate{});
    }
    ClearFeedback();
    pendingDialog_ = PendingDialog{.kind = kind, .operation = std::move(operation).Unwrap()};
    return Result<ProjectManagerProductEffect>::Ok(std::monostate{});
}

auto ProjectManagerProductSession::HandleDialogResult(ProjectManagerPendingDialogKind kind,
                                                      platform::NativeDialogOperationResult result)
    -> Result<ProjectManagerProductEffect> {
    if (result.status == platform::NativeDialogOperationStatus::Pending) {
        if (result.path.has_value()) {
            return Result<ProjectManagerProductEffect>::Err(
                ErrorCode::InvalidData, "Pending ProjectManager dialog cannot contain a path",
                ErrorSubsystem::Editor);
        }
        return Result<ProjectManagerProductEffect>::Ok(std::monostate{});
    }
    if (!result.path.has_value()) {
        return Result<ProjectManagerProductEffect>::Ok(std::monostate{});
    }
    if (result.path->empty()) {
        return Result<ProjectManagerProductEffect>::Err(
            ErrorCode::InvalidPath, "Completed ProjectManager dialog selected an empty path",
            ErrorSubsystem::Editor);
    }
    return CompleteSelectedDialog(kind, std::move(*result.path));
}

auto ProjectManagerProductSession::AdvancePendingNativeDialog()
    -> Result<ProjectManagerProductEffect> {
    if (!pendingDialog_.has_value()) {
        return Result<ProjectManagerProductEffect>::Ok(std::monostate{});
    }
    auto polled = pendingDialog_->operation.Poll();
    if (polled.IsErr()) {
        const auto error = polled.GetError();
        pendingDialog_.reset();
        RecordFailure("Project Dialog Failed", error);
        return Result<ProjectManagerProductEffect>::Ok(std::monostate{});
    }
    if (polled.Unwrap().status == platform::NativeDialogOperationStatus::Pending) {
        return Result<ProjectManagerProductEffect>::Ok(std::monostate{});
    }
    const auto kind = pendingDialog_->kind;
    pendingDialog_.reset();
    return HandleDialogResult(kind, std::move(polled).Unwrap());
}

auto ProjectManagerProductSession::HasPendingNativeDialog() const noexcept -> bool {
    return pendingDialog_.has_value();
}

auto ProjectManagerProductSession::CompleteSelectedDialog(ProjectManagerPendingDialogKind kind,
                                                          std::filesystem::path path)
    -> Result<ProjectManagerProductEffect> {
    switch (kind) {
    case ProjectManagerPendingDialogKind::ImportProject: {
        InvalidateProjectScan();
        auto imported = controller_.ImportProjectPath(path);
        if (imported.IsErr()) {
            RecordFailure("Import Project Failed", imported.GetError());
            return Result<ProjectManagerProductEffect>::Ok(std::monostate{});
        }
        const auto result = std::move(imported).Unwrap();
        LogProjectManagerIndexWarning("Import project", result.indexWarning);
        if (result.indexWarning.empty()) {
            ClearFeedback();
        } else {
            RecordFeedback("Project Was Not Added to Recent Projects",
                           "The selected project is valid, but Duct could not add it to Recent "
                           "Projects.",
                           result.indexWarning);
        }
        return RebuildContent();
    }
    case ProjectManagerPendingDialogKind::ScanFolder:
        return QueueProjectScan(std::move(path));
    case ProjectManagerPendingDialogKind::BrowseDefaultLocation:
        return Result<ProjectManagerProductEffect>::Ok(ProjectManagerLocationSelected{
            .target = ProjectManagerBrowseTarget::DefaultLocation,
            .path = std::move(path),
        });
    case ProjectManagerPendingDialogKind::BrowseNewProjectLocation:
        return Result<ProjectManagerProductEffect>::Ok(ProjectManagerLocationSelected{
            .target = ProjectManagerBrowseTarget::NewProjectLocation,
            .path = std::move(path),
        });
    }
    return Result<ProjectManagerProductEffect>::Err(ErrorCode::InvalidData,
                                                    "ProjectManager native dialog kind is invalid",
                                                    ErrorSubsystem::Editor);
}

} // namespace duct::editor
