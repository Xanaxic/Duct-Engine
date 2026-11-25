#pragma once

#include "engine/core/error/result.h"
#include "engine/core/hash/sha256.h"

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
class ReadSession final {
  public:
    [[nodiscard]] static auto Begin(const std::filesystem::path& projectRoot)
        -> Result<std::unique_ptr<ReadSession>>;
    ~ReadSession();
    ReadSession(const ReadSession&) = delete;
    auto operator=(const ReadSession&) -> ReadSession& = delete;
    [[nodiscard]] auto ValidatePublication() const -> Result<void>;

  private:
    struct Impl;
    explicit ReadSession(std::unique_ptr<Impl> impl);
    std::unique_ptr<Impl> impl_;
};

struct FileUpdate {
    struct StagedFile {
        std::filesystem::path path;
        std::uint64_t size = 0;
        core::Sha256Digest digest{};
    };

    std::filesystem::path relativePath{};
    // Absence of either payload removes a file. Empty bytes create an empty file.
    std::shared_ptr<const std::vector<std::byte>> bytes{};
    std::optional<StagedFile> staged{};
    // A case-only filename change retains the previous spelling for recovery.
    std::optional<std::filesystem::path> previousPathSpelling{};
    // Empty means the destination must be absent. Otherwise this is the SHA-256
    // of the exact bytes used to prepare the change, never a commit-time observation.
    std::string expectedBeforeHash{};

    FileUpdate() = default;
    FileUpdate(std::filesystem::path relativePath, std::optional<std::vector<std::byte>> bytes,
               std::optional<std::filesystem::path> previousPathSpelling = {},
               std::string expectedBeforeHash = {})
        : relativePath(std::move(relativePath)),
          bytes(bytes ? std::make_shared<const std::vector<std::byte>>(std::move(*bytes))
                      : nullptr),
          previousPathSpelling(std::move(previousPathSpelling)),
          expectedBeforeHash(std::move(expectedBeforeHash)) {}

    [[nodiscard]] auto WritesFile() const noexcept -> bool { return bytes || staged.has_value(); }

    [[nodiscard]] static auto FromBytes(std::filesystem::path relative,
                                        std::shared_ptr<const std::vector<std::byte>> payload)
        -> FileUpdate {
        FileUpdate update;
        update.relativePath = std::move(relative);
        update.bytes = std::move(payload);
        return update;
    }
    // Only files prepared within the active write session can be published this way.
    [[nodiscard]] static auto FromStaging(std::filesystem::path relative, StagedFile file,
                                          std::optional<std::filesystem::path> previous = {},
                                          std::string expectedBefore = {}) -> FileUpdate {
        FileUpdate update;
        update.relativePath = std::move(relative);
        update.staged = std::move(file);
        update.previousPathSpelling = std::move(previous);
        update.expectedBeforeHash = std::move(expectedBefore);
        return update;
    }
};

struct DirectoryRelocation {
    std::filesystem::path source;
    std::filesystem::path destination;
};

struct CommitOutcome {
    std::string cleanupDiagnostic;
};

inline constexpr std::size_t kMaxFileCount = 10000;
inline constexpr std::size_t kMaxFileBytes = 512U * 1024U * 1024U;
inline constexpr std::uint64_t kMaxInputBytes = 2ULL * kMaxFileBytes;
inline constexpr std::uint64_t kMaxStagingBytes = 4ULL * kMaxFileBytes;
inline constexpr std::uint64_t kMaxResidentBytes = 4ULL * kMaxFileBytes;

struct PrepareBudget {
    std::size_t maxFileCount = kMaxFileCount;
    std::size_t maxFileBytes = kMaxFileBytes;
    std::uint64_t maxInputBytes = kMaxInputBytes;
    std::uint64_t maxStagingBytes = kMaxStagingBytes;
    std::uint64_t maxResidentBytes = kMaxResidentBytes;
};

enum class CommitStage : std::uint8_t {
    JournalPrepared,
    DirectoryRelocated,
    FilePublished,
    CommitMarked,
};

// A project writer holds an OS lock through preparation, publication, and recovery.
// The journal restores an interrupted, uncommitted file set before another writer is admitted.
class WriteSession final {
  public:
    // The default project budget is unchanged. Offline producers may explicitly admit larger
    // files; recovery uses the journal's captured sizes, not the next writer's budget.
    [[nodiscard]] static auto Begin(const std::filesystem::path& projectRoot,
                                    std::uint64_t maxFileBytes = kMaxFileBytes,
                                    std::uint64_t maxTransactionBytes = 0)
        -> Result<std::unique_ptr<WriteSession>>;
    /// Exclusive OS lock only. Does not recover a journal or create staging.
    [[nodiscard]] static auto BeginExclusiveLock(const std::filesystem::path& projectRoot)
        -> Result<std::unique_ptr<WriteSession>>;
    ~WriteSession();
    WriteSession(const WriteSession&) = delete;
    auto operator=(const WriteSession&) -> WriteSession& = delete;

    [[nodiscard]] auto StagingRoot() const noexcept -> const std::filesystem::path&;
    [[nodiscard]] auto CaptureBeforeHash(const std::filesystem::path& relativePath) const
        -> Result<std::string>;
    [[nodiscard]] auto Commit(std::span<const FileUpdate> updates,
                              const std::atomic_bool& cancelled,
                              std::span<const std::filesystem::path> newDirectories = {},
                              std::optional<DirectoryRelocation> relocation = {},
                              const std::function<void(CommitStage, std::size_t)>& observe = {})
        -> Result<CommitOutcome>;

  private:
    struct Impl;
    explicit WriteSession(std::unique_ptr<Impl> impl);
    std::unique_ptr<Impl> impl_;
};

// Absent optional: no journal. Present: locators referenced by an uncommitted journal.
[[nodiscard]] auto CollectUncommittedTransactionLocators(const std::filesystem::path& projectRoot)
    -> Result<std::optional<std::vector<std::string>>>;

} // namespace duct::asset_database
