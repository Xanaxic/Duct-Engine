#include "engine/rendering/shader_system/pipeline_cache.h"

#include "engine/core/hash/fnv1a.h"

namespace duct::shader {

auto HashPipelineCacheKey(const PipelineCacheKey& key) noexcept -> std::uint64_t {
    std::uint64_t hash = core::Fnv1a64Init();
    hash = core::Fnv1a64AppendU64LE(hash, key.schemaVersion.value);
    hash = core::Fnv1a64AppendU64LE(hash, static_cast<std::uint64_t>(key.backend));
    hash = core::Fnv1a64AppendU64LE(hash, key.deviceVendorId);
    hash = core::Fnv1a64AppendU64LE(hash, key.deviceId);
    hash = core::Fnv1a64AppendU64LE(hash, key.driverVersion);
    hash = core::Fnv1a64AppendLengthPrefixedString(hash, key.shaderCompilerVersion);
    hash = core::Fnv1a64AppendU64LE(hash, key.layoutHash);
    hash = core::Fnv1a64AppendU64LE(hash, static_cast<std::uint64_t>(key.colorAttachmentFormat));
    hash = core::Fnv1a64AppendU64LE(hash, static_cast<std::uint64_t>(key.depthAttachmentFormat));
    hash = core::Fnv1a64AppendU64LE(hash, static_cast<std::uint64_t>(key.topology));
    hash = core::Fnv1a64AppendU64LE(hash, static_cast<std::uint64_t>(key.cullMode));
    hash = core::Fnv1a64AppendU64LE(hash, static_cast<std::uint64_t>(key.frontFace));
    for (const PipelineCacheShaderStage& stage : key.stages) {
        hash = core::Fnv1a64AppendU64LE(hash, static_cast<std::uint64_t>(stage.stage));
        hash = core::Fnv1a64AppendU64LE(hash, stage.bytecodeHash);
        hash = core::Fnv1a64AppendLengthPrefixedString(hash, stage.entryPoint.value);
    }
    return hash;
}

auto CheckPipelineCacheCompatibility(const PipelineCacheKey& stored,
                                     const PipelineCacheKey& requested)
    -> PipelineCacheCompatibilityReport {
    PipelineCacheCompatibilityReport report;
    if (stored.schemaVersion != requested.schemaVersion) {
        report.compatible = false;
        report.diagnostics.push_back("pipeline cache schema version mismatch");
    }
    if (stored.backend != requested.backend) {
        report.compatible = false;
        report.diagnostics.push_back("pipeline cache backend mismatch");
    }
    if (stored.deviceVendorId != requested.deviceVendorId ||
        stored.deviceId != requested.deviceId) {
        report.compatible = false;
        report.diagnostics.push_back("pipeline cache device identity mismatch");
    }
    if (stored.driverVersion != requested.driverVersion) {
        report.compatible = false;
        report.diagnostics.push_back("pipeline cache driver version mismatch");
    }
    if (stored.layoutHash != requested.layoutHash) {
        report.compatible = false;
        report.diagnostics.push_back("pipeline cache reflection layout hash mismatch");
    }
    if (stored.cullMode != requested.cullMode || stored.frontFace != requested.frontFace) {
        report.compatible = false;
        report.diagnostics.push_back("pipeline cache rasterization state mismatch");
    }
    return report;
}

} // namespace duct::shader
