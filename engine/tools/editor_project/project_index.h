#pragma once

#include "engine/core/error/result.h"
#include "engine/core/identity/project_id.h"

#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

namespace duct::editor_project {

enum class ProjectIndexEntryState : std::uint8_t {
    Valid,
    Missing,
    Corrupt,
};

struct ProjectIndexEntry {
    core::ProjectId projectId = core::ProjectId::Null();
    std::string displayName;
    std::filesystem::path projectFilePath;
    std::filesystem::path projectRootPath;
    std::string engineVersion{};
    std::uint64_t lastOpenedUnixSeconds = 0;
    std::uint64_t lastSeenUnixSeconds = 0;
    bool favorite = false;
    ProjectIndexEntryState state = ProjectIndexEntryState::Valid;
    std::string diagnostic{};
};

struct ProjectIndex {
    static constexpr std::uint32_t kCurrentVersion = 1;

    std::uint32_t version = kCurrentVersion;
    std::vector<ProjectIndexEntry> entries;
};

[[nodiscard]] auto LoadProjectIndex(const std::filesystem::path& path)
    -> Result<ProjectIndex>;
[[nodiscard]] auto SaveProjectIndexAtomic(const ProjectIndex& index,
                                          const std::filesystem::path& path) -> Result<void>;

[[nodiscard]] auto UpsertProjectIndexEntry(ProjectIndex& index, ProjectIndexEntry entry)
    -> Result<void>;
[[nodiscard]] auto RemoveProjectIndexEntry(ProjectIndex& index, core::ProjectId projectId)
    -> Result<void>;
[[nodiscard]] auto SetProjectIndexEntryState(ProjectIndex& index, core::ProjectId projectId,
                                             ProjectIndexEntryState state,
                                             std::string diagnostic) -> Result<void>;
[[nodiscard]] auto MarkProjectIndexEntryMissing(ProjectIndex& index,
                                                core::ProjectId projectId, std::string diagnostic)
    -> Result<void>;

} // namespace duct::editor_project
