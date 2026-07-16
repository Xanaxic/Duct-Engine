#pragma once

#include "editor-app/app/bootstrap/editor_app.h"
#include "editor-app/app/manager/project_manager/product/project_manager_product_content.h"
#include "editor-app/app/manager/project_manager_controller.h"

#include "engine/core/error/result.h"
#include "engine/platform/native_dialog.h"
#include "engine/ui/editor_surfaces/project_manager_surface_intent.h"

#include <filesystem>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <variant>

namespace duct::platform {
class Window;
}

namespace duct::editor {

namespace detail {

[[nodiscard]] auto
ApplyProjectManagerWorkspaceLaunchRecovery(ProjectManagerController& controller,
                                           ProjectManagerWorkspaceLaunchRecovery recovery)
    -> Result<void>;

} // namespace detail

struct ProjectManagerActionContext {
    platform::Window* ownerWindow = nullptr;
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
    Create(std::filesystem::path indexPath, ProjectManagerLaunchRequestSink& launchRequestSink,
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
    [[nodiscard]] auto HasPendingNativeDialog() const noexcept -> bool;
    void RecordOperationFailure(std::string title, const Error& error);
    void RecordUnavailable(ProjectManagerExternalIntent intent);

  private:
    explicit ProjectManagerProductSession(ProjectManagerLaunchRequestSink& launchRequestSink)
        : launchRequestSink_(launchRequestSink) {}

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
    std::reference_wrapper<ProjectManagerLaunchRequestSink> launchRequestSink_;
};

} // namespace duct::editor
