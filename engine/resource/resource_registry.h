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
#include <utility>
#include <vector>

#if defined(DUCT_DEBUG) || defined(DUCT_DEVELOPMENT)
#include <thread>
#endif

namespace duct::resource {

/// Single-thread-owned registry for CPU-side resources.
/// This type is not internally synchronized; async/streaming callers must serialize access.
class Registry {
  public:
    /// Construct a registry that reads files through the given VFS.
    /// The VFS must outlive the registry.
    explicit Registry(duct::io::VFS& vfs);
    ~Registry();

    Registry(const Registry&) = delete;
    Registry& operator=(const Registry&) = delete;
    Registry(Registry&&) noexcept;
    Registry& operator=(Registry&&) noexcept;

    template <typename T> [[nodiscard]] auto Load(std::string_view path) -> Result<Handle<T>>;

    template <typename T>
    [[nodiscard]] auto RegisterLoaded(std::string_view path, T resource) -> Result<Handle<T>>;

    template <typename T>
    [[nodiscard]] auto FindLoaded(std::string_view path) const -> Result<Handle<T>>;

    template <typename T>
    [[nodiscard]] auto Get(Handle<T> handle) -> Result<std::reference_wrapper<T>>;

    template <typename T>
    [[nodiscard]] auto Get(Handle<T> handle) const -> Result<std::reference_wrapper<const T>>;

    template <typename T> [[nodiscard]] auto IsValid(Handle<T> handle) const noexcept -> bool;

    template <typename T> [[nodiscard]] auto Retain(Handle<T> handle) -> Result<void>;
    template <typename T> auto Unload(Handle<T> handle) -> Result<void>;

    [[nodiscard]] auto GetLoadedCount() const noexcept -> std::size_t;
    // Lifetime count of resources destroyed by Unload; consumers compare it to skip work when
    // nothing was unloaded.
    [[nodiscard]] auto GetUnloadedCount() const noexcept -> std::uint64_t;
    [[nodiscard]] auto GetSlotCount() const noexcept -> std::size_t;

    /// Sum of reference counts held by loaded slots, for load/unload pairing
    /// observation only. GetLoadedCount() alone does not prove reference
    /// balance or bounded bytes: loading the same path again bumps the
    /// refcount without adding a loaded record. This is not a substitute for
    /// refcount or byte accounting. Owner thread only; linear scan over slots.
    [[nodiscard]] auto GetHeldRefCountTotal() const noexcept -> std::size_t;

    /// Direct access to the underlying VFS.
    [[nodiscard]] auto GetVFS() noexcept -> duct::io::VFS&;

  private:
    struct Slot {
        std::unique_ptr<Resource> base;
        std::string path;
        std::uint64_t typeHash = 0;
        std::uint32_t generation = 1;
        bool loading = false;
    };

    [[nodiscard]] static auto NormalizeResourcePath(std::string_view path) -> Result<std::string>;
    [[nodiscard]] static auto IsCanonicalResourcePath(std::string_view path) noexcept -> bool;
    [[nodiscard]] static auto ToSlotIndex(std::uint32_t handleIndex) noexcept -> std::uint32_t;
    [[nodiscard]] static auto ToHandleIndex(std::uint32_t slotIndex) noexcept -> std::uint32_t;

    // Validate handle and return slot index. Returns error if null, stale, or out of range.
    [[nodiscard]] auto ValidateHandle(std::uint32_t handleIndex, std::uint32_t generation) const
        -> Result<std::uint32_t>;
    void CheckOwnerThread() const noexcept;

    duct::io::VFS* vfs_ = nullptr;
    std::vector<Slot> slots_;
    std::vector<std::uint32_t> freeList_;
    struct PathHash {
        using is_transparent = void;
        auto operator()(std::string_view path) const noexcept -> std::size_t {
            return std::hash<std::string_view>{}(path);
        }
    };
    std::unordered_map<std::string, std::uint32_t, PathHash, std::equal_to<>> pathIndex_;
    std::size_t loadedCount_ = 0;
    std::uint64_t unloadedCount_ = 0;
#if defined(DUCT_DEBUG) || defined(DUCT_DEVELOPMENT)
    std::thread::id ownerThread_;
#endif
};

// ── Template implementations ──

template <typename T> auto Registry::Load(std::string_view path) -> Result<Handle<T>> {
    CheckOwnerThread();

    static_assert(std::is_base_of_v<Resource, T>, "Resource type T must inherit from ResourceBase");
    static_assert(std::is_move_constructible_v<T>, "Resource type T must be move-constructible");
    const std::uint64_t requestedTypeHash = Traits<T>::GetTypeHash();

    // Normalize the path.
    auto normalizedResult = NormalizeResourcePath(path);
    if (!normalizedResult) {
        return Result<Handle<T>>::Err(
            std::move(normalizedResult)
                .TakeError()
                .WithContext("ResourceRegistry::Load path normalization failed"));
    }
    std::string normalizedPath = std::move(normalizedResult).Unwrap();

    if (vfs_ == nullptr) {
        return Result<Handle<T>>::Err(ErrorCode::NotInitialized, "ResourceRegistry has no VFS",
                                      ErrorSubsystem::Resource);
    }

    // Check if already loaded.
    auto it = pathIndex_.find(normalizedPath);
    if (it != pathIndex_.end()) {
        std::uint32_t slotIdx = it->second;
        Slot& slot = slots_[slotIdx];

        if (slot.loading) {
            return Result<Handle<T>>::Err(ErrorCode::InvalidState,
                                          std::string("Resource load already in progress: ") +
                                              normalizedPath,
                                          ErrorSubsystem::Resource);
        }

        // Same path, different type → mismatch.
        if (slot.typeHash != requestedTypeHash) {
            return Result<Handle<T>>::Err(ErrorCode::ResourceTypeMismatch,
                                          std::string("Path '") + normalizedPath +
                                              "' already loaded with different type",
                                          duct::ErrorSubsystem::Resource);
        }

        // Same path, same type → bump refcount.
        slot.base->AddRef();
        return Result<Handle<T>>::Ok(Handle<T>{ToHandleIndex(slotIdx), slot.generation});
    }

    // Reserve a loading slot before reading bytes so re-entrant same-path loads are rejected.
    std::uint32_t slotIdx = 0;
    std::optional<std::size_t> appendedSlot;
    if (!freeList_.empty()) {
        slotIdx = freeList_.back();
        freeList_.pop_back();
    } else {
        slotIdx = static_cast<std::uint32_t>(slots_.size());
        slots_.emplace_back();
        appendedSlot = slotIdx;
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
        if (appendedSlot.has_value() && *appendedSlot + 1 == slots_.size()) {
            // Still the tail: a re-entrant load did not commit a slot after ours.
            slots_.pop_back();
            return;
        }
        // Free-list slot, or a re-entrant load appended slots after ours: recycle this
        // slot into the free list so the inner slots stay intact.
        Slot& slot = slots_[slotIdx];
        slot.base.reset();
        slot.path.clear();
        slot.typeHash = 0;
        slot.loading = false;
        freeList_.push_back(slotIdx);
    };

    auto resourceResult = [&]() -> Result<T> {
        if constexpr (requires { Traits<T>::LoadFromVfs(*vfs_, normalizedPath); }) {
            return Traits<T>::LoadFromVfs(*vfs_, normalizedPath);
        } else {
            auto file = vfs_->ReadBinary(normalizedPath);
            if (file.IsErr())
                return Result<T>::Err(std::move(file).TakeError());
            return Traits<T>::LoadFromBytes(std::span<const std::byte>{file.Unwrap()});
        }
    }();
    if (!resourceResult) {
        const ErrorCode code = resourceResult.GetError().Code();
        rollbackLoadingSlot();
        if (code == ErrorCode::FileNotFound) {
            auto error = Error(ErrorCode::ResourceNotFound,
                               std::string("Resource file not found: ") + normalizedPath,
                               ErrorSubsystem::Resource);
            error = std::move(error).WithRelated(std::move(resourceResult).TakeError());
            return Result<Handle<T>>::Err(std::move(error));
        }
        return Result<Handle<T>>::Err(
            std::move(resourceResult)
                .TakeError()
                .WithContext("ResourceRegistry::Load failed for '" + normalizedPath + "'"));
    }

    T resource = std::move(resourceResult).Unwrap();

    Slot& slot = slots_[slotIdx];
    slot.base = std::make_unique<T>(std::move(resource));
    slot.typeHash = requestedTypeHash;
    slot.base->SetState(State::Ready);
    slot.base->AddRef(); // First handle reference.
    slot.loading = false;
    ++loadedCount_;

    return Result<Handle<T>>::Ok(Handle<T>{ToHandleIndex(slotIdx), slot.generation});
}

template <typename T>
auto Registry::RegisterLoaded(std::string_view path, T resource) -> Result<Handle<T>> {
    CheckOwnerThread();

    static_assert(std::is_base_of_v<Resource, T>, "Resource type T must inherit from ResourceBase");
    static_assert(std::is_move_constructible_v<T>, "Resource type T must be move-constructible");
    const std::uint64_t requestedTypeHash = Traits<T>::GetTypeHash();

    // Normalize the path.
    auto normalizedResult = NormalizeResourcePath(path);
    if (!normalizedResult) {
        return Result<Handle<T>>::Err(
            std::move(normalizedResult)
                .TakeError()
                .WithContext("ResourceRegistry::RegisterLoaded path normalization failed"));
    }
    std::string normalizedPath = std::move(normalizedResult).Unwrap();

    // Verify resource type hash matches traits.
    if (resource.GetTypeHash() != requestedTypeHash) {
        return Result<Handle<T>>::Err(ErrorCode::ResourceTypeMismatch,
                                      "Resource type hash does not match ResourceTraits<T>",
                                      duct::ErrorSubsystem::Resource);
    }

    // Check if already registered at this path.
    auto it = pathIndex_.find(normalizedPath);
    if (it != pathIndex_.end()) {
        std::uint32_t existingSlotIdx = it->second;
        Slot& existingSlot = slots_[existingSlotIdx];

        if (existingSlot.loading) {
            return Result<Handle<T>>::Err(ErrorCode::InvalidState,
                                          std::string("Resource load already in progress: ") +
                                              normalizedPath,
                                          ErrorSubsystem::Resource);
        }

        if (existingSlot.typeHash == requestedTypeHash) {
            return Result<Handle<T>>::Err(ErrorCode::AlreadyExists,
                                          std::string("Path '") + normalizedPath +
                                              "' is already registered",
                                          duct::ErrorSubsystem::Resource);
        }
        return Result<Handle<T>>::Err(ErrorCode::ResourceTypeMismatch,
                                      std::string("Path '") + normalizedPath +
                                          "' is already registered with a different type",
                                      duct::ErrorSubsystem::Resource);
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
    slot.base->SetState(State::Ready);
    slot.base->AddRef();
    slot.loading = false;
    pathIndex_[normalizedPath] = slotIdx;
    ++loadedCount_;

    return Result<Handle<T>>::Ok(Handle<T>{ToHandleIndex(slotIdx), slot.generation});
}

template <typename T> auto Registry::FindLoaded(std::string_view path) const -> Result<Handle<T>> {
    CheckOwnerThread();

    static_assert(std::is_base_of_v<Resource, T>, "Resource type T must inherit from ResourceBase");

    // Stored keys are canonical. A direct hit needs neither validation nor an owned copy.
    std::string normalized;
    auto it = pathIndex_.find(path);
    if (it == pathIndex_.end() && !IsCanonicalResourcePath(path)) {
        auto result = NormalizeResourcePath(path);
        if (result.IsErr())
            return Result<Handle<T>>::Err(std::move(result).TakeError());
        normalized = std::move(result).Unwrap();
        path = normalized;
        it = pathIndex_.find(path);
    }
    if (it == pathIndex_.end()) {
        return Result<Handle<T>>::Err(ErrorCode::ResourceNotFound,
                                      std::string("Resource not found: ").append(path),
                                      duct::ErrorSubsystem::Resource);
    }

    const Slot& slot = slots_[it->second];
    const auto& normalizedPath = it->first;

    if (slot.loading) {
        return Result<Handle<T>>::Err(ErrorCode::ResourceNotLoaded,
                                      std::string("Resource at '") + normalizedPath +
                                          "' is still loading",
                                      duct::ErrorSubsystem::Resource);
    }

    if (slot.typeHash != Traits<T>::GetTypeHash()) {
        return Result<Handle<T>>::Err(ErrorCode::ResourceTypeMismatch,
                                      std::string("Resource at '") + normalizedPath +
                                          "' has a different type",
                                      duct::ErrorSubsystem::Resource);
    }

    if (!slot.base->IsReady()) {
        return Result<Handle<T>>::Err(ErrorCode::ResourceNotLoaded,
                                      std::string("Resource at '") + normalizedPath +
                                          "' is not ready",
                                      duct::ErrorSubsystem::Resource);
    }

    return Result<Handle<T>>::Ok(Handle<T>{ToHandleIndex(it->second), slot.generation});
}

template <typename T> auto Registry::Get(Handle<T> handle) -> Result<std::reference_wrapper<T>> {
    CheckOwnerThread();

    static_assert(std::is_base_of_v<Resource, T>, "Resource type T must inherit from ResourceBase");

    if (handle.IsNull()) {
        return Result<std::reference_wrapper<T>>::Err(ErrorCode::ResourceNotFound, "Handle is null",
                                                      duct::ErrorSubsystem::Resource);
    }

    auto slotResult = ValidateHandle(handle.index, handle.generation);
    if (!slotResult) {
        return Result<std::reference_wrapper<T>>::Err(std::move(slotResult).TakeError());
    }

    std::uint32_t slotIdx = std::move(slotResult).Unwrap();
    Slot& slot = slots_[slotIdx];

    if (slot.base->GetTypeHash() != Traits<T>::GetTypeHash()) {
        return Result<std::reference_wrapper<T>>::Err(
            ErrorCode::ResourceTypeMismatch, "Handle type does not match stored resource type",
            duct::ErrorSubsystem::Resource);
    }

    if (!slot.base->IsReady()) {
        return Result<std::reference_wrapper<T>>::Err(ErrorCode::ResourceNotLoaded,
                                                      "Resource is not in Ready state",
                                                      duct::ErrorSubsystem::Resource);
    }

    return Result<std::reference_wrapper<T>>::Ok(std::ref(static_cast<T&>(*slot.base)));
}

template <typename T>
auto Registry::Get(Handle<T> handle) const -> Result<std::reference_wrapper<const T>> {
    CheckOwnerThread();

    static_assert(std::is_base_of_v<Resource, T>, "Resource type T must inherit from ResourceBase");

    if (handle.IsNull()) {
        return Result<std::reference_wrapper<const T>>::Err(
            ErrorCode::ResourceNotFound, "Handle is null", duct::ErrorSubsystem::Resource);
    }

    auto slotResult = ValidateHandle(handle.index, handle.generation);
    if (!slotResult) {
        return Result<std::reference_wrapper<const T>>::Err(std::move(slotResult).TakeError());
    }

    std::uint32_t slotIdx = std::move(slotResult).Unwrap();
    const Slot& slot = slots_[slotIdx];

    if (slot.base->GetTypeHash() != Traits<T>::GetTypeHash()) {
        return Result<std::reference_wrapper<const T>>::Err(
            ErrorCode::ResourceTypeMismatch, "Handle type does not match stored resource type",
            duct::ErrorSubsystem::Resource);
    }

    if (!slot.base->IsReady()) {
        return Result<std::reference_wrapper<const T>>::Err(ErrorCode::ResourceNotLoaded,
                                                            "Resource is not in Ready state",
                                                            duct::ErrorSubsystem::Resource);
    }

    return Result<std::reference_wrapper<const T>>::Ok(
        std::cref(static_cast<const T&>(*slot.base)));
}

template <typename T> auto Registry::IsValid(Handle<T> handle) const noexcept -> bool {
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

    return slot.base->GetTypeHash() == Traits<T>::GetTypeHash() && slot.base->IsReady();
}

template <typename T> auto Registry::Retain(Handle<T> handle) -> Result<void> {
    auto resource = Get(handle);
    if (resource.IsErr())
        return Result<void>::Err(std::move(resource).TakeError());
    resource.Unwrap().get().AddRef();
    return Result<void>::Ok();
}

template <typename T> auto Registry::Unload(Handle<T> handle) -> Result<void> {
    CheckOwnerThread();

    static_assert(std::is_base_of_v<Resource, T>, "Resource type T must inherit from ResourceBase");

    if (handle.IsNull()) {
        return Result<void>::Err(ErrorCode::ResourceNotFound, "Handle is null",
                                 duct::ErrorSubsystem::Resource);
    }

    auto slotResult = ValidateHandle(handle.index, handle.generation);
    if (!slotResult) {
        return Result<void>::Err(std::move(slotResult).TakeError());
    }

    std::uint32_t slotIdx = std::move(slotResult).Unwrap();
    Slot& slot = slots_[slotIdx];

    if (slot.base->GetTypeHash() != Traits<T>::GetTypeHash()) {
        return Result<void>::Err(ErrorCode::ResourceTypeMismatch,
                                 "Handle type does not match stored resource type",
                                 duct::ErrorSubsystem::Resource);
    }

    if (!slot.base->IsReady()) {
        return Result<void>::Err(ErrorCode::ResourceNotLoaded, "Resource is not in Ready state",
                                 duct::ErrorSubsystem::Resource);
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
        ++unloadedCount_;
    }

    return Result<void>::Ok();
}

} // namespace duct::resource
