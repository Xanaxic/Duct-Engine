#include "editor-app/app/manager/project_manager_surface_adapter.h"

#include "engine/core/identity/project_id.h"

namespace duct::editor {

namespace {

[[nodiscard]] auto ToModelState(editor_project::EditorProjectIndexEntryState state) noexcept
    -> editor::ui::ProjectManagerRowState {
    switch (state) {
    case editor_project::EditorProjectIndexEntryState::Missing:
        return editor::ui::ProjectManagerRowState::Missing;
    case editor_project::EditorProjectIndexEntryState::Corrupt:
        return editor::ui::ProjectManagerRowState::Corrupt;
    case editor_project::EditorProjectIndexEntryState::Valid:
        break;
    }
    return editor::ui::ProjectManagerRowState::Valid;
}

void AppendBanner(ProjectManagerSurfaceAdapterStorage& storage,
                  editor::ui::ProjectManagerBannerKind kind, std::string_view message) {
    storage.bannerText.push_back(ProjectManagerSurfaceAdapterStorage::BannerText{
        .kind = kind,
        .message = std::string{message},
    });
}

} // namespace

auto BuildProjectManagerSurfaceViewModel(const ProjectManagerSurfaceAdapterDesc& desc,
                                         ProjectManagerSurfaceAdapterStorage& storage)
    -> editor::ui::ProjectManagerSurfaceViewModel {
    storage.rowText.clear();
    storage.rows.clear();
    storage.bannerText.clear();
    storage.banners.clear();

    const bool indexError = desc.indexState == ProjectManagerIndexState::IndexError;
    if (!indexError) {
        const auto& entries = desc.index.entries;
        storage.rowText.reserve(entries.size());
        storage.rows.reserve(entries.size());
        for (const auto& entry : entries) {
            storage.rowText.push_back(ProjectManagerSurfaceAdapterStorage::RowText{
                .stableId = core::FormatGuid(entry.projectId),
                .displayName = entry.displayName,
                .path = entry.projectFilePath.string(),
                .lastOpenedText = entry.projectFilePath.string(),
            });
        }
        for (std::size_t i = 0; i < entries.size(); ++i) {
            const auto& entry = entries[i];
            const auto& text = storage.rowText[i];
            storage.rows.push_back(editor::ui::ProjectManagerRowView{
                .stableId = text.stableId.c_str(),
                .displayName = text.displayName.c_str(),
                .path = text.path.c_str(),
                .lastOpenedText = text.lastOpenedText.c_str(),
                .state = ToModelState(entry.state),
                .favorite = entry.favorite,
                .selected = text.stableId == desc.selectedProjectGuid,
            });
        }
    }

    if (indexError) {
        AppendBanner(storage, editor::ui::ProjectManagerBannerKind::Error,
                     "Recent projects are unavailable until the index is repaired. "
                     "Use Reset Index in the action column to rebuild it.");
    }
    if (!desc.lastError.empty()) {
        AppendBanner(storage, editor::ui::ProjectManagerBannerKind::Error, desc.lastError);
    }
    if (!desc.actionError.empty()) {
        AppendBanner(storage, editor::ui::ProjectManagerBannerKind::Error, desc.actionError);
    }
    if (!desc.actionMessage.empty()) {
        AppendBanner(storage, editor::ui::ProjectManagerBannerKind::Info, desc.actionMessage);
    }

    storage.banners.reserve(storage.bannerText.size());
    for (const auto& banner : storage.bannerText) {
        storage.banners.push_back(editor::ui::ProjectManagerBannerView{
            .kind = banner.kind,
            .message = banner.message.c_str(),
        });
    }

    return editor::ui::ProjectManagerSurfaceViewModel{
        .title = "Project Manager",
        .subtitle = "Open a recent project or enter a project path.",
        .searchText = desc.searchText,
        .searchBuffer = desc.searchBuffer,
        .searchBufferSize = desc.searchBufferSize,
        .rows = storage.rows,
        .banners = storage.banners,
        .dialog =
            editor::ui::ProjectManagerDialogView{
                .kind = desc.pendingModalKind,
                .projectNameBuffer = desc.projectNameBuffer,
                .projectNameBufferSize = desc.projectNameBufferSize,
                .parentFolderBuffer = desc.parentFolderBuffer,
                .parentFolderBufferSize = desc.parentFolderBufferSize,
                .importProjectPathBuffer = desc.importProjectPathBuffer,
                .importProjectPathBufferSize = desc.importProjectPathBufferSize,
                .scanFolderPathBuffer = desc.scanFolderPathBuffer,
                .scanFolderPathBufferSize = desc.scanFolderPathBufferSize,
                .openProjectPathBuffer = desc.openProjectPathBuffer,
                .openProjectPathBufferSize = desc.openProjectPathBufferSize,
            },
        .indexRepairAvailable = indexError,
        .detailDrawerOpen = desc.detailDrawerOpen,
    };
}

} // namespace duct::editor
