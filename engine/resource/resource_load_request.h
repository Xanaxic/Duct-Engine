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

struct LoadRequest {
    duct::core::AssetId assetId{};
    std::uint64_t expectedTypeHash = 0;

    template <typename T>
    [[nodiscard]] static auto For(duct::core::AssetId id) noexcept -> LoadRequest {
        return {id, Traits<T>::GetTypeHash()};
    }

    [[nodiscard]] static auto FromMountedAsset(const ManifestMountedAsset& asset) noexcept
        -> LoadRequest {
        return {asset.assetId, asset.typeHash};
    }
};

template <typename T>
[[nodiscard]] auto LoadResourceNow(Registry& resources, const AssetRegistry& assets,
                                   const LoadRequest& req) -> Result<Handle<T>> {
    if (req.assetId.IsNull()) {
        return Result<Handle<T>>::Err(ErrorCode::InvalidData,
                                      "ResourceLoadRequest has null AssetId",
                                      duct::ErrorSubsystem::Resource);
    }
    if (req.expectedTypeHash != Traits<T>::GetTypeHash()) {
        return Result<Handle<T>>::Err(
            ErrorCode::ResourceTypeMismatch,
            "ResourceLoadRequest typeHash does not match ResourceTraits<T>",
            duct::ErrorSubsystem::Resource);
    }

    auto typeResult = assets.GetRegisteredTypeHash(req.assetId);
    if (!typeResult) {
        return Result<Handle<T>>::Err(std::move(typeResult).TakeError());
    }
    if (typeResult.Unwrap() != Traits<T>::GetTypeHash()) {
        return Result<Handle<T>>::Err(ErrorCode::ResourceTypeMismatch,
                                      "Registered asset typeHash does not match ResourceTraits<T>",
                                      duct::ErrorSubsystem::Resource);
    }

    return assets.GetPath(req.assetId).AndThen([&](auto path) {
        return resources.Load<T>(std::move(path));
    });
}

} // namespace duct::resource
