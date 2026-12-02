#include "engine/rendering/rhi/rhi_command_list.h"
#include "engine/rendering/rhi/rhi_copy.h"
#include "engine/rendering/rhi/rhi_device.h"
#include "engine/rendering/rhi/rhi_gpu_allocation_internal.h"
#include "engine/rendering/rhi/rhi_rendering.h"
#include "engine/rendering/rhi/rhi_resource_desc.h"

#include <cmath>
#include <gtest/gtest.h>
#include <string_view>

namespace {

// --- BufferDesc validation tests ---

TEST(RhiResourceDesc, ValidBufferDesc) {
    const duct::rhi::BufferDesc desc{
        .size = 256,
        .usage = duct::rhi::BufferUsage::Vertex,
        .memoryUsage = duct::rhi::MemoryUsage::GpuOnly,
        .debugName = "test_buffer",
    };
    const auto result = duct::rhi::Validate(desc);
    EXPECT_TRUE(result.IsOk());
}

TEST(RhiResourceDesc, ZeroSizeBufferFails) {
    const duct::rhi::BufferDesc desc{
        .size = 0,
        .usage = duct::rhi::BufferUsage::Vertex,
    };
    const auto result = duct::rhi::Validate(desc);
    ASSERT_TRUE(result.IsErr());
    EXPECT_TRUE(result.GetError().Code() == duct::ErrorCode::InvalidData);
}

TEST(RhiResourceDesc, NoneUsageBufferFails) {
    const duct::rhi::BufferDesc desc{
        .size = 256,
        .usage = duct::rhi::BufferUsage::None,
    };
    const auto result = duct::rhi::Validate(desc);
    ASSERT_TRUE(result.IsErr());
    EXPECT_TRUE(result.GetError().Code() == duct::ErrorCode::InvalidData);
}

TEST(RhiResourceDesc, BufferDebugNameNullptrIsValid) {
    const duct::rhi::BufferDesc desc{
        .size = 128,
        .usage = duct::rhi::BufferUsage::Uniform,
        .debugName = nullptr,
    };
    const auto result = duct::rhi::Validate(desc);
    EXPECT_TRUE(result.IsOk());
}

// --- TextureDesc validation tests ---

TEST(RhiResourceDesc, ValidTexture2DDesc) {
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
    EXPECT_TRUE(result.IsOk());
}

TEST(RhiResourceDesc, ZeroWidthTextureFails) {
    duct::rhi::TextureDesc desc{};
    desc.width = 0;
    desc.height = 1;
    desc.format = duct::rhi::Format::R8G8B8A8_UNorm;
    const auto result = duct::rhi::Validate(desc);
    ASSERT_TRUE(result.IsErr());
    EXPECT_TRUE(result.GetError().Code() == duct::ErrorCode::InvalidData);
}

TEST(RhiResourceDesc, UndefinedFormatTextureFails) {
    duct::rhi::TextureDesc desc{};
    desc.width = 64;
    desc.height = 64;
    desc.format = duct::rhi::Format::Undefined;
    const auto result = duct::rhi::Validate(desc);
    ASSERT_TRUE(result.IsErr());
    EXPECT_TRUE(result.GetError().Code() == duct::ErrorCode::InvalidData);
}

TEST(RhiResourceDesc, Texture1DNotYetImplemented) {
    duct::rhi::TextureDesc desc{};
    desc.width = 256;
    desc.height = 1;
    desc.format = duct::rhi::Format::R8G8B8A8_UNorm;
    desc.dimension = duct::rhi::TextureDimension::Texture1D;
    const auto result = duct::rhi::Validate(desc);
    EXPECT_TRUE(result.IsErr());
    EXPECT_TRUE(result.GetError().Message().find("Texture1D not yet implemented") !=
                std::string_view::npos);
}

TEST(RhiResourceDesc, VolumeStorageUsesDepthForMipsAndCannotBeAnAttachment) {
    using namespace duct::rhi;
    const TextureDesc volume{.width = 5,
                             .height = 9,
                             .depth = 17,
                             .mipLevels = 5,
                             .format = Format::R16G16B16A16_SFloat,
                             .dimension = TextureDimension::Texture3D,
                             .usage = TextureUsage::Sampled | TextureUsage::Storage |
                                      TextureUsage::TransferDst};
    ASSERT_TRUE(Validate(volume).IsOk());
    auto invalid = volume;
    invalid.depth = 0;
    EXPECT_TRUE(Validate(invalid).IsErr());
    invalid = volume;
    invalid.mipLevels = 6;
    EXPECT_TRUE(Validate(invalid).IsErr());
    invalid = volume;
    invalid.arrayLayers = 2;
    EXPECT_TRUE(Validate(invalid).IsErr());
    invalid = volume;
    invalid.samples = 2;
    EXPECT_TRUE(Validate(invalid).IsErr());
    for (const auto usage : {TextureUsage::ColorAttachment, TextureUsage::DepthStencilAttachment}) {
        invalid = volume;
        invalid.usage = invalid.usage | usage;
        EXPECT_TRUE(Validate(invalid).IsErr());
    }
    for (const auto format : {Format::R8G8B8A8_SRGB, Format::BC1_UNorm, Format::D32_SFloat}) {
        invalid = volume;
        invalid.width = invalid.height = 16;
        invalid.format = format;
        invalid.usage = TextureUsage::Sampled;
        EXPECT_TRUE(Validate(invalid).IsErr()) << FormatName(format);
    }
    invalid = volume;
    invalid.optimizedClearValue.emplace();
    EXPECT_TRUE(Validate(invalid).IsErr());
}

TEST(RhiResourceDesc, TextureCubeDescIsValid) {
    const duct::rhi::TextureDesc desc{
        .width = 64,
        .height = 64,
        .depth = 1,
        .mipLevels = 6,
        .arrayLayers = 6,
        .format = duct::rhi::Format::R16G16B16A16_SFloat,
        .dimension = duct::rhi::TextureDimension::TextureCube,
        .usage = duct::rhi::TextureUsage::Sampled | duct::rhi::TextureUsage::TransferDst,
        .samples = 1,
        .debugName = "env_cubemap",
    };
    const auto result = duct::rhi::Validate(desc);
    EXPECT_TRUE(result.IsOk()) << result.GetError().Message();
}

TEST(RhiResourceDesc, TextureCubeNonSquareFails) {
    duct::rhi::TextureDesc desc{};
    desc.width = 64;
    desc.height = 128;
    desc.arrayLayers = 6;
    desc.mipLevels = 1;
    desc.format = duct::rhi::Format::R16G16B16A16_SFloat;
    desc.dimension = duct::rhi::TextureDimension::TextureCube;
    const auto result = duct::rhi::Validate(desc);
    ASSERT_TRUE(result.IsErr());
    EXPECT_TRUE(result.GetError().Message().find("width == height") != std::string_view::npos);
}

TEST(RhiResourceDesc, TextureCubeWrongArrayLayersFails) {
    duct::rhi::TextureDesc desc{};
    desc.width = 64;
    desc.height = 64;
    desc.arrayLayers = 1;
    desc.mipLevels = 1;
    desc.format = duct::rhi::Format::R16G16B16A16_SFloat;
    desc.dimension = duct::rhi::TextureDimension::TextureCube;
    const auto result = duct::rhi::Validate(desc);
    ASSERT_TRUE(result.IsErr());
    EXPECT_TRUE(result.GetError().Message().find("arrayLayers == 6") != std::string_view::npos);
}

TEST(RhiResourceDesc, Texture2DDepthGreaterThanOneFails) {
    duct::rhi::TextureDesc desc{};
    desc.width = 64;
    desc.height = 64;
    desc.depth = 4;
    desc.format = duct::rhi::Format::R8G8B8A8_UNorm;
    desc.dimension = duct::rhi::TextureDimension::Texture2D;
    const auto result = duct::rhi::Validate(desc);
    ASSERT_TRUE(result.IsErr());
    EXPECT_TRUE(result.GetError().Code() == duct::ErrorCode::InvalidData);
}

TEST(RhiResourceDesc, TextureDebugNameNullptrIsValid) {
    duct::rhi::TextureDesc desc{};
    desc.width = 64;
    desc.height = 64;
    desc.format = duct::rhi::Format::R8G8B8A8_UNorm;
    desc.debugName = nullptr;
    const auto result = duct::rhi::Validate(desc);
    EXPECT_TRUE(result.IsOk());
}

TEST(RhiResourceDesc, HdrSceneColorTextureDescIsValid) {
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
    EXPECT_TRUE(result.IsOk());
}

TEST(RhiResourceDesc, OptimizedColorClearRequiresColorAttachmentUsage) {
    duct::rhi::TextureDesc desc{};
    desc.width = 64;
    desc.height = 64;
    desc.format = duct::rhi::Format::R8G8B8A8_UNorm;
    desc.usage = duct::rhi::TextureUsage::Sampled;
    desc.optimizedClearValue = duct::rhi::TextureOptimizedClearValue{
        .color = {0.1F, 0.2F, 0.3F, 1.0F},
    };

    const auto result = duct::rhi::Validate(desc);

    ASSERT_TRUE(result.IsErr());
    EXPECT_TRUE(result.GetError().Message().find("ColorAttachment") != std::string_view::npos);
}

TEST(RhiResourceDesc, OptimizedColorClearRejectsNonFiniteComponents) {
    duct::rhi::TextureDesc desc{};
    desc.width = 64;
    desc.height = 64;
    desc.format = duct::rhi::Format::R16G16B16A16_SFloat;
    desc.usage = duct::rhi::TextureUsage::ColorAttachment;
    desc.optimizedClearValue = duct::rhi::TextureOptimizedClearValue{
        .color = {0.1F, std::nanf(""), 0.3F, 1.0F},
    };

    const auto result = duct::rhi::Validate(desc);

    ASSERT_TRUE(result.IsErr());
    EXPECT_TRUE(result.GetError().Message().find("finite") != std::string_view::npos);
}

TEST(RhiResourceDesc, OptimizedDepthClearRejectsOutOfRangeValue) {
    duct::rhi::TextureDesc desc{};
    desc.width = 64;
    desc.height = 64;
    desc.format = duct::rhi::Format::D32_SFloat;
    desc.usage = duct::rhi::TextureUsage::DepthStencilAttachment;
    desc.optimizedClearValue = duct::rhi::TextureOptimizedClearValue{.depth = 1.1F};

    const auto result = duct::rhi::Validate(desc);

    ASSERT_TRUE(result.IsErr());
    EXPECT_TRUE(result.GetError().Message().find("[0, 1]") != std::string_view::npos);
}

TEST(RhiResourceDesc, R16G16SFloatTextureDescIsValid) {
    const duct::rhi::TextureDesc desc{
        .width = 256,
        .height = 256,
        .depth = 1,
        .mipLevels = 1,
        .arrayLayers = 1,
        .format = duct::rhi::Format::R16G16_SFloat,
        .dimension = duct::rhi::TextureDimension::Texture2D,
        .usage = duct::rhi::TextureUsage::Sampled | duct::rhi::TextureUsage::TransferDst,
        .samples = 1,
        .debugName = "brdf_lut",
    };
    const auto result = duct::rhi::Validate(desc);
    EXPECT_TRUE(result.IsOk()) << result.GetError().Message();
}

TEST(RhiResourceDesc, TextureMipLevelsBeyondExtentFails) {
    duct::rhi::TextureDesc desc{};
    desc.width = 4;
    desc.height = 4;
    desc.depth = 1;
    desc.mipLevels = 4;
    desc.arrayLayers = 1;
    desc.format = duct::rhi::Format::R8G8B8A8_UNorm;
    desc.dimension = duct::rhi::TextureDimension::Texture2D;

    const auto result = duct::rhi::Validate(desc);
    ASSERT_TRUE(result.IsErr());
    EXPECT_TRUE(result.GetError().Message().find("mipLevels") != std::string_view::npos);
}

// --- Depth TextureDesc validation tests ---

TEST(RhiResourceDesc, DepthFormatExactlyDepthStencilAttachmentIsValid) {
    duct::rhi::TextureDesc desc{};
    desc.width = 1920;
    desc.height = 1080;
    desc.format = duct::rhi::Format::D32_SFloat;
    desc.usage = duct::rhi::TextureUsage::DepthStencilAttachment;
    const auto result = duct::rhi::Validate(desc);
    EXPECT_TRUE(result.IsOk());
}

TEST(RhiResourceDesc, DepthFormatWithColorAttachmentFails) {
    duct::rhi::TextureDesc desc{};
    desc.width = 1920;
    desc.height = 1080;
    desc.format = duct::rhi::Format::D32_SFloat;
    desc.usage = duct::rhi::TextureUsage::ColorAttachment;
    const auto result = duct::rhi::Validate(desc);
    ASSERT_TRUE(result.IsErr());
    EXPECT_TRUE(result.GetError().Code() == duct::ErrorCode::InvalidData);
}

TEST(RhiResourceDesc, DepthFormatWithDepthAndSampledIsValid) {
    duct::rhi::TextureDesc desc{};
    desc.width = 1920;
    desc.height = 1080;
    desc.format = duct::rhi::Format::D32_SFloat;
    desc.usage = duct::rhi::TextureUsage::DepthStencilAttachment | duct::rhi::TextureUsage::Sampled;
    const auto result = duct::rhi::Validate(desc);
    EXPECT_TRUE(result.IsOk()) << result.GetError().Message();
}

TEST(RhiResourceDesc, DepthFormatWithSampledOnlyFails) {
    duct::rhi::TextureDesc desc{};
    desc.width = 1920;
    desc.height = 1080;
    desc.format = duct::rhi::Format::D32_SFloat;
    desc.usage = duct::rhi::TextureUsage::Sampled;
    const auto result = duct::rhi::Validate(desc);
    ASSERT_TRUE(result.IsErr());
    EXPECT_TRUE(result.GetError().Code() == duct::ErrorCode::InvalidData);
}

TEST(RhiResourceDesc, DepthAttachmentsSupportNativeTransferWithOrWithoutSampling) {
    using namespace duct::rhi;
    for (const auto format : {Format::D16_UNorm, Format::D32_SFloat})
        for (const auto sampled : {TextureUsage::None, TextureUsage::Sampled}) {
            TextureDesc desc{.width = 65,
                             .height = 7,
                             .format = format,
                             .usage = TextureUsage::DepthStencilAttachment | sampled |
                                      TextureUsage::TransferSrc | TextureUsage::TransferDst};
            EXPECT_TRUE(Validate(desc).IsOk());
        }
}

TEST(RhiResourceDesc, DepthFormatWithTransferSrcFails) {
    duct::rhi::TextureDesc desc{};
    desc.width = 1920;
    desc.height = 1080;
    desc.format = duct::rhi::Format::D32_SFloat;
    desc.usage = duct::rhi::TextureUsage::TransferSrc;
    const auto result = duct::rhi::Validate(desc);
    ASSERT_TRUE(result.IsErr());
    EXPECT_TRUE(result.GetError().Code() == duct::ErrorCode::InvalidData);
}

TEST(RhiResourceDesc, DepthFormatWithTransferDstFails) {
    duct::rhi::TextureDesc desc{};
    desc.width = 1920;
    desc.height = 1080;
    desc.format = duct::rhi::Format::D32_SFloat;
    desc.usage = duct::rhi::TextureUsage::TransferDst;
    const auto result = duct::rhi::Validate(desc);
    ASSERT_TRUE(result.IsErr());
    EXPECT_TRUE(result.GetError().Code() == duct::ErrorCode::InvalidData);
}

TEST(RhiResourceDesc, DepthFormatWithStorageFails) {
    duct::rhi::TextureDesc desc{};
    desc.width = 1920;
    desc.height = 1080;
    desc.format = duct::rhi::Format::D32_SFloat;
    desc.usage = duct::rhi::TextureUsage::Storage;
    const auto result = duct::rhi::Validate(desc);
    ASSERT_TRUE(result.IsErr());
    EXPECT_TRUE(result.GetError().Code() == duct::ErrorCode::InvalidData);
}

TEST(RhiResourceDesc, ColorFormatWithDepthStencilAttachmentFails) {
    duct::rhi::TextureDesc desc{};
    desc.width = 1920;
    desc.height = 1080;
    desc.format = duct::rhi::Format::R8G8B8A8_UNorm;
    desc.usage = duct::rhi::TextureUsage::DepthStencilAttachment;
    const auto result = duct::rhi::Validate(desc);
    ASSERT_TRUE(result.IsErr());
    EXPECT_TRUE(result.GetError().Code() == duct::ErrorCode::InvalidData);
}

// --- SamplerDesc validation tests ---

TEST(RhiResourceDesc, ValidSamplerDesc) {
    const duct::rhi::SamplerDesc desc{
        .minFilter = duct::rhi::FilterMode::Linear,
        .magFilter = duct::rhi::FilterMode::Linear,
        .mipFilter = duct::rhi::FilterMode::Linear,
        .addressU = duct::rhi::AddressMode::Repeat,
        .addressV = duct::rhi::AddressMode::Repeat,
        .addressW = duct::rhi::AddressMode::Repeat,
        .mipLodBias = 0.0f,
        .minLod = 0.0f,
        .maxLod = 4.0f,
        .maxAnisotropy = 16.0f,
        .compareOp = duct::rhi::CompareOp::Never,
        .enableCompare = false,
        .debugName = "test_sampler",
    };
    const auto result = duct::rhi::Validate(desc);
    EXPECT_TRUE(result.IsOk());
}

TEST(RhiResourceDesc, NegativeAnisotropyFails) {
    duct::rhi::SamplerDesc desc{};
    desc.maxAnisotropy = -1.0f;
    const auto result = duct::rhi::Validate(desc);
    ASSERT_TRUE(result.IsErr());
    EXPECT_TRUE(result.GetError().Code() == duct::ErrorCode::InvalidData);
}

TEST(RhiResourceDesc, NanMipLodBiasFails) {
    duct::rhi::SamplerDesc desc{};
    desc.mipLodBias = std::nanf("");
    const auto result = duct::rhi::Validate(desc);
    ASSERT_TRUE(result.IsErr());
    EXPECT_TRUE(result.GetError().Code() == duct::ErrorCode::InvalidData);
}

TEST(RhiResourceDesc, SamplerLodRangeAllowsPrefilterMipChains) {
    duct::rhi::SamplerDesc desc{};
    desc.mipFilter = duct::rhi::FilterMode::Linear;
    desc.minLod = 0.0f;
    desc.maxLod = 7.0f;
    const auto result = duct::rhi::Validate(desc);
    EXPECT_TRUE(result.IsOk());
}

TEST(RhiResourceDesc, SamplerMinLodAboveMaxLodFails) {
    duct::rhi::SamplerDesc desc{};
    desc.minLod = 2.0f;
    desc.maxLod = 1.0f;
    const auto result = duct::rhi::Validate(desc);
    ASSERT_TRUE(result.IsErr());
    EXPECT_TRUE(result.GetError().Code() == duct::ErrorCode::InvalidData);
}

TEST(RhiResourceDesc, SamplerNanMaxLodFails) {
    duct::rhi::SamplerDesc desc{};
    desc.maxLod = std::nanf("");
    const auto result = duct::rhi::Validate(desc);
    ASSERT_TRUE(result.IsErr());
    EXPECT_TRUE(result.GetError().Code() == duct::ErrorCode::InvalidData);
}

// --- Bit flag operator tests ---

TEST(RhiResourceDesc, BufferUsageBitwiseOps) {
    using duct::rhi::BufferUsage;
    const auto combined = BufferUsage::Vertex | BufferUsage::Index;
    EXPECT_TRUE(duct::rhi::HasAnyFlag(combined, BufferUsage::Vertex));
    EXPECT_TRUE(duct::rhi::HasAnyFlag(combined, BufferUsage::Index));
    EXPECT_TRUE(!duct::rhi::HasAnyFlag(combined, BufferUsage::Uniform));

    const auto removed = combined & ~BufferUsage::Index;
    EXPECT_TRUE(duct::rhi::HasAnyFlag(removed, BufferUsage::Vertex));
    EXPECT_TRUE(!duct::rhi::HasAnyFlag(removed, BufferUsage::Index));
}

TEST(RhiResourceDesc, TextureUsageBitwiseOps) {
    using duct::rhi::TextureUsage;
    const auto combined = TextureUsage::Sampled | TextureUsage::ColorAttachment;
    EXPECT_TRUE(duct::rhi::HasAnyFlag(combined, TextureUsage::Sampled));
    EXPECT_TRUE(duct::rhi::HasAnyFlag(combined, TextureUsage::ColorAttachment));
    EXPECT_TRUE(!duct::rhi::HasAnyFlag(combined, TextureUsage::Storage));
}

TEST(RhiResourceDesc, ResourceStateDepthStatesAreExplicit) {
    EXPECT_TRUE(duct::rhi::ResourceState::DepthWrite != duct::rhi::ResourceState::DepthRead);
    EXPECT_TRUE(duct::rhi::ResourceState::DepthWrite != duct::rhi::ResourceState::ShaderRead);
    EXPECT_TRUE(duct::rhi::ResourceState::DepthRead != duct::rhi::ResourceState::ColorAttachment);
}

TEST(RhiResourceDesc, AccelerationStructureDescDefaultsToAsDomain) {
    const duct::rhi::AccelerationStructureDesc desc{
        .sizeBytes = 4096,
        .debugName = "blas",
    };

    const auto result = duct::rhi::Validate(desc);

    EXPECT_TRUE(result.IsOk()) << result.GetError().Message();
    EXPECT_EQ(desc.kind, duct::rhi::AccelerationStructureKind::BottomLevel);
    EXPECT_EQ(desc.memoryDomain, duct::rhi::GpuMemoryDomain::AccelerationStructure);
}

TEST(RhiResourceDesc, AccelerationStructureDescRejectsZeroSize) {
    const duct::rhi::AccelerationStructureDesc desc{};

    const auto result = duct::rhi::Validate(desc);

    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError().Code(), duct::ErrorCode::InvalidData);
    EXPECT_NE(result.GetError().Message().find("sizeBytes"), std::string_view::npos);
}

TEST(RhiResourceDesc, AccelerationStructureDescRejectsScratchDomain) {
    const duct::rhi::AccelerationStructureDesc desc{
        .sizeBytes = 4096,
        .memoryDomain = duct::rhi::GpuMemoryDomain::AccelerationStructureScratch,
    };

    const auto result = duct::rhi::Validate(desc);

    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError().Code(), duct::ErrorCode::InvalidData);
    EXPECT_NE(result.GetError().Message().find("AccelerationStructure"), std::string_view::npos);
}

TEST(RhiResourceDesc, AccelerationStructureStatesAreExplicit) {
    EXPECT_TRUE(duct::rhi::ResourceState::AccelerationStructureBuild !=
                duct::rhi::ResourceState::Common);
    EXPECT_TRUE(duct::rhi::ResourceState::AccelerationStructureRead !=
                duct::rhi::ResourceState::Common);
    EXPECT_TRUE(duct::rhi::ResourceState::AccelerationStructureScratch !=
                duct::rhi::ResourceState::Common);
}

// --- BufferTextureCopyRegion validation tests ---

TEST(RhiResourceDesc, ValidBufferTextureCopyRegion) {
    const duct::rhi::BufferTextureCopyRegion region{
        .width = 4,
        .height = 4,
        .depth = 1,
    };
    const auto result = duct::rhi::Validate(region);
    EXPECT_TRUE(result.IsOk());
}

TEST(RhiResourceDesc, VolumeUploadChecksPaddedSlicesAndRejectsTheSameRegionFor2D) {
    using namespace duct::rhi;
    const BufferTextureCopyRegion copy{.bufferOffset = 8,
                                       .bufferRowLength = 4,
                                       .bufferImageHeight = 4,
                                       .offsetZ = 1,
                                       .width = 2,
                                       .height = 2,
                                       .depth = 2};
    ASSERT_TRUE(Validate(copy).IsOk());
    BufferInfo bytes{.size = 184, .usage = BufferUsage::TransferSrc};
    TextureInfo texture{.width = 17,
                        .height = 9,
                        .depth = 5,
                        .mipLevels = 1,
                        .arrayLayers = 1,
                        .format = Format::R16G16B16A16_SFloat,
                        .dimension = TextureDimension::Texture3D,
                        .usage = TextureUsage::TransferDst};
    ASSERT_TRUE(ValidateVolumeUpload(bytes, texture, copy, 4, 1).IsOk());
    --bytes.size;
    EXPECT_TRUE(ValidateVolumeUpload(bytes, texture, copy, 4, 1).IsErr());
    ++bytes.size;
    TextureCopyRegion recorded{
        .destinationOffsetZ = 1, .width = 2, .height = 2, .depth = 2, .slicePitch = 128};
    EXPECT_TRUE(ValidateBufferTextureUpload(bytes, 8, 32, texture, recorded, 4, 1).IsOk());
    recorded.slicePitch = 129;
    EXPECT_TRUE(ValidateBufferTextureUpload(bytes, 8, 32, texture, recorded, 4, 1).IsErr());
    recorded.slicePitch = 32;
    EXPECT_TRUE(ValidateBufferTextureUpload(bytes, 8, 32, texture, recorded, 4, 1).IsErr());
    recorded.slicePitch = 128;
    recorded.destinationOffsetZ = 4;
    EXPECT_TRUE(ValidateBufferTextureUpload(bytes, 8, 32, texture, recorded, 4, 1).IsErr());
    recorded.destinationOffsetZ = 1;
    texture.dimension = TextureDimension::Texture2D;
    texture.depth = 1;
    EXPECT_TRUE(ValidateBufferTextureUpload(bytes, 8, 32, texture, recorded, 4, 1).IsErr());
}

TEST(RhiResourceDesc, BufferTextureCopyRegionUnalignedOffsetFails) {
    duct::rhi::BufferTextureCopyRegion region{};
    region.bufferOffset = 2;
    region.width = 4;
    region.height = 4;
    region.depth = 1;

    const auto result = duct::rhi::Validate(region);
    ASSERT_TRUE(result.IsErr());
    EXPECT_TRUE(result.GetError().Code() == duct::ErrorCode::InvalidData);
}

TEST(RhiResourceDesc, CopyRegionWithMipAndArrayLayerIsValid) {
    duct::rhi::BufferTextureCopyRegion region{};
    region.bufferOffset = 0;
    region.bufferRowLength = 0;
    region.subresource.mipLevel = 2;
    region.subresource.arrayLayer = 4;
    region.width = 16;
    region.height = 16;
    region.depth = 1;

    const auto result = duct::rhi::Validate(region);
    EXPECT_TRUE(result.IsOk()) << result.GetError().Message();
}

TEST(RhiResourceDesc, CopyRegionWithExplicitRowLengthIsValid) {
    duct::rhi::BufferTextureCopyRegion region{};
    region.bufferRowLength = 64;
    region.width = 16;
    region.height = 16;
    region.depth = 1;

    const auto result = duct::rhi::Validate(region);
    EXPECT_TRUE(result.IsOk()) << result.GetError().Message();
}

TEST(RhiResourceDesc, CopyRegionRowLengthSmallerThanWidthFails) {
    duct::rhi::BufferTextureCopyRegion region{};
    region.bufferRowLength = 8;
    region.width = 16;
    region.height = 16;
    region.depth = 1;

    const auto result = duct::rhi::Validate(region);
    EXPECT_TRUE(result.IsErr());
}

// ── Aliasing barrier validation ───────────────────────────────────────────

using duct::rhi::AliasedResourceKind;
using duct::rhi::AliasedResourceRef;
using duct::rhi::BackingBlockHandle;
using duct::rhi::BufferHandle;
using duct::rhi::ResourceAliasingBarrierDesc;
using duct::rhi::ResourceBarrierDesc;
using duct::rhi::ResourceBarrierKind;
using duct::rhi::TextureHandle;

TEST(RhiResourceDesc, AliasingBarrierValidWithBeforeAndAfterTexture) {
    ResourceBarrierDesc desc{};
    desc.kind = ResourceBarrierKind::Aliasing;
    desc.aliasing.backingBlock = BackingBlockHandle{1, 1};
    desc.aliasing.offset = 0;
    desc.aliasing.size = 4096;
    desc.aliasing.before.kind = AliasedResourceKind::Texture;
    desc.aliasing.before.texture = TextureHandle{2, 1};
    desc.aliasing.after.kind = AliasedResourceKind::Texture;
    desc.aliasing.after.texture = TextureHandle{3, 1};
    EXPECT_TRUE(duct::rhi::ValidateResourceBarrierDesc(desc).IsOk());
}

TEST(RhiResourceDesc, AliasingBarrierValidWithFreshSlotAndAfterBuffer) {
    // "before" is invalid-allowed when the slot is fresh.
    ResourceBarrierDesc desc{};
    desc.kind = ResourceBarrierKind::Aliasing;
    desc.aliasing.backingBlock = BackingBlockHandle{1, 1};
    desc.aliasing.offset = 256;
    desc.aliasing.size = 1024;
    desc.aliasing.before.kind = AliasedResourceKind::None;
    desc.aliasing.after.kind = AliasedResourceKind::Buffer;
    desc.aliasing.after.buffer = BufferHandle{4, 1};
    EXPECT_TRUE(duct::rhi::ValidateResourceBarrierDesc(desc).IsOk());
}

TEST(RhiResourceDesc, AliasingBarrierRejectsMissingBackingBlock) {
    ResourceBarrierDesc desc{};
    desc.kind = ResourceBarrierKind::Aliasing;
    desc.aliasing.size = 1024;
    desc.aliasing.after.kind = AliasedResourceKind::Buffer;
    desc.aliasing.after.buffer = BufferHandle{4, 1};
    EXPECT_TRUE(duct::rhi::ValidateResourceBarrierDesc(desc).IsErr());
}

TEST(RhiResourceDesc, AliasingBarrierRejectsZeroSize) {
    ResourceBarrierDesc desc{};
    desc.kind = ResourceBarrierKind::Aliasing;
    desc.aliasing.backingBlock = BackingBlockHandle{1, 1};
    desc.aliasing.size = 0;
    desc.aliasing.after.kind = AliasedResourceKind::Buffer;
    desc.aliasing.after.buffer = BufferHandle{4, 1};
    EXPECT_TRUE(duct::rhi::ValidateResourceBarrierDesc(desc).IsErr());
}

TEST(RhiResourceDesc, AliasingBarrierRejectsMissingAfterResource) {
    ResourceBarrierDesc desc{};
    desc.kind = ResourceBarrierKind::Aliasing;
    desc.aliasing.backingBlock = BackingBlockHandle{1, 1};
    desc.aliasing.size = 1024;
    desc.aliasing.after.kind = AliasedResourceKind::None;
    EXPECT_TRUE(duct::rhi::ValidateResourceBarrierDesc(desc).IsErr());
}

TEST(RhiResourceDesc, AliasingBarrierRejectsSetBeforeAfterState) {
    ResourceBarrierDesc desc{};
    desc.kind = ResourceBarrierKind::Aliasing;
    desc.aliasing.backingBlock = BackingBlockHandle{1, 1};
    desc.aliasing.size = 1024;
    desc.aliasing.after.kind = AliasedResourceKind::Buffer;
    desc.aliasing.after.buffer = BufferHandle{4, 1};
    desc.before = duct::rhi::ResourceState::CopyDst;
    EXPECT_TRUE(duct::rhi::ValidateResourceBarrierDesc(desc).IsErr());
    desc.before = duct::rhi::ResourceState::Undefined;
    desc.after = duct::rhi::ResourceState::CopyDst;
    EXPECT_TRUE(duct::rhi::ValidateResourceBarrierDesc(desc).IsErr());
}

TEST(RhiResourceDesc, AliasingBarrierRejectsTextureHandleFieldSet) {
    ResourceBarrierDesc desc{};
    desc.kind = ResourceBarrierKind::Aliasing;
    desc.aliasing.backingBlock = BackingBlockHandle{1, 1};
    desc.aliasing.size = 1024;
    desc.aliasing.after.kind = AliasedResourceKind::Buffer;
    desc.aliasing.after.buffer = BufferHandle{4, 1};
    desc.texture.kind = duct::rhi::RenderingAttachmentTargetKind::Texture;
    desc.texture.texture = TextureHandle{5, 1};
    EXPECT_TRUE(duct::rhi::ValidateResourceBarrierDesc(desc).IsErr());
}

TEST(RhiResourceDesc, AliasingBarrierRejectsAfterBufferWithTextureHandle) {
    ResourceBarrierDesc desc{};
    desc.kind = ResourceBarrierKind::Aliasing;
    desc.aliasing.backingBlock = BackingBlockHandle{1, 1};
    desc.aliasing.size = 1024;
    desc.aliasing.after.kind = AliasedResourceKind::Buffer;
    desc.aliasing.after.buffer = BufferHandle{4, 1};
    desc.aliasing.after.texture = TextureHandle{5, 1};
    EXPECT_TRUE(duct::rhi::ValidateResourceBarrierDesc(desc).IsErr());
}

TEST(RhiResourceDesc, MergedBackingRequirementValidatesCompatibleResult) {
    duct::rhi::MergedBackingRequirement merged{};
    merged.compatible = true;
    merged.allowedKinds = duct::rhi::PlacedResourceKind::Buffer;
    merged.requiredAllocationSize = 4096;
    merged.requiredAllocationAlignment = 256;
    merged.memoryCompatibilityMask = 0x3;
    merged.backingBlockAlignment = 256;
    merged.memberCount = 2;
    EXPECT_TRUE(duct::rhi::Validate(merged).IsOk());

    merged.requiredAllocationSize = 0;
    EXPECT_TRUE(duct::rhi::Validate(merged).IsErr());
    merged.requiredAllocationSize = 4096;

    merged.memoryCompatibilityMask = 0;
    EXPECT_TRUE(duct::rhi::Validate(merged).IsErr());
    merged.memoryCompatibilityMask = 0x3;

    merged.memberCount = 0;
    EXPECT_TRUE(duct::rhi::Validate(merged).IsErr());
}

TEST(RhiResourceDesc, MergedBackingRequirementSkipsValidationForIncompatible) {
    duct::rhi::MergedBackingRequirement merged{};
    merged.compatible = false;
    merged.rejectionReason = "test rejection";
    // Incompatible merges carry only a reason; field validation is skipped.
    EXPECT_TRUE(duct::rhi::Validate(merged).IsOk());
}

TEST(RhiGpuAllocation, DomainMappingsAndNamesAreStable) {
    using duct::rhi::DomainForGpuMemoryDomain;
    using duct::rhi::DomainForMemoryUsage;
    using duct::rhi::GpuAllocationDomain;
    using duct::rhi::GpuAllocationResourceKind;
    using duct::rhi::GpuMemoryDomain;
    using duct::rhi::MemoryUsage;
    using duct::rhi::ToString;

    EXPECT_EQ(DomainForGpuMemoryDomain(GpuMemoryDomain::DeviceLocal),
              GpuAllocationDomain::DeviceLocal);
    EXPECT_EQ(DomainForGpuMemoryDomain(GpuMemoryDomain::DeviceLocalHostVisible),
              GpuAllocationDomain::DeviceLocalHostVisible);
    EXPECT_EQ(DomainForGpuMemoryDomain(GpuMemoryDomain::Upload), GpuAllocationDomain::Upload);
    EXPECT_EQ(DomainForGpuMemoryDomain(GpuMemoryDomain::Readback), GpuAllocationDomain::Readback);
    EXPECT_EQ(DomainForGpuMemoryDomain(GpuMemoryDomain::TransientFrame),
              GpuAllocationDomain::TransientFrame);
    EXPECT_EQ(DomainForGpuMemoryDomain(GpuMemoryDomain::BackendPrivate),
              GpuAllocationDomain::BackendPrivate);
    EXPECT_EQ(DomainForGpuMemoryDomain(GpuMemoryDomain::AccelerationStructure),
              GpuAllocationDomain::DeviceLocal);
    EXPECT_EQ(DomainForGpuMemoryDomain(GpuMemoryDomain::AccelerationStructureScratch),
              GpuAllocationDomain::DeviceLocal);

    EXPECT_EQ(DomainForMemoryUsage(MemoryUsage::GpuOnly), GpuAllocationDomain::DeviceLocal);
    EXPECT_EQ(DomainForMemoryUsage(MemoryUsage::CpuToGpu), GpuAllocationDomain::Upload);
    EXPECT_EQ(DomainForMemoryUsage(MemoryUsage::GpuToCpu), GpuAllocationDomain::Readback);

    EXPECT_STREQ(ToString(GpuAllocationDomain::DeviceLocal), "DeviceLocal");
    EXPECT_STREQ(ToString(GpuAllocationDomain::DeviceLocalHostVisible), "DeviceLocalHostVisible");
    EXPECT_STREQ(ToString(GpuAllocationDomain::Upload), "Upload");
    EXPECT_STREQ(ToString(GpuAllocationDomain::Readback), "Readback");
    EXPECT_STREQ(ToString(GpuAllocationDomain::TransientFrame), "TransientFrame");
    EXPECT_STREQ(ToString(GpuAllocationDomain::BackendPrivate), "BackendPrivate");
    EXPECT_STREQ(ToString(GpuAllocationDomain::Count), "Unknown");

    EXPECT_STREQ(ToString(GpuAllocationResourceKind::Buffer), "Buffer");
    EXPECT_STREQ(ToString(GpuAllocationResourceKind::Texture), "Texture");
    EXPECT_STREQ(ToString(GpuAllocationResourceKind::BackendPrivate), "BackendPrivate");
}

} // namespace

TEST(RhiAccelerationStructure, RejectsAReadbackBuildInputAndNonStaticStorage) {
    using namespace duct::rhi;
    const BufferDesc input{.size = 64,
                           .usage = BufferUsage::DeviceAddressable |
                                    BufferUsage::AccelerationStructureBuildInput,
                           .memoryUsage = MemoryUsage::GpuToCpu};
    EXPECT_TRUE(Validate(input).IsErr());
    const AccelerationStructureDesc storage{
        .sizeBytes = 512, .buildFlags = AccelerationStructureBuildFlags::AllowUpdate};
    EXPECT_TRUE(Validate(storage).IsErr());
}

TEST(RhiAccelerationStructure, RejectsAnInstanceIdOutsideTheNative24BitField) {
    using namespace duct::rhi;
    const AccelerationStructureInstance instance{.instanceCustomIndex = 0x1000000U,
                                                 .blas = AccelerationStructureHandle{1, 1}};
    const auto result = Validate(instance);
    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError().Code(), duct::ErrorCode::InvalidData);
}
