#pragma once

#include "engine/core/error/result.h"
#include "engine/core/io/vfs.h"
#include "engine/resource/resource_base.h"
#include "engine/resource/resource_handle.h"
#include "engine/resource/resource_traits.h"

#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <string_view>
#include <type_traits>
#include <unordered_map>
#include <vector>

#if defined(DUCT_DEBUG) || defined(DUCT_DEVELOPMENT)
#include <thread>
#endif

namespace duct::resource {

/// Single-thread-owned registry for CPU-side resources.
/// This type is not internally synchronized; async/streaming callers must serialize access.
class ResourceRegistry {
public:
    /// Construct a registry that reads files through the given VFS.
    /// The VFS must outlive the registry.
    explicit ResourceRegistry(duct::io::VFS& vfs);
    ~ResourceRegistry();

    ResourceRegistry(const ResourceRegistry&) = delete;
    ResourceRegistry& operator=(const ResourceRegistry&) = delete;
    ResourceRegistry(ResourceRegistry&&) noexcept;
    ResourceRegistry& operator=(ResourceRegistry&&) noexcept;

    template <typename T>
    [[nodiscard]] auto Load(std::string_view path) -> Result<ResourceHandle<T>>;

    template <typename T>
    [[nodiscard]] auto RegisterLoaded(std::string_view path, T resource)
        -> Result<ResourceHandle<T>>;

    template <typename T>
    [[nodiscard]] auto FindLoaded(std::string_view path) const -> Result<ResourceHandle<T>>;

    template <typename T>
    [[nodiscard]] auto Get(ResourceHandle<T> handle) -> Result<std::reference_wrapper<T>>;

    template <typename T>
    [[nodiscard]] auto Get(ResourceHandle<T> handle) const
        -> Result<std::reference_wrapper<const T>>;

    template <typename T>
    [[nodiscard]] auto IsValid(ResourceHandle<T> handle) const noexcept -> bool;

    template <typename T>
    auto Unload(ResourceHandle<T> handle) -> Result<void>;

    [[nodiscard]] auto GetLoadedCount() const noexcept -> std::size_t;
    [[nodiscard]] auto GetSlotCount() const noexcept -> std::size_t;

    /// Direct access to the underlying VFS.
    [[nodiscard]] auto GetVFS() noexcept -> duct::io::VFS&;

private:
    struct Slot {
        std::unique_ptr<ResourceBase> base;
        std::string path;
        std::uint64_t typeHash = 0;
        std::uint32_t generation = 1;
        bool loading = false;
    };

    [[nodiscard]] static auto NormalizeResourcePath(std::string_view path)
        -> Result<std::string>;
    [[nodiscard]] static auto ToSlotIndex(std::uint32_t handleIndex) noexcept -> std::uint32_t;
    [[nodiscard]] static auto ToHandleIndex(std::uint32_t slotIndex) noexcept -> std::uint32_t;

    // Validate handle and return slot index. Returns error if null, stale, or out of range.
    [[nodiscard]] auto ValidateHandle(std::uint32_t handleIndex,
                                       std::uint32_t generation) const
        -> Result<std::uint32_t>;
    void CheckOwnerThread() const noexcept;

    duct::io::VFS* vfs_ = nullptr;
    std::vector<Slot> slots_;
    std::vector<std::uint32_t> freeList_;
    std::unordered_map<std::string, std::uint32_t> pathIndex_;
    std::size_t loadedCount_ = 0;
#if defined(DUCT_DEBUG) || defined(DUCT_DEVELOPMENT)
    std::thread::id ownerThread_;
#endif
};

// ── Template implementations ──

template <typename T>
auto ResourceRegistry::Load(std::string_view path) -> Result<ResourceHandle<T>> {
    CheckOwnerThread();

    static_assert(std::is_base_of_v<ResourceBase, T>,
                  "Resource type T must inherit from ResourceBase");
    static_assert(std::is_move_constructible_v<T>,
                  "Resource type T must be move-constructible");
    const std::uint64_t requestedTypeHash = ResourceTraits<T>::GetTypeHash();

    // Normalize the path.
    auto normalizedResult = NormalizeResourcePath(path);
    if (!normalizedResult) {
        return Result<ResourceHandle<T>>::Err(normalizedResult.GetError(),
                                               std::string(normalizedResult.GetMessage()));
    }
    std::string normalizedPath = std::move(normalizedResult).Unwrap();

    if (vfs_ == nullptr) {
        return Result<ResourceHandle<T>>::Err(ErrorCode::InvalidData,
                                               "ResourceRegistry has no VFS");
    }

    // Check if already loaded.
    auto it = pathIndex_.find(normalizedPath);
    if (it != pathIndex_.end()) {
        std::uint32_t slotIdx = it->second;
        Slot& slot = slots_[slotIdx];

        if (slot.loading) {
            DUCT_ASSERT(false,
                        "ResourceRegistry::Load re-entered for a path that is already loading");
            return Result<ResourceHandle<T>>::Err(
                ErrorCode::InvalidData,
                std::string("Resource load already in progress: ") + normalizedPath);
        }

        // Same path, different type → mismatch.
        if (slot.typeHash != requestedTypeHash) {
            return Result<ResourceHandle<T>>::Err(ErrorCode::ResourceTypeMismatch,
                                                   std::string("Path '") + normalizedPath +
                                                       "' already loaded with different type");
        }

        // Same path, same type → bump refcount.
        slot.base->AddRef();
        return Result<ResourceHandle<T>>::Ok(
            ResourceHandle<T>{ToHandleIndex(slotIdx), slot.generation});
    }

    // Reserve a loading slot before reading bytes so re-entrant same-path loads are rejected.
    std::uint32_t slotIdx = 0;
    const bool reusedFreeSlot = !freeList_.empty();
    if (reusedFreeSlot) {
        slotIdx = freeList_.back();
        freeList_.pop_back();
    } else {
        slotIdx = static_cast<std::uint32_t>(slots_.size());
        slots_.emplace_back();
    }

    {
        Slot& slot = slots_[slotIdx];
        slot.base.reset();
        slot.path = normalizedPath;
        slot.typeHash = requestedTypeHash;
        slot.loading = true;
    }
    pathIndex_.emplace(normalizedPath, slotIdx);

    const auto rollbackLoadingSlot = [&]() {
        pathIndex_.erase(normalizedPath);
        if (reusedFreeSlot) {
            Slot& slot = slots_[slotIdx];
            slot.base.reset();
            slot.path.clear();
            slot.typeHash = 0;
            slot.loading = false;
            freeList_.push_back(slotIdx);
            return;
        }
        slots_.pop_back();
    };

    // Read file via VFS.
    auto fileResult = vfs_->ReadBinary(normalizedPath);
    if (!fileResult) {
        ErrorCode code = fileResult.GetError();
        rollbackLoadingSlot();
        if (code == ErrorCode::FileNotFound) {
            return Result<ResourceHandle<T>>::Err(
                ErrorCode::ResourceNotFound,
                std::string("Resource file not found: ") + normalizedPath);
        }
        return Result<ResourceHandle<T>>::Err(
            code, std::string(fileResult.GetMessage()));
    }

    std::vector<std::byte> fileBytes = std::move(fileResult).Unwrap();

    // Construct T from bytes.
    auto resourceResult = ResourceTraits<T>::LoadFromBytes(
        std::span<const std::byte>{fileBytes.data(), fileBytes.size()});
    if (!resourceResult) {
        rollbackLoadingSlot();
        return Result<ResourceHandle<T>>::Err(resourceResult.GetError(),
                                               std::string(resourceResult.GetMessage()));
    }

    T resource = std::move(resourceResult).Unwrap();

    Slot& slot = slots_[slotIdx];
    slot.base = std::make_unique<T>(std::move(resource));
    slot.typeHash = requestedTypeHash;
    slot.base->SetState(ResourceState::Ready);
    slot.base->AddRef(); // First handle reference.
    slot.loading = false;
    ++loadedCount_;

    return Result<ResourceHandle<T>>::Ok(
        ResourceHandle<T>{ToHandleIndex(slotIdx), slot.generation});
}

template <typename T>
auto ResourceRegistry::RegisterLoaded(std::string_view path, T resource)
    -> Result<ResourceHandle<T>> {
    CheckOwnerThread();

    static_assert(std::is_base_of_v<ResourceBase, T>,
                  "Resource type T must inherit from ResourceBase");
    static_assert(std::is_move_constructible_v<T>,
                  "Resource type T must be move-constructible");
    const std::uint64_t requestedTypeHash = ResourceTraits<T>::GetTypeHash();

    // Normalize the path.
    auto normalizedResult = NormalizeResourcePath(path);
    if (!normalizedResult) {
        return Result<ResourceHandle<T>>::Err(normalizedResult.GetError(),
                                               std::string(normalizedResult.GetMessage()));
    }
    std::string normalizedPath = std::move(normalizedResult).Unwrap();

    // Verify resource type hash matches traits.
    if (resource.GetTypeHash() != requestedTypeHash) {
        return Result<ResourceHandle<T>>::Err(ErrorCode::ResourceTypeMismatch,
                                               "Resource type hash does not match ResourceTraits<T>");
    }

    // Check if already registered at this path.
    auto it = pathIndex_.find(normalizedPath);
    if (it != pathIndex_.end()) {
        std::uint32_t existingSlotIdx = it->second;
        Slot& existingSlot = slots_[existingSlotIdx];

        if (existingSlot.loading) {
            DUCT_ASSERT(false, "ResourceRegistry::RegisterLoaded collided with an in-progress load");
            return Result<ResourceHandle<T>>::Err(
                ErrorCode::InvalidData,
                std::string("Resource load already in progress: ") + normalizedPath);
        }

        if (existingSlot.typeHash == requestedTypeHash) {
            return Result<ResourceHandle<T>>::Err(ErrorCode::AlreadyExists,
                                                   std::string("Path '") + normalizedPath +
                                                       "' is already registered");
        }
        return Result<ResourceHandle<T>>::Err(
            ErrorCode::ResourceTypeMismatch,
            std::string("Path '") + normalizedPath +
                "' is already registered with a different type");
    }

    // Allocate or reuse a slot.
    std::uint32_t slotIdx;
    if (!freeList_.empty()) {
        slotIdx = freeList_.back();
        freeList_.pop_back();
    } else {
        slotIdx = static_cast<std::uint32_t>(slots_.size());
        slots_.emplace_back();
    }

    Slot& slot = slots_[slotIdx];
    slot.base = std::make_unique<T>(std::move(resource));
    slot.path = normalizedPath;
    slot.typeHash = requestedTypeHash;
    slot.base->SetState(ResourceState::Ready);
    slot.base->AddRef();
    slot.loading = false;
    pathIndex_[normalizedPath] = slotIdx;
    ++loadedCount_;

    return Result<ResourceHandle<T>>::Ok(
        ResourceHandle<T>{ToHandleIndex(slotIdx), slot.generation});
}

template <typename T>
auto ResourceRegistry::FindLoaded(std::string_view path) const
    -> Result<ResourceHandle<T>> {
    CheckOwnerThread();

    static_assert(std::is_base_of_v<ResourceBase, T>,
                  "Resource type T must inherit from ResourceBase");

    // Normalize the path.
    auto normalizedResult = NormalizeResourcePath(path);
    if (!normalizedResult) {
        return Result<ResourceHandle<T>>::Err(normalizedResult.GetError(),
                                               std::string(normalizedResult.GetMessage()));
    }
    std::string normalizedPath = std::move(normalizedResult).Unwrap();

    auto it = pathIndex_.find(normalizedPath);
    if (it == pathIndex_.end()) {
        return Result<ResourceHandle<T>>::Err(ErrorCode::ResourceNotFound,
                                               std::string("Resource not found: ") + normalizedPath);
    }

    const Slot& slot = slots_[it->second];

    if (slot.loading) {
        return Result<ResourceHandle<T>>::Err(ErrorCode::ResourceNotLoaded,
                                               std::string("Resource at '") + normalizedPath +
                                                   "' is still loading");
    }

    if (slot.typeHash != ResourceTraits<T>::GetTypeHash()) {
        return Result<ResourceHandle<T>>::Err(ErrorCode::ResourceTypeMismatch,
                                               std::string("Resource at '") + normalizedPath +
                                                   "' has a different type");
    }

    if (!slot.base->IsReady()) {
        return Result<ResourceHandle<T>>::Err(ErrorCode::ResourceNotLoaded,
                                               std::string("Resource at '") + normalizedPath +
                                                   "' is not ready");
    }

    return Result<ResourceHandle<T>>::Ok(
        ResourceHandle<T>{ToHandleIndex(it->second), slot.generation});
}

template <typename T>
auto ResourceRegistry::Get(ResourceHandle<T> handle) -> Result<std::reference_wrapper<T>> {
    CheckOwnerThread();

    static_assert(std::is_base_of_v<ResourceBase, T>,
                  "Resource type T must inherit from ResourceBase");

    if (handle.IsNull()) {
        return Result<std::reference_wrapper<T>>::Err(
            ErrorCode::ResourceNotFound, "Handle is null");
    }

    auto slotResult = ValidateHandle(handle.index, handle.generation);
    if (!slotResult) {
        return Result<std::reference_wrapper<T>>::Err(slotResult.GetError(),
                                                       std::string(slotResult.GetMessage()));
    }

    std::uint32_t slotIdx = std::move(slotResult).Unwrap();
    Slot& slot = slots_[slotIdx];

    if (slot.base->GetTypeHash() != ResourceTraits<T>::GetTypeHash()) {
        return Result<std::reference_wrapper<T>>::Err(
            ErrorCode::ResourceTypeMismatch, "Handle type does not match stored resource type");
    }

    if (!slot.base->IsReady()) {
        return Result<std::reference_wrapper<T>>::Err(ErrorCode::ResourceNotLoaded,
                                                       "Resource is not in Ready state");
    }

    return Result<std::reference_wrapper<T>>::Ok(
        std::ref(static_cast<T&>(*slot.base)));
}

template <typename T>
auto ResourceRegistry::Get(ResourceHandle<T> handle) const
    -> Result<std::reference_wrapper<const T>> {
    CheckOwnerThread();

    static_assert(std::is_base_of_v<ResourceBase, T>,
                  "Resource type T must inherit from ResourceBase");

    if (handle.IsNull()) {
        return Result<std::reference_wrapper<const T>>::Err(
            ErrorCode::ResourceNotFound, "Handle is null");
    }

    auto slotResult = ValidateHandle(handle.index, handle.generation);
    if (!slotResult) {
        return Result<std::reference_wrapper<const T>>::Err(slotResult.GetError(),
                                                             std::string(slotResult.GetMessage()));
    }

    std::uint32_t slotIdx = std::move(slotResult).Unwrap();
    const Slot& slot = slots_[slotIdx];

    if (slot.base->GetTypeHash() != ResourceTraits<T>::GetTypeHash()) {
        return Result<std::reference_wrapper<const T>>::Err(
            ErrorCode::ResourceTypeMismatch, "Handle type does not match stored resource type");
    }

    if (!slot.base->IsReady()) {
        return Result<std::reference_wrapper<const T>>::Err(ErrorCode::ResourceNotLoaded,
                                                             "Resource is not in Ready state");
    }

    return Result<std::reference_wrapper<const T>>::Ok(
        std::cref(static_cast<const T&>(*slot.base)));
}

template <typename T>
auto ResourceRegistry::IsValid(ResourceHandle<T> handle) const noexcept -> bool {
    CheckOwnerThread();

    if (handle.IsNull()) {
        return false;
    }

    std::uint32_t slotIdx = ToSlotIndex(handle.index);
    if (slotIdx >= slots_.size()) {
        return false;
    }

    const Slot& slot = slots_[slotIdx];
    if (slot.generation != handle.generation || slot.base == nullptr) {
        return false;
    }

    return slot.base->GetTypeHash() == ResourceTraits<T>::GetTypeHash() && slot.base->IsReady();
}

template <typename T>
auto ResourceRegistry::Unload(ResourceHandle<T> handle) -> Result<void> {
    CheckOwnerThread();

    static_assert(std::is_base_of_v<ResourceBase, T>,
                  "Resource type T must inherit from ResourceBase");

    if (handle.IsNull()) {
        return Result<void>::Err(ErrorCode::ResourceNotFound, "Handle is null");
    }

    auto slotResult = ValidateHandle(handle.index, handle.generation);
    if (!slotResult) {
        return Result<void>::Err(slotResult.GetError(),
                                  std::string(slotResult.GetMessage()));
    }

    std::uint32_t slotIdx = std::move(slotResult).Unwrap();
    Slot& slot = slots_[slotIdx];

    if (slot.base->GetTypeHash() != ResourceTraits<T>::GetTypeHash()) {
        return Result<void>::Err(ErrorCode::ResourceTypeMismatch,
                                  "Handle type does not match stored resource type");
    }

    if (!slot.base->IsReady()) {
        return Result<void>::Err(ErrorCode::ResourceNotLoaded,
                                  "Resource is not in Ready state");
    }

    slot.base->Release();

    if (slot.base->GetRefCount() == 0) {
        // Destroy the resource and recycle the slot.
        pathIndex_.erase(slot.path);
        slot.base.reset();
        slot.path.clear();
        slot.typeHash = 0;
        slot.loading = false;
        // Increment generation; skip 0 to keep {0,0} as null sentinel.
        ++slot.generation;
        if (slot.generation == 0) {
            ++slot.generation;
        }
        freeList_.push_back(slotIdx);
        --loadedCount_;
    }

    return Result<void>::Ok();
}

} // namespace duct::resource
