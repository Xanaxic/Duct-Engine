#include "engine/rendering/rhi/rhi_command_list.h"
#include "engine/rendering/rhi/rhi_handles.h"
#include "engine/rendering/rhi/rhi_pipeline.h"
#include "engine/rendering/rhi/rhi_types.h"

#include <cstddef>
#include <cstdint>
#include <gtest/gtest.h>
#include <span>
#include <vector>

namespace {

using duct::ErrorCode;
using duct::rhi::BufferHandle;
using duct::rhi::PipelineHandle;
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
    EXPECT_TRUE(r.GetError() == ErrorCode::InvalidData);
}

TEST(RhiIndexedDraw, ValidateDrawIndexedArgsZeroInstanceCount) {
    auto r = duct::rhi::ValidateDrawIndexedArgs(3, 0);
    ASSERT_TRUE(r.IsErr());
    EXPECT_TRUE(r.GetError() == ErrorCode::InvalidData);
}

// ===========================================================================
// ValidatePushConstantsArgs
// ===========================================================================

TEST(RhiIndexedDraw, ValidatePushConstantsArgsValid) {
    PipelineHandle layout(1, 1);
    std::byte data[4]{};
    auto r = duct::rhi::ValidatePushConstantsArgs(
        layout, ShaderStageMask::Vertex, 0, std::as_bytes(std::span{data}),
        kTestMaxPushConstantBytes);
    EXPECT_TRUE(r.IsOk());
}

TEST(RhiIndexedDraw, ValidatePushConstantsArgsInvalidLayout) {
    PipelineHandle layout{}; // invalid
    std::byte data[4]{};
    auto r = duct::rhi::ValidatePushConstantsArgs(
        layout, ShaderStageMask::Vertex, 0, std::as_bytes(std::span{data}),
        kTestMaxPushConstantBytes);
    ASSERT_TRUE(r.IsErr());
    EXPECT_TRUE(r.GetError() == ErrorCode::InvalidData);
}

TEST(RhiIndexedDraw, ValidatePushConstantsArgsNoneStages) {
    PipelineHandle layout(1, 1);
    std::byte data[4]{};
    auto r = duct::rhi::ValidatePushConstantsArgs(
        layout, ShaderStageMask::None, 0, std::as_bytes(std::span{data}),
        kTestMaxPushConstantBytes);
    ASSERT_TRUE(r.IsErr());
    EXPECT_TRUE(r.GetError() == ErrorCode::InvalidData);
}

TEST(RhiIndexedDraw, ValidatePushConstantsArgsEmptyData) {
    PipelineHandle layout(1, 1);
    std::span<const std::byte> empty{};
    auto r = duct::rhi::ValidatePushConstantsArgs(layout, ShaderStageMask::Vertex, 0, empty,
                                                  kTestMaxPushConstantBytes);
    ASSERT_TRUE(r.IsErr());
    EXPECT_TRUE(r.GetError() == ErrorCode::InvalidData);
}

TEST(RhiIndexedDraw, ValidatePushConstantsArgsOffsetNotAligned) {
    PipelineHandle layout(1, 1);
    std::byte data[4]{};
    auto r = duct::rhi::ValidatePushConstantsArgs(
        layout, ShaderStageMask::Vertex, 1, std::as_bytes(std::span{data}),
        kTestMaxPushConstantBytes);
    ASSERT_TRUE(r.IsErr());
    EXPECT_TRUE(r.GetError() == ErrorCode::InvalidData);
}

TEST(RhiIndexedDraw, ValidatePushConstantsArgsSizeNotAligned) {
    PipelineHandle layout(1, 1);
    std::byte data[3]{};
    auto r = duct::rhi::ValidatePushConstantsArgs(
        layout, ShaderStageMask::Vertex, 0, std::as_bytes(std::span{data}),
        kTestMaxPushConstantBytes);
    ASSERT_TRUE(r.IsErr());
    EXPECT_TRUE(r.GetError() == ErrorCode::InvalidData);
}

TEST(RhiIndexedDraw, ValidatePushConstantsArgsMaxBytesExceeded) {
    PipelineHandle layout(1, 1);
    std::byte data[128]{};
    auto r = duct::rhi::ValidatePushConstantsArgs(
        layout, ShaderStageMask::Vertex, 1, std::as_bytes(std::span{data}),
        kTestMaxPushConstantBytes);
    ASSERT_TRUE(r.IsErr());
    EXPECT_TRUE(r.GetError() == ErrorCode::InvalidData);
}

TEST(RhiIndexedDraw, ValidatePushConstantsArgsOverflow) {
    PipelineHandle layout(1, 1);
    std::byte data[128]{};
    // offset near max plus large size overflows
    auto r =
        duct::rhi::ValidatePushConstantsArgs(layout, ShaderStageMask::Vertex, 0xFFFFFFFC,
                                             std::as_bytes(std::span{data}),
                                             kTestMaxPushConstantBytes);
    ASSERT_TRUE(r.IsErr());
    EXPECT_TRUE(r.GetError() == ErrorCode::InvalidData);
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
    EXPECT_TRUE(r.GetError() == ErrorCode::InvalidData);
}

TEST(RhiIndexedDraw, ValidateIndexBufferBindingUnalignedOffset) {
    BufferHandle buffer(1, 1);
    auto r = duct::rhi::ValidateIndexBufferBinding(buffer, 2);
    ASSERT_TRUE(r.IsErr());
    EXPECT_TRUE(r.GetError() == ErrorCode::InvalidData);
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
    EXPECT_TRUE(r.GetError() == ErrorCode::InvalidData);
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
    EXPECT_TRUE(r.GetError() == ErrorCode::InvalidData);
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
    EXPECT_TRUE(r.GetError() == ErrorCode::InvalidData);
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
    EXPECT_TRUE(r.GetError() == ErrorCode::InvalidData);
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
    EXPECT_TRUE(r.GetError() == ErrorCode::InvalidData);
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

} // namespace
