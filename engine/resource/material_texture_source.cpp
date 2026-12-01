#include "engine/resource/material_texture_source.h"

#include "engine/core/error/result_macros.h"
#include "engine/core/identity/guid.h"
#include "engine/resource/asset_registry.h"
#include "engine/resource/resource_registry.h"

#include <algorithm>
#include <array>
#include <string_view>
#include <utility>

namespace duct::resource {
namespace {

[[nodiscard]] auto TextureArtifact(const AssetRegistry& assets, core::AssetId asset)
    -> Result<core::ArtifactId> {
    DUCT_TRY_ASSIGN(const auto type, assets.GetRegisteredTypeHash(asset));
    if (type != Traits<TextureResource>::GetTypeHash()) {
        return Result<core::ArtifactId>::Err(ErrorCode::ResourceTypeMismatch,
                                             "Material map is not registered as a texture",
                                             ErrorSubsystem::Resource);
    }
    return assets.GetRegisteredArtifact(asset);
}

struct LeaseKey {
    static constexpr std::string_view kPrefix = "/material-texture-source/";
    static constexpr auto kArtifactOffset = kPrefix.size() + core::kGuidTextSize + 1;
    std::array<char, kArtifactOffset + core::kGuidTextSize> text;

    LeaseKey(core::AssetId asset, core::ArtifactId artifact) noexcept {
        std::ranges::copy(kPrefix, text.begin());
        auto key = std::span(text);
        core::WriteGuid(asset.ToGuid(), key.subspan<kPrefix.size(), core::kGuidTextSize>());
        text[kArtifactOffset - 1] = '/';
        core::WriteGuid(artifact.ToGuid(), key.subspan<kArtifactOffset, core::kGuidTextSize>());
    }

    [[nodiscard]] auto View() const noexcept -> std::string_view {
        return {text.data(), text.size()};
    }
};

} // namespace

MaterialTextureSource::MaterialTextureSource(core::AssetId asset, core::ArtifactId artifact,
                                             std::filesystem::path file)
    : Resource(TypeHash("duct.resource.MaterialTextureSource")), asset_(asset), artifact_(artifact),
      file_(std::move(file)) {}

auto AcquireMaterialTexture(Registry& resources, const AssetRegistry& assets, core::AssetId asset)
    -> Result<MaterialTextureLease> {
    DUCT_TRY_ASSIGN(const auto artifact, TextureArtifact(assets, asset));
    DUCT_TRY_ASSIGN(const auto uri, assets.GetPath(asset));
    if (artifact.IsNull()) {
        // Generated or explicitly registered textures have no published file version.
        DUCT_TRY_ASSIGN(const auto full, resources.Load<TextureResource>(uri));
        return Result<MaterialTextureLease>::Ok(full);
    }
    const auto key = LeaseKey(asset, artifact);
    auto existing = resources.FindLoaded<MaterialTextureSource>(key.View());
    if (existing.IsOk()) {
        DUCT_TRY(resources.Retain(existing.Unwrap()));
        return Result<MaterialTextureLease>::Ok(existing.Unwrap());
    }
    if (existing.GetError().Code() != ErrorCode::ResourceNotFound)
        return Result<MaterialTextureLease>::Err(std::move(existing).TakeError());
    DUCT_TRY_ASSIGN(auto file, resources.GetVFS().ResolveFile(uri));
    // Reject a missing header without opening the stream on the owner thread.
    std::error_code fileError;
    const auto fileBytes = std::filesystem::file_size(file, fileError);
    if (fileError)
        return Result<MaterialTextureLease>::Err(
            ErrorCode::PlatformFailure, "Cannot size material texture: " + fileError.message(),
            ErrorSubsystem::Resource);
    if (fileBytes < kTextureFileHeaderBytes)
        return Result<MaterialTextureLease>::Err(ErrorCode::InvalidData,
                                                 "Material texture has no complete DTEX header",
                                                 ErrorSubsystem::Resource);
    DUCT_TRY_ASSIGN(const auto source,
                    resources.RegisterLoaded(
                        key.View(), MaterialTextureSource(asset, artifact, std::move(file))));
    return Result<MaterialTextureLease>::Ok(source);
}

auto FindMaterialTexture(const Registry& resources, const AssetRegistry& assets,
                         core::AssetId asset) -> Result<MaterialTextureLease> {
    DUCT_TRY_ASSIGN(const auto artifact, TextureArtifact(assets, asset));
    if (!artifact.IsNull()) {
        auto file = resources.FindLoaded<MaterialTextureSource>(LeaseKey(asset, artifact).View());
        if (file.IsOk())
            return Result<MaterialTextureLease>::Ok(file.Unwrap());
        if (file.GetError().Code() != ErrorCode::ResourceNotFound)
            return Result<MaterialTextureLease>::Err(std::move(file).TakeError());
    }
    DUCT_TRY_ASSIGN(const auto uri, assets.GetPath(asset));
    DUCT_TRY_ASSIGN(const auto full, resources.FindLoaded<TextureResource>(uri));
    return Result<MaterialTextureLease>::Ok(full);
}

auto MaterialTextureLookup::Find(core::AssetId asset) -> Result<MaterialTextureLease> {
    if (const auto found = leases_.find(asset); found != leases_.end())
        return Result<MaterialTextureLease>::Ok(found->second);
    DUCT_TRY_ASSIGN(const auto lease, FindMaterialTexture(resources_, assets_, asset));
    leases_.emplace(asset, lease);
    return Result<MaterialTextureLease>::Ok(lease);
}

} // namespace duct::resource
