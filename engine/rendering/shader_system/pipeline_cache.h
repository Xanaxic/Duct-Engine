#pragma once

#include "engine/rendering/rhi/rhi_pipeline_cache.h"

namespace duct::shader {

struct PipelineCacheKey {
    std::uint32_t schema = rhi::kPipelineKeySchema;
    std::uint32_t abi = rhi::kPipelineCacheAbi;
    rhi::PipelineCacheIdentity device;
    core::Sha256Digest manifest;
    // The backend builds this from the actual resolved recipe, including shader and layout.
    rhi::PipelineRecipeSignature recipe;
};

struct PipelineDiskCacheCompatibility {
    bool fileCompatible;
    bool recipeEquivalent;
    std::vector<std::string> diagnostics;
};

[[nodiscard]] auto CheckPipelineCacheCompatibility(const PipelineCacheKey& stored,
                                                   const PipelineCacheKey& requested)
    -> PipelineDiskCacheCompatibility;

} // namespace duct::shader
