#include "rhi_pipeline_cache.h"

#include "rhi_device.h"

#include <bit>
#include <type_traits>

namespace duct::rhi {
namespace {

template <typename T> auto Enum(T value) -> std::uint32_t {
    return static_cast<std::uint32_t>(value);
}

template <typename T> void AppendLE(core::Sha256Hasher& hash, T value) {
    std::array<std::byte, sizeof(T)> bytes;
    for (std::size_t i = 0; i < bytes.size(); ++i)
        bytes[i] = static_cast<std::byte>(value >> (8 * i));
    hash.Update(bytes);
}

void AppendStage(PipelineRecipeWriter& writer, const PipelineShaderRecipe& stage) {
    writer.Put(Enum(stage.stage));
    writer.Put(Enum(stage.format));
    writer.Bytes(stage.bytecode.bytes);
    writer.Text(stage.entry);
}

} // namespace

void PipelineRecipeWriter::Put(std::uint32_t value) {
    AppendLE(hash_, value);
}
void PipelineRecipeWriter::Put64(std::uint64_t value) {
    AppendLE(hash_, value);
}
void PipelineRecipeWriter::Float(float value) {
    Put(std::bit_cast<std::uint32_t>(value));
}
void PipelineRecipeWriter::Bytes(std::span<const std::byte> bytes) {
    hash_.Update(bytes);
}
void PipelineRecipeWriter::Text(std::string_view value) {
    Put64(value.size());
    Bytes(std::as_bytes(std::span{value}));
}

auto PipelineProfileDigest(const FeatureProfile& profile, std::uint32_t nativeVersion,
                           std::uint32_t nativeOptions) -> core::Sha256Digest {
    PipelineRecipeWriter writer;
    writer.Put(nativeVersion);
    writer.Put(nativeOptions);
    writer.Put(profile.supportsSeparateTextureSampler);
    writer.Put(profile.supportsCombinedImageSampler);
    writer.Put(profile.supportsBindless);
    writer.Put(profile.supportsIndexedMaterialTable);
    writer.Put(profile.supportsBufferDeviceAddress);
    writer.Put(profile.supportsAccelerationStructures);
    writer.Put(profile.supportsInlineRayQuery);
    writer.Put(profile.supportsWireframeFill);
    return writer.Digest();
}

auto DescribeBindGroupLayout(const BindGroupLayoutDesc& desc) -> core::Sha256Digest {
    PipelineRecipeWriter writer;
    writer.Put(Enum(desc.mode));
    writer.Put64(desc.bindings.size());
    for (const auto& binding : desc.bindings) {
        writer.Put(binding.binding);
        writer.Put(Enum(binding.type));
        writer.Put(binding.count);
        writer.Put(Enum(binding.stages));
        writer.Put(Enum(binding.sampledView));
        // Structured stride belongs to bound views and shader bytecode, not a layout entry.
    }
    return writer.Digest();
}

auto DescribePipelineLayout(std::span<const core::Sha256Digest> groups,
                            std::span<const PushConstantRange> push,
                            const core::Sha256Digest* nativeRoot) -> core::Sha256Digest {
    PipelineRecipeWriter writer;
    writer.Put64(groups.size());
    for (const auto& group : groups)
        writer.Bytes(group.bytes);
    writer.Put64(push.size());
    for (const auto& range : push) {
        writer.Put(Enum(range.stages));
        writer.Put(range.offset);
        writer.Put(range.size);
    }
    writer.Put(nativeRoot != nullptr);
    if (nativeRoot)
        writer.Bytes(nativeRoot->bytes);
    return writer.Digest();
}

auto BeginPipelineRecipe(Backend backend, PipelineDomain domain, const core::Sha256Digest& profile,
                         const core::Sha256Digest& layout, const PipelineShaderRecipe& stage,
                         const PipelineShaderRecipe* fragment) -> PipelineRecipeWriter {
    PipelineRecipeWriter writer;
    writer.Put(kPipelineKeySchema);
    writer.Put(Enum(backend));
    writer.Put(Enum(domain));
    writer.Bytes(profile.bytes);
    writer.Bytes(layout.bytes);
    AppendStage(writer, stage);
    if (domain == PipelineDomain::Graphics) {
        writer.Put(fragment != nullptr);
        if (fragment)
            AppendStage(writer, *fragment);
    }
    return writer;
}

void AppendGraphicsRecipe(PipelineRecipeWriter& writer, const GraphicsPipelineDesc& desc) {
    writer.Put(Enum(desc.topology));
    writer.Put(Enum(desc.colorAttachmentFormat));
    writer.Put(Enum(desc.depthStencil.depthAttachmentFormat));
    writer.Put(desc.depthStencil.depthTestEnable);
    writer.Put(desc.depthStencil.depthWriteEnable);
    writer.Put(Enum(desc.depthStencil.depthCompareOp));
    writer.Put(Enum(desc.fillMode));
    writer.Put(Enum(desc.cullMode));
    writer.Put(Enum(desc.frontFace));
    const auto& blend = desc.colorBlend;
    writer.Put(blend.blendEnable);
    writer.Put(Enum(blend.srcColorBlendFactor));
    writer.Put(Enum(blend.dstColorBlendFactor));
    writer.Put(Enum(blend.colorBlendOp));
    writer.Put(Enum(blend.srcAlphaBlendFactor));
    writer.Put(Enum(blend.dstAlphaBlendFactor));
    writer.Put(Enum(blend.alphaBlendOp));
    writer.Put64(desc.vertexBuffers.size());
    for (const auto& buffer : desc.vertexBuffers) {
        writer.Put(buffer.binding);
        writer.Put(buffer.stride);
        writer.Put(Enum(buffer.stepMode));
        writer.Put64(buffer.attributes.size());
        for (const auto& attribute : buffer.attributes) {
            writer.Put(attribute.location);
            writer.Put(Enum(attribute.format));
            writer.Put(attribute.offset);
        }
    }
}

auto PipelineCacheIdentityMismatch(const PipelineCacheIdentity& stored,
                                   const PipelineCacheIdentity& requested) noexcept
    -> std::string_view {
    if (stored.backend != requested.backend)
        return "backend mismatch";
    if (stored.vendorId != requested.vendorId)
        return "vendor mismatch";
    if (stored.deviceId != requested.deviceId)
        return "device mismatch";
    if (stored.driverVersion != requested.driverVersion)
        return "driver version mismatch";
    if (stored.cacheUuid != requested.cacheUuid)
        return "pipeline cache UUID mismatch";
    if (stored.backendProfileDigest != requested.backendProfileDigest)
        return "backend profile mismatch";
    return {};
}

auto IsPipelineCacheDirectoryOrdered(std::span<const PipelineRecipeSignature> directory) noexcept
    -> bool {
    return std::ranges::adjacent_find(directory, std::greater_equal{}) == directory.end();
}

} // namespace duct::rhi
