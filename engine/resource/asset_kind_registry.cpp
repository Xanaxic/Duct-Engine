#include "engine/resource/asset_kind_registry.h"

#include "engine/core/error/assert.h"
#include "engine/core/error/result_macros.h"
#include "engine/resource/resource_file_extensions.h"
#include "engine/resource/resource_types/environment_resource.h"
#include "engine/resource/resource_types/irradiance_volume_resource.h"
#include "engine/resource/resource_types/lightmap_resource.h"
#include "engine/resource/resource_types/material_resource.h"
#include "engine/resource/resource_types/mesh_resource.h"
#include "engine/resource/resource_types/reflection_probe_resource.h"
#include "engine/resource/resource_types/texture_resource.h"

#include <utility>

namespace duct::resource {

auto AssetKindRegistry::Register(AssetKindDescriptor descriptor) -> Result<void> {
    if (frozen_) {
        return Result<void>::Err(ErrorCode::InvalidState, "Asset kind registry is frozen",
                                 ErrorSubsystem::Asset);
    }
    if (descriptor.id.value.empty() || descriptor.displayName.empty() ||
        descriptor.fileExtension.size() < 2 || descriptor.fileExtension.front() != '.' ||
        descriptor.typeName.empty() || descriptor.typeHash == 0) {
        return Result<void>::Err(ErrorCode::InvalidData, "Invalid asset kind descriptor",
                                 ErrorSubsystem::Asset);
    }
    const auto id = descriptor.id.value;
    if (!descriptors_.emplace(id, std::move(descriptor)).second) {
        return Result<void>::Err(ErrorCode::AlreadyExists, "Duplicate asset kind '" + id + "'",
                                 ErrorSubsystem::Asset);
    }
    return Result<void>::Ok();
}

auto AssetKindRegistry::Find(const AssetKindId& id) const
    -> Result<std::reference_wrapper<const AssetKindDescriptor>> {
    if (!frozen_) {
        return Result<std::reference_wrapper<const AssetKindDescriptor>>::Err(
            ErrorCode::InvalidState, "Asset kind registry must be frozen before use",
            ErrorSubsystem::Asset);
    }
    const auto found = descriptors_.find(id.value);
    if (found == descriptors_.end()) {
        return Result<std::reference_wrapper<const AssetKindDescriptor>>::Err(
            ErrorCode::InvalidData, "unknown kind '" + id.value + "'", ErrorSubsystem::Asset);
    }
    return Result<std::reference_wrapper<const AssetKindDescriptor>>::Ok(std::cref(found->second));
}

auto AssetKindRegistry::Parse(std::string_view id) const -> Result<AssetKindId> {
    DUCT_TRY_ASSIGN(auto descriptor, Find(AssetKindId{std::string(id)}));
    return Result<AssetKindId>::Ok(descriptor.get().id);
}

auto AssetKindRegistry::ResolveTypeHash(const AssetKindId& id, std::string_view typeName) const
    -> Result<std::uint64_t> {
    DUCT_TRY_ASSIGN(auto descriptor, Find(id));
    if (typeName != descriptor.get().typeName) {
        return Result<std::uint64_t>::Err(ErrorCode::InvalidData,
                                          "typeName does not match kind '" + id.value +
                                              "': " + std::string(typeName),
                                          ErrorSubsystem::Asset);
    }
    return Result<std::uint64_t>::Ok(descriptor.get().typeHash);
}

auto RegisterResourceAssetKinds(AssetKindRegistry& registry) -> Result<void> {
    const auto add = [&]<typename T>(const AssetKindId& id, std::string_view display,
                                     std::string_view extension,
                                     std::optional<std::string> prefix) {
        return registry.Register({id, std::string(display), std::string(extension),
                                  std::string(Traits<T>::GetTypeName()), Traits<T>::GetTypeHash(),
                                  std::move(prefix)});
    };
    DUCT_TRY(
        add.operator()<MeshResource>(asset_kind_ids::kMesh, "Static Mesh", kMeshFileExtension, ""));
    DUCT_TRY(add.operator()<MaterialResource>(asset_kind_ids::kMaterial, "Material",
                                              kMaterialFileExtension, "material"));
    const std::pair<AssetKindId, std::optional<std::string>> textureKinds[]{
        {asset_kind_ids::kBaseColorTexture, "albedo"},
        {asset_kind_ids::kNormalTexture, "normal"},
        {asset_kind_ids::kMetallicRoughnessTexture, "metallic_roughness"},
        {asset_kind_ids::kEmissiveTexture, "emissive"},
        {asset_kind_ids::kBuiltinTexture, std::nullopt},
        {asset_kind_ids::kOcclusionTexture, "occlusion"},
    };
    for (const auto& [id, prefix] : textureKinds) {
        DUCT_TRY(add.operator()<TextureResource>(id, "Texture", kTextureFileExtension, prefix));
    }
    DUCT_TRY(add.operator()<EnvironmentResource>(asset_kind_ids::kEnvironmentMap,
                                                 "HDRI Environment", kEnvironmentFileExtension,
                                                 std::string{}));
    return Result<void>::Ok();
}

auto DefaultAssetKinds() -> const AssetKindRegistry& {
    static const auto registry = [] {
        AssetKindRegistry result;
        auto core = RegisterResourceAssetKinds(result);
        if (core.IsErr())
            Fatal("AssetKinds", core.GetError().Message());
        auto reflections = RegisterReflectionProbeAssetKind(result);
        if (reflections.IsErr())
            Fatal("AssetKinds", reflections.GetError().Message());
        auto irradiance = RegisterIrradianceVolumeAssetKind(result);
        if (irradiance.IsErr())
            Fatal("AssetKinds", irradiance.GetError().Message());
        auto lightmap = RegisterLightmapAssetKind(result);
        if (lightmap.IsErr())
            Fatal("AssetKinds", lightmap.GetError().Message());
        result.Freeze();
        return result;
    }();
    return registry;
}

} // namespace duct::resource
