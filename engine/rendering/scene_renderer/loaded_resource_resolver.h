#pragma once

#include "engine/core/error/error_code.h"
#include "engine/core/error/result.h"
#include "engine/resource/asset_registry.h"
#include "engine/resource/mesh_artifact.h"
#include "engine/resource/resource_handle.h"
#include "engine/resource/resource_ref.h"
#include "engine/resource/resource_registry.h"
#include "engine/resource/resource_traits.h"

#include <string>
#include <string_view>

namespace duct::scene_renderer {

template <typename T>
[[nodiscard]] inline auto FindLoadedResourceRef(const duct::resource::Ref<T>& ref,
                                                const duct::resource::AssetRegistry& assets,
                                                duct::resource::Registry& resources)
    -> duct::Result<duct::resource::Handle<T>> {

    if (ref.IsNull()) {
        return duct::Result<duct::resource::Handle<T>>::Err(
            duct::ErrorCode::InvalidData, "Resource ref is null", duct::ErrorSubsystem::Rendering);
    }

    // Check cached handle.
    auto cached = ref.GetCachedHandle();
    if (!cached.IsNull()) {
        if (resources.IsValid<T>(cached)) {
            return duct::Result<duct::resource::Handle<T>>::Ok(cached);
        }
    }

    // Verify asset is registered with correct type.
    auto typeResult = assets.GetRegisteredTypeHash(ref.assetId);
    if (typeResult.IsErr()) {
        return duct::Result<duct::resource::Handle<T>>::Err(std::move(typeResult).TakeError());
    }
    if (typeResult.Unwrap() != duct::resource::Traits<T>::GetTypeHash()) {
        return duct::Result<duct::resource::Handle<T>>::Err(
            duct::ErrorCode::ResourceTypeMismatch,
            "Asset type hash does not match ResourceTraits<T>", duct::ErrorSubsystem::Rendering);
    }

    // Get path and find loaded resource.
    auto pathResult = assets.GetPath(ref.assetId);
    if (pathResult.IsErr()) {
        return duct::Result<duct::resource::Handle<T>>::Err(std::move(pathResult).TakeError());
    }
    std::string_view path = std::move(pathResult).Unwrap();

    // Borrow only. Do not Load here: this is the renderer path that requires the
    // resource to already be resident. ResolveRef in engine/resource is the
    // get-or-create entry; merging the two would silently load during draw.
    auto foundResult = resources.FindLoaded<T>(path);
    if (foundResult.IsErr()) {
        return duct::Result<duct::resource::Handle<T>>::Err(std::move(foundResult).TakeError());
    }

    auto handle = std::move(foundResult).Unwrap();
    ref.CacheHandle(handle);
    return duct::Result<duct::resource::Handle<T>>::Ok(handle);
}

// Classify resource-resolution failures: ResourceNotFound / ResourceNotLoaded means
// the resource is registered but not yet ready — skip the entity, not an error.
// All other codes (unregistered asset, ResourceTypeMismatch, data corruption, etc.)
// are hard failures that must be surfaced.
// Mirrors the private helper that was in scene_renderer.cpp; shared here so
// CullingSystem and SceneRenderer stay in sync on the classification rules.
[[nodiscard]] inline auto IsOptionalResourceMissing(duct::ErrorCode code) noexcept -> bool {
    return code == duct::ErrorCode::ResourceNotFound || code == duct::ErrorCode::ResourceNotLoaded;
}

struct LoadedSceneMesh {
    resource::Handle<resource::MeshResource> handle;
    core::ArtifactId artifact; // Null if the renderer is borrowing the original path cache.
};

[[nodiscard]] inline auto FindLoadedSceneMesh(const resource::Ref<resource::MeshResource>& ref,
                                              const resource::AssetRegistry& assets,
                                              resource::Registry& resources,
                                              bool useManifestGeneration)
    -> Result<LoadedSceneMesh> {
    if (useManifestGeneration) {
        auto artifact = assets.GetRegisteredArtifact(ref.assetId);
        if (artifact.IsOk() && !artifact.Unwrap().IsNull()) {
            auto current = resources.FindLoaded<resource::MeshResource>(
                resource::MeshArtifactKey(artifact.Unwrap()));
            if (current.IsOk()) {
                ref.CacheHandle(current.Unwrap());
                return Result<LoadedSceneMesh>::Ok({current.Unwrap(), artifact.Unwrap()});
            }
            if (!IsOptionalResourceMissing(current.GetError().Code()))
                return Result<LoadedSceneMesh>::Err(std::move(current).TakeError());
        }
    }
    // A path-cache handle can still be drawn, but it does not prove the current mesh generation.
    DUCT_TRY_ASSIGN(auto mesh, FindLoadedResourceRef(ref, assets, resources));
    return Result<LoadedSceneMesh>::Ok({mesh, {}});
}

} // namespace duct::scene_renderer
