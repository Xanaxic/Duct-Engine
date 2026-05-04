#include "engine/rendering/rhi/rhi_command_list.h"
#include "engine/rendering/rhi/rhi_handles.h"
#include "engine/rendering/rhi/rhi_pipeline.h"
#include "engine/rendering/rhi/rhi_types.h"

#include <cassert>
#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

namespace {

using duct::ErrorCode;
using duct::rhi::BufferHandle;
using duct::rhi::kMaxPushConstantBytes;
using duct::rhi::PipelineHandle;
using duct::rhi::ShaderStageMask;

// ===========================================================================
// ValidateDrawIndexedArgs
// ===========================================================================

void TestValidateDrawIndexedArgsValid() {
    auto r = duct::rhi::ValidateDrawIndexedArgs(3, 1);
    assert(r.IsOk());
}

void TestValidateDrawIndexedArgsZeroIndexCount() {
    auto r = duct::rhi::ValidateDrawIndexedArgs(0, 1);
    assert(r.IsErr());
    assert(r.GetError() == ErrorCode::InvalidData);
}

void TestValidateDrawIndexedArgsZeroInstanceCount() {
    auto r = duct::rhi::ValidateDrawIndexedArgs(3, 0);
    assert(r.IsErr());
    assert(r.GetError() == ErrorCode::InvalidData);
}

// ===========================================================================
// ValidatePushConstantsArgs
// ===========================================================================

void TestValidatePushConstantsArgsValid() {
    PipelineHandle layout(1, 1);
    std::byte data[4]{};
    auto r = duct::rhi::ValidatePushConstantsArgs(layout, ShaderStageMask::Vertex, 0,
                                                  std::as_bytes(std::span{data}),
                                                  kMaxPushConstantBytes);
    assert(r.IsOk());
}

void TestValidatePushConstantsArgsInvalidLayout() {
    PipelineHandle layout{}; // invalid
    std::byte data[4]{};
    auto r = duct::rhi::ValidatePushConstantsArgs(layout, ShaderStageMask::Vertex, 0,
                                                  std::as_bytes(std::span{data}),
                                                  kMaxPushConstantBytes);
    assert(r.IsErr());
    assert(r.GetError() == ErrorCode::InvalidData);
}

void TestValidatePushConstantsArgsNoneStages() {
    PipelineHandle layout(1, 1);
    std::byte data[4]{};
    auto r = duct::rhi::ValidatePushConstantsArgs(layout, ShaderStageMask::None, 0,
                                                  std::as_bytes(std::span{data}),
                                                  kMaxPushConstantBytes);
    assert(r.IsErr());
    assert(r.GetError() == ErrorCode::InvalidData);
}

void TestValidatePushConstantsArgsEmptyData() {
    PipelineHandle layout(1, 1);
    std::span<const std::byte> empty{};
    auto r = duct::rhi::ValidatePushConstantsArgs(layout, ShaderStageMask::Vertex, 0, empty,
                                                  kMaxPushConstantBytes);
    assert(r.IsErr());
    assert(r.GetError() == ErrorCode::InvalidData);
}

void TestValidatePushConstantsArgsOffsetNotAligned() {
    PipelineHandle layout(1, 1);
    std::byte data[4]{};
    auto r = duct::rhi::ValidatePushConstantsArgs(layout, ShaderStageMask::Vertex, 1,
                                                  std::as_bytes(std::span{data}),
                                                  kMaxPushConstantBytes);
    assert(r.IsErr());
    assert(r.GetError() == ErrorCode::InvalidData);
}

void TestValidatePushConstantsArgsSizeNotAligned() {
    PipelineHandle layout(1, 1);
    std::byte data[3]{};
    auto r = duct::rhi::ValidatePushConstantsArgs(layout, ShaderStageMask::Vertex, 0,
                                                  std::as_bytes(std::span{data}),
                                                  kMaxPushConstantBytes);
    assert(r.IsErr());
    assert(r.GetError() == ErrorCode::InvalidData);
}

void TestValidatePushConstantsArgsMaxBytesExceeded() {
    PipelineHandle layout(1, 1);
    std::byte data[128]{};
    auto r = duct::rhi::ValidatePushConstantsArgs(layout, ShaderStageMask::Vertex, 1,
                                                  std::as_bytes(std::span{data}),
                                                  kMaxPushConstantBytes);
    assert(r.IsErr());
    assert(r.GetError() == ErrorCode::InvalidData);
}

void TestValidatePushConstantsArgsOverflow() {
    PipelineHandle layout(1, 1);
    std::byte data[128]{};
    // offset near max plus large size overflows
    auto r = duct::rhi::ValidatePushConstantsArgs(
        layout, ShaderStageMask::Vertex, 0xFFFFFFFC,
        std::as_bytes(std::span{data}),
        kMaxPushConstantBytes);
    assert(r.IsErr());
    assert(r.GetError() == ErrorCode::InvalidData);
}

// ===========================================================================
// ValidateIndexBufferBinding
// ===========================================================================

void TestValidateIndexBufferBindingValid() {
    BufferHandle buffer(1, 1);
    auto r = duct::rhi::ValidateIndexBufferBinding(buffer, 0);
    assert(r.IsOk());
}

void TestValidateIndexBufferBindingInvalid() {
    BufferHandle buffer{}; // invalid
    auto r = duct::rhi::ValidateIndexBufferBinding(buffer, 0);
    assert(r.IsErr());
    assert(r.GetError() == ErrorCode::InvalidData);
}

void TestValidateIndexBufferBindingUnalignedOffset() {
    BufferHandle buffer(1, 1);
    auto r = duct::rhi::ValidateIndexBufferBinding(buffer, 2);
    assert(r.IsErr());
    assert(r.GetError() == ErrorCode::InvalidData);
}

// ===========================================================================
// PipelineLayoutDesc validation
// ===========================================================================

void TestPipelineLayoutDescEmptyPushConstantRanges() {
    // Empty push constant ranges should be valid (no error).
    duct::rhi::PipelineLayoutDesc desc{};
    desc.pushConstantRanges = {};
    desc.descriptorLayouts = {};
    auto r = duct::rhi::Validate(desc);
    assert(r.IsOk());
}

void TestPipelineLayoutDescPushConstantRangeNoneStages() {
    duct::rhi::PushConstantRange range{};
    range.stages = ShaderStageMask::None;
    range.offset = 0;
    range.size = 4;

    std::vector<duct::rhi::PushConstantRange> ranges{range};
    duct::rhi::PipelineLayoutDesc desc{};
    desc.pushConstantRanges = ranges;
    auto r = duct::rhi::Validate(desc);
    assert(r.IsErr());
    assert(r.GetError() == ErrorCode::InvalidData);
}

void TestPipelineLayoutDescPushConstantRangeZeroSize() {
    duct::rhi::PushConstantRange range{};
    range.stages = ShaderStageMask::Vertex;
    range.offset = 0;
    range.size = 0;

    std::vector<duct::rhi::PushConstantRange> ranges{range};
    duct::rhi::PipelineLayoutDesc desc{};
    desc.pushConstantRanges = ranges;
    auto r = duct::rhi::Validate(desc);
    assert(r.IsErr());
    assert(r.GetError() == ErrorCode::InvalidData);
}

void TestPipelineLayoutDescPushConstantRangeUnalignedOffset() {
    duct::rhi::PushConstantRange range{};
    range.stages = ShaderStageMask::Vertex;
    range.offset = 1;
    range.size = 4;

    std::vector<duct::rhi::PushConstantRange> ranges{range};
    duct::rhi::PipelineLayoutDesc desc{};
    desc.pushConstantRanges = ranges;
    auto r = duct::rhi::Validate(desc);
    assert(r.IsErr());
    assert(r.GetError() == ErrorCode::InvalidData);
}

void TestPipelineLayoutDescPushConstantRangeUnalignedSize() {
    duct::rhi::PushConstantRange range{};
    range.stages = ShaderStageMask::Vertex;
    range.offset = 0;
    range.size = 3;

    std::vector<duct::rhi::PushConstantRange> ranges{range};
    duct::rhi::PipelineLayoutDesc desc{};
    desc.pushConstantRanges = ranges;
    auto r = duct::rhi::Validate(desc);
    assert(r.IsErr());
    assert(r.GetError() == ErrorCode::InvalidData);
}

void TestPipelineLayoutDescPushConstantRangeOverlapping() {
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
    assert(r.IsErr());
    assert(r.GetError() == ErrorCode::InvalidData);
}

void TestPipelineLayoutDescPushConstantRangeExceeds128() {
    duct::rhi::PushConstantRange range{};
    range.stages = ShaderStageMask::Vertex;
    range.offset = 120;
    range.size = 12; // 120 + 12 = 132 > 128

    std::vector<duct::rhi::PushConstantRange> ranges{range};
    duct::rhi::PipelineLayoutDesc desc{};
    desc.pushConstantRanges = ranges;
    auto r = duct::rhi::Validate(desc);
    assert(r.IsErr());
    assert(r.GetError() == ErrorCode::InvalidData);
}

} // namespace

int main() {
    TestValidateDrawIndexedArgsValid();
    TestValidateDrawIndexedArgsZeroIndexCount();
    TestValidateDrawIndexedArgsZeroInstanceCount();

    TestValidatePushConstantsArgsValid();
    TestValidatePushConstantsArgsInvalidLayout();
    TestValidatePushConstantsArgsNoneStages();
    TestValidatePushConstantsArgsEmptyData();
    TestValidatePushConstantsArgsOffsetNotAligned();
    TestValidatePushConstantsArgsSizeNotAligned();
    TestValidatePushConstantsArgsMaxBytesExceeded();
    TestValidatePushConstantsArgsOverflow();

    TestValidateIndexBufferBindingValid();
    TestValidateIndexBufferBindingInvalid();
    TestValidateIndexBufferBindingUnalignedOffset();

    TestPipelineLayoutDescEmptyPushConstantRanges();
    TestPipelineLayoutDescPushConstantRangeNoneStages();
    TestPipelineLayoutDescPushConstantRangeZeroSize();
    TestPipelineLayoutDescPushConstantRangeUnalignedOffset();
    TestPipelineLayoutDescPushConstantRangeUnalignedSize();
    TestPipelineLayoutDescPushConstantRangeOverlapping();
    TestPipelineLayoutDescPushConstantRangeExceeds128();

    return 0;
}
