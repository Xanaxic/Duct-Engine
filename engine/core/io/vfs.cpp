#include "engine/core/io/vfs.h"

#include "engine/core/error/assert.h"
#include "engine/core/log/log.h"

#include <algorithm>
#include <fstream>
#include <sstream>

namespace duct::io {

namespace {

static const log::Category kLogCat{"VFS", log::Level::Verbose};

/// Replace all backslashes with forward slashes.
auto ToForwardSlash(std::string& path) -> void {
    std::replace(path.begin(), path.end(), '\\', '/');
}

/// Collapse duplicate forward slashes into a single slash.
auto CollapseDuplicateSlashes(std::string& path) -> void {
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

} // anonymous namespace

// ---------------------------------------------------------------------------
// VFS public API
// ---------------------------------------------------------------------------

auto VFS::Mount(const MountDesc& desc) -> Result<void> {
    CheckOwnerThread();

    // Validate virtual root
    if (desc.virtualRoot.empty()) {
        return Result<void>::Err(ErrorCode::InvalidPath, "Virtual root must not be empty");
    }

    // Validate physical root
    if (desc.physicalRoot.empty()) {
        return Result<void>::Err(ErrorCode::InvalidPath, "Physical root must not be empty");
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
                                     "Cannot resolve physical root: " + desc.physicalRoot.string());
        }
    }

    // Verify physical root exists as a directory
    if (!std::filesystem::exists(absPhysical, ec) ||
        !std::filesystem::is_directory(absPhysical, ec)) {
        return Result<void>::Err(ErrorCode::InvalidPath,
                                 "Physical root does not exist or is not a directory: " +
                                     absPhysical.string());
    }

    MountEntry entry;
    entry.virtualRoot = std::move(normalizedVirtual);
    entry.physicalRoot = std::move(absPhysical);
    entry.priority = desc.priority;
    entry.insertionOrder = nextInsertionOrder_++;

    mounts_.push_back(std::move(entry));

    // Sort: highest priority first; same priority → lower insertion order first
    std::stable_sort(mounts_.begin(), mounts_.end(), [](const MountEntry& a, const MountEntry& b) {
        if (a.priority != b.priority) {
            return a.priority > b.priority;
        }
        return a.insertionOrder < b.insertionOrder;
    });

    DUCT_LOG_INFO(kLogCat, "Mounted '%s' -> '%s' (priority=%d)", mounts_.back().virtualRoot.c_str(),
                  desc.physicalRoot.string().c_str(), desc.priority);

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
                                 "Virtual root '" + normalizedVirtual + "' is not mounted");
    }

    DUCT_LOG_INFO(kLogCat, "Unmounting '%s'", it->virtualRoot.c_str());
    mounts_.erase(it);
    return Result<void>::Ok();
}

auto VFS::Resolve(std::string_view virtualPath) const -> Result<std::filesystem::path> {
    CheckOwnerThread();

    if (virtualPath.empty()) {
        return Result<std::filesystem::path>::Err(ErrorCode::InvalidPath,
                                                  "Virtual path must not be empty");
    }

    std::string normalized = NormalizeVirtualPath(virtualPath);

    // Reject ".." path traversal at the string level before filesystem resolution
    // Check for ".." path segments
    {
        std::istringstream segStream(normalized);
        std::string segment;
        while (std::getline(segStream, segment, '/')) {
            if (segment == "..") {
                return Result<std::filesystem::path>::Err(ErrorCode::InvalidPath,
                                                          "Path traversal rejected: '" +
                                                              std::string(virtualPath) + "'");
            }
        }
    }

    // Find all matching mounts
    auto matchingMounts = FindMatchingMounts(normalized);
    if (matchingMounts.empty()) {
        return Result<std::filesystem::path>::Err(ErrorCode::FileNotFound,
                                                  "No mount found for virtual path: '" +
                                                      std::string(virtualPath) + "'");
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
        return Result<std::filesystem::path>::Err(ErrorCode::InvalidPath,
                                                  "Resolved path escapes mount root: '" +
                                                      resolved.string() + "'");
    }

    return Result<std::filesystem::path>::Ok(std::move(resolved));
}

auto VFS::Exists(std::string_view virtualPath) const -> bool {
    CheckOwnerThread();

    std::string normalized = NormalizeVirtualPath(virtualPath);

    // Reject ".." path traversal
    {
        std::istringstream segStream(normalized);
        std::string segment;
        while (std::getline(segStream, segment, '/')) {
            if (segment == "..") {
                return false;
            }
        }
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

        std::filesystem::path physicalPath = mount->physicalRoot / relativePart;

        std::error_code ec;
        if (std::filesystem::exists(physicalPath, ec) && !ec) {
            return true;
        }
    }

    return false;
}

auto VFS::ReadText(std::string_view virtualPath) const -> Result<std::string> {
    CheckOwnerThread();

    std::string normalized = NormalizeVirtualPath(virtualPath);

    // Reject ".." path traversal
    {
        std::istringstream segStream(normalized);
        std::string segment;
        while (std::getline(segStream, segment, '/')) {
            if (segment == "..") {
                return Result<std::string>::Err(ErrorCode::InvalidPath,
                                                "Path traversal rejected: '" +
                                                    std::string(virtualPath) + "'");
            }
        }
    }

    auto matchingMounts = FindMatchingMounts(normalized);
    if (matchingMounts.empty()) {
        return Result<std::string>::Err(ErrorCode::FileNotFound,
                                        "No mount found for virtual path: '" +
                                            std::string(virtualPath) + "'");
    }

    // Try each matching mount in priority order
    for (const auto* mount : matchingMounts) {
        std::string relativePart = normalized.substr(mount->virtualRoot.size());
        while (!relativePart.empty() && relativePart.front() == '/') {
            relativePart.erase(relativePart.begin());
        }

        std::filesystem::path physicalPath = mount->physicalRoot / relativePart;

        // Verify path stays within mount root
        std::error_code ec;
        auto resolved = std::filesystem::weakly_canonical(physicalPath, ec);
        if (!ec && IsPathTraversal(resolved, mount->physicalRoot)) {
            return Result<std::string>::Err(ErrorCode::InvalidPath,
                                            "Resolved path escapes mount root: '" +
                                                resolved.string() + "'");
        }

        // Try to open and read the file
        std::ifstream stream(physicalPath, std::ios::in | std::ios::binary);
        if (!stream.is_open()) {
            continue; // Try next mount
        }

        std::string content;
        stream.seekg(0, std::ios::end);
        auto size = stream.tellg();
        if (size < 0) {
            continue; // Try next mount
        }
        content.resize(static_cast<std::size_t>(size));
        stream.seekg(0, std::ios::beg);
        stream.read(content.data(), static_cast<std::streamsize>(size));

        if (!stream && !stream.eof()) {
            continue; // Try next mount
        }

        return Result<std::string>::Ok(std::move(content));
    }

    return Result<std::string>::Err(ErrorCode::FileNotFound,
                                    "File not found in any matching mount: '" +
                                        std::string(virtualPath) + "'");
}

auto VFS::ReadBinary(std::string_view virtualPath) const -> Result<std::vector<std::byte>> {
    CheckOwnerThread();

    std::string normalized = NormalizeVirtualPath(virtualPath);

    // Reject ".." path traversal
    {
        std::istringstream segStream(normalized);
        std::string segment;
        while (std::getline(segStream, segment, '/')) {
            if (segment == "..") {
                return Result<std::vector<std::byte>>::Err(ErrorCode::InvalidPath,
                                                           "Path traversal rejected: '" +
                                                               std::string(virtualPath) + "'");
            }
        }
    }

    auto matchingMounts = FindMatchingMounts(normalized);
    if (matchingMounts.empty()) {
        return Result<std::vector<std::byte>>::Err(ErrorCode::FileNotFound,
                                                   "No mount found for virtual path: '" +
                                                       std::string(virtualPath) + "'");
    }

    // Try each matching mount in priority order
    for (const auto* mount : matchingMounts) {
        std::string relativePart = normalized.substr(mount->virtualRoot.size());
        while (!relativePart.empty() && relativePart.front() == '/') {
            relativePart.erase(relativePart.begin());
        }

        std::filesystem::path physicalPath = mount->physicalRoot / relativePart;

        // Verify path stays within mount root
        std::error_code ec;
        auto resolved = std::filesystem::weakly_canonical(physicalPath, ec);
        if (!ec && IsPathTraversal(resolved, mount->physicalRoot)) {
            return Result<std::vector<std::byte>>::Err(ErrorCode::InvalidPath,
                                                       "Resolved path escapes mount root: '" +
                                                           resolved.string() + "'");
        }

        // Try to open and read the file
        std::ifstream stream(physicalPath, std::ios::in | std::ios::binary);
        if (!stream.is_open()) {
            continue; // Try next mount
        }

        stream.seekg(0, std::ios::end);
        auto size = stream.tellg();
        if (size < 0) {
            continue; // Try next mount
        }
        stream.seekg(0, std::ios::beg);

        std::vector<std::byte> buffer(static_cast<std::size_t>(size));
        stream.read(reinterpret_cast<char*>(buffer.data()), static_cast<std::streamsize>(size));

        if (!stream && !stream.eof()) {
            continue; // Try next mount
        }

        return Result<std::vector<std::byte>>::Ok(std::move(buffer));
    }

    return Result<std::vector<std::byte>>::Err(ErrorCode::FileNotFound,
                                               "File not found in any matching mount: '" +
                                                   std::string(virtualPath) + "'");
}

auto VFS::GetMountCount() const noexcept -> std::size_t {
    CheckOwnerThread();
    return mounts_.size();
}

auto VFS::Clear() -> void {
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
    DUCT_ASSERT(std::this_thread::get_id() == ownerThread_,
                "VFS: cross-thread access detected");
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
    // Use lexically_relative to check containment.
    // If resolved is inside root, lexically_relative will not start with ".."
    auto relative = resolved.lexically_relative(root);
    auto relativeStr = relative.string();

    // If the relative path starts with "..", it escapes the root
    if (relativeStr.size() >= 2 && relativeStr[0] == '.' && relativeStr[1] == '.') {
        return true;
    }

    // On Windows, check if the drive letters differ
    // lexically_relative returns the full path if roots differ
    if (!relativeStr.empty() && relativeStr.find(':') != std::string::npos &&
        relativeStr.find(':') < 3) {
        // Contains a drive letter early — likely different root
        return true;
    }

    return false;
}

} // namespace duct::io
