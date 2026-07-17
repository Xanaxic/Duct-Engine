#include "project_manager_product_session.h"

#include "engine/core/log/log.h"
#include "engine/jobs/job_system.h"

#include <sstream>
#include <utility>

namespace duct::editor {

namespace {

constexpr log::Category kLogCategory{"ProjectManager"};

} // namespace

auto ProjectManagerProductSession::HandleIntent(ProjectManagerRequestCancelScan,
                                                const ProjectManagerActionContext&)
    -> Result<ProjectManagerProductEffect> {
    return CancelProjectScan();
}

bool ProjectManagerProductSession::HasActiveProjectScan() const noexcept {
    return scanPhase_ == ProjectManagerScanPhase::Scanning;
}

auto ProjectManagerProductSession::CancelProjectScan() -> Result<ProjectManagerProductEffect> {
    if (!HasActiveProjectScan()) {
        return Result<ProjectManagerProductEffect>::Ok(std::monostate{});
    }
    InvalidateProjectScan();
    content_.SetLastScanSummary("Folder scan cancelled.");
    ClearFeedback();
    return Result<ProjectManagerProductEffect>::Ok(ProjectManagerContentChanged{});
}

void ProjectManagerProductSession::RequestProjectScanCancellation() noexcept {
    if (HasActiveProjectScan()) {
        InvalidateProjectScan();
    }
}

auto ProjectManagerProductSession::AdvanceProjectScan(jobs::JobSystem& jobs)
    -> Result<ProjectManagerProductEffect> {
    ProjectManagerProductEffect effect = std::monostate{};
    if (scanOperation_.IsRunning()) {
        const auto completedGeneration = runningScanGeneration_;
        auto completed = scanOperation_.Poll(jobs);
        if (completed.IsErr()) {
            runningScanGeneration_ = 0;
            if (completedGeneration == currentScanGeneration_) {
                scanPhase_ = ProjectManagerScanPhase::Failed;
                RecordFailure("Folder Scan Failed", completed.GetError());
                effect = ProjectManagerContentChanged{};
            } else {
                DUCT_LOG_ERROR_OBJECT(kLogCategory, completed.GetError());
            }
        } else if (completed.Unwrap().has_value()) {
            runningScanGeneration_ = 0;
            auto result = std::move(*completed.Unwrap());
            if (result.generation == currentScanGeneration_) {
                auto finalized = CompleteProjectScan(std::move(result));
                if (finalized.IsErr()) {
                    return finalized;
                }
                effect = std::move(finalized).Unwrap();
            }
        }
    }

    if (!scanOperation_.IsRunning() && pendingScan_.has_value()) {
        auto started = StartQueuedProjectScan(jobs);
        if (started.IsErr()) {
            return started;
        }
        if (!std::holds_alternative<std::monostate>(started.Unwrap())) {
            effect = std::move(started).Unwrap();
        }
    }
    return Result<ProjectManagerProductEffect>::Ok(std::move(effect));
}

auto ProjectManagerProductSession::QueueProjectScan(std::filesystem::path path)
    -> Result<ProjectManagerProductEffect> {
    scanOperation_.Cancel();
    const auto generation = NextScanGeneration();
    currentScanGeneration_ = generation;
    pendingScan_ = PendingScan{.generation = generation, .rootFolder = std::move(path)};
    scanPhase_ = ProjectManagerScanPhase::Scanning;
    content_.SetLastScanSummary("Scanning project folders...");
    ClearFeedback();
    return Result<ProjectManagerProductEffect>::Ok(ProjectManagerContentChanged{});
}

auto ProjectManagerProductSession::StartQueuedProjectScan(jobs::JobSystem& jobs)
    -> Result<ProjectManagerProductEffect> {
    if (!pendingScan_.has_value() || scanOperation_.IsRunning()) {
        return Result<ProjectManagerProductEffect>::Ok(std::monostate{});
    }
    auto pending = std::move(*pendingScan_);
    pendingScan_.reset();
    auto request =
        controller_.PrepareProjectFolderScan(std::move(pending.rootFolder), pending.generation);
    if (request.IsErr()) {
        if (pending.generation == currentScanGeneration_) {
            scanPhase_ = ProjectManagerScanPhase::Failed;
            RecordFailure("Folder Scan Failed", request.GetError());
            return Result<ProjectManagerProductEffect>::Ok(ProjectManagerContentChanged{});
        }
        return Result<ProjectManagerProductEffect>::Ok(std::monostate{});
    }
    auto started = scanOperation_.Start(jobs, std::move(request).Unwrap());
    if (started.IsErr()) {
        if (pending.generation == currentScanGeneration_) {
            scanPhase_ = ProjectManagerScanPhase::Failed;
            RecordFailure("Folder Scan Failed", started.GetError());
            return Result<ProjectManagerProductEffect>::Ok(ProjectManagerContentChanged{});
        }
        return Result<ProjectManagerProductEffect>::Ok(std::monostate{});
    }
    runningScanGeneration_ = pending.generation;
    return Result<ProjectManagerProductEffect>::Ok(std::monostate{});
}

auto ProjectManagerProductSession::CompleteProjectScan(ProjectManagerScanWorkerResult result)
    -> Result<ProjectManagerProductEffect> {
    if (result.cancelled) {
        scanPhase_ = ProjectManagerScanPhase::Cancelled;
        content_.SetLastScanSummary("Folder scan cancelled.");
        ClearFeedback();
        return Result<ProjectManagerProductEffect>::Ok(ProjectManagerContentChanged{});
    }
    auto committed = controller_.CommitProjectFolderScan(std::move(result));
    if (committed.IsErr()) {
        scanPhase_ = ProjectManagerScanPhase::Failed;
        RecordFailure("Folder Scan Failed", committed.GetError());
        return Result<ProjectManagerProductEffect>::Ok(ProjectManagerContentChanged{});
    }

    scanPhase_ = ProjectManagerScanPhase::Completed;
    const auto report = std::move(committed).Unwrap();
    LogProjectManagerIndexWarning("Scan project folder", report.indexWarning);
    std::ostringstream summary;
    summary << report.importedProjects << " imported, " << report.failedProjects << " failed from "
            << report.scannedProjectFiles << " project files.";
    const std::string summaryText = summary.str();
    content_.SetLastScanSummary(summaryText);
    std::string detail = report.indexWarning;
    for (const auto& diagnostic : report.diagnostics) {
        if (!detail.empty()) {
            detail += '\n';
        }
        detail += diagnostic.projectPath.string();
        detail += ": ";
        detail += diagnostic.error.Message();
    }
    if (report.failedProjects == 0 && report.indexWarning.empty()) {
        ClearFeedback();
    } else {
        RecordFeedback("Folder Scan Completed with Issues", summaryText, std::move(detail));
    }
    return RebuildContent();
}

void ProjectManagerProductSession::InvalidateProjectScan() noexcept {
    scanOperation_.Cancel();
    pendingScan_.reset();
    currentScanGeneration_ = NextScanGeneration();
    scanPhase_ = ProjectManagerScanPhase::Cancelled;
}

auto ProjectManagerProductSession::NextScanGeneration() noexcept -> std::uint64_t {
    const auto generation = nextScanGeneration_;
    ++nextScanGeneration_;
    if (nextScanGeneration_ == 0) {
        nextScanGeneration_ = 1;
    }
    return generation == 0 ? NextScanGeneration() : generation;
}

} // namespace duct::editor
