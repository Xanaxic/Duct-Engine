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
[[nodiscard]] auto ResolveRef(const Ref<T>& ref, const AssetRegistry& assets, Registry& resources)
    -> Result<Handle<T>> {
    if (ref.IsNull()) {
        return Result<Handle<T>>::Err(ErrorCode::InvalidData, "Resource ref is null",
                                      duct::ErrorSubsystem::Resource);
    }

    auto cached = ref.GetCachedHandle();

    if (!cached.IsNull()) {
        if (resources.IsValid<T>(cached)) {
            return Result<Handle<T>>::Ok(cached);
        }
        ref.InvalidateCache();
    }

    auto typeResult = assets.GetRegisteredTypeHash(ref.assetId);
    if (!typeResult) {
        return Result<Handle<T>>::Err(std::move(typeResult).TakeError());
    }

    if (typeResult.Unwrap() != Traits<T>::GetTypeHash()) {
        return Result<Handle<T>>::Err(ErrorCode::ResourceTypeMismatch,
                                      "Asset type hash does not match ResourceTraits<T>",
                                      duct::ErrorSubsystem::Resource);
    }

    auto pathResult = assets.GetPath(ref.assetId);
    if (!pathResult) {
        return Result<Handle<T>>::Err(std::move(pathResult).TakeError());
    }
    std::string_view path = std::move(pathResult).Unwrap();

    auto foundResult = resources.FindLoaded<T>(path);
    if (foundResult) {
        auto handle = std::move(foundResult).Unwrap();
        ref.CacheHandle(handle);
        return Result<Handle<T>>::Ok(handle);
    }
    if (foundResult.GetError().Code() != ErrorCode::ResourceNotFound) {
        return Result<Handle<T>>::Err(std::move(foundResult).TakeError());
    }

    // Load-fallback: only this branch AddRefs. The returned reference is owned by the
    // caller and must be paired with Unload; cache hits above and FindLoaded-based
    // resolution are borrows that add no reference. scene_renderer::FindLoadedResourceRef
    // is borrow-only and must stay that way.
    auto loadResult = resources.Load<T>(path);
    if (!loadResult) {
        return Result<Handle<T>>::Err(std::move(loadResult).TakeError());
    }

    auto handle = std::move(loadResult).Unwrap();
    ref.CacheHandle(handle);
    return Result<Handle<T>>::Ok(handle);
}

} // namespace duct::resource
