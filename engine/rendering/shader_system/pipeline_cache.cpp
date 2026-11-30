#include "engine/rendering/shader_system/pipeline_cache.h"

namespace duct::shader {

auto CheckPipelineCacheCompatibility(const PipelineCacheKey& stored,
                                     const PipelineCacheKey& requested)
    -> PipelineDiskCacheCompatibility {
    PipelineDiskCacheCompatibility report{};
    if (stored.schema != requested.schema)
        report.diagnostics.emplace_back("pipeline key schema mismatch");
    if (stored.abi != requested.abi)
        report.diagnostics.emplace_back("RHI cache ABI mismatch");
    if (const auto mismatch = rhi::PipelineCacheIdentityMismatch(stored.device, requested.device);
        !mismatch.empty())
        report.diagnostics.emplace_back(mismatch);
    if (stored.manifest != requested.manifest)
        report.diagnostics.emplace_back("shader manifest mismatch");
    report.fileCompatible = report.diagnostics.empty();
    report.recipeEquivalent =
        stored.schema == requested.schema && stored.recipe == requested.recipe;
    if (!report.recipeEquivalent)
        report.diagnostics.emplace_back("pipeline recipe mismatch");
    return report;
}

} // namespace duct::shader
