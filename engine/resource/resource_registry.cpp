#include "engine/resource/resource_registry.h"

#include "engine/core/error/assert.h"

namespace duct::resource {
namespace {

auto HasTraversal(std::string_view path) noexcept -> bool {
    return path.find("/./") != std::string_view::npos ||
           path.find("/../") != std::string_view::npos || path.ends_with("/.") ||
           path.ends_with("/..");
}

} // namespace

Registry::Registry(duct::io::VFS& vfs)
    : vfs_(&vfs)
#if defined(DUCT_DEBUG) || defined(DUCT_DEVELOPMENT)
      ,
      ownerThread_(std::this_thread::get_id())
#endif
{
}

Registry::~Registry() = default;

Registry::Registry(Registry&& other) noexcept
    : vfs_(other.vfs_), slots_(std::move(other.slots_)), freeList_(std::move(other.freeList_)),
      pathIndex_(std::move(other.pathIndex_)), loadedCount_(other.loadedCount_),
      unloadedCount_(other.unloadedCount_)
#if defined(DUCT_DEBUG) || defined(DUCT_DEVELOPMENT)
      ,
      ownerThread_(std::this_thread::get_id())
#endif
{
    other.vfs_ = nullptr;
    other.loadedCount_ = 0;
    other.unloadedCount_ = 0;
#if defined(DUCT_DEBUG) || defined(DUCT_DEVELOPMENT)
    other.ownerThread_ = std::this_thread::get_id();
#endif
}

Registry& Registry::operator=(Registry&& other) noexcept {
    if (this != &other) {
        vfs_ = other.vfs_;
        slots_ = std::move(other.slots_);
        freeList_ = std::move(other.freeList_);
        pathIndex_ = std::move(other.pathIndex_);
        loadedCount_ = other.loadedCount_;
        unloadedCount_ = other.unloadedCount_;
#if defined(DUCT_DEBUG) || defined(DUCT_DEVELOPMENT)
        ownerThread_ = std::this_thread::get_id();
#endif

        other.vfs_ = nullptr;
        other.loadedCount_ = 0;
        other.unloadedCount_ = 0;
#if defined(DUCT_DEBUG) || defined(DUCT_DEVELOPMENT)
        other.ownerThread_ = std::this_thread::get_id();
#endif
    }
    return *this;
}

auto Registry::GetLoadedCount() const noexcept -> std::size_t {
    CheckOwnerThread();
    return loadedCount_;
}

auto Registry::GetUnloadedCount() const noexcept -> std::uint64_t {
    CheckOwnerThread();
    return unloadedCount_;
}

auto Registry::GetSlotCount() const noexcept -> std::size_t {
    CheckOwnerThread();
    return slots_.size();
}

auto Registry::GetHeldRefCountTotal() const noexcept -> std::size_t {
    CheckOwnerThread();
    std::size_t total = 0;
    for (const Slot& slot : slots_) {
        if (slot.base != nullptr) {
            total += slot.base->GetRefCount();
        }
    }
    return total;
}

auto Registry::GetVFS() noexcept -> duct::io::VFS& {
    CheckOwnerThread();
    DUCT_ASSERT(vfs_ != nullptr, "ResourceRegistry::GetVFS called on moved-from registry");
    return *vfs_;
}

auto Registry::IsCanonicalResourcePath(std::string_view path) noexcept -> bool {
    return path.size() > 1 && path.front() == '/' && path.back() != '/' &&
           path.find('\\') == std::string_view::npos && path.find("//") == std::string_view::npos &&
           !HasTraversal(path);
}

auto Registry::NormalizeResourcePath(std::string_view path) -> Result<std::string> {
    if (path.empty()) {
        return Result<std::string>::Err(ErrorCode::InvalidPath, "Resource path is empty",
                                        duct::ErrorSubsystem::Resource);
    }

    std::string result;
    result.reserve(path.size() + 1);

    // Ensure leading '/'
    if (path[0] != '/') {
        result.push_back('/');
    }

    for (std::size_t i = 0; i < path.size(); ++i) {
        char c = path[i];
        // Normalize backslash to forward slash.
        if (c == '\\') {
            c = '/';
        }

        // Collapse duplicate slashes.
        if (c == '/' && !result.empty() && result.back() == '/') {
            continue;
        }

        result.push_back(c);
    }

    // Remove trailing slash unless it's the root.
    if (result.size() > 1 && result.back() == '/') {
        result.pop_back();
    }

    // Reject path traversal.
    if (HasTraversal(result) || result == "/") {
        if (result == "/") {
            return Result<std::string>::Err(ErrorCode::InvalidPath, "Resource path is root '/'",
                                            duct::ErrorSubsystem::Resource);
        }
        return Result<std::string>::Err(
            ErrorCode::InvalidPath, std::string("Path traversal not allowed: ") + std::string(path),
            duct::ErrorSubsystem::Resource);
    }

    return Result<std::string>::Ok(std::move(result));
}

auto Registry::ToSlotIndex(std::uint32_t handleIndex) noexcept -> std::uint32_t {
    return handleIndex - 1;
}

auto Registry::ToHandleIndex(std::uint32_t slotIndex) noexcept -> std::uint32_t {
    return slotIndex + 1;
}

auto Registry::ValidateHandle(std::uint32_t handleIndex, std::uint32_t generation) const
    -> Result<std::uint32_t> {
    if (handleIndex == 0) {
        return Result<std::uint32_t>::Err(ErrorCode::ResourceNotFound, "Handle index is zero",
                                          duct::ErrorSubsystem::Resource);
    }

    std::uint32_t slotIdx = ToSlotIndex(handleIndex);
    if (slotIdx >= slots_.size()) {
        return Result<std::uint32_t>::Err(ErrorCode::ResourceNotFound, "Handle index out of range",
                                          duct::ErrorSubsystem::Resource);
    }

    const Slot& slot = slots_[slotIdx];
    if (slot.generation != generation || slot.base == nullptr) {
        return Result<std::uint32_t>::Err(ErrorCode::ResourceNotFound,
                                          "Stale handle: generation mismatch or slot empty",
                                          duct::ErrorSubsystem::Resource);
    }

    return Result<std::uint32_t>::Ok(slotIdx);
}

void Registry::CheckOwnerThread() const noexcept {
#if defined(DUCT_DEBUG) || defined(DUCT_DEVELOPMENT)
    DUCT_ASSERT(std::this_thread::get_id() == ownerThread_,
                "ResourceRegistry: cross-thread access detected");
#else
    (void)this;
#endif
}

} // namespace duct::resource
