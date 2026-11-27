#pragma once

#include "engine/core/identity/artifact_id.h"
#include "engine/core/identity/asset_id.h"
#include "engine/core/identity/scene_entity_id.h"
#include "engine/core/math/vec4.h"
#include "engine/resource/asset_kind_registry.h"
#include "engine/resource/resource_base.h"
#include "engine/resource/resource_traits.h"

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <span>
#include <string>
#include <vector>

namespace duct::io {
class VFS;
}

namespace duct::resource {

namespace asset_kind_ids {
inline const AssetKindId kSurfaceLightmap{"surface_lightmap"};
}

struct LightmapSurfaceDesc {
    core::SceneEntityId entity;
    core::AssetId mesh;
    core::ArtifactId artifact;
    math::float4 uvScaleBias{};
    std::uint32_t pageIndex = 0;
    std::uint32_t tilesX = 1, tilesY = 1;
};

class LightmapPlaneSource {
  public:
    [[nodiscard]] static auto FromMemory(std::vector<std::byte> bytes) -> LightmapPlaneSource;
    // Immutable bytes owned by the lease (e.g. an editor scratch mapping).
    [[nodiscard]] static auto FromView(std::span<const std::byte> bytes,
                                       std::shared_ptr<const void> lease) -> LightmapPlaneSource;
    [[nodiscard]] static auto FromFile(std::filesystem::path path, std::uint64_t offset,
                                       std::uint64_t size, std::shared_ptr<const void> lease = {})
        -> LightmapPlaneSource;

    [[nodiscard]] auto ByteCount() const noexcept -> std::uint64_t { return size_; }
    [[nodiscard]] auto Read(std::uint64_t offset, std::span<std::byte> dst) const -> Result<void>;
    [[nodiscard]] auto ReadRows(std::uint64_t offset, std::size_t rowBytes, std::uint32_t rows,
                                std::span<std::byte> dst, std::size_t pitch) const -> Result<void>;

  private:
    std::span<const std::byte> memory_;
    std::shared_ptr<const void> lease_; // Keeps a mapped view, owned bytes, or a staged file alive.
    std::filesystem::path path_;
    std::uint64_t offset_ = 0, size_ = 0;
};

struct LightmapResourceDesc {
    core::AssetId sourceScene{};
    std::uint32_t pageWidth = 0, pageHeight = 0, pageCount = 1;
    std::string inputRevision;
    std::vector<core::AssetId> dependencies;
    std::vector<LightmapSurfaceDesc> surfaces;
    LightmapPlaneSource planes;

    // Components 0/1 are L0/L1. Rows are tightly packed on disk; dst can be GPU-pitched.
    [[nodiscard]] auto ReadPlaneRows(std::uint32_t page, std::uint32_t component,
                                     std::uint32_t firstRow, std::uint32_t rowCount,
                                     std::span<std::byte> dst, std::size_t dstPitch) const
        -> Result<void>;
};

class LightmapResource : public Resource {
  public:
    explicit LightmapResource(LightmapResourceDesc desc);
    [[nodiscard]] auto GetDesc() const noexcept -> const LightmapResourceDesc& { return desc_; }

  private:
    LightmapResourceDesc desc_;
};

[[nodiscard]] auto RegisterLightmapAssetKind(AssetKindRegistry& registry) -> Result<void>;
[[nodiscard]] auto IsValidLightmapUvScaleBias(math::float4 rect) noexcept -> bool;

template <> struct Traits<LightmapResource> {
    static constexpr auto GetTypeName() noexcept -> std::string_view {
        return "duct.resource.LightmapResource";
    }
    static constexpr auto GetTypeHash() noexcept -> std::uint64_t {
        return TypeHash(GetTypeName());
    }
    static auto LoadFromBytes(std::span<const std::byte> data) -> Result<LightmapResource>;
    static auto LoadFromVfs(const io::VFS& vfs, std::string_view path) -> Result<LightmapResource>;
};

} // namespace duct::resource
