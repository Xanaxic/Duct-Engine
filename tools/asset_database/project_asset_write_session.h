#pragma once

#include "engine/core/error/result.h"

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <functional>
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
    std::filesystem::path relativePath{};
    // Absence removes a file. Empty bytes create an empty file.
    std::optional<std::vector<std::byte>> bytes{};
    // A case-only filename change retains the previous spelling for recovery.
    std::optional<std::filesystem::path> previousPathSpelling{};
    // Empty means the destination must be absent. Otherwise this is the SHA-256
    // of the exact bytes used to prepare the change, never a commit-time observation.
    std::string expectedBeforeHash{};

    ProjectAssetFileUpdate() = default;
    ProjectAssetFileUpdate(std::filesystem::path relativePath,
                           std::optional<std::vector<std::byte>> bytes,
                           std::optional<std::filesystem::path> previousPathSpelling = {},
                           std::string expectedBeforeHash = {})
        : relativePath(std::move(relativePath)), bytes(std::move(bytes)),
          previousPathSpelling(std::move(previousPathSpelling)),
          expectedBeforeHash(std::move(expectedBeforeHash)) {}
};

struct ProjectAssetDirectoryRelocation {
    std::filesystem::path source;
    std::filesystem::path destination;
};

struct ProjectAssetCommitOutcome {
    std::string cleanupDiagnostic;
};

inline constexpr std::size_t kProjectAssetMaxFileCount = 10000;
inline constexpr std::size_t kProjectAssetMaxFileBytes = 512U * 1024U * 1024U;
inline constexpr std::uint64_t kProjectAssetMaxInputBytes = 2ULL * kProjectAssetMaxFileBytes;
inline constexpr std::uint64_t kProjectAssetMaxStagingBytes = 4ULL * kProjectAssetMaxFileBytes;
inline constexpr std::uint64_t kProjectAssetMaxResidentBytes = 4ULL * kProjectAssetMaxFileBytes;

struct ProjectAssetPrepareBudget {
    std::size_t maxFileCount = kProjectAssetMaxFileCount;
    std::size_t maxFileBytes = kProjectAssetMaxFileBytes;
    std::uint64_t maxInputBytes = kProjectAssetMaxInputBytes;
    std::uint64_t maxStagingBytes = kProjectAssetMaxStagingBytes;
    std::uint64_t maxResidentBytes = kProjectAssetMaxResidentBytes;
};

enum class ProjectAssetCommitStage : std::uint8_t {
    JournalPrepared,
    DirectoryRelocated,
    FilePublished,
    CommitMarked,
};

// A project writer holds an OS lock through preparation, publication, and recovery.
// The journal restores an interrupted, uncommitted file set before another writer is admitted.
class ProjectAssetWriteSession final {
  public:
    [[nodiscard]] static auto Begin(const std::filesystem::path& projectRoot)
        -> Result<std::unique_ptr<ProjectAssetWriteSession>>;
    /// Exclusive OS lock only. Does not recover a journal or create staging.
    [[nodiscard]] static auto BeginExclusiveLock(const std::filesystem::path& projectRoot)
        -> Result<std::unique_ptr<ProjectAssetWriteSession>>;
    ~ProjectAssetWriteSession();
    ProjectAssetWriteSession(const ProjectAssetWriteSession&) = delete;
    auto operator=(const ProjectAssetWriteSession&) -> ProjectAssetWriteSession& = delete;

    [[nodiscard]] auto StagingRoot() const noexcept -> const std::filesystem::path&;
    [[nodiscard]] auto CaptureBeforeHash(const std::filesystem::path& relativePath) const
        -> Result<std::string>;
    [[nodiscard]] auto Commit(std::span<const ProjectAssetFileUpdate> updates,
                              const std::atomic_bool& cancelled,
                              std::span<const std::filesystem::path> newDirectories = {},
                              std::optional<ProjectAssetDirectoryRelocation> relocation = {},
                              const std::function<void(ProjectAssetCommitStage, std::size_t)>&
                                  observe = {})
        -> Result<ProjectAssetCommitOutcome>;

  private:
    struct Impl;
    explicit ProjectAssetWriteSession(std::unique_ptr<Impl> impl);
    std::unique_ptr<Impl> impl_;
};

// Absent optional: no journal. Present: locators referenced by an uncommitted journal.
[[nodiscard]] auto CollectUncommittedTransactionLocators(const std::filesystem::path& projectRoot)
    -> Result<std::optional<std::vector<std::string>>>;

} // namespace duct::asset_database
