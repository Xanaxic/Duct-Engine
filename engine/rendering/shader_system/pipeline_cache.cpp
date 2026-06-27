#include "engine/rendering/shader_system/pipeline_cache.h"

namespace duct::shader {

namespace {

constexpr std::uint64_t kFnvOffsetBasis = 14695981039346656037ULL;
constexpr std::uint64_t kFnvPrime = 1099511628211ULL;

[[nodiscard]] auto HashAppend(std::uint64_t hash, std::uint64_t value) noexcept -> std::uint64_t {
    for (std::uint32_t shift = 0; shift < 64; shift += 8) {
        hash ^= (value >> shift) & 0xffU;
        hash *= kFnvPrime;
    }
    return hash;
}

[[nodiscard]] auto HashAppendString(std::uint64_t hash, const std::string& value) noexcept
    -> std::uint64_t {
    for (const char c : value) {
        hash ^= static_cast<unsigned char>(c);
        hash *= kFnvPrime;
    }
    return HashAppend(hash, value.size());
}

} // namespace

auto HashPipelineCacheKey(const PipelineCacheKey& key) noexcept -> std::uint64_t {
    std::uint64_t hash = kFnvOffsetBasis;
    hash = HashAppend(hash, key.schemaVersion.value);
    hash = HashAppend(hash, static_cast<std::uint64_t>(key.backend));
    hash = HashAppend(hash, key.deviceVendorId);
    hash = HashAppend(hash, key.deviceId);
    hash = HashAppend(hash, key.driverVersion);
    hash = HashAppendString(hash, key.shaderCompilerVersion);
    hash = HashAppend(hash, key.layoutHash);
    hash = HashAppend(hash, static_cast<std::uint64_t>(key.colorAttachmentFormat));
    hash = HashAppend(hash, static_cast<std::uint64_t>(key.depthAttachmentFormat));
    hash = HashAppend(hash, static_cast<std::uint64_t>(key.topology));
    for (const PipelineCacheShaderStage& stage : key.stages) {
        hash = HashAppend(hash, static_cast<std::uint64_t>(stage.stage));
        hash = HashAppend(hash, stage.bytecodeHash);
        hash = HashAppendString(hash, stage.entryPoint.value);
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
    return report;
}

} // namespace duct::shader
