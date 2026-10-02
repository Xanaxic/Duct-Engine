#include "project_manager_scan_operation.h"

#include "engine/core/core.h"
#include "engine/core/error/error_code.h"
#include "engine/jobs/job_system.h"

#include <algorithm>
#include <cctype>
#include <chrono>
#include <mutex>
#include <system_error>
#include <utility>

namespace duct::editor::project_manager {

namespace {

// Keep one feedback dialog bounded without limiting how many projects can be scanned.
constexpr std::size_t kMaxScanDiagnostics = 100;

[[nodiscard]] auto NowUnixSeconds() noexcept -> std::uint64_t {
    using Clock = std::chrono::system_clock;
    const auto now = Clock::now().time_since_epoch();
    const auto seconds = std::chrono::duration_cast<std::chrono::seconds>(now).count();
    if (seconds <= 0) {
        return 0;
    }
    return static_cast<std::uint64_t>(seconds);
}

[[nodiscard]] auto HasDuctProjectExtension(const std::filesystem::path& path) -> bool {
    auto extension = path.extension().string();
    std::transform(extension.begin(), extension.end(), extension.begin(),
                   [](unsigned char ch) { return static_cast<char>(std::tolower(ch)); });
    return extension == ".ductproj";
}

[[nodiscard]] bool WasCancelled(const std::atomic_bool& cancelRequested) noexcept {
    return cancelRequested.load(std::memory_order_acquire);
}

} // namespace

void ScanResult::AddDiagnostic(ScanDiagnostic diagnostic) {
    if (diagnostics.size() < kMaxScanDiagnostics) {
        diagnostics.push_back(std::move(diagnostic));
    } else {
        ++omittedDiagnostics;
    }
}

struct ScanOperation::SharedState {
    std::atomic_bool cancelRequested = false;
    std::mutex resultMutex;
    std::optional<Result<ScanWorkerResult>> result;
};

auto MakeIndexEntry(const config::Project& project) -> editor_project::ProjectIndexEntry {
    const auto now = NowUnixSeconds();
    return editor_project::ProjectIndexEntry{
        .projectId = project.id,
        .displayName = project.name,
        .projectFilePath = project.projectPath,
        .projectRootPath = project.projectRoot,
        .engineVersion = core::VersionString(),
        .lastOpenedUnixSeconds = now,
        .lastSeenUnixSeconds = now,
        .favorite = false,
        .state = editor_project::ProjectIndexEntryState::Valid,
    };
}

auto UpsertIndexDraft(editor_project::ProjectIndex& draft, const config::Project& project)
    -> Result<void> {
    auto entry = MakeIndexEntry(project);
    const auto existing =
        std::find_if(draft.entries.begin(), draft.entries.end(),
                     [&project](const editor_project::ProjectIndexEntry& candidate) {
                         return candidate.projectId == project.id;
                     });
    if (existing != draft.entries.end()) {
        entry.favorite = existing->favorite;
    }
    return editor_project::UpsertProjectIndexEntry(draft, std::move(entry));
}

auto ExecuteScan(ScanRequest request, const std::atomic_bool& cancelRequested)
    -> Result<ScanWorkerResult> {
    ScanWorkerResult result{
        .generation = request.generation,
        .baseIndexRevision = request.baseIndexRevision,
        .cancelled = false,
        .report = {},
        .indexDraft = std::move(request.indexDraft),
    };
    if (WasCancelled(cancelRequested)) {
        result.cancelled = true;
        return Result<ScanWorkerResult>::Ok(std::move(result));
    }
    if (request.rootFolder.empty()) {
        return Result<ScanWorkerResult>::Err(ErrorCode::InvalidPath,
                                             "Scan project folder failed: folder path is empty",
                                             ErrorSubsystem::Editor);
    }

    std::error_code ec;
    auto root = std::filesystem::weakly_canonical(request.rootFolder, ec);
    if (ec) {
        return Result<ScanWorkerResult>::Err(
            ErrorCode::FileNotFound,
            "Scan project folder failed: folder does not exist or cannot be resolved: " +
                request.rootFolder.string(),
            ErrorSubsystem::Editor);
    }
    const auto status = std::filesystem::status(root, ec);
    if (ec || !std::filesystem::exists(status) || !std::filesystem::is_directory(status)) {
        return Result<ScanWorkerResult>::Err(
            ErrorCode::InvalidPath,
            "Scan project folder failed: path is not a directory: " + root.string(),
            ErrorSubsystem::Editor);
    }

    const auto options = std::filesystem::directory_options::skip_permission_denied;
    std::filesystem::recursive_directory_iterator it{root, options, ec};
    if (ec) {
        return Result<ScanWorkerResult>::Err(
            ErrorCode::PermissionDenied,
            "Scan project folder failed: cannot enumerate folder: " + ec.message(),
            ErrorSubsystem::Editor);
    }
    const std::filesystem::recursive_directory_iterator end;
    for (; it != end; it.increment(ec)) {
        if (WasCancelled(cancelRequested)) {
            result.cancelled = true;
            return Result<ScanWorkerResult>::Ok(std::move(result));
        }
        if (ec) {
            result.report.AddDiagnostic(ScanDiagnostic{
                .projectPath = root,
                .error = Error(ErrorCode::PermissionDenied, "Scan skipped a path: " + ec.message(),
                               ErrorSubsystem::Editor),
            });
            ec.clear();
            continue;
        }
        const auto& entry = *it;
        if (!entry.is_regular_file(ec) || ec || !HasDuctProjectExtension(entry.path())) {
            ec.clear();
            continue;
        }

        ++result.report.scannedProjectFiles;
        if (WasCancelled(cancelRequested)) {
            result.cancelled = true;
            return Result<ScanWorkerResult>::Ok(std::move(result));
        }
        auto project = config::LoadProject(entry.path());
        if (project.IsErr()) {
            ++result.report.failedProjects;
            result.report.AddDiagnostic(ScanDiagnostic{
                .projectPath = entry.path(),
                .error = std::move(project).TakeError(),
            });
            continue;
        }
        if (WasCancelled(cancelRequested)) {
            result.cancelled = true;
            return Result<ScanWorkerResult>::Ok(std::move(result));
        }
        auto upsert = UpsertIndexDraft(result.indexDraft, project.Unwrap());
        if (upsert.IsErr()) {
            ++result.report.failedProjects;
            result.report.AddDiagnostic(ScanDiagnostic{
                .projectPath = entry.path(),
                .error = std::move(upsert).TakeError(),
            });
            continue;
        }
        ++result.report.importedProjects;
    }

    if (WasCancelled(cancelRequested)) {
        result.cancelled = true;
    }
    return Result<ScanWorkerResult>::Ok(std::move(result));
}

ScanOperation::~ScanOperation() {
    Cancel();
}

auto ScanOperation::Start(jobs::JobSystem& jobs, ScanRequest request) -> Result<void> {
    if (running_) {
        return Result<void>::Err(ErrorCode::InvalidState,
                                 "ProjectManager scan operation is already running",
                                 ErrorSubsystem::Editor);
    }
    auto sharedState = std::make_shared<SharedState>();
    auto submitted = jobs.Submit(jobs::JobDesc{
        .body =
            [sharedState, request = std::move(request)](jobs::JobContext&) mutable {
                auto result = ExecuteScan(std::move(request), sharedState->cancelRequested);
                std::scoped_lock lock(sharedState->resultMutex);
                sharedState->result.emplace(std::move(result));
            },
        .debugName = "ProjectManager.ScanFolder",
    });
    if (submitted.IsErr()) {
        return Result<void>::Err(std::move(submitted).TakeError());
    }
    sharedState_ = std::move(sharedState);
    counter_ = submitted.Unwrap();
    running_ = true;
    return Result<void>::Ok();
}

void ScanOperation::Cancel() noexcept {
    if (sharedState_ != nullptr) {
        sharedState_->cancelRequested.store(true, std::memory_order_release);
    }
}

bool ScanOperation::IsRunning() const noexcept {
    return running_;
}

auto ScanOperation::Poll(jobs::JobSystem& jobs) -> Result<std::optional<ScanWorkerResult>> {
    if (!running_ || !jobs.IsComplete(counter_)) {
        return Result<std::optional<ScanWorkerResult>>::Ok(std::nullopt);
    }
    auto waited = jobs.Wait(counter_);
    if (waited.IsErr()) {
        running_ = false;
        sharedState_.reset();
        counter_ = {};
        return Result<std::optional<ScanWorkerResult>>::Err(std::move(waited).TakeError());
    }

    std::optional<Result<ScanWorkerResult>> published;
    {
        std::scoped_lock lock(sharedState_->resultMutex);
        published = std::move(sharedState_->result);
    }
    running_ = false;
    sharedState_.reset();
    counter_ = {};
    if (!published.has_value()) {
        return Result<std::optional<ScanWorkerResult>>::Err(
            ErrorCode::InvalidState,
            "ProjectManager scan job completed without publishing a result",
            ErrorSubsystem::Editor);
    }
    if (published->IsErr()) {
        return Result<std::optional<ScanWorkerResult>>::Err(std::move(*published).TakeError());
    }
    return Result<std::optional<ScanWorkerResult>>::Ok(
        std::optional<ScanWorkerResult>{std::move(*published).Unwrap()});
}

} // namespace duct::editor::project_manager
