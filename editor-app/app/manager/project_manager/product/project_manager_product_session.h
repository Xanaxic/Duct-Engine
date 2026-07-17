#pragma once

#include "editor-app/app/bootstrap/editor_app.h"
#include "editor-app/app/manager/project_manager/product/project_manager_product_content.h"
#include "editor-app/app/manager/project_manager_controller.h"

#include "engine/core/error/result.h"
#include "engine/platform/native_dialog.h"
#include "engine/ui/editor_surfaces/project_manager_surface_intent.h"

#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <variant>

namespace duct::platform {
class Window;
}

namespace duct::jobs {
class JobSystem;
}

namespace duct::editor {

class IProjectManagerWorkspaceTransition {
  public:
    virtual ~IProjectManagerWorkspaceTransition() = default;
    [[nodiscard]] virtual auto RequestWorkspace(ProjectManagerWorkspaceLaunchRequest request)
        -> Result<void> = 0;
};

namespace detail {

[[nodiscard]] auto
ApplyProjectManagerWorkspaceLaunchRecovery(ProjectManagerController& controller,
                                           ProjectManagerWorkspaceLaunchRecovery recovery)
    -> Result<void>;

} // namespace detail

struct ProjectManagerActionContext {
    platform::Window* ownerWindow = nullptr;
    IProjectManagerWorkspaceTransition* workspaceTransition = nullptr;
    // Borrowed UTF-8 surface text, decoded only when a native dialog is finalized for launch.
    std::string_view defaultLocation;
    std::string_view newProjectLocation;
};

struct ProjectManagerContentChanged {
    constexpr auto operator==(const ProjectManagerContentChanged&) const noexcept -> bool = default;
};

struct ProjectManagerLocationSelected {
    ProjectManagerBrowseTarget target = ProjectManagerBrowseTarget::DefaultLocation;
    std::filesystem::path path;
};

struct ProjectManagerWorkspaceLaunchRequested {
    constexpr auto operator==(const ProjectManagerWorkspaceLaunchRequested&) const noexcept
        -> bool = default;
};

using ProjectManagerProductEffect =
    std::variant<std::monostate, ProjectManagerContentChanged, ProjectManagerLocationSelected,
                 ProjectManagerWorkspaceLaunchRequested>;

enum class ProjectManagerPendingDialogKind : std::uint8_t {
    ImportProject,
    ScanFolder,
    BrowseDefaultLocation,
    BrowseNewProjectLocation,
};

enum class ProjectManagerDialogBeginDecision : std::uint8_t {
    Start,
    Busy,
};

[[nodiscard]] auto DecideProjectManagerDialogBegin(bool hasPending) noexcept
    -> ProjectManagerDialogBeginDecision;

class ProjectManagerProductSession {
  public:
    [[nodiscard]] static auto
    Create(std::filesystem::path indexPath,
           std::optional<ProjectManagerWorkspaceLaunchRecovery> workspaceRecovery = std::nullopt)
        -> Result<ProjectManagerProductSession>;

    [[nodiscard]] auto ContentView() -> ProjectManagerContentView;
    [[nodiscard]] auto OperationFeedbackView() const
        -> std::optional<ProjectManagerOperationFeedbackView>;
    [[nodiscard]] auto IndexState() const noexcept -> ProjectManagerIndexState;
    [[nodiscard]] auto HandleFinalizedIntent(ProjectManagerExternalIntent intent,
                                             const ProjectManagerActionContext& context)
        -> Result<ProjectManagerProductEffect>;
    [[nodiscard]] auto HandleDialogResult(ProjectManagerPendingDialogKind kind,
                                          platform::NativeDialogOperationResult result)
        -> Result<ProjectManagerProductEffect>;
    [[nodiscard]] auto AdvancePendingNativeDialog() -> Result<ProjectManagerProductEffect>;
    [[nodiscard]] auto AdvanceProjectScan(jobs::JobSystem& jobs)
        -> Result<ProjectManagerProductEffect>;
    [[nodiscard]] auto HasPendingNativeDialog() const noexcept -> bool;
    [[nodiscard]] bool HasActiveProjectScan() const noexcept;
    [[nodiscard]] auto CancelProjectScan() -> Result<ProjectManagerProductEffect>;
    void RequestProjectScanCancellation() noexcept;
    void RecordOperationFailure(std::string title, const Error& error);
    void RecordUnavailable(ProjectManagerExternalIntent intent);

  private:
    ProjectManagerProductSession() = default;

    [[nodiscard]] auto HandleIntent(ProjectManagerRequestResetRecentIndex action,
                                    const ProjectManagerActionContext& context)
        -> Result<ProjectManagerProductEffect>;
    [[nodiscard]] auto HandleIntent(ProjectManagerRequestImportProject action,
                                    const ProjectManagerActionContext& context)
        -> Result<ProjectManagerProductEffect>;
    [[nodiscard]] auto HandleIntent(ProjectManagerRequestScanFolder action,
                                    const ProjectManagerActionContext& context)
        -> Result<ProjectManagerProductEffect>;
    [[nodiscard]] auto HandleIntent(ProjectManagerRequestCancelScan action,
                                    const ProjectManagerActionContext& context)
        -> Result<ProjectManagerProductEffect>;
    [[nodiscard]] auto HandleIntent(ProjectManagerBrowseProjectLocation action,
                                    const ProjectManagerActionContext& context)
        -> Result<ProjectManagerProductEffect>;
    [[nodiscard]] auto HandleIntent(ProjectManagerOpenProject action,
                                    const ProjectManagerActionContext& context)
        -> Result<ProjectManagerProductEffect>;
    [[nodiscard]] auto HandleIntent(ProjectManagerCreateProject action,
                                    const ProjectManagerActionContext& context)
        -> Result<ProjectManagerProductEffect>;
    [[nodiscard]] auto HandleIntent(ProjectManagerOpenProjectFolder action,
                                    const ProjectManagerActionContext& context)
        -> Result<ProjectManagerProductEffect>;
    [[nodiscard]] auto HandleIntent(ProjectManagerRemoveProject action,
                                    const ProjectManagerActionContext& context)
        -> Result<ProjectManagerProductEffect>;

    struct PendingDialog {
        ProjectManagerPendingDialogKind kind = ProjectManagerPendingDialogKind::ImportProject;
        platform::NativeDialogOperation operation;
    };

    [[nodiscard]] auto BeginNativeDialog(ProjectManagerPendingDialogKind kind,
                                         const ProjectManagerActionContext& context)
        -> Result<ProjectManagerProductEffect>;
    [[nodiscard]] auto CompleteSelectedDialog(ProjectManagerPendingDialogKind kind,
                                              std::filesystem::path path)
        -> Result<ProjectManagerProductEffect>;
    [[nodiscard]] auto RebuildContent() -> Result<ProjectManagerProductEffect>;
    [[nodiscard]] auto QueueProjectScan(std::filesystem::path path)
        -> Result<ProjectManagerProductEffect>;
    [[nodiscard]] auto StartQueuedProjectScan(jobs::JobSystem& jobs)
        -> Result<ProjectManagerProductEffect>;
    [[nodiscard]] auto CompleteProjectScan(ProjectManagerScanWorkerResult result)
        -> Result<ProjectManagerProductEffect>;
    void InvalidateProjectScan() noexcept;
    [[nodiscard]] auto NextScanGeneration() noexcept -> std::uint64_t;
    void RecordFeedback(std::string title, std::string summary, std::string detail);
    void RecordIndexRecoveryRequired();
    void RecordFailure(std::string title, const Error& error);
    void RecordFailure(std::string title, std::string summary, const Error& error);
    void ClearFeedback();

    ProjectManagerController controller_{};
    ProjectManagerProductContent content_{};
    std::optional<ProjectManagerExternalIntent> lastUnavailableIntent_{};
    std::string feedbackTitle_;
    std::string feedbackSummary_;
    std::string feedbackDetail_;
    ProjectManagerRecoveryAction feedbackRecovery_ = ProjectManagerRecoveryAction::None;
    std::optional<PendingDialog> pendingDialog_;
    struct PendingScan {
        std::uint64_t generation = 0;
        std::filesystem::path rootFolder;
    };
    ProjectManagerScanOperation scanOperation_;
    std::optional<PendingScan> pendingScan_;
    ProjectManagerScanPhase scanPhase_ = ProjectManagerScanPhase::Idle;
    std::uint64_t currentScanGeneration_ = 0;
    std::uint64_t runningScanGeneration_ = 0;
    std::uint64_t nextScanGeneration_ = 1;
};

} // namespace duct::editor
