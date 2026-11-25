#include "tools/asset_importer/environment_compression.h"

#include "engine/core/error/result_macros.h"
#include "engine/jobs/job_system.h"
#include "tools/texture_codec/texture_codec.h"

#include <algorithm>
#include <optional>
#include <string>
#include <utility>

namespace duct::asset_importer {

auto CompressEnvironment(const resource::EnvironmentResource& source, jobs::JobSystem& jobs,
                         const std::atomic_bool& cancelled)
    -> Result<resource::EnvironmentResource> {
    using resource::TextureFormat;
    if (source.GetEnvCubemapFormat() != TextureFormat::R16G16B16A16_SFloat ||
        source.GetIrradianceFormat() != TextureFormat::R16G16B16A16_SFloat ||
        source.GetPrefilterFormat() != TextureFormat::R16G16B16A16_SFloat) {
        return Result<resource::EnvironmentResource>::Err(
            ErrorCode::InvalidData, "Environment compression requires all segments in RGBA16F",
            ErrorSubsystem::Tooling);
    }

    struct Mip {
        texture_codec::ImageView source;
        std::vector<std::byte> bytes;
        std::optional<Error> error;
    };
    std::vector<Mip> mips;
    const auto append = [&](std::uint32_t size, std::uint32_t levels,
                            std::span<const std::byte> pixels) {
        std::size_t offset = 0;
        for (std::uint32_t face = 0; face < 6; ++face) {
            for (std::uint32_t level = 0; level < levels; ++level) {
                const auto extent = std::max(1U, size >> level);
                const auto bytes = std::size_t(extent) * extent * 8;
                mips.push_back({.source = {extent, extent, TextureFormat::R16G16B16A16_SFloat,
                                           pixels.subspan(offset, bytes)},
                                .bytes = {},
                                .error = {}});
                offset += bytes;
            }
        }
    };
    // Resources establish dimensions and complete payloads on creation/loading.
    append(source.GetEnvCubemapSize(), source.GetEnvCubemapMipLevels(), source.GetEnvCubemapData());
    const auto envMips = mips.size();
    append(source.GetPrefilterSize(), source.GetPrefilterMipLevels(), source.GetPrefilterData());
    DUCT_TRY_ASSIGN(
        auto counter,
        jobs.ParallelFor({.count = static_cast<std::uint32_t>(mips.size()),
                          .body =
                              [&](jobs::JobContext&, std::uint32_t begin, std::uint32_t end) {
                                  for (auto index = begin; index < end; ++index) {
                                      if (cancelled.load())
                                          return;
                                      auto& mip = mips[index];
                                      auto encoded = texture_codec::EncodeImage(
                                          mip.source, TextureFormat::BC6H_UFloat);
                                      if (encoded.IsErr())
                                          mip.error = std::move(encoded).TakeError();
                                      else
                                          mip.bytes = std::move(encoded).Unwrap();
                                  }
                              },
                          .grainSize = 1,
                          .debugName = "Environment BC6H encoding"}));
    DUCT_TRY(jobs.Wait(counter));
    if (cancelled.load())
        return Result<resource::EnvironmentResource>::Err(
            ErrorCode::OperationCancelled, "HDRI encoding cancelled", ErrorSubsystem::Tooling);

    resource::EnvironmentResourceDesc desc;
    desc.envCubemapSize = source.GetEnvCubemapSize();
    desc.envCubemapMipLevels = source.GetEnvCubemapMipLevels();
    desc.irradianceSize = source.GetIrradianceSize();
    desc.prefilterSize = source.GetPrefilterSize();
    desc.prefilterMipLevels = source.GetPrefilterMipLevels();
    desc.maxPrefilterLod = source.GetMaxPrefilterLod();
    desc.envCubemapFormat = desc.prefilterFormat = TextureFormat::BC6H_UFloat;
    desc.irradiancePixels.assign(source.GetIrradianceData().begin(),
                                 source.GetIrradianceData().end());
    for (std::size_t index = 0; index < mips.size(); ++index) {
        auto& mip = mips[index];
        if (mip.error)
            return Result<resource::EnvironmentResource>::Err(
                std::move(*mip.error).WithContext("Environment face/mip " + std::to_string(index)));
        auto& pixels = index < envMips ? desc.envCubemapPixels : desc.prefilterPixels;
        pixels.insert(pixels.end(), mip.bytes.begin(), mip.bytes.end());
    }
    return resource::CreateEnvironmentResource(std::move(desc));
}

} // namespace duct::asset_importer
