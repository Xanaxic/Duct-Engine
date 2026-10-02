#include "project_manager_product_session.h"

#include "engine/core/log/log.h"
#include "engine/jobs/job_system.h"

#include <sstream>
#include <utility>

namespace duct::editor::project_manager {

namespace {

constexpr log::Category kLogCategory{"ProjectManager"};

} // namespace

auto ProductSession::HandleIntent(RequestCancelScan, const ActionContext&)
    -> Result<ProductEffect> {
    return CancelProjectScan();
}

bool ProductSession::HasActiveProjectScan() const noexcept {
    return scanPhase_ == ScanPhase::Scanning;
}

auto ProductSession::CancelProjectScan() -> Result<ProductEffect> {
    if (!HasActiveProjectScan()) {
        return Result<ProductEffect>::Ok(std::monostate{});
    }
    InvalidateProjectScan();
    content_.SetLastScanSummary("Folder scan cancelled.");
    ClearFeedback();
    return Result<ProductEffect>::Ok(ContentChanged{});
}

void ProductSession::RequestProjectScanCancellation() noexcept {
    if (HasActiveProjectScan()) {
        InvalidateProjectScan();
    }
}

auto ProductSession::AdvanceProjectScan(jobs::JobSystem& jobs) -> Result<ProductEffect> {
    ProductEffect effect = std::monostate{};
    if (scanOperation_.IsRunning()) {
        const auto completedGeneration = runningScanGeneration_;
        auto completed = scanOperation_.Poll(jobs);
        if (completed.IsErr()) {
            runningScanGeneration_ = 0;
            if (completedGeneration == currentScanGeneration_) {
                scanPhase_ = ScanPhase::Failed;
                RecordFailure("Folder Scan Failed", completed.GetError());
                effect = ContentChanged{};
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
    return Result<ProductEffect>::Ok(std::move(effect));
}

auto ProductSession::QueueProjectScan(std::filesystem::path path) -> Result<ProductEffect> {
    scanOperation_.Cancel();
    const auto generation = NextScanGeneration();
    currentScanGeneration_ = generation;
    pendingScan_ = PendingScan{.generation = generation, .rootFolder = std::move(path)};
    scanPhase_ = ScanPhase::Scanning;
    content_.SetLastScanSummary("Scanning project folders...");
    ClearFeedback();
    return Result<ProductEffect>::Ok(ContentChanged{});
}

auto ProductSession::StartQueuedProjectScan(jobs::JobSystem& jobs) -> Result<ProductEffect> {
    if (!pendingScan_.has_value() || scanOperation_.IsRunning()) {
        return Result<ProductEffect>::Ok(std::monostate{});
    }
    auto pending = std::move(*pendingScan_);
    pendingScan_.reset();
    auto request =
        controller_.PrepareProjectFolderScan(std::move(pending.rootFolder), pending.generation);
    if (request.IsErr()) {
        if (pending.generation == currentScanGeneration_) {
            scanPhase_ = ScanPhase::Failed;
            RecordFailure("Folder Scan Failed", request.GetError());
            return Result<ProductEffect>::Ok(ContentChanged{});
        }
        return Result<ProductEffect>::Ok(std::monostate{});
    }
    auto started = scanOperation_.Start(jobs, std::move(request).Unwrap());
    if (started.IsErr()) {
        if (pending.generation == currentScanGeneration_) {
            scanPhase_ = ScanPhase::Failed;
            RecordFailure("Folder Scan Failed", started.GetError());
            return Result<ProductEffect>::Ok(ContentChanged{});
        }
        return Result<ProductEffect>::Ok(std::monostate{});
    }
    runningScanGeneration_ = pending.generation;
    return Result<ProductEffect>::Ok(std::monostate{});
}

auto ProductSession::CompleteProjectScan(ScanWorkerResult result) -> Result<ProductEffect> {
    if (result.cancelled) {
        scanPhase_ = ScanPhase::Cancelled;
        content_.SetLastScanSummary("Folder scan cancelled.");
        ClearFeedback();
        return Result<ProductEffect>::Ok(ContentChanged{});
    }
    auto committed = controller_.CommitProjectFolderScan(std::move(result));
    if (committed.IsErr()) {
        scanPhase_ = ScanPhase::Failed;
        RecordFailure("Folder Scan Failed", committed.GetError());
        return Result<ProductEffect>::Ok(ContentChanged{});
    }

    scanPhase_ = ScanPhase::Completed;
    const auto report = std::move(committed).Unwrap();
    LogIndexWarning("Scan project folder", report.indexWarning);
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
    if (report.omittedDiagnostics != 0) {
        if (!detail.empty()) {
            detail += '\n';
        }
        detail += std::to_string(report.omittedDiagnostics) + " additional diagnostics omitted.";
    }
    if (report.failedProjects == 0 && report.indexWarning.empty()) {
        ClearFeedback();
    } else {
        RecordFeedback("Folder Scan Completed with Issues", summaryText, std::move(detail));
    }
    return RebuildContent();
}

void ProductSession::InvalidateProjectScan() noexcept {
    scanOperation_.Cancel();
    pendingScan_.reset();
    currentScanGeneration_ = NextScanGeneration();
    scanPhase_ = ScanPhase::Cancelled;
}

auto ProductSession::NextScanGeneration() noexcept -> std::uint64_t {
    const auto generation = nextScanGeneration_;
    ++nextScanGeneration_;
    if (nextScanGeneration_ == 0) {
        nextScanGeneration_ = 1;
    }
    return generation == 0 ? NextScanGeneration() : generation;
}

} // namespace duct::editor::project_manager
