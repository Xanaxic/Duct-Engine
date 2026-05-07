#pragma once

#include "engine/core/error/error_code.h"
#include "engine/core/error/result.h"
#include "engine/resource/asset_registry.h"
#include "engine/resource/resource_handle.h"
#include "engine/resource/resource_ref.h"
#include "engine/resource/resource_registry.h"
#include "engine/resource/resource_traits.h"

#include <string>
#include <string_view>

namespace duct::resource {

template <typename T>
[[nodiscard]] auto ResolveRef(const ResourceRef<T>& ref, const AssetRegistry& assets,
                              ResourceRegistry& resources) -> Result<ResourceHandle<T>> {
    if (ref.IsNull()) {
        return Result<ResourceHandle<T>>::Err(ErrorCode::InvalidData, "Resource ref is null");
    }

    auto cached = ref.GetCachedHandle();

    if (!cached.IsNull()) {
        if (resources.IsValid<T>(cached)) {
            return Result<ResourceHandle<T>>::Ok(cached);
        }
        ref.InvalidateCache();
    }

    auto typeResult = assets.GetRegisteredTypeHash(ref.assetId);
    if (!typeResult) {
        return Result<ResourceHandle<T>>::Err(typeResult.GetError(),
                                              std::string(typeResult.GetMessage()));
    }

    if (typeResult.Unwrap() != ResourceTraits<T>::GetTypeHash()) {
        return Result<ResourceHandle<T>>::Err(ErrorCode::ResourceTypeMismatch,
                                              "Asset type hash does not match ResourceTraits<T>");
    }

    auto pathResult = assets.GetPath(ref.assetId);
    if (!pathResult) {
        return Result<ResourceHandle<T>>::Err(pathResult.GetError(),
                                              std::string(pathResult.GetMessage()));
    }
    std::string_view path = std::move(pathResult).Unwrap();

    auto foundResult = resources.FindLoaded<T>(path);
    if (foundResult) {
        auto handle = std::move(foundResult).Unwrap();
        ref.CacheHandle(handle);
        return Result<ResourceHandle<T>>::Ok(handle);
    }
    if (foundResult.GetError() != ErrorCode::ResourceNotFound) {
        return Result<ResourceHandle<T>>::Err(foundResult.GetError(),
                                              std::string(foundResult.GetMessage()));
    }

    auto loadResult = resources.Load<T>(path);
    if (!loadResult) {
        return Result<ResourceHandle<T>>::Err(loadResult.GetError(),
                                              std::string(loadResult.GetMessage()));
    }

    auto handle = std::move(loadResult).Unwrap();
    ref.CacheHandle(handle);
    return Result<ResourceHandle<T>>::Ok(handle);
}

} // namespace duct::resource
