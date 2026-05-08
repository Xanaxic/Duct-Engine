#include "engine/rendering/postprocess/postprocess_types.h"
#include "engine/rendering/postprocess/tonemap_pass.h"
#include "engine/rendering/frame_graph/frame_graph.h"

#include <cassert>

namespace {

using duct::ErrorCode;
using duct::frame_graph::FrameGraph;
using duct::frame_graph::kInvalidResourceHandle;
using duct::postprocess::AddTonemapPass;
using duct::postprocess::PostProcessImage;
using duct::postprocess::TonemapPassDesc;
using duct::rhi::Format;

void TestValidDescAddsPass() {
    FrameGraph graph;

    PostProcessImage hdrInput{1, 1920, 1080, Format::R8G8B8A8_UNorm};
    PostProcessImage ldrOutput{2, 1920, 1080, Format::B8G8R8A8_SRGB};
    TonemapPassDesc desc{hdrInput, ldrOutput, 1.0f};

    auto result = AddTonemapPass(graph, desc);
    assert(result.IsOk());
    auto output = result.Unwrap();
    assert(output.resource == ldrOutput.resource);
    assert(output.width == ldrOutput.width);
    assert(output.height == ldrOutput.height);
    assert(output.format == ldrOutput.format);

    // FrameGraph should compile cleanly after adding the pass.
    assert(graph.Compile().IsOk());
}

void TestInvalidHdrInputFails() {
    FrameGraph graph;

    PostProcessImage hdrInput{kInvalidResourceHandle, 1920, 1080, Format::R8G8B8A8_UNorm};
    PostProcessImage ldrOutput{2, 1920, 1080, Format::B8G8R8A8_SRGB};
    TonemapPassDesc desc{hdrInput, ldrOutput, 1.0f};

    auto result = AddTonemapPass(graph, desc);
    assert(result.IsErr());
    assert(result.GetError() == ErrorCode::InvalidData);
}

void TestInvalidLdrOutputFails() {
    FrameGraph graph;

    PostProcessImage hdrInput{1, 1920, 1080, Format::R8G8B8A8_UNorm};
    PostProcessImage ldrOutput{kInvalidResourceHandle, 1920, 1080, Format::B8G8R8A8_SRGB};
    TonemapPassDesc desc{hdrInput, ldrOutput, 1.0f};

    auto result = AddTonemapPass(graph, desc);
    assert(result.IsErr());
    assert(result.GetError() == ErrorCode::InvalidData);
}

void TestZeroHdrInputWidthFails() {
    FrameGraph graph;

    PostProcessImage hdrInput{1, 0, 1080, Format::R8G8B8A8_UNorm};
    PostProcessImage ldrOutput{2, 1920, 1080, Format::B8G8R8A8_SRGB};
    TonemapPassDesc desc{hdrInput, ldrOutput, 1.0f};

    auto result = AddTonemapPass(graph, desc);
    assert(result.IsErr());
    assert(result.GetError() == ErrorCode::InvalidData);
}

void TestZeroHdrInputHeightFails() {
    FrameGraph graph;

    PostProcessImage hdrInput{1, 1920, 0, Format::R8G8B8A8_UNorm};
    PostProcessImage ldrOutput{2, 1920, 1080, Format::B8G8R8A8_SRGB};
    TonemapPassDesc desc{hdrInput, ldrOutput, 1.0f};

    auto result = AddTonemapPass(graph, desc);
    assert(result.IsErr());
    assert(result.GetError() == ErrorCode::InvalidData);
}

void TestZeroLdrOutputWidthFails() {
    FrameGraph graph;

    PostProcessImage hdrInput{1, 1920, 1080, Format::R8G8B8A8_UNorm};
    PostProcessImage ldrOutput{2, 0, 1080, Format::B8G8R8A8_SRGB};
    TonemapPassDesc desc{hdrInput, ldrOutput, 1.0f};

    auto result = AddTonemapPass(graph, desc);
    assert(result.IsErr());
    assert(result.GetError() == ErrorCode::InvalidData);
}

void TestZeroLdrOutputHeightFails() {
    FrameGraph graph;

    PostProcessImage hdrInput{1, 1920, 1080, Format::R8G8B8A8_UNorm};
    PostProcessImage ldrOutput{2, 1920, 0, Format::B8G8R8A8_SRGB};
    TonemapPassDesc desc{hdrInput, ldrOutput, 1.0f};

    auto result = AddTonemapPass(graph, desc);
    assert(result.IsErr());
    assert(result.GetError() == ErrorCode::InvalidData);
}

void TestMismatchedDimensionsFail() {
    FrameGraph graph;

    PostProcessImage hdrInput{1, 1920, 1080, Format::R8G8B8A8_UNorm};
    PostProcessImage ldrOutput{2, 1280, 720, Format::B8G8R8A8_SRGB};
    TonemapPassDesc desc{hdrInput, ldrOutput, 1.0f};

    auto result = AddTonemapPass(graph, desc);
    assert(result.IsErr());
    assert(result.GetError() == ErrorCode::InvalidData);
}

void TestUndefinedHdrInputFormatFails() {
    FrameGraph graph;

    PostProcessImage hdrInput{1, 1920, 1080, Format::Undefined};
    PostProcessImage ldrOutput{2, 1920, 1080, Format::B8G8R8A8_SRGB};
    TonemapPassDesc desc{hdrInput, ldrOutput, 1.0f};

    auto result = AddTonemapPass(graph, desc);
    assert(result.IsErr());
    assert(result.GetError() == ErrorCode::InvalidData);
}

void TestUndefinedLdrOutputFormatFails() {
    FrameGraph graph;

    PostProcessImage hdrInput{1, 1920, 1080, Format::R8G8B8A8_UNorm};
    PostProcessImage ldrOutput{2, 1920, 1080, Format::Undefined};
    TonemapPassDesc desc{hdrInput, ldrOutput, 1.0f};

    auto result = AddTonemapPass(graph, desc);
    assert(result.IsErr());
    assert(result.GetError() == ErrorCode::InvalidData);
}

void TestPostProcessImageDefaults() {
    PostProcessImage img;
    assert(img.resource == kInvalidResourceHandle);
    assert(img.width == 0);
    assert(img.height == 0);
    assert(img.format == Format::Undefined);
}

void TestPostProcessImageExplicitInit() {
    PostProcessImage img{42, 1920, 1080, Format::B8G8R8A8_SRGB};
    assert(img.resource == 42);
    assert(img.width == 1920);
    assert(img.height == 1080);
    assert(img.format == Format::B8G8R8A8_SRGB);
}

void TestTonemapPassDescDefaults() {
    TonemapPassDesc desc;
    assert(desc.hdrInput.resource == kInvalidResourceHandle);
    assert(desc.ldrOutput.resource == kInvalidResourceHandle);
    assert(desc.exposure == 1.0f);
}

void TestFrameGraphCompilesAfterAddTonemapPass() {
    FrameGraph graph;

    PostProcessImage hdrInput{1, 1280, 720, Format::R8G8B8A8_UNorm};
    PostProcessImage ldrOutput{2, 1280, 720, Format::B8G8R8A8_SRGB};
    TonemapPassDesc desc{hdrInput, ldrOutput, 1.0f};

    auto result = AddTonemapPass(graph, desc);
    assert(result.IsOk());

    // Compile validates the pass name is non-empty and callback is set.
    auto compileResult = graph.Compile();
    assert(compileResult.IsOk());
}

void TestAddTonemapPassPreservesLdrOutputFormat() {
    FrameGraph graph;

    PostProcessImage hdrInput{1, 1024, 768, Format::R8G8B8A8_UNorm};
    PostProcessImage ldrOutput{2, 1024, 768, Format::B8G8R8A8_SRGB};
    TonemapPassDesc desc{hdrInput, ldrOutput, 0.5f};

    auto result = AddTonemapPass(graph, desc);
    assert(result.IsOk());
    assert(result.Unwrap().format == Format::B8G8R8A8_SRGB);
}

} // namespace

int main() {
    TestValidDescAddsPass();
    TestInvalidHdrInputFails();
    TestInvalidLdrOutputFails();
    TestZeroHdrInputWidthFails();
    TestZeroHdrInputHeightFails();
    TestZeroLdrOutputWidthFails();
    TestZeroLdrOutputHeightFails();
    TestMismatchedDimensionsFail();
    TestUndefinedHdrInputFormatFails();
    TestUndefinedLdrOutputFormatFails();
    TestPostProcessImageDefaults();
    TestPostProcessImageExplicitInit();
    TestTonemapPassDescDefaults();
    TestFrameGraphCompilesAfterAddTonemapPass();
    TestAddTonemapPassPreservesLdrOutputFormat();
    return 0;
}
