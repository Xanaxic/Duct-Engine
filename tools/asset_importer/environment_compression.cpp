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

    struct Stripe {
        texture_codec::ImageView source;
        std::vector<std::byte> bytes;
        std::optional<Error> error;
    };
    std::vector<Stripe> stripes;
    const auto append = [&](std::uint32_t size, std::uint32_t levels,
                            std::span<const std::byte> pixels) {
        // BC6H encodes independent 4x4 blocks. Splitting only on block rows lets
        // workers encode the large face mips without changing edge padding or output order.
        constexpr std::uint32_t kStripeRows = 64;
        std::size_t offset = 0;
        for (std::uint32_t face = 0; face < 6; ++face) {
            for (std::uint32_t level = 0; level < levels; ++level) {
                const auto extent = std::max(1U, size >> level);
                const auto rowBytes = std::size_t(extent) * 8;
                for (std::uint32_t y = 0; y < extent; y += kStripeRows) {
                    const auto height = std::min(kStripeRows, extent - y);
                    const auto bytes = rowBytes * height;
                    stripes.push_back(
                        {.source = {extent, height, TextureFormat::R16G16B16A16_SFloat,
                                    pixels.subspan(offset, bytes)},
                         .bytes = {},
                         .error = {}});
                    offset += bytes;
                }
            }
        }
    };
    // Resources establish dimensions and complete payloads on creation/loading.
    append(source.GetEnvCubemapSize(), source.GetEnvCubemapMipLevels(), source.GetEnvCubemapData());
    const auto envStripes = stripes.size();
    append(source.GetPrefilterSize(), source.GetPrefilterMipLevels(), source.GetPrefilterData());
    DUCT_TRY_ASSIGN(
        auto counter,
        jobs.ParallelFor({.count = static_cast<std::uint32_t>(stripes.size()),
                          .body =
                              [&](jobs::JobContext&, std::uint32_t begin, std::uint32_t end) {
                                  for (auto index = begin; index < end; ++index) {
                                      if (cancelled.load())
                                          return;
                                      auto& stripe = stripes[index];
                                      auto encoded = texture_codec::EncodeImage(
                                          stripe.source, TextureFormat::BC6H_UFloat);
                                      if (encoded.IsErr())
                                          stripe.error = std::move(encoded).TakeError();
                                      else
                                          stripe.bytes = std::move(encoded).Unwrap();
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
    for (std::size_t index = 0; index < stripes.size(); ++index) {
        auto& stripe = stripes[index];
        if (stripe.error)
            return Result<resource::EnvironmentResource>::Err(
                std::move(*stripe.error)
                    .WithContext("Environment BC6H stripe " + std::to_string(index)));
        auto& pixels = index < envStripes ? desc.envCubemapPixels : desc.prefilterPixels;
        pixels.insert(pixels.end(), stripe.bytes.begin(), stripe.bytes.end());
    }
    return resource::CreateEnvironmentResource(std::move(desc));
}

} // namespace duct::asset_importer
