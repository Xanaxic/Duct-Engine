#include "editor-app/app/product/editor_lighting_bake.h"
#include "editor-app/app/product/editor_lighting_bake_inputs.h"
#include "editor-app/app/product/editor_lightmap_scene.h"
#include "editor-app/app/product/interaction/editor_scene_edit_coordinator.h"
#include "editor-app/app/product/interaction/editor_scene_interaction_session.h"
#include "editor-app/app/product/interaction/editor_selection_controller.h"
#include "editor-app/app/render/editor_thumbnail_preview.h"
#include "editor-app/app/workbench/document/editor_document_controller.h"
#include "editor-app/app/workbench/document/editor_scene_binding.h"
#include "editor-app/app/workbench/document/editor_scene_document.h"
#include "editor-app/app/workbench/document/editor_scene_document_controller.h"
#include "editor-app/app/workbench/document/editor_scene_file_io.h"
#include "editor-app/app/workbench/viewport/editor_viewport_controller.h"
#include "engine/application/gpu_frame_timer.h"
#include "engine/application/material_texture_reader.h"
#include "engine/camera/camera_component.h"
#include "engine/camera/camera_system.h"
#include "engine/core/config/engine_config.h"
#include "engine/core/config/project_config.h"
#include "engine/core/error/error_code.h"
#include "engine/core/error/result.h"
#include "engine/core/identity/asset_id.h"
#include "engine/core/io/atomic_file.h"
#include "engine/core/io/vfs.h"
#include "engine/core/log/log.h"
#include "engine/core/log/recent_log.h"
#include "engine/core/math/color.h"
#include "engine/core/math/mat4.h"
#include "engine/core/math/packing.h"
#include "engine/core/math/projection.h"
#include "engine/core/math/quat.h"
#include "engine/core/math/vec3.h"
#include "engine/core/math/vec4.h"
#include "engine/core/reflection/type_registry.h"
#include "engine/ecs/world.h"
#include "engine/jobs/job_system.h"
#include "engine/rendering/frame_graph/frame_graph.h"
#include "engine/rendering/gpu_runtime/gpu_runtime.h"
#include "engine/rendering/overlays/analytic_grid_overlay.h"
#include "engine/rendering/overlays/editor_selection_outline.h"
#include "engine/rendering/overlays/world_line_overlay.h"
#include "engine/rendering/pipelines/forward/forward_frame_uniforms.h"
#include "engine/rendering/pipelines/forward/forward_render_pipeline.h"
#include "engine/rendering/pipelines/forward/local_shadow_atlas.h"
#include "engine/rendering/pipelines/forward/scene_view_normal.h"
#include "engine/rendering/pipelines/forward_runtime_provider/forward_runtime_provider.h"
#include "engine/rendering/postprocess/exposure_pass.h"
#include "engine/rendering/postprocess/post_chain.h"
#include "engine/rendering/postprocess/tonemap_pass.h"
#include "engine/rendering/render_assets/environment/cube_radiance.h"
#include "engine/rendering/render_core/render_frame_lifecycle.h"
#include "engine/rendering/render_residency/render_residency_manager.h"
#include "engine/rendering/render_runtime/hdr_cube_capture.h"
#include "engine/rendering/render_runtime/ray_bake_gpu_scene.h"
#include "engine/rendering/render_runtime/render_runtime_instance.h"
#include "engine/rendering/render_runtime/render_view_request.h"
#include "engine/rendering/rhi/rhi_config.h"
#include "engine/rendering/rhi/rhi_device.h"
#include "engine/rendering/scene_renderer/builtin_assets.h"
#include "engine/rendering/scene_renderer/loaded_resource_resolver.h"
#include "engine/rendering/scene_renderer/render_camera.h"
#include "engine/rendering/scene_renderer/scene_renderer.h"
#include "engine/rendering/shader_system/shader_library.h"
#include "engine/resource/asset_manifest.h"
#include "engine/resource/asset_registry.h"
#include "engine/resource/mesh_artifact.h"
#include "engine/resource/resource_load_request.h"
#include "engine/resource/resource_registry.h"
#include "engine/resource/resource_traits.h"
#include "engine/resource/resource_types/environment_resource.h"
#include "engine/resource/resource_types/lightmap_codec.h"
#include "engine/resource/resource_types/material_resource.h"
#include "engine/resource/resource_types/mesh_resource.h"
#include "engine/resource/resource_types/texture_resource.h"
#include "engine/scene/components/environment.h"
#include "engine/scene/components/irradiance_volume.h"
#include "engine/scene/components/light.h"
#include "engine/scene/components/mesh_renderer.h"
#include "engine/scene/components/reflection_probe.h"
#include "engine/scene/components/transform.h"
#include "engine/scene/components/viewport.h"
#include "engine/scene/scene_serializer.h"
#include "engine/scene/scene_world.h"
#include "engine/scene/systems/compute_world_transforms.h"
#include "engine/ui/editor_documents/delete_entity_command.h"
#include "engine/ui/editor_documents/rename_entity_command.h"
#include "engine/ui/editor_documents/set_transform_command.h"
#include "engine/ui/editor_framework/edit_context.h"
#include "engine/ui/editor_framework/editor_document_registry.h"
#include "engine/ui/editor_framework/editor_project_session.h"
#include "irradiance_product_frame.h"
#include "irradiance_scene_evidence.h"
#include "runtime-app/runtime_project_scene.h"
#include "tests/integration/rendering/forward/csm_quality_evidence.h"
#include "tests/shared/irradiance_volume_fixture.h"
#include "tests/shared/normal_transform_gltf.h"
#include "tests/shared/reflection_probe_fixture.h"
#include "tests/shared/rendering/forward_gpu_scene.h"
#include "tests/shared/rendering/gpu_failure_evidence.h"
#include "tests/shared/rendering/gpu_test_helpers.h"
#include "tests/shared/rendering/presentation_clear_frame.h"
#include "tests/shared/rendering/required_validation_diagnostics_guard.h"
#include "tests/shared/rendering/rhi_resource_test_context.h"
#include "tests/shared/temp_dir.h"
#include "tools/asset_importer/mesh_import.h"
#include "tools/asset_manifest_io/asset_manifest_json.h"
#include "tools/texture_codec/texture_codec.h"
#include <cstdlib>

#include <gtest/gtest.h>

#include "shaders/src/common/irradiance_bake_parameters.inc"
#include <algorithm>
#include <array>

#include <bit>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <iostream>
#include <limits>
#include <map>
#include <memory>
#include <numeric>
#include <optional>
#include <set>
#include <span>
#include <string>
#include <thread>
#include <utility>
#include <variant>
#include <vector>

#ifndef DUCT_SHADER_DIR
#define DUCT_SHADER_DIR ""
#endif

#include "forward_bake_fixture.h"

namespace duct::tests::rendering::forward_fixture {

CapturedHdrFaces::~CapturedHdrFaces() {
    auto token = gpu_.GetDevice().IssueCompletedRetirementToken(duct::rhi::GpuQueueClass::Graphics,
                                                                "captured HDR test images");
    EXPECT_TRUE(token.IsOk());
    if (token.IsOk())
        for (auto image : images_)
            if (image.IsValid())
                EXPECT_TRUE(gpu_.RetireTexture(image, token.Unwrap()).IsOk());
    gpu_.CollectRetired();
}

auto CapturedHdrFaces::Append(duct::frame_graph::Graph& graph, std::uint32_t face,
                              duct::frame_graph::ResourceHandle source) -> duct::Result<void> {
    using namespace duct;
    namespace fg = frame_graph;
    if (!images_[face].IsValid()) {
        DUCT_TRY_ASSIGN(images_[face],
                        gpu_.CreateTexture({.width = size_,
                                            .height = size_,
                                            .format = rhi::Format::R16G16B16A16_SFloat,
                                            .usage = rhi::TextureUsage::TransferSrc |
                                                     rhi::TextureUsage::TransferDst |
                                                     rhi::TextureUsage::Sampled,
                                            .debugName = "test_captured_hdr_face"}));
    }
    auto& b = graph.GetBuilder();
    const auto destination =
        b.ImportTexture("Observed HDR face", images_[face],
                        {.width = size_,
                         .height = size_,
                         .usage = rhi::TextureUsage::TransferSrc | rhi::TextureUsage::TransferDst |
                                  rhi::TextureUsage::Sampled,
                         .format = rhi::Format::R16G16B16A16_SFloat,
                         .initialState = gpu_.GetDevice().GetBackend() == rhi::Backend::D3D12
                                             ? rhi::ResourceState::Common
                                             : rhi::ResourceState::Undefined,
                         .discardContentsBeforeFirstWrite = true,
                         .importedOwnership = fg::ImportedResourceOwnership::ExternalOwner,
                         .lifetime = fg::FrameResourceLifetime::ImportedPersistent,
                         .outputKind = fg::FrameOutputKind::Offscreen,
                         .outputPolicy = fg::FrameOutputPolicy::SameFrame});
    DUCT_TRY(b.BeginPass(
        "Observe HDR face/" + std::to_string(face), fg::PassType::Copy,
        [source, destination, size = size_](fg::ExecuteContext& c) -> Result<void> {
            DUCT_TRY_ASSIGN(auto src, c.ResolveTexture(source, fg::FrameAccessIntent::Read));
            DUCT_TRY_ASSIGN(auto dst, c.ResolveTexture(destination, fg::FrameAccessIntent::Write));
            return c.commandList.CopyTextureRegion(
                {.kind = rhi::RenderingAttachmentTargetKind::Texture, .texture = src}, dst,
                {.width = size, .height = size});
        },
        {.hasSideEffects = true}));
    DUCT_TRY(b.Read(source, rhi::ResourceState::CopySrc, fg::FrameAccessStage::Transfer,
                    fg::FrameQueueIntent::Graphics));
    return b.Write(destination, rhi::ResourceState::CopyDst, fg::FrameAccessStage::Transfer,
                   fg::FrameQueueIntent::Graphics);
}

auto CapturedHdrFaces::Read() -> duct::Result<duct::render_assets::CubeRadiance> {
    using namespace duct;
    auto& device = gpu_.GetDevice();
    const auto alignment =
        std::max<std::uint64_t>(1, device.GetFeatureProfile().limits.bufferCopyRowPitchAlignment);
    const auto pitch = (size_ * 8 + alignment - 1) / alignment * alignment;
    DUCT_TRY_ASSIGN(auto buffer, device.CreateBuffer({.size = pitch * size_,
                                                      .usage = rhi::BufferUsage::TransferDst,
                                                      .memoryUsage = rhi::MemoryUsage::GpuToCpu}));
    struct BufferOwner {
        rhi::Device& device;
        rhi::BufferHandle buffer;
        ~BufferOwner() { device.DestroyBuffer(buffer); }
    } owner{device, buffer};
    render_assets::CubeRadiance result{.size = size_};
    std::vector<std::byte> bytes(pitch * size_);
    for (std::size_t face = 0; face < images_.size(); ++face) {
        DUCT_TRY(
            device.CopyTextureToBuffer(images_[face], buffer,
                                       {.bufferRowLength = static_cast<std::uint32_t>(pitch / 8),
                                        .width = size_,
                                        .height = size_}));
        DUCT_TRY(device.ReadBuffer(buffer, 0, bytes));
        auto& pixels = result.faces[face];
        pixels.resize(size_ * size_);
        for (std::uint32_t y = 0; y < size_; ++y)
            for (std::uint32_t x = 0; x < size_; ++x) {
                std::array<std::uint16_t, 4> half;
                std::memcpy(half.data(), bytes.data() + y * pitch + x * 8, 8);
                pixels[(size_ - 1 - y) * size_ + x] = {
                    math::HalfBitsToFloat(half[0]), math::HalfBitsToFloat(half[1]),
                    math::HalfBitsToFloat(half[2]), math::HalfBitsToFloat(half[3])};
            }
    }
    return Result<render_assets::CubeRadiance>::Ok(std::move(result));
}

void ForwardReflectionCapture::RegisterCaptureMesh(AssetId asset, MeshResource mesh) {
    using namespace duct;
    const auto name = core::FormatGuid(asset) + ".ductmesh";
    const auto bytes = resource::WriteMeshToBytes(mesh);
    ASSERT_TRUE(bytes.IsOk()) << FormatError(bytes.GetError());
    const auto written =
        io::WriteBinaryFileAtomic(captureMeshDirectory->Subpath(name), bytes.Unwrap());
    ASSERT_TRUE(written.IsOk()) << FormatError(written.GetError());
    const auto path = "/capture-meshes/" + name;
    const auto registered =
        scene.assets.RegisterAsset(asset, path, resource::Traits<MeshResource>::GetTypeHash(),
                                   core::ArtifactId{asset.hi, asset.lo});
    ASSERT_TRUE(registered.IsOk()) << FormatError(registered.GetError());
    const auto loaded = scene.resources.Load<MeshResource>(path);
    ASSERT_TRUE(loaded.IsOk()) << FormatError(loaded.GetError());
}

void ForwardReflectionCapture::SetUp() {
    setup = duct::tests::rendering::CreateGpuWindowTestContext({
        .windowTitle = "HDR reflection capture",
        .width = 128,
        .height = 128,
        .validationPolicy = duct::rhi::ValidationPolicy::Required,
        .preferredBackend = kBackend,
        .surfaceIntent = kSurfaceIntent,
        .enableGpuBasedValidation = GpuBasedValidation(),
        .indexedTable = duct::rhi::IndexedTableReservation{},
    });
    ASSERT_EQ(setup.status, duct::tests::rendering::GpuWindowSetupStatus::Ready) << setup.message;
    auto& device = *setup.context.device;
    validation.Arm(device, kBackend);
    ASSERT_TRUE(scene.scene.InitializeSnapshotCodecs().IsOk());
    auto directory = duct::tests::TempDir::Create("duct_capture_meshes");
    ASSERT_TRUE(directory.IsOk()) << FormatError(directory.GetError());
    captureMeshDirectory.emplace(std::move(directory).Unwrap());
    const auto mounted = scene.vfs.Mount(
        {.virtualRoot = "/capture-meshes", .physicalRoot = captureMeshDirectory->Path()});
    ASSERT_TRUE(mounted.IsOk()) << FormatError(mounted.GetError());
    std::vector<StaticMeshVertex> vertices;
    std::vector<std::uint32_t> indices;
    std::vector<MeshResource::SubMesh> submeshes;
    std::vector<AssetId> materials;
    for (std::uint32_t face = 0; face < 6; ++face) {
        const auto center = duct::render_assets::kCubeForward[face] * 2;
        const auto right = duct::render_assets::kCubeRight[face] * 3;
        const auto up = duct::render_assets::kCubeUp[face] * 3;
        const auto normal = -duct::render_assets::kCubeForward[face];
        for (const auto point :
             {center - right - up, center + right - up, center + right + up, center - right + up})
            vertices.push_back({.position = point,
                                .normal = normal,
                                .texCoord0 = {},
                                .tangent = {right.x, right.y, right.z, 1}});
        const auto base = face * 4;
        for (auto index : {0U, 2U, 1U, 2U, 0U, 3U})
            indices.push_back(base + index);
        submeshes.push_back({face * 6, 6, face});
        const AssetId id{0x7b81, face + 1};
        materials.push_back(id);
        const auto path = "/capture/material/" + std::to_string(face);
        ASSERT_TRUE(
            scene.assets
                .RegisterAsset(id, path, duct::resource::Traits<MaterialResource>::GetTypeHash())
                .IsOk());
        ASSERT_TRUE(scene.resources
                        .RegisterLoaded(path, MaterialResource{{0, 0, 0, 1},
                                                               0,
                                                               .5F,
                                                               1,
                                                               colors[face],
                                                               {},
                                                               MaterialAlphaMode::Opaque,
                                                               .5F,
                                                               true})
                        .IsOk());
    }
    const AssetId markerMaterial{0x7b81, 7};
    materials.push_back(markerMaterial);
    ASSERT_TRUE(scene.assets
                    .RegisterAsset(markerMaterial, "/capture/marker",
                                   duct::resource::Traits<MaterialResource>::GetTypeHash())
                    .IsOk());
    ASSERT_TRUE(
        scene.resources
            .RegisterLoaded(
                "/capture/marker",
                MaterialResource{
                    {0, 0, 0, 1}, 0, .5F, 1, {5, 5, 5}, {}, MaterialAlphaMode::Opaque, .5F, false})
            .IsOk());
    for (std::uint32_t face = 0; face < 6; ++face) {
        const auto center = duct::render_assets::kCubeForward[face] * 1.99F +
                            duct::render_assets::kCubeRight[face] * 1.5F +
                            duct::render_assets::kCubeUp[face] * 1.5F;
        const auto right = duct::render_assets::kCubeRight[face] * .35F;
        const auto up = duct::render_assets::kCubeUp[face] * .35F;
        const auto base = static_cast<std::uint32_t>(vertices.size());
        for (const auto point :
             {center - right - up, center + right - up, center + right + up, center - right + up})
            vertices.push_back({.position = point,
                                .normal = -duct::render_assets::kCubeForward[face],
                                .texCoord0 = {},
                                .tangent = {right.x, right.y, right.z, 1}});
        submeshes.push_back({static_cast<std::uint32_t>(indices.size()), 6, 6});
        for (auto index : {0U, 2U, 1U, 2U, 0U, 3U})
            indices.push_back(base + index);
    }
    ASSERT_NO_FATAL_FAILURE(RegisterCaptureMesh(
        kRoomMeshId, MeshResource{std::move(vertices), std::move(indices), std::move(submeshes)}));
    const auto createdRoom = scene.scene.CreateEntity();
    ASSERT_TRUE(createdRoom.IsOk());
    room = createdRoom.Unwrap();
    auto renderer = scene.world.AddComponent<duct::scene::MeshRenderer>(room);
    ASSERT_TRUE(renderer.IsOk());
    renderer.Unwrap().get().meshRef.assetId = kRoomMeshId;
    for (auto id : materials)
        renderer.Unwrap().get().materials.push_back({.assetId = id});
    duct::render_runtime::CreateOptions options;
    options.output = duct::render_runtime::ViewportOutput::ViewportTexture;
    options.environmentPolicy = duct::render_runtime::EnvironmentPolicy::AllowNoEnvironment;
    options.viewportColorFormat = ViewportFormat();
    const auto started = scene.Start(setup.context, ShaderRoot(), options, kRenderOwner, nullptr,
                                     {}, duct::app::MakeMaterialTextureReader(scene.Jobs()));
    ASSERT_TRUE(started.IsOk()) << FormatError(started.GetError());
}

void ForwardReflectionCapture::TearDown() {
    EXPECT_TRUE(scene.Shutdown().IsOk());
    if (setup.context.gpuRuntime) {
        setup.context.gpuRuntime->CollectRetired();
        EXPECT_TRUE(setup.context.gpuRuntime->CaptureLeakReport().readbackTickets.empty());
    }
}

void ForwardReflectionCapture::Capture(bool cancelAfterSubmission) {
    duct::ecs::World frozenWorld;
    duct::scene::World frozenScene(frozenWorld);
    ASSERT_TRUE(scene.scene.CloneTo(frozenScene).IsOk());
    duct::scene::ComputeWorldTransforms transforms(frozenWorld);
    // Deliberately unreadable local result: the formal reflection capture policy must exclude
    // it.
    const auto local = frozenScene.CreateEntity();
    ASSERT_TRUE(local.IsOk());
    auto probe = frozenWorld.AddComponent<duct::scene::ReflectionProbe>(local.Unwrap());
    ASSERT_TRUE(probe.IsOk());
    probe.Unwrap().get().reflection.assetId = {0x7b83, 99};
    const std::array<float3, 1> positions{float3{0, 0, 0}};
    CapturedHdrFaces observed(*setup.context.gpuRuntime, 4);
    auto started = duct::render_runtime::HdrCubeCapture::Create(
        *setup.context.gpuRuntime, *scene.runtime,
        {.world = &frozenWorld, .sceneWorld = &frozenScene, .computeWorldTransforms = &transforms},
        positions, 4, {"hdr_capture"}, .05F, 20,
        {.gpuFace = [&](duct::frame_graph::Graph& graph, duct::rhi::FrameResourceContext,
                        duct::rhi::GpuRetirementToken, std::size_t cube, std::uint32_t face,
                        duct::frame_graph::ResourceHandle image) {
            EXPECT_EQ(cube, 0U);
            return observed.Append(graph, face, image);
        }});
    ASSERT_TRUE(started.IsOk()) << started.GetError().Message();
    auto capture = std::move(started).Unwrap();
    // Scene/UI frames can advance the renderer without submitting a Device() frame. Capture
    // bindings belong to the current graph, not to the RHI's independent frame serial.
    ASSERT_TRUE(RunEmptyRuntimeFrame(*scene.lifecycle, *scene.runtime).IsOk());
    const auto camera = MakeExternalCameraView().Unwrap();
    const std::vector<duct::render_runtime::ViewRequest> mainView{
        {.outputId = {"forward_transparency.viewport"},
         .camera = duct::render_runtime::ViewExternalCamera{camera},
         .extent = {kCaptureWidth, kCaptureHeight}}};
    for (std::uint32_t face = 0; face < (cancelAfterSubmission ? 1U : 6U); ++face) {
        EXPECT_FALSE(capture->IsComplete());
        auto image = RenderAndReadViewport(
            *setup.context.platform, Device(), setup.context.primaryPresentationTarget,
            *scene.runtime, *scene.lifecycle, camera, {}, mainView, capture.get(), [&] {
                EXPECT_FALSE(capture->IsRetired());
                if (cancelAfterSubmission) {
                    capture->Cancel();
                    EXPECT_FALSE(capture->IsRetired());
                    EXPECT_FALSE(capture->IsComplete());
                }
            });
        ASSERT_TRUE(image.IsOk()) << image.GetError().Message();
        ASSERT_TRUE(capture->Poll().IsOk());
        if (face < 5)
            EXPECT_FALSE(capture->IsComplete());
    }
    if (cancelAfterSubmission) {
        EXPECT_TRUE(capture->IsRetired());
        EXPECT_FALSE(capture->IsComplete());
        EXPECT_FALSE(capture->IsComplete());
    } else {
        ASSERT_TRUE(capture->IsComplete());
        auto cube = observed.Read();
        ASSERT_TRUE(cube.IsOk()) << duct::FormatError(cube.GetError());
        for (std::size_t face = 0; face < 6; ++face) {
            SCOPED_TRACE(face);
            ASSERT_EQ(cube.Unwrap().faces[face].size(), 16U);
            const auto center = cube.Unwrap().faces[face][10];
            EXPECT_NEAR(center.x, colors[face].x, .02F);
            EXPECT_NEAR(center.y, colors[face].y, .02F);
            EXPECT_NEAR(center.z, colors[face].z, .02F);
            // The upper-right marker fixes both handedness and row direction, not only face
            // order.
            const auto marker = cube.Unwrap().faces[face][3];
            EXPECT_NEAR(marker.x, 5, .02F);
            EXPECT_NEAR(marker.y, 5, .02F);
            EXPECT_NEAR(marker.z, 5, .02F);
        }
    }
    ASSERT_TRUE(capture->Shutdown().IsOk());
    capture.reset();
    setup.context.gpuRuntime->CollectRetired();
    EXPECT_EQ(setup.context.gpuRuntime->CaptureLeakReport().readbackTickets.size(), 0U);
}

void ForwardReflectionBake::SetUp() {
    ForwardReflectionCapture::SetUp();
    if (::testing::Test::HasFatalFailure())
        return;
    ASSERT_TRUE(
        scene.assets
            .RegisterAsset(duct::scene_renderer::kBrdfLutAssetId, "/capture/brdf",
                           duct::resource::Traits<duct::resource::TextureResource>::GetTypeHash())
            .IsOk());
    ASSERT_TRUE(scene.resources
                    .RegisterLoaded<duct::resource::TextureResource>(
                        "/capture/brdf",
                        duct::resource::TextureResource{
                            1,
                            1,
                            duct::resource::TextureFormat::R16G16_SFloat,
                            {std::byte{0}, std::byte{60}, std::byte{0}, std::byte{0}},
                            1})
                    .IsOk());
    for (int index = 0; index < 2; ++index) {
        auto entity = scene.scene.CreateEntity();
        ASSERT_TRUE(entity.IsOk());
        ASSERT_TRUE(scene.world.AddComponent<duct::scene::ReflectionProbe>(entity.Unwrap()).IsOk());
        probeEntities.push_back(entity.Unwrap());
    }
    ASSERT_TRUE(documentResources
                    .Initialize({.documents = &resourceDocuments,
                                 .editContext = &resourceEdit,
                                 .serializer = &serializer,
                                 .binding = &resourceBinding,
                                 .projectSession = &resourceProject,
                                 .sceneEdit = &resourceEdits,
                                 .projectAssets = &projectAssets,
                                 .resources = &scene.resources,
                                 .assets = &scene.assets})
                    .IsOk());

    CreateDocument();
}

void ForwardReflectionBake::TearDown() {
    if (bake)
        EXPECT_TRUE(bake->Shutdown().IsOk());
    bake.reset();
    projectAssets.Close();
    ForwardReflectionCapture::TearDown();
}

void ForwardReflectionBake::CreateDocument() {
    const auto root = projectDirectory ? std::optional{projectDirectory->Path()} : std::nullopt;
    const auto content =
        projectDirectory ? std::optional{projectDirectory->Subpath("Content")} : std::nullopt;
    auto createdDocument = duct::editor::SceneDocument::Create(
        source, scene.scene, serializer, commands, content, 1, true, root, &projectAssets);
    ASSERT_TRUE(createdDocument.IsOk());
    document = std::move(createdDocument).Unwrap();

    editorRequest = {.world = &scene.scene,
                     .document = document.get(),
                     .documentGeneration = [this] { return generation; },
                     .quality = {.cubeSize = 4, .sampleStages = {1, 4}}};

    bake = std::make_unique<duct::editor::LightingBake>(scene.resources, scene.assets,
                                                        *setup.context.gpuRuntime, *scene.runtime,
                                                        scene.Jobs(), &documentResources);
    ASSERT_TRUE(bake->InitializeShaders(*scene.shaderLibrary).IsOk());
    camera = MakeExternalCameraView().Unwrap();
}

void ForwardReflectionBake::SettleAssets() {
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
    while (projectAssets.IsScanning() && std::chrono::steady_clock::now() < deadline) {
        auto polled = projectAssets.Poll();
        ASSERT_TRUE(polled.IsOk()) << projectAssets.Diagnostic();
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    ASSERT_FALSE(projectAssets.IsScanning())
        << projectAssets.Diagnostic()
        << " commit=" << static_cast<int>(projectAssets.OperationReceipt().commitState)
        << " catalog=" << static_cast<int>(projectAssets.OperationReceipt().catalogState)
        << " terminal=" << projectAssets.OperationReceipt().terminal;
}

void ForwardReflectionBake::UseProjectSource() {
    auto directory = duct::tests::TempDir::Create("forward_reflection_publication");
    ASSERT_TRUE(directory.IsOk());
    projectDirectory.emplace(std::move(directory).Unwrap());
    duct::config::Project project;
    project.id = duct::core::GenerateProjectIdV4();
    project.projectRoot = projectDirectory->Path();
    project.contentRoot = projectDirectory->Subpath("Content");
    ASSERT_TRUE(std::filesystem::create_directory(project.contentRoot));
    // An on-disk source can be older than the dirty author document being baked.
    duct::ecs::World savedWorld;
    duct::scene::World saved(savedWorld);
    auto bytes = serializer.Save(saved);
    ASSERT_TRUE(bytes.IsOk());
    savedScene = std::move(bytes).Unwrap();
    const auto path = project.contentRoot / "Room.ductscene";
    ASSERT_TRUE(duct::io::WriteBinaryFileAtomic(path, savedScene).IsOk());
    ASSERT_TRUE(projectAssets.Open(project, scene.Jobs(), &scene.assets, &scene.vfs).IsOk());
    ASSERT_TRUE(projectAssets.CompleteInitialQuery().IsOk());
    ASSERT_TRUE(projectAssets.RegisterAuthoredSource(path).IsOk());
    ASSERT_NO_FATAL_FAILURE(SettleAssets());
    auto metadata = duct::asset_database::LoadSourceMeta(path);
    ASSERT_TRUE(metadata.IsOk());
    source = duct::editor::SceneDocumentSource::ProjectSceneFile(path, "Content/Room.ductscene");
    source.sourceAssetId = metadata.Unwrap().assetId;

    ASSERT_TRUE(bake->Shutdown().IsOk());
    bake.reset();
    ++generation;
    CreateDocument();
}

void ForwardReflectionBake::AddReceiver() {
    const auto light = scene.scene.CreateEntity().Unwrap();
    ASSERT_TRUE(scene.world
                    .AddComponent<duct::scene::DirectionalLight>(
                        light, duct::scene::DirectionalLight{.intensity = 0, .ambientStrength = 0})
                    .IsOk());
    const AssetId receiverMesh{0x7b90, 1}, receiverMaterial{0x7b91, 1}, mrId{0x7b92, 1};
    ASSERT_NO_FATAL_FAILURE(RegisterCaptureMesh(receiverMesh, MakeQuadMesh(-.2F, .2F, -.2F, .2F)));
    ASSERT_TRUE(
        scene.assets
            .RegisterAsset(mrId, "/capture/receiver.mr",
                           duct::resource::Traits<duct::resource::TextureResource>::GetTypeHash())
            .IsOk());
    ASSERT_TRUE(
        scene.resources
            .RegisterLoaded("/capture/receiver.mr",
                            duct::resource::TextureResource{
                                1,
                                1,
                                duct::resource::TextureFormat::R8G8B8A8_UNorm,
                                {std::byte{255}, std::byte{255}, std::byte{255}, std::byte{255}},
                                1})
            .IsOk());
    duct::resource::MaterialTextureSlots textures;
    textures.metallicRoughnessMap.texture.assetId = mrId;
    ASSERT_TRUE(scene.assets
                    .RegisterAsset(receiverMaterial, "/capture/receiver.material",
                                   duct::resource::Traits<MaterialResource>::GetTypeHash())
                    .IsOk());
    ASSERT_TRUE(scene.resources
                    .RegisterLoaded("/capture/receiver.material",
                                    MaterialResource{{1, 1, 1, 1}, 1, 0, 1, {}, textures})
                    .IsOk());
    AddRenderable(scene.scene, scene.world, receiverMesh, receiverMaterial, -.2F);
    for (auto entity : probeEntities)
        scene.world.TryGetComponent<duct::scene::ReflectionProbe>(entity)->blendDistance = 0;
    camera.cameraPosition = {0, 0, 1};
    camera.viewMatrix = float4x4::TryLookAt(camera.cameraPosition, {0, 0, 0}, {0, 1, 0}).Unwrap();
    camera.projectionMatrix = float4x4::Ortho(-.4F, .4F, -.4F, .4F, .05F, 20);
    camera.viewProjectionMatrix = camera.projectionMatrix * camera.viewMatrix;
}

void ForwardReflectionBake::ExpectReceiver(const ViewportReadback& image, bool lit) {
    const auto pixel = ReadPixel(image, 64, 64);
    // White metal, BRDF LUT=(1,0), reflection +Z: known wall radiance=(0,3,4).
    // Minimum roughness .045 gives LOD=.09 for three mips. Every captured channel <=5,
    // so trilinear mip contamination is at most .45 red, and G/B remain within 3 bytes
    // of ACES(3/4)=(243/248). No selection/filter function generates these expectations.
    if (lit)
        EXPECT_LE(pixel.r, 149);
    else
        EXPECT_NEAR(pixel.r, 0, 1);
    EXPECT_NEAR(pixel.g, lit ? 243 : 0, 3);
    EXPECT_NEAR(pixel.b, lit ? 248 : 0, 3);
}

void ForwardReflectionBake::EditSource(const char*) {
    const auto before = *scene.world.TryGetComponent<duct::scene::Transform>(room);
    auto after = before;
    after.position.x += .01F;
    ASSERT_TRUE(commands
                    .Execute(std::make_unique<duct::editor_documents::SetTransformCommand>(
                                 *scene.scene.GetSceneId(room), before, after),
                             document->CommandContext())
                    .IsOk());
}

auto ForwardReflectionBake::Draw(const std::function<void()>& before)
    -> duct::Result<ViewportReadback> {
    return RenderAndReadViewport(
        *setup.context.platform, Device(), setup.context.primaryPresentationTarget, *scene.runtime,
        *scene.lifecycle, camera, {}, Views(), nullptr, {}, bake.get(), before);
}

auto ForwardReflectionBake::ReadGpuIrradiance(
    const duct::scene_renderer::GpuIrradianceVolume& volume, std::size_t imageIndex)
    -> duct::Result<std::vector<std::byte>> {
    auto& device = Device();
    DUCT_TRY_ASSIGN(auto info, device.GetTextureInfo(volume.images[imageIndex].texture));
    const auto bpp = imageIndex == 1 ? 4U : 8U;
    const auto alignment =
        (std::max<std::uint64_t>)(1, device.GetFeatureProfile().limits.bufferCopyRowPitchAlignment);
    const auto pitch =
        device.GetBackend() == duct::rhi::Backend::Vulkan
            ? info.width * bpp
            : static_cast<std::uint32_t>((std::uint64_t(info.width) * bpp + alignment - 1) /
                                         alignment * alignment);
    DUCT_TRY_ASSIGN(auto buffer,
                    device.CreateBuffer({.size = static_cast<std::uint64_t>(pitch) * info.height,
                                         .usage = duct::rhi::BufferUsage::TransferDst,
                                         .memoryUsage = duct::rhi::MemoryUsage::GpuToCpu}));
    auto copied = device.CopyTextureToBuffer(
        volume.images[imageIndex].texture, buffer,
        {.bufferRowLength = pitch / bpp, .width = info.width, .height = info.height});
    if (copied.IsErr()) {
        device.DestroyBuffer(buffer);
        return duct::Result<std::vector<std::byte>>::Err(std::move(copied).TakeError());
    }
    std::vector<std::byte> padded(static_cast<std::uint64_t>(pitch) * info.height);
    auto read = device.ReadBuffer(buffer, 0, padded);
    device.DestroyBuffer(buffer);
    if (read.IsErr())
        return duct::Result<std::vector<std::byte>>::Err(std::move(read).TakeError());
    std::vector<std::byte> bytes(static_cast<std::uint64_t>(info.width) * info.height * bpp);
    for (std::uint32_t y = 0; y < info.height; ++y)
        std::memcpy(bytes.data() + static_cast<std::uint64_t>(y) * info.width * bpp,
                    padded.data() + static_cast<std::uint64_t>(y) * pitch, info.width * bpp);
    return duct::Result<std::vector<std::byte>>::Ok(std::move(bytes));
}

auto ForwardReflectionBake::Views() const -> std::vector<duct::render_runtime::ViewRequest> {
    return {{.outputId = {"forward_transparency.viewport"},
             .camera = duct::render_runtime::ViewExternalCamera{camera},
             .extent = {kCaptureWidth, kCaptureHeight}}};
}

void ForwardReflectionBake::AdvanceUntil(const std::function<bool()>& ready) {
    for (int frame = 0; frame < 80; ++frame) {
        auto poll = bake->Poll();
        ASSERT_TRUE(poll.IsOk()) << poll.GetError().Message();
        if (ready())
            return;
        auto image = Draw();
        ASSERT_TRUE(image.IsOk()) << image.GetError().Message();
    }
    FAIL() << "Bake did not reach its required state: " << bake->Status().diagnostic;
}

void ForwardReflectionBake::Complete() {
    AdvanceUntil([&] { return bake->Status().phase == duct::editor::LightingBakePhase::Complete; });
}

void ForwardReflectionBake::PublishFinal() {
    ASSERT_TRUE(bake->Observe(editorRequest, false, projectAssets).IsOk());
    ASSERT_TRUE(bake->Status().saving);
    for (int frame = 0; frame < 80 && !projectAssets.IsScanning(); ++frame) {
        ASSERT_TRUE(bake->Poll().IsOk());
        ASSERT_TRUE(bake->Observe(editorRequest, false, projectAssets).IsOk());
        if (!projectAssets.IsScanning()) {
            auto rendered = Draw();
            ASSERT_TRUE(rendered.IsOk()) << rendered.GetError().Message();
        }
    }
    ASSERT_TRUE(projectAssets.IsScanning());
    ASSERT_NO_FATAL_FAILURE(SettleAssets());
}

void ForwardReflectionBake::PublishUnassociatedResult() {
    ASSERT_TRUE(bake->Observe(editorRequest, false, projectAssets).IsOk());
    bake->Bake();
    ASSERT_TRUE(bake->Observe(editorRequest, false, projectAssets).IsOk());
    ASSERT_NO_FATAL_FAILURE(Complete());
    ASSERT_NO_FATAL_FAILURE(PublishFinal());
}

void ForwardReflectionBake::ExpectRetained(duct::editor::LightingPreviewValidity validity) {
    EXPECT_EQ(bake->Status().preview, validity);
    EXPECT_EQ(bake->Status().samples, 1U);
    EXPECT_TRUE(bake->CompleteResources().empty());
    const auto retained = bake->PreviewForFrame();
    ASSERT_TRUE(retained.IsOk());
    ASSERT_TRUE(retained.Unwrap());
    EXPECT_EQ(retained.Unwrap()->size(), 2U);
}

void ForwardIrradianceIsolation::RegisterRayMesh(AssetId asset, MeshResource mesh) {
    using namespace duct;
    const auto name = core::FormatGuid(asset) + ".ductmesh";
    const auto bytes = resource::WriteMeshToBytes(mesh);
    ASSERT_TRUE(bytes.IsOk()) << FormatError(bytes.GetError());
    ASSERT_TRUE(io::WriteBinaryFileAtomic(meshDirectory->Subpath(name), bytes.Unwrap()).IsOk());
    // Forward extraction borrows the loaded path; ray preparation borrows the artifact.
    // Both consumers must see the same validated mesh.
    const auto path = "/irradiance-meshes/" + name;
    const auto registered =
        scene.assets.RegisterAsset(asset, path, resource::Traits<MeshResource>::GetTypeHash(),
                                   core::ArtifactId{asset.hi, asset.lo});
    ASSERT_TRUE(registered.IsOk()) << FormatError(registered.GetError());
    const auto loaded = scene.resources.RegisterLoaded(path, std::move(mesh));
    ASSERT_TRUE(loaded.IsOk()) << FormatError(loaded.GetError());
}

void ForwardIrradianceIsolation::SetUp() {
    ForwardReflectionBake::SetUp();
    if (::testing::Test::HasFatalFailure())
        return;
    ASSERT_TRUE(scene.scene.DestroyEntity(room).IsOk());
    auto temp = duct::tests::TempDir::Create("irradiance_mesh_artifacts");
    ASSERT_TRUE(temp.IsOk());
    meshDirectory.emplace(std::move(temp).Unwrap());
    ASSERT_TRUE(
        scene.vfs
            .Mount({.virtualRoot = "/irradiance-meshes", .physicalRoot = meshDirectory->Path()})
            .IsOk());
    for (auto entity : probeEntities)
        ASSERT_TRUE(scene.scene.DestroyEntity(entity).IsOk());
    probeEntities.clear();
    const AssetId wallMaterial{0x9161, 1}, panelMaterial{0x9161, 2};
    RegisterMaterial(scene.resources, scene.assets, wallMaterial, "/isolation/wall_material",
                     {.75F, .75F, .75F, 1}, MaterialAlphaMode::Opaque);
    ASSERT_TRUE(scene.assets
                    .RegisterAsset(panelMaterial, "/isolation/panel_material",
                                   duct::resource::Traits<MaterialResource>::GetTypeHash())
                    .IsOk());
    ASSERT_TRUE(
        scene.resources
            .RegisterLoaded(
                "/isolation/panel_material",
                MaterialResource{
                    {1, 1, 1, 1}, 0, 1, 1, {kPanelRadiance, kPanelRadiance, kPanelRadiance}})
            .IsOk());
    std::vector<StaticMeshVertex> vertices;
    std::vector<std::uint32_t> indices;
    for (const auto& [lo, hi] : {std::pair{float3{-3.3F, -.3F, -3.3F}, float3{-3, 3.3F, 3.3F}},
                                 {{3, -.3F, -3.3F}, {3.3F, 3.3F, 3.3F}},
                                 {{-3.3F, -.3F, -3.3F}, {3.3F, 0, 3.3F}},
                                 {{-3.3F, 3, -3.3F}, {3.3F, 3.3F, 3.3F}},
                                 {{-3.3F, -.3F, -3.3F}, {3.3F, 3.3F, -3}},
                                 {{-3.3F, -.3F, 3}, {3.3F, 3.3F, 3.3F}}})
        AddSlab(vertices, indices, lo, hi);
    const AssetId walls{0x9162, 1}, panel{0x9162, 2};
    RegisterRayMesh(walls, MeshResource{std::move(vertices), std::move(indices),
                                        std::vector<MeshResource::SubMesh>{{0, 6 * 6 * 6, 0}}});
    AddRenderable(scene.scene, scene.world, walls, wallMaterial, 0);
    vertices.clear();
    indices.clear();
    AddFace(vertices, indices, {0, 2.95F, 0}, {.5F, 0, 0}, {0, 0, .5F}, {0, -1, 0});
    RegisterRayMesh(panel, MeshResource{std::move(vertices), std::move(indices),
                                        std::vector<MeshResource::SubMesh>{{0, 6, 0}}});
    AddRenderable(scene.scene, scene.world, panel, panelMaterial, 0);
    const auto volume = scene.scene.CreateEntity().Unwrap();
    ASSERT_TRUE(
        scene.scene.SetTransform(volume, {.position = {0, 1.5F, 0}, .scale = {6, 3, 6}}).IsOk());
    ASSERT_TRUE(scene.world.AddComponent<duct::scene::IrradianceVolume>(volume).IsOk());
    const auto reflection = scene.scene.CreateEntity().Unwrap();
    ASSERT_TRUE(scene.scene.SetTransform(reflection, {.position = {0, 1.5F, 0}, .scale = {6, 3, 6}})
                    .IsOk());
    // A sealed-room author volume has no transition to the outside sky at its walls.
    duct::scene::ReflectionProbe probe;
    probe.blendDistance = 0;
    ASSERT_TRUE(scene.world.AddComponent<duct::scene::ReflectionProbe>(reflection, probe).IsOk());
    probeEntities.push_back(reflection);
    const auto sun = scene.scene.CreateEntity().Unwrap();
    ASSERT_TRUE(
        scene.scene
            .SetTransform(
                sun,
                {.rotation = duct::math::TryFromToRotation({0, 0, -1}, {.35F, .8F, .45F}).Unwrap()})
            .IsOk());
    ASSERT_TRUE(scene.world
                    .AddComponent<duct::scene::DirectionalLight>(
                        sun, duct::scene::DirectionalLight{.intensity = 4,
                                                           .ambientStrength = 0,
                                                           .castsShadow = true})
                    .IsOk());
    environmentEntity = scene.scene.CreateEntity().Unwrap();
    ASSERT_TRUE(
        scene.world.AddComponent<duct::scene::EnvironmentComponent>(environmentEntity).IsOk());
    for (std::size_t on = 0; on < environments.size(); ++on) {
        duct::resource::EnvironmentResourceDesc environment;
        environment.envCubemapSize = environment.irradianceSize = environment.prefilterSize = 1;
        environment.envCubemapMipLevels = environment.prefilterMipLevels = 1;
        const auto append = [](auto& bytes, float value) {
            const auto bits = duct::math::FloatToHalfBits(value);
            bytes.push_back(static_cast<std::byte>(bits & 255));
            bytes.push_back(static_cast<std::byte>(bits >> 8));
        };
        for (int face = 0; face < 6; ++face)
            for (float value : {4.0F * on, 6.0F * on, 10.0F * on, 1.0F}) {
                append(environment.envCubemapPixels, value);
                append(environment.prefilterPixels, value);
                append(environment.irradiancePixels, value == 1 ? 1 : value * duct::math::kPi);
            }
        const auto path = "/isolation/sky/" + std::to_string(on);
        auto resource = duct::resource::CreateEnvironmentResource(std::move(environment));
        ASSERT_TRUE(resource.IsOk()) << duct::FormatError(resource.GetError());
        ASSERT_TRUE(scene.resources.RegisterLoaded(path, std::move(resource).Unwrap()).IsOk());
        ASSERT_TRUE(
            scene.assets
                .RegisterAsset(
                    environments[on], path,
                    duct::resource::Traits<duct::resource::EnvironmentResource>::GetTypeHash())
                .IsOk());
    }
    const auto alignment =
        std::max<std::uint64_t>(1, Device().GetFeatureProfile().limits.bufferCopyRowPitchAlignment);
    rowPitch =
        static_cast<std::uint32_t>((kWallPixels * 8 + alignment - 1) / alignment * alignment);
    auto buffer = Device().CreateBuffer({.size = std::uint64_t(rowPitch) * kWallPixels,
                                         .usage = duct::rhi::BufferUsage::TransferDst,
                                         .memoryUsage = duct::rhi::MemoryUsage::GpuToCpu,
                                         .debugName = "irradiance_isolation_hdr"});
    ASSERT_TRUE(buffer.IsOk());
    hdrBuffer = buffer.Unwrap();
    editorRequest.quality = {.cubeSize = 32, .sampleStages = {64}};
}

void ForwardIrradianceIsolation::TearDown() {
    if (setup.context.device && hdrBuffer.IsValid()) {
        if (!Device().IsDeviceLost())
            Device().WaitIdle();
        Device().DestroyBuffer(hdrBuffer);
        hdrBuffer.Reset();
    }
    ForwardReflectionBake::TearDown();
}

void ForwardIrradianceIsolation::AddFace(std::vector<StaticMeshVertex>& vertices,
                                         std::vector<std::uint32_t>& indices, float3 center,
                                         float3 right, float3 up, float3 normal) {
    const auto base = static_cast<std::uint32_t>(vertices.size());
    const auto tangent = duct::math::Normalize(right);
    for (auto point :
         {center - right - up, center + right - up, center + right + up, center - right + up})
        vertices.push_back({.position = point,
                            .normal = normal,
                            .texCoord0 = {},
                            .tangent = {tangent.x, tangent.y, tangent.z, 1}});
    for (auto index : {0U, 1U, 2U, 0U, 2U, 3U})
        indices.push_back(base + index);
}

void ForwardIrradianceIsolation::AddSlab(std::vector<StaticMeshVertex>& vertices,
                                         std::vector<std::uint32_t>& indices, float3 lo,
                                         float3 hi) {
    const auto center = (lo + hi) * .5F, half = (hi - lo) * .5F;
    for (std::size_t face = 0; face < 6; ++face) {
        const auto n = duct::render_assets::kCubeForward[face];
        const auto r = duct::render_assets::kCubeRight[face];
        const auto u = duct::render_assets::kCubeUp[face];
        AddFace(vertices, indices, center + float3{n.x * half.x, n.y * half.y, n.z * half.z},
                {r.x * half.x, r.y * half.y, r.z * half.z},
                {u.x * half.x, u.y * half.y, u.z * half.z}, n);
    }
}

auto ForwardIrradianceIsolation::Wall(std::size_t face, duct::editor::IrradiancePreview gi,
                                      float3 position, duct::core::SceneEntityId preview,
                                      float width, float orthographicHeight)
    -> duct::Result<std::vector<float4>> {
    using namespace duct;
    camera.cameraPosition = position;
    DUCT_TRY_ASSIGN(camera.viewMatrix,
                    float4x4::TryLookAt(camera.cameraPosition,
                                        camera.cameraPosition + render_assets::kCubeForward[face],
                                        render_assets::kCubeUp[face]));
    const float height =
        orthographicHeight > 0 ? orthographicHeight : (face == 2 || face == 3 ? width : 3.0F);
    camera.projectionMatrix =
        float4x4::Ortho(-width * .5F, width * .5F, -height * .5F, height * .5F, .05F, 20);
    camera.viewProjectionMatrix = camera.projectionMatrix * camera.viewMatrix;
    DUCT_TRY_ASSIGN(auto reflection, bake->PreviewForFrame());
    render_runtime::ViewRequest view{.outputId = {"forward_transparency.viewport"},
                                     .camera = render_runtime::ViewExternalCamera{camera},
                                     .indirectLightingView =
                                         render::IndirectLightingView::IndirectOnly,
                                     .extent = {kWallPixels, kWallPixels},
                                     .irradianceVolume = std::move(gi),
                                     .irradianceProbePreview = preview,
                                     .reflectionPreview = std::move(reflection)};
    DUCT_TRY_ASSIGN(
        auto image,
        RenderAndReadViewport(
            *setup.context.platform, Device(), setup.context.primaryPresentationTarget,
            *scene.runtime, *scene.lifecycle, camera, {}, {view}, nullptr, {}, nullptr, {},
            [&](frame_graph::Graph& graph) -> Result<void> {
                const auto color = scene.runtime->GetPublishedSceneColor(view.outputId);
                DUCT_ASSERT(color && color->colorDomain == render::ColorDomain::SceneLinearHdr,
                            "Isolation measures the existing scene-linear HDR output");
                auto& builder = graph.GetBuilder();
                const auto target = builder.ImportBuffer(
                    "GI isolation HDR", hdrBuffer,
                    {.sizeBytes = std::uint64_t(rowPitch) * kWallPixels,
                     .usage = rhi::BufferUsage::TransferDst,
                     .memoryUsage = rhi::MemoryUsage::GpuToCpu,
                     .initialState = rhi::ResourceState::CopyDst,
                     .importedOwnership = frame_graph::ImportedResourceOwnership::ExternalOwner,
                     .lifetime = frame_graph::FrameResourceLifetime::ImportedPersistent});
                const auto source = color->texture.resource;
                DUCT_TRY(builder.BeginPass(
                    "gi_isolation_hdr", frame_graph::PassType::Copy,
                    [&, source, target](frame_graph::ExecuteContext& context) -> Result<void> {
                        DUCT_TRY_ASSIGN(
                            auto texture,
                            context.ResolveTexture(source, frame_graph::FrameAccessIntent::Read));
                        DUCT_TRY_ASSIGN(
                            auto buffer,
                            context.ResolveBuffer(target, frame_graph::FrameAccessIntent::Write));
                        return context.commandList.CopyTextureToBuffer(texture, buffer, rowPitch);
                    },
                    {.hasSideEffects = true}));
                DUCT_TRY(builder.Read(source, rhi::ResourceState::CopySrc,
                                      frame_graph::FrameAccessStage::Transfer,
                                      frame_graph::FrameQueueIntent::Graphics));
                return builder.Write(target, rhi::ResourceState::CopyDst,
                                     frame_graph::FrameAccessStage::Transfer,
                                     frame_graph::FrameQueueIntent::Graphics);
            }));
    (void)image;
    std::vector<std::byte> bytes(std::size_t(rowPitch) * kWallPixels);
    DUCT_TRY(Device().ReadBuffer(hdrBuffer, 0, bytes));
    std::vector<float4> pixels(kWallPixels * kWallPixels);
    for (std::uint32_t y = 0; y < kWallPixels; ++y)
        for (std::uint32_t x = 0; x < kWallPixels; ++x) {
            std::array<float, 4> value;
            for (std::size_t c = 0; c < 4; ++c) {
                const auto i = y * rowPitch + x * 8 + c * 2;
                const auto bits =
                    static_cast<std::uint16_t>(std::to_integer<unsigned>(bytes[i]) |
                                               (std::to_integer<unsigned>(bytes[i + 1]) << 8));
                value[c] = math::HalfBitsToFloat(bits);
            }
            pixels[y * kWallPixels + x] = {value[0], value[1], value[2], value[3]};
        }
    return Result<std::vector<float4>>::Ok(std::move(pixels));
}

auto ForwardIrradianceIsolation::Measure(std::size_t sky) -> duct::Result<Metrics> {
    using namespace duct;
    scene.world.TryGetComponent<scene::EnvironmentComponent>(environmentEntity)
        ->environment.assetId = environments[sky];
    DUCT_TRY(bake->Request(editorRequest));
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::minutes(3);
    while (bake->Status().phase != editor::LightingBakePhase::Complete &&
           std::chrono::steady_clock::now() < deadline) {
        DUCT_TRY(bake->Poll());
        DUCT_TRY_ASSIGN(auto rendered, Draw());
        (void)rendered;
    }
    if (bake->Status().phase != editor::LightingBakePhase::Complete)
        return Result<Metrics>::Err(ErrorCode::InvalidState, "Isolation bake did not complete",
                                    ErrorSubsystem::Rendering);
    const auto gi = bake->IrradianceForFrame();
    DUCT_ASSERT(gi, "The combined bake publishes GI before its reflection result");
    DUCT_TRY_ASSIGN(
        auto resource,
        scene.resources.Get(std::get<resource::Handle<resource::IrradianceVolumeResource>>(*gi)));
    auto black = resource.get().GetDesc();
    for (std::size_t i = 0; i < black.irradiance.size(); i += 8)
        std::fill_n(black.irradiance.begin() + i, 6, std::byte{0});
    auto specular = std::make_shared<scene_renderer::RenderIrradianceVolume>();
    DUCT_TRY_ASSIGN(auto blackHandle, scene.resources.RegisterLoaded(
                                          "/isolation/black/" + std::to_string(++metricSequence),
                                          resource::IrradianceVolumeResource{std::move(black)}));
    *specular = blackHandle;
    Metrics result;
    double area = 0, cornerArea = 0, middleArea = 0;
    const auto luminance = [](float4 p) { return .2126 * p.x + .7152 * p.y + .0722 * p.z; };
    for (std::size_t face = 0; face < 6; ++face) {
        DUCT_TRY_ASSIGN(auto full, Wall(face, gi));
        DUCT_TRY_ASSIGN(auto mirror, Wall(face, specular));
        const bool vertical = face != 2 && face != 3;
        const float height = vertical ? 3.0F : 6.0F;
        const double pixelArea = 6 * height / (kWallPixels * kWallPixels);
        for (std::uint32_t y = 0; y < kWallPixels; ++y)
            for (std::uint32_t x = 0; x < kWallPixels; ++x) {
                const float u = (x + .5F) * 6 / kWallPixels - 3;
                const float v = (y + .5F) * height / kWallPixels - height * .5F;
                // The source panel is not an indirectly lit receiver.
                if (face == 2 && std::abs(u) <= .5F && std::abs(v) <= .5F)
                    continue;
                const auto index = y * kWallPixels + x;
                const double total = luminance(full[index]);
                const double spec = luminance(mirror[index]);
                const double diffuse = total - spec;
                area += pixelArea;
                result.mean += total * pixelArea;
                result.diffuseMean += diffuse * pixelArea;
                result.specularMean += spec * pixelArea;
                result.maximum = (std::max)(result.maximum, total);
                result.diffuseMaximum = (std::max)(result.diffuseMaximum, diffuse);
                result.specularMaximum = (std::max)(result.specularMaximum, spec);
                if (vertical && (std::abs(u) > 2.75F || std::abs(v) > 1.25F)) {
                    cornerArea += pixelArea;
                    result.corners += total * pixelArea;
                }
                if (vertical && std::abs(u) < 1 && std::abs(v) < .5F) {
                    middleArea += pixelArea;
                    result.middle += total * pixelArea;
                }
            }
    }
    result.mean /= area;
    result.diffuseMean /= area;
    result.specularMean /= area;
    result.corners /= cornerArea;
    result.middle /= middleArea;
    std::printf("[GI_ISOLATION] sky=%zu mean=%.9g max=%.9g corner=%.9g middle=%.9g "
                "diffuseMean=%.9g diffuseMax=%.9g specularMean=%.9g specularMax=%.9g\n",
                sky, result.mean, result.maximum, result.corners, result.middle, result.diffuseMean,
                result.diffuseMaximum, result.specularMean, result.specularMaximum);
    return Result<Metrics>::Ok(result);
}

void ForwardRayLightmaps::SetUp() {
    ForwardReflectionBake::SetUp();
    if (::testing::Test::HasFatalFailure())
        return;
    ASSERT_TRUE(scene.scene.DestroyEntity(room).IsOk());
    for (const auto entity : probeEntities)
        ASSERT_TRUE(scene.scene.DestroyEntity(entity).IsOk());
    probeEntities.clear();
    auto directory = duct::tests::TempDir::Create("ray_lightmaps");
    ASSERT_TRUE(directory.IsOk());
    fixtures.emplace(std::move(directory).Unwrap());
    ASSERT_TRUE(scene.vfs.Mount({.virtualRoot = "/ray", .physicalRoot = fixtures->Path()}).IsOk());
    RegisterMaterial(scene.resources, scene.assets, white, "/ray/white", {1, 1, 1, 1},
                     MaterialAlphaMode::Opaque);
    RegisterMaterial(scene.resources, scene.assets, black, "/ray/black", {0, 0, 0, 1},
                     MaterialAlphaMode::Opaque);
    camera.cameraPosition = {0, 0, 2};
    camera.viewMatrix = float4x4::TryLookAt({0, 0, 2}, {0, 0, 0}, {0, 1, 0}).Unwrap();
    camera.projectionMatrix = float4x4::Ortho(-1, 1, -1, 1, .05F, 10);
    camera.viewProjectionMatrix = camera.projectionMatrix * camera.viewMatrix;
    ASSERT_TRUE(scene.scene.SetLightmapBakeSettings({16.F, 64}).IsOk());
    editorRequest.quality.lightmapPairs = 8;
}

auto ForwardRayLightmaps::ReadProbe() -> duct::Result<ProbeReadback> {
    using namespace duct;
    constexpr std::uint32_t size = 32;
    ProbeReadback result;
    auto& gpu = *setup.context.gpuRuntime;
    CapturedHdrFaces pixels(gpu, size);
    scene::ComputeWorldTransforms transforms(scene.world);
    DUCT_TRY_ASSIGN(auto capture,
                    render_runtime::HdrCubeCapture::Create(
                        gpu, *scene.runtime,
                        {.world = &scene.world,
                         .sceneWorld = &scene.scene,
                         .computeWorldTransforms = &transforms},
                        std::array{float3{0, 0, 1}}, size, {"reflection-shadow-readback"}, .05F, 20,
                        {.viewsPerFrame = 6,
                         .gpuFace = [&](auto& graph, auto, auto, auto, auto face,
                                        auto source) { return pixels.Append(graph, face, source); },
                         .strictLocalShadowBudget = true}));
    rhi::TextureHandle atlas;
    for (unsigned frame = 0; frame < 24 && !capture->IsComplete(); ++frame) {
        DUCT_TRY_ASSIGN(auto offered, capture->NextViews());
        const auto shadows = offered.empty() ? nullptr : offered.front().request.reflectionShadows;
        DUCT_TRY_ASSIGN([[maybe_unused]] auto rendered,
                        RenderAndReadViewport(
                            *setup.context.platform, Device(),
                            setup.context.primaryPresentationTarget, *scene.runtime,
                            *scene.lifecycle, camera, {}, Views(), capture.get(), {}, nullptr, {},
                            [&](frame_graph::Graph& graph) -> Result<void> {
                                if (shadows && shadows->atlas.IsValid()) {
                                    if (atlas.IsValid())
                                        EXPECT_EQ(shadows->atlas, atlas);
                                    atlas = shadows->atlas;
                                }
                                for (const auto& pass : graph.GetBuilder().GetDeclarations()) {
                                    if (!pass.name.starts_with("reflection_shadow_prep/"))
                                        continue;
                                    EXPECT_TRUE(shadows && shadows->recording);
                                    if (shadows && shadows->recording) {
                                        result.shadowFaces += shadows->recording->faces;
                                        EXPECT_LE(shadows->recording->faces, 4U);
                                    }
                                    for (const auto& use : pass.uses) {
                                        result.clears += use.loadOp == rhi::LoadOp::Clear ? 1U : 0U;
                                        result.loads += use.loadOp == rhi::LoadOp::Load ? 1U : 0U;
                                    }
                                }
                                return Result<void>::Ok();
                            }));
        DUCT_TRY(capture->Poll());
    }
    if (!capture->IsComplete())
        return Result<ProbeReadback>::Err(ErrorCode::InvalidState,
                                          "Reflection did not retire six capture faces",
                                          ErrorSubsystem::Rendering);
    DUCT_TRY(capture->Shutdown());
    DUCT_TRY_ASSIGN(result.hdr, pixels.Read());
    return Result<ProbeReadback>::Ok(std::move(result));
}

auto ForwardRayLightmaps::AddMesh(std::uint64_t index, MeshResource mesh, AssetId material,
                                  float3 position, bool isStatic)
    -> duct::Result<duct::ecs::EntityHandle> {
    using namespace duct;
    const AssetId asset{0x73c2, index};
    const core::ArtifactId artifact{0x73c3, index};
    const auto name = std::to_string(index) + ".ductmesh";
    DUCT_TRY_ASSIGN(const auto bytes, resource::WriteMeshToBytes(mesh));
    DUCT_TRY(io::WriteBinaryFileAtomic(fixtures->Subpath(name), bytes));
    DUCT_TRY(scene.assets.RegisterAsset(asset, "/ray/" + name,
                                        resource::Traits<MeshResource>::GetTypeHash(), artifact));
    DUCT_TRY_ASSIGN(const auto entity, scene.scene.CreateEntityWithId({0x73c4, index}));
    DUCT_TRY(scene.scene.SetTransform(entity, {.position = position}));
    scene::MeshRenderer renderer;
    renderer.meshRef = {.assetId = asset};
    renderer.materials = {{.assetId = material}};
    renderer.mobility = isStatic ? scene::MeshMobility::Static : scene::MeshMobility::Movable;
    DUCT_TRY_ASSIGN([[maybe_unused]] const auto added,
                    scene.world.AddComponent<scene::MeshRenderer>(entity, std::move(renderer)));
    documentResources.AcquireSceneResources(scene.scene);
    return Result<ecs::EntityHandle>::Ok(entity);
}

auto ForwardRayLightmaps::AddPublishedRayMeshes(const std::filesystem::path& path,
                                                duct::scene::World& target) -> void {
    using namespace duct;
    ASSERT_TRUE(scene.vfs.Mount({.virtualRoot = "/scale", .physicalRoot = path}).IsOk());
    std::vector<std::filesystem::path> manifests;
    for (const auto& entry : std::filesystem::directory_iterator(path))
        if (entry.path().extension() == ".ductmanifest")
            manifests.push_back(entry.path());
    std::ranges::sort(manifests);
    ASSERT_FALSE(manifests.empty());
    std::uint64_t instance = 0;
    for (const auto& file : manifests) {
        const auto loaded = asset_manifest_io::LoadAndMountManifest(
            scene.vfs, scene.assets, "/scale/" + file.filename().string());
        ASSERT_TRUE(loaded.IsOk()) << FormatError(loaded.GetError());
        scene::MeshRenderer mesh;
        mesh.meshRef.assetId = loaded.Unwrap().rootMeshAssetId;
        mesh.mobility = scene::MeshMobility::Static;
        for (const auto& asset : loaded.Unwrap().assets) {
            if (asset.typeHash != resource::Traits<MaterialResource>::GetTypeHash())
                continue;
            if (mesh.materials.size() <= asset.slot)
                mesh.materials.resize(std::size_t{asset.slot} + 1);
            mesh.materials[asset.slot].assetId = asset.assetId;
        }
        const auto entity = target.CreateEntityWithId({0x6231, ++instance}).Unwrap();
        ASSERT_TRUE(target.SetName(entity, file.stem().string()).IsOk());
        ASSERT_TRUE(
            target.GetWorld().AddComponent<scene::MeshRenderer>(entity, std::move(mesh)).IsOk());
        std::printf("[RAY_SCALE_MESH] %s\n", file.stem().string().c_str());
    }
}

auto ForwardRayLightmaps::CaptureBakedViews(
    std::span<const duct::tests::rendering::IrradianceEvidenceView> views, bool froxel,
    const std::optional<std::string>& input) -> duct::Result<void> {
    using namespace duct;
    using Volume = resource::IrradianceVolumeResource;
    std::shared_ptr<const scene_renderer::RenderIrradianceVolume> volume;
    if (input) {
        DUCT_TRY_ASSIGN(const auto bytes, editor::ReadBinaryFile(*input));
        DUCT_TRY_ASSIGN(auto baked, resource::Traits<Volume>::LoadFromBytes(bytes));
        DUCT_TRY_ASSIGN(const auto handle,
                        scene.resources.RegisterLoaded("/ray/evidence.dirv", std::move(baked)));
        volume = std::make_shared<const scene_renderer::RenderIrradianceVolume>(handle);
    }
    return tests::rendering::CaptureIrradianceEvidence(
        scene.scene, camera, views, froxel, [&](const auto& view) {
            auto requests = Views();
            requests.front().camera = render_runtime::ViewExternalCamera{view};
            requests.front().extent = {384, 384};
            requests.front().irradianceVolume = volume;
            return RenderAndReadViewport(*setup.context.platform, Device(),
                                         setup.context.primaryPresentationTarget, *scene.runtime,
                                         *scene.lifecycle, view, {}, std::move(requests), nullptr,
                                         {}, volume ? nullptr : bake.get());
        });
}

auto ForwardRayLightmaps::Quad(float half) -> MeshResource {
    auto quad = MakeQuadMesh(-half, half, -half, half);
    std::vector<StaticMeshVertex> vertices(quad.GetVertices().begin(), quad.GetVertices().end());
    for (auto& vertex : vertices)
        vertex.texCoord1 = vertex.texCoord0;
    return MeshResource{std::move(vertices), {0, 1, 2, 0, 2, 3}};
}

auto ForwardRayLightmaps::Box(float3 lo, float3 hi) -> MeshResource {
    std::vector<StaticMeshVertex> vertices;
    std::vector<std::uint32_t> indices;
    ForwardIrradianceIsolation::AddSlab(vertices, indices, lo, hi);
    // The 14-texel thin-wall receiver needs more than one texel between face charts.
    for (std::uint32_t i = 0; i < vertices.size(); ++i) {
        const auto face = i / 4;
        const float x = (face % 3) / 3.F + .046F;
        const float y = (face / 3) / 2.F + .06F;
        constexpr std::array<float2, 4> corners{{{0, 0}, {.24F, 0}, {.24F, .38F}, {0, .38F}}};
        vertices[i].texCoord1 = corners[i % 4] + float2{x, y};
    }
    return MeshResource{std::move(vertices), std::move(indices)};
}

auto ForwardRayLightmaps::Sky(float level) -> duct::Result<void> {
    using namespace duct;
    constexpr AssetId asset{0x73c5, 1};
    resource::EnvironmentResourceDesc desc{.envCubemapSize = 1,
                                           .envCubemapMipLevels = 1,
                                           .irradianceSize = 1,
                                           .prefilterSize = 1,
                                           .prefilterMipLevels = 1};
    for (int face = 0; face < 6; ++face) {
        const std::array pixel{math::FloatToHalfBits(level), math::FloatToHalfBits(level),
                               math::FloatToHalfBits(level), math::FloatToHalfBits(1)};
        const auto bytes = std::as_bytes(std::span{pixel});
        desc.envCubemapPixels.insert(desc.envCubemapPixels.end(), bytes.begin(), bytes.end());
    }
    desc.irradiancePixels.resize(48);
    desc.prefilterPixels.resize(48);
    DUCT_TRY_ASSIGN(auto cube, resource::CreateEnvironmentResource(std::move(desc)));
    DUCT_TRY(scene.assets.RegisterAsset(
        asset, "/ray/sky", resource::Traits<resource::EnvironmentResource>::GetTypeHash()));
    DUCT_TRY_ASSIGN([[maybe_unused]] const auto handle,
                    scene.resources.RegisterLoaded("/ray/sky", std::move(cube)));
    DUCT_TRY_ASSIGN(const auto sky, scene.scene.CreateEntity());
    DUCT_TRY_ASSIGN([[maybe_unused]] const auto env,
                    scene.world.AddComponent<scene::EnvironmentComponent>(
                        sky, scene::EnvironmentComponent{.environment = {.assetId = asset}}));
    return Result<void>::Ok();
}

auto ForwardRayLightmaps::Bake(bool surfaceOnly, std::chrono::minutes timeout)
    -> duct::Result<void> {
    using namespace duct;
    DUCT_TRY(bake->Observe(editorRequest, false, projectAssets));
    if (surfaceOnly)
        bake->BakeLightmapsOnly();
    else
        bake->Bake();
    for (const auto start = std::chrono::steady_clock::now();
         std::chrono::steady_clock::now() - start < timeout;) {
        DUCT_TRY(projectAssets.Poll());
        DUCT_TRY(bake->Observe(editorRequest, false, projectAssets));
        if (bake->Status().phase == editor::LightingBakePhase::Failed)
            break;
        if (bake->Status().phase == editor::LightingBakePhase::Complete &&
            scene.scene.GetLightmaps() && !bake->HasWork()) {
            std::printf(
                "[LIGHTMAP_BAKE] seconds=%.3f\n",
                std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count());
            return Result<void>::Ok();
        }
        DUCT_TRY_ASSIGN([[maybe_unused]] const auto viewport, Draw());
    }
    return Result<void>::Err(ErrorCode::InvalidState,
                             "Lightmap did not publish: " + bake->Status().diagnostic,
                             ErrorSubsystem::Editor);
}

auto ForwardRayLightmaps::SampleLightmap(std::uint64_t id, float2 uv, bool l1) -> float4 {
    const auto* set = scene.scene.GetLightmaps();
    const auto& surface = set->surfaces.at({0x73c4, id});
    const auto tex = scene.resources.Get(set->atlas);
    const auto& t = tex.Unwrap().get().GetDesc();
    const auto r = surface.uvScaleBias;
    const bool tiled = surface.tilesX > 1 || surface.tilesY > 1;
    const auto innerW = t.pageWidth - (tiled ? 2 : 0);
    const auto innerH = t.pageHeight - (tiled ? 2 : 0);
    const auto x = static_cast<std::uint32_t>((uv.x * r.x + r.z) * innerW * surface.tilesX);
    const auto y = static_cast<std::uint32_t>((uv.y * r.y + r.w) * innerH * surface.tilesY);
    const auto page = surface.pageIndex + (y / innerH) * surface.tilesX + x / innerW;
    const auto localX = x % innerW + (tiled ? 1 : 0);
    const auto localY = y % innerH + (tiled ? 1 : 0);
    const auto offset =
        8ULL * (((2ULL * page + (l1 ? 1 : 0)) * t.pageHeight + localY) * t.pageWidth + localX);
    std::array<std::uint16_t, 4> half{};
    const auto read = t.planes.Read(offset, std::as_writable_bytes(std::span{half}));
    EXPECT_TRUE(read.IsOk()) << FormatError(read.GetError());
    return {duct::math::HalfBitsToFloat(half[0]), duct::math::HalfBitsToFloat(half[1]),
            duct::math::HalfBitsToFloat(half[2]), duct::math::HalfBitsToFloat(half[3])};
}

} // namespace duct::tests::rendering::forward_fixture
