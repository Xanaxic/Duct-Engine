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

namespace duct::editor::project_manager {

enum class ScanPhase : std::uint8_t {
    Idle,
    Scanning,
    Completed,
    Failed,
    Cancelled,
};

struct ScanDiagnostic {
    std::filesystem::path projectPath;
    Error error;
};

struct ScanResult {
    std::uint32_t scannedProjectFiles = 0;
    std::uint32_t importedProjects = 0;
    std::uint32_t failedProjects = 0;
    std::string indexWarning;
    std::vector<ScanDiagnostic> diagnostics;
    std::uint32_t omittedDiagnostics = 0;

    void AddDiagnostic(ScanDiagnostic diagnostic);
};

struct ScanRequest {
    std::uint64_t generation = 0;
    std::uint64_t baseIndexRevision = 0;
    std::filesystem::path rootFolder;
    editor_project::ProjectIndex indexDraft;
};

struct ScanWorkerResult {
    std::uint64_t generation = 0;
    std::uint64_t baseIndexRevision = 0;
    bool cancelled = false;
    ScanResult report;
    editor_project::ProjectIndex indexDraft;
};

[[nodiscard]] auto MakeIndexEntry(const config::Project& project)
    -> editor_project::ProjectIndexEntry;
[[nodiscard]] auto UpsertIndexDraft(editor_project::ProjectIndex& draft,
                                    const config::Project& project) -> Result<void>;

[[nodiscard]] auto ExecuteScan(ScanRequest request, const std::atomic_bool& cancelRequested)
    -> Result<ScanWorkerResult>;

class ScanOperation {
  public:
    ScanOperation() = default;
    ~ScanOperation();

    ScanOperation(const ScanOperation&) = delete;
    auto operator=(const ScanOperation&) -> ScanOperation& = delete;
    ScanOperation(ScanOperation&&) noexcept = default;
    auto operator=(ScanOperation&&) noexcept -> ScanOperation& = default;

    [[nodiscard]] auto Start(jobs::JobSystem& jobs, ScanRequest request) -> Result<void>;
    void Cancel() noexcept;
    [[nodiscard]] bool IsRunning() const noexcept;
    [[nodiscard]] auto Poll(jobs::JobSystem& jobs) -> Result<std::optional<ScanWorkerResult>>;

  private:
    struct SharedState;

    std::shared_ptr<SharedState> sharedState_;
    jobs::JobCounter counter_{};
    bool running_ = false;
};

} // namespace duct::editor::project_manager
