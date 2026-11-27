#include "engine/rendering/shader_system/pipeline_cache.h"

#include <gtest/gtest.h>

namespace {

using namespace duct;
using namespace duct::shader;

TEST(PipelineCacheKey, CullModeChangesEqualityHashAndCompatibility) {
    const PipelineCacheKey base;
    auto changed = base;
    changed.cullMode = rhi::CullMode::Back;
    EXPECT_NE(base, changed);
    EXPECT_NE(HashPipelineCacheKey(base), HashPipelineCacheKey(changed));
    EXPECT_FALSE(CheckPipelineCacheCompatibility(base, changed).compatible);
}

TEST(PipelineCacheKey, FrontFaceChangesEqualityHashAndCompatibility) {
    const PipelineCacheKey base;
    auto changed = base;
    changed.frontFace = rhi::FrontFace::Clockwise;
    EXPECT_NE(base, changed);
    EXPECT_NE(HashPipelineCacheKey(base), HashPipelineCacheKey(changed));
    EXPECT_FALSE(CheckPipelineCacheCompatibility(base, changed).compatible);
}

TEST(PipelineCacheKey, EqualityAndHashCoverShaderLayoutAndDeviceCompatibility) {
    PipelineCacheKey base;
    base.schemaVersion = PipelineCacheSchemaVersion{1};
    base.backend = rhi::Backend::Vulkan;
    base.deviceVendorId = 0x10DE;
    base.deviceId = 0x2484;
    base.driverVersion = 1234;
    base.shaderCompilerVersion = "glslang-duct-test";
    base.layoutHash = 42;
    base.colorAttachmentFormat = rhi::Format::R16G16B16A16_SFloat;
    base.depthAttachmentFormat = rhi::Format::D32_SFloat;
    base.topology = rhi::PrimitiveTopology::TriangleList;
    base.stages.push_back(PipelineCacheShaderStage{
        .stage = Stage::Vertex,
        .bytecodeHash = 0x100,
        .entryPoint = EntryPointId{"main"},
    });

    PipelineCacheKey same = base;
    EXPECT_EQ(base, same);
    EXPECT_EQ(HashPipelineCacheKey(base), HashPipelineCacheKey(same));

    PipelineCacheKey changedShader = base;
    changedShader.stages.front().bytecodeHash = 0x200;
    EXPECT_NE(base, changedShader);
    EXPECT_NE(HashPipelineCacheKey(base), HashPipelineCacheKey(changedShader));

    PipelineCacheKey changedDriver = base;
    changedDriver.driverVersion = 5678;
    EXPECT_NE(base, changedDriver);
}

TEST(PipelineCacheCompatibility, ReportsIncompatibleBackendOrSchema) {
    PipelineCacheKey stored;
    stored.schemaVersion = PipelineCacheSchemaVersion{1};
    stored.backend = rhi::Backend::Vulkan;
    stored.deviceVendorId = 0x1002;
    stored.deviceId = 0x73BF;
    stored.driverVersion = 1;

    PipelineCacheKey requested = stored;
    requested.backend = rhi::Backend::D3D12;

    auto report = CheckPipelineCacheCompatibility(stored, requested);
    EXPECT_FALSE(report.compatible);
    ASSERT_FALSE(report.diagnostics.empty());
    EXPECT_NE(report.diagnostics.front().find("backend"), std::string::npos);

    requested = stored;
    requested.schemaVersion = PipelineCacheSchemaVersion{2};
    report = CheckPipelineCacheCompatibility(stored, requested);
    EXPECT_FALSE(report.compatible);
    EXPECT_NE(report.diagnostics.front().find("schema"), std::string::npos);
}

} // namespace
