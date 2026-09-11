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
class Registry;

/// v0 limitation: the queue tracks Ready state independently of ResourceRegistry.
/// If the caller unloads the resource handle, GetProgress still returns Ready.
/// Future async implementations should reconcile with registry state.
class LoadQueue {
  public:
    explicit LoadQueue(Registry& resources, const AssetRegistry& assets);

    LoadQueue(const LoadQueue&) = delete;
    LoadQueue& operator=(const LoadQueue&) = delete;
    LoadQueue(LoadQueue&&) = default;
    LoadQueue& operator=(LoadQueue&&) = default;

    [[nodiscard]] auto Submit(LoadRequest request) -> Result<LoadTicket>;
    [[nodiscard]] auto GetProgress(LoadTicket ticket) const -> Result<LoadProgress>;
    [[nodiscard]] auto Cancel(LoadTicket ticket) -> Result<void>;

    template <typename T>
    [[nodiscard]] auto GetReadyHandle(LoadTicket ticket) const -> Result<Handle<T>>;

    [[nodiscard]] auto DrainReady() -> Result<void>;

  private:
    struct StoredRequest {
        std::uint64_t ticketId = 0;
        LoadRequest request;
        LoadState state = LoadState::Pending;
        float progress01 = 0.0f;
        std::optional<duct::Error> error;
        std::uint64_t loadedTypeHash = 0;
    };

    using LoadCallback = Result<void> (*)(LoadQueue& queue, StoredRequest& stored);

    [[nodiscard]] auto FindRequest(LoadTicket ticket) -> StoredRequest*;
    [[nodiscard]] auto FindRequest(LoadTicket ticket) const -> const StoredRequest*;

    [[nodiscard]] auto LoadPendingRequest(StoredRequest& stored) -> Result<void>;
    void CheckOwnerThread() const;

    template <typename T> void RegisterDefaultLoader();

    template <typename T>
    [[nodiscard]] static auto LoadTypedRequest(LoadQueue& queue, StoredRequest& stored)
        -> Result<void>;

    Registry* resources_ = nullptr;
    const AssetRegistry* assets_ = nullptr;
    std::vector<StoredRequest> requests_;
    std::unordered_map<std::uint64_t, std::size_t> ticketIndex_;
    std::unordered_map<std::uint64_t, LoadCallback> loaders_;
    std::uint64_t nextTicketId_ = 1;

#if defined(DUCT_DEBUG) || defined(DUCT_DEVELOPMENT)
    std::thread::id ownerThread_;
#endif
};

template <typename T> auto LoadQueue::GetReadyHandle(LoadTicket ticket) const -> Result<Handle<T>> {
    CheckOwnerThread();

    const auto* stored = FindRequest(ticket);
    if (!stored) {
        return Result<Handle<T>>::Err(duct::ErrorCode::InvalidData,
                                      "GetReadyHandle: invalid or unknown ticket",
                                      duct::ErrorSubsystem::Resource);
    }

    if (stored->state == LoadState::Cancelled) {
        return Result<Handle<T>>::Err(duct::ErrorCode::InvalidData,
                                      "GetReadyHandle: request was cancelled",
                                      duct::ErrorSubsystem::Resource);
    }

    if (stored->state == LoadState::Failed) {
        if (!stored->error.has_value()) {
            return Result<Handle<T>>::Err(duct::ErrorCode::InvalidState,
                                          "GetReadyHandle: failed request has no recorded error",
                                          duct::ErrorSubsystem::Resource);
        }
        return Result<Handle<T>>::Err(duct::Error(*stored->error));
    }

    if (stored->state != LoadState::Ready) {
        return Result<Handle<T>>::Err(duct::ErrorCode::InvalidData,
                                      "GetReadyHandle: request is not ready",
                                      duct::ErrorSubsystem::Resource);
    }

    if (stored->request.expectedTypeHash != Traits<T>::GetTypeHash() ||
        stored->loadedTypeHash != Traits<T>::GetTypeHash()) {
        return Result<Handle<T>>::Err(
            duct::ErrorCode::ResourceTypeMismatch,
            "GetReadyHandle: requested type does not match loaded resource type",
            duct::ErrorSubsystem::Resource);
    }

    return assets_->GetPath(stored->request.assetId).AndThen([&](auto path) {
        return resources_->FindLoaded<T>(std::move(path));
    });
}

} // namespace duct::resource
