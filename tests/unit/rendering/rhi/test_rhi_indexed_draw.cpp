#include "engine/rendering/rhi/rhi_command_list.h"
#include "engine/rendering/rhi/rhi_handles.h"
#include "engine/rendering/rhi/rhi_pipeline.h"
#include "engine/rendering/rhi/rhi_rendering.h"
#include "engine/rendering/rhi/rhi_types.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <gtest/gtest.h>
#include <span>
#include <string_view>
#include <vector>

namespace {

using duct::ErrorCode;
using duct::rhi::BufferHandle;
using duct::rhi::PipelineHandle;
using duct::rhi::ResourceBarrierDesc;
using duct::rhi::ResourceBarrierKind;
using duct::rhi::ResourceState;
using duct::rhi::ShaderStageMask;

constexpr std::uint32_t kTestMaxPushConstantBytes = 128;

// ===========================================================================
// ValidateDrawIndexedArgs
// ===========================================================================

TEST(RhiIndexedDraw, ValidateDrawIndexedArgsValid) {
    auto r = duct::rhi::ValidateDrawIndexedArgs(3, 1);
    ASSERT_TRUE(r.IsOk());
}

TEST(RhiIndexedDraw, ValidateDrawIndexedArgsZeroIndexCount) {
    auto r = duct::rhi::ValidateDrawIndexedArgs(0, 1);
    ASSERT_TRUE(r.IsErr());
    EXPECT_TRUE(r.GetError().Code() == ErrorCode::InvalidData);
}

TEST(RhiIndexedDraw, ValidateDrawIndexedArgsZeroInstanceCount) {
    auto r = duct::rhi::ValidateDrawIndexedArgs(3, 0);
    ASSERT_TRUE(r.IsErr());
    EXPECT_TRUE(r.GetError().Code() == ErrorCode::InvalidData);
}

TEST(RhiTextureCopy, ValidatesPresentationTargetToTextureContract) {
    const duct::rhi::RenderingAttachmentTarget presentation{
        .kind = duct::rhi::RenderingAttachmentTargetKind::PresentationTarget,
        .presentationTarget = duct::rhi::PresentationTargetHandle{7, 3},
    };
    const duct::rhi::TextureHandle destination{1, 1};
    const duct::rhi::TextureCopyRegion region{.width = 128, .height = 64, .depth = 1};
    EXPECT_TRUE(duct::rhi::ValidateTextureCopyRegion(presentation, destination, region).IsOk());
}

TEST(RhiTextureCopy, RejectsInvalidHandlesZeroExtentAndPresentationSubresource) {
    const duct::rhi::RenderingAttachmentTarget presentation{
        .kind = duct::rhi::RenderingAttachmentTargetKind::PresentationTarget,
        .presentationTarget = duct::rhi::PresentationTargetHandle{7, 3},
    };
    const duct::rhi::TextureHandle destination{1, 1};
    EXPECT_TRUE(duct::rhi::ValidateTextureCopyRegion(
                    presentation, {}, duct::rhi::TextureCopyRegion{.width = 1, .height = 1})
                    .IsErr());
    EXPECT_TRUE(duct::rhi::ValidateTextureCopyRegion(presentation, destination, {}).IsErr());
    EXPECT_TRUE(duct::rhi::ValidateTextureCopyRegion(
                    presentation, destination,
                    duct::rhi::TextureCopyRegion{
                        .sourceSubresource = {.mipLevel = 1}, .width = 1, .height = 1})
                    .IsErr());
}

// ===========================================================================
// ValidatePushConstantsArgs
// ===========================================================================

TEST(RhiIndexedDraw, ValidatePushConstantsArgsValid) {
    PipelineHandle layout(1, 1);
    std::byte data[4]{};
    auto r = duct::rhi::ValidatePushConstantsArgs(layout, ShaderStageMask::Vertex, 0,
                                                  std::as_bytes(std::span{data}),
                                                  kTestMaxPushConstantBytes);
    EXPECT_TRUE(r.IsOk());
}

TEST(RhiIndexedDraw, ValidatePushConstantsArgsInvalidLayout) {
    PipelineHandle layout{}; // invalid
    std::byte data[4]{};
    auto r = duct::rhi::ValidatePushConstantsArgs(layout, ShaderStageMask::Vertex, 0,
                                                  std::as_bytes(std::span{data}),
                                                  kTestMaxPushConstantBytes);
    ASSERT_TRUE(r.IsErr());
    EXPECT_TRUE(r.GetError().Code() == ErrorCode::InvalidData);
}

TEST(RhiIndexedDraw, ValidatePushConstantsArgsNoneStages) {
    PipelineHandle layout(1, 1);
    std::byte data[4]{};
    auto r = duct::rhi::ValidatePushConstantsArgs(layout, ShaderStageMask::None, 0,
                                                  std::as_bytes(std::span{data}),
                                                  kTestMaxPushConstantBytes);
    ASSERT_TRUE(r.IsErr());
    EXPECT_TRUE(r.GetError().Code() == ErrorCode::InvalidData);
}

TEST(RhiIndexedDraw, ValidatePushConstantsArgsEmptyData) {
    PipelineHandle layout(1, 1);
    std::span<const std::byte> empty{};
    auto r = duct::rhi::ValidatePushConstantsArgs(layout, ShaderStageMask::Vertex, 0, empty,
                                                  kTestMaxPushConstantBytes);
    ASSERT_TRUE(r.IsErr());
    EXPECT_TRUE(r.GetError().Code() == ErrorCode::InvalidData);
}

TEST(RhiIndexedDraw, ValidatePushConstantsArgsOffsetNotAligned) {
    PipelineHandle layout(1, 1);
    std::byte data[4]{};
    auto r = duct::rhi::ValidatePushConstantsArgs(layout, ShaderStageMask::Vertex, 1,
                                                  std::as_bytes(std::span{data}),
                                                  kTestMaxPushConstantBytes);
    ASSERT_TRUE(r.IsErr());
    EXPECT_TRUE(r.GetError().Code() == ErrorCode::InvalidData);
}

TEST(RhiIndexedDraw, ValidatePushConstantsArgsSizeNotAligned) {
    PipelineHandle layout(1, 1);
    std::byte data[3]{};
    auto r = duct::rhi::ValidatePushConstantsArgs(layout, ShaderStageMask::Vertex, 0,
                                                  std::as_bytes(std::span{data}),
                                                  kTestMaxPushConstantBytes);
    ASSERT_TRUE(r.IsErr());
    EXPECT_TRUE(r.GetError().Code() == ErrorCode::InvalidData);
}

TEST(RhiIndexedDraw, ValidatePushConstantsArgsMaxBytesExceeded) {
    PipelineHandle layout(1, 1);
    std::byte data[128]{};
    auto r = duct::rhi::ValidatePushConstantsArgs(layout, ShaderStageMask::Vertex, 1,
                                                  std::as_bytes(std::span{data}),
                                                  kTestMaxPushConstantBytes);
    ASSERT_TRUE(r.IsErr());
    EXPECT_TRUE(r.GetError().Code() == ErrorCode::InvalidData);
}

TEST(RhiIndexedDraw, ValidatePushConstantsArgsOverflow) {
    PipelineHandle layout(1, 1);
    std::byte data[128]{};
    // offset near max plus large size overflows
    auto r = duct::rhi::ValidatePushConstantsArgs(layout, ShaderStageMask::Vertex, 0xFFFFFFFC,
                                                  std::as_bytes(std::span{data}),
                                                  kTestMaxPushConstantBytes);
    ASSERT_TRUE(r.IsErr());
    EXPECT_TRUE(r.GetError().Code() == ErrorCode::InvalidData);
}

// ===========================================================================
// ValidateIndexBufferBinding
// ===========================================================================

TEST(RhiIndexedDraw, ValidateIndexBufferBindingValid) {
    BufferHandle buffer(1, 1);
    auto r = duct::rhi::ValidateIndexBufferBinding(buffer, 0);
    EXPECT_TRUE(r.IsOk());
}

TEST(RhiIndexedDraw, ValidateIndexBufferBindingInvalid) {
    BufferHandle buffer{}; // invalid
    auto r = duct::rhi::ValidateIndexBufferBinding(buffer, 0);
    ASSERT_TRUE(r.IsErr());
    EXPECT_TRUE(r.GetError().Code() == ErrorCode::InvalidData);
}

TEST(RhiIndexedDraw, ValidateIndexBufferBindingUnalignedOffset) {
    BufferHandle buffer(1, 1);
    auto r = duct::rhi::ValidateIndexBufferBinding(buffer, 2);
    ASSERT_TRUE(r.IsErr());
    EXPECT_TRUE(r.GetError().Code() == ErrorCode::InvalidData);
}

// ===========================================================================
// PipelineLayoutDesc validation
// ===========================================================================

TEST(RhiIndexedDraw, PipelineLayoutDescEmptyPushConstantRanges) {
    // Empty push constant ranges should be valid (no error).
    duct::rhi::PipelineLayoutDesc desc{};
    desc.pushConstantRanges = {};
    desc.bindGroupLayouts = {};
    auto r = duct::rhi::Validate(desc);
    EXPECT_TRUE(r.IsOk());
}

TEST(RhiIndexedDraw, PipelineLayoutDescPushConstantRangeNoneStages) {
    duct::rhi::PushConstantRange range{};
    range.stages = ShaderStageMask::None;
    range.offset = 0;
    range.size = 4;

    std::vector<duct::rhi::PushConstantRange> ranges{range};
    duct::rhi::PipelineLayoutDesc desc{};
    desc.pushConstantRanges = ranges;
    auto r = duct::rhi::Validate(desc);
    ASSERT_TRUE(r.IsErr());
    EXPECT_TRUE(r.GetError().Code() == ErrorCode::InvalidData);
}

TEST(RhiIndexedDraw, PipelineLayoutDescPushConstantRangeZeroSize) {
    duct::rhi::PushConstantRange range{};
    range.stages = ShaderStageMask::Vertex;
    range.offset = 0;
    range.size = 0;

    std::vector<duct::rhi::PushConstantRange> ranges{range};
    duct::rhi::PipelineLayoutDesc desc{};
    desc.pushConstantRanges = ranges;
    auto r = duct::rhi::Validate(desc);
    ASSERT_TRUE(r.IsErr());
    EXPECT_TRUE(r.GetError().Code() == ErrorCode::InvalidData);
}

TEST(RhiIndexedDraw, PipelineLayoutDescPushConstantRangeUnalignedOffset) {
    duct::rhi::PushConstantRange range{};
    range.stages = ShaderStageMask::Vertex;
    range.offset = 1;
    range.size = 4;

    std::vector<duct::rhi::PushConstantRange> ranges{range};
    duct::rhi::PipelineLayoutDesc desc{};
    desc.pushConstantRanges = ranges;
    auto r = duct::rhi::Validate(desc);
    ASSERT_TRUE(r.IsErr());
    EXPECT_TRUE(r.GetError().Code() == ErrorCode::InvalidData);
}

TEST(RhiIndexedDraw, PipelineLayoutDescPushConstantRangeUnalignedSize) {
    duct::rhi::PushConstantRange range{};
    range.stages = ShaderStageMask::Vertex;
    range.offset = 0;
    range.size = 3;

    std::vector<duct::rhi::PushConstantRange> ranges{range};
    duct::rhi::PipelineLayoutDesc desc{};
    desc.pushConstantRanges = ranges;
    auto r = duct::rhi::Validate(desc);
    ASSERT_TRUE(r.IsErr());
    EXPECT_TRUE(r.GetError().Code() == ErrorCode::InvalidData);
}

TEST(RhiIndexedDraw, PipelineLayoutDescPushConstantRangeOverlapping) {
    duct::rhi::PushConstantRange range1{};
    range1.stages = ShaderStageMask::Vertex;
    range1.offset = 0;
    range1.size = 8;

    duct::rhi::PushConstantRange range2{};
    range2.stages = ShaderStageMask::Fragment;
    range2.offset = 4;
    range2.size = 8;

    std::vector<duct::rhi::PushConstantRange> ranges{range1, range2};
    duct::rhi::PipelineLayoutDesc desc{};
    desc.pushConstantRanges = ranges;
    auto r = duct::rhi::Validate(desc);
    ASSERT_TRUE(r.IsErr());
    EXPECT_TRUE(r.GetError().Code() == ErrorCode::InvalidData);
}

TEST(RhiIndexedDraw, PipelineLayoutDescAllowsBackendSizedPushConstantRange) {
    duct::rhi::PushConstantRange range{};
    range.stages = ShaderStageMask::Vertex;
    range.offset = 120;
    range.size = 12;

    std::vector<duct::rhi::PushConstantRange> ranges{range};
    duct::rhi::PipelineLayoutDesc desc{};
    desc.pushConstantRanges = ranges;
    auto r = duct::rhi::Validate(desc);
    ASSERT_TRUE(r.IsOk());
}

// ===========================================================================
// Resource barrier validation
// ===========================================================================

TEST(RhiIndexedDraw, ValidateTextureBarrierAllowsInitialTransition) {
    const ResourceBarrierDesc barrier{
        .kind = ResourceBarrierKind::Texture,
        .texture =
            duct::rhi::RenderingAttachmentTarget{
                .kind = duct::rhi::RenderingAttachmentTargetKind::Texture,
                .texture = duct::rhi::TextureHandle(2, 1),
            },
        .before = ResourceState::Undefined,
        .after = ResourceState::ColorAttachment,
    };

    auto result = duct::rhi::ValidateResourceBarrierDesc(barrier);

    EXPECT_TRUE(result.IsOk()) << result.GetError().Message();
}

TEST(RhiIndexedDraw, ValidateBufferBarrierRejectsTextureState) {
    const ResourceBarrierDesc barrier{
        .kind = ResourceBarrierKind::Buffer,
        .buffer = duct::rhi::BufferHandle(3, 1),
        .before = ResourceState::ShaderRead,
        .after = ResourceState::ColorAttachment,
    };

    auto result = duct::rhi::ValidateResourceBarrierDesc(barrier);

    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError().Code(), ErrorCode::InvalidData);
    EXPECT_NE(result.GetError().Message().find("buffer"), std::string_view::npos);
}

TEST(RhiIndexedDraw, ValidateBufferBarrierRejectsExtraneousTextureHandle) {
    const ResourceBarrierDesc barrier{
        .kind = ResourceBarrierKind::Buffer,
        .texture =
            duct::rhi::RenderingAttachmentTarget{
                .kind = duct::rhi::RenderingAttachmentTargetKind::Texture,
                .texture = duct::rhi::TextureHandle(2, 1),
            },
        .buffer = duct::rhi::BufferHandle(3, 1),
        .before = ResourceState::ShaderRead,
        .after = ResourceState::ShaderWrite,
    };

    auto result = duct::rhi::ValidateResourceBarrierDesc(barrier);

    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError().Code(), ErrorCode::InvalidData);
    EXPECT_NE(result.GetError().Message().find("must not carry"), std::string_view::npos);
}

TEST(RhiIndexedDraw, ValidateAccelerationStructureBarrierRejectsBufferState) {
    const ResourceBarrierDesc barrier{
        .kind = ResourceBarrierKind::AccelerationStructure,
        .accelerationStructure = duct::rhi::AccelerationStructureHandle(4, 1),
        .before = ResourceState::AccelerationStructureBuild,
        .after = ResourceState::ShaderRead,
    };

    auto result = duct::rhi::ValidateResourceBarrierDesc(barrier);

    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError().Code(), ErrorCode::InvalidData);
    EXPECT_NE(result.GetError().Message().find("acceleration structure"), std::string_view::npos);
}

TEST(RhiIndexedDraw, ValidateBarrierBatchRejectsBeforeRecordingPartialBatch) {
    const std::array<ResourceBarrierDesc, 2> barriers{{
        {
            .kind = ResourceBarrierKind::Buffer,
            .buffer = duct::rhi::BufferHandle(1, 1),
            .before = ResourceState::ShaderRead,
            .after = ResourceState::ShaderWrite,
        },
        {
            .kind = ResourceBarrierKind::AccelerationStructure,
            .before = ResourceState::AccelerationStructureBuild,
            .after = ResourceState::AccelerationStructureRead,
        },
    }};

    auto result = duct::rhi::ValidateResourceBarrierBatch(barriers);

    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError().Code(), ErrorCode::InvalidData);
    EXPECT_NE(duct::FormatError(result.GetError()).find("barrier[1]"), std::string::npos);
}

} // namespace
