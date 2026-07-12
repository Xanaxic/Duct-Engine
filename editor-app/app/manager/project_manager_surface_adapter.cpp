#include "editor-app/app/manager/project_manager_surface_adapter.h"

#include "engine/core/identity/project_id.h"

#include <cctype>
#include <chrono>
#include <iomanip>
#include <sstream>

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

[[nodiscard]] auto ToLowerAscii(std::string_view value) -> std::string {
    std::string normalized{value};
    for (char& character : normalized) {
        character = static_cast<char>(std::tolower(static_cast<unsigned char>(character)));
    }
    return normalized;
}

[[nodiscard]] auto FormatLastOpened(std::uint64_t unixSeconds) -> std::string {
    if (unixSeconds == 0) {
        return "Never opened";
    }

    using namespace std::chrono;
    const sys_seconds timestamp{seconds{unixSeconds}};
    const sys_days day = floor<days>(timestamp);
    const year_month_day date{day};
    const hh_mm_ss time{timestamp - day};

    std::ostringstream text;
    text << "Last opened " << static_cast<int>(date.year()) << '-' << std::setfill('0')
         << std::setw(2) << static_cast<unsigned>(date.month()) << '-' << std::setw(2)
         << static_cast<unsigned>(date.day()) << ' ' << std::setw(2) << time.hours().count() << ':'
         << std::setw(2) << time.minutes().count();
    return text.str();
}

} // namespace

auto BuildProjectManagerSurfaceViewModel(const ProjectManagerSurfaceAdapterDesc& desc,
                                         ProjectManagerSurfaceAdapterStorage& storage)
    -> editor::ui::ProjectManagerSurfaceViewModel {
    storage.rowText.clear();
    storage.rows.clear();
    storage.filteredRowIndices.clear();
    storage.bannerText.clear();
    storage.banners.clear();

    const bool indexError = desc.indexState == ProjectManagerIndexState::IndexError;
    if (!indexError) {
        const auto& entries = desc.index.entries;
        storage.rowText.reserve(entries.size());
        storage.rows.reserve(entries.size());
        storage.filteredRowIndices.reserve(entries.size());
        for (const auto& entry : entries) {
            const std::string displayName = entry.displayName;
            const std::string path = entry.projectFilePath.string();
            storage.rowText.push_back(ProjectManagerSurfaceAdapterStorage::RowText{
                .stableId = core::FormatGuid(entry.projectId),
                .displayName = displayName,
                .path = path,
                .lastOpenedText = FormatLastOpened(entry.lastOpenedUnixSeconds),
                .searchableText = ToLowerAscii(displayName) + "\n" + ToLowerAscii(path),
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
                .searchableText = text.searchableText.c_str(),
                .state = ToModelState(entry.state),
                .favorite = entry.favorite,
                .selected = text.stableId == desc.selectedProjectGuid,
            });
        }

        const std::string normalizedSearch = ToLowerAscii(desc.searchText);
        for (std::size_t rowIndex = 0; rowIndex < storage.rows.size(); ++rowIndex) {
            if (normalizedSearch.empty() || storage.rowText[rowIndex].searchableText.find(
                                                normalizedSearch) != std::string::npos) {
                storage.filteredRowIndices.push_back(rowIndex);
            }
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
        .filteredRowIndices = storage.filteredRowIndices,
        .banners = storage.banners,
        .dialog =
            editor::ui::ProjectManagerDialogView{
                .kind = desc.pendingModalKind,
                .errorMessage = desc.actionError.data(),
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
