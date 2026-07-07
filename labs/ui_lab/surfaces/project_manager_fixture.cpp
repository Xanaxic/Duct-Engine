#include "labs/ui_lab/surfaces/project_manager_fixture.h"

#include "engine/ui/editor_surfaces/project_manager_surface.h"
#include "labs/ui_lab/workspace/ui_lab_workspace_surfaces.h"
#include "labs/ui_lab/workspace/ui_lab_workspace_state.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <string>
#include <string_view>
#include <vector>

namespace duct::ui_lab {

namespace {

// Mock project rows for the Lab fixture. These mirror the old
// kManagerRows in ui_lab_workspace_surfaces.cpp; the data is intentionally
// synthetic so the Lab can exercise the shared surface without a real
// controller or project index.
struct LabManagerRow {
    const char* stableId;
    const char* name;
    const char* path;
    editor::ui::ProjectManagerRowState state;
    const char* lastOpened;
};

constexpr std::array<LabManagerRow, 4> kLabRows{{
    LabManagerRow{
        .stableId = "lab-row-0",
        .name = "DuctLabProject",
        .path = "D:\\DuctLab\\Projects\\DuctLabProject\\DuctLabProject.ductproj",
        .state = editor::ui::ProjectManagerRowState::Valid,
        .lastOpened = "Today",
    },
    LabManagerRow{
        .stableId = "lab-row-1",
        .name = "MissingProject",
        .path = "D:\\DuctLab\\Missing\\MissingProject.ductproj",
        .state = editor::ui::ProjectManagerRowState::Missing,
        .lastOpened = "Missing on disk",
    },
    LabManagerRow{
        .stableId = "lab-row-2",
        .name = "CorruptIndexFixture",
        .path = "D:\\DuctLab\\Corrupt\\CorruptIndexFixture.ductproj",
        .state = editor::ui::ProjectManagerRowState::Corrupt,
        .lastOpened = "Corrupt manifest",
    },
    LabManagerRow{
        .stableId = "lab-row-3",
        .name = "LongPathVisualStress",
        .path = "D:\\DuctLab\\Projects\\Very\\Long\\Nested\\Path\\That\\Should\\Clip\\Cleanly\\LongPathVisualStress.ductproj",
        .state = editor::ui::ProjectManagerRowState::Valid,
        .lastOpened = "Yesterday",
    },
}};

void RecordManagerAction(UiLabWorkspaceState& state, const char* action,
                         const char* detail = "") {
    state.actions.Record("manager", action, detail);
    state.diagnostic = std::string("Project Manager mock action: ") + action;
}

[[nodiscard]] auto RowIndexByStableId(std::string_view stableId) -> std::int32_t {
    for (std::size_t i = 0; i < kLabRows.size(); ++i) {
        if (kLabRows[i].stableId == stableId) {
            return static_cast<std::int32_t>(i);
        }
    }
    return -1;
}

} // namespace

auto BuildProjectManagerLabViewModel(UiLabWorkspaceState& state)
    -> editor::ui::ProjectManagerSurfaceViewModel {
    auto& manager = state.manager;

    // Row storage for this frame. Stable across the surface call because the
    // caller holds the returned model alive until DrawProjectManagerSurface
    // returns.
    static thread_local std::vector<editor::ui::ProjectManagerRowView> rows;
    static thread_local std::vector<editor::ui::ProjectManagerBannerView> banners;
    rows.clear();
    banners.clear();

    const bool blocking = state.fixture.blockingDiagnostic;
    if (!blocking) {
        for (std::size_t i = 0; i < kLabRows.size(); ++i) {
            const auto& entry = kLabRows[i];
            rows.push_back(editor::ui::ProjectManagerRowView{
                .stableId = entry.stableId,
                .displayName = entry.name,
                .path = entry.path,
                .lastOpenedText = entry.lastOpened,
                .state = entry.state,
                .favorite = manager.favorites[i],
                .selected = manager.selectedRow == static_cast<std::int32_t>(i),
            });
        }
    }

    if (blocking) {
        banners.push_back(editor::ui::ProjectManagerBannerView{
            .kind = editor::ui::ProjectManagerBannerKind::Error,
            .message = "Recent projects are unavailable until the index is repaired. "
                       "Use Reset Index in the action column to rebuild it.",
        });
    } else if (!state.diagnostic.empty()) {
        banners.push_back(editor::ui::ProjectManagerBannerView{
            .kind = editor::ui::ProjectManagerBannerKind::Info,
            .message = state.diagnostic,
        });
    }

    editor::ui::ProjectManagerDialogView dialog{
        .kind = manager.pendingModalKind,
        .projectNameBuffer = manager.newProjectName.data(),
        .projectNameBufferSize = manager.newProjectName.size(),
        .parentFolderBuffer = manager.newProjectParent.data(),
        .parentFolderBufferSize = manager.newProjectParent.size(),
        .importProjectPathBuffer = manager.importProjectPath.data(),
        .importProjectPathBufferSize = manager.importProjectPath.size(),
        .scanFolderPathBuffer = manager.scanFolderPath.data(),
        .scanFolderPathBufferSize = manager.scanFolderPath.size(),
        .openProjectPathBuffer = manager.openProjectPath.data(),
        .openProjectPathBufferSize = manager.openProjectPath.size(),
    };

    editor::ui::ProjectManagerSurfaceViewModel model;
    model.searchText = manager.search.data();
    model.searchBuffer = manager.search.data();
    model.searchBufferSize = manager.search.size();
    model.rows = rows;
    model.banners = banners;
    model.dialog = dialog;
    model.indexRepairAvailable = blocking;
    return model;
}

void ApplyProjectManagerLabAction(UiLabWorkspaceState& state,
                                  const editor::ui::ProjectManagerAction& action) {
    using AK = editor::ui::ProjectManagerActionKind;
    auto& manager = state.manager;

    switch (action.kind) {
    case AK::None:
        return;
    case AK::SearchChanged:
        // The shared surface already wrote into manager.search via the buffer
        // pointer; record the action and refresh the diagnostic.
        RecordManagerAction(state, "Search", action.text.c_str());
        return;
    case AK::SelectRecent: {
        const auto idx = RowIndexByStableId(action.stableId);
        if (idx >= 0) {
            manager.selectedRow = idx;
            RecordManagerAction(state, "Select", kLabRows[static_cast<std::size_t>(idx)].name);
        }
        return;
    }
    case AK::OpenRecent: {
        const auto idx = RowIndexByStableId(action.stableId);
        if (idx >= 0) {
            manager.selectedRow = idx;
            RecordManagerAction(state, "Open Recent", kLabRows[static_cast<std::size_t>(idx)].name);
        }
        return;
    }
    case AK::ToggleFavorite: {
        const auto idx = RowIndexByStableId(action.stableId);
        if (idx >= 0) {
            const auto i = static_cast<std::size_t>(idx);
            manager.favorites[i] = !manager.favorites[i];
            RecordManagerAction(state, manager.favorites[i] ? "Pin" : "Unpin",
                                kLabRows[i].name);
        }
        return;
    }
    case AK::NewProjectRequested:
        manager.pendingModalKind = editor::ui::ProjectManagerDialogKind::NewProject;
        RecordManagerAction(state, "New Project");
        return;
    case AK::ImportProjectRequested:
        manager.pendingModalKind = editor::ui::ProjectManagerDialogKind::ImportProject;
        RecordManagerAction(state, "Import");
        return;
    case AK::ScanFolderRequested:
        manager.pendingModalKind = editor::ui::ProjectManagerDialogKind::ScanFolder;
        RecordManagerAction(state, "Scan");
        return;
    case AK::OpenPathRequested:
        manager.pendingModalKind = editor::ui::ProjectManagerDialogKind::OpenProjectPath;
        RecordManagerAction(state, "Open Path");
        return;
    case AK::BrowseCreateParent:
        RecordManagerAction(state, "Browse Create Parent", "mock native dialog");
        return;
    case AK::BrowseImportProject:
        RecordManagerAction(state, "Browse Import", "mock native dialog");
        return;
    case AK::BrowseScanFolder:
        RecordManagerAction(state, "Browse Scan", "mock native dialog");
        return;
    case AK::BrowseOpenProject:
        RecordManagerAction(state, "Browse Open", "mock native dialog");
        return;
    case AK::CreateProjectConfirmed:
        RecordManagerAction(state, "Create Project", manager.newProjectName.data());
        manager.pendingModalKind = editor::ui::ProjectManagerDialogKind::None;
        return;
    case AK::ImportProjectConfirmed:
        RecordManagerAction(state, "Import Project", manager.importProjectPath.data());
        manager.pendingModalKind = editor::ui::ProjectManagerDialogKind::None;
        return;
    case AK::ScanFolderConfirmed:
        RecordManagerAction(state, "Scan Folder", manager.scanFolderPath.data());
        manager.pendingModalKind = editor::ui::ProjectManagerDialogKind::None;
        return;
    case AK::OpenPathConfirmed:
        RecordManagerAction(state, "Open Path", manager.openProjectPath.data());
        manager.pendingModalKind = editor::ui::ProjectManagerDialogKind::None;
        return;
    case AK::EditSelected: {
        const auto idx = RowIndexByStableId(action.stableId);
        if (idx >= 0) {
            RecordManagerAction(state, "Edit", kLabRows[static_cast<std::size_t>(idx)].name);
        }
        return;
    }
    case AK::RevealSelected: {
        const auto idx = RowIndexByStableId(action.stableId);
        if (idx >= 0) {
            RecordManagerAction(state, "Reveal", kLabRows[static_cast<std::size_t>(idx)].path);
        }
        return;
    }
    case AK::RefreshSelected: {
        const auto idx = RowIndexByStableId(action.stableId);
        if (idx >= 0) {
            RecordManagerAction(state, "Refresh", kLabRows[static_cast<std::size_t>(idx)].name);
        }
        return;
    }
    case AK::RemoveSelected: {
        const auto idx = RowIndexByStableId(action.stableId);
        if (idx >= 0) {
            RecordManagerAction(state, "Remove", kLabRows[static_cast<std::size_t>(idx)].name);
        }
        return;
    }
    case AK::ResetIndex:
        RecordManagerAction(state, "Reset Index", "mock corrupt index repair");
        return;
    case AK::CloseDialog:
        manager.pendingModalKind = editor::ui::ProjectManagerDialogKind::None;
        RecordManagerAction(state, "Close Dialog");
        return;
    }
}

auto DrawProjectManagerFixtureSurface(UiLabWorkspaceSurfaceContext& context) -> Result<void> {
    auto model = BuildProjectManagerLabViewModel(context.workspace);
    auto surfaceResult = editor::ui::DrawProjectManagerSurface(context.ui, model);
    if (surfaceResult.IsErr()) {
        return Result<void>::Err(surfaceResult.GetError(),
                                 std::string(surfaceResult.GetMessage()));
    }
    auto surfaceData = std::move(surfaceResult).Unwrap();
    for (const auto& action : surfaceData.actions) {
        ApplyProjectManagerLabAction(context.workspace, action);
    }
    return Result<void>::Ok();
}

} // namespace duct::ui_lab
