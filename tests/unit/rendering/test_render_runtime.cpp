#include "engine/rendering/render_runtime/render_runtime_instance.h"

#include <gtest/gtest.h>

#include <utility>

namespace {

TEST(RenderRuntimeInstance, RejectsMissingRhiDevice) {
    duct::render_runtime::RenderRuntimeCreateDesc desc;
    desc.shaderDir = "shaders";

    auto instance = duct::render_runtime::RenderRuntimeInstance::Create(std::move(desc));

    EXPECT_TRUE(instance.IsErr());
    EXPECT_EQ(instance.GetError(), duct::ErrorCode::InvalidData);
}

TEST(RenderRuntimeInstance, ViewportOutputOptionsMapThroughAssemblyBoundary) {
    duct::render_runtime::RenderRuntimeCreateDesc desc;
    desc.shaderDir = "shaders";
    desc.options.output = duct::render_runtime::RuntimeViewportOutput::ViewportTexture;
    desc.options.bootstrapSampleScene = false;
    desc.options.cameraSource = duct::render_runtime::RuntimeCameraSource::ExternalSceneCameraView;

    auto instance = duct::render_runtime::RenderRuntimeInstance::Create(std::move(desc));

    EXPECT_TRUE(instance.IsErr());
    EXPECT_EQ(instance.GetError(), duct::ErrorCode::InvalidData);
}

} // namespace
