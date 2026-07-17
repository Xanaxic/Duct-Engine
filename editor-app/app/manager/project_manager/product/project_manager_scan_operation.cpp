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

namespace duct::editor {

namespace {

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

struct ProjectManagerScanOperation::SharedState {
    std::atomic_bool cancelRequested = false;
    std::mutex resultMutex;
    std::optional<Result<ProjectManagerScanWorkerResult>> result;
};

auto MakeProjectManagerIndexEntry(const config::Project& project)
    -> editor_project::EditorProjectIndexEntry {
    const auto now = NowUnixSeconds();
    return editor_project::EditorProjectIndexEntry{
        .projectId = project.id,
        .displayName = project.name,
        .projectFilePath = project.projectPath,
        .projectRootPath = project.projectRoot,
        .engineVersion = core::VersionString(),
        .lastOpenedUnixSeconds = now,
        .lastSeenUnixSeconds = now,
        .favorite = false,
        .state = editor_project::EditorProjectIndexEntryState::Valid,
    };
}

auto UpsertProjectManagerIndexDraft(editor_project::EditorProjectIndex& draft,
                                    const config::Project& project) -> Result<void> {
    auto entry = MakeProjectManagerIndexEntry(project);
    const auto existing =
        std::find_if(draft.entries.begin(), draft.entries.end(),
                     [&project](const editor_project::EditorProjectIndexEntry& candidate) {
                         return candidate.projectId == project.id;
                     });
    if (existing != draft.entries.end()) {
        entry.favorite = existing->favorite;
    }
    return editor_project::UpsertProjectIndexEntry(draft, std::move(entry));
}

auto ExecuteProjectManagerScan(ProjectManagerScanRequest request,
                               const std::atomic_bool& cancelRequested)
    -> Result<ProjectManagerScanWorkerResult> {
    ProjectManagerScanWorkerResult result{
        .generation = request.generation,
        .baseIndexRevision = request.baseIndexRevision,
        .cancelled = false,
        .report = {},
        .indexDraft = std::move(request.indexDraft),
    };
    if (WasCancelled(cancelRequested)) {
        result.cancelled = true;
        return Result<ProjectManagerScanWorkerResult>::Ok(std::move(result));
    }
    if (request.rootFolder.empty()) {
        return Result<ProjectManagerScanWorkerResult>::Err(
            ErrorCode::InvalidPath, "Scan project folder failed: folder path is empty",
            ErrorSubsystem::Editor);
    }

    std::error_code ec;
    auto root = std::filesystem::weakly_canonical(request.rootFolder, ec);
    if (ec) {
        return Result<ProjectManagerScanWorkerResult>::Err(
            ErrorCode::FileNotFound,
            "Scan project folder failed: folder does not exist or cannot be resolved: " +
                request.rootFolder.string(),
            ErrorSubsystem::Editor);
    }
    const auto status = std::filesystem::status(root, ec);
    if (ec || !std::filesystem::exists(status) || !std::filesystem::is_directory(status)) {
        return Result<ProjectManagerScanWorkerResult>::Err(
            ErrorCode::InvalidPath,
            "Scan project folder failed: path is not a directory: " + root.string(),
            ErrorSubsystem::Editor);
    }

    const auto options = std::filesystem::directory_options::skip_permission_denied;
    std::filesystem::recursive_directory_iterator it{root, options, ec};
    if (ec) {
        return Result<ProjectManagerScanWorkerResult>::Err(
            ErrorCode::PermissionDenied,
            "Scan project folder failed: cannot enumerate folder: " + ec.message(),
            ErrorSubsystem::Editor);
    }
    const std::filesystem::recursive_directory_iterator end;
    for (; it != end; it.increment(ec)) {
        if (WasCancelled(cancelRequested)) {
            result.cancelled = true;
            return Result<ProjectManagerScanWorkerResult>::Ok(std::move(result));
        }
        if (ec) {
            result.report.diagnostics.push_back(ProjectManagerScanDiagnostic{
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
            return Result<ProjectManagerScanWorkerResult>::Ok(std::move(result));
        }
        auto project = config::LoadProject(entry.path());
        if (project.IsErr()) {
            ++result.report.failedProjects;
            result.report.diagnostics.push_back(ProjectManagerScanDiagnostic{
                .projectPath = entry.path(),
                .error = project.GetError(),
            });
            continue;
        }
        if (WasCancelled(cancelRequested)) {
            result.cancelled = true;
            return Result<ProjectManagerScanWorkerResult>::Ok(std::move(result));
        }
        auto upsert = UpsertProjectManagerIndexDraft(result.indexDraft, project.Unwrap());
        if (upsert.IsErr()) {
            ++result.report.failedProjects;
            result.report.diagnostics.push_back(ProjectManagerScanDiagnostic{
                .projectPath = entry.path(),
                .error = upsert.GetError(),
            });
            continue;
        }
        ++result.report.importedProjects;
    }

    if (WasCancelled(cancelRequested)) {
        result.cancelled = true;
    }
    return Result<ProjectManagerScanWorkerResult>::Ok(std::move(result));
}

ProjectManagerScanOperation::~ProjectManagerScanOperation() {
    Cancel();
}

auto ProjectManagerScanOperation::Start(jobs::JobSystem& jobs, ProjectManagerScanRequest request)
    -> Result<void> {
    if (running_) {
        return Result<void>::Err(ErrorCode::InvalidState,
                                 "ProjectManager scan operation is already running",
                                 ErrorSubsystem::Editor);
    }
    auto sharedState = std::make_shared<SharedState>();
    auto submitted = jobs.Submit(jobs::JobDesc{
        .body =
            [sharedState, request = std::move(request)](jobs::JobContext&) mutable {
                auto result =
                    ExecuteProjectManagerScan(std::move(request), sharedState->cancelRequested);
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

void ProjectManagerScanOperation::Cancel() noexcept {
    if (sharedState_ != nullptr) {
        sharedState_->cancelRequested.store(true, std::memory_order_release);
    }
}

bool ProjectManagerScanOperation::IsRunning() const noexcept {
    return running_;
}

auto ProjectManagerScanOperation::Poll(jobs::JobSystem& jobs)
    -> Result<std::optional<ProjectManagerScanWorkerResult>> {
    if (!running_ || !jobs.IsComplete(counter_)) {
        return Result<std::optional<ProjectManagerScanWorkerResult>>::Ok(std::nullopt);
    }
    auto waited = jobs.Wait(counter_);
    if (waited.IsErr()) {
        running_ = false;
        sharedState_.reset();
        counter_ = {};
        return Result<std::optional<ProjectManagerScanWorkerResult>>::Err(
            std::move(waited).TakeError());
    }

    std::optional<Result<ProjectManagerScanWorkerResult>> published;
    {
        std::scoped_lock lock(sharedState_->resultMutex);
        published = std::move(sharedState_->result);
    }
    running_ = false;
    sharedState_.reset();
    counter_ = {};
    if (!published.has_value()) {
        return Result<std::optional<ProjectManagerScanWorkerResult>>::Err(
            ErrorCode::InvalidState,
            "ProjectManager scan job completed without publishing a result",
            ErrorSubsystem::Editor);
    }
    if (published->IsErr()) {
        return Result<std::optional<ProjectManagerScanWorkerResult>>::Err(
            std::move(*published).TakeError());
    }
    return Result<std::optional<ProjectManagerScanWorkerResult>>::Ok(
        std::optional<ProjectManagerScanWorkerResult>{std::move(*published).Unwrap()});
}

} // namespace duct::editor
