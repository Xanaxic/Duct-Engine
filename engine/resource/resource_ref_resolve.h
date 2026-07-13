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
        return Result<ResourceHandle<T>>::Err(ErrorCode::InvalidData, "Resource ref is null",
                                              duct::ErrorSubsystem::Resource);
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
        return Result<ResourceHandle<T>>::Err(std::move(typeResult).TakeError());
    }

    if (typeResult.Unwrap() != ResourceTraits<T>::GetTypeHash()) {
        return Result<ResourceHandle<T>>::Err(ErrorCode::ResourceTypeMismatch,
                                              "Asset type hash does not match ResourceTraits<T>",
                                              duct::ErrorSubsystem::Resource);
    }

    auto pathResult = assets.GetPath(ref.assetId);
    if (!pathResult) {
        return Result<ResourceHandle<T>>::Err(std::move(pathResult).TakeError());
    }
    std::string_view path = std::move(pathResult).Unwrap();

    auto foundResult = resources.FindLoaded<T>(path);
    if (foundResult) {
        auto handle = std::move(foundResult).Unwrap();
        ref.CacheHandle(handle);
        return Result<ResourceHandle<T>>::Ok(handle);
    }
    if (foundResult.GetError().Code() != ErrorCode::ResourceNotFound) {
        return Result<ResourceHandle<T>>::Err(std::move(foundResult).TakeError());
    }

    auto loadResult = resources.Load<T>(path);
    if (!loadResult) {
        return Result<ResourceHandle<T>>::Err(std::move(loadResult).TakeError());
    }

    auto handle = std::move(loadResult).Unwrap();
    ref.CacheHandle(handle);
    return Result<ResourceHandle<T>>::Ok(handle);
}

} // namespace duct::resource
