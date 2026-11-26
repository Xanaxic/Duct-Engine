#pragma once

#include "engine/core/error/result.h"

#include <cstddef>
#include <filesystem>
#include <limits>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#if defined(DUCT_DEBUG) || defined(DUCT_DEVELOPMENT)
#include <thread>
#endif

namespace duct::io {

/// Describes a single mount point mapping a virtual root to a physical directory.
struct MountDesc {
    std::string virtualRoot;            ///< e.g. "/config", "/assets", "/data"
    std::filesystem::path physicalRoot; ///< e.g. "D:/project/config", "./assets"
    int priority = 0;                   ///< Higher = checked first when resolving paths
};

/// Virtual File System — physical-directory-only implementation.
///
/// Maps virtual paths (e.g. "/config/engine.toml") to physical filesystem paths
/// via mount points. Supports priority-based resolution, path traversal prevention,
/// and backslash normalization.
///
/// Thread safety: single-thread-owned; not internally synchronized.
/// Debug/development builds assert owner-thread access.
///
/// Design decisions:
/// - Multiple mounts may share the same virtualRoot — they are resolved by priority
///   (highest first), then by insertion order (first-mounted wins for same priority).
/// - Same-priority mounts: first-mounted wins (stable, deterministic).
/// - Path traversal ("..") is rejected — resolved path must stay within mount root.
/// - Backslash input is normalized to forward slash internally.
class VFS {
  public:
    VFS()
#if defined(DUCT_DEBUG) || defined(DUCT_DEVELOPMENT)
        : ownerThread_(std::this_thread::get_id())
#endif
    {
    }
    ~VFS() = default;

    VFS(const VFS&) = delete;
    VFS& operator=(const VFS&) = delete;
    VFS(VFS&& other) noexcept
        : mounts_(std::move(other.mounts_)), nextInsertionOrder_(other.nextInsertionOrder_)
#if defined(DUCT_DEBUG) || defined(DUCT_DEVELOPMENT)
          ,
          ownerThread_(std::this_thread::get_id())
#endif
    {
        other.nextInsertionOrder_ = 0;
#if defined(DUCT_DEBUG) || defined(DUCT_DEVELOPMENT)
        other.ownerThread_ = std::this_thread::get_id();
#endif
    }
    VFS& operator=(VFS&& other) noexcept {
        if (this != &other) {
            mounts_ = std::move(other.mounts_);
            nextInsertionOrder_ = other.nextInsertionOrder_;
#if defined(DUCT_DEBUG) || defined(DUCT_DEVELOPMENT)
            ownerThread_ = std::this_thread::get_id();
#endif

            other.nextInsertionOrder_ = 0;
#if defined(DUCT_DEBUG) || defined(DUCT_DEVELOPMENT)
            other.ownerThread_ = std::this_thread::get_id();
#endif
        }
        return *this;
    }

    /// Copy the mount configuration into an independent VFS. Moving the copy to a worker
    /// transfers its ownership; subsequent mount changes do not affect the copy.
    [[nodiscard]] auto Clone() const -> VFS;

    /// Mount a physical directory at a virtual root.
    /// Multiple mounts may share the same virtualRoot; they are resolved by priority.
    /// Returns error if physicalRoot doesn't exist or is not a directory.
    [[nodiscard]] auto Mount(const MountDesc& desc) -> Result<void>;

    /// Remove the first mount matching the given virtual root.
    /// Returns error if no mount with this virtual root exists.
    [[nodiscard]] auto Unmount(std::string_view virtualRoot) -> Result<void>;

    /// Resolve a virtual path to a physical filesystem path.
    /// Checks mounts in priority order (highest first); same priority: first-mounted wins.
    /// Rejects ".." traversal and verifies resolved path stays within mount root.
    [[nodiscard]] auto Resolve(std::string_view virtualPath) const -> Result<std::filesystem::path>;

    /// Resolve the first existing regular file using the same rules as ReadBinary.
    [[nodiscard]] auto ResolveFile(std::string_view virtualPath) const
        -> Result<std::filesystem::path>;

    /// Check whether a virtual path maps to an existing physical file.
    [[nodiscard]] auto Exists(std::string_view virtualPath) const -> bool;

    /// Read entire file contents as a UTF-8 string.
    [[nodiscard]] auto ReadText(std::string_view virtualPath) const -> Result<std::string>;

    /// Read entire file contents as raw bytes; reject sizes above maxBytes before allocation.
    /// Exceeding the limit returns InvalidData without trying a lower-priority mount.
    [[nodiscard]] auto
    ReadBinary(std::string_view virtualPath,
               std::size_t maxBytes = std::numeric_limits<std::size_t>::max()) const
        -> Result<std::vector<std::byte>>;

    /// Number of currently active mount points.
    [[nodiscard]] auto GetMountCount() const noexcept -> std::size_t;

    /// Remove all mount points.
    void Clear();

  private:
    struct MountEntry {
        std::string virtualRoot;            ///< Normalized virtual root (e.g. "/config")
        std::filesystem::path physicalRoot; ///< Absolute physical path
        int priority = 0;                   ///< Higher = checked first
        std::size_t insertionOrder = 0;     ///< For stable same-priority ordering
    };

    std::vector<MountEntry> mounts_;
    std::size_t nextInsertionOrder_ = 0;
#if defined(DUCT_DEBUG) || defined(DUCT_DEVELOPMENT)
    std::thread::id ownerThread_;
#endif

    void CheckOwnerThread() const noexcept;

    /// Find all mount entries that match the given normalized virtual path,
    /// in priority order (highest first, then first-mounted for same priority).
    auto FindMatchingMounts(std::string_view normalizedVirtualPath) const
        -> std::vector<const MountEntry*>;

    /// Normalize a virtual path: backslash to forward slash, ensure leading '/',
    /// remove trailing '/', collapse duplicate slashes.
    static auto NormalizeVirtualPath(std::string_view path) -> std::string;

    /// Check if a resolved physical path escapes the mount's physical root.
    static auto IsPathTraversal(const std::filesystem::path& resolved,
                                const std::filesystem::path& root) -> bool;
};

} // namespace duct::io
