#pragma once

#include "engine/core/error/result_macros.h"
#include "engine/resource/asset_registry.h"
#include "engine/resource/resource_registry.h"
#include "engine/resource/resource_types/mesh_resource.h"

namespace duct::resource {

// The slot is keyed by the manifest identity, not by the mutable VFS locator.
// Plain path-based resource loading still uses its original keys and lifetime contract.
[[nodiscard]] inline auto MeshArtifactKey(core::ArtifactId artifact) -> std::string {
    return "/@mesh-artifact/" + core::FormatGuid(artifact);
}

// The caller owns the returned reference. Only this loader publishes to the mesh-artifact
// namespace, and only after decoding bytes from the currently registered manifest locator.
[[nodiscard]] inline auto LoadMeshArtifact(core::AssetId asset, const AssetRegistry& assets,
                                           Registry& resources) -> Result<Handle<MeshResource>> {
    DUCT_TRY_ASSIGN(auto type, assets.GetRegisteredTypeHash(asset));
    DUCT_TRY_ASSIGN(auto artifact, assets.GetRegisteredArtifact(asset));
    if (type != Traits<MeshResource>::GetTypeHash() || artifact.IsNull()) {
        return Result<Handle<MeshResource>>::Err(ErrorCode::InvalidData,
                                                 "Mesh load requires a manifest mesh artifact",
                                                 ErrorSubsystem::Resource);
    }
    const auto key = MeshArtifactKey(artifact);
    auto existing = resources.FindLoaded<MeshResource>(key);
    if (existing.IsOk())
        return resources.Load<MeshResource>(key); // Add a reference to the loaded version.
    if (existing.GetError().Code() != ErrorCode::ResourceNotFound)
        return Result<Handle<MeshResource>>::Err(std::move(existing).TakeError());
    DUCT_TRY_ASSIGN(auto path, assets.GetPath(asset));
    DUCT_TRY_ASSIGN(auto bytes, resources.GetVFS().ReadBinary(path));
    DUCT_TRY_ASSIGN(auto mesh, Traits<MeshResource>::LoadFromBytes(bytes));
    return resources.RegisterLoaded(key, std::move(mesh));
}

} // namespace duct::resource
