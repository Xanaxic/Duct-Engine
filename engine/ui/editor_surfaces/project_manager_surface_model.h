#pragma once

// Pure-data model for the shared Project Manager surface. Text pointers are
// borrowed and must remain NUL-terminated for the duration of the draw call.

#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <vector>

namespace duct::editor::ui {

enum class ProjectManagerRowState : std::uint8_t {
    Valid,
    Missing,
    Corrupt,
};

struct ProjectManagerRowView {
    const char* stableId = "";
    const char* displayName = "";
    const char* path = "";
    const char* lastOpenedText = "";
    // Normalized by the app-owned adapter. The surface must never create a
    // per-frame lowercase copy for search matching.
    const char* searchableText = "";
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
    const char* message = "";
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
    const char* errorMessage = "";
    char* projectNameBuffer = nullptr;
    std::size_t projectNameBufferSize = 0;
    char* parentFolderBuffer = nullptr;
    std::size_t parentFolderBufferSize = 0;
    char* importProjectPathBuffer = nullptr;
    std::size_t importProjectPathBufferSize = 0;
    char* scanFolderPathBuffer = nullptr;
    std::size_t scanFolderPathBufferSize = 0;
    char* openProjectPathBuffer = nullptr;
    std::size_t openProjectPathBufferSize = 0;
};

struct ProjectManagerSurfaceViewModel {
    const char* title = "Project Manager";
    const char* subtitle = "Open a recent project or enter a project path.";
    const char* searchText = "";
    char* searchBuffer = nullptr;
    std::size_t searchBufferSize = 0;
    std::span<const ProjectManagerRowView> rows{};
    // Indices into rows, precomputed by app-owned UI state/adapter. Keeping
    // the filtered projection outside the draw layer makes the surface
    // virtualization-only and preserves a single data-flow owner.
    std::span<const std::size_t> filteredRowIndices{};
    std::span<const ProjectManagerBannerView> banners{};
    ProjectManagerDialogView dialog{};
    bool indexRepairAvailable = false;
    bool* detailDrawerOpen = nullptr;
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
