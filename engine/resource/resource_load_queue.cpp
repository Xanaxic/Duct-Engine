#include "engine/resource/resource_load_queue.h"

#include "engine/resource/asset_registry.h"
#include "engine/resource/resource_registry.h"
#include "engine/resource/resource_types/environment_resource.h"
#include "engine/resource/resource_types/material_resource.h"
#include "engine/resource/resource_types/mesh_resource.h"
#include "engine/resource/resource_types/raw_data.h"
#include "engine/resource/resource_types/texture_resource.h"

#include "engine/core/error/assert.h"

#include <utility>

namespace duct::resource {

template <typename T> void ResourceLoadQueue::RegisterDefaultLoader() {
    loaders_.emplace(ResourceTraits<T>::GetTypeHash(), &ResourceLoadQueue::LoadTypedRequest<T>);
}

template <typename T>
auto ResourceLoadQueue::LoadTypedRequest(ResourceLoadQueue& queue, StoredRequest& stored)
    -> Result<void> {
    auto result = LoadResourceNow<T>(*queue.resources_, *queue.assets_, stored.request);
    if (result.IsErr()) {
        return Result<void>::Err(std::move(result).TakeError());
    }

    stored.loadedTypeHash = ResourceTraits<T>::GetTypeHash();
    stored.state = ResourceLoadState::Ready;
    stored.progress01 = 1.0f;
    stored.error.reset();
    return Result<void>::Ok();
}

ResourceLoadQueue::ResourceLoadQueue(ResourceRegistry& resources, const AssetRegistry& assets)
    : resources_(&resources), assets_(&assets)
#if defined(DUCT_DEBUG) || defined(DUCT_DEVELOPMENT)
      ,
      ownerThread_(std::this_thread::get_id())
#endif
{
    RegisterDefaultLoader<RawData>();
    RegisterDefaultLoader<MeshResource>();
    RegisterDefaultLoader<MaterialResource>();
    RegisterDefaultLoader<TextureResource>();
    RegisterDefaultLoader<EnvironmentResource>();
}

auto ResourceLoadQueue::Submit(ResourceLoadRequest request) -> Result<ResourceLoadTicket> {
    CheckOwnerThread();

    if (request.assetId.IsNull()) {
        return Result<ResourceLoadTicket>::Err(duct::ErrorCode::InvalidData,
                                               "Submit: request has null AssetId",
                                               duct::ErrorSubsystem::Resource);
    }
    if (request.expectedTypeHash == 0) {
        return Result<ResourceLoadTicket>::Err(duct::ErrorCode::InvalidData,
                                               "Submit: request has zero typeHash",
                                               duct::ErrorSubsystem::Resource);
    }

    std::uint64_t id = nextTicketId_++;
    StoredRequest stored;
    stored.ticketId = id;
    stored.request = request;
    const std::size_t requestIndex = requests_.size();
    requests_.push_back(std::move(stored));
    ticketIndex_.emplace(id, requestIndex);

    return Result<ResourceLoadTicket>::Ok(ResourceLoadTicket{id});
}

auto ResourceLoadQueue::GetProgress(ResourceLoadTicket ticket) const
    -> Result<ResourceLoadProgress> {
    CheckOwnerThread();

    const auto* stored = FindRequest(ticket);
    if (!stored) {
        return Result<ResourceLoadProgress>::Err(duct::ErrorCode::InvalidData,
                                                 "GetProgress: invalid or unknown ticket",
                                                 duct::ErrorSubsystem::Resource);
    }

    ResourceLoadProgress progress;
    progress.state = stored->state;
    progress.assetId = stored->request.assetId;
    progress.progress01 = stored->progress01;
    progress.error = stored->error;
    return Result<ResourceLoadProgress>::Ok(progress);
}

auto ResourceLoadQueue::Cancel(ResourceLoadTicket ticket) -> Result<void> {
    CheckOwnerThread();

    auto* stored = FindRequest(ticket);
    if (!stored) {
        return Result<void>::Err(duct::ErrorCode::InvalidData, "Cancel: invalid or unknown ticket",
                                 duct::ErrorSubsystem::Resource);
    }

    if (stored->state == ResourceLoadState::Ready ||
        stored->state == ResourceLoadState::Cancelled ||
        stored->state == ResourceLoadState::Failed) {
        return Result<void>::Ok();
    }

    stored->state = ResourceLoadState::Cancelled;
    stored->progress01 = 0.0f;
    return Result<void>::Ok();
}

auto ResourceLoadQueue::DrainReady() -> Result<void> {
    CheckOwnerThread();

    for (auto& stored : requests_) {
        if (stored.state != ResourceLoadState::Pending) {
            continue;
        }

        auto loadResult = LoadPendingRequest(stored);
        if (loadResult.IsErr()) {
            stored.state = ResourceLoadState::Failed;
            stored.progress01 = 0.0f;
            stored.error = std::move(loadResult).TakeError();
        }
    }

    return Result<void>::Ok();
}

auto ResourceLoadQueue::FindRequest(ResourceLoadTicket ticket) -> StoredRequest* {
    auto it = ticketIndex_.find(ticket.id);
    if (it == ticketIndex_.end() || it->second >= requests_.size()) {
        return nullptr;
    }

    auto& stored = requests_[it->second];
    return stored.ticketId == ticket.id ? &stored : nullptr;
}

auto ResourceLoadQueue::FindRequest(ResourceLoadTicket ticket) const -> const StoredRequest* {
    auto it = ticketIndex_.find(ticket.id);
    if (it == ticketIndex_.end() || it->second >= requests_.size()) {
        return nullptr;
    }

    const auto& stored = requests_[it->second];
    return stored.ticketId == ticket.id ? &stored : nullptr;
}

auto ResourceLoadQueue::LoadPendingRequest(StoredRequest& stored) -> Result<void> {
    stored.state = ResourceLoadState::LoadingCpu;
    stored.progress01 = 0.5f;

    auto loaderIt = loaders_.find(stored.request.expectedTypeHash);
    if (loaderIt != loaders_.end()) {
        return loaderIt->second(*this, stored);
    }

    return Result<void>::Err(duct::ErrorCode::InvalidData,
                             "LoadPendingRequest: unsupported resource type hash",
                             duct::ErrorSubsystem::Resource);
}

void ResourceLoadQueue::CheckOwnerThread() const {
#if defined(DUCT_DEBUG) || defined(DUCT_DEVELOPMENT)
    DUCT_ASSERT(std::this_thread::get_id() == ownerThread_,
                "ResourceLoadQueue: cross-thread access detected");
#else
    (void)this;
#endif
}

} // namespace duct::resource
