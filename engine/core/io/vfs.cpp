#include "engine/core/io/vfs.h"

#include "engine/core/error/assert.h"
#include "engine/core/log/log.h"

#include <algorithm>
#include <cstdint>
#include <fstream>
#include <limits>
#include <system_error>

namespace duct::io {

auto VFS::Clone() const -> VFS {
    CheckOwnerThread();
    VFS copy;
    copy.mounts_ = mounts_;
    copy.nextInsertionOrder_ = nextInsertionOrder_;
    return copy;
}

namespace {

static const log::Category kLogCat{"VFS", log::Level::Verbose};

/// Replace all backslashes with forward slashes.
void ToForwardSlash(std::string& path) {
    std::replace(path.begin(), path.end(), '\\', '/');
}

/// Collapse duplicate forward slashes into a single slash.
void CollapseDuplicateSlashes(std::string& path) {
    auto out = path.begin();
    auto in = path.begin();
    bool prevSlash = false;
    while (in != path.end()) {
        if (*in == '/') {
            if (!prevSlash) {
                *out++ = *in;
            }
            prevSlash = true;
        } else {
            *out++ = *in;
            prevSlash = false;
        }
        ++in;
    }
    path.erase(out, path.end());
}

[[nodiscard]] auto IsPermissionError(const std::error_code& ec) -> bool {
    return ec.default_error_condition() == std::make_error_condition(std::errc::permission_denied);
}

[[nodiscard]] auto IsNotFoundError(const std::error_code& ec) -> bool {
    return ec.default_error_condition() ==
           std::make_error_condition(std::errc::no_such_file_or_directory);
}

[[nodiscard]] auto IsNotDirectoryError(const std::error_code& ec) -> bool {
    return ec.default_error_condition() == std::make_error_condition(std::errc::not_a_directory);
}

[[nodiscard]] auto RequiresCandidateAbsenceValidation(const std::error_code& ec) -> bool {
    return IsNotFoundError(ec) || IsNotDirectoryError(ec);
}

[[nodiscard]] auto MetadataErrorCode(const std::error_code& ec) -> ErrorCode {
    return IsPermissionError(ec) ? ErrorCode::PermissionDenied : ErrorCode::InvalidPath;
}

[[nodiscard]] auto RelativePartForMount(std::string_view normalizedVirtualPath,
                                        std::string_view normalizedVirtualRoot) -> std::string {
    std::string relativePart =
        std::string(normalizedVirtualPath.substr(normalizedVirtualRoot.size()));
    while (!relativePart.empty() && relativePart.front() == '/') {
        relativePart.erase(relativePart.begin());
    }
    return relativePart;
}

[[nodiscard]] auto ContainsTraversalSegment(std::string_view normalizedPath) -> bool {
    // Virtual paths stay UTF-8 text split on '/'; never round-trip them through
    // std::filesystem::path, whose narrow constructor is code-page dependent.
    std::size_t begin = 0;
    while (begin < normalizedPath.size()) {
        const std::size_t end = normalizedPath.find('/', begin);
        const std::string_view segment = normalizedPath.substr(
            begin, end == std::string_view::npos ? std::string_view::npos : end - begin);
        if (segment == "..") {
            return true;
        }
        if (end == std::string_view::npos) {
            break;
        }
        begin = end + 1;
    }
    return false;
}

[[nodiscard]] auto PathEscapesRoot(const std::filesystem::path& resolved,
                                   const std::filesystem::path& root) -> bool {
    // Use lexically_relative to check containment.
    // If resolved is inside root, lexically_relative will not start with ".."
    auto relative = resolved.lexically_relative(root);
    auto relativeStr = relative.string();

    // If the relative path starts with "..", it escapes the root
    if (relativeStr.size() >= 2 && relativeStr[0] == '.' && relativeStr[1] == '.') {
        return true;
    }

    // On Windows, check if the drive letters differ.
    // lexically_relative returns the full path if roots differ.
    if (!relativeStr.empty() && relativeStr.find(':') != std::string::npos &&
        relativeStr.find(':') < 3) {
        // Contains a drive letter early — likely different root.
        return true;
    }

    return false;
}

[[nodiscard]] auto ValidateNotFoundCandidateFallback(const std::filesystem::path& root,
                                                     std::string_view relativePart,
                                                     const std::filesystem::path& physicalPath)
    -> Result<void> {
    std::filesystem::path cursor = root;
    const std::filesystem::path relativePath{std::string(relativePart)};
    for (auto it = relativePath.begin(); it != relativePath.end(); ++it) {
        const auto& component = *it;
        if (component.empty() || component == ".") {
            continue;
        }

        auto nextIt = it;
        ++nextIt;
        const bool hasRemainingComponents = nextIt != relativePath.end();

        cursor /= component;

        std::error_code ec;
        auto linkStatus = std::filesystem::symlink_status(cursor, ec);
        if (ec) {
            if (IsNotFoundError(ec)) {
                return Result<void>::Ok();
            }
            return Result<void>::Err(MetadataErrorCode(ec),
                                     "Failed to query VFS candidate link path '" + cursor.string() +
                                         "': " + ec.message(),
                                     duct::ErrorSubsystem::IO);
        }

        auto componentStatus = linkStatus;
        if (std::filesystem::is_symlink(linkStatus)) {
            const auto resolvedLink = std::filesystem::weakly_canonical(cursor, ec);
            if (ec) {
                if (IsNotFoundError(ec)) {
                    return Result<void>::Err(ErrorCode::InvalidPath,
                                             "VFS read candidate contains a dangling symlink: '" +
                                                 cursor.string() + "'",
                                             duct::ErrorSubsystem::IO);
                }
                return Result<void>::Err(MetadataErrorCode(ec),
                                         "Failed to resolve VFS candidate symlink '" +
                                             cursor.string() + "': " + ec.message(),
                                         duct::ErrorSubsystem::IO);
            }

            componentStatus = std::filesystem::status(resolvedLink, ec);
            if (ec) {
                if (IsNotFoundError(ec)) {
                    return Result<void>::Err(ErrorCode::InvalidPath,
                                             "VFS read candidate contains a dangling symlink: '" +
                                                 cursor.string() + "'",
                                             duct::ErrorSubsystem::IO);
                }
                return Result<void>::Err(MetadataErrorCode(ec),
                                         "Failed to query VFS candidate symlink target '" +
                                             cursor.string() + "': " + ec.message(),
                                         duct::ErrorSubsystem::IO);
            }
            if (!std::filesystem::exists(componentStatus)) {
                return Result<void>::Err(ErrorCode::InvalidPath,
                                         "VFS read candidate contains a dangling symlink: '" +
                                             cursor.string() + "'",
                                         duct::ErrorSubsystem::IO);
            }

            if (PathEscapesRoot(resolvedLink, root)) {
                return Result<void>::Err(ErrorCode::InvalidPath,
                                         "VFS read candidate symlink escapes mount root: '" +
                                             cursor.string() + "'",
                                         duct::ErrorSubsystem::IO);
            }
        }

        if (!std::filesystem::exists(componentStatus)) {
            return Result<void>::Ok();
        }
        if (hasRemainingComponents && !std::filesystem::is_directory(componentStatus)) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "VFS read candidate intermediate path is not a directory: '" +
                                         cursor.string() + "'",
                                     duct::ErrorSubsystem::IO);
        }
    }

    return Result<void>::Err(ErrorCode::InvalidPath,
                             "Failed to resolve existing VFS read candidate: '" +
                                 physicalPath.string() + "'",
                             duct::ErrorSubsystem::IO);
}

[[nodiscard]] auto ResolveExistingRegularFileCandidate(const std::filesystem::path& root,
                                                       std::string_view relativePart,
                                                       const std::filesystem::path& physicalPath)
    -> Result<std::filesystem::path> {
    std::error_code ec;
    auto resolved = std::filesystem::weakly_canonical(physicalPath, ec);
    if (ec) {
        if (RequiresCandidateAbsenceValidation(ec)) {
            auto fallbackValidation =
                ValidateNotFoundCandidateFallback(root, relativePart, physicalPath);
            if (fallbackValidation.IsErr()) {
                return Result<std::filesystem::path>::Err(
                    std::move(fallbackValidation).TakeError());
            }
            return Result<std::filesystem::path>::Err(ErrorCode::FileNotFound,
                                                      "VFS read candidate does not exist: '" +
                                                          physicalPath.string() + "'",
                                                      duct::ErrorSubsystem::IO);
        }
        return Result<std::filesystem::path>::Err(MetadataErrorCode(ec),
                                                  "Failed to resolve candidate path '" +
                                                      physicalPath.string() + "': " + ec.message(),
                                                  duct::ErrorSubsystem::IO);
    }

    if (PathEscapesRoot(resolved, root)) {
        return Result<std::filesystem::path>::Err(
            ErrorCode::InvalidPath, "Resolved path escapes mount root: '" + resolved.string() + "'",
            duct::ErrorSubsystem::IO);
    }

    const auto status = std::filesystem::status(resolved, ec);
    if (ec) {
        if (RequiresCandidateAbsenceValidation(ec)) {
            auto fallbackValidation =
                ValidateNotFoundCandidateFallback(root, relativePart, physicalPath);
            if (fallbackValidation.IsErr()) {
                return Result<std::filesystem::path>::Err(
                    std::move(fallbackValidation).TakeError());
            }
            return Result<std::filesystem::path>::Err(ErrorCode::FileNotFound,
                                                      "VFS read candidate does not exist: '" +
                                                          physicalPath.string() + "'",
                                                      duct::ErrorSubsystem::IO);
        }
        return Result<std::filesystem::path>::Err(MetadataErrorCode(ec),
                                                  "Failed to query candidate path '" +
                                                      resolved.string() + "': " + ec.message(),
                                                  duct::ErrorSubsystem::IO);
    }
    if (!std::filesystem::exists(status)) {
        auto fallbackValidation =
            ValidateNotFoundCandidateFallback(root, relativePart, physicalPath);
        if (fallbackValidation.IsErr()) {
            return Result<std::filesystem::path>::Err(std::move(fallbackValidation).TakeError());
        }
        return Result<std::filesystem::path>::Err(ErrorCode::FileNotFound,
                                                  "VFS read candidate does not exist: '" +
                                                      physicalPath.string() + "'",
                                                  duct::ErrorSubsystem::IO);
    }
    if (!std::filesystem::is_regular_file(status)) {
        return Result<std::filesystem::path>::Err(ErrorCode::InvalidData,
                                                  "VFS read candidate is not a regular file: '" +
                                                      resolved.string() + "'",
                                                  duct::ErrorSubsystem::IO);
    }

    return Result<std::filesystem::path>::Ok(std::move(resolved));
}

} // anonymous namespace

// ---------------------------------------------------------------------------
// VFS public API
// ---------------------------------------------------------------------------

auto VFS::Mount(const MountDesc& desc) -> Result<void> {
    CheckOwnerThread();

    // Validate virtual root
    if (desc.virtualRoot.empty()) {
        return Result<void>::Err(ErrorCode::InvalidPath, "Virtual root must not be empty",
                                 duct::ErrorSubsystem::IO);
    }

    // Validate physical root
    if (desc.physicalRoot.empty()) {
        return Result<void>::Err(ErrorCode::InvalidPath, "Physical root must not be empty",
                                 duct::ErrorSubsystem::IO);
    }

    // Normalize virtual root
    std::string normalizedVirtual = NormalizeVirtualPath(desc.virtualRoot);

    // Resolve physical root to absolute path
    std::filesystem::path absPhysical;
    std::error_code ec;
    absPhysical = std::filesystem::weakly_canonical(desc.physicalRoot, ec);
    if (ec) {
        // weakly_canonical may fail if path doesn't exist at all — still allow
        // mounting a non-existent directory (it may be created later), but log.
        absPhysical = std::filesystem::absolute(desc.physicalRoot, ec);
        if (ec) {
            return Result<void>::Err(ErrorCode::InvalidPath,
                                     "Cannot resolve physical root: " + desc.physicalRoot.string(),
                                     duct::ErrorSubsystem::IO);
        }
    }

    // Verify physical root exists as a directory
    if (!std::filesystem::exists(absPhysical, ec) ||
        !std::filesystem::is_directory(absPhysical, ec)) {
        return Result<void>::Err(ErrorCode::InvalidPath,
                                 "Physical root does not exist or is not a directory: " +
                                     absPhysical.string(),
                                 duct::ErrorSubsystem::IO);
    }

    MountEntry entry;
    entry.virtualRoot = std::move(normalizedVirtual);
    entry.physicalRoot = std::move(absPhysical);
    entry.priority = desc.priority;
    entry.insertionOrder = nextInsertionOrder_++;

    mounts_.push_back(std::move(entry));

    DUCT_LOG_INFO(kLogCat, "Mounted '%s' -> '%s' (priority=%d)", mounts_.back().virtualRoot.c_str(),
                  desc.physicalRoot.string().c_str(), desc.priority);

    // Sort: highest priority first; same priority → lower insertion order first
    std::stable_sort(mounts_.begin(), mounts_.end(), [](const MountEntry& a, const MountEntry& b) {
        if (a.priority != b.priority) {
            return a.priority > b.priority;
        }
        return a.insertionOrder < b.insertionOrder;
    });

    return Result<void>::Ok();
}

auto VFS::Unmount(std::string_view virtualRoot) -> Result<void> {
    CheckOwnerThread();

    std::string normalizedVirtual = NormalizeVirtualPath(virtualRoot);

    auto it =
        std::find_if(mounts_.begin(), mounts_.end(), [&normalizedVirtual](const MountEntry& entry) {
            return entry.virtualRoot == normalizedVirtual;
        });

    if (it == mounts_.end()) {
        return Result<void>::Err(ErrorCode::FileNotFound,
                                 "Virtual root '" + normalizedVirtual + "' is not mounted",
                                 duct::ErrorSubsystem::IO);
    }

    DUCT_LOG_INFO(kLogCat, "Unmounting '%s'", it->virtualRoot.c_str());
    mounts_.erase(it);
    return Result<void>::Ok();
}

auto VFS::Resolve(std::string_view virtualPath) const -> Result<std::filesystem::path> {
    CheckOwnerThread();

    if (virtualPath.empty()) {
        return Result<std::filesystem::path>::Err(
            ErrorCode::InvalidPath, "Virtual path must not be empty", duct::ErrorSubsystem::IO);
    }

    std::string normalized = NormalizeVirtualPath(virtualPath);

    // Reject ".." path traversal at the string level before filesystem resolution
    if (ContainsTraversalSegment(normalized)) {
        return Result<std::filesystem::path>::Err(
            ErrorCode::InvalidPath, "Path traversal rejected: '" + std::string(virtualPath) + "'",
            duct::ErrorSubsystem::IO);
    }

    // Find all matching mounts
    auto matchingMounts = FindMatchingMounts(normalized);
    if (matchingMounts.empty()) {
        return Result<std::filesystem::path>::Err(ErrorCode::FileNotFound,
                                                  "No mount found for virtual path: '" +
                                                      std::string(virtualPath) + "'",
                                                  duct::ErrorSubsystem::IO);
    }

    // Return the first (highest priority) resolved path
    const MountEntry* mount = matchingMounts[0];

    // Compute the relative portion after the virtual root
    std::string relativePart = normalized.substr(mount->virtualRoot.size());

    // Remove leading slash from relative part
    while (!relativePart.empty() && relativePart.front() == '/') {
        relativePart.erase(relativePart.begin());
    }

    // Build the physical path
    std::filesystem::path physicalPath = mount->physicalRoot / relativePart;

    // Canonicalize to resolve any remaining "." or symlinks
    std::error_code ec;
    std::filesystem::path resolved = std::filesystem::weakly_canonical(physicalPath, ec);
    if (ec) {
        // If weakly_canonical fails (e.g., path doesn't exist yet), use the
        // non-canonical form but still check traversal
        resolved = physicalPath;
    }

    // Verify the resolved path stays within the mount's physical root
    if (IsPathTraversal(resolved, mount->physicalRoot)) {
        return Result<std::filesystem::path>::Err(
            ErrorCode::InvalidPath, "Resolved path escapes mount root: '" + resolved.string() + "'",
            duct::ErrorSubsystem::IO);
    }

    return Result<std::filesystem::path>::Ok(std::move(resolved));
}

auto VFS::Exists(std::string_view virtualPath) const -> bool {
    CheckOwnerThread();

    std::string normalized = NormalizeVirtualPath(virtualPath);

    // Reject ".." path traversal
    if (ContainsTraversalSegment(normalized)) {
        return false;
    }

    auto matchingMounts = FindMatchingMounts(normalized);
    if (matchingMounts.empty()) {
        return false;
    }

    // Try each matching mount in priority order
    for (const auto* mount : matchingMounts) {
        std::string relativePart = normalized.substr(mount->virtualRoot.size());
        while (!relativePart.empty() && relativePart.front() == '/') {
            relativePart.erase(relativePart.begin());
        }

        const std::filesystem::path physicalPath = mount->physicalRoot / relativePart;
        auto candidate =
            ResolveExistingRegularFileCandidate(mount->physicalRoot, relativePart, physicalPath);
        if (candidate.IsOk()) {
            return true;
        }
        if (candidate.GetError().Code() == ErrorCode::FileNotFound) {
            continue;
        }
        return false;
    }

    return false;
}

auto VFS::ReadText(std::string_view virtualPath) const -> Result<std::string> {
    CheckOwnerThread();

    std::string normalized = NormalizeVirtualPath(virtualPath);

    if (ContainsTraversalSegment(normalized)) {
        return Result<std::string>::Err(
            ErrorCode::InvalidPath, "Path traversal rejected: '" + std::string(virtualPath) + "'",
            duct::ErrorSubsystem::IO);
    }

    auto matchingMounts = FindMatchingMounts(normalized);
    if (matchingMounts.empty()) {
        return Result<std::string>::Err(ErrorCode::FileNotFound,
                                        "No mount found for virtual path: '" +
                                            std::string(virtualPath) + "'",
                                        duct::ErrorSubsystem::IO);
    }

    // Try each matching mount in priority order
    for (const auto* mount : matchingMounts) {
        const std::string relativePart = RelativePartForMount(normalized, mount->virtualRoot);
        const std::filesystem::path physicalPath = mount->physicalRoot / relativePart;

        std::error_code ec;
        auto resolved = std::filesystem::weakly_canonical(physicalPath, ec);
        if (ec) {
            if (RequiresCandidateAbsenceValidation(ec)) {
                auto fallbackValidation = ValidateNotFoundCandidateFallback(
                    mount->physicalRoot, relativePart, physicalPath);
                if (fallbackValidation.IsErr()) {
                    return Result<std::string>::Err(std::move(fallbackValidation).TakeError());
                }
                resolved = physicalPath.lexically_normal();
                if (IsPathTraversal(resolved, mount->physicalRoot)) {
                    return Result<std::string>::Err(ErrorCode::InvalidPath,
                                                    "Resolved path escapes mount root: '" +
                                                        resolved.string() + "'",
                                                    duct::ErrorSubsystem::IO);
                }
                continue;
            }
            return Result<std::string>::Err(MetadataErrorCode(ec),
                                            "Failed to resolve candidate path '" +
                                                physicalPath.string() + "': " + ec.message(),
                                            duct::ErrorSubsystem::IO);
        }

        if (IsPathTraversal(resolved, mount->physicalRoot)) {
            return Result<std::string>::Err(ErrorCode::InvalidPath,
                                            "Resolved path escapes mount root: '" +
                                                resolved.string() + "'",
                                            duct::ErrorSubsystem::IO);
        }

        const auto status = std::filesystem::status(resolved, ec);
        if (ec) {
            if (RequiresCandidateAbsenceValidation(ec)) {
                auto fallbackValidation = ValidateNotFoundCandidateFallback(
                    mount->physicalRoot, relativePart, physicalPath);
                if (fallbackValidation.IsErr()) {
                    return Result<std::string>::Err(std::move(fallbackValidation).TakeError());
                }
                continue;
            }
            return Result<std::string>::Err(MetadataErrorCode(ec),
                                            "Failed to query candidate path '" + resolved.string() +
                                                "': " + ec.message(),
                                            duct::ErrorSubsystem::IO);
        }
        if (!std::filesystem::exists(status)) {
            auto fallbackValidation =
                ValidateNotFoundCandidateFallback(mount->physicalRoot, relativePart, physicalPath);
            if (fallbackValidation.IsErr()) {
                return Result<std::string>::Err(std::move(fallbackValidation).TakeError());
            }
            continue;
        }
        if (!std::filesystem::is_regular_file(status)) {
            return Result<std::string>::Err(ErrorCode::InvalidData,
                                            "VFS read candidate is not a regular file: '" +
                                                resolved.string() + "'",
                                            duct::ErrorSubsystem::IO);
        }

        std::ifstream stream(resolved, std::ios::in | std::ios::binary);
        if (!stream.is_open()) {
            return Result<std::string>::Err(ErrorCode::PermissionDenied,
                                            "Failed to open existing VFS file: '" +
                                                resolved.string() + "'",
                                            duct::ErrorSubsystem::IO);
        }

        std::string content;
        stream.seekg(0, std::ios::end);
        const auto size = stream.tellg();
        if (size < 0) {
            return Result<std::string>::Err(ErrorCode::FileCorrupted,
                                            "Failed to determine VFS file size: '" +
                                                resolved.string() + "'",
                                            duct::ErrorSubsystem::IO);
        }
        if (size > std::numeric_limits<std::streamsize>::max()) {
            return Result<std::string>::Err(ErrorCode::FileCorrupted,
                                            "VFS file is too large to read in one operation: '" +
                                                resolved.string() + "'",
                                            duct::ErrorSubsystem::IO);
        }
        content.resize(static_cast<std::size_t>(size));
        stream.seekg(0, std::ios::beg);
        const auto expectedSize = static_cast<std::streamsize>(size);
        stream.read(content.data(), expectedSize);

        if (stream.gcount() != expectedSize || (!stream && !stream.eof())) {
            return Result<std::string>::Err(ErrorCode::FileCorrupted,
                                            "Failed to read complete VFS file: '" +
                                                resolved.string() + "'",
                                            duct::ErrorSubsystem::IO);
        }

        return Result<std::string>::Ok(std::move(content));
    }

    return Result<std::string>::Err(ErrorCode::FileNotFound,
                                    "File not found in any matching mount: '" +
                                        std::string(virtualPath) + "'",
                                    duct::ErrorSubsystem::IO);
}

auto VFS::ResolveFile(std::string_view virtualPath) const -> Result<std::filesystem::path> {
    CheckOwnerThread();

    std::string normalized = NormalizeVirtualPath(virtualPath);

    if (ContainsTraversalSegment(normalized)) {
        return Result<std::filesystem::path>::Err(
            ErrorCode::InvalidPath, "Path traversal rejected: '" + std::string(virtualPath) + "'",
            duct::ErrorSubsystem::IO);
    }

    auto matchingMounts = FindMatchingMounts(normalized);
    if (matchingMounts.empty()) {
        return Result<std::filesystem::path>::Err(ErrorCode::FileNotFound,
                                                  "No mount found for virtual path: '" +
                                                      std::string(virtualPath) + "'",
                                                  duct::ErrorSubsystem::IO);
    }

    // Try each matching mount in priority order
    for (const auto* mount : matchingMounts) {
        const std::string relativePart = RelativePartForMount(normalized, mount->virtualRoot);
        const std::filesystem::path physicalPath = mount->physicalRoot / relativePart;

        std::error_code ec;
        auto resolved = std::filesystem::weakly_canonical(physicalPath, ec);
        if (ec) {
            if (RequiresCandidateAbsenceValidation(ec)) {
                auto fallbackValidation = ValidateNotFoundCandidateFallback(
                    mount->physicalRoot, relativePart, physicalPath);
                if (fallbackValidation.IsErr()) {
                    return Result<std::filesystem::path>::Err(
                        std::move(fallbackValidation).TakeError());
                }
                resolved = physicalPath.lexically_normal();
                if (IsPathTraversal(resolved, mount->physicalRoot)) {
                    return Result<std::filesystem::path>::Err(
                        ErrorCode::InvalidPath,
                        "Resolved path escapes mount root: '" + resolved.string() + "'",
                        duct::ErrorSubsystem::IO);
                }
                continue;
            }
            return Result<std::filesystem::path>::Err(
                MetadataErrorCode(ec),
                "Failed to resolve candidate path '" + physicalPath.string() + "': " + ec.message(),
                duct::ErrorSubsystem::IO);
        }

        if (IsPathTraversal(resolved, mount->physicalRoot)) {
            return Result<std::filesystem::path>::Err(ErrorCode::InvalidPath,
                                                      "Resolved path escapes mount root: '" +
                                                          resolved.string() + "'",
                                                      duct::ErrorSubsystem::IO);
        }

        const auto status = std::filesystem::status(resolved, ec);
        if (ec) {
            if (RequiresCandidateAbsenceValidation(ec)) {
                auto fallbackValidation = ValidateNotFoundCandidateFallback(
                    mount->physicalRoot, relativePart, physicalPath);
                if (fallbackValidation.IsErr()) {
                    return Result<std::filesystem::path>::Err(
                        std::move(fallbackValidation).TakeError());
                }
                continue;
            }
            return Result<std::filesystem::path>::Err(MetadataErrorCode(ec),
                                                      "Failed to query candidate path '" +
                                                          resolved.string() + "': " + ec.message(),
                                                      duct::ErrorSubsystem::IO);
        }
        if (!std::filesystem::exists(status)) {
            auto fallbackValidation =
                ValidateNotFoundCandidateFallback(mount->physicalRoot, relativePart, physicalPath);
            if (fallbackValidation.IsErr()) {
                return Result<std::filesystem::path>::Err(
                    std::move(fallbackValidation).TakeError());
            }
            continue;
        }
        if (!std::filesystem::is_regular_file(status)) {
            return Result<std::filesystem::path>::Err(
                ErrorCode::InvalidData,
                "VFS read candidate is not a regular file: '" + resolved.string() + "'",
                duct::ErrorSubsystem::IO);
        }

        return Result<std::filesystem::path>::Ok(std::move(resolved));
    }

    return Result<std::filesystem::path>::Err(ErrorCode::FileNotFound,
                                              "File not found in any matching mount: '" +
                                                  std::string(virtualPath) + "'",
                                              duct::ErrorSubsystem::IO);
}

auto VFS::ReadBinary(std::string_view virtualPath, std::size_t maxBytes) const
    -> Result<std::vector<std::byte>> {
    auto path = ResolveFile(virtualPath);
    if (path.IsErr())
        return Result<std::vector<std::byte>>::Err(std::move(path).TakeError());
    const auto& resolved = path.Unwrap();
    std::ifstream stream(resolved, std::ios::in | std::ios::binary);
    if (!stream.is_open()) {
        return Result<std::vector<std::byte>>::Err(ErrorCode::PermissionDenied,
                                                   "Failed to open existing VFS file: '" +
                                                       resolved.string() + "'",
                                                   duct::ErrorSubsystem::IO);
    }

    stream.seekg(0, std::ios::end);
    const auto size = stream.tellg();
    if (size < 0) {
        return Result<std::vector<std::byte>>::Err(ErrorCode::FileCorrupted,
                                                   "Failed to determine VFS file size: '" +
                                                       resolved.string() + "'",
                                                   duct::ErrorSubsystem::IO);
    }
    if (size > std::numeric_limits<std::streamsize>::max()) {
        return Result<std::vector<std::byte>>::Err(
            ErrorCode::FileCorrupted,
            "VFS file is too large to read in one operation: '" + resolved.string() + "'",
            duct::ErrorSubsystem::IO);
    }
    if (static_cast<std::uintmax_t>(size) > maxBytes) {
        return Result<std::vector<std::byte>>::Err(
            ErrorCode::InvalidData,
            "VFS file exceeds byte limit: '" + std::string(virtualPath) + "', limit " +
                std::to_string(maxBytes) + ", actual " +
                std::to_string(static_cast<std::uintmax_t>(size)),
            duct::ErrorSubsystem::IO);
    }
    stream.seekg(0, std::ios::beg);

    std::vector<std::byte> buffer(static_cast<std::size_t>(size));
    const auto expectedSize = static_cast<std::streamsize>(size);
    stream.read(reinterpret_cast<char*>(buffer.data()), expectedSize);

    if (stream.gcount() != expectedSize || (!stream && !stream.eof())) {
        return Result<std::vector<std::byte>>::Err(ErrorCode::FileCorrupted,
                                                   "Failed to read complete VFS file: '" +
                                                       resolved.string() + "'",
                                                   duct::ErrorSubsystem::IO);
    }

    return Result<std::vector<std::byte>>::Ok(std::move(buffer));
}

auto VFS::GetMountCount() const noexcept -> std::size_t {
    CheckOwnerThread();
    return mounts_.size();
}

void VFS::Clear() {
    CheckOwnerThread();

    mounts_.clear();
    DUCT_LOG_INFO(kLogCat, "All mounts cleared");
}

// ---------------------------------------------------------------------------
// VFS private helpers
// ---------------------------------------------------------------------------

auto VFS::FindMatchingMounts(std::string_view normalizedVirtualPath) const
    -> std::vector<const MountEntry*> {
    // mounts_ is already sorted by priority (highest first), then insertion order.
    // We collect all mounts whose virtualRoot is a prefix of the given path.
    std::vector<const MountEntry*> result;

    for (const auto& entry : mounts_) {
        // Check if the virtual path starts with this mount's virtual root
        if (normalizedVirtualPath.starts_with(entry.virtualRoot)) {
            // Ensure the character after the virtual root is '/' or end-of-string
            if (normalizedVirtualPath.size() == entry.virtualRoot.size() ||
                normalizedVirtualPath[entry.virtualRoot.size()] == '/') {
                result.push_back(&entry);
            }
        }
    }

    return result;
}

void VFS::CheckOwnerThread() const noexcept {
#if defined(DUCT_DEBUG) || defined(DUCT_DEVELOPMENT)
    DUCT_ASSERT(std::this_thread::get_id() == ownerThread_, "VFS: cross-thread access detected");
#else
    (void)this;
#endif
}

auto VFS::NormalizeVirtualPath(std::string_view path) -> std::string {
    std::string result(path);

    // Replace backslashes with forward slashes
    ToForwardSlash(result);

    // Ensure leading '/'
    if (result.empty() || result.front() != '/') {
        result.insert(result.begin(), '/');
    }

    // Collapse duplicate slashes
    CollapseDuplicateSlashes(result);

    // Remove trailing slash (unless it's just "/")
    while (result.size() > 1 && result.back() == '/') {
        result.pop_back();
    }

    return result;
}

auto VFS::IsPathTraversal(const std::filesystem::path& resolved, const std::filesystem::path& root)
    -> bool {
    return PathEscapesRoot(resolved, root);
}

} // namespace duct::io
