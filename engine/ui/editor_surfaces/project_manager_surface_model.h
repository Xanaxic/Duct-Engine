#pragma once

// Project Manager shared surface data model.
//
// This header defines the pure-data view model consumed by
// DrawProjectManagerSurface() and the action intents it returns. The model is
// intentionally free of UI runtime types, controller types, and render path
// types so that both the product path (editor-app) and the lab path (labs/ui_lab)
// can share the same surface implementation without pulling in each other's
// dependencies.
//
// Lives in engine/ui/editor_surfaces/ (layer ~L8, sibling of editor_widgets) so
// that labs/ can depend on it without crossing the labs->editor-app boundary.

#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace duct::editor::ui {

enum class ProjectManagerRowState : std::uint8_t {
    Valid,
    Missing,
    Corrupt,
};

struct ProjectManagerRowView {
    std::string_view stableId;
    std::string_view displayName;
    std::string_view path;
    std::string_view lastOpenedText;
    ProjectManagerRowState state = ProjectManagerRowState::Valid;
    bool favorite = false;
    bool selected = false;
};

enum class ProjectManagerBannerKind : std::uint8_t {
    Info,
    Warning,
    Error,
};

struct ProjectManagerBannerView {
    ProjectManagerBannerKind kind = ProjectManagerBannerKind::Info;
    std::string_view message;
};

enum class ProjectManagerDialogKind : std::uint8_t {
    None,
    NewProject,
    ImportProject,
    ScanFolder,
    OpenProjectPath,
};

struct ProjectManagerDialogView {
    ProjectManagerDialogKind kind = ProjectManagerDialogKind::None;
    std::string_view projectName;
    char* projectNameBuffer = nullptr;
    std::size_t projectNameBufferSize = 0;
    std::string_view parentFolder;
    char* parentFolderBuffer = nullptr;
    std::size_t parentFolderBufferSize = 0;
    std::string_view importProjectPath;
    char* importProjectPathBuffer = nullptr;
    std::size_t importProjectPathBufferSize = 0;
    std::string_view scanFolderPath;
    char* scanFolderPathBuffer = nullptr;
    std::size_t scanFolderPathBufferSize = 0;
    std::string_view openProjectPath;
    char* openProjectPathBuffer = nullptr;
    std::size_t openProjectPathBufferSize = 0;
};

struct ProjectManagerSurfaceViewModel {
    std::string_view title = "Project Manager";
    std::string_view subtitle = "Open a recent project or enter a project path.";
    std::string_view searchText;
    char* searchBuffer = nullptr;
    std::size_t searchBufferSize = 0;
    std::span<const ProjectManagerRowView> rows;
    std::span<const ProjectManagerBannerView> banners;
    ProjectManagerDialogView dialog;
    bool indexRepairAvailable = false;
};

enum class ProjectManagerActionKind : std::uint8_t {
    None,
    SearchChanged,
    SelectRecent,
    OpenRecent,
    ToggleFavorite,
    NewProjectRequested,
    ImportProjectRequested,
    ScanFolderRequested,
    OpenPathRequested,
    BrowseCreateParent,
    BrowseImportProject,
    BrowseScanFolder,
    BrowseOpenProject,
    CreateProjectConfirmed,
    ImportProjectConfirmed,
    ScanFolderConfirmed,
    OpenPathConfirmed,
    EditSelected,
    RevealSelected,
    RefreshSelected,
    RemoveSelected,
    ResetIndex,
    CloseDialog,
};

struct ProjectManagerAction {
    ProjectManagerActionKind kind = ProjectManagerActionKind::None;
    std::string stableId;
    std::string text;
};

struct ProjectManagerSurfaceResult {
    std::vector<ProjectManagerAction> actions;
};

} // namespace duct::editor::ui
