#include "engine/rendering/rhi/rhi_resource_desc.h"

#include <cassert>
#include <cmath>
#include <string_view>

namespace {

// --- BufferDesc validation tests ---

void TestValidBufferDesc() {
    const duct::rhi::BufferDesc desc{
        .size = 256,
        .usage = duct::rhi::BufferUsage::Vertex,
        .memoryUsage = duct::rhi::MemoryUsage::GpuOnly,
        .debugName = "test_buffer",
    };
    const auto result = duct::rhi::Validate(desc);
    assert(result.IsOk());
}

void TestZeroSizeBufferFails() {
    const duct::rhi::BufferDesc desc{
        .size = 0,
        .usage = duct::rhi::BufferUsage::Vertex,
    };
    const auto result = duct::rhi::Validate(desc);
    assert(result.IsErr());
    assert(result.GetError() == duct::ErrorCode::InvalidData);
}

void TestNoneUsageBufferFails() {
    const duct::rhi::BufferDesc desc{
        .size = 256,
        .usage = duct::rhi::BufferUsage::None,
    };
    const auto result = duct::rhi::Validate(desc);
    assert(result.IsErr());
    assert(result.GetError() == duct::ErrorCode::InvalidData);
}

void TestBufferDebugNameNullptrIsValid() {
    const duct::rhi::BufferDesc desc{
        .size = 128,
        .usage = duct::rhi::BufferUsage::Uniform,
        .debugName = nullptr,
    };
    const auto result = duct::rhi::Validate(desc);
    assert(result.IsOk());
}

// --- TextureDesc validation tests ---

void TestValidTexture2DDesc() {
    const duct::rhi::TextureDesc desc{
        .width = 1024,
        .height = 768,
        .depth = 1,
        .mipLevels = 1,
        .arrayLayers = 1,
        .format = duct::rhi::Format::R8G8B8A8_UNorm,
        .dimension = duct::rhi::TextureDimension::Texture2D,
        .usage = duct::rhi::TextureUsage::Sampled,
        .samples = 1,
        .debugName = "test_texture",
    };
    const auto result = duct::rhi::Validate(desc);
    assert(result.IsOk());
}

void TestZeroWidthTextureFails() {
    duct::rhi::TextureDesc desc{};
    desc.width = 0;
    desc.height = 1;
    desc.format = duct::rhi::Format::R8G8B8A8_UNorm;
    const auto result = duct::rhi::Validate(desc);
    assert(result.IsErr());
    assert(result.GetError() == duct::ErrorCode::InvalidData);
}

void TestUndefinedFormatTextureFails() {
    duct::rhi::TextureDesc desc{};
    desc.width = 64;
    desc.height = 64;
    desc.format = duct::rhi::Format::Undefined;
    const auto result = duct::rhi::Validate(desc);
    assert(result.IsErr());
    assert(result.GetError() == duct::ErrorCode::InvalidData);
}

void TestTexture1DNotYetImplemented() {
    duct::rhi::TextureDesc desc{};
    desc.width = 256;
    desc.height = 1;
    desc.format = duct::rhi::Format::R8G8B8A8_UNorm;
    desc.dimension = duct::rhi::TextureDimension::Texture1D;
    const auto result = duct::rhi::Validate(desc);
    assert(result.IsErr());
    assert(result.GetMessage().find("Texture1D not yet implemented") != std::string_view::npos);
}

void TestTexture3DNotYetImplemented() {
    duct::rhi::TextureDesc desc{};
    desc.width = 64;
    desc.height = 64;
    desc.depth = 8;
    desc.format = duct::rhi::Format::R8G8B8A8_UNorm;
    desc.dimension = duct::rhi::TextureDimension::Texture3D;
    const auto result = duct::rhi::Validate(desc);
    assert(result.IsErr());
    assert(result.GetMessage().find("Texture3D not yet implemented") != std::string_view::npos);
}

void TestTextureCubeNotYetImplemented() {
    duct::rhi::TextureDesc desc{};
    desc.width = 512;
    desc.height = 512;
    desc.format = duct::rhi::Format::R8G8B8A8_UNorm;
    desc.dimension = duct::rhi::TextureDimension::TextureCube;
    const auto result = duct::rhi::Validate(desc);
    assert(result.IsErr());
    assert(result.GetMessage().find("TextureCube not yet implemented") != std::string_view::npos);
}

void TestTexture2DDepthGreaterThanOneFails() {
    duct::rhi::TextureDesc desc{};
    desc.width = 64;
    desc.height = 64;
    desc.depth = 4;
    desc.format = duct::rhi::Format::R8G8B8A8_UNorm;
    desc.dimension = duct::rhi::TextureDimension::Texture2D;
    const auto result = duct::rhi::Validate(desc);
    assert(result.IsErr());
    assert(result.GetError() == duct::ErrorCode::InvalidData);
}

void TestTextureDebugNameNullptrIsValid() {
    duct::rhi::TextureDesc desc{};
    desc.width = 64;
    desc.height = 64;
    desc.format = duct::rhi::Format::R8G8B8A8_UNorm;
    desc.debugName = nullptr;
    const auto result = duct::rhi::Validate(desc);
    assert(result.IsOk());
}

void TestHdrSceneColorTextureDescIsValid() {
    const duct::rhi::TextureDesc desc{
        .width = 1920,
        .height = 1080,
        .depth = 1,
        .mipLevels = 1,
        .arrayLayers = 1,
        .format = duct::rhi::Format::R16G16B16A16_SFloat,
        .dimension = duct::rhi::TextureDimension::Texture2D,
        .usage = duct::rhi::TextureUsage::ColorAttachment | duct::rhi::TextureUsage::Sampled,
        .samples = 1,
        .debugName = "scene_color",
    };
    const auto result = duct::rhi::Validate(desc);
    assert(result.IsOk());
}

// --- Depth TextureDesc validation tests ---

void TestDepthFormatExactlyDepthStencilAttachmentIsValid() {
    duct::rhi::TextureDesc desc{};
    desc.width = 1920;
    desc.height = 1080;
    desc.format = duct::rhi::Format::D32_SFloat;
    desc.usage = duct::rhi::TextureUsage::DepthStencilAttachment;
    const auto result = duct::rhi::Validate(desc);
    assert(result.IsOk());
}

void TestDepthFormatWithColorAttachmentFails() {
    duct::rhi::TextureDesc desc{};
    desc.width = 1920;
    desc.height = 1080;
    desc.format = duct::rhi::Format::D32_SFloat;
    desc.usage = duct::rhi::TextureUsage::ColorAttachment;
    const auto result = duct::rhi::Validate(desc);
    assert(result.IsErr());
    assert(result.GetError() == duct::ErrorCode::InvalidData);
}

void TestDepthFormatWithDepthAndSampledFails() {
    duct::rhi::TextureDesc desc{};
    desc.width = 1920;
    desc.height = 1080;
    desc.format = duct::rhi::Format::D32_SFloat;
    desc.usage =
        duct::rhi::TextureUsage::DepthStencilAttachment | duct::rhi::TextureUsage::Sampled;
    const auto result = duct::rhi::Validate(desc);
    assert(result.IsErr());
    assert(result.GetError() == duct::ErrorCode::InvalidData);
}

void TestDepthFormatWithSampledOnlyFails() {
    duct::rhi::TextureDesc desc{};
    desc.width = 1920;
    desc.height = 1080;
    desc.format = duct::rhi::Format::D32_SFloat;
    desc.usage = duct::rhi::TextureUsage::Sampled;
    const auto result = duct::rhi::Validate(desc);
    assert(result.IsErr());
    assert(result.GetError() == duct::ErrorCode::InvalidData);
}

void TestDepthFormatWithTransferSrcFails() {
    duct::rhi::TextureDesc desc{};
    desc.width = 1920;
    desc.height = 1080;
    desc.format = duct::rhi::Format::D32_SFloat;
    desc.usage = duct::rhi::TextureUsage::TransferSrc;
    const auto result = duct::rhi::Validate(desc);
    assert(result.IsErr());
    assert(result.GetError() == duct::ErrorCode::InvalidData);
}

void TestDepthFormatWithTransferDstFails() {
    duct::rhi::TextureDesc desc{};
    desc.width = 1920;
    desc.height = 1080;
    desc.format = duct::rhi::Format::D32_SFloat;
    desc.usage = duct::rhi::TextureUsage::TransferDst;
    const auto result = duct::rhi::Validate(desc);
    assert(result.IsErr());
    assert(result.GetError() == duct::ErrorCode::InvalidData);
}

void TestDepthFormatWithStorageFails() {
    duct::rhi::TextureDesc desc{};
    desc.width = 1920;
    desc.height = 1080;
    desc.format = duct::rhi::Format::D32_SFloat;
    desc.usage = duct::rhi::TextureUsage::Storage;
    const auto result = duct::rhi::Validate(desc);
    assert(result.IsErr());
    assert(result.GetError() == duct::ErrorCode::InvalidData);
}

void TestColorFormatWithDepthStencilAttachmentFails() {
    duct::rhi::TextureDesc desc{};
    desc.width = 1920;
    desc.height = 1080;
    desc.format = duct::rhi::Format::R8G8B8A8_UNorm;
    desc.usage = duct::rhi::TextureUsage::DepthStencilAttachment;
    const auto result = duct::rhi::Validate(desc);
    assert(result.IsErr());
    assert(result.GetError() == duct::ErrorCode::InvalidData);
}

// --- SamplerDesc validation tests ---

void TestValidSamplerDesc() {
    const duct::rhi::SamplerDesc desc{
        .minFilter = duct::rhi::FilterMode::Linear,
        .magFilter = duct::rhi::FilterMode::Linear,
        .mipFilter = duct::rhi::FilterMode::Linear,
        .addressU = duct::rhi::AddressMode::Repeat,
        .addressV = duct::rhi::AddressMode::Repeat,
        .addressW = duct::rhi::AddressMode::Repeat,
        .mipLodBias = 0.0f,
        .maxAnisotropy = 16.0f,
        .compareOp = duct::rhi::CompareOp::Never,
        .enableCompare = false,
        .debugName = "test_sampler",
    };
    const auto result = duct::rhi::Validate(desc);
    assert(result.IsOk());
}

void TestNegativeAnisotropyFails() {
    duct::rhi::SamplerDesc desc{};
    desc.maxAnisotropy = -1.0f;
    const auto result = duct::rhi::Validate(desc);
    assert(result.IsErr());
    assert(result.GetError() == duct::ErrorCode::InvalidData);
}

void TestNanMipLodBiasFails() {
    duct::rhi::SamplerDesc desc{};
    desc.mipLodBias = std::nanf("");
    const auto result = duct::rhi::Validate(desc);
    assert(result.IsErr());
    assert(result.GetError() == duct::ErrorCode::InvalidData);
}

// --- Bit flag operator tests ---

void TestBufferUsageBitwiseOps() {
    using duct::rhi::BufferUsage;
    const auto combined = BufferUsage::Vertex | BufferUsage::Index;
    assert(duct::rhi::HasAnyFlag(combined, BufferUsage::Vertex));
    assert(duct::rhi::HasAnyFlag(combined, BufferUsage::Index));
    assert(!duct::rhi::HasAnyFlag(combined, BufferUsage::Uniform));

    const auto removed = combined & ~BufferUsage::Index;
    assert(duct::rhi::HasAnyFlag(removed, BufferUsage::Vertex));
    assert(!duct::rhi::HasAnyFlag(removed, BufferUsage::Index));
}

void TestTextureUsageBitwiseOps() {
    using duct::rhi::TextureUsage;
    const auto combined = TextureUsage::Sampled | TextureUsage::ColorAttachment;
    assert(duct::rhi::HasAnyFlag(combined, TextureUsage::Sampled));
    assert(duct::rhi::HasAnyFlag(combined, TextureUsage::ColorAttachment));
    assert(!duct::rhi::HasAnyFlag(combined, TextureUsage::Storage));
}

// --- BufferTextureCopyRegion validation tests ---

void TestValidBufferTextureCopyRegion() {
    const duct::rhi::BufferTextureCopyRegion region{
        .width = 4,
        .height = 4,
        .depth = 1,
    };
    const auto result = duct::rhi::Validate(region);
    assert(result.IsOk());
}

void TestBufferTextureCopyRegionDepthGreaterThanOneFails() {
    duct::rhi::BufferTextureCopyRegion region{};
    region.width = 4;
    region.height = 4;
    region.depth = 2;

    const auto result = duct::rhi::Validate(region);
    assert(result.IsErr());
    assert(result.GetError() == duct::ErrorCode::InvalidData);
}

void TestBufferTextureCopyRegionOffsetZGreaterThanZeroFails() {
    duct::rhi::BufferTextureCopyRegion region{};
    region.width = 4;
    region.height = 4;
    region.depth = 1;
    region.offsetZ = 1;

    const auto result = duct::rhi::Validate(region);
    assert(result.IsErr());
    assert(result.GetError() == duct::ErrorCode::InvalidData);
}

void TestBufferTextureCopyRegionUnalignedOffsetFails() {
    duct::rhi::BufferTextureCopyRegion region{};
    region.bufferOffset = 2;
    region.width = 4;
    region.height = 4;
    region.depth = 1;

    const auto result = duct::rhi::Validate(region);
    assert(result.IsErr());
    assert(result.GetError() == duct::ErrorCode::InvalidData);
}

} // namespace

int main() {
    TestValidBufferDesc();
    TestZeroSizeBufferFails();
    TestNoneUsageBufferFails();
    TestBufferDebugNameNullptrIsValid();
    TestValidTexture2DDesc();
    TestZeroWidthTextureFails();
    TestUndefinedFormatTextureFails();
    TestTexture1DNotYetImplemented();
    TestTexture3DNotYetImplemented();
    TestTextureCubeNotYetImplemented();
    TestTexture2DDepthGreaterThanOneFails();
    TestTextureDebugNameNullptrIsValid();
    TestHdrSceneColorTextureDescIsValid();
    TestDepthFormatExactlyDepthStencilAttachmentIsValid();
    TestDepthFormatWithColorAttachmentFails();
    TestDepthFormatWithDepthAndSampledFails();
    TestDepthFormatWithSampledOnlyFails();
    TestDepthFormatWithTransferSrcFails();
    TestDepthFormatWithTransferDstFails();
    TestDepthFormatWithStorageFails();
    TestColorFormatWithDepthStencilAttachmentFails();
    TestValidSamplerDesc();
    TestNegativeAnisotropyFails();
    TestNanMipLodBiasFails();
    TestBufferUsageBitwiseOps();
    TestTextureUsageBitwiseOps();
    TestValidBufferTextureCopyRegion();
    TestBufferTextureCopyRegionDepthGreaterThanOneFails();
    TestBufferTextureCopyRegionOffsetZGreaterThanZeroFails();
    TestBufferTextureCopyRegionUnalignedOffsetFails();
    return 0;
}
