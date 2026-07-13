#pragma once

#include "engine/core/error/result.h"
#include "engine/resource/resource_handle.h"
#include "engine/resource/resource_load_request.h"
#include "engine/resource/resource_load_status.h"
#include "engine/resource/resource_traits.h"

#include <cstdint>
#include <optional>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

#if defined(DUCT_DEBUG) || defined(DUCT_DEVELOPMENT)
#include <thread>
#endif

namespace duct::resource {

class AssetRegistry;
class ResourceRegistry;

/// v0 limitation: the queue tracks Ready state independently of ResourceRegistry.
/// If the caller unloads the resource handle, GetProgress still returns Ready.
/// Future async implementations should reconcile with registry state.
class ResourceLoadQueue {
  public:
    explicit ResourceLoadQueue(ResourceRegistry& resources, const AssetRegistry& assets);

    ResourceLoadQueue(const ResourceLoadQueue&) = delete;
    ResourceLoadQueue& operator=(const ResourceLoadQueue&) = delete;
    ResourceLoadQueue(ResourceLoadQueue&&) = default;
    ResourceLoadQueue& operator=(ResourceLoadQueue&&) = default;

    [[nodiscard]] auto Submit(ResourceLoadRequest request) -> Result<ResourceLoadTicket>;
    [[nodiscard]] auto GetProgress(ResourceLoadTicket ticket) const -> Result<ResourceLoadProgress>;
    [[nodiscard]] auto Cancel(ResourceLoadTicket ticket) -> Result<void>;

    template <typename T>
    [[nodiscard]] auto GetReadyHandle(ResourceLoadTicket ticket) const -> Result<ResourceHandle<T>>;

    [[nodiscard]] auto DrainReady() -> Result<void>;

  private:
    struct StoredRequest {
        std::uint64_t ticketId = 0;
        ResourceLoadRequest request;
        ResourceLoadState state = ResourceLoadState::Pending;
        float progress01 = 0.0f;
        std::optional<duct::Error> error;
        std::uint64_t loadedTypeHash = 0;
    };

    using LoadCallback = Result<void> (*)(ResourceLoadQueue& queue, StoredRequest& stored);

    [[nodiscard]] auto FindRequest(ResourceLoadTicket ticket) -> StoredRequest*;
    [[nodiscard]] auto FindRequest(ResourceLoadTicket ticket) const -> const StoredRequest*;

    [[nodiscard]] auto LoadPendingRequest(StoredRequest& stored) -> Result<void>;
    void CheckOwnerThread() const;

    template <typename T> void RegisterDefaultLoader();

    template <typename T>
    [[nodiscard]] static auto LoadTypedRequest(ResourceLoadQueue& queue, StoredRequest& stored)
        -> Result<void>;

    ResourceRegistry* resources_ = nullptr;
    const AssetRegistry* assets_ = nullptr;
    std::vector<StoredRequest> requests_;
    std::unordered_map<std::uint64_t, std::size_t> ticketIndex_;
    std::unordered_map<std::uint64_t, LoadCallback> loaders_;
    std::uint64_t nextTicketId_ = 1;

#if defined(DUCT_DEBUG) || defined(DUCT_DEVELOPMENT)
    std::thread::id ownerThread_;
#endif
};

template <typename T>
auto ResourceLoadQueue::GetReadyHandle(ResourceLoadTicket ticket) const
    -> Result<ResourceHandle<T>> {
    CheckOwnerThread();

    const auto* stored = FindRequest(ticket);
    if (!stored) {
        return Result<ResourceHandle<T>>::Err(duct::ErrorCode::InvalidData,
                                              "GetReadyHandle: invalid or unknown ticket",
                                              duct::ErrorSubsystem::Resource);
    }

    if (stored->state == ResourceLoadState::Cancelled) {
        return Result<ResourceHandle<T>>::Err(duct::ErrorCode::InvalidData,
                                              "GetReadyHandle: request was cancelled",
                                              duct::ErrorSubsystem::Resource);
    }

    if (stored->state == ResourceLoadState::Failed) {
        if (!stored->error.has_value()) {
            return Result<ResourceHandle<T>>::Err(
                duct::ErrorCode::InvalidState,
                "GetReadyHandle: failed request has no recorded error",
                duct::ErrorSubsystem::Resource);
        }
        return Result<ResourceHandle<T>>::Err(duct::Error(*stored->error));
    }

    if (stored->state != ResourceLoadState::Ready) {
        return Result<ResourceHandle<T>>::Err(duct::ErrorCode::InvalidData,
                                              "GetReadyHandle: request is not ready",
                                              duct::ErrorSubsystem::Resource);
    }

    if (stored->request.expectedTypeHash != ResourceTraits<T>::GetTypeHash() ||
        stored->loadedTypeHash != ResourceTraits<T>::GetTypeHash()) {
        return Result<ResourceHandle<T>>::Err(
            duct::ErrorCode::ResourceTypeMismatch,
            "GetReadyHandle: requested type does not match loaded resource type",
            duct::ErrorSubsystem::Resource);
    }

    auto pathResult = assets_->GetPath(stored->request.assetId);
    if (!pathResult) {
        return Result<ResourceHandle<T>>::Err(std::move(pathResult).TakeError());
    }
    return resources_->FindLoaded<T>(std::move(pathResult).Unwrap());
}

} // namespace duct::resource
