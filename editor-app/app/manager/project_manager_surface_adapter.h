#pragma once

#include "editor-app/app/manager/project_manager_controller.h"
#include "engine/ui/editor_surfaces/project_manager_surface_model.h"

#include <cstddef>
#include <string>
#include <string_view>
#include <vector>

namespace duct::editor {

struct ProjectManagerSurfaceAdapterStorage {
    struct RowText {
        std::string stableId;
        std::string displayName;
        std::string path;
        std::string lastOpenedText;
        std::string searchableText;
    };

    struct BannerText {
        editor::ui::ProjectManagerBannerKind kind = editor::ui::ProjectManagerBannerKind::Info;
        std::string message;
    };

    std::vector<RowText> rowText;
    std::vector<editor::ui::ProjectManagerRowView> rows;
    std::vector<std::size_t> filteredRowIndices;
    std::vector<BannerText> bannerText;
    std::vector<editor::ui::ProjectManagerBannerView> banners;
};

struct ProjectManagerSurfaceAdapterDesc {
    ProjectManagerIndexState indexState = ProjectManagerIndexState::ReadyEmpty;
    const editor_project::EditorProjectIndex& index;
    std::string_view lastError{};
    std::string_view actionError{};
    std::string_view actionMessage{};
    std::string_view selectedProjectGuid{};
    editor::ui::ProjectManagerDialogKind pendingModalKind =
        editor::ui::ProjectManagerDialogKind::None;
    const char* searchText = "";
    char* searchBuffer = nullptr;
    std::size_t searchBufferSize = 0;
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
    bool* detailDrawerOpen = nullptr;
};

[[nodiscard]] auto BuildProjectManagerSurfaceViewModel(const ProjectManagerSurfaceAdapterDesc& desc,
                                                       ProjectManagerSurfaceAdapterStorage& storage)
    -> editor::ui::ProjectManagerSurfaceViewModel;

} // namespace duct::editor
