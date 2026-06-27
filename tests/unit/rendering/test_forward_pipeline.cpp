#include "engine/rendering/pipelines/forward/forward_render_pipeline.h"

#include <gtest/gtest.h>

namespace {

TEST(ForwardRenderPipeline, ExposesStablePipelineId) {
    duct::render_pipeline_forward::ForwardRenderPipeline pipeline;
    EXPECT_EQ(pipeline.PipelineId().value, "duct.forward");
}

TEST(ForwardRenderPipeline, RejectsGenericCreateWithoutRuntimeAssemblyServices) {
    duct::render_pipeline_forward::ForwardRenderPipeline pipeline;
    duct::render::RenderPipelineCreateContext context{
        .pipelineId = duct::render_pipeline_forward::kForwardRenderPipelineId,
        .capabilities = {},
    };

    auto instance = pipeline.CreateInstance(context);

    EXPECT_TRUE(instance.IsErr());
    EXPECT_EQ(instance.GetError(), duct::ErrorCode::InvalidData);
}

} // namespace
