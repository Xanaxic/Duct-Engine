#pragma once

#include "engine/core/error/result.h"
#include "engine/resource/asset_registry.h"
#include "engine/resource/resource_handle.h"
#include "engine/resource/resource_ref.h"
#include "engine/resource/resource_registry.h"
#include "engine/resource/resource_traits.h"

#include <string>
#include <string_view>

namespace duct::scene_renderer {

template <typename T>
[[nodiscard]] inline auto FindLoadedResourceRef(const duct::resource::ResourceRef<T>& ref,
                                                const duct::resource::AssetRegistry& assets,
                                                duct::resource::ResourceRegistry& resources)
    -> duct::Result<duct::resource::ResourceHandle<T>> {

    if (ref.IsNull()) {
        return duct::Result<duct::resource::ResourceHandle<T>>::Err(
            duct::ErrorCode::InvalidData, "Resource ref is null", duct::ErrorSubsystem::Rendering);
    }

    // Check cached handle.
    auto cached = ref.GetCachedHandle();
    if (!cached.IsNull()) {
        if (resources.IsValid<T>(cached)) {
            return duct::Result<duct::resource::ResourceHandle<T>>::Ok(cached);
        }
    }

    // Verify asset is registered with correct type.
    auto typeResult = assets.GetRegisteredTypeHash(ref.assetId);
    if (typeResult.IsErr()) {
        return duct::Result<duct::resource::ResourceHandle<T>>::Err(
            std::move(typeResult).TakeError());
    }
    if (typeResult.Unwrap() != duct::resource::ResourceTraits<T>::GetTypeHash()) {
        return duct::Result<duct::resource::ResourceHandle<T>>::Err(
            duct::ErrorCode::ResourceTypeMismatch,
            "Asset type hash does not match ResourceTraits<T>", duct::ErrorSubsystem::Rendering);
    }

    // Get path and find loaded resource.
    auto pathResult = assets.GetPath(ref.assetId);
    if (pathResult.IsErr()) {
        return duct::Result<duct::resource::ResourceHandle<T>>::Err(
            std::move(pathResult).TakeError());
    }
    std::string_view path = std::move(pathResult).Unwrap();

    auto foundResult = resources.FindLoaded<T>(path);
    if (foundResult.IsErr()) {
        return duct::Result<duct::resource::ResourceHandle<T>>::Err(
            std::move(foundResult).TakeError());
    }

    auto handle = std::move(foundResult).Unwrap();
    ref.CacheHandle(handle);
    return duct::Result<duct::resource::ResourceHandle<T>>::Ok(handle);
}

template <typename T>
[[nodiscard]] inline auto FindLoadedMeshResource(const duct::resource::ResourceRef<T>& ref,
                                                 const duct::resource::AssetRegistry& assets,
                                                 duct::resource::ResourceRegistry& resources)
    -> duct::Result<duct::resource::ResourceHandle<T>> {
    return FindLoadedResourceRef<T>(ref, assets, resources);
}

} // namespace duct::scene_renderer
