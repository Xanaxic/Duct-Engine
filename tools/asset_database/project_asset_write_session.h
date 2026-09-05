#pragma once

#include "engine/core/error/result.h"

#include <atomic>
#include <cstddef>
#include <filesystem>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace duct::asset_database {

// Queries acquire an existing shared OS lock without creating any project files.
class ProjectAssetReadSession final {
  public:
    [[nodiscard]] static auto Begin(const std::filesystem::path& projectRoot)
        -> Result<std::unique_ptr<ProjectAssetReadSession>>;
    ~ProjectAssetReadSession();
    ProjectAssetReadSession(const ProjectAssetReadSession&) = delete;
    auto operator=(const ProjectAssetReadSession&) -> ProjectAssetReadSession& = delete;
    [[nodiscard]] auto ValidatePublication() const -> Result<void>;

  private:
    struct Impl;
    explicit ProjectAssetReadSession(std::unique_ptr<Impl> impl);
    std::unique_ptr<Impl> impl_;
};

struct ProjectAssetFileUpdate {
    std::filesystem::path relativePath;
    // Absence removes a file. Empty bytes create an empty file.
    std::optional<std::vector<std::byte>> bytes;
    // A case-only filename change retains the previous spelling for recovery.
    std::optional<std::filesystem::path> previousPathSpelling;
};

struct ProjectAssetCommitOutcome {
    std::string cleanupDiagnostic;
};

// A project writer holds an OS lock through preparation, publication, and recovery.
// The journal restores an interrupted, uncommitted file set before another writer is admitted.
class ProjectAssetWriteSession final {
  public:
    [[nodiscard]] static auto Begin(const std::filesystem::path& projectRoot)
        -> Result<std::unique_ptr<ProjectAssetWriteSession>>;
    ~ProjectAssetWriteSession();
    ProjectAssetWriteSession(const ProjectAssetWriteSession&) = delete;
    auto operator=(const ProjectAssetWriteSession&) -> ProjectAssetWriteSession& = delete;

    [[nodiscard]] auto StagingRoot() const noexcept -> const std::filesystem::path&;
    [[nodiscard]] auto Commit(std::span<const ProjectAssetFileUpdate> updates,
                              const std::atomic_bool& cancelled,
                              std::span<const std::filesystem::path> newDirectories = {})
        -> Result<ProjectAssetCommitOutcome>;

  private:
    struct Impl;
    explicit ProjectAssetWriteSession(std::unique_ptr<Impl> impl);
    std::unique_ptr<Impl> impl_;
};

} // namespace duct::asset_database
