#pragma once

#include "engine/core/error/result.h"
#include "engine/core/identity/project_id.h"

#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

namespace duct::editor_project {

enum class EditorProjectIndexEntryState : std::uint8_t {
    Valid,
    Missing,
    Corrupt,
};

struct EditorProjectIndexEntry {
    core::ProjectId projectId = core::ProjectId::Null();
    std::string displayName;
    std::filesystem::path projectFilePath;
    std::filesystem::path projectRootPath;
    std::string engineVersion{};
    std::uint64_t lastOpenedUnixSeconds = 0;
    std::uint64_t lastSeenUnixSeconds = 0;
    bool favorite = false;
    EditorProjectIndexEntryState state = EditorProjectIndexEntryState::Valid;
    std::string diagnostic{};
};

struct EditorProjectIndex {
    static constexpr std::uint32_t kCurrentVersion = 1;

    std::uint32_t version = kCurrentVersion;
    std::vector<EditorProjectIndexEntry> entries;
};

[[nodiscard]] auto LoadProjectIndex(const std::filesystem::path& path)
    -> Result<EditorProjectIndex>;
[[nodiscard]] auto SaveProjectIndexAtomic(const EditorProjectIndex& index,
                                          const std::filesystem::path& path) -> Result<void>;

[[nodiscard]] auto UpsertProjectIndexEntry(EditorProjectIndex& index, EditorProjectIndexEntry entry)
    -> Result<void>;
[[nodiscard]] auto RemoveProjectIndexEntry(EditorProjectIndex& index, core::ProjectId projectId)
    -> Result<void>;
[[nodiscard]] auto SetProjectIndexEntryState(EditorProjectIndex& index, core::ProjectId projectId,
                                             EditorProjectIndexEntryState state,
                                             std::string diagnostic) -> Result<void>;
[[nodiscard]] auto MarkProjectIndexEntryMissing(EditorProjectIndex& index,
                                                core::ProjectId projectId, std::string diagnostic)
    -> Result<void>;

} // namespace duct::editor_project
