#pragma once

#include "engine/rendering/rhi/rhi_pipeline_cache.h"

#include <filesystem>
#include <optional>

namespace duct::rhi {
class Device;
}

namespace duct::app {

struct PipelineDiskCacheDesc;

struct PipelineCacheFile {
    std::filesystem::path path;
    rhi::PipelineCacheIdentity identity;
    core::Sha256Digest manifest;
};

[[nodiscard]] auto ReadPipelineCacheFile(const PipelineCacheFile& file)
    -> Result<std::optional<rhi::PipelineCacheSeed>>;
[[nodiscard]] auto WritePipelineCacheFile(const PipelineCacheFile& file,
                                          const rhi::PipelineCacheSeed& seed) -> Result<void>;

[[nodiscard]] auto StartPipelineDiskCache(rhi::Device& device, const PipelineDiskCacheDesc& desc,
                                          const std::filesystem::path& shaderDirectory)
    -> Result<std::optional<PipelineCacheFile>>;
void FinishPipelineDiskCache(rhi::Device& device, const PipelineCacheFile& file);

} // namespace duct::app
