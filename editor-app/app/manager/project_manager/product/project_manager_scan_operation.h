#pragma once

#include "engine/core/config/project_config.h"
#include "engine/core/error/result.h"
#include "engine/jobs/job_types.h"
#include "engine/tools/editor_project/project_index.h"

#include <atomic>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace duct::jobs {
class JobSystem;
}

namespace duct::editor {

enum class ProjectManagerScanPhase : std::uint8_t {
    Idle,
    Scanning,
    Completed,
    Failed,
    Cancelled,
};

struct ProjectManagerScanDiagnostic {
    std::filesystem::path projectPath;
    Error error;
};

struct ProjectManagerScanResult {
    std::uint32_t scannedProjectFiles = 0;
    std::uint32_t importedProjects = 0;
    std::uint32_t failedProjects = 0;
    std::string indexWarning;
    std::vector<ProjectManagerScanDiagnostic> diagnostics;
};

struct ProjectManagerScanRequest {
    std::uint64_t generation = 0;
    std::uint64_t baseIndexRevision = 0;
    std::filesystem::path rootFolder;
    editor_project::EditorProjectIndex indexDraft;
};

struct ProjectManagerScanWorkerResult {
    std::uint64_t generation = 0;
    std::uint64_t baseIndexRevision = 0;
    bool cancelled = false;
    ProjectManagerScanResult report;
    editor_project::EditorProjectIndex indexDraft;
};

[[nodiscard]] auto MakeProjectManagerIndexEntry(const config::Project& project)
    -> editor_project::EditorProjectIndexEntry;
[[nodiscard]] auto UpsertProjectManagerIndexDraft(editor_project::EditorProjectIndex& draft,
                                                  const config::Project& project) -> Result<void>;

[[nodiscard]] auto ExecuteProjectManagerScan(ProjectManagerScanRequest request,
                                             const std::atomic_bool& cancelRequested)
    -> Result<ProjectManagerScanWorkerResult>;

class ProjectManagerScanOperation {
  public:
    ProjectManagerScanOperation() = default;
    ~ProjectManagerScanOperation();

    ProjectManagerScanOperation(const ProjectManagerScanOperation&) = delete;
    auto operator=(const ProjectManagerScanOperation&) -> ProjectManagerScanOperation& = delete;
    ProjectManagerScanOperation(ProjectManagerScanOperation&&) noexcept = default;
    auto operator=(ProjectManagerScanOperation&&) noexcept
        -> ProjectManagerScanOperation& = default;

    [[nodiscard]] auto Start(jobs::JobSystem& jobs, ProjectManagerScanRequest request)
        -> Result<void>;
    void Cancel() noexcept;
    [[nodiscard]] bool IsRunning() const noexcept;
    [[nodiscard]] auto Poll(jobs::JobSystem& jobs)
        -> Result<std::optional<ProjectManagerScanWorkerResult>>;

  private:
    struct SharedState;

    std::shared_ptr<SharedState> sharedState_;
    jobs::JobCounter counter_{};
    bool running_ = false;
};

} // namespace duct::editor
