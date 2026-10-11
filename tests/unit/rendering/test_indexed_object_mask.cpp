#include "engine/rendering/frame_graph/frame_graph.h"
#include "engine/rendering/overlays/editor_selection_outline.h"
#include "engine/rendering/pipelines/forward/indexed_object_mask_pass.h"
#include "engine/rendering/render_core/object_mask.h"
#include "engine/rendering/shader_system/shader_library.h"
#include "tests/shared/rendering/mock_rhi_device.h"

#include <gtest/gtest.h>

#include <array>
#include <string>
#include <string_view>

#ifndef DUCT_SHADER_PACKAGE_ROOT
#define DUCT_SHADER_PACKAGE_ROOT "../../../../shaders"
#endif

namespace {

[[nodiscard]] auto TestMaskIdentity() -> duct::render::GraphBindingIdentity {
    return duct::render::GraphBindingIdentity{
        .frameSerial = duct::render::FrameSerial{.value = 3},
        .outputId = duct::render::OutputId{"editor.viewport"},
    };
}

[[nodiscard]] auto MakeRecord(duct::core::SceneEntityId entity,
                              duct::render_pipeline_forward::IndexedGeometryKind kind,
                              duct::render_pipeline_forward::IndexedGeometryCoverage coverage)
    -> duct::render_pipeline_forward::IndexedGeometryRecord {
    return duct::render_pipeline_forward::IndexedGeometryRecord{
        .sourceSceneEntity = entity,
        .kind = kind,
        .coverage = coverage,
        .vertexBuffer = duct::rhi::BufferHandle{1, 1},
        .indexBuffer = duct::rhi::BufferHandle{2, 1},
        .indexCount = 3,
    };
}

[[nodiscard]] auto HasNamedPass(const duct::frame_graph::Builder& builder, std::string_view name)
    -> bool {
    for (const auto& declaration : builder.GetDeclarations()) {
        if (declaration.name == name) {
            return true;
        }
    }
    return false;
}

[[nodiscard]] auto HasNamedResource(const duct::frame_graph::Builder& builder,
                                    std::string_view name) -> bool {
    for (const auto& resource : builder.GetResourceDeclarations()) {
        if (resource.name == name) {
            return true;
        }
    }
    return false;
}

[[nodiscard]] auto MakeSceneColorBinding(const duct::frame_graph::Builder& builder,
                                         duct::frame_graph::ResourceHandle resource)
    -> duct::render::ColorGraphBinding {
    return duct::render::ColorGraphBinding{
        .texture =
            {
                .identity = TestMaskIdentity(),
                .scope = builder.GetScope(),
                .resource = resource,
                .extent = {.width = 64, .height = 64},
                .format = duct::rhi::Format::R16G16B16A16_SFloat,
                .sampleCount = 1,
            },
        .colorDomain = duct::render::ColorDomain::SceneLinearHdr,
    };
}

[[nodiscard]] auto MakeSceneDepthBinding(const duct::frame_graph::Builder& builder,
                                         duct::frame_graph::ResourceHandle resource)
    -> duct::render::DepthGraphBinding {
    return duct::render::DepthGraphBinding{
        .texture =
            {
                .identity = TestMaskIdentity(),
                .scope = builder.GetScope(),
                .resource = resource,
                .extent = {.width = 64, .height = 64},
                .format = duct::rhi::Format::D32_SFloat,
                .sampleCount = 1,
            },
        .depthConvention = duct::render::DepthConvention::ZeroToOneLessCompare,
    };
}

[[nodiscard]] auto MakeDisplayColorBinding(const duct::frame_graph::Builder& builder,
                                           duct::frame_graph::ResourceHandle resource)
    -> duct::render::ColorGraphBinding {
    return duct::render::ColorGraphBinding{
        .texture =
            {
                .identity = TestMaskIdentity(),
                .scope = builder.GetScope(),
                .resource = resource,
                .extent = {.width = 64, .height = 64},
                .format = duct::rhi::Format::R8G8B8A8_UNorm,
                .sampleCount = 1,
            },
        .colorDomain = duct::render::ColorDomain::DisplayAcesUnorm,
    };
}

} // namespace

TEST(IndexedObjectMaskPass, EmptyRequestDeclaresNoGpuWork) {
    duct::tests::rendering::MockDevice device;
    auto shaderLibrary = duct::shader::Library::LoadFromPackageRoot(DUCT_SHADER_PACKAGE_ROOT);
    ASSERT_TRUE(shaderLibrary.IsOk()) << shaderLibrary.GetError().Message();
    auto pass = duct::render_pipeline_forward::IndexedObjectMaskPass::Create(
        {.device = &device, .shaderLibrary = &shaderLibrary.Unwrap()});
    ASSERT_TRUE(pass.IsOk()) << pass.GetError().Message();

    const duct::core::SceneEntityId entity{10, 20};
    const std::array records{
        MakeRecord(entity, duct::render_pipeline_forward::IndexedGeometryKind::StaticMesh,
                   duct::render_pipeline_forward::IndexedGeometryCoverage::Opaque)};
    duct::frame_graph::Graph graph;
    auto built = pass.Unwrap()->Build({
        .frameGraph = &graph,
        .identity = TestMaskIdentity(),
        .extent = {.width = 64, .height = 64},
        .preparedGeometry = records,
        .request = {},
    });
    ASSERT_TRUE(built.IsOk()) << built.GetError().Message();
    EXPECT_FALSE(built.Unwrap().valid);
    EXPECT_FALSE(HasNamedPass(
        graph.GetBuilder(), std::string(duct::render_pipeline_forward::kIndexedObjectMaskPassName) +
                                "/" + TestMaskIdentity().outputId.value));
    EXPECT_FALSE(HasNamedResource(graph.GetBuilder(), "IndexedObjectMaskDepth"));
    EXPECT_FALSE(HasNamedResource(graph.GetBuilder(), "IndexedObjectMaskClass"));
    EXPECT_EQ(pass.Unwrap()->FrameDiagnostics().requestedEntityCount, 0U);
    EXPECT_EQ(pass.Unwrap()->FrameDiagnostics().selectedOpaqueStaticMeshCount, 0U);
    pass.Unwrap()->Shutdown();
}

TEST(IndexedObjectMaskPass, OpaqueStaticMeshProducesTypedBindings) {
    duct::tests::rendering::MockDevice device;
    auto shaderLibrary = duct::shader::Library::LoadFromPackageRoot(DUCT_SHADER_PACKAGE_ROOT);
    ASSERT_TRUE(shaderLibrary.IsOk()) << shaderLibrary.GetError().Message();
    auto pass = duct::render_pipeline_forward::IndexedObjectMaskPass::Create(
        {.device = &device, .shaderLibrary = &shaderLibrary.Unwrap()});
    ASSERT_TRUE(pass.IsOk()) << pass.GetError().Message();

    const duct::core::SceneEntityId selected{10, 20};
    const std::array records{
        MakeRecord(selected, duct::render_pipeline_forward::IndexedGeometryKind::StaticMesh,
                   duct::render_pipeline_forward::IndexedGeometryCoverage::Opaque)};
    duct::render::ObjectMaskRequest request;
    request.selectedSceneEntityIds = {selected};

    duct::frame_graph::Graph graph;
    auto built = pass.Unwrap()->Build({
        .frameGraph = &graph,
        .identity = TestMaskIdentity(),
        .extent = {.width = 64, .height = 64},
        .preparedGeometry = records,
        .request = request,
    });
    ASSERT_TRUE(built.IsOk()) << built.GetError().Message();
    const auto bindings = built.Unwrap();
    ASSERT_TRUE(bindings.valid);
    EXPECT_TRUE(HasNamedPass(
        graph.GetBuilder(), std::string(duct::render_pipeline_forward::kIndexedObjectMaskPassName) +
                                "/" + TestMaskIdentity().outputId.value));
    EXPECT_TRUE(HasNamedResource(graph.GetBuilder(), "IndexedObjectMaskDepth"));
    EXPECT_TRUE(HasNamedResource(graph.GetBuilder(), "IndexedObjectMaskClass"));
    EXPECT_EQ(bindings.selectionDepth.texture.format, duct::rhi::Format::D32_SFloat);
    EXPECT_EQ(bindings.selectionClass.format, duct::rhi::Format::R8G8B8A8_UNorm);
    EXPECT_EQ(pass.Unwrap()->FrameDiagnostics().requestedEntityCount, 1U);
    EXPECT_EQ(pass.Unwrap()->FrameDiagnostics().selectedOpaqueStaticMeshCount, 1U);
    EXPECT_EQ(pass.Unwrap()->FrameDiagnostics().skippedUnsupportedCount, 0U);

    auto required =
        duct::render::RequireObjectMaskBindings(bindings, TestMaskIdentity(), "ObjectMask");
    ASSERT_TRUE(required.IsOk()) << required.GetError().Message();
    pass.Unwrap()->Shutdown();
}

TEST(IndexedObjectMaskPass, UnsupportedCoverageProducesNoMaskDraws) {
    duct::tests::rendering::MockDevice device;
    auto shaderLibrary = duct::shader::Library::LoadFromPackageRoot(DUCT_SHADER_PACKAGE_ROOT);
    ASSERT_TRUE(shaderLibrary.IsOk()) << shaderLibrary.GetError().Message();
    auto pass = duct::render_pipeline_forward::IndexedObjectMaskPass::Create(
        {.device = &device, .shaderLibrary = &shaderLibrary.Unwrap()});
    ASSERT_TRUE(pass.IsOk()) << pass.GetError().Message();

    const duct::core::SceneEntityId selected{10, 20};
    const std::array records{
        MakeRecord(selected, duct::render_pipeline_forward::IndexedGeometryKind::StaticMesh,
                   duct::render_pipeline_forward::IndexedGeometryCoverage::AlphaTest),
        MakeRecord(selected, duct::render_pipeline_forward::IndexedGeometryKind::StaticMesh,
                   duct::render_pipeline_forward::IndexedGeometryCoverage::Transparent),
        MakeRecord(selected, duct::render_pipeline_forward::IndexedGeometryKind::Other,
                   duct::render_pipeline_forward::IndexedGeometryCoverage::Opaque),
    };
    duct::render::ObjectMaskRequest request;
    request.selectedSceneEntityIds = {selected};

    duct::frame_graph::Graph graph;
    auto built = pass.Unwrap()->Build({
        .frameGraph = &graph,
        .identity = TestMaskIdentity(),
        .extent = {.width = 64, .height = 64},
        .preparedGeometry = records,
        .request = request,
    });
    ASSERT_TRUE(built.IsOk()) << built.GetError().Message();
    EXPECT_FALSE(built.Unwrap().valid);
    EXPECT_FALSE(HasNamedPass(
        graph.GetBuilder(), std::string(duct::render_pipeline_forward::kIndexedObjectMaskPassName) +
                                "/" + TestMaskIdentity().outputId.value));
    EXPECT_FALSE(HasNamedResource(graph.GetBuilder(), "IndexedObjectMaskDepth"));
    EXPECT_EQ(pass.Unwrap()->FrameDiagnostics().requestedEntityCount, 1U);
    EXPECT_EQ(pass.Unwrap()->FrameDiagnostics().selectedOpaqueStaticMeshCount, 0U);
    EXPECT_EQ(pass.Unwrap()->FrameDiagnostics().skippedUnsupportedCount, 3U);
    pass.Unwrap()->Shutdown();
}

TEST(IndexedObjectMaskPass, RequestCopyIsIndependentOfCallerVector) {
    duct::tests::rendering::MockDevice device;
    auto shaderLibrary = duct::shader::Library::LoadFromPackageRoot(DUCT_SHADER_PACKAGE_ROOT);
    ASSERT_TRUE(shaderLibrary.IsOk()) << shaderLibrary.GetError().Message();
    auto pass = duct::render_pipeline_forward::IndexedObjectMaskPass::Create(
        {.device = &device, .shaderLibrary = &shaderLibrary.Unwrap()});
    ASSERT_TRUE(pass.IsOk()) << pass.GetError().Message();

    const duct::core::SceneEntityId selected{10, 20};
    const std::array records{
        MakeRecord(selected, duct::render_pipeline_forward::IndexedGeometryKind::StaticMesh,
                   duct::render_pipeline_forward::IndexedGeometryCoverage::Opaque)};
    duct::render::ObjectMaskRequest request;
    request.selectedSceneEntityIds = {selected};

    duct::frame_graph::Graph graph;
    auto built = pass.Unwrap()->Build({
        .frameGraph = &graph,
        .identity = TestMaskIdentity(),
        .extent = {.width = 64, .height = 64},
        .preparedGeometry = records,
        .request = request,
    });
    request.selectedSceneEntityIds.clear();
    ASSERT_TRUE(built.IsOk()) << built.GetError().Message();
    EXPECT_TRUE(built.Unwrap().valid);
    EXPECT_EQ(pass.Unwrap()->FrameDiagnostics().requestedEntityCount, 1U);
    EXPECT_EQ(pass.Unwrap()->FrameDiagnostics().selectedOpaqueStaticMeshCount, 1U);
    pass.Unwrap()->Shutdown();
}

TEST(IndexedObjectMaskPass, InvalidRecordFailsWithoutPublishingBindings) {
    duct::tests::rendering::MockDevice device;
    auto shaderLibrary = duct::shader::Library::LoadFromPackageRoot(DUCT_SHADER_PACKAGE_ROOT);
    ASSERT_TRUE(shaderLibrary.IsOk()) << shaderLibrary.GetError().Message();
    auto pass = duct::render_pipeline_forward::IndexedObjectMaskPass::Create(
        {.device = &device, .shaderLibrary = &shaderLibrary.Unwrap()});
    ASSERT_TRUE(pass.IsOk()) << pass.GetError().Message();

    const duct::core::SceneEntityId selected{10, 20};
    auto record =
        MakeRecord(selected, duct::render_pipeline_forward::IndexedGeometryKind::StaticMesh,
                   duct::render_pipeline_forward::IndexedGeometryCoverage::Opaque);
    record.indexCount = 0;
    const std::array records{record};
    duct::render::ObjectMaskRequest request;
    request.selectedSceneEntityIds = {selected};

    duct::frame_graph::Graph graph;
    auto built = pass.Unwrap()->Build({
        .frameGraph = &graph,
        .identity = TestMaskIdentity(),
        .extent = {.width = 64, .height = 64},
        .preparedGeometry = records,
        .request = request,
    });
    ASSERT_TRUE(built.IsErr());
    EXPECT_FALSE(HasNamedPass(
        graph.GetBuilder(), std::string(duct::render_pipeline_forward::kIndexedObjectMaskPassName) +
                                "/" + TestMaskIdentity().outputId.value));
    EXPECT_EQ(pass.Unwrap()->FrameDiagnostics().requestedEntityCount, 0U);
    EXPECT_FALSE(pass.Unwrap()
                     ->Build({
                         .frameGraph = &graph,
                         .identity = TestMaskIdentity(),
                         .extent = {.width = 64, .height = 64},
                         .request = {},
                     })
                     .Unwrap()
                     .valid);
    EXPECT_FALSE(HasNamedResource(graph.GetBuilder(), "IndexedObjectMaskDepth"));
    pass.Unwrap()->Shutdown();
}

TEST(IndexedObjectMaskPass, FailedExtentDoesNotPublishHalfBuiltMask) {
    duct::tests::rendering::MockDevice device;
    auto shaderLibrary = duct::shader::Library::LoadFromPackageRoot(DUCT_SHADER_PACKAGE_ROOT);
    ASSERT_TRUE(shaderLibrary.IsOk()) << shaderLibrary.GetError().Message();
    auto pass = duct::render_pipeline_forward::IndexedObjectMaskPass::Create(
        {.device = &device, .shaderLibrary = &shaderLibrary.Unwrap()});
    ASSERT_TRUE(pass.IsOk()) << pass.GetError().Message();

    const duct::core::SceneEntityId selected{10, 20};
    const std::array records{
        MakeRecord(selected, duct::render_pipeline_forward::IndexedGeometryKind::StaticMesh,
                   duct::render_pipeline_forward::IndexedGeometryCoverage::Opaque)};
    duct::render::ObjectMaskRequest request;
    request.selectedSceneEntityIds = {selected};

    duct::frame_graph::Graph graph;
    auto built = pass.Unwrap()->Build({
        .frameGraph = &graph,
        .identity = TestMaskIdentity(),
        .extent = {},
        .preparedGeometry = records,
        .request = request,
    });
    ASSERT_TRUE(built.IsErr());
    EXPECT_EQ(pass.Unwrap()->FrameDiagnostics().selectedOpaqueStaticMeshCount, 0U);
    EXPECT_FALSE(HasNamedPass(
        graph.GetBuilder(), std::string(duct::render_pipeline_forward::kIndexedObjectMaskPassName) +
                                "/" + TestMaskIdentity().outputId.value));
    pass.Unwrap()->Shutdown();
}

TEST(IndexedObjectMaskPass, OutlineCompositeConsumesProducedBindings) {
    duct::tests::rendering::MockDevice device;
    auto shaderLibrary = duct::shader::Library::LoadFromPackageRoot(DUCT_SHADER_PACKAGE_ROOT);
    ASSERT_TRUE(shaderLibrary.IsOk()) << shaderLibrary.GetError().Message();
    auto maskPass = duct::render_pipeline_forward::IndexedObjectMaskPass::Create(
        {.device = &device, .shaderLibrary = &shaderLibrary.Unwrap()});
    ASSERT_TRUE(maskPass.IsOk()) << maskPass.GetError().Message();
    auto outline = duct::render_overlays::EditorSelectionOutlinePass::Create(
        {.device = &device, .shaderLibrary = &shaderLibrary.Unwrap()});
    ASSERT_TRUE(outline.IsOk()) << outline.GetError().Message();

    const duct::core::SceneEntityId selected{10, 20};
    const std::array records{
        MakeRecord(selected, duct::render_pipeline_forward::IndexedGeometryKind::StaticMesh,
                   duct::render_pipeline_forward::IndexedGeometryCoverage::Opaque)};
    duct::render::ObjectMaskRequest request;
    request.selectedSceneEntityIds = {selected};

    duct::frame_graph::Graph graph;
    auto& builder = graph.GetBuilder();
    auto sceneColor = builder.CreateTexture({
        .width = 64,
        .height = 64,
        .usage = duct::rhi::TextureUsage::ColorAttachment,
        .format = duct::rhi::Format::R16G16B16A16_SFloat,
        .debugName = "TestSceneColor",
    });
    ASSERT_TRUE(sceneColor.IsOk()) << sceneColor.GetError().Message();
    auto sceneDepth = builder.CreateTexture({
        .width = 64,
        .height = 64,
        .usage = duct::rhi::TextureUsage::DepthStencilAttachment | duct::rhi::TextureUsage::Sampled,
        .format = duct::rhi::Format::D32_SFloat,
        .debugName = "TestSceneDepth",
    });
    ASSERT_TRUE(sceneDepth.IsOk()) << sceneDepth.GetError().Message();
    auto viewportColor = builder.CreateTexture({
        .width = 64,
        .height = 64,
        .usage = duct::rhi::TextureUsage::ColorAttachment | duct::rhi::TextureUsage::Sampled,
        .format = duct::rhi::Format::R8G8B8A8_UNorm,
        .debugName = "TestViewportColor",
    });
    ASSERT_TRUE(viewportColor.IsOk()) << viewportColor.GetError().Message();

    ASSERT_TRUE(
        builder
            .BeginPass("scene_color", duct::frame_graph::PassType::Graphics,
                       [](duct::frame_graph::ExecuteContext&) { return duct::Result<void>::Ok(); })
            .IsOk());
    ASSERT_TRUE(builder
                    .SetColorAttachment(sceneColor.Unwrap(), duct::rhi::LoadOp::Clear,
                                        duct::rhi::StoreOp::Store)
                    .IsOk());
    ASSERT_TRUE(builder
                    .SetDepthAttachment(sceneDepth.Unwrap(), duct::rhi::LoadOp::Clear,
                                        duct::rhi::StoreOp::Store)
                    .IsOk());

    auto mask = maskPass.Unwrap()->Build({
        .frameGraph = &graph,
        .identity = TestMaskIdentity(),
        .extent = {.width = 64, .height = 64},
        .preparedGeometry = records,
        .request = request,
    });
    ASSERT_TRUE(mask.IsOk()) << mask.GetError().Message();
    ASSERT_TRUE(mask.Unwrap().valid);

    duct::render::OverlayFrameContext context{
        .frameGraph = graph,
        .expectedIdentity = TestMaskIdentity(),
        .sceneColor = MakeSceneColorBinding(builder, sceneColor.Unwrap()),
        .sceneDepth = MakeSceneDepthBinding(builder, sceneDepth.Unwrap()),
        .displayColor = MakeDisplayColorBinding(builder, viewportColor.Unwrap()),
        .objectMask = mask.Unwrap(),
        .frameSlot = 0,
        .framesInFlight = 2,
    };
    ASSERT_TRUE(
        builder
            .BeginPass("tonemap", duct::frame_graph::PassType::Graphics,
                       [](duct::frame_graph::ExecuteContext&) { return duct::Result<void>::Ok(); })
            .IsOk());
    ASSERT_TRUE(builder
                    .SetColorAttachment(viewportColor.Unwrap(), duct::rhi::LoadOp::Clear,
                                        duct::rhi::StoreOp::Store)
                    .IsOk());
    ASSERT_TRUE(outline.Unwrap()
                    ->Build(context, duct::render::OverlayPhase::ViewportColorAfterTonemap)
                    .IsOk());
    EXPECT_TRUE(HasNamedPass(builder, "editor_selection_outline/editor.viewport"));
    EXPECT_TRUE(outline.Unwrap()->FrameDiagnostics().consumedObjectMask);
    maskPass.Unwrap()->Shutdown();
    outline.Unwrap()->Shutdown();
}
