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

namespace duct::editor::project_manager {

class IWorkspaceTransition {
  public:
    virtual ~IWorkspaceTransition() = default;
    [[nodiscard]] virtual auto RequestWorkspace(ProjectManagerWorkspaceLaunchRequest request)
        -> Result<void> = 0;
};

[[nodiscard]] auto ApplyProjectManagerWorkspaceLaunchRecovery(
    Controller& controller, ProjectManagerWorkspaceLaunchRecovery recovery) -> Result<void>;

struct ActionContext {
    platform::Window* ownerWindow = nullptr;
    IWorkspaceTransition* workspaceTransition = nullptr;
    // Borrowed UTF-8 surface text, decoded only when a native dialog is finalized for launch.
    std::string_view defaultLocation;
    std::string_view newProjectLocation;
};

struct ContentChanged {
    constexpr auto operator==(const ContentChanged&) const noexcept -> bool = default;
};

struct LocationSelected {
    BrowseTarget target = BrowseTarget::DefaultLocation;
    std::filesystem::path path;
};

struct WorkspaceLaunchRequested {
    constexpr auto operator==(const WorkspaceLaunchRequested&) const noexcept -> bool = default;
};

using ProductEffect =
    std::variant<std::monostate, ContentChanged, LocationSelected, WorkspaceLaunchRequested>;

enum class PendingDialogKind : std::uint8_t {
    ImportProject,
    ScanFolder,
    BrowseDefaultLocation,
    BrowseNewProjectLocation,
};

enum class DialogBeginDecision : std::uint8_t {
    Start,
    Busy,
};

[[nodiscard]] auto DecideDialogBegin(bool hasPending) noexcept -> DialogBeginDecision;

class ProductSession {
  public:
    [[nodiscard]] static auto
    Create(std::filesystem::path indexPath,
           std::optional<ProjectManagerWorkspaceLaunchRecovery> workspaceRecovery = std::nullopt)
        -> Result<ProductSession>;

    [[nodiscard]] auto ContentView() -> project_manager::ContentView;
    [[nodiscard]] auto OperationFeedbackView() const
        -> std::optional<project_manager::OperationFeedbackView>;
    [[nodiscard]] auto IndexState() const noexcept -> project_manager::IndexState;
    [[nodiscard]] auto HandleFinalizedIntent(ExternalIntent intent, const ActionContext& context)
        -> Result<ProductEffect>;
    [[nodiscard]] auto HandleDialogResult(PendingDialogKind kind,
                                          platform::NativeDialogOperationResult result)
        -> Result<ProductEffect>;
    [[nodiscard]] auto AdvancePendingNativeDialog() -> Result<ProductEffect>;
    [[nodiscard]] auto AdvanceProjectScan(jobs::JobSystem& jobs) -> Result<ProductEffect>;
    [[nodiscard]] auto HasPendingNativeDialog() const noexcept -> bool;
    [[nodiscard]] bool HasActiveProjectScan() const noexcept;
    [[nodiscard]] auto CancelProjectScan() -> Result<ProductEffect>;
    void RequestProjectScanCancellation() noexcept;
    void RecordOperationFailure(std::string title, const Error& error);

  private:
    ProductSession() = default;

    [[nodiscard]] auto HandleIntent(RequestResetRecentIndex action, const ActionContext& context)
        -> Result<ProductEffect>;
    [[nodiscard]] auto HandleIntent(RequestImportProject action, const ActionContext& context)
        -> Result<ProductEffect>;
    [[nodiscard]] auto HandleIntent(RequestScanFolder action, const ActionContext& context)
        -> Result<ProductEffect>;
    [[nodiscard]] auto HandleIntent(RequestCancelScan action, const ActionContext& context)
        -> Result<ProductEffect>;
    [[nodiscard]] auto HandleIntent(BrowseProjectLocation action, const ActionContext& context)
        -> Result<ProductEffect>;
    [[nodiscard]] auto HandleIntent(OpenProject action, const ActionContext& context)
        -> Result<ProductEffect>;
    [[nodiscard]] auto HandleIntent(CreateProject action, const ActionContext& context)
        -> Result<ProductEffect>;
    [[nodiscard]] auto HandleIntent(OpenProjectFolder action, const ActionContext& context)
        -> Result<ProductEffect>;
    [[nodiscard]] auto HandleIntent(RemoveProject action, const ActionContext& context)
        -> Result<ProductEffect>;

    struct PendingDialog {
        PendingDialogKind kind = PendingDialogKind::ImportProject;
        platform::NativeDialogOperation operation;
    };

    [[nodiscard]] auto BeginNativeDialog(PendingDialogKind kind, const ActionContext& context)
        -> Result<ProductEffect>;
    [[nodiscard]] auto CompleteSelectedDialog(PendingDialogKind kind, std::filesystem::path path)
        -> Result<ProductEffect>;
    [[nodiscard]] auto RebuildContent() -> Result<ProductEffect>;
    [[nodiscard]] auto QueueProjectScan(std::filesystem::path path) -> Result<ProductEffect>;
    [[nodiscard]] auto StartQueuedProjectScan(jobs::JobSystem& jobs) -> Result<ProductEffect>;
    [[nodiscard]] auto CompleteProjectScan(ScanWorkerResult result) -> Result<ProductEffect>;
    void InvalidateProjectScan() noexcept;
    [[nodiscard]] auto NextScanGeneration() noexcept -> std::uint64_t;
    void RecordFeedback(std::string title, std::string summary, std::string detail);
    void RecordIndexRecoveryRequired();
    void RecordFailure(std::string title, const Error& error);
    void RecordFailure(std::string title, std::string summary, const Error& error);
    void ClearFeedback();
    void RecordUnavailable();

    Controller controller_{};
    ProductContent content_{};
    std::string feedbackTitle_;
    std::string feedbackSummary_;
    std::string feedbackDetail_;
    RecoveryAction feedbackRecovery_ = RecoveryAction::None;
    std::optional<PendingDialog> pendingDialog_;
    struct PendingScan {
        std::uint64_t generation = 0;
        std::filesystem::path rootFolder;
    };
    ScanOperation scanOperation_;
    std::optional<PendingScan> pendingScan_;
    ScanPhase scanPhase_ = ScanPhase::Idle;
    std::uint64_t currentScanGeneration_ = 0;
    std::uint64_t runningScanGeneration_ = 0;
    std::uint64_t nextScanGeneration_ = 1;
};

} // namespace duct::editor::project_manager
