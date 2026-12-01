#pragma once

#include "engine/core/identity/artifact_id.h"
#include "engine/core/identity/asset_id.h"
#include "engine/resource/resource_handle.h"
#include "engine/resource/resource_types/texture_resource.h"

#include <filesystem>
#include <optional>
#include <unordered_map>
#include <variant>

namespace duct::resource {

class AssetRegistry;
class Registry;

// A Registry slot pins the resolved version, not a TextureResource with a shortened mip chain.
class MaterialTextureSource final : public Resource {
  public:
    MaterialTextureSource(core::AssetId asset, core::ArtifactId artifact,
                          std::filesystem::path file);

    [[nodiscard]] auto Asset() const noexcept -> core::AssetId { return asset_; }
    [[nodiscard]] auto Artifact() const noexcept -> core::ArtifactId { return artifact_; }
    [[nodiscard]] auto File() const noexcept -> const std::filesystem::path& { return file_; }

  private:
    core::AssetId asset_;
    core::ArtifactId artifact_;
    std::filesystem::path file_;
};

using MaterialTextureLease = std::variant<Handle<TextureResource>, Handle<MaterialTextureSource>>;

// Called on the Registry owner. A published file is resolved, not decoded. The caller owns
// one loaded reference and releases it through Registry::Unload.
[[nodiscard]] auto AcquireMaterialTexture(Registry& resources, const AssetRegistry& assets,
                                          core::AssetId asset) -> Result<MaterialTextureLease>;
// Non-owning lookup, used during extraction/prepare. An explicit full load remains independent.
[[nodiscard]] auto FindMaterialTexture(const Registry& resources, const AssetRegistry& assets,
                                       core::AssetId asset) -> Result<MaterialTextureLease>;

// Scope to one extraction or draw preparation. Cache identities, never physical images or
// upload readiness: both may change between views, and the next extraction sees new artifacts.
class MaterialTextureLookup {
  public:
    MaterialTextureLookup(const Registry& resources, const AssetRegistry& assets) noexcept
        : resources_(resources), assets_(assets) {}

    [[nodiscard]] auto Find(core::AssetId asset) -> Result<MaterialTextureLease>;

  private:
    const Registry& resources_;
    const AssetRegistry& assets_;
    std::unordered_map<core::AssetId, MaterialTextureLease, core::AssetIdHash> leases_;
};

struct MaterialTextureBand {
    std::uint32_t mip;
    std::uint32_t firstRow;
    std::uint32_t rowCount;
};

// Owner-thread port. Implementation owns the file and queued buffers until Close; a band
// is borrowed until ReleaseBand. Backpressure (no slot or no bytes) is not an I/O failure.
class MaterialTextureReader {
  public:
    using FileId = std::uint64_t;
    struct IoMetrics {
        std::uint64_t reservedBytes = 0;
        std::uint64_t bytesRead = 0;
    };
    virtual ~MaterialTextureReader() = default;

    virtual auto TryOpen(Handle<MaterialTextureSource> generation, std::filesystem::path file)
        -> Result<std::optional<FileId>> = 0;
    virtual auto PollLayout(FileId file) -> Result<const TextureFileLayout*> = 0;
    virtual auto TryRead(FileId file, MaterialTextureBand band) -> Result<bool> = 0;
    virtual auto PollBand(FileId file) -> Result<std::span<const std::byte>> = 0;
    virtual void ReleaseBand(FileId file) noexcept = 0;
    virtual void Close(FileId file) noexcept = 0;
    virtual void Stop() noexcept = 0;
    [[nodiscard]] virtual auto Metrics() const noexcept -> IoMetrics { return {}; }
};

} // namespace duct::resource

DUCT_RESOURCE_TRAITS(duct::resource::MaterialTextureSource, "duct.resource.MaterialTextureSource")
