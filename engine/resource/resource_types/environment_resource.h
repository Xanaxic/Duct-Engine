#pragma once

#include "engine/core/error/result.h"
#include "engine/resource/resource_base.h"
#include "engine/resource/resource_traits.h"
#include "engine/resource/resource_types/texture_resource.h"

#include <cstddef>
#include <cstdint>
#include <span>
#include <string_view>
#include <vector>

namespace duct::resource {

struct EnvironmentResourceDesc {
    std::uint32_t envCubemapSize = 0;
    std::uint32_t envCubemapMipLevels = 0;
    std::uint32_t irradianceSize = 0;
    std::uint32_t prefilterSize = 0;
    std::uint32_t prefilterMipLevels = 0;
    float maxPrefilterLod = 0.0F;
    TextureFormat envCubemapFormat = TextureFormat::R16G16B16A16_SFloat;
    TextureFormat irradianceFormat = TextureFormat::R16G16B16A16_SFloat;
    TextureFormat prefilterFormat = TextureFormat::R16G16B16A16_SFloat;
    // Cubemap blobs are face-major so runtime upload can address one face mip chain at a time.
    // Face order follows Vulkan cube convention: +X, -X, +Y, -Y, +Z, -Z.
    std::vector<std::byte> envCubemapPixels;
    std::vector<std::byte> irradiancePixels;
    std::vector<std::byte> prefilterPixels;
};

class EnvironmentResource : public Resource {
  public:
    EnvironmentResource();
    EnvironmentResource(EnvironmentResource&&) noexcept = default;
    auto operator=(EnvironmentResource&&) noexcept -> EnvironmentResource& = delete;

    [[nodiscard]] auto GetEnvCubemapSize() const noexcept -> std::uint32_t;
    [[nodiscard]] auto GetEnvCubemapMipLevels() const noexcept -> std::uint32_t;
    [[nodiscard]] auto GetIrradianceSize() const noexcept -> std::uint32_t;
    [[nodiscard]] auto GetPrefilterSize() const noexcept -> std::uint32_t;
    [[nodiscard]] auto GetPrefilterMipLevels() const noexcept -> std::uint32_t;
    [[nodiscard]] auto GetMaxPrefilterLod() const noexcept -> float;
    [[nodiscard]] auto GetEnvCubemapFormat() const noexcept -> TextureFormat;
    [[nodiscard]] auto GetIrradianceFormat() const noexcept -> TextureFormat;
    [[nodiscard]] auto GetPrefilterFormat() const noexcept -> TextureFormat;
    [[nodiscard]] auto GetEnvCubemapData() const noexcept -> std::span<const std::byte>;
    [[nodiscard]] auto GetIrradianceData() const noexcept -> std::span<const std::byte>;
    [[nodiscard]] auto GetPrefilterData() const noexcept -> std::span<const std::byte>;

  private:
    explicit EnvironmentResource(EnvironmentResourceDesc desc);

    std::uint32_t envCubemapSize_ = 0;
    std::uint32_t envCubemapMipLevels_ = 0;
    std::uint32_t irradianceSize_ = 0;
    std::uint32_t prefilterSize_ = 0;
    std::uint32_t prefilterMipLevels_ = 0;
    float maxPrefilterLod_ = 0.0F;
    TextureFormat envCubemapFormat_ = TextureFormat::R16G16B16A16_SFloat;
    TextureFormat irradianceFormat_ = TextureFormat::R16G16B16A16_SFloat;
    TextureFormat prefilterFormat_ = TextureFormat::R16G16B16A16_SFloat;
    std::vector<std::byte> envCubemapPixels_;
    std::vector<std::byte> irradiancePixels_;
    std::vector<std::byte> prefilterPixels_;

    friend auto CreateEnvironmentResource(EnvironmentResourceDesc desc)
        -> Result<EnvironmentResource>;
};

// Validates one face-major RGBA16F or BC6H UF16 cube, including mip bounds and byte-size overflow.
// Loading and GPU residency both use this contract without copying pixel storage.
[[nodiscard]] auto ValidateEnvironmentCubeBlob(
    std::string_view label, std::uint32_t size, std::uint32_t mipLevels, std::size_t byteSize,
    TextureFormat format = TextureFormat::R16G16B16A16_SFloat) -> Result<void>;
[[nodiscard]] auto ValidateEnvironmentResourceDesc(const EnvironmentResourceDesc& desc)
    -> Result<void>;
[[nodiscard]] auto CreateEnvironmentResource(EnvironmentResourceDesc desc)
    -> Result<EnvironmentResource>;
[[nodiscard]] auto WriteEnvironmentToBytes(const EnvironmentResource& environment)
    -> Result<std::vector<std::byte>>;

} // namespace duct::resource

DUCT_RESOURCE_TRAITS(duct::resource::EnvironmentResource, "duct.resource.EnvironmentResource")
