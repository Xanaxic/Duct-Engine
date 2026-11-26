#pragma once

#include "engine/core/hash/sha256.h"
#include "engine/resource/resource_types/lightmap_resource.h"

#include <atomic>

namespace duct::resource {

inline constexpr std::uint32_t kLightmapFormatVersion = 2;
inline constexpr std::uint32_t kLightmapTexelBytes = 8;

[[nodiscard]] auto LightmapPixelBytes(std::uint32_t width, std::uint32_t height,
                                      std::uint32_t pages) -> Result<std::uint64_t>;
[[nodiscard]] auto ValidateLightmapLayout(const LightmapResourceDesc& desc) -> Result<void>;
[[nodiscard]] auto ValidateLightmap(const LightmapResourceDesc& desc) -> Result<void>;

// Encodes the complete v2 metadata prefix; the caller writes planes at prefix.size().
[[nodiscard]] auto EncodeLightmapHeader(const LightmapResourceDesc& desc)
    -> Result<std::vector<std::byte>>;
[[nodiscard]] auto OpenLightmapFile(const std::filesystem::path& path,
                                    std::shared_ptr<const void> lease = {})
    -> Result<LightmapResource>;

// Small in-memory authoring/test inputs; the production load and write paths use disk sources.
[[nodiscard]] auto WriteLightmapToBytes(const LightmapResourceDesc& desc)
    -> Result<std::vector<std::byte>>;
struct StagedLightmap {
    std::uint64_t size;
    core::Sha256Digest digest;
};
[[nodiscard]] auto WriteLightmapFile(const std::filesystem::path& path,
                                     const LightmapResourceDesc& desc,
                                     const std::atomic_bool& cancelled) -> Result<StagedLightmap>;

} // namespace duct::resource
