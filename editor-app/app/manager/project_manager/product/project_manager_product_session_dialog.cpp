#include "project_manager_product_session.h"

#include "editor-app/app/manager/project_manager_dialogs.h"

#include "engine/core/io/path_codec.h"

#include <utility>

namespace duct::editor::project_manager {

auto ProductSession::HandleIntent(RequestImportProject, const ActionContext& context)
    -> Result<ProductEffect> {
    if (controller_.IndexState() == IndexState::IndexError) {
        RecordIndexRecoveryRequired();
        return Result<ProductEffect>::Ok(std::monostate{});
    }
    return BeginNativeDialog(PendingDialogKind::ImportProject, context);
}

auto ProductSession::HandleIntent(RequestScanFolder, const ActionContext& context)
    -> Result<ProductEffect> {
    if (controller_.IndexState() == IndexState::IndexError) {
        RecordIndexRecoveryRequired();
        return Result<ProductEffect>::Ok(std::monostate{});
    }
    return BeginNativeDialog(PendingDialogKind::ScanFolder, context);
}

auto ProductSession::HandleIntent(BrowseProjectLocation action, const ActionContext& context)
    -> Result<ProductEffect> {
    const auto kind = action.target == BrowseTarget::DefaultLocation
                          ? PendingDialogKind::BrowseDefaultLocation
                          : PendingDialogKind::BrowseNewProjectLocation;
    return BeginNativeDialog(kind, context);
}

auto ProductSession::BeginNativeDialog(PendingDialogKind kind, const ActionContext& context)
    -> Result<ProductEffect> {
    if (DecideDialogBegin(pendingDialog_.has_value()) == DialogBeginDecision::Busy) {
        RecordFeedback("Dialog Already Open", "Finish or cancel the current dialog first.", {});
        return Result<ProductEffect>::Ok(std::monostate{});
    }
    if (context.ownerWindow == nullptr) {
        return Result<ProductEffect>::Err(ErrorCode::InvalidData,
                                          "ProjectManager native dialog requires an owner window",
                                          ErrorSubsystem::Editor);
    }

    const std::string_view initialLocationText = kind == PendingDialogKind::BrowseNewProjectLocation
                                                     ? context.newProjectLocation
                                                     : context.defaultLocation;
    auto initialLocation = io::PathFromUtf8(initialLocationText);
    if (initialLocation.IsErr()) {
        RecordFailure("Project Dialog Failed", initialLocation.GetError());
        return Result<ProductEffect>::Ok(std::monostate{});
    }
    const std::filesystem::path initialDirectory = std::move(initialLocation).Unwrap();
    Result<platform::NativeDialogOperation> operation = [&]() {
        switch (kind) {
        case PendingDialogKind::ImportProject:
            return platform::BeginOpenFileDialog(
                BuildImportProjectDialogDesc(context.ownerWindow, initialDirectory));
        case PendingDialogKind::ScanFolder:
            return platform::BeginSelectFolderDialog(
                BuildScanProjectFolderDialogDesc(context.ownerWindow, initialDirectory));
        case PendingDialogKind::BrowseDefaultLocation:
            return platform::BeginSelectFolderDialog(
                BuildBrowseProjectLocationDialogDesc(context.ownerWindow, initialDirectory));
        case PendingDialogKind::BrowseNewProjectLocation:
            return platform::BeginSelectFolderDialog(
                BuildBrowseProjectLocationDialogDesc(context.ownerWindow, initialDirectory));
        }
        return Result<platform::NativeDialogOperation>::Err(
            ErrorCode::InvalidData, "ProjectManager native dialog kind is invalid",
            ErrorSubsystem::Editor);
    }();
    if (operation.IsErr()) {
        RecordFailure("Project Dialog Failed", operation.GetError());
        return Result<ProductEffect>::Ok(std::monostate{});
    }
    ClearFeedback();
    pendingDialog_ = PendingDialog{.kind = kind, .operation = std::move(operation).Unwrap()};
    return Result<ProductEffect>::Ok(std::monostate{});
}

auto ProductSession::HandleDialogResult(PendingDialogKind kind,
                                        platform::NativeDialogOperationResult result)
    -> Result<ProductEffect> {
    if (result.status == platform::NativeDialogOperationStatus::Pending) {
        if (result.path.has_value()) {
            return Result<ProductEffect>::Err(ErrorCode::InvalidData,
                                              "Pending ProjectManager dialog cannot contain a path",
                                              ErrorSubsystem::Editor);
        }
        return Result<ProductEffect>::Ok(std::monostate{});
    }
    if (!result.path.has_value()) {
        return Result<ProductEffect>::Ok(std::monostate{});
    }
    if (result.path->empty()) {
        return Result<ProductEffect>::Err(ErrorCode::InvalidPath,
                                          "Completed ProjectManager dialog selected an empty path",
                                          ErrorSubsystem::Editor);
    }
    return CompleteSelectedDialog(kind, std::move(*result.path));
}

auto ProductSession::AdvancePendingNativeDialog() -> Result<ProductEffect> {
    if (!pendingDialog_.has_value()) {
        return Result<ProductEffect>::Ok(std::monostate{});
    }
    auto polled = pendingDialog_->operation.Poll();
    if (polled.IsErr()) {
        const auto error = polled.GetError();
        pendingDialog_.reset();
        RecordFailure("Project Dialog Failed", error);
        return Result<ProductEffect>::Ok(std::monostate{});
    }
    if (polled.Unwrap().status == platform::NativeDialogOperationStatus::Pending) {
        return Result<ProductEffect>::Ok(std::monostate{});
    }
    const auto kind = pendingDialog_->kind;
    pendingDialog_.reset();
    return HandleDialogResult(kind, std::move(polled).Unwrap());
}

auto ProductSession::HasPendingNativeDialog() const noexcept -> bool {
    return pendingDialog_.has_value();
}

auto ProductSession::CompleteSelectedDialog(PendingDialogKind kind, std::filesystem::path path)
    -> Result<ProductEffect> {
    switch (kind) {
    case PendingDialogKind::ImportProject: {
        InvalidateProjectScan();
        auto imported = controller_.ImportProjectPath(path);
        if (imported.IsErr()) {
            RecordFailure("Import Project Failed", imported.GetError());
            return Result<ProductEffect>::Ok(std::monostate{});
        }
        const auto result = std::move(imported).Unwrap();
        LogIndexWarning("Import project", result.indexWarning);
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
    case PendingDialogKind::ScanFolder:
        return QueueProjectScan(std::move(path));
    case PendingDialogKind::BrowseDefaultLocation:
        return Result<ProductEffect>::Ok(LocationSelected{
            .target = BrowseTarget::DefaultLocation,
            .path = std::move(path),
        });
    case PendingDialogKind::BrowseNewProjectLocation:
        return Result<ProductEffect>::Ok(LocationSelected{
            .target = BrowseTarget::NewProjectLocation,
            .path = std::move(path),
        });
    }
    return Result<ProductEffect>::Err(ErrorCode::InvalidData,
                                      "ProjectManager native dialog kind is invalid",
                                      ErrorSubsystem::Editor);
}

} // namespace duct::editor::project_manager
