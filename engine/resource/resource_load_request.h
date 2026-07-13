#pragma once

#include "engine/core/error/error_code.h"
#include "engine/core/error/result.h"
#include "engine/core/identity/asset_id.h"
#include "engine/resource/asset_manifest.h"
#include "engine/resource/asset_registry.h"
#include "engine/resource/resource_handle.h"
#include "engine/resource/resource_registry.h"
#include "engine/resource/resource_traits.h"

#include <cstdint>
#include <string>
#include <string_view>
#include <utility>

namespace duct::resource {

struct ResourceLoadRequest {
    duct::core::AssetId assetId{};
    std::uint64_t expectedTypeHash = 0;

    template <typename T>
    [[nodiscard]] static auto For(duct::core::AssetId id) noexcept -> ResourceLoadRequest {
        return {id, ResourceTraits<T>::GetTypeHash()};
    }

    [[nodiscard]] static auto FromMountedAsset(const ManifestMountedAsset& asset) noexcept
        -> ResourceLoadRequest {
        return {asset.assetId, asset.typeHash};
    }
};

template <typename T>
[[nodiscard]] auto LoadResourceNow(ResourceRegistry& resources, const AssetRegistry& assets,
                                   const ResourceLoadRequest& req) -> Result<ResourceHandle<T>> {
    if (req.assetId.IsNull()) {
        return Result<ResourceHandle<T>>::Err(ErrorCode::InvalidData,
                                              "ResourceLoadRequest has null AssetId",
                                              duct::ErrorSubsystem::Resource);
    }
    if (req.expectedTypeHash != ResourceTraits<T>::GetTypeHash()) {
        return Result<ResourceHandle<T>>::Err(
            ErrorCode::ResourceTypeMismatch,
            "ResourceLoadRequest typeHash does not match ResourceTraits<T>",
            duct::ErrorSubsystem::Resource);
    }

    auto typeResult = assets.GetRegisteredTypeHash(req.assetId);
    if (!typeResult) {
        return Result<ResourceHandle<T>>::Err(std::move(typeResult).TakeError());
    }
    if (typeResult.Unwrap() != ResourceTraits<T>::GetTypeHash()) {
        return Result<ResourceHandle<T>>::Err(
            ErrorCode::ResourceTypeMismatch,
            "Registered asset typeHash does not match ResourceTraits<T>",
            duct::ErrorSubsystem::Resource);
    }

    auto pathResult = assets.GetPath(req.assetId);
    if (!pathResult) {
        return Result<ResourceHandle<T>>::Err(std::move(pathResult).TakeError());
    }

    return resources.Load<T>(std::move(pathResult).Unwrap());
}

} // namespace duct::resource
