#include "csm_quality_evidence.h"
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
#include "runtime-app/runtime_project_scene.h"
#include "tests/integration/rendering/bake/irradiance_product_frame.h"
#include "tests/integration/rendering/bake/irradiance_scene_evidence.h"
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

#include "forward_surface_fixture.h"

namespace duct::tests::rendering::forward_fixture {

class ForwardChunkedUploads : public ForwardMeshAttributes {
  protected:
    auto ConfigureUploadRuntime(std::uint64_t capacity) -> duct::Result<void> {
        using namespace duct;
        auto& context = setup_->context;
        DUCT_TRY_ASSIGN(auto runtime,
                        gpu_runtime::Runtime::Create(
                            {.device = context.device.get(),
                             .stagingRingCapacityBytes = capacity,
                             .budgetProvider =
                                 [this, device = context.device.get()] {
                                     const auto start = std::chrono::steady_clock::now();
                                     auto budget = device->CaptureMemoryBudget();
                                     budgetQueryUs_ = std::chrono::duration<double, std::micro>(
                                                          std::chrono::steady_clock::now() - start)
                                                          .count();
                                     return budget;
                                 },
                             .uploadStagingAllocationProbe =
                                 [this, capacity](const rhi::BufferDesc& desc) {
                                     peak_ = (std::max)(peak_, desc.size);
                                     ++allocations_;
                                     if (desc.size > capacity)
                                         return Result<void>::Err(ErrorCode::InvalidState,
                                                                  "staging exceeded test budget",
                                                                  ErrorSubsystem::Rendering);
                                     return Result<void>::Ok();
                                 }}));
        context.gpuRuntime = std::make_unique<gpu_runtime::Runtime>(std::move(runtime));
        return Result<void>::Ok();
    }

    std::uint64_t peak_ = 0, allocations_ = 0;
    double budgetQueryUs_ = 0;
};

TEST_F(ForwardChunkedUploads, OneMiBStagingReadsBackLargeBufferAndTextureByteForByte) {
    using namespace duct;
    constexpr std::uint64_t cap = 1U << 20;
    ASSERT_TRUE(ConfigureUploadRuntime(cap).IsOk());
    auto& ctx = setup_->context;
    auto& gpu = *ctx.gpuRuntime;
    auto& device = *ctx.device;
    constexpr std::size_t size = 7 * cap / 2, destination = 768;
    constexpr std::uint32_t width = 769, height = 1025;
    constexpr auto format = rhi::Format::R8G8B8A8_UNorm;
    auto buffer =
        gpu.CreateBuffer({.size = size + destination,
                          .usage = rhi::BufferUsage::TransferSrc | rhi::BufferUsage::TransferDst});
    ASSERT_TRUE(buffer.IsOk()) << FormatError(buffer.GetError());
    auto texture =
        gpu.CreateTexture({.width = width,
                           .height = height,
                           .format = format,
                           .usage = rhi::TextureUsage::Sampled | rhi::TextureUsage::TransferSrc |
                                    rhi::TextureUsage::TransferDst});
    ASSERT_TRUE(texture.IsOk()) << FormatError(texture.GetError());
    constexpr std::uint32_t tight = width * 4;
    const auto alignment =
        (std::max)(std::uint64_t{1}, device.GetFeatureProfile().limits.bufferCopyRowPitchAlignment);
    const auto pitch = static_cast<std::uint32_t>((tight + alignment - 1) / alignment * alignment);
    const auto readBytes =
        (std::max)(static_cast<std::uint64_t>(pitch) * height, std::uint64_t{size});
    const auto readback = gpu.CreateBuffer({.size = readBytes,
                                            .usage = rhi::BufferUsage::TransferDst,
                                            .memoryUsage = rhi::MemoryUsage::GpuToCpu});
    ASSERT_TRUE(readback.IsOk()) << FormatError(readback.GetError());
    std::vector<std::byte> source(size), pixels(static_cast<std::size_t>(tight) * height);
    const auto fillPattern = [](std::span<std::byte> data, unsigned seed) {
        for (std::size_t i = 0; i < data.size(); ++i)
            data[i] = static_cast<std::byte>((i ^ (i >> 9U) ^ 37U * (i >> 20U) ^ seed) & 255U);
    };
    std::vector<std::byte> received(readBytes);
    for (const bool batched : {false, true}) {
        SCOPED_TRACE(batched);
        fillPattern(source, batched ? 0x46 : 0x9a);
        fillPattern(pixels, batched ? 0xa1 : 0x17);
        const gpu_runtime::BufferUploadRequest bufferRequest{
            .dst = buffer.Unwrap(), .dstOffset = destination, .data = source};
        const gpu_runtime::TextureUploadRequest textureRequest{.dst = texture.Unwrap(),
                                                               .width = width,
                                                               .height = height,
                                                               .format = format,
                                                               .data = pixels};
        const auto before = gpu.CaptureUploadSubmissionDiagnostics();
        if (batched) {
            auto batch = gpu.BeginUploadBatch("byte exact mixed staging").Unwrap();
            ASSERT_TRUE(gpu.QueueUpload(batch, bufferRequest).IsOk());
            ASSERT_TRUE(gpu.QueueUpload(batch, textureRequest).IsOk());
            const auto submitted = gpu.SubmitUploadBatch(batch);
            ASSERT_TRUE(submitted.IsOk()) << FormatError(submitted.GetError());
            ASSERT_TRUE(gpu.ConsumeUploadBatch(batch).IsOk());
        } else {
            const auto bufferTicket = gpu.UploadBuffer(bufferRequest);
            ASSERT_TRUE(bufferTicket.IsOk()) << FormatError(bufferTicket.GetError());
            ASSERT_TRUE(gpu.ConsumeUpload(bufferTicket.Unwrap()).IsOk());
            const auto textureTicket = gpu.UploadTexture2D(textureRequest);
            ASSERT_TRUE(textureTicket.IsOk()) << FormatError(textureTicket.GetError());
            ASSERT_TRUE(gpu.ConsumeUpload(textureTicket.Unwrap()).IsOk());
        }
        const auto after = gpu.CaptureUploadSubmissionDiagnostics();
        EXPECT_GE(after.blockingSubmissionCount - before.blockingSubmissionCount, 7U);
        EXPECT_EQ(after.stagingCopyBytes - before.stagingCopyBytes,
                  size + static_cast<std::uint64_t>(pitch) * height);
        auto bufferCopy =
            device.CopyBuffer(buffer.Unwrap(), readback.Unwrap(), destination, 0, size);
        ASSERT_TRUE(bufferCopy.IsOk()) << FormatError(bufferCopy.GetError());
        ASSERT_TRUE(
            device.ReadBuffer(readback.Unwrap(), 0, std::span(received).first(size)).IsOk());
        EXPECT_TRUE(std::ranges::equal(source, std::span(received).first(size)));
        const auto textureCopy = device.CopyTextureToBuffer(
            texture.Unwrap(), readback.Unwrap(),
            {.bufferRowLength = pitch == tight ? 0U : pitch / 4, .width = width, .height = height});
        ASSERT_TRUE(textureCopy.IsOk()) << FormatError(textureCopy.GetError());
        ASSERT_TRUE(
            device
                .ReadBuffer(readback.Unwrap(), 0,
                            std::span(received).first(static_cast<std::size_t>(pitch) * height))
                .IsOk());
        for (std::size_t row = 0; row < height; ++row)
            ASSERT_TRUE(std::ranges::equal(std::span(pixels).subspan(row * tight, tight),
                                           std::span(received).subspan(row * pitch, tight)))
                << row;
    }
    EXPECT_EQ(peak_, cap);
    EXPECT_EQ(allocations_, 1U);
    const auto ring = gpu.CaptureLedgerSnapshot().stagingRing;
    EXPECT_EQ(ring.creationCount, 1U);
    EXPECT_EQ(ring.physicalBytes, cap);
    EXPECT_LE(ring.peakOccupiedBytes, cap);
    EXPECT_GE(ring.wrapCount, 2U);
    EXPECT_EQ(ring.occupiedBytes, 0U);
    ASSERT_TRUE(
        gpu_runtime::RetireAfterCompletedWork(gpu, readback.Unwrap(), "chunk readback").IsOk());
    ASSERT_TRUE(gpu_runtime::RetireAfterCompletedWork(gpu, buffer.Unwrap(), "chunk buffer").IsOk());
    ASSERT_TRUE(
        gpu_runtime::RetireAfterCompletedWork(gpu, texture.Unwrap(), "chunk texture").IsOk());
}

TEST_F(ForwardChunkedUploads, PublishedSponzaAndBistroRenderWithDefaultStagingBudget) {
    using namespace duct;
    const auto root =
        tests::rendering::detail::ReadEnvironmentVariable("DUCT_CHUNKED_UPLOAD_PROJECTS");
    ASSERT_TRUE(root.IsOk()) << FormatError(root.GetError());
    if (!root.Unwrap())
        GTEST_SKIP() << "Set DUCT_CHUNKED_UPLOAD_PROJECTS to the verification folder containing "
                        "the published projects";
    const auto cap = gpu_runtime::CreateDesc{}.stagingRingCapacityBytes;
    ASSERT_EQ(cap, 64U * 1024U * 1024U);
    ASSERT_TRUE(ConfigureUploadRuntime(cap).IsOk());
    auto& ctx = setup_->context;
    auto& gpu = *ctx.gpuRuntime;
    struct Package {
        const char* directory;
        const char* name;
    };
    constexpr char sponza[] = "NewSponza2022/Content/Sponza2022";
    constexpr char bistro[] = "Bistro/Content/Bistro";
    const std::array packages{Package{sponza, "Base"},
                              Package{sponza, "Curtains"},
                              Package{sponza, "Ivy"},
                              Package{sponza, "Trees"},
                              Package{bistro, "BistroInterior"},
                              Package{bistro, "BistroExterior_Part1"},
                              Package{bistro, "BistroExterior_Part2"},
                              Package{bistro, "BistroExterior_Part3"},
                              Package{bistro, "BistroExterior_Part4"}};
    for (const auto& package : packages) {
        SCOPED_TRACE(package.name);
        const auto loaded = [&]() -> Result<void> {
            tests::rendering::ForwardGpuScene scene;
            DUCT_TRY(scene.vfs.Mount(
                {.virtualRoot = "/published",
                 .physicalRoot = std::filesystem::path{*root.Unwrap()} / package.directory}));
            DUCT_TRY_ASSIGN(const auto manifest,
                            asset_manifest_io::LoadAndMountManifest(
                                scene.vfs, scene.assets,
                                std::string("/published/") + package.name + ".ductmanifest"));
            DUCT_TRY_ASSIGN(const auto path, scene.assets.GetPath(manifest.rootMeshAssetId));
            DUCT_TRY_ASSIGN(const auto handle, scene.resources.Load<MeshResource>(path));
            DUCT_TRY_ASSIGN(const auto loadedMesh, scene.resources.Get<MeshResource>(handle));
            const auto& mesh = loadedMesh.get();
            const auto vb = mesh.GetStaticVertexBytes().size();
            const auto ib = mesh.GetIndices().size_bytes();
            std::uint64_t textureCount = 0;
            std::vector<resource::Ref<MaterialResource>> materials;
            for (const auto& asset : manifest.assets) {
                if (asset.typeHash == resource::Traits<MaterialResource>::GetTypeHash()) {
                    DUCT_TRY(
                        scene.resources.Load<MaterialResource>(asset.vfsPath).Map([](auto) {}));
                    if (materials.size() <= asset.slot)
                        materials.resize(static_cast<std::size_t>(asset.slot) + 1U);
                    materials[asset.slot].assetId = asset.assetId;
                } else if (asset.typeHash ==
                           resource::Traits<resource::TextureResource>::GetTypeHash()) {
                    DUCT_TRY(scene.resources.Load<resource::TextureResource>(asset.vfsPath)
                                 .Map([](auto) {}));
                    ++textureCount;
                }
            }
            DUCT_TRY_ASSIGN(const auto entity, scene.scene.CreateEntity());
            DUCT_TRY_ASSIGN(auto renderer, scene.world.AddComponent<scene::MeshRenderer>(entity));
            renderer.get().meshRef.assetId = manifest.rootMeshAssetId;
            renderer.get().materials = std::move(materials);
            AddAmbientOnlyLight(scene.scene, scene.world);
            const auto options = editor::ViewportController::BuildScenePreviewCreateOptions();
            DUCT_TRY(scene.Start(ctx, DUCT_SHADER_DIR, options, kRenderOwner));
            const auto& bounds = mesh.GetBoundingBox();
            const auto center = (bounds.min + bounds.max) * .5F;
            const auto span = bounds.max - bounds.min;
            const auto scale = (std::max)({span.x, span.y, span.z, 1.F});
            scene::CameraView camera;
            camera.hasActiveCamera = true;
            camera.cameraPosition = center + float3{.22F, .15F, .25F} * scale;
            DUCT_TRY_ASSIGN(camera.viewMatrix,
                            float4x4::TryLookAt(camera.cameraPosition, center, {0, 1, 0}));
            DUCT_TRY_ASSIGN(camera.projectionMatrix,
                            float4x4::TryPerspective(1.0F, 1.F, .01F, scale * 5.F));
            camera.viewProjectionMatrix = camera.projectionMatrix * camera.viewMatrix;
            const auto before = gpu.CaptureUploadSubmissionDiagnostics();
            const auto validationBefore = ctx.device->GetValidationDiagnostics()->CaptureReport();
            render_runtime::FrameDiagnostics stats;
            DUCT_TRY_ASSIGN(
                const auto frame,
                RenderAndReadViewport(
                    *ctx.platform, *ctx.device, ctx.primaryPresentationTarget, *scene.runtime,
                    *scene.lifecycle, camera, {},
                    {{.outputId = {"published.scene"},
                      .camera = render_runtime::ViewExternalCamera{camera},
                      .extent = {128, 128},
                      .clearColor = editor::ViewportController::BuildPreviewClearColor()}},
                    nullptr, {}, nullptr, {}, [&](frame_graph::Graph&) -> Result<void> {
                        stats = scene.runtime->GetFrameDiagnostics();
                        return Result<void>::Ok();
                    }));
            const auto after = gpu.CaptureUploadSubmissionDiagnostics();
            const auto errors = ctx.device->GetValidationDiagnostics()->CaptureReport().errorCount -
                                validationBefore.errorCount;
            EXPECT_EQ(errors, 0U);
            EXPECT_GT(stats.preparedGeometryCount, 0U);
            EXPECT_GE(after.stagingCopyBytes - before.stagingCopyBytes, vb + ib);
            EXPECT_GE(after.blockingSubmissionCount - before.blockingSubmissionCount, 2U);
            EXPECT_EQ(peak_, cap);
            EXPECT_EQ(allocations_, 1U);
            EXPECT_GT(textureCount, 0U);
            EXPECT_GE(stats.residency.current.textureCount, textureCount);
            gpu.RefreshMemoryBudgetIfDue(std::chrono::steady_clock::now() +
                                         std::chrono::seconds(1));
            const auto local = gpu.GetLocalVramBudget();
            EXPECT_TRUE(local.available);
            EXPECT_GT(local.budgetBytes, 0u);
            EXPECT_GT(local.usageBytes, 0u);
            for (const auto& heap : gpu.CaptureMemoryBudgetSnapshot().heaps) {
                if (heap.domain != rhi::GpuMemoryDomain::DeviceLocal || !heap.budgetSupported)
                    continue;
                std::printf(
                    "[Local VRAM] %s adapter=%s heap=%s usage=%llu budget=%llu headroom=%llu "
                    "pressure=%u revision=%llu query_us=%.3f\n",
                    package.name, ctx.adapter->name.c_str(), heap.debugName.c_str(),
                    static_cast<unsigned long long>(heap.usageBytes),
                    static_cast<unsigned long long>(heap.budgetBytes),
                    static_cast<unsigned long long>(local.growthHeadroomBytes),
                    static_cast<unsigned int>(local.pressure),
                    static_cast<unsigned long long>(local.revision), budgetQueryUs_);
            }
            if (std::string_view(package.name) == "Base") {
                const auto stride = frame.pixels.size() / (frame.width * frame.height);
                const auto pixels = std::span(frame.pixels);
                const auto front = pixels.first(stride);
                bool varies = false;
                for (std::size_t byte = stride; byte < pixels.size(); byte += stride)
                    if (!std::ranges::equal(front, pixels.subspan(byte, stride))) {
                        varies = true;
                        break;
                    }
                EXPECT_TRUE(varies) << "Base editor viewport returned a flat clear";
            }
            std::printf(
                "[Chunked scene] %s VB=%zu IB=%zu staging=%llu submissions=%llu "
                "submit_ms=%.3f bytes=%llu loaded_textures=%llu resident_textures=%u errors=%llu\n",
                package.name, vb, ib, static_cast<unsigned long long>(peak_),
                static_cast<unsigned long long>(after.blockingSubmissionCount -
                                                before.blockingSubmissionCount),
                static_cast<double>(after.blockingSubmissionNanoseconds -
                                    before.blockingSubmissionNanoseconds) /
                    1e6,
                static_cast<unsigned long long>(after.stagingCopyBytes - before.stagingCopyBytes),
                static_cast<unsigned long long>(textureCount), stats.residency.current.textureCount,
                static_cast<unsigned long long>(errors));
            std::fflush(stdout);
            return scene.Shutdown();
        }();
        ASSERT_TRUE(loaded.IsOk()) << FormatError(loaded.GetError());
    }
}

TEST_F(ForwardMeshAttributes, GeneratedNormalTransformMatchesBakedUvLighting) {
    auto temporary = duct::tests::TempDir::Create("normal_transform_gpu");
    ASSERT_TRUE(temporary.IsOk());
    struct Transform {
        float rotation, scaleX;
    };
    for (const auto transform : {Transform{1.57079632679F, 1}, Transform{0, -1}}) {
        std::array<std::optional<ViewportReadback>, 3> images;
        for (std::size_t i = 0; i < images.size(); ++i) {
            const auto path = temporary.Unwrap().Subpath(i ? "baked.gltf" : "extension.gltf");
            ASSERT_NO_FATAL_FAILURE(duct::tests::WriteNormalTransformGltf(
                path, i != 0, i == 2 ? 0.0F : transform.rotation, i == 2 ? 1.0F : transform.scaleX,
                1));
            auto imported = duct::asset_importer::ImportMesh(path);
            ASSERT_TRUE(imported.IsOk()) << imported.GetError().Message();
            duct::resource::MaterialTextureSlots slots;
            slots.normalMap.texture.assetId = kTextureId;
            slots.normalMap.sampling = imported.Unwrap().materialSlots.front().textureSampling[1];
            std::vector<MaterialResource> materials;
            materials.emplace_back(float4{.7F, .7F, .7F, 1}, 0.0F, .8F, 1.0F, float3{0, 0, 0},
                                   slots, MaterialAlphaMode::Opaque, .5F, true);
            auto image =
                Capture(std::move(imported.Unwrap().mesh), std::move(materials),
                        duct::resource::TextureResource(
                            1, 1, duct::resource::TextureFormat::R8G8B8A8_UNorm,
                            {std::byte{230}, std::byte{128}, std::byte{200}, std::byte{255}}),
                        true);
            ASSERT_TRUE(image.IsOk()) << image.GetError().Message();
            images[i] = std::move(image).Unwrap();
        }
        // Mirrored normal points away from the light, so ambient-only is the correct result.
        // An identity-UV control proves the image pair exercises the normal basis, not a blank
        // draw.
        EXPECT_GT(ReadPixel(*images[1], 80, 40).r, 0);
        EXPECT_GT(
            std::abs(int(ReadPixel(*images[1], 80, 40).r) - int(ReadPixel(*images[2], 80, 40).r)),
            20);
        int maximumDifference = 0;
        for (std::uint32_t y = 0; y < kCaptureHeight; ++y)
            for (std::uint32_t x = 0; x < kCaptureWidth; ++x) {
                const auto actual = ReadPixel(*images[0], x, y),
                           expected = ReadPixel(*images[1], x, y);
                maximumDifference =
                    (std::max)({maximumDifference, std::abs(int(actual.r) - int(expected.r)),
                                std::abs(int(actual.g) - int(expected.g)),
                                std::abs(int(actual.b) - int(expected.b))});
            }
        EXPECT_LE(maximumDifference, 1) << transform.rotation << ',' << transform.scaleX;
    }
}

TEST_F(ForwardMeshAttributes, SlotSelectingUv1MatchesCpuCoordinates) {
    auto base = MakeQuadMesh(-0.8F, 0.8F, -0.8F, 0.8F);
    std::vector<duct::resource::StaticMeshVertex> vertices(base.GetVertices().begin(),
                                                           base.GetVertices().end());
    for (auto& vertex : vertices)
        vertex.texCoord1 = {1 - vertex.texCoord0.x, 1 - vertex.texCoord0.y};
    MeshResource mesh(std::move(vertices), {0, 1, 2, 0, 2, 3},
                      std::vector<MeshResource::SubMesh>{{0, 6, 0}});
    duct::resource::MaterialTextureSlots slots;
    slots.emissiveMap.texture.assetId = kTextureId;
    slots.emissiveMap.sampling.texCoord = 1;
    slots.emissiveMap.sampling.sampler.magFilter = duct::resource::TextureFilter::Nearest;
    slots.emissiveMap.sampling.sampler.minFilter = duct::resource::TextureMinFilter::Nearest;
    std::vector<MaterialResource> materials;
    materials.emplace_back(float4{0, 0, 0, 1}, 0.0F, 1.0F, 0.0F, float3{1, 1, 1}, slots);
    std::vector<std::byte> pixels;
    for (const auto channel : {255, 0, 0, 255, 0, 255, 0, 255, 0, 0, 255, 255, 255, 255, 255, 255})
        pixels.push_back(static_cast<std::byte>(channel));
    auto image =
        Capture(std::move(mesh), std::move(materials),
                duct::resource::TextureResource(2, 2, duct::resource::TextureFormat::R8G8B8A8_SRGB,
                                                std::move(pixels)));
    ASSERT_TRUE(image.IsOk()) << image.GetError().Message();
    for (const unsigned y : {40U, 88U}) {
        for (const unsigned x : {40U, 88U}) {
            const float u = 1 - (2 * (static_cast<float>(x) + 0.5F) / 128 - 1 + 0.8F) / 1.6F;
            const float v = 1 - (1 - 2 * (static_cast<float>(y) + 0.5F) / 128 + 0.8F) / 1.6F;
            const bool right = u >= 0.5F, bottom = v >= 0.5F;
            const auto actual = ReadPixel(image.Unwrap(), x, y);
            // Two UNorm8 steps cover half-float scene color and tonemap rounding.
            EXPECT_NEAR(actual.r, right == bottom ? AcesByte(1) : 0, 2) << x << ',' << y;
            EXPECT_NEAR(actual.g, right ? AcesByte(1) : 0, 2) << x << ',' << y;
            EXPECT_NEAR(actual.b, bottom ? AcesByte(1) : 0, 2) << x << ',' << y;
        }
    }
}

TEST_F(ForwardMeshAttributes, LinearVertexColorMultipliesBaseColorAndAlpha) {
    auto base = MakeQuadMesh(-0.8F, 0.8F, -0.8F, 0.8F);
    std::vector<duct::resource::StaticMeshVertex> vertices(base.GetVertices().begin(),
                                                           base.GetVertices().end());
    for (auto& vertex : vertices)
        vertex.color = {0.25F, 0.5F, 0.75F, 0.5F};
    MeshResource mesh(std::move(vertices), {0, 1, 2, 0, 2, 3},
                      std::vector<MeshResource::SubMesh>{{0, 6, 0}});
    std::vector<MaterialResource> materials;
    materials.emplace_back(float4{0.8F, 0.6F, 0.4F, 1}, 0.0F, 1.0F, 0.0F, float3{},
                           duct::resource::MaterialTextureSlots{}, MaterialAlphaMode::Blend);
    auto image = Capture(std::move(mesh), std::move(materials));
    ASSERT_TRUE(image.IsOk()) << image.GetError().Message();
    const auto actual = ReadPixel(image.Unwrap(), 64, 64);
    // Ambient=1, black background: HDR = baseColor * COLOR_0.rgb * COLOR_0.a.
    EXPECT_NEAR(actual.r, AcesByte(0.8F * 0.25F * 0.5F), 2);
    EXPECT_NEAR(actual.g, AcesByte(0.6F * 0.5F * 0.5F), 2);
    EXPECT_NEAR(actual.b, AcesByte(0.4F * 0.75F * 0.5F), 2);
}

TEST_F(ForwardMeshAttributes, EditorViewportRetainsDarkGradientBeforeWindowComposition) {
    auto base = MakeQuadMesh(-0.8F, 0.8F, -0.8F, 0.8F);
    std::vector<StaticMeshVertex> vertices(base.GetVertices().begin(), base.GetVertices().end());
    for (auto& vertex : vertices) {
        const auto value = vertex.position.x < 0 ? .005F : .04F;
        vertex.color = {value, value, value, 1};
    }
    MeshResource mesh(std::move(vertices), {0, 1, 2, 0, 2, 3},
                      std::vector<MeshResource::SubMesh>{{0, 6, 0}});
    std::vector<MaterialResource> materials;
    materials.emplace_back(float4{1, 1, 1, 1}, 0.0F, 1.0F, 1.0F, float3{});
    auto image = Capture(std::move(mesh), std::move(materials), std::nullopt, false, true);
    ASSERT_TRUE(image.IsOk()) << duct::FormatError(image.GetError());
    const auto& pixels = image.Unwrap();
    const bool highPrecision = pixels.format == duct::rhi::Format::R16G16B16A16_SFloat;
    std::set<float> values;
    for (std::size_t x = 16; x < 112; ++x) {
        const auto index = 64 * pixels.width + x;
        float linear;
        if (highPrecision) {
            std::uint16_t bits;
            std::memcpy(&bits, pixels.pixels.data() + index * 8, sizeof(bits));
            linear = duct::math::HalfBitsToFloat(bits);
        } else {
            linear = std::to_integer<std::uint8_t>(pixels.pixels[index * 4]) / 255.0F;
        }
        values.insert(linear);
    }
    EXPECT_GE(values.size(), 90U) << "The dark linear ramp must not collapse into 8-bit steps";
    EXPECT_TRUE(highPrecision);
    EXPECT_NEAR(*values.begin(), AcesByte(.005F + .035F * (.8F - .7421875F) / 1.6F) / 255, .0001F);
}

TEST_F(ForwardMeshAttributes, TransparentSubmeshesInOneMeshBlendFarThenNear) {
    std::vector<duct::resource::StaticMeshVertex> vertices;
    for (const float z : {0.0F, -1.0F}) {
        for (const float3 p : {float3{-0.8F, -0.8F, z}, float3{0.8F, -0.8F, z},
                               float3{0.8F, 0.8F, z}, float3{-0.8F, 0.8F, z}})
            vertices.push_back({p, {0, 0, 1}, {}, {1, 0, 0, 1}});
    }
    MeshResource mesh(std::move(vertices), {0, 1, 2, 0, 2, 3, 4, 5, 6, 4, 6, 7},
                      std::vector<MeshResource::SubMesh>{{0, 6, 0}, {6, 6, 1}});
    std::vector<MaterialResource> materials;
    for (const float3 emissive : {float3{1, 0, 0}, float3{0, 0, 1}})
        materials.emplace_back(float4{0, 0, 0, 0.5F}, 0.0F, 1.0F, 0.0F, emissive,
                               duct::resource::MaterialTextureSlots{}, MaterialAlphaMode::Blend);
    auto image = Capture(std::move(mesh), std::move(materials));
    ASSERT_TRUE(image.IsOk()) << image.GetError().Message();
    const auto actual = ReadPixel(image.Unwrap(), 64, 64);
    // Near red (alpha .5) over far blue (alpha .5), then ACES. Translation is identical.
    EXPECT_NEAR(actual.r, AcesByte(0.5F), 2);
    EXPECT_NEAR(actual.g, 0, 2);
    EXPECT_NEAR(actual.b, AcesByte(0.25F), 2);
}

TEST(ForwardMaterialNormals, Bc5ReconstructsZBeforeNormalScale) {
    using duct::resource::TextureFormat;
    using duct::resource::TextureResource;
    duct::tests::rendering::RequiredValidationDiagnosticsGuard validation;
    auto setup = duct::tests::rendering::CreateGpuWindowTestContext({
        .windowTitle = "Forward BC5 normal sampling",
        .width = 128,
        .height = 128,
        .validationPolicy = duct::rhi::ValidationPolicy::Required,
        .preferredBackend = kBackend,
        .surfaceIntent = kSurfaceIntent,
        .indexedTable = duct::rhi::IndexedTableReservation{},
    });
    ASSERT_EQ(setup.status, duct::tests::rendering::GpuWindowSetupStatus::Ready) << setup.message;
    validation.Arm(*setup.context.device, kBackend);
    std::vector<std::byte> rgba;
    for (int pixel = 0; pixel < 16; ++pixel)
        rgba.insert(rgba.end(), {std::byte{204}, std::byte{128}, std::byte{230}, std::byte{255}});
    auto blocks = duct::texture_codec::EncodeImage({4, 4, TextureFormat::R8G8B8A8_UNorm, rgba},
                                                   TextureFormat::BC5_UNorm);
    ASSERT_TRUE(blocks.IsOk()) << duct::FormatError(blocks.GetError());
    for (const float scale : {.25F, 1.5F}) {
        SCOPED_TRACE(scale);
        std::array<Rgba8, 2> colors;
        for (int compressed = 0; compressed < 2; ++compressed) {
            duct::tests::rendering::ForwardGpuScene scene;
            const AssetId meshId{0xBC501, 0}, materialId{0xBC502, 0}, textureId{0xBC503, 0};
            RegisterMesh(scene.resources, scene.assets, meshId, "/bc5/quad",
                         MakeQuadMesh(-.9F, .9F, -.9F, .9F));
            auto texture = scene.resources.RegisterLoaded<TextureResource>(
                "/bc5/normal", TextureResource(4, 4,
                                               compressed ? TextureFormat::BC5_UNorm
                                                          : TextureFormat::R8G8B8A8_UNorm,
                                               compressed ? blocks.Unwrap() : rgba));
            ASSERT_TRUE(texture.IsOk()) << duct::FormatError(texture.GetError());
            ASSERT_TRUE(scene.assets
                            .RegisterAsset(textureId, "/bc5/normal",
                                           duct::resource::Traits<TextureResource>::GetTypeHash())
                            .IsOk());
            duct::resource::MaterialTextureSlots slots;
            slots.normalMap.texture.assetId = textureId;
            auto material = scene.resources.RegisterLoaded<MaterialResource>(
                "/bc5/material", MaterialResource({.4F, .4F, .4F, 1}, 0, 1, scale, {}, slots));
            ASSERT_TRUE(material.IsOk()) << duct::FormatError(material.GetError());
            ASSERT_TRUE(scene.assets
                            .RegisterAsset(materialId, "/bc5/material",
                                           duct::resource::Traits<MaterialResource>::GetTypeHash())
                            .IsOk());
            AddRenderable(scene.scene, scene.world, meshId, materialId, 0);
            auto light = scene.scene.CreateEntity();
            ASSERT_TRUE(light.IsOk());
            duct::scene::Transform pose;
            pose.rotation = duct::math::TryFromToRotation({0, 0, -1}, {1, 0, 1}).Unwrap();
            ASSERT_TRUE(scene.scene.SetTransform(light.Unwrap(), pose).IsOk());
            auto lighting = scene.world.AddComponent<duct::scene::DirectionalLight>(light.Unwrap());
            ASSERT_TRUE(lighting.IsOk());
            lighting.Unwrap().get().intensity = 3;
            lighting.Unwrap().get().ambientStrength = 0;
            duct::render_runtime::CreateOptions options;
            options.output = duct::render_runtime::ViewportOutput::ViewportTexture;
            options.environmentPolicy = duct::render_runtime::EnvironmentPolicy::AllowNoEnvironment;
            auto started = scene.Start(setup.context, DUCT_SHADER_DIR, options, kRenderOwner);
            ASSERT_TRUE(started.IsOk()) << duct::FormatError(started.GetError());
            auto camera = MakeExternalCameraView();
            ASSERT_TRUE(camera.IsOk());
            auto image = RenderAndReadViewport(
                *setup.context.platform, *setup.context.device,
                setup.context.primaryPresentationTarget, *scene.runtime, *scene.lifecycle,
                camera.Unwrap(), {},
                {{.outputId = {"forward_transparency.viewport"},
                  .camera = duct::render_runtime::ViewExternalCamera{camera.Unwrap()},
                  .extent = {kCaptureWidth, kCaptureHeight}}});
            ASSERT_TRUE(image.IsOk()) << duct::FormatError(image.GetError());
            colors[compressed] = ReadPixel(image.Unwrap(), 64, 64);
            ASSERT_TRUE(scene.Shutdown().IsOk());
        }
        // Known (.6, ~0, .8) normal, independently stored in the RGBA reference. Two code
        // values allow its 8-bit Z quantization, not reconstruction after scaling or missing Z.
        EXPECT_GT(colors[0].r, 40);
        EXPECT_NEAR(colors[1].r, colors[0].r, 2);
        EXPECT_NEAR(colors[1].g, colors[0].g, 2);
        EXPECT_NEAR(colors[1].b, colors[0].b, 2);
    }
}

} // namespace duct::tests::rendering::forward_fixture
