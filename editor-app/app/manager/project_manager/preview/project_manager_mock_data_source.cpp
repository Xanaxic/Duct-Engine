#include "editor-app/app/manager/project_manager/preview/project_manager_mock_data_source.h"

#include "engine/core/error/error_code.h"

#include <utility>

namespace duct::editor {

namespace {

[[nodiscard]] auto MakeDefaultIndex() -> editor_project::EditorProjectIndex {
    using Entry = editor_project::EditorProjectIndexEntry;
    using State = editor_project::EditorProjectIndexEntryState;

    editor_project::EditorProjectIndex index;
    index.entries = {
        Entry{
            .projectId = core::ProjectId{0x8F65773957DB4FC8ULL, 0xB0A846FD018AE5E8ULL},
            .displayName = "Ocean Study",
            .projectFilePath = "preview/projects/ocean-study/ocean-study.ductproj",
            .projectRootPath = "preview/projects/ocean-study",
            .engineVersion = "0.1.0-dev",
            .lastOpenedUnixSeconds = 1751466300ULL,
            .lastSeenUnixSeconds = 1751466300ULL,
            .favorite = true,
            .state = State::Valid,
        },
        Entry{
            .projectId = core::ProjectId{0xA2C4B2DF6D0B4E58ULL, 0x9D7FCD5A25C6A0F1ULL},
            .displayName = "Material Lab",
            .projectFilePath = "preview/projects/material-lab/material-lab.ductproj",
            .projectRootPath = "preview/projects/material-lab",
            .engineVersion = "0.1.0-dev",
            .lastOpenedUnixSeconds = 1751383680ULL,
            .lastSeenUnixSeconds = 1751383680ULL,
            .state = State::Valid,
        },
        Entry{
            .projectId = core::ProjectId{0xB6C51F2A83A24D59ULL, 0xA1D3E8B4C92F6710ULL},
            .displayName = "Ocean Study",
            .projectFilePath = "preview/projects/ocean-study-sample/ocean-study-sample.ductproj",
            .projectRootPath = "preview/projects/ocean-study-sample",
            .engineVersion = "0.1.0-dev",
            .lastOpenedUnixSeconds = 1751212800ULL,
            .lastSeenUnixSeconds = 1751212800ULL,
            .state = State::Valid,
        },
        Entry{
            .projectId = core::ProjectId{0xCF785E1D0B334A76ULL, 0x91EF8234A6BC5D20ULL},
            .displayName = "Archive Prototype",
            .projectFilePath = "preview/projects/archive-prototype/archive-prototype.ductproj",
            .projectRootPath = "preview/projects/archive-prototype",
            .engineVersion = "0.0.9",
            .lastOpenedUnixSeconds = 1749945600ULL,
            .lastSeenUnixSeconds = 1749945600ULL,
            .state = State::Missing,
            .diagnostic = "Preview record marked missing.",
        },
        Entry{
            .projectId = core::ProjectId{0xD35A94C68F1E4B02ULL, 0xB79C24E1F5068A3DULL},
            .displayName = "Corrupt Sample",
            .projectFilePath = "preview/projects/corrupt-sample/corrupt-sample.ductproj",
            .projectRootPath = "preview/projects/corrupt-sample",
            .engineVersion = "0.0.8",
            .lastOpenedUnixSeconds = 1748563200ULL,
            .lastSeenUnixSeconds = 1748563200ULL,
            .state = State::Corrupt,
            .diagnostic = "Preview record marked corrupt.",
        },
    };
    return index;
}

} // namespace

auto ProjectManagerMockDataSource::CreateDefault() -> ProjectManagerMockDataSource {
    ProjectManagerMockDataSource source;
    source.initialIndex_ = MakeDefaultIndex();
    source.index_ = source.initialIndex_;
    return source;
}

auto ProjectManagerMockDataSource::IndexState() const noexcept -> ProjectManagerIndexState {
    return index_.entries.empty() ? ProjectManagerIndexState::ReadyEmpty
                                  : ProjectManagerIndexState::ReadyList;
}

auto ProjectManagerMockDataSource::Index() const noexcept
    -> const editor_project::EditorProjectIndex& {
    return index_;
}

auto ProjectManagerMockDataSource::LastError() const noexcept -> const std::string& {
    return lastError_;
}

auto ProjectManagerMockDataSource::ToggleFavorite(core::ProjectId projectId) -> Result<void> {
    for (auto& entry : index_.entries) {
        if (entry.projectId == projectId) {
            entry.favorite = !entry.favorite;
            lastError_.clear();
            return Result<void>::Ok();
        }
    }
    lastError_ = "Preview project was not found.";
    return Result<void>::Err(ErrorCode::FileNotFound, lastError_);
}

auto ProjectManagerMockDataSource::RemoveRecent(core::ProjectId projectId) -> Result<void> {
    auto removed = editor_project::RemoveProjectIndexEntry(index_, projectId);
    if (removed.IsErr()) {
        lastError_ = std::string(removed.GetMessage());
        return Result<void>::Err(removed.GetError(), lastError_);
    }
    lastError_.clear();
    return Result<void>::Ok();
}

void ProjectManagerMockDataSource::Reset() {
    index_ = initialIndex_;
    lastError_.clear();
}

} // namespace duct::editor
