#include "editor-app/app/product/editor_lighting_bake.h"
#include "editor-app/app/product/editor_lighting_bake_inputs.h"
#include "editor-app/app/render/editor_thumbnail_preview.h"
#include "editor-app/app/workbench/document/editor_scene_document.h"
#include "editor-app/app/workbench/document/editor_scene_document_controller.h"
#include "engine/application/gpu_frame_timer.h"
#include "engine/camera/camera_component.h"
#include "engine/camera/camera_system.h"
#include "engine/core/config/engine_config.h"
#include "engine/core/reflection/type_registry.h"
#include "engine/scene/scene_serializer.h"
#include "engine/ui/editor_documents/delete_entity_command.h"
#include "engine/ui/editor_documents/rename_entity_command.h"
#include "engine/ui/editor_documents/set_transform_command.h"
// Integration test: Forward transparency product path.
//
// Builds a small deterministic ECS scene and renders it through:
// Instance -> ForwardPipeline -> FrameGraph -> RHI.
// The test reads back the product ViewportTexture output and verifies sorted
// alpha blending plus read-only depth behavior. It is not a command-list-only
// smoke test and does not inspect screenshots manually.

#include "editor-app/app/product/interaction/editor_scene_edit_coordinator.h"
#include "editor-app/app/product/interaction/editor_scene_interaction_session.h"
#include "editor-app/app/product/interaction/editor_selection_controller.h"
#include "editor-app/app/workbench/document/editor_document_controller.h"
#include "editor-app/app/workbench/document/editor_scene_binding.h"
#include "editor-app/app/workbench/document/editor_scene_file_io.h"
#include "editor-app/app/workbench/viewport/editor_viewport_controller.h"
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
#include "engine/rendering/render_runtime/irradiance_bake_gpu_volume.h"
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
#include "engine/resource/resource_registry.h"
#include "engine/resource/resource_traits.h"
#include "engine/resource/resource_types/environment_resource.h"
#include "engine/resource/resource_types/lightmap_resource.h"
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
#include "engine/scene/scene_world.h"
#include "engine/scene/systems/compute_world_transforms.h"
#include "engine/ui/editor_framework/edit_context.h"
#include "engine/ui/editor_framework/editor_document_registry.h"
#include "engine/ui/editor_framework/editor_project_session.h"
#include "runtime-app/runtime_project_scene.h"
#include "tests/shared/irradiance_volume_fixture.h"
#include "tests/shared/normal_transform_gltf.h"
#include "tests/shared/reflection_probe_fixture.h"
#include "tests/shared/rendering/forward_gpu_scene.h"
#include "tests/shared/rendering/gpu_failure_evidence.h"
#include "tests/shared/rendering/gpu_test_helpers.h"
#include "tests/shared/rendering/presentation_clear_frame.h"
#include "tests/shared/rendering/required_validation_diagnostics_guard.h"
#if defined(DUCT_FORWARD_PIPELINE_TEST_BACKEND_D3D12)
#define DUCT_RESOURCE_TEST_D3D12
#endif
#include "tests/shared/rendering/rhi_resource_test_context.h"
#include "tests/shared/temp_dir.h"
#include "tools/asset_importer/mesh_import.h"
#include "tools/asset_manifest_io/asset_manifest_json.h"
#include "tools/texture_codec/texture_codec.h"
#include <cstdlib>

#include <gtest/gtest.h>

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

namespace {

using duct::ErrorCode;
using duct::core::AssetId;
using duct::math::float3;
using duct::math::float4;
using duct::math::float4x4;
using duct::resource::MaterialAlphaMode;
using duct::resource::MaterialResource;
using duct::resource::MeshResource;
using duct::resource::StaticMeshVertex;

constexpr std::uint32_t kCaptureWidth = 128;
constexpr std::uint32_t kCaptureHeight = 128;
constexpr std::size_t kBytesPerPixel = 4;
constexpr duct::render::OwnerThreadToken kRenderOwner{11};

// Residency records touched by the last extracted frame must stay below the minimum eviction age
// without being evicted, then become eligible once the frame-only ticks pass that age.
constexpr std::uint64_t kBelowAgeGateTicks = duct::render_residency::kMinimumEvictionAgeFrames - 1;
constexpr std::uint64_t kPressureAgeGateTicks = 20;

struct LogScope {
    ~LogScope() {
        if (active) {
            (void)duct::log::Shutdown();
        }
    }

    bool active = false;
};

#if defined(DUCT_FORWARD_PIPELINE_TEST_BACKEND_D3D12)
constexpr auto kBackend = duct::rhi::Backend::D3D12;
constexpr auto kSurfaceIntent = duct::platform::WindowSurfaceIntent::NativeHandleOnly;
#else
constexpr auto kBackend = duct::rhi::Backend::Vulkan;
constexpr auto kSurfaceIntent = duct::platform::WindowSurfaceIntent::VulkanSurface;
#endif

auto AcesByte(float value) -> float {
    return 255 *
           std::clamp((value * (2.51F * value + 0.03F)) / (value * (2.43F * value + 0.59F) + 0.14F),
                      0.0F, 1.0F);
}

struct Rgba8 {
    std::uint8_t r = 0;
    std::uint8_t g = 0;
    std::uint8_t b = 0;
    std::uint8_t a = 0;
};

struct ViewportReadback {
    std::uint32_t width = 0;
    std::uint32_t height = 0;
    std::vector<std::byte> pixels;
    duct::rhi::Format format = duct::rhi::Format::R8G8B8A8_UNorm;
};

struct ForwardTransparencyRuntimeFrame {
    duct::render::FrameLifecycle* lifecycle = nullptr;
    duct::render::FrameToken token;
    duct::render::FrameSerial serial;
    duct::render::FrameSnapshot snapshot;
    duct::render::FrameContext frameContext;
};

[[nodiscard]] auto MakeViewportOutputSet() -> duct::render::OutputSetDesc {
    duct::render::OutputSetDesc outputSet;
    outputSet.outputs.push_back(duct::render::OutputDesc{
        .outputId = duct::render::OutputId{"forward_transparency.viewport"},
        .kind = duct::render::OutputKind::ViewportTexture,
        .format = duct::rhi::Format::R8G8B8A8_UNorm,
        .extent = duct::render::Extent2D{.width = kCaptureWidth, .height = kCaptureHeight},
        .extentPolicy = duct::render::ViewportExtentPolicy::SameFrameLayoutResolved,
    });
    return outputSet;
}

[[nodiscard]] auto
BeginRuntimeFrame(duct::render::FrameLifecycle& lifecycle,
                  duct::render::OutputSetDesc outputSet = MakeViewportOutputSet())
    -> duct::Result<ForwardTransparencyRuntimeFrame> {
    auto tokenResult = lifecycle.BeginFrame(duct::render::FrameBeginDesc{
        .kind = duct::render::FrameKind::Scene,
        .ownerToken = kRenderOwner,
        .outputSet = outputSet,
    });
    if (tokenResult.IsErr()) {
        return duct::PropagateError(std::move(tokenResult).TakeError(),
                                    "RenderFrameLifecycle::BeginFrame");
    }
    auto token = std::move(tokenResult).Unwrap();
    auto serialResult = token.GetFrameSerial();
    if (serialResult.IsErr()) {
        return duct::PropagateError(std::move(serialResult).TakeError(),
                                    "FrameToken::GetFrameSerial");
    }
    auto snapshotResult = duct::render::CreateFrameSnapshot(
        duct::render::FrameKind::Scene, serialResult.Unwrap(), outputSet, 0.0, 0.0);
    if (snapshotResult.IsErr()) {
        return duct::PropagateError(std::move(snapshotResult).TakeError(),
                                    "CreateRenderFrameSnapshot");
    }

    return duct::Result<ForwardTransparencyRuntimeFrame>::Ok(ForwardTransparencyRuntimeFrame{
        .lifecycle = &lifecycle,
        .token = std::move(token),
        .serial = serialResult.Unwrap(),
        .snapshot = std::move(snapshotResult).Unwrap(),
        .frameContext = {},
    });
}

// Advances one product frame through the runtime without extraction: the pipeline ticks its
// residency clock, but no record is requested or touched, so last-use ages while nothing new is
// uploaded. The lifecycle frame is released with the unsubmitted-frame contract because no GPU
// work is produced.
[[nodiscard]] auto RunEmptyRuntimeFrame(duct::render::FrameLifecycle& lifecycle,
                                        duct::render_runtime::Instance& runtime)
    -> duct::Result<void> {
    auto frameResult = BeginRuntimeFrame(lifecycle);
    if (frameResult.IsErr()) {
        return duct::Result<void>::Err(std::move(frameResult).TakeError());
    }
    auto frame = std::move(frameResult).Unwrap();

    auto runtimeBegin = runtime.BeginFrame(frame.snapshot, frame.token);
    if (runtimeBegin.IsErr()) {
        (void)frame.lifecycle->Abort(frame.token, duct::render::FrameAbortReason::ValidationFailed);
        (void)frame.lifecycle->RetireFrame(frame.serial);
        (void)frame.lifecycle->CancelUnsubmittedFrame(frame.serial);
        return duct::Result<void>::Err(std::move(runtimeBegin).TakeError());
    }
    auto runtimeEnd = runtime.EndFrame(frame.serial, false);
    auto abort =
        frame.lifecycle->Abort(frame.token, duct::render::FrameAbortReason::ValidationFailed);
    auto retire = frame.lifecycle->RetireFrame(frame.serial);
    auto cancel = frame.lifecycle->CancelUnsubmittedFrame(frame.serial);
    if (runtimeEnd.IsErr()) {
        return duct::Result<void>::Err(std::move(runtimeEnd).TakeError());
    }
    if (abort.IsErr()) {
        return duct::Result<void>::Err(std::move(abort).TakeError());
    }
    if (retire.IsErr()) {
        return duct::Result<void>::Err(std::move(retire).TakeError());
    }
    return cancel;
}

[[nodiscard]] auto MakeQuadMesh(float left, float right, float bottom, float top,
                                float3 normal = {0, 0, 1}) -> MeshResource {
    std::vector<StaticMeshVertex> vertices = {
        {{left, bottom, 0.0f}, normal, {0.0f, 0.0f}, {1.0f, 0.0f, 0.0f, 1.0f}},
        {{right, bottom, 0.0f}, normal, {1.0f, 0.0f}, {1.0f, 0.0f, 0.0f, 1.0f}},
        {{right, top, 0.0f}, normal, {1.0f, 1.0f}, {1.0f, 0.0f, 0.0f, 1.0f}},
        {{left, top, 0.0f}, normal, {0.0f, 1.0f}, {1.0f, 0.0f, 0.0f, 1.0f}},
    };
    std::vector<std::uint32_t> indices = {0, 1, 2, 0, 2, 3};
    std::vector<MeshResource::SubMesh> subMeshes = {{0, 6, 0}};
    return MeshResource(std::move(vertices), std::move(indices), std::move(subMeshes));
}

void RegisterMesh(duct::resource::Registry& resources, duct::resource::AssetRegistry& assets,
                  AssetId assetId, const char* path, MeshResource mesh) {
    auto resourceResult = resources.RegisterLoaded<MeshResource>(path, std::move(mesh));
    ASSERT_TRUE(resourceResult.IsOk()) << resourceResult.GetError().Message();
    auto assetResult =
        assets.RegisterAsset(assetId, path, duct::resource::Traits<MeshResource>::GetTypeHash());
    ASSERT_TRUE(assetResult.IsOk()) << assetResult.GetError().Message();
}

void RegisterMaterial(duct::resource::Registry& resources, duct::resource::AssetRegistry& assets,
                      AssetId assetId, const char* path, float4 baseColor,
                      MaterialAlphaMode alphaMode, bool doubleSided = false) {
    MaterialResource material(baseColor, 0.0f, 1.0f, 1.0f, float3{0.0f, 0.0f, 0.0f},
                              duct::resource::MaterialTextureSlots{}, alphaMode, 0.5f, doubleSided);
    auto resourceResult = resources.RegisterLoaded<MaterialResource>(path, std::move(material));
    ASSERT_TRUE(resourceResult.IsOk()) << resourceResult.GetError().Message();
    auto assetResult = assets.RegisterAsset(
        assetId, path, duct::resource::Traits<MaterialResource>::GetTypeHash());
    ASSERT_TRUE(assetResult.IsOk()) << assetResult.GetError().Message();
}

void AddRenderable(duct::scene::World& sceneWorld, duct::ecs::World& world, AssetId meshAssetId,
                   AssetId materialAssetId, float z,
                   duct::render::ObjectMaskRequest* selection = nullptr) {
    auto entityResult = sceneWorld.CreateEntity();
    ASSERT_TRUE(entityResult.IsOk()) << entityResult.GetError().Message();
    const auto entity = entityResult.Unwrap();

    duct::scene::Transform transform;
    transform.position = float3{0.0f, 0.0f, z};
    auto transformResult = sceneWorld.SetTransform(entity, transform);
    ASSERT_TRUE(transformResult.IsOk()) << transformResult.GetError().Message();

    auto& meshRenderer = world.AddComponent<duct::scene::MeshRenderer>(entity).Unwrap().get();
    meshRenderer.meshRef.assetId = meshAssetId;
    meshRenderer.materials = {duct::resource::Ref<duct::resource::MaterialResource>{}};
    meshRenderer.materials.back().assetId = materialAssetId;
    meshRenderer.visible = true;
    if (selection != nullptr) {
        ASSERT_TRUE(sceneWorld.GetSceneId(entity).has_value());
        selection->selectedSceneEntityIds.push_back(*sceneWorld.GetSceneId(entity));
    }
}

void AddAmbientOnlyLight(duct::scene::World& sceneWorld, duct::ecs::World& world) {
    auto entityResult = sceneWorld.CreateEntity();
    ASSERT_TRUE(entityResult.IsOk()) << entityResult.GetError().Message();
    auto& light =
        world.AddComponent<duct::scene::DirectionalLight>(entityResult.Unwrap()).Unwrap().get();
    duct::scene::Transform lightPose;
    lightPose.rotation = duct::math::TryFromToRotation({0, 0, -1}, {0, 0, 1}).Unwrap();
    ASSERT_TRUE(sceneWorld.SetTransform(entityResult.Unwrap(), lightPose).IsOk());
    light.color = float3{1.0f, 1.0f, 1.0f};
    light.intensity = 0.0f;
    light.ambientStrength = 1.0f;
}

[[nodiscard]] auto MakeExternalCameraView() -> duct::Result<duct::scene::CameraView> {
    auto view = float4x4::TryLookAt(float3{0.0f, 0.0f, 5.0f}, float3{0.0f, 0.0f, 0.0f},
                                    float3{0.0f, 1.0f, 0.0f});
    if (view.IsErr()) {
        return duct::Result<duct::scene::CameraView>::Err(std::move(view).TakeError());
    }

    duct::scene::CameraView camera;
    camera.hasActiveCamera = true;
    camera.viewMatrix = view.Unwrap();
    camera.projectionMatrix = float4x4::Ortho(-1.0f, 1.0f, -1.0f, 1.0f, 0.1f, 20.0f);
    camera.viewProjectionMatrix = camera.projectionMatrix * camera.viewMatrix;
    camera.cameraPosition = float3{0.0f, 0.0f, 5.0f};
    return duct::Result<duct::scene::CameraView>::Ok(camera);
}

auto FindPass(const duct::frame_graph::CompilePlan& plan, std::string_view name)
    -> const duct::frame_graph::PassRecord* {
    for (const auto& pass : plan.passes) {
        if (pass.name == name) {
            return &pass;
        }
    }
    return nullptr;
}

auto FindResource(const duct::frame_graph::CompilePlan& plan, std::string_view name)
    -> const duct::frame_graph::ResourceRecord* {
    for (const auto& resource : plan.resources) {
        if (resource.name == name) {
            return &resource;
        }
    }
    return nullptr;
}

[[nodiscard]] auto ValidateTransparencyCompilePlan(const duct::frame_graph::CompilePlan& plan)
    -> duct::Result<void> {
    const auto* sceneColor = FindPass(plan, "scene_color/forward_transparency.viewport");
    if (sceneColor == nullptr) {
        return duct::Result<void>::Err(ErrorCode::InvalidData,
                                       "Forward transparency plan missing scene_color pass",
                                       duct::ErrorSubsystem::Rendering);
    }
    const auto* transparent = FindPass(plan, "scene_transparent/forward_transparency.viewport");
    if (transparent == nullptr) {
        return duct::Result<void>::Err(ErrorCode::InvalidData,
                                       "Forward transparency plan missing scene_transparent pass",
                                       duct::ErrorSubsystem::Rendering);
    }
    const auto* tonemap = FindPass(plan, "tonemap/forward_transparency.viewport");
    if (tonemap == nullptr) {
        return duct::Result<void>::Err(ErrorCode::InvalidData,
                                       "Forward transparency plan missing tonemap pass",
                                       duct::ErrorSubsystem::Rendering);
    }
    const auto* sceneColorResource = FindResource(plan, "SceneColor");
    const auto* sceneDepthResource = FindResource(plan, "SceneDepth");
    if (sceneColorResource == nullptr || sceneDepthResource == nullptr ||
        sceneColorResource->lifetime != duct::frame_graph::FrameResourceLifetime::Transient ||
        sceneDepthResource->lifetime != duct::frame_graph::FrameResourceLifetime::Transient ||
        sceneColorResource->texture.IsValid() || sceneDepthResource->texture.IsValid()) {
        return duct::Result<void>::Err(
            ErrorCode::InvalidData,
            "Forward transparency plan must declare SceneColor and SceneDepth as transients",
            duct::ErrorSubsystem::Rendering);
    }
    if (plan.aliasPlan.allocations.empty()) {
        return duct::Result<void>::Err(
            ErrorCode::InvalidData, "Forward transparency plan produced no transient allocations",
            duct::ErrorSubsystem::Rendering);
    }

    const auto sceneColorDepth = duct::frame_graph::GetDepthAttachments(*sceneColor);
    if (sceneColorDepth.empty() ||
        sceneColorDepth[0].kind != duct::frame_graph::UseKind::DepthAttachment ||
        sceneColorDepth[0].state != duct::rhi::ResourceState::DepthWrite) {
        return duct::Result<void>::Err(
            ErrorCode::InvalidData,
            "scene_color must own the depth-writing opaque/alpha-test attachment",
            duct::ErrorSubsystem::Rendering);
    }

    const auto transparentDepth = duct::frame_graph::GetDepthAttachments(*transparent);
    if (transparentDepth.empty() ||
        transparentDepth[0].kind != duct::frame_graph::UseKind::DepthReadAttachment ||
        transparentDepth[0].state != duct::rhi::ResourceState::DepthRead ||
        transparentDepth[0].intent != duct::frame_graph::FrameAccessIntent::Read ||
        transparentDepth[0].loadOp != duct::rhi::LoadOp::Load ||
        transparentDepth[0].storeOp != duct::rhi::StoreOp::None) {
        return duct::Result<void>::Err(
            ErrorCode::InvalidData,
            "scene_transparent must bind scene depth as read-only DepthReadAttachment",
            duct::ErrorSubsystem::Rendering);
    }
    return duct::Result<void>::Ok();
}

[[nodiscard]] auto
ReadViewportColor(duct::rhi::Device& device, duct::render_runtime::Instance& runtime,
                  const duct::render::OutputId& outputId = {"forward_transparency.viewport"})
    -> duct::Result<ViewportReadback> {
    const auto output = runtime.GetPersistentOutput(outputId);
    if (!output.has_value() || !output->texture.IsValid() || output->extent.width == 0 ||
        output->extent.height == 0) {
        return duct::Result<ViewportReadback>::Err(ErrorCode::InvalidData,
                                                   "ViewportColor output is invalid",
                                                   duct::ErrorSubsystem::Rendering);
    }
    const auto fp16 = output->format == duct::rhi::Format::R16G16B16A16_SFloat;
    if (!fp16 && output->format != duct::rhi::Format::R8G8B8A8_UNorm) {
        return duct::Result<ViewportReadback>::Err(ErrorCode::InvalidData,
                                                   "Unexpected ViewportColor readback format",
                                                   duct::ErrorSubsystem::Rendering);
    }
    const auto bytesPerPixel = fp16 ? 2 * kBytesPerPixel : kBytesPerPixel;
    const auto viewport = output->texture;
    const auto width = output->extent.width;
    const auto height = output->extent.height;
    const auto rowBytes = static_cast<std::uint64_t>(width) * bytesPerPixel;
    const auto alignment =
        std::max<std::uint64_t>(1, device.GetFeatureProfile().limits.bufferCopyRowPitchAlignment);
    const auto rowPitch = (rowBytes + alignment - 1) / alignment * alignment;

    duct::rhi::BufferDesc readbackDesc;
    readbackDesc.size = rowPitch * height;
    readbackDesc.usage = duct::rhi::BufferUsage::TransferDst;
    readbackDesc.memoryUsage = duct::rhi::MemoryUsage::GpuToCpu;
    readbackDesc.debugName = "forward_transparency_viewport_readback";
    auto readbackBufferResult = device.CreateBuffer(readbackDesc);
    if (readbackBufferResult.IsErr()) {
        return duct::PropagateError(std::move(readbackBufferResult).TakeError(),
                                    "CreateBuffer(readback)");
    }
    const auto readbackBuffer = readbackBufferResult.Unwrap();

    auto fail = [&](ErrorCode code, std::string message) -> duct::Result<ViewportReadback> {
        device.DestroyBuffer(readbackBuffer);
        return duct::Result<ViewportReadback>::Err(code, std::move(message),
                                                   duct::ErrorSubsystem::Rendering);
    };

    duct::rhi::BufferTextureCopyRegion region;
    region.width = width;
    region.height = height;
    region.depth = 1;
    region.bufferRowLength = static_cast<std::uint32_t>(rowPitch / bytesPerPixel);
    auto copy = device.CopyTextureToBuffer(viewport, readbackBuffer, region);
    if (copy.IsErr()) {
        return fail(copy.GetError().Code(), "CopyTextureToBuffer(ViewportColor): " +
                                                std::string(copy.GetError().Message()));
    }

    ViewportReadback image;
    image.width = width;
    image.height = height;
    image.format = output->format;
    image.pixels.assign(static_cast<std::size_t>(readbackDesc.size), std::byte{0});
    auto read = device.ReadBuffer(readbackBuffer, 0, std::span<std::byte>(image.pixels));
    if (read.IsErr()) {
        return fail(read.GetError().Code(),
                    "ReadBuffer(ViewportColor): " + std::string(read.GetError().Message()));
    }
    device.DestroyBuffer(readbackBuffer);
    if (rowPitch != rowBytes) {
        for (std::uint32_t row = 1; row < height; ++row)
            std::copy_n(image.pixels.data() + row * rowPitch, rowBytes,
                        image.pixels.data() + row * rowBytes);
        image.pixels.resize(static_cast<std::size_t>(rowBytes * height));
    }
    return duct::Result<ViewportReadback>::Ok(std::move(image));
}

[[nodiscard]] auto RenderAndReadViewport(
    duct::platform::Platform& platform, duct::rhi::Device& device,
    duct::rhi::PresentationTargetHandle primaryTarget, duct::render_runtime::Instance& runtime,
    duct::render::FrameLifecycle& lifecycle, const duct::scene::CameraView& cameraView,
    const duct::render::ObjectMaskRequest& selection = {},
    std::vector<duct::render_runtime::ViewRequest> views = {},
    duct::render_runtime::HdrCubeCapture* capture = nullptr,
    const std::function<void()>& afterCaptureSubmit = {},
    duct::editor::LightingBake* bake = nullptr, const std::function<void()>& beforeSubmission = {},
    const std::function<duct::Result<void>(duct::frame_graph::Graph&)>& appendReadback = {},
    float deltaSeconds = 0.0F, duct::app::GpuFrameTimer* timer = nullptr,
    const std::function<void(const duct::frame_graph::Physicalization&,
                             duct::rhi::FrameResourceContext)>& inspectPhysicalization = {})
    -> duct::Result<ViewportReadback> {
    (void)platform.PollEvents();

    const bool validateTransparency = views.empty();
    if (views.empty()) {
        views.push_back({
            .outputId = {"forward_transparency.viewport"},
            .frameKind = duct::render::FrameKind::Scene,
            .camera = duct::render_runtime::ViewExternalCamera{.view = cameraView},
            .extent = {.width = kCaptureWidth, .height = kCaptureHeight},
            .clearColor = duct::rhi::ClearColor{},
            .environmentFallback = std::nullopt,
            .objectMask = selection,
        });
    }
    duct::editor::LightingPreview offered;
    if (bake) {
        DUCT_TRY_ASSIGN(offered, bake->PreviewForFrame());
        for (auto& view : views) {
            view.reflectionPreview = offered;
            view.irradianceVolume = bake->IrradianceForFrame();
        }
        capture = bake->Capture();
    }
    if (capture) {
        DUCT_TRY_ASSIGN(auto next, capture->NextViews());
        for (const auto& view : next)
            views.push_back(view.request);
    }
    auto outputSet = MakeViewportOutputSet();
    const auto prototype = outputSet.outputs.front();
    outputSet.outputs.clear();
    for (const auto& view : views) {
        auto output = prototype;
        output.outputId = view.outputId;
        output.extent = view.extent;
        if (view.captureReflectionRadiance) {
            output.kind = duct::render::OutputKind::Capture;
            output.format = duct::rhi::Format::B8G8R8A8_UNorm;
        }
        outputSet.outputs.push_back(std::move(output));
    }
    const auto readbackOutput = views.front().outputId;
    auto frameResult = BeginRuntimeFrame(lifecycle, std::move(outputSet));
    if (frameResult.IsErr()) {
        return duct::Result<ViewportReadback>::Err(std::move(frameResult).TakeError());
    }
    auto frame = std::move(frameResult).Unwrap();
    bool runtimeFrameBegun = false;
    auto abortCpuFrame = [&runtime, &frame, &runtimeFrameBegun, capture, bake,
                          &offered](ErrorCode code,
                                    std::string message) -> duct::Result<ViewportReadback> {
        if (bake || capture) {
            auto aborted =
                bake ? bake->FinishFrame({}, std::nullopt) : capture->FinishFrame(std::nullopt);
            if (aborted.IsErr())
                return duct::Result<ViewportReadback>::Err(std::move(aborted).TakeError());
        }
        if (bake && bake->CanSubmitPreview(offered))
            bake->Fail(duct::Error{code, message, duct::ErrorSubsystem::Rendering});
        duct::Error error{code, std::move(message), duct::ErrorSubsystem::Rendering};
        const auto record = [&](duct::Result<void> cleanup) {
            if (cleanup.IsErr()) {
                error = std::move(error).WithRelated(std::move(cleanup).TakeError());
                return false;
            }
            return true;
        };
        if (runtimeFrameBegun) {
            record(runtime.EndFrame(frame.serial, false));
            runtimeFrameBegun = false;
        }
        const bool prepared =
            frame.lifecycle->State() == duct::render::FrameLifecycleState::SubmissionPrepared;
        if ((prepared || record(frame.lifecycle->Abort(
                             frame.token, duct::render::FrameAbortReason::ValidationFailed))) &&
            record(frame.lifecycle->RetireFrame(frame.serial)))
            record(frame.lifecycle->CancelUnsubmittedFrame(frame.serial));
        return duct::Result<ViewportReadback>::Err(std::move(error));
    };

    auto runtimeBegin = runtime.BeginFrame(frame.snapshot, frame.token);
    if (runtimeBegin.IsErr()) {
        return abortCpuFrame(runtimeBegin.GetError().Code(),
                             "RenderRuntimeInstance::BeginFrame: " +
                                 std::string(runtimeBegin.GetError().Message()));
    }
    runtimeFrameBegun = true;
    auto extract =
        runtime.Extract(frame.snapshot, frame.frameContext, std::move(views), deltaSeconds);
    if (extract.IsErr()) {
        return abortCpuFrame(extract.GetError().Code(),
                             "RenderRuntimeInstance::Extract: " +
                                 std::string(extract.GetError().Message()));
    }

    auto rollbackToken = device.IssueCompletedRetirementToken(
        duct::rhi::GpuQueueClass::Graphics, "forward_transparency_physicalization_rollback");
    if (rollbackToken.IsErr()) {
        return abortCpuFrame(rollbackToken.GetError().Code(),
                             "IssueAlreadyCompletedGpuRetirementToken: " +
                                 std::string(rollbackToken.GetError().Message()));
    }

    auto beginRhi = duct::tests::rendering::BeginPresentationFrame(device, primaryTarget);
    if (beginRhi.IsErr()) {
        return abortCpuFrame(beginRhi.GetError().Code(),
                             "BeginPresentationFrame: " +
                                 std::string(beginRhi.GetError().Message()));
    }
    auto active = std::move(beginRhi).Unwrap();

    std::optional<duct::frame_graph::Physicalization> physicalization;
    auto abortFrame = [&device, &active, &abortCpuFrame, &runtime, &rollbackToken,
                       &physicalization](ErrorCode code,
                                         std::string message) -> duct::Result<ViewportReadback> {
        (void)device.AbortPresentationBatch(std::move(active.batch));
        if (physicalization.has_value() && !physicalization->IsEmpty()) {
            auto abortPhysicalized =
                runtime.AbortPhysicalizedFrame(active.frame, rollbackToken.Unwrap());
            physicalization.reset();
            if (abortPhysicalized.IsErr()) {
                message += "; AbortPhysicalizedFrame: " +
                           std::string(abortPhysicalized.GetError().Message());
            }
        }
        return abortCpuFrame(code, std::move(message));
    };
    auto commandListResult = device.BeginCommandList();
    if (commandListResult.IsErr()) {
        return abortFrame(commandListResult.GetError().Code(),
                          "BeginCommandList: " +
                              std::string(commandListResult.GetError().Message()));
    }
    auto* commandList = commandListResult.Unwrap();
    auto commandBegin = commandList->Begin();
    if (commandBegin.IsErr()) {
        return abortFrame(commandBegin.GetError().Code(),
                          "RHICommandList::Begin: " +
                              std::string(commandBegin.GetError().Message()));
    }

    auto acquire = frame.lifecycle->AcquireOutputs(frame.token);
    if (acquire.IsErr()) {
        return abortFrame(acquire.GetError().Code(), "RenderFrameLifecycle::AcquireOutputs: " +
                                                         std::string(acquire.GetError().Message()));
    }
    auto graphBegin = frame.lifecycle->BeginGraphBuild(frame.token);
    if (graphBegin.IsErr()) {
        return abortFrame(graphBegin.GetError().Code(),
                          "RenderFrameLifecycle::BeginGraphBuild: " +
                              std::string(graphBegin.GetError().Message()));
    }

    duct::frame_graph::Graph graph;
    duct::render_runtime::FrameGraphContext graphContext{
        .frameGraph = graph,
        .frameResource = active.frame,
        .acquiredPresentationTargets = active.acquired,
        .unavailablePresentationTargets = active.unavailable,
        .failedPresentationTargets = active.failed,
    };
    auto buildGraph = runtime.BuildFrameGraph(frame.snapshot, frame.frameContext, graphContext);
    if (buildGraph.IsErr()) {
        return abortFrame(buildGraph.GetError().Code(),
                          "RenderRuntimeInstance::BuildFrameGraph: " +
                              std::string(buildGraph.GetError().Message()));
    }

    if (active.acquired.size() != 1U) {
        return abortFrame(ErrorCode::InvalidState,
                          "Forward transparency test requires one acquired presentation target");
    }
    const auto acquired = active.acquired.front();
    auto presentationResource = graph.GetBuilder().ImportPresentationTarget(
        "forward_transparency.primary_presentation_target", acquired.target, acquired.info,
        active.frame);
    if (presentationResource.IsErr()) {
        return abortFrame(presentationResource.GetError().Code(),
                          "Builder::ImportPresentationTarget: " +
                              std::string(presentationResource.GetError().Message()));
    }
    const auto backbuffer = presentationResource.Unwrap();
    auto presentationPass = graph.GetBuilder().BeginPass(
        "forward_transparency.presentation", duct::frame_graph::PassType::Graphics,
        [backbuffer, acquiredInfo = acquired.info](
            duct::frame_graph::ExecuteContext& context) -> duct::Result<void> {
            auto target = context.ResolvePresentationTarget(
                backbuffer, duct::frame_graph::FrameAccessIntent::Write);
            if (target.IsErr()) {
                return duct::PropagateError(std::move(target).TakeError(),
                                            "ResolvePresentationTarget");
            }

            duct::rhi::RenderingInfo renderingInfo{};
            renderingInfo.colorAttachment.target.kind =
                duct::rhi::RenderingAttachmentTargetKind::PresentationTarget;
            renderingInfo.colorAttachment.target.presentationTarget = target.Unwrap();
            renderingInfo.colorAttachment.format = acquiredInfo.colorFormat;
            renderingInfo.colorAttachment.clearColor = {0.0F, 0.0F, 0.0F, 1.0F};
            renderingInfo.colorAttachment.loadOp = duct::rhi::LoadOp::Clear;
            renderingInfo.colorAttachment.storeOp = duct::rhi::StoreOp::Store;
            renderingInfo.colorAttachment.finalState = duct::rhi::ResourceState::Present;
            renderingInfo.renderWidth = acquiredInfo.width;
            renderingInfo.renderHeight = acquiredInfo.height;
            renderingInfo.transitionPolicy = duct::rhi::RenderingTransitionPolicy::External;

            auto begin = context.commandList.BeginRendering(renderingInfo);
            if (begin.IsErr()) {
                return begin;
            }
            return context.commandList.EndRendering();
        });
    if (presentationPass.IsErr()) {
        return abortFrame(presentationPass.GetError().Code(),
                          "Builder::BeginPass(presentation): " +
                              std::string(presentationPass.GetError().Message()));
    }
    auto presentationAttachment = graph.GetBuilder().SetColorAttachment(
        backbuffer, duct::rhi::LoadOp::Clear, duct::rhi::StoreOp::Store);
    if (presentationAttachment.IsErr()) {
        return abortFrame(presentationAttachment.GetError().Code(),
                          "Builder::SetColorAttachment(presentation): " +
                              std::string(presentationAttachment.GetError().Message()));
    }

    if (capture) {
        auto appended = capture->AppendCommands(graph, active.frame, rollbackToken.Unwrap());
        if (appended.IsErr())
            return abortFrame(appended.GetError().Code(),
                              std::string(appended.GetError().Message()));
    }
    if (bake) {
        auto appended = bake->AppendEncoding(graph, active.frame, rollbackToken.Unwrap());
        if (appended.IsErr())
            return abortFrame(appended.GetError().Code(),
                              std::string(appended.GetError().Message()));
    }
    if (appendReadback) {
        auto appended = appendReadback(graph);
        if (appended.IsErr())
            return abortFrame(appended.GetError().Code(),
                              std::string(appended.GetError().Message()));
    }
    auto compile = graph.Compile();
    if (compile.IsErr()) {
        return abortFrame(compile.GetError().Code(),
                          "FrameGraph::Compile: " + std::string(compile.GetError().Message()));
    }
    auto plan = graph.GetCompilePlan();
    if (plan.IsErr()) {
        return abortFrame(plan.GetError().Code(),
                          "FrameGraph::GetCompilePlan: " + std::string(plan.GetError().Message()));
    }
    if (validateTransparency) {
        auto planValidation = ValidateTransparencyCompilePlan(plan.Unwrap().get());
        if (planValidation.IsErr()) {
            return abortFrame(planValidation.GetError().Code(),
                              std::string(planValidation.GetError().Message()));
        }
    }

    auto physicalize = runtime.PhysicalizeFrameGraph(graph, active.frame, rollbackToken.Unwrap());
    if (physicalize.IsErr()) {
        return abortFrame(physicalize.GetError().Code(),
                          "RenderRuntimeInstance::PhysicalizeFrameGraph: " +
                              std::string(physicalize.GetError().Message()));
    }
    physicalization = std::move(physicalize).Unwrap();
    if (physicalization->IsEmpty()) {
        return abortFrame(
            ErrorCode::InvalidState,
            "Forward transparency product graph returned an empty transient physicalization");
    }

    if (inspectPhysicalization)
        inspectPhysicalization(*physicalization, active.frame);

    std::optional<duct::frame_graph::PassTimestamps> timestamps;
    if (timer) {
        auto begun = timer->BeginFrame(active.frame, *commandList);
        if (begun.IsErr())
            return abortFrame(begun.GetError().Code(), std::string(begun.GetError().Message()));
        timestamps = std::move(begun).Unwrap();
    }
    auto execute = graph.Execute(device, *commandList, *physicalization,
                                 timestamps && timestamps->pool.IsValid() ? &*timestamps : nullptr);
    if (execute.IsErr()) {
        return abortFrame(execute.GetError().Code(),
                          "FrameGraph::Execute: " + std::string(execute.GetError().Message()));
    }
    if (timestamps && timestamps->pool.IsValid()) {
        auto ended = timer->EndFrame(active.frame, *commandList);
        if (ended.IsErr())
            return abortFrame(ended.GetError().Code(), std::string(ended.GetError().Message()));
    }
    auto commandEnd = commandList->End();
    if (commandEnd.IsErr()) {
        return abortFrame(commandEnd.GetError().Code(),
                          "RHICommandList::End: " + std::string(commandEnd.GetError().Message()));
    }

    auto lifecyclePrepare = frame.lifecycle->PrepareSubmission(frame.token);
    if (lifecyclePrepare.IsErr()) {
        return abortFrame(lifecyclePrepare.GetError().Code(),
                          "RenderFrameLifecycle::PrepareSubmission: " +
                              std::string(lifecyclePrepare.GetError().Message()));
    }
    if (beforeSubmission)
        beforeSubmission();
    if (bake && !bake->CanSubmitPreview(offered))
        return abortFrame(ErrorCode::InvalidState, "Bake input changed before submission");
    auto submit = device.SubmitAndPresent(std::move(active.batch), *commandList);
    const auto enterTerminalSafety =
        [&frame](duct::Error error, std::string message) -> duct::Result<ViewportReadback> {
        auto terminal = frame.lifecycle->NotifyDeviceLost(std::move(message));
        if (terminal.IsErr()) {
            error = std::move(error).WithRelated(std::move(terminal).TakeError().WithContext(
                "RenderFrameLifecycle::NotifyDeviceLost failed"));
        }
        return duct::Result<ViewportReadback>::Err(std::move(error));
    };

    if (submit.IsErr()) {
        if (capture) {
            auto aborted = capture->FinishFrame(std::nullopt);
            if (aborted.IsErr())
                return duct::Result<ViewportReadback>::Err(std::move(aborted).TakeError());
        }
        auto error = std::move(submit).TakeError().WithContext(
            "RHIDevice::SubmitAndPresent failed before GPU submission");
        if (physicalization.has_value() && !physicalization->IsEmpty()) {
            auto physicalizedAbort =
                runtime.AbortPhysicalizedFrame(active.frame, rollbackToken.Unwrap());
            physicalization.reset();
            if (physicalizedAbort.IsErr()) {
                error = std::move(error).WithRelated(
                    std::move(physicalizedAbort)
                        .TakeError()
                        .WithContext("AbortPhysicalizedFrame after unsubmitted RHI failure"));
            }
        }
        auto runtimeAbort = runtime.EndFrame(frame.serial, false);
        const bool runtimeAbortSucceeded = runtimeAbort.IsOk();
        runtimeFrameBegun = false;
        if (runtimeAbort.IsErr()) {
            error = std::move(error).WithRelated(
                std::move(runtimeAbort)
                    .TakeError()
                    .WithContext("RenderRuntimeInstance::EndFrame(false) failed"));
        }
        auto retired = frame.lifecycle->RetireFrame(frame.serial);
        const bool retirementSucceeded = retired.IsOk();
        if (retired.IsErr()) {
            error = std::move(error).WithRelated(std::move(retired).TakeError().WithContext(
                "RenderFrameLifecycle::RetireFrame failed"));
        }
        if (runtimeAbortSucceeded && retirementSucceeded) {
            auto canceled = frame.lifecycle->CancelUnsubmittedFrame(frame.serial);
            if (canceled.IsErr()) {
                error = std::move(error).WithRelated(std::move(canceled).TakeError().WithContext(
                    "RenderFrameLifecycle::CancelUnsubmittedFrame failed"));
                return enterTerminalSafety(std::move(error),
                                           "Unsubmitted integration frame cancellation failed");
            }
        } else {
            return enterTerminalSafety(
                std::move(error),
                "Unsubmitted integration frame cleanup could not prove safe reuse");
        }
        return duct::Result<ViewportReadback>::Err(std::move(error));
    }
    auto submitOutcome = std::move(submit).Unwrap();
    if (capture || bake) {
        if (const auto* tracked =
                std::get_if<duct::rhi::SubmittedPresentationBatch>(&submitOutcome)) {
            const auto token =
                duct::rhi::GpuRetirementToken{.queue = duct::rhi::GpuQueueClass::Graphics,
                                              .progress = tracked->Progress(),
                                              .frameSerial = active.frame.frameSerial};
            auto finished = bake ? bake->FinishFrame(active.frame, token, offered)
                                 : capture->FinishFrame(token);
            if (finished.IsErr())
                return enterTerminalSafety(std::move(finished).TakeError(),
                                           "Capture readback submission tracking failed");
            if (afterCaptureSubmit)
                afterCaptureSubmit();
        } else {
            if (bake)
                bake->NotifyUntrackableSubmission();
            else
                capture->NotifyUntrackableSubmission();
        }
    }

    auto confirm = frame.lifecycle->ConfirmGpuSubmission(frame.serial);
    if (confirm.IsErr()) {
        auto error = std::move(confirm).TakeError().WithContext(
            "RenderFrameLifecycle::ConfirmGpuSubmission failed");
        return enterTerminalSafety(std::move(error),
                                   "GPU submission occurred but lifecycle confirmation failed");
    }

    if (auto* untrackable = std::get_if<duct::rhi::UntrackableSubmission>(&submitOutcome)) {
        if (capture)
            capture->NotifyUntrackableSubmission();
        auto error =
            std::move(*untrackable)
                .TakeError()
                .WithContext("RHIDevice::SubmitAndPresent produced an untrackable GPU submission");
        return enterTerminalSafety(std::move(error), "RHI submission cannot be tracked safely");
    }

    auto submitted = std::get<duct::rhi::SubmittedPresentationBatch>(std::move(submitOutcome));
    if (physicalization.has_value() && !physicalization->IsEmpty()) {
        auto physicalizedSubmit = runtime.SubmitPhysicalizedFrame(
            active.frame, duct::rhi::GpuRetirementToken{
                              .queue = duct::rhi::GpuQueueClass::Graphics,
                              .progress = submitted.Progress(),
                              .frameSerial = active.frame.frameSerial,
                          });
        if (physicalizedSubmit.IsErr()) {
            auto error = std::move(physicalizedSubmit)
                             .TakeError()
                             .WithContext("SubmitPhysicalizedFrame after RHI submission");
            return enterTerminalSafety(
                std::move(error),
                "Physicalized Forward frame submission could not be tracked safely");
        }
        physicalization.reset();
    }

    auto runtimeEnd = runtime.EndFrame(frame.serial, true);
    if (runtimeEnd.IsErr()) {
        auto error = std::move(runtimeEnd)
                         .TakeError()
                         .WithContext("RenderRuntimeInstance::EndFrame(true) failed after GPU "
                                      "submission confirmation");
        return enterTerminalSafety(std::move(error),
                                   "Runtime state commit failed after GPU submission confirmation");
    }
    runtimeFrameBegun = false;

    auto targetOutcomes = std::move(submitted).TakeTargetOutcomes();
    if (targetOutcomes.size() != 1U) {
        return enterTerminalSafety(
            duct::Error(duct::ErrorCode::InvalidState,
                        "RHI submission returned an invalid primary-target outcome set",
                        duct::ErrorSubsystem::Rendering),
            "RHI submission target facts cannot be tracked safely");
    }
    auto& primaryOutcome = targetOutcomes.front();
    const auto outcomeTarget =
        std::visit([](const auto& fact) { return fact.target; }, primaryOutcome);
    if (outcomeTarget != primaryTarget) {
        return enterTerminalSafety(
            duct::Error(duct::ErrorCode::InvalidState,
                        "RHI submission returned a foreign primary-target outcome",
                        duct::ErrorSubsystem::Rendering),
            "RHI submission target identity cannot be tracked safely");
    }

    const bool wasPresented = std::holds_alternative<duct::rhi::PresentedTarget>(primaryOutcome);
    if (wasPresented) {
        auto present = frame.lifecycle->Present();
        if (present.IsErr()) {
            return duct::PropagateError(std::move(present).TakeError(),
                                        "RenderFrameLifecycle::Present");
        }
    }
    auto retire = frame.lifecycle->RetireFrame(frame.serial);
    if (retire.IsErr()) {
        return duct::PropagateError(std::move(retire).TakeError(),
                                    "RenderFrameLifecycle::RetireFrame");
    }

    if (auto* presentFailed = std::get_if<duct::rhi::FailedPresentationTarget>(&primaryOutcome)) {
        auto error = std::move(presentFailed->failure)
                         .WithContext("RHIDevice::SubmitAndPresent failed during Present after GPU "
                                      "submission");
        if (error.Code() == ErrorCode::DeviceLost) {
            return enterTerminalSafety(std::move(error), "RHI Present reported device lost");
        }
        return duct::Result<ViewportReadback>::Err(std::move(error));
    }

    device.WaitIdle();
    auto gpuRetired = frame.lifecycle->MarkGpuFenceRetired(frame.serial);
    if (gpuRetired.IsErr()) {
        return duct::PropagateError(std::move(gpuRetired).TakeError(),
                                    "RenderFrameLifecycle::MarkGpuFenceRetired");
    }
    return ReadViewportColor(device, runtime, readbackOutput);
}

[[nodiscard]] auto ReadPixel(const ViewportReadback& image, std::uint32_t x, std::uint32_t y)
    -> Rgba8 {
    const std::size_t offset = (static_cast<std::size_t>(y) * image.width + x) * kBytesPerPixel;
    return Rgba8{
        .r = std::to_integer<std::uint8_t>(image.pixels[offset + 0]),
        .g = std::to_integer<std::uint8_t>(image.pixels[offset + 1]),
        .b = std::to_integer<std::uint8_t>(image.pixels[offset + 2]),
        .a = std::to_integer<std::uint8_t>(image.pixels[offset + 3]),
    };
}

} // namespace

void RunForwardDepthCapture(bool composition) {
    auto evidenceResult =
        duct::tests::rendering::GpuFailureEvidence::Create("forward-transparency-capture-v1");
    ASSERT_TRUE(evidenceResult.IsOk()) << evidenceResult.GetError().Message();
    auto evidence = std::move(evidenceResult).Unwrap();

    duct::tests::rendering::InstallGpuTestCrashHandler();
    auto logResult = duct::log::Init();
    ASSERT_TRUE(logResult.IsOk()) << logResult.GetError().Message();
    LogScope logScope{.active = true};

    duct::tests::rendering::RequiredValidationDiagnosticsGuard validationDiagnostics;
    auto setup = duct::tests::rendering::CreateGpuWindowTestContext(
        duct::tests::rendering::GpuWindowTestContextDesc{
#if defined(DUCT_FORWARD_PIPELINE_TEST_BACKEND_D3D12)
            .appName = "Duct Test - D3D12 Forward Pipeline",
            .probeAppName = "Duct Test - D3D12 Forward Pipeline Probe",
            .windowTitle = "D3D12 Forward Pipeline Test",
#else
            .appName = "Duct Test - Forward Transparency",
            .probeAppName = "Duct Test - Forward Transparency Probe",
            .windowTitle = "Forward Transparency Test",
#endif
            .width = 320,
            .height = 240,
            .resizable = false,
            .validationPolicy = duct::tests::rendering::kRequiredGpuValidationPolicy,
            .maxFramesInFlight = 2,
            .preferredBackend = kBackend,
            .surfaceIntent = kSurfaceIntent,
            .vsync = kBackend == duct::rhi::Backend::D3D12 ? duct::platform::VsyncMode::Off
                                                           : duct::platform::VsyncMode::Mailbox,
        });
    if (setup.status == duct::tests::rendering::GpuWindowSetupStatus::Skip) {
        GTEST_SKIP() << setup.step << ": " << setup.message;
    }
    ASSERT_EQ(setup.status, duct::tests::rendering::GpuWindowSetupStatus::Ready)
        << setup.step << ": " << setup.message;
    ASSERT_TRUE(setup.context.adapter.has_value());
    auto adapterEvidence = evidence.WriteAdapterMetadata(*setup.context.adapter);
    ASSERT_TRUE(adapterEvidence.IsOk()) << adapterEvidence.GetError().Message();

    auto& platform = *setup.context.platform;
    auto& device = *setup.context.device;
    validationDiagnostics.Arm(device, device.GetBackend());

    duct::tests::rendering::ForwardGpuScene testScene;

    const AssetId fullQuadMeshId{0x1101, 0};
    const AssetId blockerMeshId{0x1102, 0};
    const AssetId redMaterialId{0x2101, 0};
    const AssetId greenMaterialId{0x2102, 0};
    const AssetId blueMaterialId{0x2103, 0};

    RegisterMesh(testScene.resources, testScene.assets, fullQuadMeshId, "/test/full_quad.mesh",
                 MakeQuadMesh(-0.85f, 0.85f, -0.85f, 0.85f));
    RegisterMesh(testScene.resources, testScene.assets, blockerMeshId, "/test/right_blocker.mesh",
                 MakeQuadMesh(0.25f, 0.85f, -0.45f, 0.45f));
    RegisterMaterial(testScene.resources, testScene.assets, redMaterialId,
                     "/test/red_blend.material", float4{1.0f, 0.0f, 0.0f, 0.5f},
                     MaterialAlphaMode::Blend);
    RegisterMaterial(testScene.resources, testScene.assets, greenMaterialId,
                     "/test/green_blend.material", float4{0.0f, 1.0f, 0.0f, 0.5f},
                     MaterialAlphaMode::Blend);
    RegisterMaterial(testScene.resources, testScene.assets, blueMaterialId,
                     "/test/blue_opaque.material", float4{0.0f, 0.0f, 1.0f, 1.0f},
                     MaterialAlphaMode::Opaque);

    AddAmbientOnlyLight(testScene.scene, testScene.world);
    AddRenderable(testScene.scene, testScene.world, blockerMeshId, blueMaterialId, 0.5f);
    // Near transparent is inserted before far transparent. The readback assertion
    // therefore proves depth sorting, not insertion-order blending.
    AddRenderable(testScene.scene, testScene.world, fullQuadMeshId, greenMaterialId, 0.0f);
    AddRenderable(testScene.scene, testScene.world, fullQuadMeshId, redMaterialId, -1.0f);

    duct::render::ObjectMaskRequest selection;
    if (composition) {
        AddRenderable(testScene.scene, testScene.world, fullQuadMeshId, blueMaterialId, -2.0f,
                      &selection);
    }
    duct::render_runtime::CreateOptions options;
    options.output = duct::render_runtime::ViewportOutput::ViewportTexture;
    options.preserveSceneDepth = composition;
    options.environmentPolicy = duct::render_runtime::EnvironmentPolicy::AllowNoEnvironment;

    const auto started = testScene.Start(setup.context, DUCT_SHADER_DIR, options, kRenderOwner);
    ASSERT_TRUE(started.IsOk()) << started.GetError().Message();

    std::shared_ptr<duct::render_overlays::AnalyticGridPass> configuredGrid;
    duct::render_overlays::AnalyticGridConfig gridConfig{.minorSpacing = 0.1F,
                                                         .planeOffset = -0.4F};
    if (composition) {
        auto grid = duct::render_overlays::AnalyticGridPass::Create(
            {.device = &device, .shaderLibrary = &testScene.shaderLibrary.value()});
        ASSERT_TRUE(grid.IsOk()) << grid.GetError().Message();
        configuredGrid = grid.Unwrap();
        const std::array configs{duct::render_overlays::AnalyticGridViewConfig{
            {"forward_transparency.viewport"}, gridConfig}};
        ASSERT_TRUE(configuredGrid->SetConfigs(configs).IsOk());
        auto outline = duct::render_overlays::EditorSelectionOutlinePass::Create(
            {.device = &device, .shaderLibrary = &testScene.shaderLibrary.value()});
        ASSERT_TRUE(outline.IsOk()) << outline.GetError().Message();
        ASSERT_TRUE(outline.Unwrap()
                        ->SetConfig({.visibleColor = {1, 0, 0, 1}, .occludedColor = {0, 1, 0, 1}})
                        .IsOk());
        auto configured = testScene.runtime->ConfigureOverlayPasses(
            {.passes = {{.id = "grid", .readsSceneDepth = true, .pass = grid.Unwrap()},
                        {.id = "outline", .readsSceneDepth = true, .pass = outline.Unwrap()}}});
        ASSERT_TRUE(configured.IsOk()) << configured.GetError().Message();
    }
    auto cameraView = MakeExternalCameraView();
    ASSERT_TRUE(cameraView.IsOk()) << cameraView.GetError().Message();
    if (composition) {
        auto& camera = cameraView.Unwrap();
        camera.cameraPosition = float3{0.0F, 0.5F, 5.0F};
        camera.viewMatrix =
            float4x4::TryLookAt(camera.cameraPosition, float3{0, 0, 0}, float3{0, 1, 0}).Unwrap();
        camera.viewProjectionMatrix = camera.projectionMatrix * camera.viewMatrix;
    }
    auto captureStarted = evidence.MarkCaptureStarted();
    ASSERT_TRUE(captureStarted.IsOk()) << captureStarted.GetError().Message();
    auto image = RenderAndReadViewport(platform, device, setup.context.primaryPresentationTarget,
                                       *testScene.runtime, *testScene.lifecycle,
                                       cameraView.Unwrap(), selection);
    ASSERT_TRUE(image.IsOk()) << image.GetError().Message();

    const auto viewport = std::move(image).Unwrap();
    ASSERT_EQ(viewport.width, kCaptureWidth);
    ASSERT_EQ(viewport.height, kCaptureHeight);
    ASSERT_EQ(viewport.pixels.size(), kCaptureWidth * kCaptureHeight * kBytesPerPixel);
    auto prepassed = RenderAndReadViewport(
        platform, device, setup.context.primaryPresentationTarget, *testScene.runtime,
        *testScene.lifecycle, cameraView.Unwrap(), {},
        {{.outputId = {"forward_transparency.viewport"},
          .camera = duct::render_runtime::ViewExternalCamera{cameraView.Unwrap()},
          .extent = {kCaptureWidth, kCaptureHeight},
          .objectMask = selection,
          .enableDepthNormalPrepass = true}});
    ASSERT_TRUE(prepassed.IsOk()) << FormatError(prepassed.GetError());
    EXPECT_EQ(prepassed.Unwrap().pixels, viewport.pixels)
        << "Equal prepass must preserve sorted transparency, grid and outline";

    const Rgba8 transparentOnly = ReadPixel(viewport, 32, 64);
    const Rgba8 depthBlocked = ReadPixel(viewport, 96, 64);
    const Rgba8 background = ReadPixel(viewport, 0, 0);
    if (!composition) {
        EXPECT_EQ(background.r, 11) << "uncovered scene clear after tonemapping";
        EXPECT_EQ(background.g, 23) << "uncovered scene clear after tonemapping";
        EXPECT_EQ(background.b, 41) << "uncovered scene clear after tonemapping";
        EXPECT_EQ(background.a, 255);
    }

    auto actualEvidence = evidence.WriteRgba8Ppm("actual/viewport.ppm", viewport.width,
                                                 viewport.height, viewport.pixels);
    ASSERT_TRUE(actualEvidence.IsOk()) << actualEvidence.GetError().Message();
    const std::string comparisonMetadata =
        "{\n"
        "  \"schemaVersion\": 1,\n"
        "  \"comparison\": \"semantic-sampled-rgba8\",\n"
        "  \"width\": " +
        std::to_string(viewport.width) +
        ",\n"
        "  \"height\": " +
        std::to_string(viewport.height) +
        ",\n"
        "  \"samples\": {\n"
        "    \"transparentOnly\": {\"x\": 32, \"y\": 64, \"rgba\": [" +
        std::to_string(transparentOnly.r) + ", " + std::to_string(transparentOnly.g) + ", " +
        std::to_string(transparentOnly.b) + ", " + std::to_string(transparentOnly.a) +
        "]},\n"
        "    \"depthBlocked\": {\"x\": 96, \"y\": 64, \"rgba\": [" +
        std::to_string(depthBlocked.r) + ", " + std::to_string(depthBlocked.g) + ", " +
        std::to_string(depthBlocked.b) + ", " + std::to_string(depthBlocked.a) +
        "]}\n"
        "  },\n"
        "  \"predicates\": [\n"
        "    \"transparentOnly.g > transparentOnly.r + 25\",\n"
        "    \"transparentOnly.r > 35\",\n"
        "    \"transparentOnly.g > transparentOnly.b + 40\",\n"
        "    \"transparentOnly.a == 255\",\n"
        "    \"depthBlocked.b > depthBlocked.g + 40\",\n"
        "    \"depthBlocked.b > depthBlocked.r + 40\",\n"
        "    \"depthBlocked.a == 255\"\n"
        "  ]\n"
        "}\n";
    auto comparisonEvidence = evidence.WriteText(
        "metadata/comparison.json",
        composition ? "{\"comparison\":\"transparent-grid-outline-depth-classification\","
                      "\"visible\":\"red-left\",\"occluded\":\"green-right\"}"
                    : comparisonMetadata);
    ASSERT_TRUE(comparisonEvidence.IsOk()) << comparisonEvidence.GetError().Message();
    auto evidenceReady = evidence.MarkEvidenceReady();
    ASSERT_TRUE(evidenceReady.IsOk()) << evidenceReady.GetError().Message();

    if (composition) {
        std::size_t visibleEdges = 0;
        std::size_t occludedEdges = 0;
        // The blocker spans y=-0.45..0.45; sample only its interior rows.
        for (std::uint32_t y = 48; y < 80; ++y) {
            for (std::uint32_t x = 0; x < viewport.width; ++x) {
                const auto pixel = ReadPixel(viewport, x, y);
                if (pixel.r == 255 && pixel.g == 0 && pixel.b == 0) {
                    ++visibleEdges;
                    EXPECT_LT(x, kCaptureWidth / 2 + 3);
                }
                if (pixel.r == 0 && pixel.g == 255 && pixel.b == 0) {
                    ++occludedEdges;
                    EXPECT_GT(x, kCaptureWidth / 2 - 3);
                }
            }
        }
        EXPECT_GT(visibleEdges, 10U);
        EXPECT_GT(occludedEdges, 10U);
        auto hiddenGrid = gridConfig;
        hiddenGrid.visible = false;
        const std::array hiddenConfigs{duct::render_overlays::AnalyticGridViewConfig{
            {"forward_transparency.viewport"}, hiddenGrid}};
        ASSERT_TRUE(configuredGrid->SetConfigs(hiddenConfigs).IsOk());
        auto noGrid = RenderAndReadViewport(
            platform, device, setup.context.primaryPresentationTarget, *testScene.runtime,
            *testScene.lifecycle, cameraView.Unwrap(), selection);
        ASSERT_TRUE(noGrid.IsOk()) << noGrid.GetError().Message();
        std::size_t gridChangedPixels = 0;
        for (std::size_t pixel = 0; pixel < viewport.pixels.size(); pixel += 4) {
            if (viewport.pixels[pixel] != noGrid.Unwrap().pixels[pixel] ||
                viewport.pixels[pixel + 1] != noGrid.Unwrap().pixels[pixel + 1] ||
                viewport.pixels[pixel + 2] != noGrid.Unwrap().pixels[pixel + 2]) {
                ++gridChangedPixels;
            }
        }
        EXPECT_GT(gridChangedPixels, 10U) << "composition must execute visible grid fragments";

    } else {
        EXPECT_GT(transparentOnly.g, transparentOnly.r + 25)
            << "near green transparent layer must blend over far red after depth sort";
        EXPECT_GT(transparentOnly.r, 35)
            << "far red transparent layer must still contribute to the blended pixel";
        EXPECT_GT(transparentOnly.g, transparentOnly.b + 40)
            << "transparent overlap sample should be dominated by sorted green, not "
               "clear/background";
        EXPECT_EQ(transparentOnly.a, 255);

        EXPECT_GT(depthBlocked.b, depthBlocked.g + 40)
            << "opaque depth prepass must prevent transparent layers from blending over the "
               "blocker";
        EXPECT_GT(depthBlocked.b, depthBlocked.r + 40)
            << "depth-blocked sample should remain the opaque blue material";
        EXPECT_EQ(depthBlocked.a, 255);
    }
    auto shutdown = testScene.Shutdown();
    EXPECT_TRUE(shutdown.IsOk()) << shutdown.GetError().Message();
    auto evidenceCompleted = evidence.MarkCompleted();
    EXPECT_TRUE(evidenceCompleted.IsOk()) << evidenceCompleted.GetError().Message();
}

void VerifyReadOnlyDepthPreservation() {
    namespace rhi = duct::rhi;
    namespace fg = duct::frame_graph;
    namespace pp = duct::postprocess;
    auto evidenceResult =
        duct::tests::rendering::GpuFailureEvidence::Create("forward-transparency-capture-v1");
    ASSERT_TRUE(evidenceResult.IsOk()) << evidenceResult.GetError().Message();
    auto evidence = std::move(evidenceResult).Unwrap();
    duct::tests::rendering::InstallGpuTestCrashHandler();
    auto logResult = duct::log::Init();
    ASSERT_TRUE(logResult.IsOk());
    LogScope logScope{.active = true};
    duct::tests::rendering::RequiredValidationDiagnosticsGuard validation;
    auto setup = duct::tests::rendering::CreateGpuWindowTestContext({
        .appName = "Depth Preservation",
        .probeAppName = "Depth Preservation Probe",
        .windowTitle = "Depth Preservation",
        .width = 64,
        .height = 64,
        .resizable = false,
        .validationPolicy = duct::tests::rendering::kRequiredGpuValidationPolicy,
        .maxFramesInFlight = 1,
        .preferredBackend = kBackend,
        .surfaceIntent = kSurfaceIntent,
        .vsync = kBackend == duct::rhi::Backend::D3D12 ? duct::platform::VsyncMode::Off
                                                       : duct::platform::VsyncMode::Mailbox,
    });
    ASSERT_EQ(setup.status, duct::tests::rendering::GpuWindowSetupStatus::Ready) << setup.message;
    ASSERT_TRUE(setup.context.adapter.has_value());
    ASSERT_TRUE(evidence.WriteAdapterMetadata(*setup.context.adapter).IsOk());
    auto& device = *setup.context.device;
    auto& gpu = *setup.context.gpuRuntime;
    validation.Arm(device, device.GetBackend());
    auto library = duct::shader::Library::LoadFromPackageRoot(DUCT_SHADER_DIR);
    ASSERT_TRUE(library.IsOk());
    duct::shader::VariantKey key{
        .shader = duct::shader::Id{"postprocess.tonemap"},
        .variant = "default",
        .entryPoint = duct::shader::EntryPointId{"main"},
    };
    auto vertex =
        library.Unwrap().FindVariantStage(key, duct::shader::Stage::Vertex, device.GetBackend());
    auto fragment =
        library.Unwrap().FindVariantStage(key, duct::shader::Stage::Fragment, device.GetBackend());
    ASSERT_TRUE(vertex.IsOk());
    ASSERT_TRUE(fragment.IsOk());
    auto resourcesResult = pp::CreateTonemapProgram(
        gpu, {
                 .vertexShader = {.format = vertex.Unwrap().bytecode.format,
                                  .bytecode = vertex.Unwrap().bytecode.bytes,
                                  .entryPoint = vertex.Unwrap().entryPoint.value.c_str()},
                 .fragmentShader = {.format = fragment.Unwrap().bytecode.format,
                                    .bytecode = fragment.Unwrap().bytecode.bytes,
                                    .entryPoint = fragment.Unwrap().entryPoint.value.c_str()},
                 .outputFormat = rhi::Format::R8G8B8A8_UNorm,
             });
    ASSERT_TRUE(resourcesResult.IsOk()) << resourcesResult.GetError().Message();
    auto resources = std::move(resourcesResult).Unwrap();
    auto inputResult = pp::CreateTonemapInputBinding(gpu, resources, "depth_probe_input");
    ASSERT_TRUE(inputResult.IsOk()) << inputResult.GetError().Message();
    auto inputBinding = inputResult.Unwrap();
    auto color =
        device.CreateTexture({.width = 64,
                              .height = 64,
                              .format = rhi::Format::R8G8B8A8_UNorm,
                              .usage = rhi::TextureUsage::ColorAttachment |
                                       rhi::TextureUsage::TransferSrc | rhi::TextureUsage::Sampled,
                              .optimizedClearValue = rhi::TextureOptimizedClearValue{}});
    auto depth = device.CreateTexture(
        {.width = 64,
         .height = 64,
         .format = rhi::Format::D32_SFloat,
         .usage = rhi::TextureUsage::DepthStencilAttachment | rhi::TextureUsage::Sampled,
         .optimizedClearValue = rhi::TextureOptimizedClearValue{.depth = 0.375F}});
    ASSERT_TRUE(color.IsOk());
    ASSERT_TRUE(depth.IsOk());
    auto nearest = gpu.AcquireSampler(rhi::SamplerDesc{});
    ASSERT_TRUE(nearest.IsOk());
    auto initialRetired =
        device.IssueCompletedRetirementToken(rhi::GpuQueueClass::Graphics, "depth_sampler_setup");
    ASSERT_TRUE(initialRetired.IsOk());
    ASSERT_TRUE(gpu.ReleaseSampler(resources.sceneColorSampler, initialRetired.Unwrap()).IsOk());
    resources.sceneColorSampler = nearest.Unwrap();
    ASSERT_TRUE(pp::BindTonemapPassInput(gpu, resources, inputBinding, depth.Unwrap()).IsOk());
    auto writingPipeline = device.CreateGraphicsPipeline({
        .vertexShader = resources.vertexShader,
        .fragmentShader = resources.fragmentShader,
        .pipelineLayout = resources.pipelineLayout,
        .colorAttachmentFormat = rhi::Format::R8G8B8A8_UNorm,
        .depthStencil = {.depthTestEnable = true,
                         .depthWriteEnable = true,
                         .depthAttachmentFormat = rhi::Format::D32_SFloat},
    });
    ASSERT_TRUE(writingPipeline.IsOk()) << writingPipeline.GetError().Message();
    auto buffer = device.CreateBuffer({.size = 64 * 64 * 4,
                                       .usage = rhi::BufferUsage::TransferDst,
                                       .memoryUsage = rhi::MemoryUsage::GpuToCpu});
    ASSERT_TRUE(buffer.IsOk());
    std::array<std::byte, 64 * 64 * 4> reference{};
    ASSERT_TRUE(evidence.MarkCaptureStarted().IsOk());
    for (int iteration = 0; iteration < 2; ++iteration) {
        auto begun = duct::tests::rendering::BeginPresentationFrame(
            device, setup.context.primaryPresentationTarget);
        ASSERT_TRUE(begun.IsOk()) << begun.GetError().Message();
        auto active = std::move(begun).Unwrap();
        struct AbortUnsubmittedBatch {
            rhi::Device& device;
            rhi::PresentationBatch& batch;
            ~AbortUnsubmittedBatch() {
                if (batch.IsValid()) {
                    (void)device.AbortPresentationBatch(std::move(batch));
                }
            }
        } abortGuard{device, active.batch};
        auto command = device.BeginCommandList();
        ASSERT_TRUE(command.IsOk());
        auto& cmd = *command.Unwrap();
        ASSERT_TRUE(cmd.Begin().IsOk());
        rhi::RenderingInfo info;
        info.colorAttachment.target = {.kind = rhi::RenderingAttachmentTargetKind::Texture,
                                       .texture = color.Unwrap()};
        info.colorAttachment.format = rhi::Format::R8G8B8A8_UNorm;
        info.colorAttachment.finalState = rhi::ResourceState::ColorAttachment;
        info.hasDepth = true;
        info.depthAttachment.target = {.kind = rhi::RenderingAttachmentTargetKind::Texture,
                                       .texture = depth.Unwrap()};
        info.depthAttachment.format = rhi::Format::D32_SFloat;
        info.depthAttachment.clearDepth = 0.375F;
        info.depthAttachment.storeOp = rhi::StoreOp::Store;
        info.renderWidth = 64;
        info.renderHeight = 64;
        if (iteration != 0) {
            info.depthAttachment.loadOp = rhi::LoadOp::Load;
            info.depthAttachment.storeOp = rhi::StoreOp::None;
            info.depthAttachment.finalState = rhi::ResourceState::DepthRead;
            ASSERT_TRUE(cmd.SetPipeline(writingPipeline.Unwrap()).IsOk());
        }
        ASSERT_TRUE(cmd.BeginRendering(info).IsOk());
        if (iteration != 0) {
            EXPECT_TRUE(cmd.Draw(3).IsErr())
                << "prebound depth-writing PSO must not bypass read-only validation";
            EXPECT_TRUE(cmd.SetPipeline(writingPipeline.Unwrap()).IsErr());
        }
        ASSERT_TRUE(cmd.EndRendering().IsOk());
        if (iteration != 0) {
            ASSERT_TRUE(cmd.BeginRendering(info).IsOk());
            ASSERT_TRUE(cmd.EndRendering().IsOk());
        }
        fg::Graph graph;
        auto& builder = graph.GetBuilder();
        const auto input = builder.ImportTexture(
            "SampledDepth", depth.Unwrap(),
            {
                .width = 64,
                .height = 64,
                .usage = rhi::TextureUsage::DepthStencilAttachment | rhi::TextureUsage::Sampled,
                .format = rhi::Format::D32_SFloat,
                .initialState = info.depthAttachment.finalState,
                .importedOwnership = fg::ImportedResourceOwnership::ExternalOwner,
                .lifetime = fg::FrameResourceLifetime::ImportedPersistent,
                .outputKind = fg::FrameOutputKind::Offscreen,
                .outputPolicy = fg::FrameOutputPolicy::SameFrame,
            });
        const auto output = builder.ImportTexture(
            "DepthReadbackColor", color.Unwrap(),
            {
                .width = 64,
                .height = 64,
                .usage = rhi::TextureUsage::ColorAttachment | rhi::TextureUsage::TransferSrc |
                         rhi::TextureUsage::Sampled,
                .format = rhi::Format::R8G8B8A8_UNorm,
                .initialState = rhi::ResourceState::ColorAttachment,
                .importedOwnership = fg::ImportedResourceOwnership::ExternalOwner,
                .lifetime = fg::FrameResourceLifetime::ImportedPersistent,
                .outputKind = fg::FrameOutputKind::Offscreen,
                .outputPolicy = fg::FrameOutputPolicy::SameFrame,
            });
        // The existing sample/tonemap shader supplies a deterministic color encoding of depth.
        // This checks sampled values on both backends without adding a depth-copy RHI capability.
        auto probe = pp::AddTonemapPass(graph, resources, inputBinding,
                                        {
                                            .hdrInput = {.texture = depth.Unwrap(),
                                                         .resource = input,
                                                         .width = 64,
                                                         .height = 64,
                                                         .format = rhi::Format::D32_SFloat},
                                            .ldrOutput = {.texture = color.Unwrap(),
                                                          .resource = output,
                                                          .width = 64,
                                                          .height = 64,
                                                          .format = rhi::Format::R8G8B8A8_UNorm},
                                        });
        ASSERT_TRUE(probe.IsOk()) << probe.GetError().Message();
        auto compiled = graph.Compile();
        ASSERT_TRUE(compiled.IsOk()) << compiled.GetError().Message();
        auto executed = graph.Execute(device, cmd, {});
        ASSERT_TRUE(executed.IsOk()) << executed.GetError().Message();
        ASSERT_EQ(active.acquired.size(), 1U);
        const auto acquired = active.acquired.front();
        rhi::RenderingInfo presentation;
        presentation.colorAttachment.target.kind =
            rhi::RenderingAttachmentTargetKind::PresentationTarget;
        presentation.colorAttachment.target.presentationTarget = acquired.target;
        presentation.colorAttachment.format = acquired.info.colorFormat;
        presentation.colorAttachment.finalState = rhi::ResourceState::Present;
        presentation.renderWidth = acquired.info.width;
        presentation.renderHeight = acquired.info.height;
        ASSERT_TRUE(cmd.BeginRendering(presentation).IsOk());
        ASSERT_TRUE(cmd.EndRendering().IsOk());
        ASSERT_TRUE(cmd.End().IsOk());
        auto submit = duct::tests::rendering::ConsumeSubmitAndPresentOutcome(
            device.SubmitAndPresent(std::move(active.batch), cmd));
        ASSERT_TRUE(submit.IsOk()) << submit.GetError().Message();
        device.WaitIdle();
        auto copy = device.CopyTextureToBuffer(color.Unwrap(), buffer.Unwrap(),
                                               {.width = 64, .height = 64, .depth = 1});
        ASSERT_TRUE(copy.IsOk()) << copy.GetError().Message();
        std::array<std::byte, 64 * 64 * 4> pixels{};
        ASSERT_TRUE(device.ReadBuffer(buffer.Unwrap(), 0, pixels).IsOk());
        if (iteration == 0) {
            reference = pixels;
            ASSERT_TRUE(evidence.WriteRgba8Ppm("expected/viewport.ppm", 64, 64, pixels).IsOk());
            for (std::size_t pixel = 0; pixel < 64 * 64; ++pixel) {
                EXPECT_NEAR(std::to_integer<int>(pixels[pixel * 4]), 132, 1);
            }
        } else {
            ASSERT_TRUE(evidence.WriteRgba8Ppm("actual/viewport.ppm", 64, 64, pixels).IsOk());
            ASSERT_TRUE(
                evidence
                    .WriteText("metadata/comparison.json",
                               "{\"comparison\":\"sampled-depth-tonemap-encoding\","
                               "\"sourceDepth\":0.375,\"width\":64,\"height\":64,"
                               "\"expectedRed\":132,\"redTolerance\":1,"
                               "\"readonlyScopes\":2,\"comparisonBeforeAfter\":\"byte-exact\"}")
                    .IsOk());
            ASSERT_TRUE(evidence.MarkEvidenceReady().IsOk());
            EXPECT_EQ(pixels, reference)
                << "read-only scopes must preserve sampled depth across the entire attachment";
        }
    }
    device.DestroyGraphicsPipeline(writingPipeline.Unwrap());
    auto retired = device.IssueCompletedRetirementToken(rhi::GpuQueueClass::Graphics,
                                                        "depth_probe_retirement");
    ASSERT_TRUE(retired.IsOk());
    EXPECT_TRUE(gpu.RetireBindGroup(inputBinding.bindGroup, retired.Unwrap()).IsOk());
    EXPECT_TRUE(pp::DestroyTonemapPassResources(gpu, resources, retired.Unwrap()).IsOk());
    device.DestroyBuffer(buffer.Unwrap());
    device.DestroyTexture(depth.Unwrap());
    device.DestroyTexture(color.Unwrap());
    EXPECT_TRUE(evidence.MarkCompleted().IsOk());
}

// Drives the product frame path into a populated residency cache, then advances frame-only ticks
// past kMinimumEvictionAgeFrames. Under Warning pressure the aged mesh/material records must be
// evicted while the inert environment and explicit fallback textures stay pinned; under Normal
// pressure the same construction must retain them (hysteresis control).
void RunAgedResidencyPressureScenario(duct::gpu_runtime::MemoryPressureLevel pressureLevel,
                                      bool expectEviction) {
    auto evidenceResult =
        duct::tests::rendering::GpuFailureEvidence::Create("forward-transparency-capture-v1");
    ASSERT_TRUE(evidenceResult.IsOk()) << evidenceResult.GetError().Message();
    auto evidence = std::move(evidenceResult).Unwrap();

    duct::tests::rendering::InstallGpuTestCrashHandler();
    auto logResult = duct::log::Init();
    ASSERT_TRUE(logResult.IsOk()) << logResult.GetError().Message();
    LogScope logScope{.active = true};

    duct::tests::rendering::RequiredValidationDiagnosticsGuard validationDiagnostics;
    auto setup = duct::tests::rendering::CreateGpuWindowTestContext(
        duct::tests::rendering::GpuWindowTestContextDesc{
#if defined(DUCT_FORWARD_PIPELINE_TEST_BACKEND_D3D12)
            .appName = "Duct Test - D3D12 Forward Pipeline",
            .probeAppName = "Duct Test - D3D12 Forward Pipeline Probe",
            .windowTitle = "D3D12 Forward Pipeline Test",
#else
            .appName = "Duct Test - Forward Transparency",
            .probeAppName = "Duct Test - Forward Transparency Probe",
            .windowTitle = "Forward Transparency Test",
#endif
            .width = 320,
            .height = 240,
            .resizable = false,
            .validationPolicy = duct::tests::rendering::kRequiredGpuValidationPolicy,
            .maxFramesInFlight = 2,
            .preferredBackend = kBackend,
            .surfaceIntent = kSurfaceIntent,
            .vsync = kBackend == duct::rhi::Backend::D3D12 ? duct::platform::VsyncMode::Off
                                                           : duct::platform::VsyncMode::Mailbox,
            .deterministicPressureLevel = pressureLevel,
        });
    if (setup.status == duct::tests::rendering::GpuWindowSetupStatus::Skip) {
        GTEST_SKIP() << setup.step << ": " << setup.message;
    }
    ASSERT_EQ(setup.status, duct::tests::rendering::GpuWindowSetupStatus::Ready)
        << setup.step << ": " << setup.message;
    ASSERT_TRUE(setup.context.adapter.has_value());
    auto adapterEvidence = evidence.WriteAdapterMetadata(*setup.context.adapter);
    ASSERT_TRUE(adapterEvidence.IsOk()) << adapterEvidence.GetError().Message();

    auto& platform = *setup.context.platform;
    auto& device = *setup.context.device;
    validationDiagnostics.Arm(device, device.GetBackend());

    duct::tests::rendering::ForwardGpuScene testScene;

    const AssetId fullQuadMeshId{0x1101, 0};
    const AssetId blockerMeshId{0x1102, 0};
    const AssetId redMaterialId{0x2101, 0};
    const AssetId greenMaterialId{0x2102, 0};
    const AssetId blueMaterialId{0x2103, 0};

    RegisterMesh(testScene.resources, testScene.assets, fullQuadMeshId, "/test/full_quad.mesh",
                 MakeQuadMesh(-0.85f, 0.85f, -0.85f, 0.85f));
    RegisterMesh(testScene.resources, testScene.assets, blockerMeshId, "/test/right_blocker.mesh",
                 MakeQuadMesh(0.25f, 0.85f, -0.45f, 0.45f));
    RegisterMaterial(testScene.resources, testScene.assets, redMaterialId,
                     "/test/red_blend.material", float4{1.0f, 0.0f, 0.0f, 0.5f},
                     MaterialAlphaMode::Blend);
    RegisterMaterial(testScene.resources, testScene.assets, greenMaterialId,
                     "/test/green_blend.material", float4{0.0f, 1.0f, 0.0f, 0.5f},
                     MaterialAlphaMode::Blend);
    RegisterMaterial(testScene.resources, testScene.assets, blueMaterialId,
                     "/test/blue_opaque.material", float4{0.0f, 0.0f, 1.0f, 1.0f},
                     MaterialAlphaMode::Opaque);

    AddAmbientOnlyLight(testScene.scene, testScene.world);
    AddRenderable(testScene.scene, testScene.world, blockerMeshId, blueMaterialId, 0.5f);
    AddRenderable(testScene.scene, testScene.world, fullQuadMeshId, greenMaterialId, 0.0f);
    AddRenderable(testScene.scene, testScene.world, fullQuadMeshId, redMaterialId, -1.0f);

    duct::render_runtime::CreateOptions options;
    options.output = duct::render_runtime::ViewportOutput::ViewportTexture;
    options.environmentPolicy = duct::render_runtime::EnvironmentPolicy::AllowNoEnvironment;

    const auto started = testScene.Start(setup.context, DUCT_SHADER_DIR, options, kRenderOwner);
    ASSERT_TRUE(started.IsOk()) << started.GetError().Message();

    auto cameraView = MakeExternalCameraView();
    ASSERT_TRUE(cameraView.IsOk()) << cameraView.GetError().Message();

    // One extracted product frame populates the evictable cache (two meshes, three materials) and
    // the pinned entries (inert environment, explicit standard PBR fallback textures).
    auto captureStarted = evidence.MarkCaptureStarted();
    ASSERT_TRUE(captureStarted.IsOk()) << captureStarted.GetError().Message();
    auto image =
        RenderAndReadViewport(platform, device, setup.context.primaryPresentationTarget,
                              *testScene.runtime, *testScene.lifecycle, cameraView.Unwrap());
    ASSERT_TRUE(image.IsOk()) << image.GetError().Message();
    const auto viewport = std::move(image).Unwrap();
    auto actualEvidence = evidence.WriteRgba8Ppm("actual/viewport.ppm", viewport.width,
                                                 viewport.height, viewport.pixels);
    ASSERT_TRUE(actualEvidence.IsOk()) << actualEvidence.GetError().Message();

    const auto before = testScene.runtime->GetFrameDiagnostics().residency;
    ASSERT_EQ(before.cumulative.evictionsPerformed, 0U);
    ASSERT_GT(before.current.meshCount, 0U);
    ASSERT_GT(before.current.materialCount, 0U);
    ASSERT_GT(before.current.residentBytes, 0U);
    ASSERT_GE(before.current.textureCount, 4U)
        << "standard PBR fallback textures must be resident before pressure";
    ASSERT_GE(before.current.environmentCount, 1U)
        << "inert environment must be resident before pressure";

    for (std::uint64_t tick = 0; tick < kBelowAgeGateTicks; ++tick) {
        auto tickResult = RunEmptyRuntimeFrame(*testScene.lifecycle, *testScene.runtime);
        ASSERT_TRUE(tickResult.IsOk()) << tickResult.GetError().Message();
    }
    const auto belowAgeGate = testScene.runtime->GetFrameDiagnostics().residency;
    EXPECT_EQ(belowAgeGate.appliedFrameIndex, before.appliedFrameIndex + kBelowAgeGateTicks);
    EXPECT_EQ(belowAgeGate.cumulative.evictionsPerformed, 0U)
        << "residency records must survive below kMinimumEvictionAgeFrames";
    EXPECT_EQ(belowAgeGate.current.meshCount, before.current.meshCount);
    EXPECT_EQ(belowAgeGate.current.materialCount, before.current.materialCount);
    EXPECT_EQ(belowAgeGate.current.residentBytes, before.current.residentBytes);

    for (std::uint64_t tick = 0; tick < kPressureAgeGateTicks; ++tick) {
        auto tickResult = RunEmptyRuntimeFrame(*testScene.lifecycle, *testScene.runtime);
        ASSERT_TRUE(tickResult.IsOk()) << tickResult.GetError().Message();
    }
    const auto after = testScene.runtime->GetFrameDiagnostics().residency;
    EXPECT_EQ(after.appliedFrameIndex,
              before.appliedFrameIndex + kBelowAgeGateTicks + kPressureAgeGateTicks);

    EXPECT_GE(after.current.environmentCount, 1U)
        << "inert environment is hard-pinned against memory pressure";
    EXPECT_EQ(after.current.environmentBytes, before.current.environmentBytes);
    EXPECT_GE(after.current.textureCount, 4U)
        << "explicit fallback textures are hard-pinned against memory pressure";
    EXPECT_EQ(after.current.textureBytes, before.current.textureBytes);

    if (expectEviction) {
        EXPECT_GT(after.cumulative.evictionsPerformed, 0U);
        EXPECT_GT(after.cumulative.evictedBytes, 0U);
        EXPECT_LT(after.current.meshCount, before.current.meshCount);
        EXPECT_LT(after.current.materialCount, before.current.materialCount);
        EXPECT_LT(after.current.residentBytes, before.current.residentBytes);
    } else {
        EXPECT_EQ(after.cumulative.evictionsPerformed, 0U)
            << "Normal pressure must not evict aged residency records";
        EXPECT_EQ(after.current.meshCount, before.current.meshCount);
        EXPECT_EQ(after.current.materialCount, before.current.materialCount);
        EXPECT_EQ(after.current.residentBytes, before.current.residentBytes);
    }

    const std::string comparisonMetadata = "{\n"
                                           "  \"schemaVersion\": 1,\n"
                                           "  \"comparison\": \"residency-pressure-eviction\",\n"
                                           "  \"pressureLevel\": \"" +
                                           std::string(expectEviction ? "Warning" : "Normal") +
                                           "\",\n"
                                           "  \"belowAgeGateTicks\": " +
                                           std::to_string(kBelowAgeGateTicks) +
                                           ",\n"
                                           "  \"pressureAgeGateTicks\": " +
                                           std::to_string(kPressureAgeGateTicks) +
                                           ",\n"
                                           "  \"evictionsPerformed\": " +
                                           std::to_string(after.cumulative.evictionsPerformed) +
                                           ",\n"
                                           "  \"evictedBytes\": " +
                                           std::to_string(after.cumulative.evictedBytes) +
                                           ",\n"
                                           "  \"residentBytesBefore\": " +
                                           std::to_string(before.current.residentBytes) +
                                           ",\n"
                                           "  \"residentBytesAfter\": " +
                                           std::to_string(after.current.residentBytes) +
                                           "\n"
                                           "}\n";
    auto comparisonEvidence = evidence.WriteText("metadata/comparison.json", comparisonMetadata);
    ASSERT_TRUE(comparisonEvidence.IsOk()) << comparisonEvidence.GetError().Message();
    auto evidenceReady = evidence.MarkEvidenceReady();
    ASSERT_TRUE(evidenceReady.IsOk()) << evidenceReady.GetError().Message();

    auto shutdown = testScene.Shutdown();
    EXPECT_TRUE(shutdown.IsOk()) << shutdown.GetError().Message();
    auto evidenceCompleted = evidence.MarkCompleted();
    EXPECT_TRUE(evidenceCompleted.IsOk()) << evidenceCompleted.GetError().Message();
}

void RunLitAndWireframeCapture() {
    duct::tests::rendering::RequiredValidationDiagnosticsGuard validation;
    auto setup = duct::tests::rendering::CreateGpuWindowTestContext(
        {.windowTitle = "Forward view shading",
         .width = 128,
         .height = 128,
         .validationPolicy = duct::rhi::ValidationPolicy::Required,
         .preferredBackend = kBackend,
         .surfaceIntent = kSurfaceIntent});
    if (setup.status == duct::tests::rendering::GpuWindowSetupStatus::Skip) {
        GTEST_SKIP() << setup.message;
    }
    ASSERT_EQ(setup.status, duct::tests::rendering::GpuWindowSetupStatus::Ready) << setup.message;
    auto& device = *setup.context.device;
    validation.Arm(device, kBackend);
    if (!device.GetFeatureProfile().supportsWireframeFill) {
        GTEST_SKIP() << "device does not enable wireframe fill";
    }
    duct::tests::rendering::ForwardGpuScene scene;
    const AssetId meshId{0x3101, 0};
    const AssetId materialId{0x3102, 0};
    RegisterMesh(scene.resources, scene.assets, meshId, "/test/triangle.mesh",
                 MeshResource({{{-0.8F, -0.7F, 0}, {0, 0, 1}, {0, 0}, {1, 0, 0, 1}},
                               {{0.8F, -0.7F, 0}, {0, 0, 1}, {1, 0}, {1, 0, 0, 1}},
                               {{0, 0.8F, 0}, {0, 0, 1}, {0.5F, 1}, {1, 0, 0, 1}}},
                              {0, 1, 2}, std::vector<MeshResource::SubMesh>{{0, 3, 0}}));
    RegisterMaterial(scene.resources, scene.assets, materialId, "/test/triangle.material",
                     {1, 0, 0, 1}, MaterialAlphaMode::Opaque);
    AddAmbientOnlyLight(scene.scene, scene.world);
    AddRenderable(scene.scene, scene.world, meshId, materialId, 0);
    duct::render_runtime::CreateOptions options;
    options.output = duct::render_runtime::ViewportOutput::ViewportTexture;
    options.environmentPolicy = duct::render_runtime::EnvironmentPolicy::AllowNoEnvironment;
    auto started = scene.Start(setup.context, DUCT_SHADER_DIR, options, kRenderOwner);
    ASSERT_TRUE(started.IsOk()) << started.GetError().Message();
    auto camera = MakeExternalCameraView();
    ASSERT_TRUE(camera.IsOk()) << camera.GetError().Message();
    std::vector<duct::render_runtime::ViewRequest> views{
        {.outputId = {"forward_transparency.viewport"},
         .camera = duct::render_runtime::ViewExternalCamera{camera.Unwrap()},
         .extent = {kCaptureWidth, kCaptureHeight},
         .enableDepthNormalPrepass = true},
        {.outputId = {"forward_transparency.wireframe"},
         .camera = duct::render_runtime::ViewExternalCamera{camera.Unwrap()},
         .shading = duct::render_runtime::ViewWireframeShading{{0, 1, 0, 1}},
         .extent = {kCaptureWidth, kCaptureHeight}}};
    auto lit = RenderAndReadViewport(
        *setup.context.platform, device, setup.context.primaryPresentationTarget, *scene.runtime,
        *scene.lifecycle, camera.Unwrap(), {}, views, nullptr, {}, nullptr, {},
        [&](duct::frame_graph::Graph& graph) -> duct::Result<void> {
            EXPECT_TRUE(scene.runtime->GetPublishedSceneViewNormal(views[0].outputId).has_value());
            EXPECT_FALSE(scene.runtime->GetPublishedSceneViewNormal(views[1].outputId).has_value());
            EXPECT_TRUE(
                std::ranges::none_of(graph.GetBuilder().GetDeclarations(), [&](const auto& pass) {
                    return pass.name == "scene_depth_normal/" + views[1].outputId.value;
                }));
            return duct::Result<void>::Ok();
        });
    ASSERT_TRUE(lit.IsOk()) << lit.GetError().Message();
    auto wireframe = ReadViewportColor(device, *scene.runtime, views[1].outputId);
    ASSERT_TRUE(wireframe.IsOk()) << wireframe.GetError().Message();
    const auto clear = ReadPixel(lit.Unwrap(), 0, 0);
    const auto litCenter = ReadPixel(lit.Unwrap(), 64, 64);
    const auto wireframeCenter = ReadPixel(wireframe.Unwrap(), 64, 64);
    EXPECT_NE(litCenter.r, clear.r);
    // One UNorm8 step allows rounding of the same tonemapped clear through the HDR target.
    EXPECT_NEAR(wireframeCenter.r, clear.r, 1);
    EXPECT_NEAR(wireframeCenter.g, clear.g, 1);
    EXPECT_NEAR(wireframeCenter.b, clear.b, 1);
    EXPECT_EQ(wireframeCenter.a, 255);
    std::size_t greenPixels = 0;
    for (std::uint32_t y = 0; y < kCaptureHeight; ++y) {
        for (std::uint32_t x = 0; x < kCaptureWidth; ++x) {
            const auto pixel = ReadPixel(wireframe.Unwrap(), x, y);
            if (pixel.g > pixel.r + 32 && pixel.g > pixel.b + 32) {
                ++greenPixels;
            }
        }
    }
    EXPECT_GE(greenPixels, 32U);
    auto stopped = scene.Shutdown();
    EXPECT_TRUE(stopped.IsOk()) << stopped.GetError().Message();
}

void RunMaterialRasterizationCapture() {
    duct::tests::rendering::RequiredValidationDiagnosticsGuard validation;
    auto setup = duct::tests::rendering::CreateGpuWindowTestContext(
        {.windowTitle = "Forward material rasterization",
         .width = 128,
         .height = 128,
         .validationPolicy = duct::rhi::ValidationPolicy::Required,
         .preferredBackend = kBackend,
         .surfaceIntent = kSurfaceIntent});
    if (setup.status == duct::tests::rendering::GpuWindowSetupStatus::Skip) {
        GTEST_SKIP() << setup.message;
    }
    ASSERT_EQ(setup.status, duct::tests::rendering::GpuWindowSetupStatus::Ready) << setup.message;
    auto& device = *setup.context.device;
    validation.Arm(device, kBackend);
    struct Case {
        const char* name;
        bool doubleSided;
        bool backView;
        float scaleX;
        MaterialAlphaMode alphaMode;
        float alpha;
        bool visible;
        float emissive = 0;
    };
    const std::array cases{
        Case{"front single", false, false, 1, MaterialAlphaMode::Opaque, 1, true},
        Case{"back single", false, true, 1, MaterialAlphaMode::Opaque, 1, false},
        Case{"back double", true, true, 1, MaterialAlphaMode::Opaque, 1, true},
        Case{"mirrored single", false, false, -1, MaterialAlphaMode::Opaque, 1, true},
        Case{"mirrored back double", true, true, -1, MaterialAlphaMode::Opaque, 1, true},
        Case{"mask below", false, false, 1, MaterialAlphaMode::Mask, 0.25F, false},
        Case{"mask above", false, false, 1, MaterialAlphaMode::Mask, 0.75F, true},
        Case{"emissive without texture", false, false, 1, MaterialAlphaMode::Opaque, 1, true, 4},
        Case{"blend formula", false, false, 1, MaterialAlphaMode::Blend, 0.25F, true, 4},
    };
    Rgba8 frontColor{};
    for (const auto& test : cases) {
        SCOPED_TRACE(test.name);
        duct::tests::rendering::ForwardGpuScene scene;
        const AssetId meshId{0x4101, 0};
        const AssetId materialId{0x4102, 0};
        RegisterMesh(scene.resources, scene.assets, meshId, "/test/quad.mesh",
                     MakeQuadMesh(-0.8F, 0.8F, -0.8F, 0.8F));
        auto material = scene.resources.RegisterLoaded<MaterialResource>(
            "/test/raster.material",
            MaterialResource({1, 0, 0, test.alpha}, 0, 1, 0, {test.emissive, 0, 0}, {},
                             test.alphaMode, 0.5F, test.doubleSided));
        ASSERT_TRUE(material.IsOk());
        ASSERT_TRUE(scene.assets
                        .RegisterAsset(materialId, "/test/raster.material",
                                       duct::resource::Traits<MaterialResource>::GetTypeHash())
                        .IsOk());
        auto entity = scene.scene.CreateEntity();
        ASSERT_TRUE(entity.IsOk());
        duct::scene::Transform transform;
        transform.scale = {test.scaleX, 1, 1};
        ASSERT_TRUE(scene.scene.SetTransform(entity.Unwrap(), transform).IsOk());
        auto renderer = scene.world.AddComponent<duct::scene::MeshRenderer>(entity.Unwrap());
        ASSERT_TRUE(renderer.IsOk());
        renderer.Unwrap().get().meshRef.assetId = meshId;
        renderer.Unwrap().get().materials = {duct::resource::Ref<MaterialResource>{materialId}};
        auto lightEntity = scene.scene.CreateEntity();
        ASSERT_TRUE(lightEntity.IsOk());
        auto light = scene.world.AddComponent<duct::scene::DirectionalLight>(lightEntity.Unwrap());
        ASSERT_TRUE(light.IsOk());
        duct::scene::Transform lightPose;
        lightPose.rotation =
            duct::math::TryFromToRotation({0, 0, -1}, {0, 0, test.backView ? -1.0F : 1.0F})
                .Unwrap();
        ASSERT_TRUE(scene.scene.SetTransform(lightEntity.Unwrap(), lightPose).IsOk());
        light.Unwrap().get().color = {1, 1, 1};
        light.Unwrap().get().intensity = test.emissive > 0 ? 0.0F : 2.0F;
        light.Unwrap().get().ambientStrength = 0;
        duct::render_runtime::CreateOptions options;
        options.output = duct::render_runtime::ViewportOutput::ViewportTexture;
        options.environmentPolicy = duct::render_runtime::EnvironmentPolicy::AllowNoEnvironment;
        auto started = scene.Start(setup.context, DUCT_SHADER_DIR, options, kRenderOwner);
        ASSERT_TRUE(started.IsOk()) << started.GetError().Message();
        auto camera = MakeExternalCameraView();
        ASSERT_TRUE(camera.IsOk());
        if (test.backView) {
            camera.Unwrap().cameraPosition = {0, 0, -5};
            camera.Unwrap().viewMatrix =
                float4x4::TryLookAt({0, 0, -5}, {0, 0, 0}, {0, 1, 0}).Unwrap();
            camera.Unwrap().viewProjectionMatrix =
                camera.Unwrap().projectionMatrix * camera.Unwrap().viewMatrix;
        }
        auto image = RenderAndReadViewport(
            *setup.context.platform, device, setup.context.primaryPresentationTarget,
            *scene.runtime, *scene.lifecycle, camera.Unwrap(), {},
            {{.outputId = {"forward_transparency.viewport"},
              .camera = duct::render_runtime::ViewExternalCamera{camera.Unwrap()},
              .extent = {kCaptureWidth, kCaptureHeight},
              .clearColor = {0, 0, 0.25F, 1}}});
        ASSERT_TRUE(image.IsOk()) << image.GetError().Message();
        const auto center = ReadPixel(image.Unwrap(), 64, 64);
        const auto clear = ReadPixel(image.Unwrap(), 0, 0);
        if (test.visible) {
            EXPECT_GT(center.r, clear.r + 80);
            if (test.name == std::string_view{"front single"}) {
                frontColor = center;
            } else if (test.alphaMode == MaterialAlphaMode::Blend) {
                // HDR red = 4 * .25 = 1; blue = .25 * (1 - .25) = .1875.
                // ACES + UNorm8 gives (205, 0, 71); two steps cover half-float/UNorm rounding.
                EXPECT_NEAR(center.r, 205, 2);
                EXPECT_NEAR(center.g, 0, 2);
                EXPECT_NEAR(center.b, 71, 2);
            } else if (test.emissive > 0) {
                EXPECT_NEAR(center.r, 248, 1) << "HDR emission 4 must survive a null texture slot";
                EXPECT_EQ(center.g, 0);
                EXPECT_EQ(center.b, 0);
            } else {
                // Two UNorm8 steps cover raster/lighting rounding, not a missing back-face flip.
                EXPECT_NEAR(center.r, frontColor.r, 2);
                EXPECT_NEAR(center.g, frontColor.g, 2);
                EXPECT_NEAR(center.b, frontColor.b, 2);
            }
        } else {
            EXPECT_NEAR(center.r, clear.r, 1);
            EXPECT_NEAR(center.g, clear.g, 1);
            EXPECT_NEAR(center.b, clear.b, 1);
        }
        EXPECT_TRUE(scene.Shutdown().IsOk());
    }
}

void RunMaterialSamplingCapture() {
    using duct::resource::TextureResource;
    duct::tests::rendering::RequiredValidationDiagnosticsGuard validation;
    auto setup = duct::tests::rendering::CreateGpuWindowTestContext(
        {.windowTitle = "Forward texture sampling",
         .width = 128,
         .height = 128,
         .validationPolicy = duct::rhi::ValidationPolicy::Required,
         .preferredBackend = kBackend,
         .surfaceIntent = kSurfaceIntent});
    if (setup.status == duct::tests::rendering::GpuWindowSetupStatus::Skip) {
        GTEST_SKIP() << setup.message;
    }
    ASSERT_EQ(setup.status, duct::tests::rendering::GpuWindowSetupStatus::Ready) << setup.message;
    auto& device = *setup.context.device;
    validation.Arm(device, kBackend);
    const auto capture =
        [&](MeshResource mesh, TextureResource texture, duct::resource::TextureSampling sampling,
            const duct::scene::CameraView& camera) -> duct::Result<ViewportReadback> {
        duct::tests::rendering::ForwardGpuScene scene;
        const AssetId meshId{0x5101, 0}, materialId{0x5102, 0}, textureId{0x5103, 0};
        DUCT_TRY_ASSIGN(auto meshHandle, scene.resources.RegisterLoaded<MeshResource>(
                                             "/test/sampling.mesh", std::move(mesh)));
        (void)meshHandle;
        DUCT_TRY(scene.assets.RegisterAsset(meshId, "/test/sampling.mesh",
                                            duct::resource::Traits<MeshResource>::GetTypeHash()));
        DUCT_TRY_ASSIGN(auto textureHandle, scene.resources.RegisterLoaded<TextureResource>(
                                                "/test/sampling.texture", std::move(texture)));
        (void)textureHandle;
        DUCT_TRY(
            scene.assets.RegisterAsset(textureId, "/test/sampling.texture",
                                       duct::resource::Traits<TextureResource>::GetTypeHash()));
        duct::resource::MaterialTextureSlots slots;
        slots.emissiveMap.texture.assetId = textureId;
        slots.emissiveMap.sampling = sampling;
        DUCT_TRY_ASSIGN(auto materialHandle,
                        scene.resources.RegisterLoaded<MaterialResource>(
                            "/test/sampling.material",
                            MaterialResource({0, 0, 0, 1}, 0, 1, 0, {1, 1, 1}, slots)));
        (void)materialHandle;
        DUCT_TRY(
            scene.assets.RegisterAsset(materialId, "/test/sampling.material",
                                       duct::resource::Traits<MaterialResource>::GetTypeHash()));
        AddRenderable(scene.scene, scene.world, meshId, materialId, 0);
        duct::render_runtime::CreateOptions options;
        options.output = duct::render_runtime::ViewportOutput::ViewportTexture;
        options.environmentPolicy = duct::render_runtime::EnvironmentPolicy::AllowNoEnvironment;
        DUCT_TRY(scene.Start(setup.context, DUCT_SHADER_DIR, options, kRenderOwner));
        DUCT_TRY_ASSIGN(
            auto image,
            RenderAndReadViewport(*setup.context.platform, device,
                                  setup.context.primaryPresentationTarget, *scene.runtime,
                                  *scene.lifecycle, camera, {},
                                  {{.outputId = {"forward_transparency.viewport"},
                                    .camera = duct::render_runtime::ViewExternalCamera{camera},
                                    .extent = {kCaptureWidth, kCaptureHeight},
                                    .clearColor = {0, 0, 0, 1}}}));
        DUCT_TRY(scene.Shutdown());
        return duct::Result<ViewportReadback>::Ok(std::move(image));
    };
    const auto checker = [] {
        std::vector<std::byte> bytes;
        for (std::uint32_t size = 512; size > 0; size /= 2) {
            for (std::uint32_t y = 0; y < size; ++y)
                for (std::uint32_t x = 0; x < size; ++x) {
                    const auto value = static_cast<unsigned char>(
                        size == 512 ? (((x / 2 + y / 2) % 2) * 255) : 188);
                    for (int channel = 0; channel < 3; ++channel)
                        bytes.push_back(std::byte{value});
                    bytes.push_back(std::byte{255});
                }
        }
        return TextureResource(512, 512, duct::resource::TextureFormat::R8G8B8A8_SRGB,
                               std::move(bytes), 10);
    };
    const auto plane = [] {
        return MeshResource({{{-6, 0, 4}, {0, 1, 0}, {0, 0}, {1, 0, 0, 1}},
                             {{6, 0, 4}, {0, 1, 0}, {64, 0}, {1, 0, 0, 1}},
                             {{6, 0, -40}, {0, 1, 0}, {64, 256}, {1, 0, 0, 1}},
                             {{-6, 0, -40}, {0, 1, 0}, {0, 256}, {1, 0, 0, 1}}},
                            {0, 1, 2, 0, 2, 3}, std::vector<MeshResource::SubMesh>{{0, 6, 0}});
    };
    auto cameraResult = MakeExternalCameraView();
    ASSERT_TRUE(cameraResult.IsOk());
    auto camera = cameraResult.Unwrap();
    camera.cameraPosition = {0, 3, 6};
    camera.viewMatrix = float4x4::TryLookAt({0, 3, 6}, {0, 0, -15}, {0, 1, 0}).Unwrap();
    camera.projectionMatrix = float4x4::TryPerspective(0.785398163F, 1, 0.1F, 100).Unwrap();
    camera.viewProjectionMatrix = camera.projectionMatrix * camera.viewMatrix;
    duct::resource::TextureSampling mip0Sampling;
    mip0Sampling.sampler.minFilter = duct::resource::TextureMinFilter::Linear;
    auto mip0 = capture(plane(), checker(), mip0Sampling, camera);
    ASSERT_TRUE(mip0.IsOk()) << mip0.GetError().Message();
    auto mip = capture(plane(), checker(), {}, camera);
    ASSERT_TRUE(mip.IsOk()) << mip.GetError().Message();
    const auto variance = [](const ViewportReadback& image) {
        double sum = 0, squared = 0;
        std::size_t count = 0;
        for (std::uint32_t y = 55; y < 85; ++y)
            for (std::uint32_t x = 48; x < 80; ++x) {
                const double value = ReadPixel(image, x, y).r;
                sum += value;
                squared += value * value;
                ++count;
            }
        return squared / static_cast<double>(count) - std::pow(sum / static_cast<double>(count), 2);
    };
    const double mip0Variance = variance(mip0.Unwrap());
    const double mipVariance = variance(mip.Unwrap());
    std::printf("[sampling] mip0 variance=%.6f mip variance=%.6f\n", mip0Variance, mipVariance);
    // The region is inside the distant slanted plane. A flat/blank draw cannot satisfy
    // the first threshold; using mip 0 for both draws cannot satisfy the reduction.
    EXPECT_GT(mip0Variance, 100.0);
    EXPECT_LT(mipVariance, mip0Variance * 0.2);

    std::vector<std::byte> quadrants;
    for (int y = 0; y < 4; ++y)
        for (int x = 0; x < 4; ++x) {
            quadrants.push_back(std::byte{static_cast<unsigned char>(x < 2 ? 255 : 0)});
            quadrants.push_back(std::byte{static_cast<unsigned char>(y < 2 ? 255 : 0)});
            quadrants.push_back(std::byte{0});
            quadrants.push_back(std::byte{255});
        }
    duct::resource::TextureSampling transformed;
    transformed.sampler.magFilter = duct::resource::TextureFilter::Nearest;
    transformed.sampler.minFilter = duct::resource::TextureMinFilter::Nearest;
    transformed.transform = {.offset = {0.2F, 0.1F}, .rotation = 0.7F, .scale = {1.5F, 0.75F}};
    auto front = MakeExternalCameraView();
    ASSERT_TRUE(front.IsOk());
    auto image = capture(
        MakeQuadMesh(-0.8F, 0.8F, -0.8F, 0.8F),
        TextureResource(4, 4, duct::resource::TextureFormat::R8G8B8A8_SRGB, std::move(quadrants)),
        transformed, front.Unwrap());
    ASSERT_TRUE(image.IsOk()) << image.GetError().Message();
    for (std::uint32_t y : {32U, 48U, 64U, 80U, 96U})
        for (std::uint32_t x : {32U, 48U, 64U, 80U, 96U}) {
            const float u = (2 * (static_cast<float>(x) + 0.5F) / 128 - 1 + 0.8F) / 1.6F;
            const float v = (1 - 2 * (static_cast<float>(y) + 0.5F) / 128 + 0.8F) / 1.6F;
            const float tx = 0.2F + std::cos(0.7F) * 1.5F * u - std::sin(0.7F) * 0.75F * v;
            const float ty = 0.1F + std::sin(0.7F) * 1.5F * u + std::cos(0.7F) * 0.75F * v;
            const bool red = tx - std::floor(tx) < 0.5F;
            const bool green = ty - std::floor(ty) < 0.5F;
            const auto actual = ReadPixel(image.Unwrap(), x, y);
            // ACES(1)*255 = 204.97, two UNorm8 steps cover raster/half-float rounding.
            EXPECT_NEAR(actual.r, red ? 205 : 0, 2) << x << "," << y;
            EXPECT_NEAR(actual.g, green ? 205 : 0, 2) << x << "," << y;
            EXPECT_NEAR(actual.b, 0, 2);
        }
    // Explicit nearest must survive automatic mip/aniso policy all the way through the native
    // backend. Magnification uses mip 0, so lower levels cannot explain a blurred result.
    for (const auto minFilter : {duct::resource::TextureMinFilter::NearestMipmapLinear,
                                 duct::resource::TextureMinFilter::LinearMipmapLinear}) {
        auto sampling = transformed;
        sampling.sampler.minFilter = minFilter;
        std::vector<std::byte> pixels;
        for (std::uint32_t y = 0; y < 4; ++y)
            for (std::uint32_t x = 0; x < 4; ++x) {
                pixels.push_back(x < 2 ? std::byte{255} : std::byte{0});
                pixels.push_back(y < 2 ? std::byte{255} : std::byte{0});
                pixels.push_back(std::byte{0});
                pixels.push_back(std::byte{255});
            }
        pixels.resize(84, std::byte{0});
        auto nearest = capture(MakeQuadMesh(-0.8F, 0.8F, -0.8F, 0.8F),
                               TextureResource(4, 4, duct::resource::TextureFormat::R8G8B8A8_SRGB,
                                               std::move(pixels), 3),
                               sampling, front.Unwrap());
        ASSERT_TRUE(nearest.IsOk()) << nearest.GetError().Message();
        int maximumDifference = 0;
        for (std::uint32_t y = 20; y < 108; ++y)
            for (std::uint32_t x = 20; x < 108; ++x) {
                const auto actual = ReadPixel(nearest.Unwrap(), x, y);
                const auto expected = ReadPixel(image.Unwrap(), x, y);
                maximumDifference =
                    (std::max)({maximumDifference, std::abs(int(actual.r) - int(expected.r)),
                                std::abs(int(actual.g) - int(expected.g))});
            }
        EXPECT_LE(maximumDifference, 1);
    }
}

class ForwardMeshAttributes : public ::testing::Test {
  protected:
    virtual auto GpuBasedValidation() const noexcept -> bool { return true; }

    void SetUp() override {
        setup_.emplace(duct::tests::rendering::CreateGpuWindowTestContext(
            {.windowTitle = "Forward mesh attributes",
             .width = 128,
             .height = 128,
             .validationPolicy = duct::rhi::ValidationPolicy::Required,
             .preferredBackend = kBackend,
             .surfaceIntent = kSurfaceIntent,
             .enableGpuBasedValidation = GpuBasedValidation()}));
        if (setup_->status == duct::tests::rendering::GpuWindowSetupStatus::Skip)
            GTEST_SKIP() << setup_->message;
        ASSERT_EQ(setup_->status, duct::tests::rendering::GpuWindowSetupStatus::Ready)
            << setup_->message;
        validation_.Arm(*setup_->context.device, kBackend);
    }

    static constexpr AssetId kTextureId{0x7103, 0};

    auto Capture(MeshResource mesh, std::vector<MaterialResource> materials,
                 std::optional<duct::resource::TextureResource> texture = std::nullopt,
                 bool normalLighting = false, bool editorViewport = false)
        -> duct::Result<ViewportReadback> {
        auto& context = setup_->context;
        duct::tests::rendering::ForwardGpuScene scene;
        const AssetId meshId{0x7101, 0};
        DUCT_TRY_ASSIGN(auto meshHandle, scene.resources.RegisterLoaded<MeshResource>(
                                             "/test/attributes.mesh", std::move(mesh)));
        (void)meshHandle;
        DUCT_TRY(scene.assets.RegisterAsset(meshId, "/test/attributes.mesh",
                                            duct::resource::Traits<MeshResource>::GetTypeHash()));
        if (texture) {
            DUCT_TRY_ASSIGN(auto handle,
                            scene.resources.RegisterLoaded<duct::resource::TextureResource>(
                                "/test/attributes.texture", std::move(*texture)));
            (void)handle;
            DUCT_TRY(scene.assets.RegisterAsset(
                kTextureId, "/test/attributes.texture",
                duct::resource::Traits<duct::resource::TextureResource>::GetTypeHash()));
        }
        DUCT_TRY_ASSIGN(auto entity, scene.scene.CreateEntity());
        DUCT_TRY(scene.scene.SetTransform(entity, {}));
        DUCT_TRY_ASSIGN(auto renderer, scene.world.AddComponent<duct::scene::MeshRenderer>(entity));
        renderer.get().meshRef.assetId = meshId;
        for (std::size_t i = 0; i < materials.size(); ++i) {
            const AssetId id{0x7200 + i, 0};
            const auto path = "/test/attributes_" + std::to_string(i) + ".material";
            DUCT_TRY_ASSIGN(auto handle, scene.resources.RegisterLoaded<MaterialResource>(
                                             path, std::move(materials[i])));
            (void)handle;
            DUCT_TRY(scene.assets.RegisterAsset(
                id, path, duct::resource::Traits<MaterialResource>::GetTypeHash()));
            renderer.get().materials.push_back({id});
        }
        if (normalLighting) {
            DUCT_TRY_ASSIGN(auto light, scene.scene.CreateEntity());
            DUCT_TRY_ASSIGN(auto lighting,
                            scene.world.AddComponent<duct::scene::DirectionalLight>(light));
            duct::scene::Transform lightPose;
            lightPose.rotation = duct::math::TryFromToRotation({0, 0, -1}, {1, 0, 1}).Unwrap();
            DUCT_TRY(scene.scene.SetTransform(light, lightPose));
            lighting.get().intensity = 3;
            lighting.get().ambientStrength = .05F;
        } else {
            AddAmbientOnlyLight(scene.scene, scene.world);
        }
        duct::render_runtime::CreateOptions options;
        options.output = duct::render_runtime::ViewportOutput::ViewportTexture;
        options.environmentPolicy = duct::render_runtime::EnvironmentPolicy::AllowNoEnvironment;
        if (editorViewport)
            options = duct::editor::ViewportController::BuildScenePreviewCreateOptions();
        DUCT_TRY(scene.Start(context, DUCT_SHADER_DIR, options, kRenderOwner));
        DUCT_TRY_ASSIGN(auto camera, MakeExternalCameraView());
        DUCT_TRY_ASSIGN(auto image,
                        RenderAndReadViewport(
                            *context.platform, *context.device, context.primaryPresentationTarget,
                            *scene.runtime, *scene.lifecycle, camera, {},
                            {{.outputId = {"forward_transparency.viewport"},
                              .camera = duct::render_runtime::ViewExternalCamera{camera},
                              .extent = {kCaptureWidth, kCaptureHeight},
                              .clearColor = {0, 0, 0, 1}}}));
        DUCT_TRY(scene.Shutdown());
        return duct::Result<ViewportReadback>::Ok(std::move(image));
    }

    duct::tests::rendering::RequiredValidationDiagnosticsGuard validation_;
    std::optional<duct::tests::rendering::GpuWindowSetupResult> setup_;
};

class ForwardChunkedUploads : public ForwardMeshAttributes {
  protected:
    auto ConfigureUploadRuntime(std::uint64_t capacity) -> duct::Result<void> {
        using namespace duct;
        auto& context = setup_->context;
        DUCT_TRY_ASSIGN(
            auto runtime,
            gpu_runtime::Runtime::Create(
                {.device = context.device.get(),
                 .stagingRingCapacityBytes = capacity,
                 .uploadStagingAllocationProbe = [this, capacity](const rhi::BufferDesc& desc) {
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
    EXPECT_EQ(allocations_, 3U);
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
            peak_ = allocations_ = 0;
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

namespace ao_contract {
using namespace duct;
using namespace duct::rhi;

struct Sample {
    math::float4 albedo{1, 1, 1, 1};
    float roughness = 0.5F;
    float emissive = 0.0F;
    float ambient = 1.0F;
    bool specular = false;
    bool direct = false;
    bool screenAO = true;
    bool transparent = false;
    render::IndirectLightingView mode = render::IndirectLightingView::Normal;
};

struct Readback {
    std::vector<float> scalar;
    std::array<float, 3> grey;
};

class ForwardScreenOcclusion : public tests::rendering::RhiResourceContract {
  protected:
    void SetUp() override {
        auto setup = tests::rendering::CreateGpuWindowTestContext(
            {.windowTitle = "Forward screen occlusion",
             .width = 64,
             .height = 64,
             .validationPolicy = ValidationPolicy::Required,
             .preferredBackend = kBackend,
             .surfaceIntent = kSurfaceIntent});
        ASSERT_EQ(setup.status, tests::rendering::GpuWindowSetupStatus::Ready) << setup.message;
        auto& context = setup.context;
        ASSERT_TRUE(context.adapter.has_value());
        EXPECT_NE(context.adapter->type, AdapterType::Software);
        std::cout << "Forward AO adapter: " << context.adapter->name << '\n';
        context.gpuRuntime.reset();
        platform_ = std::move(context.platform);
        window_ = std::move(context.window);
        device_ = std::move(context.device);
        target_ = context.primaryPresentationTarget;
        diagnostics_.Arm(*device_, kBackend);
        if constexpr (kBackend == Backend::D3D12) {
            EXPECT_TRUE(device_->GetValidationDiagnostics()->CaptureReport().HasFacility(
                ValidationFacility::D3D12GpuBasedValidation));
        }
    }

    auto Render(std::span<const Sample> samples, std::size_t greyIndex) -> Result<Readback> {
        DUCT_TRY_ASSIGN(auto library, shader::Library::LoadFromPackageRoot(DUCT_SHADER_DIR));
        const auto load = [&](const char* variant, shader::Stage stage) {
            return library.FindVariantStage({{"scene_renderer.forward"}, variant, {"main"}}, stage,
                                            kBackend);
        };
        DUCT_TRY_ASSIGN(const auto vs, load("standard_pbr", shader::Stage::Vertex));
        DUCT_TRY_ASSIGN(const auto fs, load("indirect_debug", shader::Stage::Fragment));
        const auto module = [&](const shader::Package& pkg,
                                ShaderStage stage) -> Result<ShaderHandle> {
            DUCT_TRY_ASSIGN(auto handle,
                            device_->CreateShaderModule({.format = pkg.bytecode.format,
                                                         .stage = stage,
                                                         .bytecode = pkg.bytecode.bytes}));
            shaders_.push_back(handle);
            return Result<ShaderHandle>::Ok(handle);
        };
        DUCT_TRY_ASSIGN(const auto vertex, module(vs, ShaderStage::Vertex));
        DUCT_TRY_ASSIGN(const auto fragment, module(fs, ShaderStage::Fragment));
        auto reflection = fs.reflection;
        reflection.pushConstants = vs.reflection.pushConstants;
        const auto layout = shader::BuildPipelineLayoutDescriptor(reflection);
        constexpr std::array<std::string_view, 3> groups{"Frame", "Material", "Environment"};
        std::array<const shader::PipelineLayoutGroup*, groups.size()> schemas{};
        for (std::size_t i = 0; i < groups.size(); ++i) {
            const auto found = std::ranges::find_if(
                layout.groups, [&](const auto& group) { return group.group.value == groups[i]; });
            if (found == layout.groups.end())
                return Result<Readback>::Err(ErrorCode::InvalidData,
                                             "Missing Forward test bind group",
                                             ErrorSubsystem::Rendering);
            schemas[i] = &*found;
            std::vector<BindGroupLayoutEntry> entries;
            for (const auto& r : found->resources)
                entries.push_back(
                    {.binding = r.slot, .type = r.type, .stages = r.stages, .count = r.count});
            DUCT_TRY_ASSIGN(auto group, device_->CreateBindGroupLayout({.bindings = entries}));
            bindGroupLayouts_.push_back(group);
        }
        const PushConstantRange push{.stages = ShaderStageMask::Vertex, .size = 64};
        DUCT_TRY_ASSIGN(const auto bindings,
                        device_->CreatePipelineLayout({.bindGroupLayouts = bindGroupLayouts_,
                                                       .pushConstantRanges = {&push, 1}}));
        layouts_.push_back(bindings);
        constexpr std::array attributes{
            VertexAttributeDesc{.location = 0, .format = VertexFormat::Float32x3, .offset = 0},
            VertexAttributeDesc{.location = 1, .format = VertexFormat::Float32x3, .offset = 12},
            VertexAttributeDesc{.location = 2, .format = VertexFormat::Float32x2, .offset = 24},
            VertexAttributeDesc{.location = 3, .format = VertexFormat::Float32x4, .offset = 32},
            VertexAttributeDesc{.location = 4, .format = VertexFormat::Float32x2, .offset = 48},
            VertexAttributeDesc{.location = 5, .format = VertexFormat::Float32x4, .offset = 56}};
        const VertexBufferLayoutDesc vertexLayout{.stride = 72, .attributes = attributes};
        const auto createPipeline = [&](Format format) -> Result<PipelineHandle> {
            DUCT_TRY_ASSIGN(auto pipeline,
                            device_->CreateGraphicsPipeline({.vertexShader = vertex,
                                                             .fragmentShader = fragment,
                                                             .pipelineLayout = bindings,
                                                             .colorAttachmentFormat = format,
                                                             .vertexBuffers = {&vertexLayout, 1},
                                                             .cullMode = CullMode::None}));
            pipelines_.push_back(pipeline);
            return Result<PipelineHandle>::Ok(pipeline);
        };
        constexpr auto scalarFormat = Format::R32_SFloat;
        constexpr auto rgbFormat = Format::R16G16B16A16_SFloat;
        DUCT_TRY_ASSIGN(const auto scalarPipeline, createPipeline(scalarFormat));
        DUCT_TRY_ASSIGN(const auto rgbPipeline, createPipeline(rgbFormat));

        const auto width = static_cast<std::uint32_t>(samples.size());
        const auto alignment = device_->GetFeatureProfile().limits.bufferCopyRowPitchAlignment;
        const auto pitch =
            static_cast<std::uint32_t>((width * 4 + alignment - 1) / alignment * alignment);
        const auto staging = Buffer({.size = pitch,
                                     .usage = BufferUsage::TransferSrc,
                                     .memoryUsage = MemoryUsage::CpuToGpu});
        const auto texture = [&](const TextureDesc& desc) -> Result<TextureHandle> {
            DUCT_TRY_ASSIGN(auto handle, device_->CreateTexture(desc));
            textures_.push_back(handle);
            return Result<TextureHandle>::Ok(handle);
        };
        const auto sampled = [&](std::uint32_t rgba, std::uint32_t columns = 1,
                                 bool cube = false) -> Result<TextureHandle> {
            DUCT_TRY_ASSIGN(auto handle,
                            texture({.width = columns,
                                     .height = 1,
                                     .arrayLayers = cube ? 6U : 1U,
                                     .format = Format::R8G8B8A8_UNorm,
                                     .dimension = cube ? TextureDimension::TextureCube
                                                       : TextureDimension::Texture2D,
                                     .usage = TextureUsage::Sampled | TextureUsage::TransferDst}));
            const std::vector pixels(columns, rgba);
            DUCT_TRY(device_->WriteBuffer(staging, 0, std::as_bytes(std::span{pixels})));
            for (std::uint32_t face = 0; face < (cube ? 6U : 1U); ++face)
                DUCT_TRY(device_->CopyBufferToTexture(staging, handle,
                                                      {.bufferRowLength = pitch / 4,
                                                       .subresource = {0, face},
                                                       .width = columns,
                                                       .height = 1}));
            return Result<TextureHandle>::Ok(handle);
        };
        DUCT_TRY_ASSIGN(const auto white, sampled(0xffffffffU));
        DUCT_TRY_ASSIGN(const auto ao, sampled(0xff000099U));
        DUCT_TRY_ASSIGN(const auto gtao, sampled(0xff000066U, width));
        DUCT_TRY_ASSIGN(const auto blackCube, sampled(0xff000000U, 1, true));
        DUCT_TRY_ASSIGN(const auto whiteCube, sampled(0xffffffffU, 1, true));
        DUCT_TRY_ASSIGN(const auto lut, sampled(0xff00ff00U)); // Specular BRDF is f*0+1.
        DUCT_TRY_ASSIGN(const auto sampler,
                        device_->CreateSampler({.addressU = AddressMode::ClampToEdge,
                                                .addressV = AddressMode::ClampToEdge}));
        samplers_.push_back(sampler);
        const auto uniform = [&](const auto& value) -> Result<BufferHandle> {
            const auto buffer = Buffer(
                {.size = 256, .usage = BufferUsage::Uniform, .memoryUsage = MemoryUsage::CpuToGpu});
            DUCT_TRY(device_->WriteBuffer(buffer, 0, std::as_bytes(std::span{&value, 1})));
            return Result<BufferHandle>::Ok(buffer);
        };
        DUCT_TRY_ASSIGN(const auto zero, uniform(std::array<float, 64>{}));
        const auto group = [&](std::size_t index, BufferHandle ubo,
                               auto images) -> Result<BindGroupHandle> {
            DUCT_TRY_ASSIGN(auto handle, device_->AllocateBindGroup(bindGroupLayouts_[index]));
            bindGroups_.push_back(handle);
            std::vector<BindGroupWrite> writes;
            for (const auto& r : schemas[index]->resources) {
                auto& w = writes.emplace_back();
                w.bindGroup = handle;
                w.binding = r.slot;
                w.type = r.type;
                if (r.type == BindingType::UniformBuffer)
                    w.buffer = {.buffer = r.slot == 0 ? ubo : zero, .range = 256};
                else
                    w.image = {.texture = images(r.slot), .sampler = sampler};
            }
            DUCT_TRY(device_->UpdateBindGroup(writes));
            return Result<BindGroupHandle>::Ok(handle);
        };
        DUCT_TRY_ASSIGN(const auto environment, group(2, zero, [&](std::uint32_t slot) {
                            return slot == 3 ? whiteCube : (slot == 4 ? lut : blackCube);
                        }));

        std::vector<std::array<BindGroupHandle, 2>> draws;
        for (const auto& s : samples) {
            render_pipeline_forward::FrameUniforms frame;
            frame.cameraPosition = {std::sqrt(15.0F), 0, 1, 0}; // At clip centre NdotV = .25.
            frame.lightDirectionIntensity = {0, 0, 1, s.direct ? 1.0F : 0.0F};
            frame.lightColorAmbient = {1, 1, 1, s.specular || s.direct ? 0.0F : s.ambient};
            frame.environmentFlags[0] = s.specular ? 1U : 0U;
            frame.environmentFlags[1] = static_cast<std::uint32_t>(s.mode);
            frame.environmentFlags[3] =
                s.screenAO ? render_pipeline_forward::kHasScreenSpaceAO : 0U;
            std::array<math::float4, 14> material{};
            material[0] = s.albedo;
            material[1] = {s.emissive, s.emissive, s.emissive, 0.0F};
            material[2] = {0.0F, s.roughness, 1.0F, 0.0F};
            material[3].y = s.transparent ? 2.0F : 0.0F;
            DUCT_TRY_ASSIGN(const auto frameUbo, uniform(frame));
            DUCT_TRY_ASSIGN(const auto materialUbo, uniform(material));
            DUCT_TRY_ASSIGN(const auto f, group(0, frameUbo, [&](std::uint32_t slot) {
                                return slot == 7 ? gtao : white;
                            }));
            DUCT_TRY_ASSIGN(const auto m, group(1, materialUbo, [&](std::uint32_t slot) {
                                return slot == 5 ? ao : white;
                            }));
            draws.push_back({f, m});
        }
        std::array<std::array<float, 18>, 3> verts{};
        verts[0][0] = verts[0][1] = -1.0F;
        verts[1][0] = -1.0F;
        verts[1][1] = 3.0F;
        verts[2][0] = 3.0F;
        verts[2][1] = -1.0F;
        for (auto& v : verts) {
            v[5] = v[8] = v[11] = 1.0F;
            std::fill(v.begin() + 14, v.end(), 1.0F);
        }
        const auto mesh = Buffer({.size = sizeof(verts),
                                  .usage = BufferUsage::Vertex,
                                  .memoryUsage = MemoryUsage::CpuToGpu});
        DUCT_TRY(device_->WriteBuffer(mesh, 0, std::as_bytes(std::span{verts})));
        const auto readback = [&](std::uint32_t rowPitch) {
            return Buffer({.size = rowPitch,
                           .usage = BufferUsage::TransferDst,
                           .memoryUsage = MemoryUsage::GpuToCpu});
        };
        const auto target = [&](Format format, std::uint32_t columns) {
            return texture({.width = columns,
                            .height = 1,
                            .format = format,
                            .usage = TextureUsage::ColorAttachment | TextureUsage::TransferSrc,
                            .optimizedClearValue = TextureOptimizedClearValue{}});
        };
        const auto rgbPitch =
            static_cast<std::uint32_t>((8 + alignment - 1) / alignment * alignment);
        const auto scalarReadback = readback(pitch);
        const auto rgbReadback = readback(rgbPitch);
        DUCT_TRY_ASSIGN(const auto color, target(scalarFormat, width));
        DUCT_TRY_ASSIGN(const auto rgb, target(rgbFormat, 1));
        auto* cmd = BeginCommands();
        if (!cmd)
            return Result<Readback>::Err(ErrorCode::InvalidState,
                                         "AO fixture could not begin commands",
                                         ErrorSubsystem::Rendering);
        const auto model = math::float4x4::Identity();
        const auto record =
            [&](TextureHandle textureHandle, Format format, PipelineHandle pipeline,
                std::span<const std::array<BindGroupHandle, 2>> drawGroups) -> Result<void> {
            DUCT_TRY(cmd->BeginRendering(
                {.colorAttachment = {.target = {.kind = RenderingAttachmentTargetKind::Texture,
                                                .texture = textureHandle},
                                     .format = format,
                                     .finalState = ResourceState::CopySrc},
                 .renderWidth = static_cast<std::uint32_t>(drawGroups.size()),
                 .renderHeight = 1}));
            DUCT_TRY(cmd->SetPipeline(pipeline));
            DUCT_TRY(cmd->SetVertexBuffer(mesh));
            DUCT_TRY(cmd->SetBindGroup(2, bindings, environment));
            DUCT_TRY(cmd->PushConstants(bindings, ShaderStageMask::Vertex, 0,
                                        std::as_bytes(std::span{&model, 1})));
            for (std::uint32_t x = 0; x < drawGroups.size(); ++x) {
                DUCT_TRY(cmd->SetViewport({.x = static_cast<float>(x), .width = 1, .height = 1}));
                DUCT_TRY(
                    cmd->SetScissor({.x = static_cast<std::int32_t>(x), .width = 1, .height = 1}));
                DUCT_TRY(cmd->SetBindGroup(0, bindings, drawGroups[x][0]));
                DUCT_TRY(cmd->SetBindGroup(1, bindings, drawGroups[x][1]));
                DUCT_TRY(cmd->Draw(3));
            }
            return cmd->EndRendering();
        };
        DUCT_TRY(record(color, scalarFormat, scalarPipeline, draws));
        DUCT_TRY(cmd->CopyTextureToBuffer(color, scalarReadback, pitch));
        DUCT_TRY(record(rgb, rgbFormat, rgbPipeline, std::span{draws}.subspan(greyIndex, 1)));
        DUCT_TRY(cmd->CopyTextureToBuffer(rgb, rgbReadback, rgbPitch));
        DUCT_TRY_ASSIGN(const auto surface, device_->GetPresentationTargetInfo(target_));
        DUCT_TRY(cmd->BeginRendering(
            {.colorAttachment = {.target = {.kind =
                                                RenderingAttachmentTargetKind::PresentationTarget,
                                            .presentationTarget = target_},
                                 .format = surface.colorFormat,
                                 .finalState = ResourceState::Present},
             .renderWidth = surface.width,
             .renderHeight = surface.height}));
        DUCT_TRY(cmd->EndRendering());
        DUCT_TRY(cmd->End());
        auto submitted = device_->SubmitAndPresent(std::move(*batch_), *cmd);
        batch_.reset();
        DUCT_TRY(tests::rendering::ConsumeSubmitAndPresentOutcome(std::move(submitted)));
        device_->WaitIdle();
        Readback result{.scalar = std::vector<float>(width)};
        DUCT_TRY(device_->ReadBuffer(scalarReadback, 0,
                                     std::as_writable_bytes(std::span{result.scalar})));
        std::array<std::uint16_t, 4> half;
        DUCT_TRY(device_->ReadBuffer(rgbReadback, 0, std::as_writable_bytes(std::span{half})));
        for (std::size_t channel = 0; channel < result.grey.size(); ++channel)
            result.grey[channel] = math::HalfBitsToFloat(half[channel]);
        return Result<Readback>::Ok(std::move(result));
    }
};

TEST_F(ForwardScreenOcclusion, RealFragmentShaderReadbackSeparatesIndirectAndDirectTerms) {
    constexpr auto aoOnly = render::IndirectLightingView::AOOnly;
    // This diffuse input leaves room below the tolerance even with FP16 store truncation.
    constexpr float neutralAmbient = 0.75F;
    constexpr float neutralDiffuse = neutralAmbient * 0.5F;
    constexpr std::array samples{
        Sample{.mode = aoOnly},
        Sample{.screenAO = false, .mode = aoOnly},
        Sample{.transparent = true, .mode = aoOnly},
        Sample{.albedo = {1, 0, 0, 1}},
        Sample{.albedo = {0.5F, 0.5F, 0.5F, 1}, .ambient = neutralAmbient},
        Sample{.roughness = 0.2F, .specular = true},
        Sample{.roughness = 0.8F, .specular = true},
        Sample{.roughness = 0.8F, .specular = true, .screenAO = false},
        Sample{.direct = true},
        Sample{.direct = true, .screenAO = false},
        Sample{.emissive = 0.25F, .mode = render::IndirectLightingView::IndirectOff},
        Sample{.emissive = 0.25F,
               .screenAO = false,
               .mode = render::IndirectLightingView::IndirectOff},
    };
    const auto result = Render(samples, 4);
    ASSERT_TRUE(result.IsOk()) << FormatError(result.GetError());
    const auto& v = result.Unwrap().scalar;
    constexpr float tolerance = 2e-4F;
    EXPECT_NEAR(v[0], 0.4F, tolerance); // min(0.6, 0.4), not their product.
    EXPECT_NEAR(v[1], 0.6F, tolerance);
    EXPECT_EQ(v[2], v[1]);
    EXPECT_NEAR(v[3], 0.822968F, tolerance);
    EXPECT_NEAR(v[4] / neutralDiffuse, 0.590243F, tolerance);
    for (std::size_t channel = 0; channel < 3; ++channel)
        EXPECT_NEAR(result.Unwrap().grey[channel] / neutralDiffuse, 0.590243F, tolerance)
            << channel;
    EXPECT_NEAR(v[5], 0.270908F, tolerance);
    EXPECT_NEAR(v[6], 0.399822F, tolerance);
    EXPECT_NEAR(v[7], 0.6F, tolerance);
    EXPECT_GT(v[8], 0.01F);
    EXPECT_EQ(v[8], v[9]);
    EXPECT_FLOAT_EQ(v[10], 0.25F);
    EXPECT_EQ(v[10], v[11]);
    std::cout << "Forward AO FP32: min=" << v[0] << " red=" << v[3]
              << " grey=" << v[4] / neutralDiffuse << " smooth=" << v[5] << " rough=" << v[6]
              << " direct=" << v[8] << " emissive=" << v[10] << '\n';
    const auto& rgb = result.Unwrap().grey;
    std::cout << "Forward AO neutral RGB (RGBA16F): " << rgb[0] / neutralDiffuse << ' '
              << rgb[1] / neutralDiffuse << ' ' << rgb[2] / neutralDiffuse << '\n';
}
} // namespace ao_contract

class ForwardIndirectLighting : public ForwardMeshAttributes {
  protected:
    auto Prepare(std::uint8_t ao, bool direct = false, float3 emissive = {},
                 std::optional<std::uint16_t> irradiance = std::nullopt,
                 bool preserveSceneDepth = false, float3 albedo = {1, 1, 1}, float roughness = 1,
                 bool unitSpecular = false) -> duct::Result<void> {
        scene_ = std::make_unique<duct::tests::rendering::ForwardGpuScene>();
        auto& scene = *scene_;
        const AssetId meshId{0x8101, 0}, materialId{0x8102, 0}, aoId{0x8103, 0};
        RegisterMesh(scene.resources, scene.assets, meshId, "/indirect/quad.mesh",
                     MakeQuadMesh(-.75F, .75F, -.75F, .75F));
        const auto channel = static_cast<std::byte>(ao);
        DUCT_TRY_ASSIGN(
            [[maybe_unused]] auto aoHandle,
            scene.resources.RegisterLoaded<duct::resource::TextureResource>(
                "/indirect/ao.texture",
                duct::resource::TextureResource(1, 1, duct::resource::TextureFormat::R8G8B8A8_UNorm,
                                                {channel, channel, channel, std::byte{255}}, 1)));
        DUCT_TRY(scene.assets.RegisterAsset(
            aoId, "/indirect/ao.texture",
            duct::resource::Traits<duct::resource::TextureResource>::GetTypeHash()));
        duct::resource::MaterialTextureSlots slots;
        slots.occlusionMap.texture.assetId = aoId;
        DUCT_TRY_ASSIGN(
            [[maybe_unused]] auto materialHandle,
            scene.resources.RegisterLoaded<MaterialResource>(
                "/indirect/white.material", MaterialResource({albedo.x, albedo.y, albedo.z, 1}, 0,
                                                             roughness, 1, emissive, slots)));
        DUCT_TRY(
            scene.assets.RegisterAsset(materialId, "/indirect/white.material",
                                       duct::resource::Traits<MaterialResource>::GetTypeHash()));
        AddRenderable(scene.scene, scene.world, meshId, materialId, 0);
        DUCT_TRY_ASSIGN(auto light, scene.scene.CreateEntity());
        duct::scene::Transform pose;
        pose.rotation = duct::math::TryFromToRotation({0, 0, -1}, {0, 0, 1}).Unwrap();
        DUCT_TRY(scene.scene.SetTransform(light, pose));
        DUCT_TRY_ASSIGN(auto lighting,
                        scene.world.AddComponent<duct::scene::DirectionalLight>(light));
        lighting.get().intensity = direct ? 2.0F : 0.0F;
        lighting.get().ambientStrength = .4F;
        if (irradiance) {
            duct::resource::EnvironmentResourceDesc desc;
            desc.envCubemapSize = desc.irradianceSize = desc.prefilterSize = 1;
            desc.envCubemapMipLevels = desc.prefilterMipLevels = 1;
            desc.envCubemapPixels.resize(48);
            desc.prefilterPixels.resize(48);
            if (unitSpecular) {
                for (std::size_t highByte = 1; highByte < desc.prefilterPixels.size();
                     highByte += 2)
                    desc.prefilterPixels[highByte] = std::byte{0x3c}; // FP16 1.0
            }
            for (int face = 0; face != 6; ++face) {
                for (int component = 0; component != 4; ++component) {
                    const std::uint16_t value = component == 3 ? 0x3c00 : *irradiance;
                    desc.irradiancePixels.push_back(static_cast<std::byte>(value & 255));
                    desc.irradiancePixels.push_back(static_cast<std::byte>(value >> 8));
                }
            }
            DUCT_TRY_ASSIGN(auto environment,
                            duct::resource::CreateEnvironmentResource(std::move(desc)));
            const AssetId environmentId = duct::scene_renderer::kDefaultEnvironmentAssetId;
            DUCT_TRY_ASSIGN([[maybe_unused]] auto environmentHandle,
                            scene.resources.RegisterLoaded<duct::resource::EnvironmentResource>(
                                "/indirect/environment.ductenv", std::move(environment)));
            DUCT_TRY(scene.assets.RegisterAsset(
                environmentId, "/indirect/environment.ductenv",
                duct::resource::Traits<duct::resource::EnvironmentResource>::GetTypeHash()));
            DUCT_TRY_ASSIGN([[maybe_unused]] auto lutHandle,
                            scene.resources.RegisterLoaded<duct::resource::TextureResource>(
                                "/indirect/brdf.texture",
                                duct::resource::TextureResource(
                                    1, 1, duct::resource::TextureFormat::R16G16_SFloat,
                                    {std::byte{0}, std::byte{0}, std::byte{0},
                                     unitSpecular ? std::byte{0x3c} : std::byte{0}},
                                    1)));
            DUCT_TRY(scene.assets.RegisterAsset(
                duct::scene_renderer::kBrdfLutAssetId, "/indirect/brdf.texture",
                duct::resource::Traits<duct::resource::TextureResource>::GetTypeHash()));
            DUCT_TRY_ASSIGN(auto entity, scene.scene.CreateEntity());
            DUCT_TRY_ASSIGN(auto environmentComponent,
                            scene.world.AddComponent<duct::scene::EnvironmentComponent>(entity));
            environmentComponent.get().environment.assetId = environmentId;
        }
        duct::render_runtime::CreateOptions options;
        options.output = duct::render_runtime::ViewportOutput::ViewportTexture;
        options.environmentPolicy = duct::render_runtime::EnvironmentPolicy::AllowNoEnvironment;
        options.preserveSceneDepth = preserveSceneDepth;
        return scene.Start(setup_->context, DUCT_SHADER_DIR, options, kRenderOwner);
    }

    auto Capture(duct::render::IndirectLightingView mode) -> duct::Result<ViewportReadback> {
        DUCT_TRY_ASSIGN(auto camera, MakeExternalCameraView());
        return RenderAndReadViewport(*setup_->context.platform, *setup_->context.device,
                                     setup_->context.primaryPresentationTarget, *scene_->runtime,
                                     *scene_->lifecycle, camera, {},
                                     {{.outputId = {"forward_transparency.viewport"},
                                       .camera = duct::render_runtime::ViewExternalCamera{camera},
                                       .indirectLightingView = mode,
                                       .extent = {kCaptureWidth, kCaptureHeight},
                                       .enableDepthNormalPrepass = true}});
    }
    void TearDown() override {
        if (scene_) {
            auto stopped = scene_->Shutdown();
            EXPECT_TRUE(stopped.IsOk()) << stopped.GetError().Message();
        }
    }
    std::unique_ptr<duct::tests::rendering::ForwardGpuScene> scene_;
};

class ForwardLocalShadowDepth : public ForwardIndirectLighting {
  protected:
    static constexpr auto kAtlas = duct::render_pipeline_forward::kLocalShadowAtlasSize;
    static constexpr std::uint32_t kTile = 128;
    static constexpr std::uint32_t kPitch = kAtlas * 4;

    auto BeginScene() -> duct::Result<void> {
        DUCT_TRY(Prepare(255));
        scene_->world.ForEachEntityWith<duct::scene::MeshRenderer>(
            [](auto, auto& renderer) { renderer.visible = false; });
        RegisterMaterial(scene_->resources, scene_->assets, kOpaque, "/shadow/opaque.mat",
                         {1, 1, 1, 1}, MaterialAlphaMode::Opaque, true);
        RegisterMaterial(scene_->resources, scene_->assets, kMask, "/shadow/mask.mat", {1, 1, 1, 1},
                         MaterialAlphaMode::Mask, true);
        return duct::Result<void>::Ok();
    }

    auto Quad(float z, const float3& direction, float extent, bool mask = false,
              bool mirror = false, float3 offset = {}) -> duct::Result<duct::ecs::EntityHandle> {
        using namespace duct;
        const auto mesh = AssetId{0x8500, ++meshSerial_};
        auto geometry = [&] {
            auto quad = MakeQuadMesh(-extent, extent, -extent, extent);
            if (!mask)
                return quad;
            const auto original = quad.GetVertices();
            std::vector<StaticMeshVertex> vertices(original.begin(), original.end());
            for (auto& v : vertices)
                v.color.w = v.position.x < 0 ? 0.F : 1.F;
            return MeshResource(std::move(vertices), {0, 1, 2, 0, 2, 3},
                                std::vector<MeshResource::SubMesh>{{0, 6, 0}});
        }();
        RegisterMesh(scene_->resources, scene_->assets, mesh,
                     ("/shadow/" + std::to_string(meshSerial_) + ".mesh").c_str(),
                     std::move(geometry));
        DUCT_TRY_ASSIGN(auto entity, scene_->scene.CreateEntity());
        scene::Transform pose;
        pose.rotation = math::TryFromToRotation({0, 0, 1}, direction).Unwrap();
        pose.position = direction * z + offset;
        if (mirror)
            pose.scale.x = -1;
        DUCT_TRY(scene_->scene.SetTransform(entity, pose));
        DUCT_TRY_ASSIGN(auto renderer, scene_->world.AddComponent<scene::MeshRenderer>(entity));
        renderer.get().meshRef.assetId = mesh;
        renderer.get().materials = {{mask ? kMask : kOpaque}};
        return Result<ecs::EntityHandle>::Ok(entity);
    }

    auto ReadAtlas(bool twoViews = false, bool abort = false, bool expected = true)
        -> duct::Result<std::vector<float>> {
        using namespace duct;
        namespace fg = frame_graph;
        auto& context = setup_->context;
        auto& device = *context.device;
        constexpr auto bytes = static_cast<std::uint64_t>(kPitch) * kAtlas;
        DUCT_TRY_ASSIGN(auto staging,
                        device.CreateBuffer({.size = expected ? bytes : 4,
                                             .usage = rhi::BufferUsage::TransferDst,
                                             .memoryUsage = rhi::MemoryUsage::GpuToCpu}));
        auto operation = [&]() -> Result<std::vector<float>> {
            DUCT_TRY_ASSIGN(auto camera, MakeExternalCameraView());
            std::vector<render_runtime::ViewRequest> views{
                {.outputId = {"forward_transparency.viewport"},
                 .camera = render_runtime::ViewExternalCamera{camera},
                 .extent = {96, 96}}};
            if (twoViews) {
                auto second = views.front();
                second.outputId.value = "local_shadow.second";
                views.push_back(second);
            }
            auto append = [&](fg::Graph& graph) -> Result<void> {
                auto& builder = graph.GetBuilder();
                const auto& passes = builder.GetDeclarations();
                const auto count = std::ranges::count_if(passes, [](const auto& pass) {
                    return pass.name.starts_with("local_shadow_atlas/");
                });
                EXPECT_EQ(count, expected ? 1 : 0);
                const auto& resources = builder.GetResourceDeclarations();
                const auto texture = std::ranges::find(resources, "local_shadow_atlas",
                                                       &fg::Builder::ResourceDeclaration::name);
                if (!expected) {
                    EXPECT_EQ(texture, resources.end());
                    return Result<void>::Ok();
                }
                if (texture == resources.end())
                    return Result<void>::Err(ErrorCode::InvalidState, "Missing local shadow atlas",
                                             ErrorSubsystem::Rendering);
                EXPECT_EQ(std::ranges::count_if(resources,
                                                [](const auto& resource) {
                                                    return resource.name == "local_shadow_atlas";
                                                }),
                          1);
                EXPECT_EQ(std::ranges::count_if(resources,
                                                [](const auto& resource) {
                                                    return resource.name == "local_shadow_metadata";
                                                }),
                          twoViews ? 2 : 1);
                EXPECT_EQ(texture->desc.width, kAtlas);
                EXPECT_EQ(texture->desc.height, kAtlas);
                EXPECT_EQ(texture->desc.mipLevels, 1U);
                EXPECT_EQ(texture->desc.format, rhi::Format::D32_SFloat);
                const auto source = texture->handle;
                const auto destination = builder.ImportBuffer(
                    "Raw D32 atlas readback", staging,
                    {.sizeBytes = bytes,
                     .usage = rhi::BufferUsage::TransferDst,
                     .memoryUsage = rhi::MemoryUsage::GpuToCpu,
                     .initialState = rhi::ResourceState::CopyDst,
                     .importedOwnership = fg::ImportedResourceOwnership::ExternalOwner,
                     .lifetime = fg::FrameResourceLifetime::ImportedPersistent});
                DUCT_TRY(builder.BeginPass(
                    "Copy raw D32 atlas", fg::PassType::Copy,
                    [source, destination, abort](fg::ExecuteContext& ctx) -> Result<void> {
                        DUCT_TRY_ASSIGN(auto from,
                                        ctx.ResolveTexture(source, fg::FrameAccessIntent::Read));
                        DUCT_TRY_ASSIGN(
                            auto to, ctx.ResolveBuffer(destination, fg::FrameAccessIntent::Write));
                        if (abort)
                            return Result<void>::Err(ErrorCode::OperationCancelled,
                                                     "Discard recorded local shadow atlas frame",
                                                     ErrorSubsystem::Rendering);
                        return ctx.commandList.CopyTextureToBuffer(from, to, kPitch);
                    },
                    {.hasSideEffects = true}));
                DUCT_TRY(builder.Read(source, rhi::ResourceState::CopySrc,
                                      fg::FrameAccessStage::Transfer,
                                      fg::FrameQueueIntent::Graphics));
                return builder.Write(destination, rhi::ResourceState::CopyDst,
                                     fg::FrameAccessStage::Transfer,
                                     fg::FrameQueueIntent::Graphics);
            };
            DUCT_TRY(RenderAndReadViewport(*context.platform, device,
                                           context.primaryPresentationTarget, *scene_->runtime,
                                           *scene_->lifecycle, camera, {}, std::move(views),
                                           nullptr, {}, nullptr, {}, append)
                         .Map([](auto) {}));
            std::vector<float> depth;
            if (expected) {
                depth.resize(static_cast<std::size_t>(kAtlas) * kAtlas);
                DUCT_TRY(device.ReadBuffer(staging, 0, std::as_writable_bytes(std::span{depth})));
            }
            return Result<std::vector<float>>::Ok(std::move(depth));
        }();
        device.DestroyBuffer(staging);
        return operation;
    }

    static auto Pixel(std::span<const float> pixels, unsigned face, unsigned x = 64,
                      unsigned y = 64) -> float {
        const auto tx = kTile * ((face & 1) + ((face & 4) >> 1));
        const auto ty = kTile * ((face & 2) >> 1);
        return pixels[(ty + y) * kAtlas + tx + x];
    }
    static void RecordDepth(std::string_view name, std::span<const float> pixels, unsigned count) {
        const auto directory = duct::tests::rendering::detail::CurrentGpuGateEvidenceRoot();
        ASSERT_TRUE(directory.IsOk()) << FormatError(directory.GetError());
        if (!directory.Unwrap())
            return;
        const auto path = *directory.Unwrap() / (std::string(name) + ".f32");
        std::ofstream output(path, std::ios::binary);
        for (unsigned tile = 0; tile < count; ++tile) {
            const auto tx = kTile * ((tile & 1) + ((tile & 4) >> 1));
            const auto ty = kTile * ((tile & 2) >> 1);
            for (unsigned y = 0; y < kTile; ++y)
                output.write(reinterpret_cast<const char*>(pixels.data() + (ty + y) * kAtlas + tx),
                             kTile * sizeof(float));
        }
        EXPECT_TRUE(output.good()) << path;
    }

    static auto ExpectedDepth(float z, float farDepth) -> float {
        const float nearDepth =
            (std::min)(.01F * farDepth, std::clamp(farDepth / 2048.F, .00025F, .02F));
        return farDepth * (z - nearDepth) / (z * (farDepth - nearDepth));
    }

  private:
    static constexpr AssetId kOpaque{0x8501, 0};
    static constexpr AssetId kMask{0x8502, 0};
    std::uint64_t meshSerial_ = 0;
};

TEST_F(ForwardLocalShadowDepth, MixedLightsReuseRectanglePlaneResourcesAcrossFrameSlots) {
    using namespace duct;
    const auto prepared = BeginScene();
    ASSERT_TRUE(prepared.IsOk()) << FormatError(prepared.GetError());
    const auto lamp = scene_->scene.CreateEntity().Unwrap();
    ASSERT_TRUE(scene_->world
                    .AddComponent<scene::PointLight>(
                        lamp, scene::PointLight{.intensity = 1, .range = 4, .castsShadow = true})
                    .IsOk());
    ASSERT_TRUE(scene_->world
                    .AddComponent<scene::SpotLight>(
                        lamp, scene::SpotLight{.intensity = 1, .range = 4, .castsShadow = true})
                    .IsOk());
    ASSERT_TRUE(
        scene_->world
            .AddComponent<scene::RectangleLight>(
                lamp, scene::RectangleLight{.luminance = 1, .range = 4, .castsShadow = true})
            .IsOk());
    const auto caster = Quad(1, {0, 0, -1}, .25F).Unwrap();
    ASSERT_TRUE(Quad(1, {0, 0, 1}, .25F).IsOk());
    const auto mesh = *scene_->world.TryGetComponent<scene::MeshRenderer>(caster);
    for (int i = 0; i < 47; ++i) {
        const auto entity = scene_->scene.CreateEntity().Unwrap();
        ASSERT_TRUE(scene_->scene.SetTransform(entity, {.position = {0, 0, -1}}).IsOk());
        ASSERT_TRUE(scene_->world.AddComponent<scene::MeshRenderer>(entity, mesh).IsOk());
    }

    auto& context = setup_->context;
    auto& device = *context.device;
    auto& gpu = *context.gpuRuntime;
    const auto camera = MakeExternalCameraView().Unwrap();
    std::uint32_t framesInFlight = 0;
    const auto draw = [&](render_runtime::ViewWorld world = {}) {
        const auto frame =
            RenderAndReadViewport(*context.platform, device, context.primaryPresentationTarget,
                                  *scene_->runtime, *scene_->lifecycle, camera, {},
                                  {{.outputId = {"forward_transparency.viewport"},
                                    .world = world,
                                    .camera = render_runtime::ViewExternalCamera{camera},
                                    .extent = {96, 96}}},
                                  nullptr, {}, nullptr, [&] {
                                      const auto acquired = device.GetFrameResourceContext();
                                      ASSERT_TRUE(acquired.IsOk())
                                          << FormatError(acquired.GetError());
                                      framesInFlight = acquired.Unwrap().framesInFlight;
                                  });
        ASSERT_TRUE(frame.IsOk()) << FormatError(frame.GetError());
        gpu.CollectRetired();
    };
    const auto planeResources = [&] {
        const auto report = gpu.CaptureLeakReport();
        const auto collect = [](const auto& records, std::string_view name) {
            std::set<std::pair<std::uint32_t, std::uint32_t>> identities;
            for (const auto& record : records)
                if (record.debugName == name)
                    identities.emplace(record.handleIndex, record.handleGeneration);
            return identities;
        };
        return std::pair{collect(report.poolAllocations, "local_shadow_planes"),
                         collect(report.descriptorAllocations, "local_shadow_clip_plane")};
    };
    ASSERT_NO_FATAL_FAILURE(draw());
    ASSERT_GT(framesInFlight, 0U);
    for (std::uint32_t i = 1; i < framesInFlight; ++i)
        ASSERT_NO_FATAL_FAILURE(draw());
    const auto warm = planeResources();
    EXPECT_EQ(warm.first.size(), framesInFlight);
    EXPECT_EQ(warm.second.size(), framesInFlight);
    for (std::uint32_t i = 0; i < 3 * framesInFlight; ++i) {
        SCOPED_TRACE(i);
        ASSERT_NO_FATAL_FAILURE(draw());
        EXPECT_EQ(planeResources(), warm);
    }
    ASSERT_TRUE(scene_->scene.InitializeSnapshotCodecs().IsOk());
    auto frozen =
        editor::FrozenLightingScene::Freeze(scene_->scene, scene_->assets, scene_->resources);
    ASSERT_TRUE(frozen.IsOk()) << FormatError(frozen.GetError());
    const auto attached = scene_->runtime->AttachWorld(frozen.Unwrap()->RenderWorld());
    ASSERT_TRUE(attached.IsOk()) << FormatError(attached.GetError());
    ASSERT_NO_FATAL_FAILURE(draw(render_runtime::ViewAttachedWorld{attached.Unwrap()}));
    const auto twoWorlds = planeResources();
    EXPECT_EQ(twoWorlds.first.size(), warm.first.size() + 1);
    EXPECT_EQ(twoWorlds.second.size(), warm.second.size() + 1);
    ASSERT_TRUE(scene_->runtime->DetachWorld(attached.Unwrap()).IsOk());
    ASSERT_NO_FATAL_FAILURE(draw());
    EXPECT_EQ(planeResources(), warm);

    const auto stopped = scene_->Shutdown();
    ASSERT_TRUE(stopped.IsOk()) << FormatError(stopped.GetError());
    gpu.CollectRetired();
    const auto retired = planeResources();
    EXPECT_TRUE(retired.first.empty());
    EXPECT_TRUE(retired.second.empty());
}

TEST_F(ForwardLocalShadowDepth, PointAndSpotProduceRawDepthWithOneWorldPass) {
    using namespace duct;
    const auto prepared = BeginScene();
    ASSERT_TRUE(prepared.IsOk()) << FormatError(prepared.GetError());
    const auto lamp = scene_->scene.CreateEntity().Unwrap();
    auto& point = scene_->world
                      .AddComponent<scene::PointLight>(
                          lamp, scene::PointLight{.intensity = 1, .range = 4, .castsShadow = true})
                      .Unwrap()
                      .get();
    for (std::size_t i = 0; i < render_assets::kCubeForward.size(); ++i) {
        const float distance = .7F + static_cast<float>(i) * .12F;
        auto surface = Quad(distance, render_assets::kCubeForward[i], i == 5 ? distance : .25F,
                            false, false, render_assets::kCubeUp[i] * .1F);
        ASSERT_TRUE(surface.IsOk()) << FormatError(surface.GetError());
    }
    {
        auto image = ReadAtlas(true);
        ASSERT_TRUE(image.IsOk()) << FormatError(image.GetError());
        const auto& pixels = image.Unwrap();
        for (unsigned face = 0; face < 6; ++face) {
            const float distance = .7F + static_cast<float>(face) * .12F;
            EXPECT_NEAR(Pixel(pixels, face), ExpectedDepth(distance, 4), 2e-6F);
        }
        EXPECT_LT(Pixel(pixels, 0, 64, 40), 1.F);
        EXPECT_EQ(Pixel(pixels, 0, 64, 88), 1.F);
        const float edgeDepth = ExpectedDepth(1.30F, 4);
        EXPECT_EQ(Pixel(pixels, 5, 9), 1.F);
        EXPECT_NEAR(Pixel(pixels, 5, 10), edgeDepth, 2e-6F);
        EXPECT_NEAR(Pixel(pixels, 5, 117), edgeDepth, 2e-6F);
        EXPECT_EQ(Pixel(pixels, 5, 118), 1.F);
        RecordDepth("point", pixels, 7);
        // -Z is the farthest plane; adjoining tiles cannot write into this unallocated tile.
        EXPECT_EQ(Pixel(pixels, 6), 1.F);
        std::printf("[Local shadow D32] point=%g,%g,%g,%g,%g,%g clear=%g\n", Pixel(pixels, 0),
                    Pixel(pixels, 1), Pixel(pixels, 2), Pixel(pixels, 3), Pixel(pixels, 4),
                    Pixel(pixels, 5), Pixel(pixels, 6));
    }
    point.enabled = false;
    auto& spot = scene_->world
                     .AddComponent<scene::SpotLight>(
                         lamp, scene::SpotLight{.intensity = 1, .range = 4, .castsShadow = true})
                     .Unwrap()
                     .get();
    for (float degrees : {30.F, 89.99F, 90.F}) {
        spot.outerHalfAngle = degrees * math::kPi / 180.F;
        auto image = ReadAtlas();
        ASSERT_TRUE(image.IsOk()) << FormatError(image.GetError());
        const auto& pixels = image.Unwrap();
        if (degrees == 30) {
            EXPECT_NEAR(Pixel(pixels, 0), ExpectedDepth(1.18F, 4), 2e-6F);
            EXPECT_EQ(Pixel(pixels, 1), 1.F);
        } else {
            for (unsigned face = 0; face < 5; ++face)
                EXPECT_NEAR(Pixel(pixels, face),
                            ExpectedDepth(.7F + .12F * static_cast<float>(face), 4), 2e-6F);
            EXPECT_EQ(Pixel(pixels, 5), 1.F);
        }
        RecordDepth(degrees == 30 ? "spot_30" : (degrees == 90 ? "spot_90" : "spot_8999"), pixels,
                    degrees == 30 ? 2 : 6);
        std::printf("[Local shadow D32] spot %g degrees center=%g\n", degrees,
                    Pixel(pixels, degrees == 30 ? 0 : 4));
    }
    spot.castsShadow = false;
    auto absent = ReadAtlas(false, false, false);
    EXPECT_TRUE(absent.IsOk()) << FormatError(absent.GetError());
}

TEST_F(ForwardLocalShadowDepth, RectangleClipsAtEmitterAndRetainsMirroredAlphaMaskAfterAbort) {
    using namespace duct;
    const auto prepared = BeginScene();
    ASSERT_TRUE(prepared.IsOk()) << FormatError(prepared.GetError());
    const auto lamp = scene_->scene.CreateEntity().Unwrap();
    ASSERT_TRUE(
        scene_->world
            .AddComponent<scene::RectangleLight>(
                lamp,
                scene::RectangleLight{.width = 1, .height = 1, .range = 4, .castsShadow = true})
            .IsOk());
    const float farDepth = 4 + std::hypot(.5F, .5F);
    ASSERT_TRUE(Quad(-.3F, {0, 0, 1}, .2F).IsOk());
    ASSERT_TRUE(Quad(0.F, {0, 0, 1}, .2F).IsOk());
    {
        auto cleared = ReadAtlas();
        ASSERT_TRUE(cleared.IsOk()) << FormatError(cleared.GetError());
        EXPECT_TRUE(
            std::ranges::all_of(cleared.Unwrap(), [](float depth) { return depth == 1.F; }));
    }
    ASSERT_TRUE(Quad(1.0F, {1, 0, 0}, .7F).IsOk());
    ASSERT_TRUE(Quad(1.2F, {0, 0, 1}, .6F, true, true).IsOk());
    auto aborted = ReadAtlas(false, true);
    ASSERT_TRUE(aborted.IsErr());
    EXPECT_EQ(aborted.GetError().Code(), ErrorCode::OperationCancelled);
    auto image = ReadAtlas();
    ASSERT_TRUE(image.IsOk()) << FormatError(image.GetError());
    const auto& pixels = image.Unwrap();
    const std::array sides{Pixel(pixels, 0, 48), Pixel(pixels, 0, 80)};
    EXPECT_EQ(sides[0], 1.F);
    EXPECT_NEAR(sides[1], ExpectedDepth(1, farDepth), 2e-6F);
    EXPECT_EQ(Pixel(pixels, 4, 48), 1.F);
    EXPECT_NEAR(Pixel(pixels, 4, 80), ExpectedDepth(1.2F, farDepth), 2e-6F);
    RecordDepth("rectangle", pixels, 6);
    std::printf("[Local shadow D32] rectangle side=%g,%g masked/mirror=%g,%g\n", sides[0], sides[1],
                Pixel(pixels, 4, 48), Pixel(pixels, 4, 80));
    const auto stopped = scene_->Shutdown();
    ASSERT_TRUE(stopped.IsOk()) << FormatError(stopped.GetError());
    auto& gpu = *setup_->context.gpuRuntime;
    gpu.CollectRetired();
    const auto live = gpu.CaptureLeakReport();
    const auto local = [](const auto& entry) {
        return entry.debugName.starts_with("local_shadow");
    };
    EXPECT_TRUE(std::ranges::none_of(live.poolAllocations, local));
    EXPECT_TRUE(std::ranges::none_of(live.descriptorAllocations, local));
    EXPECT_EQ(std::ranges::count(live.transientSuballocations, "forward_transient",
                                 &gpu_runtime::LiveRecord::debugName),
              0);
}

TEST_F(ForwardLocalShadowDepth, RejectedLightSetWarnsOnceAcrossSubmittedFrames) {
    using namespace duct;
    const auto logged = log::Init({.enableFileSink = false});
    ASSERT_TRUE(logged.IsOk());
    LogScope logScope{.active = true};
    const auto prepared = BeginScene();
    ASSERT_TRUE(prepared.IsOk()) << FormatError(prepared.GetError());
    for (std::uint32_t i = 0; i < 65; ++i) {
        const auto entity = scene_->scene.CreateEntity().Unwrap();
        ASSERT_TRUE(
            scene_->world
                .AddComponent<scene::SpotLight>(
                    entity, scene::SpotLight{.intensity = 1, .range = 4, .castsShadow = true})
                .IsOk());
    }
    for (int i = 0; i < 2; ++i) {
        auto rendered = ReadAtlas();
        ASSERT_TRUE(rendered.IsOk()) << FormatError(rendered.GetError());
    }
    const auto logs = log::SnapshotRecentEntries();
    EXPECT_EQ(std::ranges::count_if(logs.entries,
                                    [](const auto& item) {
                                        return item.entry.level == log::Level::Warn &&
                                               item.entry.message.find("rejected local shadows:") !=
                                                   std::string::npos &&
                                               item.entry.message.find("(light budget)") !=
                                                   std::string::npos;
                                    }),
              1);
}

class ForwardDepthNormal : public ForwardIndirectLighting {
  protected:
    struct Pixel {
        std::uint32_t depth;
        std::uint32_t normal;
        float green;
        float blue;
        auto operator==(const Pixel&) const -> bool = default;
        auto Color() const -> std::array<float, 3> {
            return {std::bit_cast<float>(depth), green, blue};
        }
    };

    struct Capture {
        ViewportReadback viewport;
        std::vector<Pixel> pixels;
        duct::rhi::TextureHandle sampledTexture;
    };

    auto SetupReadback() -> duct::Result<void> {
        using namespace duct;
        auto& device = *setup_->context.device;
        DUCT_TRY_ASSIGN(auto kernel, scene_->shaderLibrary->FindVariantStage(
                                         {.shader = {"test.scene_depth_normal_read"},
                                          .variant = "default",
                                          .entryPoint = {"main"}},
                                         shader::Stage::Compute, device.GetBackend()));
        DUCT_TRY_ASSIGN(readShader_,
                        device.CreateShaderModule({.format = kernel.bytecode.format,
                                                   .stage = rhi::ShaderStage::Compute,
                                                   .bytecode = kernel.bytecode.bytes}));
        const auto layout = shader::BuildPipelineLayoutDescriptor(kernel.reflection);
        std::vector<rhi::BindGroupLayoutEntry> entries;
        for (const auto& res : layout.groups.front().resources)
            entries.push_back({.binding = res.slot, .type = res.type, .stages = res.stages});
        DUCT_TRY_ASSIGN(readBindings_, device.CreateBindGroupLayout({.bindings = entries}));
        const auto push = kernel.reflection.pushConstants.front();
        const rhi::PushConstantRange range{
            .stages = push.stages, .offset = push.offset, .size = push.size};
        DUCT_TRY_ASSIGN(readLayout_, device.CreatePipelineLayout(
                                         {.bindGroupLayouts = std::span{&readBindings_, 1},
                                          .pushConstantRanges = std::span{&range, 1}}));
        DUCT_TRY_ASSIGN(readPipeline_,
                        device.CreateComputePipeline(
                            {.computeShader = readShader_, .pipelineLayout = readLayout_}));
        DUCT_TRY_ASSIGN(sampler_,
                        device.CreateSampler({.addressU = rhi::AddressMode::ClampToEdge,
                                              .addressV = rhi::AddressMode::ClampToEdge}));
        return Result<void>::Ok();
    }

    void TearDown() override {
        ForwardIndirectLighting::TearDown();
        if (!setup_ || !setup_->context.device)
            return;
        auto& device = *setup_->context.device;
        if (readPipeline_.IsValid())
            device.DestroyComputePipeline(readPipeline_);
        if (readLayout_.IsValid())
            device.DestroyPipelineLayout(readLayout_);
        if (readBindings_.IsValid())
            device.DestroyBindGroupLayout(readBindings_);
        if (readShader_.IsValid())
            device.DestroyShaderModule(readShader_);
        if (sampler_.IsValid())
            device.DestroySampler(sampler_);
    }

    auto Read(std::vector<duct::render_runtime::ViewRequest> views, bool abort = false,
              std::string_view texture = {}, std::uint32_t mip = 0,
              std::optional<std::size_t> activeGtaoViews = std::nullopt,
              std::optional<bool> dynamicMotion = std::nullopt,
              const std::function<void(const duct::frame_graph::Builder&)>& inspect = {},
              const std::function<duct::Result<void>(duct::frame_graph::Graph&)>& seed = {})
        -> duct::Result<Capture> {
        using namespace duct;
        namespace fg = frame_graph;
        auto& context = setup_->context;
        auto& device = *context.device;
        auto& runtime = *scene_->runtime;
        const auto output = views.front().outputId;
        auto [width, height] = views.front().extent;
        if (texture == "WorkingDepth") {
            width = ((width + 15U) / 16U * 16U) >> mip;
            height = ((height + 15U) / 16U * 16U) >> mip;
        }
        const auto bytes = static_cast<std::uint64_t>(width) * height * sizeof(Pixel);
        const auto camera = std::get<render_runtime::ViewExternalCamera>(views.front().camera).view;
        if (texture == "SceneMotion")
            views.front().requestSceneMotionReadback = true;
        const auto describe = views;
        DUCT_TRY_ASSIGN(auto staging,
                        device.CreateBuffer({.size = bytes,
                                             .usage = rhi::BufferUsage::TransferDst,
                                             .memoryUsage = rhi::MemoryUsage::GpuToCpu}));
        rhi::BindGroupHandle bindGroup;
        rhi::TextureHandle sampledTexture;
        auto result = [&]() -> Result<Capture> {
            DUCT_TRY_ASSIGN(bindGroup, device.AllocateBindGroup(readBindings_));
            auto append = [&](fg::Graph& graph) -> Result<void> {
                auto& builder = graph.GetBuilder();
                if (seed)
                    DUCT_TRY(seed(graph));
                if (inspect)
                    inspect(builder);
                auto passes = 0;
                for (const auto& view : describe) {
                    const bool expected =
                        view.enableDepthNormalPrepass &&
                        std::holds_alternative<render_runtime::ViewLitShading>(view.shading) &&
                        !view.captureIrradiance && !view.captureReflectionRadiance;
                    const bool present =
                        runtime.GetPublishedSceneViewNormal(view.outputId).has_value();
                    const auto name = "scene_depth_normal/" + view.outputId.value;
                    const bool scheduled =
                        std::ranges::any_of(builder.GetDeclarations(),
                                            [&](const auto& pass) { return pass.name == name; });
                    EXPECT_EQ(present, expected) << view.outputId.value;
                    EXPECT_EQ(scheduled, expected) << name;
                    const auto declares = [&](std::string_view prefix) {
                        const auto name = std::string(prefix) + view.outputId.value;
                        return std::ranges::any_of(
                            builder.GetDeclarations(),
                            [&](const auto& pass) { return pass.name == name; });
                    };
                    EXPECT_EQ(declares("motion_camera/"),
                              expected && (view.requestSceneMotionReadback ||
                                           declares("taa_resolve/") || declares("gtao_temporal/")));
                    passes += expected ? 1 : 0;
                }
                EXPECT_EQ(std::ranges::count_if(builder.GetResourceDeclarations(),
                                                [](const auto& resource) {
                                                    return resource.name == "SceneViewNormal";
                                                }),
                          passes);
                if (activeGtaoViews) {
                    const auto gtaoPasses =
                        std::ranges::count_if(builder.GetDeclarations(), [](const auto& pass) {
                            return pass.name.starts_with("gtao_");
                        });
                    const auto aoTextures = std::ranges::count_if(
                        builder.GetResourceDeclarations(), [](const auto& entry) {
                            return entry.name == "WorkingDepth" || entry.name == "WorkingAOTerm" ||
                                   entry.name == "WorkingEdges" || entry.name == "SceneGTAO" ||
                                   entry.name == "SpatialGTAO";
                        });
                    EXPECT_EQ(gtaoPasses, 4U * *activeGtaoViews);
                    EXPECT_EQ(aoTextures, 5U * *activeGtaoViews);
                }
                if (dynamicMotion) {
                    EXPECT_EQ(std::ranges::any_of(builder.GetDeclarations(),
                                                  [&](const auto& pass) {
                                                      return pass.name ==
                                                             "motion_dynamic/" + output.value;
                                                  }),
                              *dynamicMotion);
                }
                const auto depth = runtime.GetPublishedSceneDepth(output);
                if (!depth)
                    return Result<void>::Err(ErrorCode::InvalidState,
                                             "Missing SceneDepth readback source",
                                             ErrorSubsystem::Rendering);
                auto input = depth->texture.resource;
                auto normal = runtime.GetPublishedSceneViewNormal(output);
                if (!texture.empty()) {
                    if (texture == "WorkingDepth" || texture == "IndexedObjectMaskClass")
                        normal.reset(); // The padded/mip extent differs from SceneViewNormal.
                    const auto passName =
                        std::string(texture == "SharpenedSceneColor"      ? "cas_sharpen/"
                                    : texture == "ResolvedSceneColor"     ? "taa_resolve/"
                                    : texture == "IndexedObjectMaskClass" ? "indexed_object_mask/"
                                    : texture == "SceneGTAO"              ? "gtao_temporal/"
                                    : texture == "SpatialGTAO"            ? "gtao_denoise/"
                                    : texture == "SceneMotion"            ? "motion_camera/"
                                    : texture == "WorkingDepth"           ? "gtao_prefilter/"
                                    : texture == "AtmosphereColor"        ? "atmosphere_composite/"
                                    : texture == "WorkingAOTerm"          ? "gtao_main/"
                                                                          : "scene_color/") +
                        output.value;
                    const auto& declarations = builder.GetDeclarations();
                    const auto producer = std::ranges::find(declarations, passName,
                                                            &fg::Builder::PassDeclaration::name);
                    if (producer == declarations.end())
                        return Result<void>::Err(ErrorCode::InvalidState,
                                                 "Missing readback producer",
                                                 ErrorSubsystem::Rendering);
                    const auto& resources = builder.GetResourceDeclarations();
                    const auto resource = std::ranges::find_if(resources, [&](const auto& entry) {
                        return entry.name == texture &&
                               std::ranges::any_of(producer->uses, [&](const auto& use) {
                                   return use.resource == entry.handle;
                               });
                    });
                    if (resource == resources.end())
                        return Result<void>::Err(ErrorCode::InvalidState,
                                                 "Missing readback texture",
                                                 ErrorSubsystem::Rendering);
                    input = resource->handle;
                    EXPECT_EQ(resource->desc.width >> mip, width);
                    EXPECT_EQ(resource->desc.height >> mip, height);
                    EXPECT_EQ(resource->desc.mipLevels, texture == "WorkingDepth" ? 5U : 1U);
                }
                if (normal) {
                    EXPECT_EQ(normal->format, rhi::Format::R8G8B8A8_UNorm);
                    EXPECT_EQ(normal->extent.width, width);
                    EXPECT_EQ(normal->extent.height, height);
                }

                constexpr auto usage = rhi::BufferUsage::Storage | rhi::BufferUsage::TransferSrc;
                DUCT_TRY_ASSIGN(auto unpacked,
                                builder.CreateBuffer({.sizeBytes = bytes,
                                                      .usage = usage,
                                                      .memoryUsage = rhi::MemoryUsage::GpuOnly,
                                                      .debugName = "View geometry texels"}));
                const auto destination = builder.ImportBuffer(
                    "View geometry readback", staging,
                    {.sizeBytes = bytes,
                     .usage = rhi::BufferUsage::TransferDst,
                     .memoryUsage = rhi::MemoryUsage::GpuToCpu,
                     .initialState = rhi::ResourceState::CopyDst,
                     .importedOwnership = fg::ImportedResourceOwnership::ExternalOwner,
                     .lifetime = fg::FrameResourceLifetime::ImportedPersistent});
                DUCT_TRY(builder.BeginPass(
                    "Read view geometry texels", fg::PassType::Compute,
                    [&, input, normal, unpacked](fg::ExecuteContext& ctx) -> Result<void> {
                        DUCT_TRY_ASSIGN(auto d,
                                        ctx.ResolveTexture(input, fg::FrameAccessIntent::Read));
                        sampledTexture = d;
                        auto n = d;
                        if (normal) {
                            DUCT_TRY_ASSIGN(n, ctx.ResolveTexture(normal->resource,
                                                                  fg::FrameAccessIntent::Read));
                        }
                        DUCT_TRY_ASSIGN(auto out,
                                        ctx.ResolveBuffer(unpacked, fg::FrameAccessIntent::Write));
                        const std::array writes{
                            rhi::BindGroupWrite{.bindGroup = bindGroup,
                                                .binding = 0,
                                                .type = rhi::BindingType::CombinedImageSampler,
                                                .image = {.texture = d, .sampler = sampler_}},
                            rhi::BindGroupWrite{.bindGroup = bindGroup,
                                                .binding = 1,
                                                .type = rhi::BindingType::CombinedImageSampler,
                                                .image = {.texture = n, .sampler = sampler_}},
                            rhi::BindGroupWrite{.bindGroup = bindGroup,
                                                .binding = 2,
                                                .type = rhi::BindingType::StorageBuffer,
                                                .buffer = {.buffer = out,
                                                           .range = bytes,
                                                           .stride = sizeof(Pixel)}}};
                        DUCT_TRY(device.UpdateBindGroup(writes));
                        DUCT_TRY(ctx.commandList.SetComputePipeline(readPipeline_));
                        DUCT_TRY(ctx.commandList.SetComputeBindGroup(0, readLayout_, bindGroup));
                        const std::array push{width, height, normal ? 1U : 0U, mip};
                        DUCT_TRY(ctx.commandList.PushConstants(readLayout_,
                                                               rhi::ShaderStageMask::Compute, 0,
                                                               std::as_bytes(std::span{push})));
                        return ctx.commandList.Dispatch((width + 7U) / 8U, (height + 7U) / 8U, 1);
                    }));
                DUCT_TRY(builder.Read(input, rhi::ResourceState::ShaderRead,
                                      fg::FrameAccessStage::ComputeShader,
                                      fg::FrameQueueIntent::Graphics));
                if (normal)
                    DUCT_TRY(builder.Read(normal->resource, rhi::ResourceState::ShaderRead,
                                          fg::FrameAccessStage::ComputeShader,
                                          fg::FrameQueueIntent::Graphics));
                DUCT_TRY(builder.Write(unpacked, rhi::ResourceState::ShaderWrite,
                                       fg::FrameAccessStage::ComputeShader,
                                       fg::FrameQueueIntent::Graphics));
                DUCT_TRY(builder.BeginPass(
                    "Copy view geometry", fg::PassType::Copy,
                    [unpacked, destination, bytes, abort](fg::ExecuteContext& ctx) -> Result<void> {
                        DUCT_TRY_ASSIGN(auto from,
                                        ctx.ResolveBuffer(unpacked, fg::FrameAccessIntent::Read));
                        DUCT_TRY_ASSIGN(
                            auto to, ctx.ResolveBuffer(destination, fg::FrameAccessIntent::Write));
                        if (abort)
                            return Result<void>::Err(ErrorCode::OperationCancelled,
                                                     "Discard recorded depth-normal frame",
                                                     ErrorSubsystem::Rendering);
                        return ctx.commandList.CopyBufferRegion(from, 0, to, 0, bytes);
                    },
                    {.hasSideEffects = true}));
                DUCT_TRY(builder.Read(unpacked, rhi::ResourceState::CopySrc,
                                      fg::FrameAccessStage::Transfer,
                                      fg::FrameQueueIntent::Graphics));
                return builder.Write(destination, rhi::ResourceState::CopyDst,
                                     fg::FrameAccessStage::Transfer,
                                     fg::FrameQueueIntent::Graphics);
            };
            DUCT_TRY_ASSIGN(auto viewport,
                            RenderAndReadViewport(*context.platform, device,
                                                  context.primaryPresentationTarget, runtime,
                                                  *scene_->lifecycle, camera, {}, std::move(views),
                                                  nullptr, {}, nullptr, {}, append));
            Capture capture{.viewport = std::move(viewport),
                            .pixels = std::vector<Pixel>(width * height),
                            .sampledTexture = sampledTexture};
            DUCT_TRY(
                device.ReadBuffer(staging, 0, std::as_writable_bytes(std::span{capture.pixels})));
            return Result<Capture>::Ok(std::move(capture));
        }();
        if (bindGroup.IsValid())
            device.FreeBindGroup(bindGroup);
        device.DestroyBuffer(staging);
        return result;
    }

  private:
    duct::rhi::ShaderHandle readShader_;
    duct::rhi::BindGroupLayoutHandle readBindings_;
    duct::rhi::PipelineHandle readLayout_, readPipeline_;
    duct::rhi::SamplerHandle sampler_;
};

TEST_F(ForwardDepthNormal, CoverageDepthAndViewNormalMatchUnderBothProjections) {
    using namespace duct;
    ASSERT_TRUE(Prepare(127, true, {}, 0, true).IsOk());
    scene_->world.ForEachEntityWith<scene::EnvironmentComponent>(
        [](auto, auto& environment) { environment.aoEnabled = false; });
    const auto initialized = SetupReadback();
    ASSERT_TRUE(initialized.IsOk()) << FormatError(initialized.GetError());
    auto camera = MakeExternalCameraView().Unwrap();
    render_runtime::ViewRequest view{.outputId = {"prepass.main"},
                                     .camera = render_runtime::ViewExternalCamera{camera},
                                     .indirectLightingView = render::IndirectLightingView::AOOnly,
                                     .extent = {128, 128}};
    for (bool perspective : {false, true}) {
        SCOPED_TRACE(perspective ? "rotated perspective" : "orthographic");
        if (perspective) {
            camera.cameraPosition = {.4F, .6F, 4};
            camera.viewMatrix =
                float4x4::TryLookAt(camera.cameraPosition, {0, 0, 0}, {0, 1, 0}).Unwrap();
            camera.projectionMatrix = float4x4::TryPerspective(.8F, 1, .1F, 20).Unwrap();
            camera.viewProjectionMatrix = camera.projectionMatrix * camera.viewMatrix;
            view.camera = render_runtime::ViewExternalCamera{camera};
            view.extent = {112, 96};
        }
        view.enableDepthNormalPrepass = false;
        const auto reference = Read({view});
        ASSERT_TRUE(reference.IsOk()) << FormatError(reference.GetError());
        view.enableDepthNormalPrepass = true;
        auto unlit = view;
        unlit.outputId = {"prepass.preview"};
        unlit.extent = {64, 48};
        unlit.enableDepthNormalPrepass = false;
        if (perspective) {
            const auto abandoned = Read({view, unlit}, true);
            ASSERT_TRUE(abandoned.IsErr());
            EXPECT_EQ(abandoned.GetError().Code(), ErrorCode::OperationCancelled);
        }
        const auto rendered = Read({view, unlit});
        ASSERT_TRUE(rendered.IsOk()) << FormatError(rendered.GetError());
        EXPECT_EQ(reference.Unwrap().viewport.pixels, rendered.Unwrap().viewport.pixels);

        const auto expected = camera.viewMatrix * float4{0, 0, 1, 0};
        const float3 expectedNormal{expected.x, expected.y, expected.z};
        std::size_t covered = 0, coverageErrors = 0, depthErrors = 0;
        float worstNormal = 0, worstUnit = 0;
        for (std::size_t i = 0; i < rendered.Unwrap().pixels.size(); ++i) {
            const auto got = rendered.Unwrap().pixels[i];
            const auto baseline = reference.Unwrap().pixels[i];
            const auto alpha = got.normal >> 24;
            const bool expectedCoverage = std::bit_cast<float>(baseline.depth) < 1.0F;
            coverageErrors += alpha != (expectedCoverage ? 255U : 0U);
            depthErrors += baseline.depth != got.depth;
            if (!expectedCoverage)
                continue;
            ++covered;
            const auto n = render_pipeline_forward::DecodeSceneViewNormal(
                {static_cast<std::uint8_t>(got.normal), static_cast<std::uint8_t>(got.normal >> 8),
                 static_cast<std::uint8_t>(got.normal >> 16), static_cast<std::uint8_t>(alpha)});
            ASSERT_TRUE(n.has_value()) << "pixel " << i;
            worstNormal = (std::max)(worstNormal, math::Length(*n - expectedNormal));
            worstUnit = (std::max)(worstUnit, std::abs(math::Length(*n) - 1.0F));
        }
        std::printf(
            "[DEPTH_NORMAL] %s coverage=%zu mismatches=%zu depth=%zu max_l2=%.8g unit=%.8g\n",
            perspective ? "perspective" : "orthographic", covered, coverageErrors, depthErrors,
            worstNormal, worstUnit);
        EXPECT_GT(covered, 100U);
        EXPECT_EQ(coverageErrors, 0U);
        EXPECT_EQ(depthErrors, 0U);
        EXPECT_LE(worstNormal, .002F);
        EXPECT_LE(worstUnit, 1e-5F);
    }
}

TEST_F(ForwardDepthNormal, MaskedAndFarPlaneCoverageRejectHolesAndIgnoreNormalMaps) {
    using namespace duct;
    ASSERT_TRUE(Prepare(127, true, {}, 0, true).IsOk());
    scene_->world.ForEachEntityWith<scene::EnvironmentComponent>(
        [](auto, auto& environment) { environment.aoEnabled = false; });
    const auto initialized = SetupReadback();
    ASSERT_TRUE(initialized.IsOk()) << FormatError(initialized.GetError());
    auto& world = scene_->world;
    auto& scene = scene_->scene;
    world.ForEachEntityWith<scene::MeshRenderer>(
        [](auto, auto& renderer) { renderer.visible = false; });

    const AssetId opaqueMesh{0xa210, 1}, maskedMesh{0xa210, 2};
    const float3 localNormal{.22F, -.3F, 1};
    RegisterMesh(scene_->resources, scene_->assets, opaqueMesh, "/prepass/solid.mesh",
                 MakeQuadMesh(-.18F, .18F, -.13F, .13F, localNormal));
    std::vector<StaticMeshVertex> vertices{
        {{-.3F, -.2F, 0}, localNormal, {}, {1, 0, 0, 1}, {0, 0}, {1, 1, 1, .5F}},
        {{.3F, -.2F, 0}, localNormal, {}, {1, 0, 0, 1}, {1, 0}, {1, 1, 1, .5F}},
        {{.3F, .2F, 0}, localNormal, {}, {1, 0, 0, 1}, {1, 1}, {1, 1, 1, .5F}},
        {{-.3F, .2F, 0}, localNormal, {}, {1, 0, 0, 1}, {0, 1}, {1, 1, 1, .5F}},
    };
    RegisterMesh(scene_->resources, scene_->assets, maskedMesh, "/prepass/masked.mesh",
                 MeshResource(std::move(vertices), {0, 1, 2, 0, 2, 3},
                              std::vector<MeshResource::SubMesh>{{0, 6, 0}}));
    const AssetId cutout{0xa210, 3}, bump{0xa210, 4};
    const auto texture = [&](AssetId id, const char* path, std::uint32_t width,
                             resource::TextureFormat format, std::vector<std::byte> bytes) {
        const auto loaded = scene_->resources.RegisterLoaded(
            path, resource::TextureResource(width, 1, format, std::move(bytes), 1));
        ASSERT_TRUE(loaded.IsOk()) << FormatError(loaded.GetError());
        const auto registered = scene_->assets.RegisterAsset(
            id, path, resource::Traits<resource::TextureResource>::GetTypeHash());
        ASSERT_TRUE(registered.IsOk()) << FormatError(registered.GetError());
    };
    using B = std::byte;
    texture(cutout, "/prepass/cutout.texture", 2, resource::TextureFormat::R8G8B8A8_SRGB,
            {B{255}, B{255}, B{255}, B{255}, B{255}, B{255}, B{255}, B{0}});
    texture(bump, "/prepass/bump.texture", 1, resource::TextureFormat::R8G8B8A8_UNorm,
            {B{240}, B{128}, B{180}, B{255}});

    resource::MaterialTextureSlots slots;
    slots.baseColorMap.texture.assetId = cutout;
    slots.baseColorMap.sampling.texCoord = 1;
    slots.baseColorMap.sampling.transform = {.offset = {.25F, 0}, .scale = {.5F, 1}};
    slots.baseColorMap.sampling.sampler.minFilter = resource::TextureMinFilter::Nearest;
    slots.baseColorMap.sampling.sampler.magFilter = resource::TextureFilter::Nearest;
    const AssetId solid{0xa210, 5}, mask{0xa210, 6}, bumped{0xa210, 7};
    const auto material = [&](AssetId id, const char* path, auto mode,
                              resource::MaterialTextureSlots tex) {
        const auto loaded = scene_->resources.RegisterLoaded(
            path, MaterialResource({.6F, .3F, .15F, 1}, 0, .5F, 1, {}, tex, mode, .5F, true));
        ASSERT_TRUE(loaded.IsOk()) << FormatError(loaded.GetError());
        const auto registered = scene_->assets.RegisterAsset(
            id, path, resource::Traits<MaterialResource>::GetTypeHash());
        ASSERT_TRUE(registered.IsOk()) << FormatError(registered.GetError());
    };
    material(solid, "/prepass/solid.mat", MaterialAlphaMode::Opaque, {});
    material(mask, "/prepass/mask.mat", MaterialAlphaMode::Mask, slots);
    resource::MaterialTextureSlots bumpedSlots;
    bumpedSlots.normalMap.texture.assetId = bump;
    material(bumped, "/prepass/bump.mat", MaterialAlphaMode::Opaque, bumpedSlots);

    const auto place = [&](AssetId mesh, AssetId mat, scene::Transform pose) {
        const auto entity = scene.CreateEntity().Unwrap();
        EXPECT_TRUE(scene.SetTransform(entity, pose).IsOk());
        auto& renderer = world.AddComponent<scene::MeshRenderer>(entity).Unwrap().get();
        renderer.meshRef.assetId = mesh;
        renderer.materials = {{mat}};
        return entity;
    };
    const scene::Transform mirror{.position = {.44F, .45F, 0}, .scale = {-1.3F, .7F, 1.2F}};
    const scene::Transform back{.position = {.44F, -.4F, 0},
                                .rotation =
                                    math::TryFromToRotation({0, 0, 1}, {0, 0, -1}).Unwrap()};
    const auto mirrorEntity = place(opaqueMesh, solid, mirror);
    place(opaqueMesh, solid, back);
    // With ortho near=1, far=17 and eye.z=5, z=-12 maps to the exact clear depth.
    place(opaqueMesh, solid, {.position = {-.45F, -.63F, -12}});
    place(opaqueMesh, solid, {.position = {-.45F, .63F, 4.125F}});
    place(maskedMesh, mask, {.position = {-.45F, .12F, -11.9999F}});

    auto camera = MakeExternalCameraView().Unwrap();
    camera.projectionMatrix = float4x4::Ortho(-1, 1, -1, 1, 1, 17);
    camera.viewProjectionMatrix = camera.projectionMatrix * camera.viewMatrix;
    render_runtime::ViewRequest view{.outputId = {"prepass.mask"},
                                     .camera = render_runtime::ViewExternalCamera{camera},
                                     .extent = {128, 128}};
    const auto reference = Read({view});
    ASSERT_TRUE(reference.IsOk()) << FormatError(reference.GetError());
    view.enableDepthNormalPrepass = true;
    const auto prepass = Read({view});
    ASSERT_TRUE(prepass.IsOk()) << FormatError(prepass.GetError());
    EXPECT_EQ(prepass.Unwrap().viewport.pixels, reference.Unwrap().viewport.pixels);
    std::size_t coverageErrors = 0, depthErrors = 0, farCovered = 0;
    for (std::size_t i = 0; i < prepass.Unwrap().pixels.size(); ++i) {
        const auto baseline = reference.Unwrap().pixels[i];
        const auto got = prepass.Unwrap().pixels[i];
        const auto z = std::bit_cast<float>(baseline.depth);
        coverageErrors += (got.normal >> 24) != (z < 1.0F ? 255U : 0U);
        depthErrors += got.depth != baseline.depth;
        farCovered += (got.normal >> 24) == 255U && z >= (65534.0F / 65535.0F);
    }
    EXPECT_EQ(coverageErrors, 0U);
    EXPECT_EQ(depthErrors, 0U);
    EXPECT_GT(farCovered, 100U) << "alpha == cutoff must cover near the far plane";
    const auto pixel = [&](float x, float y) {
        const auto px = static_cast<std::size_t>((1 + x) * 64);
        const auto py = static_cast<std::size_t>((1 - y) * 64);
        return prepass.Unwrap().pixels[py * 128 + px].normal;
    };
    EXPECT_EQ(pixel(-.45F, -.63F), 0U) << "exact far-depth fragment is not covered";
    EXPECT_EQ(pixel(-.45F, .63F), 0U) << "near-clipped geometry is not covered";
    EXPECT_EQ(pixel(-.28F, .12F), 0U) << "transformed UV1 cutout hole";
    EXPECT_EQ(pixel(-.63F, .12F) >> 24, 255U) << "cutoff equality survives on the opaque texel";

    float maxError = 0.0F;
    for (auto [pose, sign] : {std::pair{mirror, 1.0F}, {back, -1.0F}}) {
        const auto model = float4x4::TRS(pose.position, pose.rotation, pose.scale);
        const auto worldN =
            model.TryInverse().Unwrap().Transposed() *
            float4{localNormal.x * sign, localNormal.y * sign, localNormal.z * sign, 0};
        const auto out = camera.viewMatrix * float4{worldN.x, worldN.y, worldN.z, 0};
        const auto expected = math::Normalize(float3{out.x, out.y, out.z});
        const auto packed = pixel(pose.position.x, pose.position.y);
        const auto decoded = render_pipeline_forward::DecodeSceneViewNormal(
            {static_cast<std::uint8_t>(packed), static_cast<std::uint8_t>(packed >> 8),
             static_cast<std::uint8_t>(packed >> 16), static_cast<std::uint8_t>(packed >> 24)});
        ASSERT_TRUE(decoded.has_value());
        maxError = (std::max)(maxError, math::Length(*decoded - expected));
    }
    EXPECT_LE(maxError, .002F);
    world.TryGetComponent<scene::MeshRenderer>(mirrorEntity)->materials[0] = {.assetId = bumped};
    const auto normalMapped = Read({view});
    ASSERT_TRUE(normalMapped.IsOk()) << FormatError(normalMapped.GetError());
    EXPECT_EQ(prepass.Unwrap().pixels, normalMapped.Unwrap().pixels);
    EXPECT_NE(prepass.Unwrap().viewport.pixels, normalMapped.Unwrap().viewport.pixels);
    std::printf("[DEPTH_NORMAL_FAR] covered=%zu coverage_mismatches=%zu depth_mismatches=%zu "
                "mirrored_and_back_l2=%.8g normal_map_invariant=%d\n",
                farCovered, coverageErrors, depthErrors, maxError,
                prepass.Unwrap().pixels == normalMapped.Unwrap().pixels);
    world.ForEachEntityWith<scene::EnvironmentComponent>(
        [](auto, auto& environment) { environment.aoEnabled = true; });
    const auto ao = Read({view}, false, "SceneGTAO", 0, 1);
    ASSERT_TRUE(ao.IsOk()) << FormatError(ao.GetError());
    std::size_t background = 0, wrongBackground = 0;
    for (const auto& value : ao.Unwrap().pixels) {
        if ((value.normal >> 24) != 0U)
            continue;
        ++background;
        wrongBackground += std::bit_cast<float>(value.depth) != 1.0F;
    }
    const auto hole = ao.Unwrap().pixels[56 * 128 + 46];
    EXPECT_EQ(hole.normal, 0U) << "UV-transformed Cutout hole";
    EXPECT_EQ(std::bit_cast<float>(hole.depth), 1.0F);
    EXPECT_GT(background, 100U);
    EXPECT_EQ(wrongBackground, 0U);
    std::printf("[GTAO cutout] background=%zu wrong_clear=%zu\n", background, wrongBackground);
}

class ForwardGtao : public ForwardDepthNormal {
  protected:
    auto Camera(bool perspective, duct::render::Extent2D extent, float3 eye = {0, 0, 3},
                float3 target = {0, 0, 0}, float3 up = {0, 1, 0}) -> duct::scene::CameraView {
        duct::scene::CameraView camera;
        camera.hasActiveCamera = true;
        camera.cameraPosition = eye;
        camera.viewMatrix = float4x4::TryLookAt(eye, target, up).Unwrap();
        camera.projectionMatrix =
            perspective ? float4x4::TryPerspective(0.785398163F,
                                                   static_cast<float>(extent.width) /
                                                       static_cast<float>(extent.height),
                                                   0.1F, 100.0F)
                              .Unwrap()
                        : float4x4::Ortho(-1.2F, 1.2F, -1.2F, 1.2F, 0.1F, 100.0F);
        camera.viewProjectionMatrix = camera.projectionMatrix * camera.viewMatrix;
        return camera;
    }

    auto View(duct::scene::CameraView camera, duct::render::Extent2D extent)
        -> duct::render_runtime::ViewRequest {
        namespace rt = duct::render_runtime;
        return {.outputId = {"gtao.fixture"},
                .camera = rt::ViewExternalCamera{camera},
                .indirectLightingView = duct::render::IndirectLightingView::AOOnly,
                .extent = extent,
                .enableDepthNormalPrepass = true};
    }

    auto Surface(AssetId mesh, const char* path, MeshResource data,
                 duct::scene::Transform pose = {}) -> duct::ecs::EntityHandle {
        using namespace duct;
        RegisterMesh(scene_->resources, scene_->assets, mesh, path, std::move(data));
        const auto entity = scene_->scene.CreateEntity().Unwrap();
        EXPECT_TRUE(scene_->scene.SetTransform(entity, pose).IsOk());
        auto& renderer = scene_->world.AddComponent<scene::MeshRenderer>(entity).Unwrap().get();
        renderer.meshRef.assetId = mesh;
        renderer.materials = {{AssetId{0x8102, 0}}};
        return entity;
    }

    void HideSeedMesh() {
        scene_->world.ForEachEntityWith<duct::scene::MeshRenderer>(
            [](auto, auto& renderer) { renderer.visible = false; });
    }

    auto Environment() -> duct::scene::EnvironmentComponent& {
        duct::scene::EnvironmentComponent* environment = nullptr;
        scene_->world.ForEachEntityWith<duct::scene::EnvironmentComponent>(
            [&](auto, auto& candidate) { environment = &candidate; });
        return *environment;
    }

    static auto Byte(Pixel pixel) -> unsigned {
        return static_cast<unsigned>(std::lround(std::bit_cast<float>(pixel.depth) * 255.0F));
    }

    static auto LinearDepth(float depth, const float4x4& projection) -> double {
        const auto& m = projection.m;
        const auto d = static_cast<double>(depth);
        return -(m[3][2] - d * m[3][3]) / (d * m[2][3] - m[2][2]);
    }
};

auto TemporalResources(const duct::gpu_runtime::Runtime& gpu) {
    const auto report = gpu.CaptureLeakReport();
    std::vector<std::tuple<std::string, std::uint32_t, std::uint32_t>> ids;
    for (const auto* category : {&report.poolAllocations, &report.descriptorAllocations})
        for (const auto& record : *category)
            if (record.debugName.starts_with("motion_") || record.debugName.starts_with("gtao_") ||
                record.debugName == "dynamic_motion")
                ids.emplace_back(record.debugName, record.handleIndex, record.handleGeneration);
    std::ranges::sort(ids);
    return ids;
}

void WriteTemporalEvidence(const char* name, std::span<const std::byte> data) {
    using namespace duct;
    const auto root = tests::rendering::detail::CurrentGpuGateEvidenceRoot();
    ASSERT_TRUE(root.IsOk()) << FormatError(root.GetError());
    if (root.Unwrap()) {
        const auto written =
            tests::rendering::detail::WriteEvidenceBytes(*root.Unwrap(), name, data);
        ASSERT_TRUE(written.IsOk()) << FormatError(written.GetError());
    }
}

template <class Pixels> void WriteMotionEvidence(const char* name, const Pixels& pixels) {
    std::vector<std::array<float, 2>> velocities;
    velocities.reserve(pixels.size());
    for (const auto& pixel : pixels)
        velocities.push_back({std::bit_cast<float>(pixel.depth), pixel.green});
    ASSERT_NO_FATAL_FAILURE(WriteTemporalEvidence(name, std::as_bytes(std::span{velocities})));
}

TEST_F(ForwardGtao, CameraMotionProjectsGeometryAndSkyInLogicalUv) {
    using namespace duct;
    ASSERT_TRUE(Prepare(255, true, {}, 0, true).IsOk());
    ASSERT_TRUE(SetupReadback().IsOk());
    HideSeedMesh();
    Surface({0xa22c, 1}, "/motion/plane.mesh", MakeQuadMesh(-.7F, .7F, -.55F, .65F),
            {.position = {.08F, .19F, 0}});
    constexpr render::Extent2D extent{113, 87};
    const auto initial = Camera(true, extent);
    auto view = View(initial, extent);
    const auto zero = [&](const auto& request) {
        const auto captured = Read({request}, false, "SceneMotion", 0, std::nullopt, false);
        ASSERT_TRUE(captured.IsOk()) << FormatError(captured.GetError());
        for (const auto value : captured.Unwrap().pixels) {
            EXPECT_NEAR(std::bit_cast<float>(value.depth), 0.0F, 1e-4F);
            EXPECT_NEAR(value.green, 0.0F, 1e-4F);
        }
    };
    ASSERT_NO_FATAL_FAILURE(zero(view)); // First frame.
    ASSERT_NO_FATAL_FAILURE(zero(view)); // Stationary camera.

    constexpr float3 translation{.17F, -.24F, .36F};
    const auto previous = Camera(true, extent, initial.cameraPosition + translation, translation);
    view.camera = render_runtime::ViewExternalCamera{previous};
    const auto translated = Read({view}, false, "SceneMotion", 0, std::nullopt, false);
    ASSERT_TRUE(translated.IsOk()) << FormatError(translated.GetError());
    std::size_t skyPixels = 0;
    bool geometryMoved = false;
    for (const auto& value : translated.Unwrap().pixels) {
        const auto x = std::bit_cast<float>(value.depth);
        if ((value.normal >> 24U) == 0) {
            ++skyPixels;
            EXPECT_EQ(x, 0.0F);
            EXPECT_EQ(value.green, 0.0F);
        } else {
            geometryMoved |= std::abs(x) > .01F || std::abs(value.green) > .01F;
        }
    }
    EXPECT_GT(skyPixels, 100U);
    EXPECT_TRUE(geometryMoved);

    const auto next = Camera(true, extent, {.14F, -.21F, 3.17F}, {.28F, .32F, 0.0F});
    view.camera = render_runtime::ViewExternalCamera{next};
    const auto aborted = Read({view}, true, "SceneMotion", 0, std::nullopt, false);
    ASSERT_TRUE(aborted.IsErr());
    ASSERT_EQ(aborted.GetError().Code(), ErrorCode::OperationCancelled);
    const auto captured = Read({view}, false, "SceneMotion", 0, std::nullopt, false);
    ASSERT_TRUE(captured.IsOk()) << FormatError(captured.GetError());
    const auto inverse = next.viewProjectionMatrix.TryInverse().Unwrap();
    std::array<std::size_t, 2> counts{};
    float maxError = 0;
    for (std::uint32_t y = 3; y + 3 < extent.height; ++y) {
        for (std::uint32_t x = 3; x + 3 < extent.width; ++x) {
            const auto value = captured.Unwrap().pixels[y * extent.width + x];
            const bool covered = (value.normal >> 24U) != 0;
            const math::float2 uv{(float(x) + .5F) / float(extent.width),
                                  (float(y) + .5F) / float(extent.height)};
            const auto farPoint = inverse * float4{uv.x * 2 - 1, uv.y * 2 - 1, 1, 1};
            auto world = farPoint / farPoint.w;
            float4 clip;
            if (covered) {
                const auto eye = next.cameraPosition;
                const auto offset = world - float4{eye.x, eye.y, eye.z, 1};
                world -= offset * (world.z / offset.z);
                clip = previous.viewProjectionMatrix * world;
            } else {
                // A pinhole ray has w=0; its previous projection cannot see camera translation.
                const float tanHalfFov = std::tan(0.785398163F * .5F);
                const float aspect = float(extent.width) / float(extent.height);
                const float3 ray{(uv.x * 2 - 1) * tanHalfFov * aspect, (1 - uv.y * 2) * tanHalfFov,
                                 -1};
                const auto& r = next.viewMatrix.m;
                const float4 direction{r[0][0] * ray.x + r[0][1] * ray.y + r[0][2] * ray.z,
                                       r[1][0] * ray.x + r[1][1] * ray.y + r[1][2] * ray.z,
                                       r[2][0] * ray.x + r[2][1] * ray.y + r[2][2] * ray.z, 0};
                clip = previous.viewProjectionMatrix * direction;
            }
            const math::float2 expected{uv.x - (.5F + .5F * clip.x / clip.w),
                                        uv.y - (.5F + .5F * clip.y / clip.w)};
            const float vx = std::bit_cast<float>(value.depth);
            ASSERT_TRUE(std::isfinite(vx) && std::isfinite(value.green));
            maxError = (std::max)({maxError, std::abs(vx - expected.x),
                                   std::abs(value.green - expected.y)});
            ++counts[covered];
        }
    }
    EXPECT_GT(counts[0], 100U);
    EXPECT_GT(counts[1], 100U);
    EXPECT_LE(maxError, 2e-3F);
    ASSERT_NO_FATAL_FAILURE(WriteMotionEvidence("motion_camera.f32", captured.Unwrap().pixels));
    std::printf("[Motion camera] geometry=%zu sky=%zu maxError=%g UV\n", counts[1], counts[0],
                maxError);
    view.exposureContext.cameraCut = true;
    ASSERT_NO_FATAL_FAILURE(zero(view));
    view.exposureContext.cameraCut = false;
    view.extent = {117, 91};
    ASSERT_NO_FATAL_FAILURE(zero(view));
}

TEST_F(ForwardGtao, MovingOpaqueAndMaskedDrawsOverwriteCameraVelocityAtEqualDepth) {
    using namespace duct;
    ASSERT_TRUE(Prepare(255, true, {}, 0, true).IsOk());
    ASSERT_TRUE(SetupReadback().IsOk());
    HideSeedMesh();
    constexpr AssetId mask{0xa22c, 4};
    ASSERT_TRUE(scene_->assets
                    .RegisterAsset(mask, "/motion/mask.mat",
                                   resource::Traits<MaterialResource>::GetTypeHash())
                    .IsOk());
    ASSERT_TRUE(scene_->resources
                    .RegisterLoaded(
                        "/motion/mask.mat",
                        MaterialResource{
                            {1, 1, 1, 1}, 0, .7F, 1, {}, {}, MaterialAlphaMode::Mask, .5F, true})
                    .IsOk());
    const auto quad = [] { return MakeQuadMesh(-.29F, .29F, -.35F, .35F); };
    const auto opaque =
        Surface({0xa22c, 2}, "/motion/opaque.mesh", quad(), {.position = {-.6F, 0, 0}});
    const auto maskQuad = quad();
    const auto source = maskQuad.GetVertices();
    std::vector<StaticMeshVertex> vertices(source.begin(), source.end());
    for (auto& vertex : vertices)
        vertex.color.w = vertex.position.x > 0.0F ? 1.0F : 0.0F;
    const auto masked = Surface({0xa22c, 3}, "/motion/masked.mesh",
                                MeshResource(std::move(vertices), {0, 1, 2, 0, 2, 3},
                                             std::vector<MeshResource::SubMesh>{{0, 6, 0}}),
                                {.position = {.6F, 0, 0}});
    scene_->world.TryGetComponent<scene::MeshRenderer>(masked)->materials = {{mask}};
    constexpr render::Extent2D extent{128, 96};
    const auto camera = Camera(false, extent);
    const auto view = View(camera, extent);
    auto baseline = Read({view}, false, "SceneMotion", 0, std::nullopt, false);
    ASSERT_TRUE(baseline.IsOk()) << FormatError(baseline.GetError());
    const auto rotation = math::Quat::FromEuler(0, 0, .2F);
    ASSERT_TRUE(
        scene_->scene.SetTransform(opaque, {.position = {-.47F, .17F, 0}, .rotation = rotation})
            .IsOk());
    ASSERT_TRUE(
        scene_->scene.SetTransform(masked, {.position = {.49F, -.16F, 0}, .rotation = rotation})
            .IsOk());
    const auto result = Read({view}, false, "SceneMotion", 0, std::nullopt, true);
    ASSERT_TRUE(result.IsOk()) << FormatError(result.GetError());
    const auto inverse = camera.viewProjectionMatrix.TryInverse().Unwrap();
    std::array<std::size_t, 2> counts{};
    std::size_t cutoutPixels = 0;
    float maxError = 0;
    for (std::uint32_t y = 0; y < extent.height; ++y) {
        for (std::uint32_t x = 0; x < extent.width; ++x) {
            const auto p = result.Unwrap().pixels[y * extent.width + x];
            const auto vx = std::bit_cast<float>(p.depth);
            const math::float2 uv{(float(x) + .5F) / float(extent.width),
                                  (float(y) + .5F) / float(extent.height)};
            const auto world = inverse * float4{uv.x * 2 - 1, uv.y * 2 - 1, 0, 1};
            const bool right = world.x > 0;
            const float3 translation = right ? float3{.49F, -.16F, 0} : float3{-.47F, .17F, 0};
            const float3 local =
                rotation.Conjugate().RotateVector(float3{world.x, world.y, 0} - translation);
            if (right && local.x > -.27F && local.x < -.02F && std::abs(local.y) < .33F) {
                EXPECT_EQ(p.normal >> 24U, 0U);
                ++cutoutPixels;
            }
            if ((p.normal >> 24U) == 0U) {
                EXPECT_NEAR(vx, 0.0F, 1e-4F);
                EXPECT_NEAR(p.green, 0.0F, 1e-4F);
                continue;
            }
            const auto clip =
                camera.viewProjectionMatrix * float4{local.x + (right ? .6F : -.6F), local.y, 0, 1};
            const math::float2 expected{uv.x - (.5F + .5F * clip.x), uv.y - (.5F + .5F * clip.y)};
            ASSERT_TRUE(std::isfinite(vx) && std::isfinite(p.green));
            maxError =
                (std::max)({maxError, std::abs(vx - expected.x), std::abs(p.green - expected.y)});
            ++counts[right];
        }
    }
    EXPECT_GT(counts[0], 100U);
    EXPECT_GT(counts[1], 100U);
    EXPECT_GT(cutoutPixels, 100U);
    EXPECT_LE(maxError, 2e-3F);
    ASSERT_NO_FATAL_FAILURE(WriteMotionEvidence("motion_dynamic.f32", result.Unwrap().pixels));
    std::printf("[Motion dynamic] opaque=%zu mask=%zu maxError=%g UV\n", counts[0], counts[1],
                maxError);
    auto& gpu = *setup_->context.gpuRuntime;
    auto warmed = TemporalResources(gpu);
    std::array<rhi::TextureHandle, 2> motionTextures{};
    for (int i = 0; i < 6; ++i) {
        const float x = i % 2 == 0 ? -.55F : -.47F;
        ASSERT_TRUE(
            scene_->scene.SetTransform(opaque, {.position = {x, .17F, 0}, .rotation = rotation})
                .IsOk());
        const auto moved = Read({view}, false, "SceneMotion", 0, 1, true);
        ASSERT_TRUE(moved.IsOk()) << FormatError(moved.GetError());
        gpu.CollectRetired();
        if (i == 1)
            warmed = TemporalResources(gpu);
        if (i < 2)
            motionTextures[i] = moved.Unwrap().sampledTexture;
        if (i > 1)
            EXPECT_EQ(TemporalResources(gpu), warmed);
        EXPECT_EQ(moved.Unwrap().sampledTexture, motionTextures[i % 2]);
    }
}

TEST_F(ForwardGtao, TemporalHistoryStabilizesContactAndReleasesViewSlots) {
    using namespace duct;
    ASSERT_TRUE(Prepare(255, true, {}, 0, true).IsOk());
    ASSERT_TRUE(SetupReadback().IsOk());
    HideSeedMesh();
    Surface({0xa22c, 5}, "/temporal/receiver.mesh", MakeQuadMesh(0, 3, -3, 3));
    const auto wall = Surface({0xa22c, 6}, "/temporal/wall.mesh", MakeQuadMesh(-.9F, 0, -3, 3),
                              {.rotation = math::TryFromToRotation({0, 0, 1}, {1, 0, 0}).Unwrap()});
    constexpr render::Extent2D extent{203, 159};
    const auto camera = Camera(false, extent, {1.2F, 0, 3}, {.35F, 0, 0});
    auto view = View(camera, extent);
    view.exposureContext.cameraCut = true;
    const auto spatial = Read({view}, false, "SpatialGTAO", 0, 1);
    ASSERT_TRUE(spatial.IsOk()) << FormatError(spatial.GetError());
    const auto first = Read({view}, false, "SceneGTAO", 0, 1);
    ASSERT_TRUE(first.IsOk()) << FormatError(first.GetError());
    EXPECT_EQ(first.Unwrap().pixels, spatial.Unwrap().pixels);
    view.exposureContext.cameraCut = false;
    auto& gpu = *setup_->context.gpuRuntime;
    const auto& baseline = first.Unwrap();
    const auto noise = [&](const Capture& image) {
        std::size_t count = 0;
        double sum = 0, sumSquares = 0;
        for (std::uint32_t y = 12; y + 12 < extent.height; ++y) {
            for (std::uint32_t x = 4; x + 4 < extent.width; ++x) {
                const auto i = y * extent.width + x;
                const auto a = Byte(baseline.pixels[i]);
                if (a < 12 || a >= 245 || (baseline.pixels[i].normal >> 24U) == 0)
                    continue;
                const double next = Byte(image.pixels[i + extent.width]);
                const double prev = Byte(image.pixels[i - extent.width]);
                const double hp = double(Byte(image.pixels[i])) - (prev + next) * .5;
                sum += hp;
                sumSquares += hp * hp;
                ++count;
            }
        }
        EXPECT_GT(count, 100U);
        const auto n = double((std::max)(count, std::size_t{1}));
        return std::sqrt((std::max)(0., sumSquares / n - (sum / n) * (sum / n)));
    };
    std::optional<gpu_runtime::LedgerSnapshot> warmed;
    const auto temporalHandles = [&] { return TemporalResources(gpu); };
    auto handles = temporalHandles();
    auto last = first.Unwrap();
    std::array<rhi::TextureHandle, 2> aoTextures{};
    for (int i = 0; i < 12; ++i) {
        auto result = Read({view}, false, "SceneGTAO", 0, 1);
        ASSERT_TRUE(result.IsOk()) << FormatError(result.GetError());
        last = std::move(result).Unwrap();
        gpu.CollectRetired();
        const auto ledger = gpu.CaptureLedgerSnapshot();
        if (i == 2 || i == 3)
            aoTextures[i % 2] = last.sampledTexture;
        if (i == 3) {
            warmed = ledger;
            handles = temporalHandles();
            EXPECT_FALSE(handles.empty());
        }
        if (i > 3) {
            EXPECT_EQ(ledger.runtimeAllocationLiveCount, warmed->runtimeAllocationLiveCount);
            EXPECT_EQ(ledger.descriptorLiveCount, warmed->descriptorLiveCount);
            EXPECT_EQ(temporalHandles(), handles);
            EXPECT_EQ(last.sampledTexture, aoTextures[i % 2]);
        }
    }
    const auto singleNoise = noise(first.Unwrap());
    const auto stableNoise = noise(last);
    std::printf("[GTAO temporal] contact high-pass sigma=%g -> %g levels\n", singleNoise,
                stableNoise);
    EXPECT_GT(singleNoise, 0.0);
    EXPECT_LE(stableNoise, .65 * singleNoise);
    std::vector<std::uint8_t> aoPixels;
    aoPixels.reserve(last.pixels.size());
    for (const auto& p : last.pixels)
        aoPixels.push_back(static_cast<std::uint8_t>(Byte(p)));
    ASSERT_NO_FATAL_FAILURE(
        WriteTemporalEvidence("gtao_temporal.r8", std::as_bytes(std::span{aoPixels})));

    // More than 5% along view Z: comparing current and previous linear Z directly rejects
    // the whole receiver. A correctly reprojected view still differs from its space-only result.
    const auto axis = math::Normalize(camera.cameraPosition - float3{.35F, 0, 0});
    view.camera = render_runtime::ViewExternalCamera{
        Camera(false, extent, camera.cameraPosition + axis * .4F, {.35F, 0, 0})};
    const auto moved = Read({view}, false, "SceneGTAO", 0, 1);
    ASSERT_TRUE(moved.IsOk()) << FormatError(moved.GetError());
    view.exposureContext.cameraCut = true;
    const auto reset = Read({view}, false, "SceneGTAO", 0, 1);
    ASSERT_TRUE(reset.IsOk()) << FormatError(reset.GetError());
    EXPECT_NE(moved.Unwrap().pixels, reset.Unwrap().pixels);

    view.exposureContext.cameraCut = false;
    scene_->world.TryGetComponent<scene::MeshRenderer>(wall)->visible = false;
    const auto exposed = Read({view}, false, "SceneGTAO", 0, 1);
    ASSERT_TRUE(exposed.IsOk()) << FormatError(exposed.GetError());
    const auto darkest = (std::ranges::min)(exposed.Unwrap().pixels | std::views::transform(Byte));
    EXPECT_GE(darkest, 253U);
    const auto activeHistories = [&] {
        return std::ranges::count_if(temporalHandles(), [](const auto& key) {
            return std::get<0>(key).ends_with("_history");
        });
    };
    EXPECT_EQ(activeHistories(), 4);
    auto second = view;
    second.outputId.value = "gtao.aux";
    second.extent = {67, 59};
    const auto twoViews = Read({view, second}, false, "SceneGTAO", 0, 2);
    ASSERT_TRUE(twoViews.IsOk()) << FormatError(twoViews.GetError());
    EXPECT_EQ(activeHistories(), 8);
    const auto abortedDetach = Read({view}, true, "SceneGTAO", 0, 1);
    ASSERT_TRUE(abortedDetach.IsErr());
    EXPECT_EQ(abortedDetach.GetError().Code(), ErrorCode::OperationCancelled);
    gpu.CollectRetired();
    EXPECT_EQ(activeHistories(), 8);
    view.extent = {131, 109};
    const auto resized = Read({view}, false, "SceneGTAO", 0, 1);
    ASSERT_TRUE(resized.IsOk()) << FormatError(resized.GetError());
    gpu.CollectRetired();
    EXPECT_EQ(activeHistories(), 4);
    const auto expectNoMotion = [](const frame_graph::Builder& builder) {
        EXPECT_EQ(std::ranges::count_if(
                      builder.GetDeclarations(),
                      [](const auto& pass) { return pass.name.starts_with("motion_"); }),
                  0);
    };
    Environment().aoEnabled = false;
    const auto disabled = Read({view}, false, {}, 0, 0, false, expectNoMotion);
    ASSERT_TRUE(disabled.IsOk()) << FormatError(disabled.GetError());
    Environment().aoEnabled = true;
    Environment().aoIntensity = 0;
    const auto zeroIntensity = Read({view}, false, {}, 0, 0, false, expectNoMotion);
    ASSERT_TRUE(zeroIntensity.IsOk()) << FormatError(zeroIntensity.GetError());
    gpu.CollectRetired();
    EXPECT_EQ(activeHistories(), 0);
    ASSERT_TRUE(scene_->Shutdown().IsOk());
    gpu.CollectRetired();
    EXPECT_TRUE(temporalHandles().empty());
}

class ForwardTemporalPerformance : public ForwardGtao {
  protected:
    auto GpuBasedValidation() const noexcept -> bool override { return false; }
};

TEST_F(ForwardTemporalPerformance, MotionAndTemporalAoAt1080p) {
    using namespace duct;
#if defined(_MSC_VER) && defined(_WIN32)
    char* value = nullptr;
    std::size_t length = 0;
    ASSERT_EQ(_dupenv_s(&value, &length, "DUCT_TEMPORAL_GPU_TIMING"), 0);
    const std::unique_ptr<char, decltype(&std::free)> enabled(value, &std::free);
    if (!enabled)
#else
    if (!std::getenv("DUCT_TEMPORAL_GPU_TIMING"))
#endif
        GTEST_SKIP() << "Set DUCT_TEMPORAL_GPU_TIMING for the 1080p timestamp fixture";
    ASSERT_TRUE(Prepare(255, true, {}, 0, true).IsOk());
    HideSeedMesh();
    Surface({0xa22c, 7}, "/timing/receiver.mesh", MakeQuadMesh(-3, 3, -3, 3));
    auto& context = setup_->context;
    ASSERT_TRUE(context.adapter.has_value());
    std::printf("[Temporal timing adapter] %s\n", context.adapter->name.c_str());
    const auto timer = app::GpuFrameTimer::Create(*context.device, 4);
    ASSERT_TRUE(timer.IsOk()) << FormatError(timer.GetError());
    ASSERT_TRUE(timer.Unwrap());
    constexpr render::Extent2D extent{1920, 1080};
    const auto camera = Camera(true, extent);
    const auto view = View(camera, extent);
    std::array<std::vector<double>, 2> samples;
    for (int i = 0; i < 24; ++i) {
        const auto result = RenderAndReadViewport(
            *context.platform, *context.device, context.primaryPresentationTarget, *scene_->runtime,
            *scene_->lifecycle, camera, {}, {view}, nullptr, {}, nullptr, {}, {}, 0.F,
            timer.Unwrap().get());
        ASSERT_TRUE(result.IsOk()) << FormatError(result.GetError());
        if (i < 4)
            continue;
        const auto& latest = timer.Unwrap()->Latest();
        ASSERT_EQ(latest.status, app::GpuTimingStatus::Ready);
        for (std::uint32_t passIndex = 0; passIndex < samples.size(); ++passIndex) {
            const auto pass = std::ranges::find(
                latest.passes,
                std::string(passIndex == 0 ? "motion_camera/" : "gtao_temporal/") +
                    view.outputId.value,
                &app::GpuPassTiming::name);
            ASSERT_NE(pass, latest.passes.end());
            samples[passIndex].push_back(pass->gpuNs / 1.0e6);
        }
    }
    for (auto& values : samples)
        std::ranges::sort(values);
    std::printf("[Temporal timing 1080p] MotionCamera P50=%.3f ms P95=%.3f ms; "
                "GtaoTemporal P50=%.3f ms P95=%.3f ms\n",
                .5 * (samples[0][9] + samples[0][10]), samples[0][18],
                .5 * (samples[1][9] + samples[1][10]), samples[1][18]);
}

class ForwardTaa : public ForwardGtao {
  protected:
    auto LitView(duct::scene::CameraView camera, duct::render::Extent2D extent)
        -> duct::render_runtime::ViewRequest {
        auto view = View(camera, extent);
        view.outputId.value = "taa.fixture";
        view.indirectLightingView = duct::render::IndirectLightingView::Normal;
        return view;
    }

    auto TaaResources(std::string_view prefix = "taa_") const {
        const auto report = setup_->context.gpuRuntime->CaptureLeakReport();
        std::vector<std::tuple<std::string, std::string, std::uint32_t, std::uint32_t>> ids;
        for (const auto* category : {&report.poolAllocations, &report.descriptorAllocations})
            for (const auto& record : *category)
                if (record.debugName.starts_with(prefix) && record.handleKind != "Sampler")
                    ids.emplace_back(record.handleKind, record.debugName, record.handleIndex,
                                     record.handleGeneration);
        std::ranges::sort(ids);
        return ids;
    }
};

class ForwardPcss : public ForwardTaa {
  protected:
    static constexpr duct::render::Extent2D kExtent{384, 192};

    auto SetupShadows(bool local) -> duct::Result<void> {
        using namespace duct;
        DUCT_TRY(Prepare(255, !local, {}, std::nullopt, true));
        DUCT_TRY(SetupReadback());
        HideSeedMesh();
        receiver_ = Surface({0xc552, 1}, "/pcss/receiver.mesh", MakeQuadMesh(-5, 5, -3, 3));
        caster_ = Surface({0xc552, 2}, "/pcss/caster.mesh", MakeQuadMesh(0, .5F, -1, 1));
        scene_->world.ForEachEntityWith<scene::DirectionalLight>([&](auto entity, auto& light) {
            sunEntity_ = entity;
            sun_ = &light;
        });
        sun_->ambientStrength = 0.F;
        sun_->castsShadow = !local;
        sun_->angularDiameter = math::kPi / 90.F;
        scene_->shaderLibrary.reset();
        DUCT_TRY(scene_->scene.SetTransform(
            sunEntity_, {.rotation = math::TryFromToRotation({0, 0, -1}, {.8F, 0, 1}).Unwrap()}));
        if (local) {
            DUCT_TRY_ASSIGN(const auto lamp, scene_->scene.CreateEntity());
            DUCT_TRY(scene_->scene.SetTransform(lamp, {.position = {1.4F, 0, 2.F}}));
            DUCT_TRY_ASSIGN(
                auto point,
                scene_->world.AddComponent<scene::PointLight>(
                    lamp, scene::PointLight{.intensity = 12, .range = 5, .castsShadow = true}));
            point_ = &point.get();
        }
        return PositionCaster(local ? .45F : 4.F);
    }

    auto PositionCaster(float distance) -> duct::Result<void> {
        // Keep the left shadow edge at receiver x=0, clear of the projected caster.
        return scene_->scene.SetTransform(
            caster_, {.position = {(point_ ? .7F : .8F) * distance, 0, distance}});
    }

    auto ShadowView(duct::render::Extent2D extent = kExtent) -> duct::render_runtime::ViewRequest {
        auto camera = Camera(false, extent, {0, 0, 5}, {});
        camera.projectionMatrix = float4x4::Ortho(-.45F, .45F, -.25F, .25F, .1F, 8.F);
        camera.viewProjectionMatrix = camera.projectionMatrix * camera.viewMatrix;
        return LitView(camera, extent);
    }

    auto SetTaa(bool on) -> void {
        scene_->runtime->SetTemporalAntiAliasing(
            {.antiAliasing =
                 on ? duct::config::AntiAliasingMode::TAA : duct::config::AntiAliasingMode::Off,
             .taaSharpness = 0,
             .textureMipBias = 0});
    }

    void EnableShadow(bool enable) {
        if (point_)
            point_->castsShadow = enable;
        else
            sun_->castsShadow = enable;
    }

    using Pixels = std::vector<Pixel>;
    static auto Visibility(const Pixels& image, const Pixels& unshadowed, std::size_t index)
        -> double {
        return static_cast<double>(image[index].Color()[0]) / unshadowed[index].Color()[0];
    }

    static auto Profile(const Pixels& image, const Pixels& reference) -> std::vector<double> {
        constexpr unsigned firstY = kExtent.height / 4, lastY = 3 * kExtent.height / 4;
        std::vector<double> p(kExtent.width);
        for (unsigned x = 0; x < kExtent.width; ++x) {
            for (unsigned y = firstY; y < lastY; ++y)
                p[x] += Visibility(image, reference, y * kExtent.width + x);
            p[x] /= lastY - firstY;
        }
        return p;
    }

    static auto PenumbraWidth(std::span<const double> profile, double bright, double dark)
        -> double {
        const auto crossing = [&](double level) {
            for (unsigned x = kExtent.width / 2 - 20; x < kExtent.width / 2 + 20; ++x) {
                if (profile[x] >= level && profile[x + 1] < level)
                    return x + (profile[x] - level) / (profile[x] - profile[x + 1]);
            }
            return -1.0;
        };
        const auto x90 = crossing(dark + .9 * (bright - dark));
        const auto x10 = crossing(dark + .1 * (bright - dark));
        EXPECT_GE(x90, 0.);
        EXPECT_GE(x10, x90);
        return x10 - x90;
    }

    // Remove the mean visibility per x; a smooth edge, however wide, has zero residual.
    static auto BandNoise(const Pixels& image, const Pixels& reference,
                          std::span<const double> phaseZero) -> double {
        double squares = 0;
        unsigned count = 0;
        constexpr unsigned firstY = kExtent.height / 4, lastY = 3 * kExtent.height / 4;
        for (unsigned x = kExtent.width / 2 - 20; x < kExtent.width / 2 + 20; ++x) {
            if (phaseZero[x] < .10 || phaseZero[x] > .90)
                continue;
            double sum = 0, sumSquared = 0;
            for (unsigned y = firstY; y < lastY; ++y) {
                const auto z = Visibility(image, reference, y * kExtent.width + x);
                sum += z;
                sumSquared += z * z;
            }
            squares += sumSquared - sum * sum / (lastY - firstY);
            count += lastY - firstY;
        }
        EXPECT_GT(count, 0U);
        return std::sqrt((std::max)(squares, 0.0) / (std::max)(count, 1U));
    }

    void MeasureTaaNoise(bool local) {
        auto setup = SetupShadows(local);
        ASSERT_TRUE(setup.IsOk()) << FormatError(setup.GetError());
        const auto view = ShadowView();
        EnableShadow(false);
        auto reference = Read({view}, false, "SceneColor");
        ASSERT_TRUE(reference.IsOk()) << FormatError(reference.GetError());
        EnableShadow(true);
        auto off = Read({view}, false, "SceneColor");
        ASSERT_TRUE(off.IsOk()) << FormatError(off.GetError());
        auto next = Read({view}, false, "SceneColor");
        ASSERT_TRUE(next.IsOk()) << FormatError(next.GetError());
        EXPECT_EQ(off.Unwrap().viewport.pixels, next.Unwrap().viewport.pixels);
        EXPECT_EQ(off.Unwrap().pixels, next.Unwrap().pixels);

        SetTaa(true);
        auto first = Read({view}, false, "ResolvedSceneColor");
        ASSERT_TRUE(first.IsOk()) << FormatError(first.GetError());
        for (int frame = 1; frame < 16; ++frame) {
            next = Read({view}, false, "ResolvedSceneColor");
            ASSERT_TRUE(next.IsOk()) << FormatError(next.GetError());
        }
        const auto& denominator = reference.Unwrap().pixels;
        const auto profile = Profile(first.Unwrap().pixels, denominator);
        const double raw = BandNoise(first.Unwrap().pixels, denominator, profile);
        const double final = BandNoise(next.Unwrap().pixels, denominator, profile);
        ASSERT_GT(raw, .001);
        EXPECT_LE(final, .55 * raw);
        std::printf("[Shadow TAA] %s noise=%.8f -> %.8f, reduction=%.2f%%, maxDiffOff=0\n",
                    local ? "local point" : "directional", raw, final, 100 * (1 - final / raw));
        WriteTemporalEvidence(local ? "taa_local16.rgba8" : "taa_csm16.rgba8",
                              next.Unwrap().viewport.pixels);
    }

    duct::scene::DirectionalLight* sun_ = nullptr;
    duct::scene::PointLight* point_ = nullptr;
    duct::ecs::EntityHandle receiver_, caster_, sunEntity_;
};

TEST_F(ForwardPcss, DirectionalPenumbraGrowsWithSeparationAndDiameter) {
    auto setup = SetupShadows(false);
    ASSERT_TRUE(setup.IsOk()) << FormatError(setup.GetError());
    const auto view = ShadowView();
    EnableShadow(false);
    const auto reference = Read({view}, false, "SceneColor");
    ASSERT_TRUE(reference.IsOk()) << FormatError(reference.GetError());
    EnableShadow(true);
    ASSERT_TRUE(PositionCaster(.2F).IsOk());
    const auto nearShadow = Read({view}, false, "SceneColor");
    ASSERT_TRUE(nearShadow.IsOk()) << FormatError(nearShadow.GetError());
    ASSERT_TRUE(PositionCaster(4.F).IsOk());
    const auto farShadow = Read({view}, false, "SceneColor");
    ASSERT_TRUE(farShadow.IsOk()) << FormatError(farShadow.GetError());
    sun_->angularDiameter = 0;
    const auto hard = Read({view}, false, "SceneColor");
    ASSERT_TRUE(hard.IsOk()) << FormatError(hard.GetError());
    const auto hardRepeat = Read({view}, false, "SceneColor");
    ASSERT_TRUE(hardRepeat.IsOk()) << FormatError(hardRepeat.GetError());
    EXPECT_EQ(hard.Unwrap().viewport.pixels, hardRepeat.Unwrap().viewport.pixels);
    const auto width = [&](const Capture& image) {
        const auto profile = Profile(image.pixels, reference.Unwrap().pixels);
        EXPECT_GE(profile[kExtent.width / 2 - 20], .98);
        EXPECT_LE(profile[kExtent.width / 2 + 20], .02);
        return PenumbraWidth(profile, 1., 0.);
    };
    const double wNear = width(nearShadow.Unwrap());
    const double wFar = width(farShadow.Unwrap());
    const double wHard = width(hard.Unwrap());
    EXPECT_GT(wFar, wNear + 1);
    EXPECT_GT(wFar, wHard + 1);
    std::printf("[PCSS] 10-90 px: near=%.4f far=%.4f zero-angle=%.4f\n", wNear, wFar, wHard);
    WriteTemporalEvidence("penumbra_near.rgba8", nearShadow.Unwrap().viewport.pixels);
    WriteTemporalEvidence("penumbra_far.rgba8", farShadow.Unwrap().viewport.pixels);
    WriteTemporalEvidence("penumbra_zero.rgba8", hard.Unwrap().viewport.pixels);
}

TEST_F(ForwardPcss, SlopedReceiverDoesNotShadowItself) {
    using namespace duct;
    ASSERT_TRUE(SetupShadows(false).IsOk());
    ASSERT_TRUE(scene_->scene.SetTransform(caster_, {.position = {6, 0, 4}}).IsOk());
    ASSERT_TRUE(
        scene_->scene
            .SetTransform(sunEntity_,
                          {.rotation = math::TryFromToRotation({0, 0, -1}, {0, 0, 1}).Unwrap()})
            .IsOk());
    ASSERT_TRUE(scene_->scene
                    .SetTransform(receiver_, {.rotation = math::Quat::FromAxisAngle(
                                                  {0, 1, 0}, -math::kPi / 4)})
                    .IsOk());
    const auto view = ShadowView();
    EnableShadow(false);
    const auto reference = Read({view}, false, "SceneColor");
    ASSERT_TRUE(reference.IsOk()) << FormatError(reference.GetError());
    EnableShadow(true);
    const auto shaded = Read({view}, false, "SceneColor");
    ASSERT_TRUE(shaded.IsOk()) << FormatError(shaded.GetError());
    double minimum = 1;
    for (unsigned y = 32; y < kExtent.height - 32; ++y)
        for (unsigned x = 32; x < kExtent.width - 32; ++x)
            minimum =
                (std::min)(minimum, Visibility(shaded.Unwrap().pixels, reference.Unwrap().pixels,
                                               y * kExtent.width + x));
    EXPECT_GE(minimum, .98);
    std::printf("[PCSS] 45 degree unoccluded minimum=%.8f\n", minimum);
    WriteTemporalEvidence("slope.rgba8", shaded.Unwrap().viewport.pixels);
}

TEST_F(ForwardPcss, TaaConvergesDirectionalAndStaticPhaseDoesNotFlicker) {
    MeasureTaaNoise(false);
}

TEST_F(ForwardPcss, TaaConvergesLocalAndStaticPhaseDoesNotFlicker) {
    MeasureTaaNoise(true);
}

TEST_F(ForwardPcss, ProbeShadowAtCubeFaceBoundaryIgnoresTaaPhase) {
    using namespace duct;
    const auto started = SetupShadows(false);
    ASSERT_TRUE(started.IsOk()) << FormatError(started.GetError());
    constexpr render::Extent2D extent{128, 128};
    // The shared ray hits inside a noise cell, not exactly at the floor() discontinuity.
    // At a cell boundary, independent rasterizers can land one ULP on opposite sides.
    constexpr math::float3 eye{-4.9883F, .003F, 5.F};
    // Both outermost pixel centers lie on the same cube-edge ray. A half-pixel
    // overscan on each end avoids comparing two distinct physical samples.
    const auto fov = 2.F * std::atan(static_cast<float>(extent.width) / (extent.width - 1.F));
    const auto views = [&](bool irradiance, unsigned face) {
        const auto direction = face == 0 ? math::float3{1, 0, 0} : math::float3{0, 0, -1};
        auto camera = Camera(true, extent, eye, eye + direction);
        camera.projectionMatrix = math::float4x4::TryPerspective(fov, 1.F, .1F, 8.F).Unwrap();
        camera.viewProjectionMatrix = camera.projectionMatrix * camera.viewMatrix;
        auto view = LitView(camera, extent);
        view.outputId.value += face == 0 ? ".faceX" : ".faceZ";
        view.captureIrradiance = irradiance;
        view.captureReflectionRadiance = !irradiance;
        return view;
    };
    for (bool irradiance : {true, false}) {
        SCOPED_TRACE(irradiance);
        std::array<std::vector<double>, 2> edge;
        for (unsigned face = 0; face != 2; ++face) {
            const auto view = views(irradiance, face);
            SetTaa(false);
            EnableShadow(false);
            const auto reference = Read({view}, false, "SceneColor");
            ASSERT_TRUE(reference.IsOk()) << FormatError(reference.GetError());
            EnableShadow(true);
            const auto off = Read({view}, false, "SceneColor");
            ASSERT_TRUE(off.IsOk()) << FormatError(off.GetError());
            SetTaa(true);
            const auto after = Read({view}, false, "SceneColor");
            ASSERT_TRUE(after.IsOk()) << FormatError(after.GetError());
            EXPECT_EQ(off.Unwrap().pixels, after.Unwrap().pixels);
            const auto x = face == 0 ? 0U : extent.width - 1;
            for (unsigned y = extent.height / 2 - 12; y < extent.height / 2 + 12; ++y)
                edge[face].push_back(Visibility(off.Unwrap().pixels, reference.Unwrap().pixels,
                                                y * extent.width + x));
        }
        EXPECT_GT(std::ranges::count_if(edge[0], [](double v) { return v > .1 && v < .9; }), 0);
        double maxJump = 0, totalJump = 0;
        unsigned changed = 0;
        for (std::size_t i = 0; i < edge[0].size(); ++i) {
            const double delta = std::abs(edge[0][i] - edge[1][i]);
            maxJump = (std::max)(maxJump, delta);
            totalJump += delta;
            changed += delta > .01;
        }
        const double meanJump = totalJump / static_cast<double>(edge[0].size());
        // The two cameras rasterize independently and can disagree on one point comparison.
        // Reject a systematic edge mismatch as well as any jump larger than one filter tap.
        EXPECT_LE(maxJump, 1.0 / 16.0 + .001);
        EXPECT_LE(meanJump, .01);
        std::printf("[PCSS probe] %s shared cube edge max=%.8f mean=%.8f changed=%u/%zu\n",
                    irradiance ? "irradiance" : "reflection", maxJump, meanJump, changed,
                    edge[0].size());
    }
}

TEST_F(ForwardPcss, CommittedShadowPhaseWrapsAfter64AndAbortDoesNotAdvanceIt) {
    using namespace duct;
    const auto started = SetupShadows(false);
    ASSERT_TRUE(started.IsOk()) << FormatError(started.GetError());
    auto view = ShadowView({128, 64});
    SetTaa(true);
    auto initial = Read({view}, false, "SceneColor");
    ASSERT_TRUE(initial.IsOk()) << FormatError(initial.GetError());
    const auto aborted = Read({view}, true, "SceneColor");
    ASSERT_TRUE(aborted.IsErr());
    EXPECT_EQ(aborted.GetError().Code(), ErrorCode::OperationCancelled);
    auto phaseOne = Read({view}, false, "SceneColor");
    ASSERT_TRUE(phaseOne.IsOk()) << FormatError(phaseOne.GetError());
    for (unsigned index = 2; index <= 65; ++index) {
        const auto raw = Read({view}, false, "SceneColor");
        ASSERT_TRUE(raw.IsOk()) << FormatError(raw.GetError()) << index;
        if (index == 9)
            EXPECT_NE(raw.Unwrap().pixels, phaseOne.Unwrap().pixels);
        if (index == 65)
            EXPECT_EQ(raw.Unwrap().pixels, phaseOne.Unwrap().pixels);
    }
    view.exposureContext.cameraCut = true;
    const auto cut = Read({view}, false, "SceneColor");
    ASSERT_TRUE(cut.IsOk()) << FormatError(cut.GetError());
    EXPECT_EQ(cut.Unwrap().pixels, initial.Unwrap().pixels);
}

class ForwardPcssPerformance : public ForwardPcss {
  protected:
    auto GpuBasedValidation() const noexcept -> bool override { return false; }
};

TEST_F(ForwardPcssPerformance, SceneColorAt1080p) {
    using namespace duct;
    const auto enabled = tests::rendering::detail::ReadEnvironmentVariable("DUCT_PCSS_GPU_TIMING");
    ASSERT_TRUE(enabled.IsOk());
    if (!enabled.Unwrap())
        GTEST_SKIP() << "Set DUCT_PCSS_GPU_TIMING for the 1080p timestamp fixture";
    ASSERT_TRUE(SetupShadows(false).IsOk());
    auto& context = setup_->context;
    ASSERT_TRUE(context.adapter.has_value());
    auto timer = app::GpuFrameTimer::Create(*context.device, 4);
    ASSERT_TRUE(timer.IsOk()) << FormatError(timer.GetError());
    ASSERT_TRUE(timer.Unwrap());
    const auto view = ShadowView({1920, 1080});
    SetTaa(true);
    for (const float diameter : {0.F, scene::kDirectionalLightDefaultAngularDiameter}) {
        sun_->angularDiameter = diameter;
        std::vector<double> samples;
        for (int i = 0; i < 26; ++i) {
            const auto frame = RenderAndReadViewport(
                *context.platform, *context.device, context.primaryPresentationTarget,
                *scene_->runtime, *scene_->lifecycle,
                std::get<render_runtime::ViewExternalCamera>(view.camera).view, {}, {view}, nullptr,
                {}, nullptr, {}, {}, 0.F, timer.Unwrap().get());
            ASSERT_TRUE(frame.IsOk()) << FormatError(frame.GetError());
            if (i >= 6) {
                const auto& timing = timer.Unwrap()->Latest();
                ASSERT_EQ(timing.status, app::GpuTimingStatus::Ready);
                const auto pass = std::ranges::find(timing.passes, "scene_color/taa.fixture",
                                                    &app::GpuPassTiming::name);
                ASSERT_NE(pass, timing.passes.end());
                samples.push_back(pass->gpuNs / 1.e6);
            }
        }
        std::ranges::sort(samples);
        std::printf("[PCSS timing] %s diameter=%.2f deg P50=%.4f ms P95=%.4f ms\n",
                    context.adapter->name.c_str(), diameter * 180.0 / math::kPi,
                    .5 * (samples[9] + samples[10]), samples[18]);
    }
}

TEST_F(ForwardTaa, CasConsumesResolvedColorWithoutFeedingItBack) {
    using namespace duct;
    namespace fg = frame_graph;
    ASSERT_TRUE(Prepare(255, false, {.78F, .78F, .78F}, 0, true).IsOk());
    ASSERT_TRUE(SetupReadback().IsOk());
    HideSeedMesh();
    Surface({0xa33d, 1}, "/cas/diagonal.mesh", MakeQuadMesh(-.53F, .53F, -.60F, .60F),
            {.position = {.10F, .09F, 0}, .rotation = math::Quat::FromEuler(0, 0, .37F)});
    constexpr render::Extent2D extent{173, 127};
    auto view = LitView(Camera(false, extent), extent);
    view.clearColor = {.22F, .22F, .22F, 1.F};
    auto& runtime = *scene_->runtime;
    runtime.SetTemporalAntiAliasing({config::AntiAliasingMode::TAA, 0.F, 0.F});
    for (int i = 0; i < 12; ++i) {
        const auto frame =
            Read({view}, false, "ResolvedSceneColor", 0, {}, {}, [](const fg::Builder& builder) {
                EXPECT_FALSE(std::ranges::any_of(builder.GetDeclarations(), [](const auto& pass) {
                    return pass.name.starts_with("cas_sharpen/");
                }));
            });
        ASSERT_TRUE(frame.IsOk()) << FormatError(frame.GetError());
    }
    runtime.SetTemporalAntiAliasing({config::AntiAliasingMode::TAA, .50F, 0.F});
    const auto graph = [&](const fg::Builder& builder) {
        const auto& passes = builder.GetDeclarations();
        const auto resolve = std::ranges::find(passes, "taa_resolve/taa.fixture",
                                               &fg::Builder::PassDeclaration::name);
        const auto cas = std::ranges::find(passes, "cas_sharpen/taa.fixture",
                                           &fg::Builder::PassDeclaration::name);
        const auto tonemap =
            std::ranges::find(passes, "tonemap/taa.fixture", &fg::Builder::PassDeclaration::name);
        ASSERT_NE(resolve, passes.end());
        ASSERT_NE(cas, passes.end());
        ASSERT_NE(tonemap, passes.end());
        EXPECT_LT(resolve, cas);
        EXPECT_LT(cas, tonemap);
        ASSERT_EQ(cas->uses.size(), 2U);
        EXPECT_EQ(builder.FindResourceDeclarationFor(cas->uses[0].resource)->name,
                  "ResolvedSceneColor");
        EXPECT_EQ(builder.FindResourceDeclarationFor(cas->uses[1].resource)->name,
                  "SharpenedSceneColor");
        EXPECT_TRUE(std::ranges::any_of(
            tonemap->uses, [&](const auto& use) { return use.resource == cas->uses[1].resource; }));
    };
    const auto sharpened = Read({view}, false, "ResolvedSceneColor", 0, {}, {}, graph);
    ASSERT_TRUE(sharpened.IsOk()) << FormatError(sharpened.GetError());
    ASSERT_NO_FATAL_FAILURE(WriteTemporalEvidence(
        "cas_tonemap.rgba8", std::as_bytes(std::span{sharpened.Unwrap().viewport.pixels})));
}

TEST_F(ForwardTaa, CasIncreasesLocalContrastWithinNeighborhoodBounds) {
    using namespace duct;
    namespace fg = frame_graph;
    ASSERT_TRUE(Prepare(255, false, {}, 0, true).IsOk());
    ASSERT_TRUE(SetupReadback().IsOk());
    constexpr render::Extent2D extent{31, 23};
    constexpr auto usage = rhi::TextureUsage::Sampled | rhi::TextureUsage::TransferDst;
    constexpr auto format = rhi::Format::R16G16B16A16_SFloat;
    const auto view = LitView(Camera(false, extent), extent);
    auto& gpu = *setup_->context.gpuRuntime;
    auto& device = gpu.GetDevice();
    const auto source = gpu.CreateTexture(
        {.width = extent.width, .height = extent.height, .format = format, .usage = usage});
    ASSERT_TRUE(source.IsOk()) << FormatError(source.GetError());
    postprocess::CasPass cas;
    // Exact FP16 input levels for a softened repeating edge. Keep the finite test region
    // separate from the corrupt/HDR texel.
    constexpr std::array<float, 10> levels{.25F, .375F, .40625F, .59375F, .625F,
                                           .75F, .625F, .59375F, .40625F, .375F};
    constexpr std::array<std::uint16_t, 10> half{0x3400, 0x3600, 0x3680, 0x38c0, 0x3900,
                                                 0x3a00, 0x3900, 0x38c0, 0x3680, 0x3600};
    const auto result = [&]() -> Result<Capture> {
        using Rgba16 = std::array<std::uint16_t, 4>;
        const Rgba16 grey{0x3800U, 0x3800U, 0x3800U, 0x3c00U};
        std::vector<Rgba16> pixels(extent.width * extent.height, grey);
        pixels[extent.width * 8 + 9] = {0x7e00U, 0x7c00U, 0x7bffU, 0x3c00U};
        for (std::size_t y = 12; y < extent.height; ++y)
            for (std::size_t x = 0; x < extent.width; ++x) {
                const auto value = half[x % half.size()];
                pixels[y * extent.width + x] = {value, value, value, 0x3c00U};
            }
        DUCT_TRY_ASSIGN(auto upload,
                        gpu.UploadTexture2D({.dst = source.Unwrap(),
                                             .width = extent.width,
                                             .height = extent.height,
                                             .format = format,
                                             .data = std::as_bytes(std::span{pixels})}));
        DUCT_TRY(gpu.ConsumeUpload(upload));
        const auto append = [&](fg::Graph& graph) -> Result<void> {
            auto color = *scene_->runtime->GetPublishedSceneColor(view.outputId);
            color.texture.resource = graph.GetBuilder().ImportTexture(
                "CasHdrFixture", source.Unwrap(),
                {.width = extent.width,
                 .height = extent.height,
                 .usage = usage,
                 .format = format,
                 .initialState = rhi::ResourceState::ShaderRead,
                 .importedOwnership = fg::ImportedResourceOwnership::ExternalOwner,
                 .lifetime = fg::FrameResourceLifetime::ImportedPersistent,
                 .outputKind = fg::FrameOutputKind::Offscreen,
                 .outputPolicy = fg::FrameOutputPolicy::SameFrame});
            DUCT_TRY_ASSIGN(const auto frame, device.GetFrameResourceContext());
            DUCT_TRY_ASSIGN([[maybe_unused]] const auto sharpened,
                            cas.Append(gpu, *scene_->shaderLibrary, graph, color, frame, 1.F));
            return Result<void>::Ok();
        };
        return Read({view}, false, "SharpenedSceneColor", 0, {}, {}, {}, append);
    }();
    device.WaitIdle();
    const auto token =
        device.IssueCompletedRetirementToken(rhi::GpuQueueClass::Graphics, "cas_fixture_shutdown");
    ASSERT_TRUE(token.IsOk()) << FormatError(token.GetError());
    EXPECT_TRUE(cas.Destroy(gpu, token.Unwrap()).IsOk());
    EXPECT_TRUE(gpu.RetireTexture(source.Unwrap(), token.Unwrap()).IsOk());
    gpu.CollectRetired();
    ASSERT_TRUE(result.IsOk()) << FormatError(result.GetError());
    for (const auto& pixel : result.Unwrap().pixels)
        for (float channel : pixel.Color()) {
            EXPECT_TRUE(std::isfinite(channel));
            EXPECT_GE(channel, 0.F);
            EXPECT_LE(channel, 65000.F);
        }
    EXPECT_EQ(result.Unwrap().pixels.front().Color(), (std::array{.5F, .5F, .5F}));
    constexpr std::size_t row = 17 * extent.width;
    double before = 0, after = 0;
    for (std::size_t x = 1; x <= 20; ++x) {
        const float value = result.Unwrap().pixels[row + x].Color()[0];
        const float neighbor = result.Unwrap().pixels[row + x + 1].Color()[0];
        const float d = levels[(x - 1) % levels.size()];
        const float e = levels[x % levels.size()];
        const float f = levels[(x + 1) % levels.size()];
        EXPECT_GE(value, (std::min)({d, e, f}) - .001F);
        EXPECT_LE(value, (std::max)({d, e, f}) + .001F);
        before += (e - f) * (e - f);
        after += (value - neighbor) * (value - neighbor);
    }
    std::printf("[CAS edge] resolved=%g sharpened=%g\n", before, after);
    EXPECT_GT(after, before * 1.04);
}

TEST_F(ForwardTaa, MaterialMipBiasDoesNotLeakIntoOtherViewsAndReleasesOnDisable) {
    using namespace duct;
    ASSERT_TRUE(Prepare(255, false, {}, 0, true).IsOk());
    ASSERT_TRUE(SetupReadback().IsOk());
    HideSeedMesh();
    const auto mesh =
        Surface({0xa33e, 1}, "/mip-bias/quad.mesh", MakeQuadMesh(-.48F, .48F, -.48F, .48F));
    constexpr AssetId textureId{0xa33e, 2}, materialId{0xa33e, 3};
    std::vector<std::byte> pixels;
    for (std::uint32_t side = 64; side >= 1; side /= 2) {
        const std::array color =
            side == 64 ? std::array{std::byte{255}, std::byte{0}, std::byte{0}, std::byte{255}}
                       : std::array{std::byte{0}, std::byte{255}, std::byte{0}, std::byte{255}};
        for (std::uint32_t i = 0; i < side * side; ++i)
            pixels.insert(pixels.end(), color.begin(), color.end());
    }
    ASSERT_TRUE(scene_->resources
                    .RegisterLoaded(
                        "/mip-bias/steps.texture",
                        resource::TextureResource(64, 64, resource::TextureFormat::R8G8B8A8_SRGB,
                                                  std::move(pixels), 7))
                    .IsOk());
    ASSERT_TRUE(scene_->assets
                    .RegisterAsset(textureId, "/mip-bias/steps.texture",
                                   resource::Traits<resource::TextureResource>::GetTypeHash())
                    .IsOk());
    resource::MaterialTextureSlots maps;
    maps.emissiveMap.texture.assetId = textureId;
    maps.emissiveMap.sampling.sampler.minFilter = resource::TextureMinFilter::NearestMipmapNearest;
    maps.emissiveMap.sampling.sampler.magFilter = resource::TextureFilter::Nearest;
    ASSERT_TRUE(
        scene_->resources
            .RegisterLoaded("/mip-bias/material",
                            MaterialResource({0, 0, 0, 1}, 0, 1, 1, {1, 1, 1}, maps,
                                             resource::MaterialAlphaMode::Opaque, .5F, false))
            .IsOk());
    ASSERT_TRUE(scene_->assets
                    .RegisterAsset(materialId, "/mip-bias/material",
                                   resource::Traits<MaterialResource>::GetTypeHash())
                    .IsOk());
    scene_->world.TryGetComponent<scene::MeshRenderer>(mesh)->materials = {{materialId}};
    constexpr render::Extent2D extent{96, 96};
    auto lit = LitView(Camera(false, extent), extent);
    auto capture = lit;
    capture.outputId.value = "taa.capture";
    capture.captureReflectionRadiance = true;
    auto& runtime = *scene_->runtime;
    auto& gpu = *setup_->context.gpuRuntime;
    const auto sample = [&](std::vector<render_runtime::ViewRequest> views) {
        const auto frame = Read(std::move(views), false, "SceneColor");
        EXPECT_TRUE(frame.IsOk()) << FormatError(frame.GetError());
        if (frame.IsErr())
            return std::array{0.F, 0.F, 0.F};
        return frame.Unwrap().pixels[(extent.height / 2) * extent.width + extent.width / 2].Color();
    };
    const auto samplers = [&]() {
        std::vector<std::pair<std::uint32_t, std::uint32_t>> ids;
        for (const auto& allocation : gpu.CaptureLeakReport().poolAllocations)
            if (allocation.debugName == "material_texture_sampler")
                ids.emplace_back(allocation.handleIndex, allocation.handleGeneration);
        std::ranges::sort(ids);
        return ids;
    };
    const auto off = sample({lit, capture});
    runtime.SetTemporalAntiAliasing({config::AntiAliasingMode::TAA, .5F, -.5F});
    const auto biased = sample({lit, capture});
    const auto unbiasedCapture = sample({capture, lit});
    std::printf("[Mip bias] Off RGB=%.3f %.3f %.3f TAA RGB=%.3f %.3f %.3f\n", off[0], off[1],
                off[2], biased[0], biased[1], biased[2]);
    EXPECT_GT(off[1], .9F);
    EXPECT_GT(biased[0], .9F);
    EXPECT_LT(biased[1], .1F);
    EXPECT_EQ(unbiasedCapture, off);
    const auto warmed = samplers();
    ASSERT_GE(warmed.size(), 2U);
    for (int i = 0; i < 5; ++i) {
        EXPECT_EQ(sample({lit, capture}), biased);
        EXPECT_EQ(samplers(), warmed);
    }
    runtime.SetTemporalAntiAliasing({});
    EXPECT_EQ(sample({lit, capture}), off);
    gpu.CollectRetired();
    EXPECT_LT(samplers().size(), warmed.size());
    ASSERT_TRUE(scene_->Shutdown().IsOk());
    gpu.CollectRetired();
    EXPECT_TRUE(samplers().empty());
}

TEST_F(ForwardTaa, ResolvesJitteredSilhouetteAndKeepsMotionUnjittered) {
    using namespace duct;
    namespace fg = frame_graph;
    ASSERT_TRUE(Prepare(255, false, {2, 2, 2}, 0, true).IsOk());
    ASSERT_TRUE(SetupReadback().IsOk());
    HideSeedMesh();
    const auto rotation = math::Quat::FromEuler(0, 0, .37F);
    const auto mesh =
        Surface({0xa22d, 1}, "/taa/diagonal.mesh", MakeQuadMesh(-.48F, .48F, -.63F, .63F),
                {.position = {.13F, .09F, 0}, .rotation = rotation});
    constexpr render::Extent2D extent{173, 127};
    auto view = LitView(Camera(false, extent), extent);
    const auto off = Read({view}, false, "SceneColor");
    ASSERT_TRUE(off.IsOk()) << FormatError(off.GetError());
    const auto edgeEnergy = [](const ViewportReadback& image) {
        double sum = 0;
        for (std::uint32_t y = 2; y + 2 < extent.height; ++y)
            for (std::uint32_t x = 2; x + 2 < extent.width; ++x) {
                const double c = ReadPixel(image, x, y).r;
                const double dx =
                    ReadPixel(image, x - 1, y).r + ReadPixel(image, x + 1, y).r - 2 * c;
                const double dy =
                    ReadPixel(image, x, y - 1).r + ReadPixel(image, x, y + 1).r - 2 * c;
                sum += dx * dx + dy * dy;
            }
        return sum;
    };
    scene_->runtime->SetTemporalAntiAliasing({.antiAliasing = config::AntiAliasingMode::TAA,
                                              .taaSharpness = 0.F,
                                              .textureMipBias = 0.F});
    Environment().bloomEnabled = true;
    Environment().bloomIntensity = 0.001F;
    Environment().exposureMode = scene::ExposureMode::Auto;
    const auto checkOrder = [&](const fg::Builder& builder) {
        const auto& passes = builder.GetDeclarations();
        const auto find = [&](std::string_view prefix) {
            return std::ranges::find_if(passes, [&](const auto& pass) {
                return pass.name.starts_with(prefix) && pass.name.ends_with(view.outputId.value);
            });
        };
        const auto scene = find("scene_color/");
        const auto resolve = find("taa_resolve/");
        const auto exposure = find("exposure_histogram/");
        const auto bloom =
            std::ranges::find(passes, "bloom_prefilter/" + view.outputId.value + "/0",
                              &fg::Builder::PassDeclaration::name);
        const auto tonemap = find("tonemap/");
        ASSERT_NE(resolve, passes.end());
        ASSERT_NE(exposure, passes.end());
        ASSERT_NE(bloom, passes.end());
        ASSERT_NE(tonemap, passes.end());
        EXPECT_LT(scene, resolve);
        EXPECT_LT(resolve, exposure);
        EXPECT_LT(resolve, bloom);
        EXPECT_LT(resolve, tonemap);
        const auto& resources = builder.GetResourceDeclarations();
        const auto resolved = std::ranges::find(resources, "ResolvedSceneColor",
                                                &fg::Builder::ResourceDeclaration::name);
        ASSERT_NE(resolved, resources.end());
        for (const auto consumer : {exposure, bloom, tonemap})
            EXPECT_TRUE(std::ranges::any_of(
                consumer->uses, [&](const auto& use) { return use.resource == resolved->handle; }));
    };
    const auto combined = Read({view}, false, "SceneMotion", 0, 1, false, checkOrder);
    ASSERT_TRUE(combined.IsOk()) << FormatError(combined.GetError());
    Environment().bloomEnabled = false;
    Environment().exposureMode = scene::ExposureMode::Manual;
    view.exposureContext.cameraCut = true;
    const auto start = Read({view}, false, "SceneMotion");
    ASSERT_TRUE(start.IsOk()) << FormatError(start.GetError());
    view.exposureContext.cameraCut = false;
    auto image = start.Unwrap().viewport;
    float maxMotion = 0.0F;
    for (int i = 0; i < 12; ++i) {
        const auto frame = Read({view}, false, "SceneMotion", 0, 1, false);
        ASSERT_TRUE(frame.IsOk()) << FormatError(frame.GetError());
        for (const auto& pixel : frame.Unwrap().pixels) {
            const auto vx = std::bit_cast<float>(pixel.depth);
            ASSERT_TRUE(std::isfinite(vx) && std::isfinite(pixel.green));
            maxMotion = (std::max)({maxMotion, std::abs(vx), std::abs(pixel.green)});
        }
        image = frame.Unwrap().viewport;
    }
    const double baseline = edgeEnergy(off.Unwrap().viewport);
    const double stable = edgeEnergy(image);
    EXPECT_GT(baseline, 0.0);
    EXPECT_LT(stable, .85 * baseline);
    EXPECT_LE(maxMotion, 2e-3F);
    std::printf("[TAA edge] off=%.9g stable=%.9g max stationary velocity=%.9g UV\n", baseline,
                stable, maxMotion);
    ASSERT_NO_FATAL_FAILURE(
        WriteTemporalEvidence("taa_tonemap.rgba8", std::as_bytes(std::span{image.pixels})));

    ASSERT_TRUE(
        scene_->scene.SetTransform(mesh, {.position = {-.61F, -.24F, 0}, .rotation = rotation})
            .IsOk());
    view.camera = render_runtime::ViewExternalCamera{
        Camera(false, extent, {.15F, -.16F, 3}, {-.07F, .04F, 0})};
    const auto motion = Read({view}, false, "ResolvedSceneColor", 0, 1, true);
    ASSERT_TRUE(motion.IsOk()) << FormatError(motion.GetError());
    view.exposureContext.cameraCut = true;
    const auto raw = Read({view}, false, "SceneColor");
    ASSERT_TRUE(raw.IsOk()) << FormatError(raw.GetError());
    const auto cut = Read({view}, false, "ResolvedSceneColor");
    ASSERT_TRUE(cut.IsOk()) << FormatError(cut.GetError());
    EXPECT_EQ(cut.Unwrap().pixels, raw.Unwrap().pixels);
    std::size_t disoccluded = 0;
    for (std::uint32_t y = 2; y + 2 < extent.height; ++y) {
        for (std::uint32_t x = 2; x + 2 < extent.width; ++x) {
            const auto i = y * extent.width + x;
            if (ReadPixel(image, x, y).r < 220)
                continue;
            bool background = true;
            for (int dy = -2; dy <= 2; ++dy)
                for (int dx = -2; dx <= 2; ++dx)
                    background &=
                        (cut.Unwrap().pixels[i + dy * extent.width + dx].normal >> 24U) == 0;
            if (background) {
                ++disoccluded;
                EXPECT_NEAR(motion.Unwrap().pixels[i].Color()[0], 0.0F, 0.002F);
            }
        }
    }
    EXPECT_GT(disoccluded, 500U);
}

TEST_F(ForwardTaa, HistoryAndFrameSlotsSurviveAbortResizeAndViewRemoval) {
    using namespace duct;
    namespace fg = frame_graph;
    ASSERT_TRUE(Prepare(255, false, {1, 1, 1}, 0, true).IsOk());
    ASSERT_TRUE(SetupReadback().IsOk());
    scene_->runtime->SetTemporalAntiAliasing({.antiAliasing = config::AntiAliasingMode::TAA,
                                              .taaSharpness = 0.F,
                                              .textureMipBias = 0.F});
    constexpr render::Extent2D extent{119, 101};
    auto view = LitView(Camera(true, extent), extent);
    auto second = view;
    second.outputId.value = "taa.other";
    second.extent = {79, 59};
    auto& gpu = *setup_->context.gpuRuntime;
    auto read = [&](bool abort = false) {
        return Read({view, second}, abort, "ResolvedSceneColor");
    };
    std::array<rhi::TextureHandle, 2> textures{};
    decltype(TaaResources()) warmed;
    for (std::uint32_t i = 0; i < 10; ++i) {
        auto frame = read();
        ASSERT_TRUE(frame.IsOk()) << FormatError(frame.GetError());
        if (i == 2 || i == 3)
            textures[i % 2] = frame.Unwrap().sampledTexture;
        if (i == 3)
            warmed = TaaResources();
        if (i > 3) {
            EXPECT_EQ(warmed, TaaResources());
            EXPECT_EQ(textures[i % 2], frame.Unwrap().sampledTexture);
        }
    }
    EXPECT_EQ(warmed.size(), 12U); // Per view: two image pages, two uniform/group pairs.
    const auto previous = [&](const fg::Builder& builder) -> rhi::TextureHandle {
        const auto& passes = builder.GetDeclarations();
        const auto resolve = std::ranges::find(passes, "taa_resolve/taa.fixture",
                                               &fg::Builder::PassDeclaration::name);
        if (resolve == passes.end())
            return {};
        for (const auto& access : resolve->uses) {
            const auto* entry = builder.FindResourceDeclarationFor(access.resource);
            if (entry && entry->kind == fg::ResourceKind::HistoryTexture &&
                access.intent == fg::FrameAccessIntent::Read)
                return entry->texture;
        }
        return {};
    };
    rhi::TextureHandle before;
    const auto aborted = Read({view, second}, true, "ResolvedSceneColor", 0, {}, {},
                              [&](const fg::Builder& b) { before = previous(b); });
    ASSERT_TRUE(aborted.IsErr());
    EXPECT_EQ(aborted.GetError().Code(), ErrorCode::OperationCancelled);
    ASSERT_TRUE(before.IsValid());
    auto resized = view;
    resized.extent = {137, 103};
    const auto checkSeed = [&](const fg::Builder& builder) {
        EXPECT_FALSE(previous(builder).IsValid());
    };
    const auto abortedResize = Read({resized}, true, "ResolvedSceneColor", 0, {}, {}, checkSeed);
    ASSERT_TRUE(abortedResize.IsErr());
    EXPECT_EQ(abortedResize.GetError().Code(), ErrorCode::OperationCancelled);
    const auto recovered = Read({view, second}, false, "ResolvedSceneColor", 0, {}, {},
                                [&](const fg::Builder& b) { EXPECT_EQ(previous(b), before); });
    ASSERT_TRUE(recovered.IsOk()) << FormatError(recovered.GetError());
    gpu.CollectRetired();
    EXPECT_EQ(TaaResources(), warmed);

    const auto sizeChange = Read({resized}, false, "ResolvedSceneColor", 0, {}, {}, checkSeed);
    ASSERT_TRUE(sizeChange.IsOk()) << FormatError(sizeChange.GetError());
    gpu.CollectRetired();
    EXPECT_EQ(TaaResources().size(), 6U);
    scene_->runtime->SetTemporalAntiAliasing({});
    const auto off = Read({resized}, false, "SceneColor");
    ASSERT_TRUE(off.IsOk()) << FormatError(off.GetError());
    gpu.CollectRetired();
    EXPECT_TRUE(TaaResources().empty());
    scene_->runtime->SetTemporalAntiAliasing({.antiAliasing = config::AntiAliasingMode::TAA,
                                              .taaSharpness = 0.F,
                                              .textureMipBias = 0.F});
    const auto enabled = Read({resized}, false, "ResolvedSceneColor", 0, {}, {}, checkSeed);
    ASSERT_TRUE(enabled.IsOk()) << FormatError(enabled.GetError());
    ASSERT_TRUE(scene_->Shutdown().IsOk());
    gpu.CollectRetired();
    EXPECT_TRUE(TaaResources().empty());
}

TEST_F(ForwardTaa, AbortedCameraCutDoesNotResurrectTaaOrGtaoHistory) {
    using namespace duct;
    namespace fg = frame_graph;
    ASSERT_TRUE(Prepare(255, false, {1, 1, 1}, 0, true).IsOk());
    ASSERT_TRUE(SetupReadback().IsOk());
    constexpr render::Extent2D extent{119, 101};
    auto view = LitView(Camera(true, extent), extent);
    scene_->runtime->SetTemporalAntiAliasing({.antiAliasing = config::AntiAliasingMode::TAA});
    const auto draw = [&](bool abort, bool warm) {
        return Read(
            {view}, abort, "ResolvedSceneColor", 0, 1, false, [&](const fg::Builder& builder) {
                for (const auto* name : {"taa_resolve/taa.fixture", "gtao_temporal/taa.fixture"}) {
                    const auto& passes = builder.GetDeclarations();
                    const auto pass =
                        std::ranges::find(passes, name, &fg::Builder::PassDeclaration::name);
                    ASSERT_NE(pass, passes.end());
                    const auto reads = std::ranges::count_if(pass->uses, [&](const auto& use) {
                        return use.intent == fg::FrameAccessIntent::Read &&
                               builder.FindResourceDeclarationFor(use.resource)->kind ==
                                   fg::ResourceKind::HistoryTexture;
                    });
                    EXPECT_EQ(reads, warm ? (name[0] == 't' ? 1 : 2) : 0) << name;
                }
            });
    };
    auto seed = draw(false, false);
    ASSERT_TRUE(seed.IsOk()) << FormatError(seed.GetError());
    auto warm = draw(false, true);
    ASSERT_TRUE(warm.IsOk()) << FormatError(warm.GetError());
    view.exposureContext.cameraCut = true;
    auto cut = draw(true, false);
    ASSERT_TRUE(cut.IsErr());
    EXPECT_EQ(cut.GetError().Code(), ErrorCode::OperationCancelled);
    view.exposureContext.cameraCut = false;
    auto cold = draw(false, false);
    ASSERT_TRUE(cold.IsOk()) << FormatError(cold.GetError());
    EXPECT_EQ(cold.Unwrap().pixels, seed.Unwrap().pixels);
    auto recovered = draw(false, true);
    ASSERT_TRUE(recovered.IsOk()) << FormatError(recovered.GetError());

    // Cut with TAA briefly disabled: no resolve runs to observe the cut in this frame.
    scene_->runtime->SetTemporalAntiAliasing({});
    view.exposureContext.cameraCut = true;
    auto cutWhileOff = Read({view}, true, "SceneColor", 0, 1, false);
    ASSERT_TRUE(cutWhileOff.IsErr());
    EXPECT_EQ(cutWhileOff.GetError().Code(), ErrorCode::OperationCancelled);
    scene_->runtime->SetTemporalAntiAliasing({.antiAliasing = config::AntiAliasingMode::TAA});
    view.exposureContext.cameraCut = false;
    auto reenabled = draw(false, false);
    ASSERT_TRUE(reenabled.IsOk()) << FormatError(reenabled.GetError());
    EXPECT_EQ(reenabled.Unwrap().pixels, seed.Unwrap().pixels);
}

TEST_F(ForwardTaa, CasReusesFrameResourcesAndRetiresOnSharpnessChanges) {
    using namespace duct;
    ASSERT_TRUE(Prepare(255, false, {.4F, .4F, .4F}, 0, true).IsOk());
    ASSERT_TRUE(SetupReadback().IsOk());
    constexpr render::Extent2D extent{111, 83};
    auto view = LitView(Camera(true, extent), extent);
    auto& runtime = *scene_->runtime;
    auto& gpu = *setup_->context.gpuRuntime;
    const config::TemporalAntiAliasingConfig enabled{config::AntiAliasingMode::TAA, .5F, -.5F};
    runtime.SetTemporalAntiAliasing(enabled);
    std::array<rhi::TextureHandle, 2> transient{};
    decltype(TaaResources()) taa, cas;
    for (std::size_t i = 0; i < 8; ++i) {
        const auto frame = Read({view}, false, "SharpenedSceneColor");
        ASSERT_TRUE(frame.IsOk()) << FormatError(frame.GetError());
        if (i == 2 || i == 3)
            transient[i % 2] = frame.Unwrap().sampledTexture;
        if (i == 3) {
            taa = TaaResources();
            cas = TaaResources("cas_sharpen");
            ASSERT_EQ(taa.size(), 6U);
            ASSERT_EQ(cas.size(), 4U);
        }
        if (i > 3) {
            EXPECT_EQ(taa, TaaResources());
            EXPECT_EQ(cas, TaaResources("cas_sharpen"));
            EXPECT_EQ(transient[i % 2], frame.Unwrap().sampledTexture);
        }
    }
    view.extent = {127, 95};
    const auto resized = Read({view}, false, "SharpenedSceneColor");
    ASSERT_TRUE(resized.IsOk()) << FormatError(resized.GetError());
    EXPECT_EQ(TaaResources("cas_sharpen"), cas);
    runtime.SetTemporalAntiAliasing({config::AntiAliasingMode::TAA, 0.F, -.5F});
    const auto soft = Read({view}, false, "ResolvedSceneColor");
    ASSERT_TRUE(soft.IsOk()) << FormatError(soft.GetError());
    gpu.CollectRetired();
    EXPECT_TRUE(TaaResources("cas_sharpen").empty());
    EXPECT_EQ(TaaResources().size(), taa.size());
    runtime.SetTemporalAntiAliasing(enabled);
    ASSERT_TRUE(Read({view}, false, "SharpenedSceneColor").IsOk());
    runtime.SetTemporalAntiAliasing({});
    const auto off = Read({view}, false, "SceneColor");
    ASSERT_TRUE(off.IsOk()) << FormatError(off.GetError());
    gpu.CollectRetired();
    EXPECT_TRUE(TaaResources().empty());
    EXPECT_TRUE(TaaResources("cas_sharpen").empty());
    ASSERT_TRUE(scene_->Shutdown().IsOk());
}

TEST_F(ForwardTaa, ResolveSanitizesNonFiniteAndOverRangeHdrBeforeFeedback) {
    using namespace duct;
    namespace fg = frame_graph;
    ASSERT_TRUE(Prepare(255, false, {}, 0, true).IsOk());
    ASSERT_TRUE(SetupReadback().IsOk());
    HideSeedMesh();
    constexpr render::Extent2D extent{31, 23};
    constexpr auto usage = rhi::TextureUsage::Sampled | rhi::TextureUsage::TransferDst;
    constexpr auto format = rhi::Format::R16G16B16A16_SFloat;
    auto view = LitView(Camera(false, extent), extent);
    view.requestSceneMotionReadback = true; // The TAA pass is appended by the fixture.
    auto& gpu = *setup_->context.gpuRuntime;
    auto& device = gpu.GetDevice();
    auto source = gpu.CreateTexture(
        {.width = extent.width, .height = extent.height, .format = format, .usage = usage});
    ASSERT_TRUE(source.IsOk()) << FormatError(source.GetError());
    postprocess::TaaPass pass;
    constexpr std::size_t center = (extent.height / 2) * extent.width + extent.width / 2;
    const std::array<std::uint16_t, 4> grey{0x3400U, 0x3400U, 0x3400U, 0x3c00U};
    std::vector<std::array<std::uint16_t, 4>> pixels(extent.width * extent.height, grey);
    pixels[center] = {0x7e00U, 0x7c00U, 0x7bffU, 0x3c00U}; // qNaN, +Inf, 65504, 1.
    const auto result = [&]() -> Result<void> {
        const auto upload = [&]() -> Result<void> {
            DUCT_TRY_ASSIGN(auto uploaded,
                            gpu.UploadTexture2D({.dst = source.Unwrap(),
                                                 .width = extent.width,
                                                 .height = extent.height,
                                                 .format = format,
                                                 .data = std::as_bytes(std::span{pixels})}));
            return gpu.ConsumeUpload(uploaded);
        };
        DUCT_TRY(upload());
        const auto append = [&](fg::Graph& graph) -> Result<void> {
            auto& builder = graph.GetBuilder();
            const auto input = builder.ImportTexture(
                "TaaHdrFixture", source.Unwrap(),
                {.width = extent.width,
                 .height = extent.height,
                 .usage = usage,
                 .format = format,
                 .initialState = rhi::ResourceState::ShaderRead,
                 .importedOwnership = fg::ImportedResourceOwnership::ExternalOwner,
                 .lifetime = fg::FrameResourceLifetime::ImportedPersistent,
                 .outputKind = fg::FrameOutputKind::Offscreen,
                 .outputPolicy = fg::FrameOutputPolicy::SameFrame});
            auto color = *scene_->runtime->GetPublishedSceneColor(view.outputId);
            color.texture.resource = input;
            const auto depth = scene_->runtime->GetPublishedSceneDepth(view.outputId);
            const auto& resources = builder.GetResourceDeclarations();
            const auto motion = std::ranges::find(resources, "SceneMotion",
                                                  &fg::Builder::ResourceDeclaration::name);
            if (motion == resources.end())
                return Result<void>::Err(ErrorCode::InvalidState, "Missing TAA fixture motion",
                                         ErrorSubsystem::Rendering);
            DUCT_TRY_ASSIGN(const auto frame, device.GetFrameResourceContext());
            DUCT_TRY_ASSIGN([[maybe_unused]] const auto resolved,
                            pass.Append(gpu, *scene_->shaderLibrary, graph, color, *depth,
                                        motion->handle, frame, view.exposureContext));
            return Result<void>::Ok();
        };
        const auto capture = [&]() -> Result<Capture> {
            DUCT_TRY_ASSIGN(auto frame,
                            Read({view}, false, "ResolvedSceneColor", 0, {}, {}, {}, append));
            DUCT_TRY(pass.EndFrame(gpu, true, {.progress = device.GetLastSubmittedGpuProgress()}));
            return Result<Capture>::Ok(std::move(frame));
        };
        for (int i = 0; i < 3; ++i) {
            DUCT_TRY_ASSIGN(const auto frame, capture());
            for (const auto& pixel : frame.pixels)
                for (const auto channel : pixel.Color()) {
                    EXPECT_TRUE(std::isfinite(channel));
                    EXPECT_GE(channel, 0.0F);
                    EXPECT_LE(channel, 65000.0F);
                }
            EXPECT_EQ(frame.pixels[0].Color(), (std::array{0.25F, 0.25F, 0.25F}));
            if (i == 0)
                EXPECT_EQ(frame.pixels[center].Color(), (std::array{0.0F, 0.0F, 64992.0F}));
        }
        // Alternate a one-texel specular peak over the same HDR envelope.
        constexpr std::array<std::uint16_t, 4> dim{0x4800U, 0x4800U, 0x4800U, 0x3c00U};
        constexpr std::array<std::uint16_t, 4> bright{0x5400U, 0x5400U, 0x5400U, 0x3c00U};
        std::ranges::fill(pixels, dim);
        float low = 64.0F, high = 0.0F;
        for (int i = 0; i < 8; ++i) {
            view.exposureContext.cameraCut = i == 0;
            pixels[center] = i % 2 != 0 ? bright : dim;
            DUCT_TRY(upload());
            DUCT_TRY_ASSIGN(const auto frame, capture());
            const auto value = frame.pixels[center].Color()[0];
            low = (std::min)(low, value);
            high = (std::max)(high, value);
        }
        std::printf("[TAA HDR] 8..64 fixture peak resolves to %.5g..%.5g\n", low, high);
        EXPECT_GE(low, 7.99F);
        EXPECT_LE(high - low, (64.0F - 8.0F) * .5F);
        return Result<void>::Ok();
    }();
    device.WaitIdle();
    const auto token =
        device.IssueCompletedRetirementToken(rhi::GpuQueueClass::Graphics, "taa_fixture_shutdown");
    ASSERT_TRUE(token.IsOk()) << FormatError(token.GetError());
    EXPECT_TRUE(pass.Destroy(gpu, token.Unwrap()).IsOk());
    EXPECT_TRUE(gpu.RetireTexture(source.Unwrap(), token.Unwrap()).IsOk());
    gpu.CollectRetired();
    ASSERT_TRUE(result.IsOk()) << FormatError(result.GetError());
}

TEST_F(ForwardTaa, DisplayGridKeepsItsColorAndNeverFeedsBloom) {
    using namespace duct;
    namespace fg = frame_graph;
    ASSERT_TRUE(Prepare(255, false, {}, 0, true).IsOk());
    ASSERT_TRUE(SetupReadback().IsOk());
    HideSeedMesh();
    constexpr render::Extent2D extent{129, 129};
    const auto camera = Camera(false, extent);
    auto view = LitView(camera, extent);
    // Keep the HDR scene black so any neighboring glow can only come from the grid.
    view.clearColor = {0, 0, 0, 1};
    auto& env = Environment();
    env.aoEnabled = false;
    env.exposureMode = scene::ExposureMode::Manual;
    env.manualEV = 4.F;
    env.bloomEnabled = false;
    auto grid = render_overlays::AnalyticGridPass::Create(
        {.device = setup_->context.device.get(), .shaderLibrary = &*scene_->shaderLibrary});
    ASSERT_TRUE(grid.IsOk()) << FormatError(grid.GetError());
    constexpr render_overlays::AnalyticGridColor ink{51.F / 255.F, 179.F / 255.F, 102.F / 255.F,
                                                     1.F};
    std::array configs{
        render_overlays::AnalyticGridViewConfig{view.outputId,
                                                {.visible = false,
                                                 .minorSpacing = .25F,
                                                 .lineWidthPixels = 2.F,
                                                 .plane = render_overlays::GridPlane::XY,
                                                 .halfExtent = 7.F,
                                                 .fadeStart = 5.F,
                                                 .minorColor = ink,
                                                 .majorColor = ink,
                                                 .axisUColor = ink,
                                                 .axisVColor = ink}}};
    ASSERT_TRUE(grid.Unwrap()->SetConfigs(configs).IsOk());
    ASSERT_TRUE(
        scene_->runtime->ConfigureOverlayPasses({.passes = {{.id = "grid", .pass = grid.Unwrap()}}})
            .IsOk());
    const auto draw = [&](bool visible, bool bloom) {
        configs.front().config.visible = visible;
        EXPECT_TRUE(grid.Unwrap()->SetConfigs(configs).IsOk());
        return Read({view}, false, {}, 0, 0, false, [&](const fg::Builder& builder) {
            const auto& passes = builder.GetDeclarations();
            const auto index = [&](std::string_view prefix) {
                return std::ranges::find_if(
                    passes, [&](const auto& pass) { return pass.name.starts_with(prefix); });
            };
            const auto tone = index("tonemap/");
            const auto gridPass = index("analytic_grid_overlay/");
            ASSERT_NE(tone, passes.end());
            EXPECT_EQ(gridPass != passes.end(), visible);
            if (visible)
                EXPECT_LT(tone, gridPass);
            const auto filter = index("bloom_prefilter/");
            EXPECT_EQ(filter != passes.end(), bloom);
            if (bloom)
                EXPECT_LT(filter, tone);
        });
    };
    const auto lowOff = draw(false, false);
    const auto low = draw(true, false);
    ASSERT_TRUE(lowOff.IsOk()) << FormatError(lowOff.GetError());
    ASSERT_TRUE(low.IsOk()) << FormatError(low.GetError());

    env.manualEV = -4.F;
    env.bloomEnabled = true;
    env.bloomThreshold = 0.F;
    env.bloomIntensity = 2.F;
    const auto highOff = draw(false, true);
    const auto high = draw(true, true);
    ASSERT_TRUE(highOff.IsOk()) << FormatError(highOff.GetError());
    ASSERT_TRUE(high.IsOk()) << FormatError(high.GetError());
    EXPECT_EQ(lowOff.Unwrap().viewport.pixels, highOff.Unwrap().viewport.pixels);
    EXPECT_EQ(low.Unwrap().viewport.pixels, high.Unwrap().viewport.pixels);

    std::size_t gridPixels = 0, darkNeighbors = 0;
    for (std::uint32_t y = 1; y + 2 < extent.height; ++y) {
        for (std::uint32_t x = 1; x + 2 < extent.width; ++x) {
            const auto pixel = ReadPixel(high.Unwrap().viewport, x, y);
            if (pixel.g != 179 || pixel.r != 51 || pixel.b != 102)
                continue;
            ++gridPixels;
            const auto neighbor = ReadPixel(low.Unwrap().viewport, x + 2, y + 2);
            if (neighbor.r != 0 || neighbor.g != 0 || neighbor.b != 0)
                continue;
            ++darkNeighbors;
            const auto bright = ReadPixel(high.Unwrap().viewport, x + 2, y + 2);
            EXPECT_EQ(bright.r | bright.g | bright.b, 0);
        }
    }
    EXPECT_GT(gridPixels, 100U);
    EXPECT_GT(darkNeighbors, 100U);
}

TEST_F(ForwardTaa, EditorOverlaysAndProbeViewsStayOnTheUnjitteredGrid) {
    using namespace duct;
    ASSERT_TRUE(Prepare(255, false, {.1F, .1F, .1F}, 0, true).IsOk());
    ASSERT_TRUE(SetupReadback().IsOk());
    HideSeedMesh();
    const auto selected =
        Surface({0xa22d, 2}, "/taa/selected.mesh", MakeQuadMesh(-.37F, .37F, -.31F, .31F),
                {.position = {-.22F, .27F, 0}, .rotation = math::Quat::FromEuler(0, 0, .26F)});
    const auto hidden =
        Surface({0xa22d, 3}, "/taa/hidden.mesh", MakeQuadMesh(-.16F, .16F, -.17F, .17F),
                {.position = {.59F, .53F, 0}});
    Surface({0xa22d, 4}, "/taa/occluder.mesh", MakeQuadMesh(-.23F, .25F, -.22F, .29F),
            {.position = {.54F, .49F, .6F}});
    constexpr render::Extent2D extent{133, 101};
    const auto camera = Camera(true, extent, {.28F, .34F, 3.0F}, {.03F, -.11F, 0});
    auto view = LitView(camera, extent);
    view.objectMask.selectedSceneEntityIds = {scene_->scene.GetSceneId(selected).value(),
                                              scene_->scene.GetSceneId(hidden).value()};
    auto* device = setup_->context.device.get();
    const auto* shaders = &*scene_->shaderLibrary;
    auto grid =
        render_overlays::AnalyticGridPass::Create({.device = device, .shaderLibrary = shaders});
    auto outline = render_overlays::EditorSelectionOutlinePass::Create(
        {.device = device, .shaderLibrary = shaders});
    auto lines = render_overlays::WorldLinePass::Create(*device, *shaders);
    ASSERT_TRUE(grid.IsOk()) << FormatError(grid.GetError());
    ASSERT_TRUE(outline.IsOk()) << FormatError(outline.GetError());
    ASSERT_TRUE(lines.IsOk()) << FormatError(lines.GetError());
    const render_overlays::AnalyticGridColor green{0, .5F, 0, 1};
    const std::array gridConfigs{
        render_overlays::AnalyticGridViewConfig{view.outputId,
                                                {.minorSpacing = .19F,
                                                 .plane = render_overlays::GridPlane::XY,
                                                 .planeOffset = -.5F,
                                                 .minorColor = green,
                                                 .majorColor = green,
                                                 .axisUColor = green,
                                                 .axisVColor = green}}};
    ASSERT_TRUE(grid.Unwrap()->SetConfigs(gridConfigs).IsOk());
    ASSERT_TRUE(outline.Unwrap()
                    ->SetConfig({.visibleColor = {1, 0, 0, 1}, .occludedColor = {1, 0, 1, 1}})
                    .IsOk());
    const std::array lineConfigs{render_overlays::WorldLineViewConfig{
        .outputId = view.outputId,
        .segments = {{{0, 0, 1, 1}, {0, 0, 1, 1}, {.34F, -.19F, .38F}, {.64F, .16F, .40F}, 2.F}}}};
    ASSERT_TRUE(lines.Unwrap()->SetConfigs(lineConfigs).IsOk());
    const auto configured = scene_->runtime->ConfigureOverlayPasses(
        {.passes = {{.id = "grid", .pass = grid.Unwrap()},
                    {.id = "outline", .pass = outline.Unwrap()},
                    {.id = "lines", .pass = lines.Unwrap()}}});
    ASSERT_TRUE(configured.IsOk()) << FormatError(configured.GetError());
    const auto marks = [](const ViewportReadback& image) {
        std::array<std::vector<std::size_t>, 4> result;
        for (std::uint32_t y = 0; y < extent.height; ++y) {
            for (std::uint32_t x = 0; x < extent.width; ++x) {
                const auto c = ReadPixel(image, x, y);
                const auto pixel = y * extent.width + x;
                if (c.r > 248 && c.g < 6 && c.b < 6)
                    result[0].push_back(pixel);
                if (c.r > 248 && c.g < 6 && c.b > 248)
                    result[3].push_back(pixel);
                if (c.b > 248 && c.r < 6 && c.g < 6)
                    result[1].push_back(pixel);
                // Probe the unobstructed grid away from the selected mesh and world line.
                if (x < 26 && c.g > 20 && c.r < 6 && c.b < 6)
                    result[2].push_back(pixel);
            }
        }
        return result;
    };
    const auto baseline = Read({view}, false, "IndexedObjectMaskClass", 0, {}, {},
                               [&](const frame_graph::Builder& builder) {
                                   const auto& passes = builder.GetDeclarations();
                                   const auto find = [&](std::string_view prefix) {
                                       return std::ranges::find_if(passes, [&](const auto& pass) {
                                           return pass.name.starts_with(prefix);
                                       });
                                   };
                                   const auto tone = find("tonemap/");
                                   const auto gridPass = find("analytic_grid_overlay/");
                                   const auto outlinePass = find("editor_selection_outline/");
                                   const auto worldLines = find("world_line/");
                                   ASSERT_NE(worldLines, passes.end());
                                   EXPECT_LT(tone, gridPass);
                                   EXPECT_LT(gridPass, outlinePass);
                                   EXPECT_LT(outlinePass, worldLines);
                               });
    ASSERT_TRUE(baseline.IsOk()) << FormatError(baseline.GetError());
    ASSERT_TRUE(outline.Unwrap()->FrameDiagnostics().consumedObjectMask);
    const auto expectedMarks = marks(baseline.Unwrap().viewport);
    for (const auto& pixels : expectedMarks)
        EXPECT_GT(pixels.size(), 20U);
    scene_->runtime->SetTemporalAntiAliasing({.antiAliasing = config::AntiAliasingMode::TAA,
                                              .taaSharpness = 0.F,
                                              .textureMipBias = 0.F});
    for (int i = 0; i < 8; ++i) {
        const auto shifted = Read({view}, false, "IndexedObjectMaskClass");
        ASSERT_TRUE(shifted.IsOk()) << FormatError(shifted.GetError());
        EXPECT_EQ(shifted.Unwrap().pixels, baseline.Unwrap().pixels);
        EXPECT_EQ(marks(shifted.Unwrap().viewport), expectedMarks);
    }
    ASSERT_TRUE(scene_->runtime->ConfigureOverlayPasses({}).IsOk());
    view.objectMask = {};
    const auto noTemporal = [](const frame_graph::Builder& builder) {
        EXPECT_FALSE(std::ranges::any_of(builder.GetDeclarations(), [](const auto& pass) {
            return pass.name.starts_with("taa_resolve/") || pass.name.starts_with("motion_camera/");
        }));
    };
    for (bool irradiance : {true, false}) {
        auto probe = view;
        probe.captureIrradiance = irradiance;
        probe.captureReflectionRadiance = !irradiance;
        probe.outputId.value = irradiance ? "taa.probe.irradiance" : "taa.probe.reflection";
        scene_->runtime->SetTemporalAntiAliasing({});
        const auto off = Read({probe}, false, "SceneColor", 0, 0, false, noTemporal);
        ASSERT_TRUE(off.IsOk()) << FormatError(off.GetError());
        scene_->runtime->SetTemporalAntiAliasing({.antiAliasing = config::AntiAliasingMode::TAA,
                                                  .taaSharpness = 0.F,
                                                  .textureMipBias = 0.F});
        const auto on = Read({probe}, false, "SceneColor", 0, 0, false, noTemporal);
        ASSERT_TRUE(on.IsOk()) << FormatError(on.GetError());
        EXPECT_EQ(off.Unwrap().pixels, on.Unwrap().pixels);
    }
}

class ForwardPhysicalSky : public ForwardTaa {
  protected:
    auto SetupSky() -> duct::Result<void> {
        using namespace duct;
        DUCT_TRY(Prepare(255, false, {}, 0, true));
        DUCT_TRY(SetupReadback());
        HideSeedMesh();
        ecs::EntityHandle seedLight;
        scene_->world.ForEachEntityWith<const scene::DirectionalLight>(
            [&](auto entity, const auto&) { seedLight = entity; });
        DUCT_TRY(scene_->world.RemoveComponent<scene::DirectionalLight>(seedLight));
        auto& sky = Environment();
        sky.skyMode = scene::SkyMode::Physical;
        sky.environment = {};
        sky.aoEnabled = false;
        sky.skyAerialPerspective = false; // Isolate the disk, sky and IBL behavior.
        sky.bloomEnabled = false;
        return Result<void>::Ok();
    }

    auto Direction(float degrees) const -> float3 {
        const auto rad = degrees * duct::math::kPi / 180.0F;
        return {0, std::sin(rad), -std::cos(rad)};
    }

    auto Aim(float degrees, duct::render::Extent2D extent, float height = 2.F)
        -> duct::scene::CameraView {
        const float3 pos{0.F, height, 3.F};
        return Camera(true, extent, pos, pos + Direction(degrees),
                      degrees == 90.F ? float3{0, 0, 1} : float3{0, 1, 0});
    }
};

TEST_F(ForwardPhysicalSky, FiniteSkyAtDayTwilightAndAboveTheAtmosphere) {
    using namespace duct;
    const auto prepared = SetupSky();
    ASSERT_TRUE(prepared.IsOk()) << FormatError(prepared.GetError());
    constexpr render::Extent2D extent{65, 65};
    auto& sky = Environment();
    sky.skyShowSunDisk = false;
    const auto capture = [&](float aim, float height = 2.F) {
        return Read({LitView(Aim(aim, extent, height), extent)}, false, "SceneColor");
    };
    const auto finite = [&](const auto& img) {
        for (const auto& pixel : img.pixels)
            for (float value : pixel.Color())
                if (!std::isfinite(value) || value < 0.0F) {
                    ADD_FAILURE() << "Invalid scene-linear sky channel " << value;
                    return;
                }
    };
    const auto fallback = capture(90.F, -10.F);
    ASSERT_TRUE(fallback.IsOk()) << FormatError(fallback.GetError());
    finite(fallback.Unwrap());
    auto fallbackZenith = fallback.Unwrap().pixels[32 * 65 + 32].Color();
    EXPECT_GT(fallbackZenith[2], fallbackZenith[0]);
    EXPECT_GT(fallbackZenith[2], .01F);
    const auto above = capture(90.F, 110000.F);
    ASSERT_TRUE(above.IsOk()) << FormatError(above.GetError());
    finite(above.Unwrap());
    EXPECT_EQ(above.Unwrap().pixels[32 * 65 + 32].Color(), (std::array<float, 3>{}));
    const auto entity = scene_->scene.CreateEntity().Unwrap();
    auto& light = scene_->world.AddComponent<scene::DirectionalLight>(entity).Unwrap().get();
    light.castsShadow = false;
    auto artifacts = tests::rendering::GpuFailureEvidence::Create("physical-sky-elevations");
    ASSERT_TRUE(artifacts.IsOk());
    ASSERT_TRUE(artifacts.Unwrap().MarkCaptureStarted().IsOk());
    for (const auto degrees : {60.F, 10.F, 0.F, -3.F, -12.F}) {
        SCOPED_TRACE(degrees);
        ASSERT_TRUE(
            scene_->scene
                .SetTransform(
                    entity,
                    {.rotation = math::TryFromToRotation({0, 0, -1}, Direction(degrees)).Unwrap()})
                .IsOk());
        const auto frame = capture(20);
        ASSERT_TRUE(frame.IsOk()) << FormatError(frame.GetError());
        finite(frame.Unwrap());
        const auto& preview = frame.Unwrap().viewport;
        ASSERT_TRUE(artifacts.Unwrap()
                        .WriteRgba8Ppm("sky-" + std::to_string(static_cast<int>(degrees)) + ".ppm",
                                       preview.width, preview.height, preview.pixels)
                        .IsOk());
        const auto rgb = frame.Unwrap().pixels[32 * 65 + 32].Color();
        std::printf("[Physical Sky] elevation=%g scene-linear RGB=%g %g %g\n", degrees, rgb[0],
                    rgb[1], rgb[2]);
        if (degrees == -12.F)
            EXPECT_LT((std::ranges::max)(rgb), .01F);
    }
    sky.skyHaze = 0.F;
    sky.skyOzone = 0.F;
    const auto clean = capture(20);
    ASSERT_TRUE(clean.IsOk()) << FormatError(clean.GetError());
    finite(clean.Unwrap());
    ASSERT_TRUE(artifacts.Unwrap().MarkEvidenceReady().IsOk());
    ASSERT_TRUE(artifacts.Unwrap().MarkCompleted().IsOk());
}

TEST_F(ForwardPhysicalSky, DiskToggleAndTwoViewSteadyStateDoNotRegenerateIbl) {
    using namespace duct;
    const auto prepared = SetupSky();
    ASSERT_TRUE(prepared.IsOk()) << FormatError(prepared.GetError());
    constexpr render::Extent2D extent{129, 129};
    constexpr std::size_t center = 64 * 129 + 64;
    const auto eye = float3{0, 2, 3};
    const auto direction = float3{.5F, .866025404F, 0.F};
    auto main = LitView(Camera(true, extent, eye, eye + direction), extent);
    auto second = LitView(Aim(20, extent, 1200), extent);
    second.outputId.value = "sky.second";
    const auto draw = [&](bool dirty, std::vector<render_runtime::ViewRequest> views) {
        return Read(std::move(views), false, "SceneColor", 0, 0, false, [&](const auto& graph) {
            const auto passes = std::ranges::count_if(graph.GetDeclarations(), [](const auto& p) {
                return p.name.starts_with("physical_sky/");
            });
            EXPECT_EQ(passes, dirty ? 8 : 0);
        });
    };
    const auto visible = draw(true, {main, second});
    ASSERT_TRUE(visible.IsOk()) << FormatError(visible.GetError());
    const auto disk = visible.Unwrap().pixels[center].Color()[0];
    EXPECT_TRUE(std::isfinite(disk));
    EXPECT_GT(disk, 1000.F);
    EXPECT_LE(disk, 65024.F);
    const auto live = TaaResources("physical_sky_");
    Environment().skyShowSunDisk = false;
    const auto hidden = draw(false, {main, second});
    ASSERT_TRUE(hidden.IsOk()) << FormatError(hidden.GetError());
    EXPECT_LT(hidden.Unwrap().pixels[center].Color()[0], 10.F);
    EXPECT_EQ(live, TaaResources("physical_sky_"));
    const auto one = draw(false, {main});
    ASSERT_TRUE(one.IsOk()) << FormatError(one.GetError());
    EXPECT_LT(TaaResources("physical_sky_").size(), live.size());

    constexpr render::Extent2D resizedExtent{131, 97};
    main.extent = resizedExtent;
    main.camera =
        render_runtime::ViewExternalCamera{Camera(true, resizedExtent, eye, eye + direction)};
    const auto resized = draw(false, {main});
    ASSERT_TRUE(resized.IsOk()) << FormatError(resized.GetError());
    const auto index = (resizedExtent.height / 2) * resizedExtent.width + resizedExtent.width / 2;
    const auto rotatedSky = resized.Unwrap().pixels[index].Color();
    EXPECT_GT(rotatedSky[2], .01F);
    auto& settings = Environment();
    settings.skyMode = scene::SkyMode::Hdri;
    settings.environment.assetId = scene_renderer::kDefaultEnvironmentAssetId;
    const auto hdri = draw(false, {main});
    ASSERT_TRUE(hdri.IsOk()) << FormatError(hdri.GetError());
    EXPECT_EQ(hdri.Unwrap().pixels[index].Color(), (std::array<float, 3>{}));
    settings.skyMode = scene::SkyMode::Physical;
    settings.environment = {};
    const auto back = draw(false, {main});
    ASSERT_TRUE(back.IsOk()) << FormatError(back.GetError());
    EXPECT_EQ(back.Unwrap().pixels[index].Color(), rotatedSky);
}

TEST_F(ForwardPhysicalSky, SkyIntensityScalesIblButNotDirectSun) {
    using namespace duct;
    const auto prepared = SetupSky();
    ASSERT_TRUE(prepared.IsOk()) << FormatError(prepared.GetError());
    scene_->world.ForEachEntityWith<scene::MeshRenderer>(
        [](auto, auto& seed) { seed.visible = true; });
    const auto entity = scene_->scene.CreateEntity().Unwrap();
    auto& light = scene_->world.AddComponent<scene::DirectionalLight>(entity).Unwrap().get();
    light.castsShadow = false;
    const auto aimSun = [&](float elevation) {
        const auto rad = elevation * math::kPi / 180.F;
        return scene_->scene.SetTransform(
            entity,
            {.rotation =
                 math::TryFromToRotation({0, 0, -1}, {0, std::sin(rad), std::cos(rad)}).Unwrap()});
    };
    ASSERT_TRUE(aimSun(60).IsOk());
    constexpr render::Extent2D extent{65, 65};
    auto view = LitView(Camera(true, extent), extent);
    const auto measure = [&](render::IndirectLightingView indirect) -> float {
        view.indirectLightingView = indirect;
        const auto frame = Read({view}, false, "SceneColor");
        EXPECT_TRUE(frame.IsOk()) << FormatError(frame.GetError());
        return frame.IsOk() ? frame.Unwrap().pixels[32 * 65 + 32].Color()[0] : 0;
    };
    const auto direct = measure(render::IndirectLightingView::IndirectOff);
    const auto indirect = measure(render::IndirectLightingView::IndirectOnly);
    ASSERT_GT(direct, .01F);
    ASSERT_GT(indirect, .001F);
    Environment().skyIntensity = 2;
    EXPECT_NEAR(measure(render::IndirectLightingView::IndirectOff), direct, .001F);
    EXPECT_NEAR(measure(render::IndirectLightingView::IndirectOnly), 2 * indirect, .002F);
    light.intensity *= 2;
    EXPECT_NEAR(measure(render::IndirectLightingView::IndirectOff), 2 * direct, .002F);
    EXPECT_NEAR(measure(render::IndirectLightingView::IndirectOnly), 4 * indirect, .004F);
    ASSERT_TRUE(aimSun(-3).IsOk());
    EXPECT_LE(measure(render::IndirectLightingView::IndirectOff), .001F);
}

class ForwardCameraMedium : public ForwardTaa {
  protected:
    static constexpr duct::render::Extent2D kMediumExtent{65, 65};
    static constexpr std::size_t kCenter = 32 * 65 + 32;

    auto PrepareMedium(float3 emissive = {}, std::uint16_t irradiance = 0) -> duct::Result<void> {
        DUCT_TRY(Prepare(255, false, emissive, irradiance, true));
        DUCT_TRY(SetupReadback());
        auto& environment = Environment();
        environment.aoEnabled = false;
        environment.bloomEnabled = false;
        environment.skyAerialPerspective = false;
        environment.fogColor = {1.F, .6F, .2F};
        return duct::Result<void>::Ok();
    }

    auto LookAtWall(bool perspective, float nearDistance = 100.1F, float farPlane = 150.F,
                    float height = 0.F) -> duct::scene::CameraView {
        auto camera = Camera(perspective, kMediumExtent, {0, height, nearDistance}, {0, height, 0});
        camera.projectionMatrix =
            perspective ? float4x4::TryPerspective(.78539816F, 1.F, .1F, farPlane).Unwrap()
                        : float4x4::Ortho(-1.2F, 1.2F, -1.2F, 1.2F, .1F, farPlane);
        camera.viewProjectionMatrix = camera.projectionMatrix * camera.viewMatrix;
        return camera;
    }
};

TEST_F(ForwardCameraMedium, HdriFogMatchesAnalyticOpacityAndDisabledPathIsExact) {
    using namespace duct;
    const auto prepared = PrepareMedium();
    ASSERT_TRUE(prepared.IsOk()) << FormatError(prepared.GetError());
    auto view = LitView(LookAtWall(false), kMediumExtent);
    const auto observe = [&](bool fog) {
        return [fog](const frame_graph::Builder& graph) {
            const auto find = [&](std::string_view prefix) {
                return std::ranges::count_if(graph.GetDeclarations(), [&](const auto& pass) {
                    return pass.name.starts_with(prefix);
                });
            };
            EXPECT_EQ(find("atmosphere_composite/"), fog ? 1 : 0);
            EXPECT_EQ(find("atmosphere_aerial/"), 0);
        };
    };
    const auto off = Read({view}, false, "SceneColor", 0, 0, false, observe(false));
    ASSERT_TRUE(off.IsOk()) << FormatError(off.GetError());
    EXPECT_EQ(off.Unwrap().pixels[kCenter].Color(), (std::array<float, 3>{}));
    EXPECT_TRUE(TaaResources("camera_medium_").empty());
    Environment().fogEnabled = true;
    const auto on = Read({view}, false, "AtmosphereColor", 0, 0, false, observe(true));
    ASSERT_TRUE(on.IsOk()) << FormatError(on.GetError());
    const auto rgb = on.Unwrap().pixels[kCenter].Color();
    EXPECT_NEAR(rgb[0], .39346934F, .0005F);
    EXPECT_NEAR(rgb[1], .6F * .39346934F, .0005F);
    EXPECT_NEAR(rgb[2], .2F * .39346934F, .0005F);
    // Top-left ray starts above the reference plane; the center ray starts at y = 0.
    const float topHeight = 1.2F * (1.F - 1.F / 65.F);
    const float skyTau = .005F * 149.9F * std::exp(-.01F * topHeight);
    EXPECT_NEAR(on.Unwrap().pixels[0].Color()[0], 1.F - std::exp(-skyTau), .001F);
    Environment().fogEnabled = false;
    const auto disabled = Read({view}, false, "SceneColor", 0, 0, false, observe(false));
    ASSERT_TRUE(disabled.IsOk()) << FormatError(disabled.GetError());
    EXPECT_EQ(disabled.Unwrap().viewport.pixels, off.Unwrap().viewport.pixels);
}

TEST_F(ForwardCameraMedium, BlendedSurfacesFogAtTheirOwnDepthWithoutChangingAlpha) {
    using namespace duct;
    const auto prepared = PrepareMedium();
    ASSERT_TRUE(prepared.IsOk()) << FormatError(prepared.GetError());
    const AssetId meshId{0xca31, 1}, glassId{0xca31, 2}, leavesId{0xca31, 3};
    const AssetId maskTexture{0xca31, 4}, clearGlass{0xca31, 5}, solidGlass{0xca31, 6};
    RegisterMesh(scene_->resources, scene_->assets, meshId, "/fog/quad.mesh",
                 MakeQuadMesh(-.65F, .65F, -.65F, .65F));
    RegisterMaterial(scene_->resources, scene_->assets, glassId, "/fog/glass.mat", {0, 0, 0, .5F},
                     MaterialAlphaMode::Blend);
    RegisterMaterial(scene_->resources, scene_->assets, clearGlass, "/fog/clear.mat", {0, 0, 0, 0},
                     MaterialAlphaMode::Blend);
    RegisterMaterial(scene_->resources, scene_->assets, solidGlass, "/fog/solid.mat", {0, 0, 0, 1},
                     MaterialAlphaMode::Blend);
    using B = std::byte;
    ASSERT_TRUE(
        scene_->resources
            .RegisterLoaded("/fog/leaf-alpha.texture",
                            resource::TextureResource(
                                2, 1, resource::TextureFormat::R8G8B8A8_UNorm,
                                {B{255}, B{255}, B{255}, B{0}, B{255}, B{255}, B{255}, B{255}}, 1))
            .IsOk());
    ASSERT_TRUE(scene_->assets
                    .RegisterAsset(maskTexture, "/fog/leaf-alpha.texture",
                                   resource::Traits<resource::TextureResource>::GetTypeHash())
                    .IsOk());
    resource::MaterialTextureSlots leafTextures;
    leafTextures.baseColorMap.texture.assetId = maskTexture;
    leafTextures.baseColorMap.sampling.sampler.minFilter = resource::TextureMinFilter::Nearest;
    leafTextures.baseColorMap.sampling.sampler.magFilter = resource::TextureFilter::Nearest;
    ASSERT_TRUE(scene_->resources
                    .RegisterLoaded("/fog/leaves.mat",
                                    MaterialResource({0, 0, 0, 1}, 0, 1, 1, {}, leafTextures,
                                                     MaterialAlphaMode::Mask, .5F))
                    .IsOk());
    ASSERT_TRUE(scene_->assets
                    .RegisterAsset(leavesId, "/fog/leaves.mat",
                                   resource::Traits<MaterialResource>::GetTypeHash())
                    .IsOk());
    const auto place = [&](AssetId mat, float depth) {
        const auto entity = scene_->scene.CreateEntity().Unwrap();
        EXPECT_TRUE(scene_->scene.SetTransform(entity, {.position = {0, 0, depth}}).IsOk());
        auto& mesh = scene_->world.AddComponent<scene::MeshRenderer>(entity).Unwrap().get();
        mesh.meshRef.assetId = meshId;
        mesh.materials = {{.assetId = mat}};
        return entity;
    };
    const auto front = place(glassId, 75.F);
    place(glassId, 40.F);
    place(leavesId, 60.F);
    Environment().fogEnabled = true;
    Environment().fogHeightFalloff = 0;
    const auto camera = LookAtWall(false);
    const auto draw = [&] {
        return Read({LitView(camera, kMediumExtent)}, false, "AtmosphereColor");
    };
    const auto result = draw();
    ASSERT_TRUE(result.IsOk()) << FormatError(result.GetError());
    const auto opacity = [](float d) { return 1.F - std::exp(-.005F * d); };
    constexpr auto throughHole = 32 * 65 + 29;
    constexpr auto throughLeaf = 32 * 65 + 36;
    const auto behind = .5F * opacity(60) + .5F * opacity(100);
    EXPECT_NEAR(result.Unwrap().pixels[throughHole].Color()[0], .5F * (opacity(25) + behind),
                .0015F);
    EXPECT_NEAR(result.Unwrap().pixels[throughLeaf].Color()[0], .5F * (opacity(25) + opacity(40)),
                .0015F);
    auto& material = scene_->world.TryGetComponent<scene::MeshRenderer>(front)->materials[0];
    material = {.assetId = clearGlass};
    const auto clear = draw();
    ASSERT_TRUE(clear.IsOk()) << FormatError(clear.GetError());
    EXPECT_NEAR(clear.Unwrap().pixels[throughHole].Color()[0], behind, .0015F);
    material = {.assetId = solidGlass};
    const auto solid = draw();
    ASSERT_TRUE(solid.IsOk()) << FormatError(solid.GetError());
    EXPECT_NEAR(solid.Unwrap().pixels[throughHole].Color()[0], opacity(25), .0015F);

    auto evidence = tests::rendering::GpuFailureEvidence::Create("camera-medium-layers");
    ASSERT_TRUE(evidence.IsOk());
    ASSERT_TRUE(evidence.Unwrap().MarkCaptureStarted().IsOk());
    const auto& screenshot = result.Unwrap().viewport;
    ASSERT_TRUE(evidence.Unwrap()
                    .WriteRgba8Ppm("fog-glass-mask.ppm", screenshot.width, screenshot.height,
                                   screenshot.pixels)
                    .IsOk());
    ASSERT_TRUE(evidence.Unwrap().MarkEvidenceReady().IsOk());
    ASSERT_TRUE(evidence.Unwrap().MarkCompleted().IsOk());
}

TEST_F(ForwardCameraMedium, AerialExtinctionIsChromaticAndReusesAtlasWithoutCameraMotion) {
    using namespace duct;
    const auto prepared = PrepareMedium({.5F, .5F, .5F});
    ASSERT_TRUE(prepared.IsOk()) << FormatError(prepared.GetError());
    auto& environment = Environment();
    environment.skyMode = scene::SkyMode::Physical;
    environment.environment = {};
    environment.skyIntensity = 0; // Isolate chromatic transmittance from air light and IBL.
    environment.skyShowSunDisk = false;
    const auto view = LitView(LookAtWall(true, 1000.F, 2000.F), kMediumExtent);
    const auto off = Read({view}, false, "SceneColor");
    ASSERT_TRUE(off.IsOk()) << FormatError(off.GetError());
    environment.skyAerialPerspective = true;
    const auto draw = [&](bool dirty) {
        return Read(
            {view}, false, "AtmosphereColor", 0, 0, false, [&](const frame_graph::Builder& graph) {
                EXPECT_EQ(std::ranges::count_if(graph.GetDeclarations(),
                                                [](const auto& p) {
                                                    return p.name.starts_with("atmosphere_aerial/");
                                                }),
                          dirty ? 1 : 0);
            });
    };
    const auto on = draw(true);
    ASSERT_TRUE(on.IsOk()) << FormatError(on.GetError());
    const auto rgb = on.Unwrap().pixels[kCenter].Color();
    EXPECT_LT(rgb[0], off.Unwrap().pixels[kCenter].Color()[0]);
    EXPECT_GT(rgb[0], rgb[1]);
    EXPECT_GT(rgb[1], rgb[2]);
    EXPECT_GE(rgb[2], .45F);
    const auto still = draw(false);
    ASSERT_TRUE(still.IsOk()) << FormatError(still.GetError());
    EXPECT_EQ(on.Unwrap().pixels, still.Unwrap().pixels);
    environment.fogEnabled = true;
    environment.fogHeightFalloff = 0.F;
    environment.fogDensity = .00025F;
    const auto both = draw(false);
    ASSERT_TRUE(both.IsOk()) << FormatError(both.GetError());
    const float fog = 1.F - std::exp(-.25F);
    EXPECT_NEAR(both.Unwrap().pixels[kCenter].Color()[0], fog + (1.F - fog) * rgb[0], .001F);
    const auto noMediumPasses = [](const frame_graph::Builder& graph) {
        EXPECT_EQ(std::ranges::count_if(
                      graph.GetDeclarations(),
                      [](const auto& pass) { return pass.name.starts_with("atmosphere_"); }),
                  0);
    };
    auto debug = view;
    for (const auto mode :
         {render::IndirectLightingView::IndirectOff, render::IndirectLightingView::IndirectOnly,
          render::IndirectLightingView::AOOnly}) {
        SCOPED_TRACE(static_cast<unsigned>(mode));
        debug.indirectLightingView = mode;
        const auto bypass = Read({debug}, false, "SceneColor", 0, 0, false, noMediumPasses);
        ASSERT_TRUE(bypass.IsOk()) << FormatError(bypass.GetError());
        if (mode == render::IndirectLightingView::IndirectOff)
            EXPECT_EQ(bypass.Unwrap().pixels, off.Unwrap().pixels);
    }
    debug.shading = render_runtime::ViewWireframeShading{{1, 1, 1, 1}};
    const auto wire = Read({debug}, false, "SceneColor", 0, 0, false, noMediumPasses);
    ASSERT_TRUE(wire.IsOk()) << FormatError(wire.GetError());
    const auto back = draw(false);
    ASSERT_TRUE(back.IsOk()) << FormatError(back.GetError());
    EXPECT_EQ(back.Unwrap().pixels, both.Unwrap().pixels);
}

TEST_F(ForwardCameraMedium, OrthographicAtlasUsesPixelOriginsAndIgnoresTemporalJitter) {
    using namespace duct;
    const auto prepared = PrepareMedium({.5F, .5F, .5F});
    ASSERT_TRUE(prepared.IsOk()) << FormatError(prepared.GetError());
    HideSeedMesh();
    Surface({0xca32, 1}, "/aerial/wall.mesh", MakeQuadMesh(-1000, 1000, -200, 2400));
    auto& sky = Environment();
    sky.skyMode = scene::SkyMode::Physical;
    sky.environment = {};
    sky.skyIntensity = 0;
    sky.skyAerialPerspective = true;
    auto camera = Camera(false, kMediumExtent, {0, 1000, 1000}, {0, 1000, 0});
    camera.projectionMatrix = float4x4::Ortho(-300, 300, -960, 960, .1F, 2000.F);
    camera.viewProjectionMatrix = camera.projectionMatrix * camera.viewMatrix;
    auto view = LitView(camera, kMediumExtent);
    const auto draw = [&](std::vector<render_runtime::ViewRequest> views, int regenerations) {
        return Read(std::move(views), false, "AtmosphereColor", 0, 0, std::nullopt,
                    [&](const frame_graph::Builder& graph) {
                        EXPECT_EQ(std::ranges::count_if(graph.GetDeclarations(),
                                                        [](const auto& pass) {
                                                            return pass.name.starts_with(
                                                                "atmosphere_aerial/");
                                                        }),
                                  regenerations);
                    });
    };
    const auto first = draw({view}, 1);
    ASSERT_TRUE(first.IsOk()) << FormatError(first.GetError());
    constexpr auto top = 7 * 65 + 21, bottom = 58 * 65 + 21;
    const auto upper = first.Unwrap().pixels[top].Color()[2];
    const auto lower = first.Unwrap().pixels[bottom].Color()[2];
    EXPECT_GT(upper, lower + .002F);

    scene_->runtime->SetTemporalAntiAliasing({.antiAliasing = config::AntiAliasingMode::TAA});
    auto subsoilCamera = LookAtWall(true, 1000.F, 20000.F, -15.F);
    auto second = LitView(subsoilCamera, kMediumExtent);
    second.outputId.value = "medium.second_view";
    const auto pair = draw({view, second}, 1);
    ASSERT_TRUE(pair.IsOk()) << FormatError(pair.GetError());
    EXPECT_NEAR(pair.Unwrap().pixels[top].Color()[2], upper, .001F);
    EXPECT_NEAR(pair.Unwrap().pixels[bottom].Color()[2], lower, .001F);
    ASSERT_TRUE(draw({view, second}, 0).IsOk());
    ASSERT_TRUE(draw({view, second}, 0).IsOk());
    const auto live = TaaResources("camera_medium_");
    ASSERT_TRUE(draw({view, second}, 0).IsOk());
    EXPECT_EQ(TaaResources("camera_medium_"), live);
    constexpr render::Extent2D resized{81, 81}; // Same projection and AP sampling grid.
    view.extent = resized;
    auto resizeAndRetire = draw({view}, 0);
    ASSERT_TRUE(resizeAndRetire.IsOk()) << FormatError(resizeAndRetire.GetError());
    EXPECT_LT(TaaResources("camera_medium_").size(), live.size());
}

TEST_F(ForwardCameraMedium, FroxelRadialExtinctionFallbackAndHistory) {
    using namespace duct;
    const auto prepared = PrepareMedium({.5F, .5F, .5F});
    ASSERT_TRUE(prepared.IsOk()) << FormatError(prepared.GetError());
    auto& environment = Environment();
    environment.fogEnabled = true;
    environment.fogVolumetric = true;
    environment.fogDensity = .01F;
    environment.fogColor = {};
    environment.fogHeightFalloff = 0.F;
    environment.fogSunInscattering = 0.F;
    const auto frame = [&](bool perspective, float distance, bool expectVolume,
                           bool expectHistory) {
        return Read({LitView(LookAtWall(perspective, distance), kMediumExtent)}, false,
                    "AtmosphereColor", 0, 0, false, [&](const frame_graph::Builder& graph) {
                        const auto count = [&](std::string_view prefix) {
                            return std::ranges::count_if(
                                graph.GetDeclarations(),
                                [&](const auto& pass) { return pass.name.starts_with(prefix); });
                        };
                        EXPECT_EQ(count("volumetric_fog_"), expectVolume ? 3 : 0);
                        EXPECT_EQ(std::ranges::count_if(graph.GetResourceDeclarations(),
                                                        [](const auto& r) {
                                                            return r.name == "Froxel history read";
                                                        }),
                                  expectHistory ? 1 : 0);
                    });
    };
    const auto on = frame(true, 64.F, true, false);
    ASSERT_TRUE(on.IsOk()) << FormatError(on.GetError());
    EXPECT_NEAR(on.Unwrap().pixels[kCenter].Color()[0], .5F * std::exp(-.64F), .001F);
    const auto steady = frame(true, 64.F, true, true);
    ASSERT_TRUE(steady.IsOk()) << FormatError(steady.GetError());
    const auto warmedImages = TaaResources("froxel");
    const auto warmedBindings = TaaResources("volumetric_fog_");
    EXPECT_EQ(warmedImages.size(), 4U);
    EXPECT_FALSE(warmedBindings.empty());
    const auto across = frame(true, 64.25F, true, true);
    ASSERT_TRUE(across.IsOk()) << FormatError(across.GetError());
    EXPECT_EQ(TaaResources("froxel"), warmedImages);
    EXPECT_EQ(TaaResources("volumetric_fog_"), warmedBindings);
    EXPECT_NEAR(across.Unwrap().pixels[kCenter].Color()[0], .5F * std::exp(-.6425F), .001F);

    const auto ortho = frame(false, 64.25F, false, false);
    ASSERT_TRUE(ortho.IsOk()) << FormatError(ortho.GetError());
    environment.fogVolumetric = false;
    const auto analytic = frame(false, 64.25F, false, false);
    ASSERT_TRUE(analytic.IsOk()) << FormatError(analytic.GetError());
    EXPECT_EQ(ortho.Unwrap().pixels, analytic.Unwrap().pixels);

    environment.fogVolumetric = true;
    environment.fogDensity = 0.F;
    const auto zero = frame(true, 64.F, true, false);
    ASSERT_TRUE(zero.IsOk()) << FormatError(zero.GetError());
    EXPECT_NEAR(zero.Unwrap().pixels[kCenter].Color()[0], .5F, .001F);
}

TEST_F(ForwardCameraMedium, FroxelReadsInitializedShadowFallbackAfterCameraTurnsAway) {
    using namespace duct;
    namespace fg = frame_graph;
    const auto prepared = PrepareMedium({.5F, .5F, .5F});
    ASSERT_TRUE(prepared.IsOk()) << FormatError(prepared.GetError());
    scene_->world.ForEachEntityWith<scene::DirectionalLight>(
        [](auto, auto& sun) { sun.castsShadow = true; });
    auto& fog = Environment();
    fog.fogEnabled = fog.fogVolumetric = true;
    fog.fogDensity = .02F;
    const auto lamp = scene_->scene.CreateEntity().Unwrap();
    ASSERT_TRUE(scene_->scene.SetTransform(lamp, {.position = {.5F, 0, 2}}).IsOk());
    ASSERT_TRUE(scene_->world
                    .AddComponent<scene::PointLight>(
                        lamp, scene::PointLight{.intensity = 20, .range = 3, .castsShadow = true})
                    .IsOk());

    rhi::TextureHandle fallback;
    const auto draw = [&](float3 target, bool clear, bool readFallback) {
        return Read(
            {LitView(Camera(true, kMediumExtent, {0, 0, 10}, target), kMediumExtent)}, false,
            "AtmosphereColor", 0, std::nullopt, std::nullopt, [&](const fg::Builder& graph) {
                const auto& resources = graph.GetResourceDeclarations();
                const auto depth = std::ranges::find(resources, "shadow_fallback_depth",
                                                     &fg::Builder::ResourceDeclaration::name);
                ASSERT_NE(depth, resources.end());
                if (clear) {
                    fallback = depth->texture;
                    ASSERT_TRUE(fallback.IsValid());
                } else {
                    EXPECT_EQ(depth->texture, fallback);
                }
                const auto& passes = graph.GetDeclarations();
                EXPECT_EQ(std::ranges::count(passes, "shadow_fallback_clear",
                                             &fg::Builder::PassDeclaration::name),
                          clear ? 1 : 0);
                const auto inject = std::ranges::find_if(passes, [](const auto& pass) {
                    return pass.name.starts_with("volumetric_fog_inject/");
                });
                ASSERT_NE(inject, passes.end());
                EXPECT_EQ(
                    std::ranges::count(inject->uses, depth->handle, &fg::ResourceUse::resource),
                    readFallback ? 1 : 0);
                if (clear) {
                    EXPECT_FALSE(std::ranges::any_of(passes, [&](const auto& pass) {
                        return std::ranges::any_of(pass.uses, [&](const auto& use) {
                            return use.resource == depth->handle &&
                                   use.intent == fg::FrameAccessIntent::Read;
                        });
                    }));
                }
            });
    };
    const auto first = draw({}, true, false);
    ASSERT_TRUE(first.IsOk()) << FormatError(first.GetError());
    const auto away = draw({0, 0, 20}, false, true);
    ASSERT_TRUE(away.IsOk()) << FormatError(away.GetError());
    const auto back = draw({}, false, false);
    ASSERT_TRUE(back.IsOk()) << FormatError(back.GetError());
}

TEST_F(ForwardCameraMedium, FroxelPackedAerialMatchesUnpackedAtZeroFogDensity) {
    using namespace duct;
    const auto prepared = PrepareMedium({.5F, .5F, .5F});
    ASSERT_TRUE(prepared.IsOk()) << FormatError(prepared.GetError());
    auto& environment = Environment();
    environment.skyMode = scene::SkyMode::Physical;
    environment.environment = {};
    environment.skyAerialPerspective = true;
    environment.skyShowSunDisk = false;
    environment.fogEnabled = true;
    environment.fogDensity = 0.F;
    const auto view = LitView(LookAtWall(true, 1000.F, 2000.F), kMediumExtent);
    const auto analytic = Read({view}, false, "AtmosphereColor");
    ASSERT_TRUE(analytic.IsOk()) << FormatError(analytic.GetError());
    environment.fogVolumetric = true;
    const auto packed = Read({view}, false, "AtmosphereColor");
    ASSERT_TRUE(packed.IsOk()) << FormatError(packed.GetError());
    for (const auto i :
         {kCenter, kCenter - 1, kCenter + 1, std::size_t{0}, std::size_t{65 * 65 - 1}}) {
        const auto a = analytic.Unwrap().pixels[i].Color();
        const auto b = packed.Unwrap().pixels[i].Color();
        for (unsigned channel = 0; channel < 3; ++channel)
            EXPECT_NEAR(a[channel], b[channel], .002F);
    }
}

TEST_F(ForwardCameraMedium, FroxelGlassSamplesItsOwnRadialDepth) {
    using namespace duct;
    const auto prepared = PrepareMedium({.4F, .4F, .4F});
    ASSERT_TRUE(prepared.IsOk()) << FormatError(prepared.GetError());
    const AssetId glassId{0xca34, 1}, meshId{0xca34, 2};
    ASSERT_TRUE(scene_->resources
                    .RegisterLoaded("/froxel/half.mat",
                                    MaterialResource({0, 0, 0, .5F}, 0.F, 1.F, 1.F, {.2F, .2F, .2F},
                                                     {}, MaterialAlphaMode::Blend))
                    .IsOk());
    ASSERT_TRUE(scene_->assets
                    .RegisterAsset(glassId, "/froxel/half.mat",
                                   resource::Traits<MaterialResource>::GetTypeHash())
                    .IsOk());
    RegisterMesh(scene_->resources, scene_->assets, meshId, "/froxel/layer.mesh",
                 MakeQuadMesh(-10.F, 10.F, -10.F, 10.F));
    auto& environment = Environment();
    environment.fogEnabled = environment.fogVolumetric = true;
    environment.fogColor = {1, 1, 1};
    environment.fogHeightFalloff = 0.F;
    environment.fogSunInscattering = 0.F;
    const auto view = LitView(LookAtWall(true, 75.F), kMediumExtent);
    const auto draw = [&] { return Read({view}, false, "AtmosphereColor"); };
    const auto wall = draw();
    ASSERT_TRUE(wall.IsOk()) << FormatError(wall.GetError());
    const auto place = [&](float z) {
        const auto entity = scene_->scene.CreateEntity().Unwrap();
        EXPECT_TRUE(scene_->scene.SetTransform(entity, {.position = {0, 0, z}}).IsOk());
        auto& mesh = scene_->world.AddComponent<scene::MeshRenderer>(entity).Unwrap().get();
        mesh.meshRef.assetId = meshId;
        mesh.materials = {{.assetId = glassId}};
    };
    place(60.F);
    const auto one = draw();
    ASSERT_TRUE(one.IsOk()) << FormatError(one.GetError());
    place(30.F);
    const auto two = draw();
    ASSERT_TRUE(two.IsOk()) << FormatError(two.GetError());
    const float front = .2F * std::exp(-.005F * 15.F);
    const float rear = .2F * std::exp(-.005F * 45.F);
    const float background = wall.Unwrap().pixels[kCenter].Color()[0];
    EXPECT_NEAR(one.Unwrap().pixels[kCenter].Color()[0], .5F * front + .5F * background, .002F);
    EXPECT_NEAR(two.Unwrap().pixels[kCenter].Color()[0],
                .5F * front + .25F * rear + .25F * background, .002F);
}

TEST_F(ForwardCameraMedium, FroxelBakedPointSpotAndSingleSidedRectangle) {
    using namespace duct;
    const auto prepared = PrepareMedium();
    ASSERT_TRUE(prepared.IsOk()) << FormatError(prepared.GetError());
    auto& env = Environment();
    env.fogEnabled = env.fogVolumetric = true;
    env.fogColor = {1, 1, 1};
    env.fogDensity = .05F;
    env.fogHeightFalloff = 0.F;
    env.fogSunInscattering = 0.F;
    env.fogVolumetricAnisotropy = 0.F;
    const auto view = LitView(LookAtWall(true, 10.F), kMediumExtent);
    const auto light = [&](float3 position) {
        auto entity = scene_->scene.CreateEntity().Unwrap();
        EXPECT_TRUE(scene_->scene.SetTransform(entity, {.position = position}).IsOk());
        return entity;
    };
    const auto pointEntity = light({.8F, 0, 6});
    auto& point = scene_->world
                      .AddComponent<scene::PointLight>(
                          pointEntity,
                          scene::PointLight{
                              .color = {1, 0, 0}, .intensity = 40.F, .range = 8.F, .baked = true})
                      .Unwrap()
                      .get();
    const auto spotEntity = light({.2F, 0, 5});
    auto& spot = scene_->world
                     .AddComponent<scene::SpotLight>(
                         spotEntity,
                         scene::SpotLight{
                             .color = {0, 1, 0}, .intensity = 40.F, .range = 8.F, .baked = true})
                     .Unwrap()
                     .get();
    // Separate the emitter plane from the wall's partial terminal slice so this checks
    // the single-sided emitter, not an integral interpolated across the coplanar edge.
    const auto rectangleEntity = light({0, 0, -.25F});
    auto& rectangle = scene_->world
                          .AddComponent<scene::RectangleLight>(
                              rectangleEntity, scene::RectangleLight{.color = {0, 0, 1},
                                                                     .luminance = 100.F,
                                                                     .width = 2.F,
                                                                     .height = 2.F,
                                                                     .range = 5.F,
                                                                     .baked = true})
                          .Unwrap()
                          .get();
    const auto draw = [&] { return Read({view}, false, "AtmosphereColor"); };
    const auto lit = draw();
    ASSERT_TRUE(lit.IsOk()) << FormatError(lit.GetError());
    const auto fwd = lit.Unwrap().pixels[kCenter].Color();
    point.volumetricScattering = spot.volumetricScattering = 0.F;
    ASSERT_TRUE(
        scene_->scene
            .SetTransform(rectangleEntity,
                          {.position = {0, 0, -.25F},
                           .rotation = math::TryFromToRotation({0, 0, 1}, {0, 0, -1}).Unwrap()})
            .IsOk());
    const auto unlit = draw();
    ASSERT_TRUE(unlit.IsOk()) << FormatError(unlit.GetError());
    const auto back = unlit.Unwrap().pixels[kCenter].Color();
    for (unsigned c = 0; c < 3; ++c)
        EXPECT_GT(fwd[c], back[c] + .01F);
    rectangle.volumetricScattering = 0.F;
    const auto disabled = draw();
    ASSERT_TRUE(disabled.IsOk()) << FormatError(disabled.GetError());
    EXPECT_NEAR(disabled.Unwrap().pixels[kCenter].Color()[2], back[2], .001F);
}

TEST_F(ForwardCameraMedium, FroxelUsesIndoorProbeRadianceAndRebindsOnPublication) {
    using namespace duct;
    const auto prepared = PrepareMedium({}, 0x3c00); // Unit sky irradiance, black sky radiance.
    ASSERT_TRUE(prepared.IsOk()) << FormatError(prepared.GetError());
    HideSeedMesh();
    auto& fog = Environment();
    fog.fogEnabled = fog.fogVolumetric = true;
    fog.fogDensity = .05F;
    fog.fogColor = {1, 1, 1};
    fog.fogHeightFalloff = 0.F;
    fog.fogSunInscattering = 0.F;
    const auto view = LitView(LookAtWall(true, 10.F, 10.F), kMediumExtent);
    const auto draw = [&](bool probes, bool history) {
        return Read(
            {view}, false, "AtmosphereColor", 0, 0, false, [&](const frame_graph::Builder& graph) {
                const auto count = [&](std::string_view name) {
                    return std::ranges::count_if(graph.GetResourceDeclarations(),
                                                 [name](const auto& r) { return r.name == name; });
                };
                EXPECT_EQ(count("Forward irradiance atlas"), probes ? 3 : 0);
                EXPECT_EQ(count("Froxel history read"), history ? 1 : 0);
            });
    };
    const auto outdoor = draw(false, false);
    ASSERT_TRUE(outdoor.IsOk()) << FormatError(outdoor.GetError());
    const auto open = outdoor.Unwrap().pixels[kCenter].Color()[0];
    ASSERT_GT(open, .10F);
    auto& scene = *scene_;
    const core::SceneEntityId regionId{0x9164, 1};
    const auto region = scene.scene.CreateEntityWithId(regionId).Unwrap();
    ASSERT_TRUE(scene.scene.SetTransform(region, {.scale = {40, 40, 40}}).IsOk());
    auto& volume = scene.world.AddComponent<scene::IrradianceVolume>(region).Unwrap().get();
    const auto publish = [&](AssetId id, const char* path, float energy, bool valid = true) {
        auto desc = tests::MakeUniformIrradianceVolume(
            regionId, resource::MakeIrradianceGrid({{-20, -20, -20}, {20, 20, 20}}, 8).Unwrap(),
            {energy, energy, energy});
        if (!valid)
            std::ranges::fill(desc.probeData, std::byte{});
        ASSERT_TRUE(scene.resources
                        .RegisterLoaded(path, resource::IrradianceVolumeResource(std::move(desc)))
                        .IsOk());
        ASSERT_TRUE(
            scene.assets
                .RegisterAsset(id, path,
                               resource::Traits<resource::IrradianceVolumeResource>::GetTypeHash())
                .IsOk());
        volume.irradiance = {.assetId = id};
    };
    ASSERT_NO_FATAL_FAILURE(publish({0x9165, 1}, "/fog/indoor", .06F));
    const auto indoor = draw(true, false);
    ASSERT_TRUE(indoor.IsOk()) << FormatError(indoor.GetError());
    const auto dark = indoor.Unwrap().pixels[kCenter].Color()[0];
    EXPECT_NEAR(dark / open, .06F, .003F);
    ASSERT_TRUE(draw(true, true).IsOk());
    const auto images = TaaResources("froxel");
    const auto groups = TaaResources("volumetric_fog_");
    ASSERT_EQ(images.size(), 4U);
    ASSERT_FALSE(groups.empty());
    ASSERT_TRUE(draw(true, true).IsOk());
    EXPECT_EQ(TaaResources("froxel"), images);
    EXPECT_EQ(TaaResources("volumetric_fog_"), groups);
    ASSERT_NO_FATAL_FAILURE(publish({0x9165, 2}, "/fog/bounced", .6F));
    const auto bounced = draw(true, false);
    ASSERT_TRUE(bounced.IsOk()) << FormatError(bounced.GetError());
    EXPECT_NEAR(bounced.Unwrap().pixels[kCenter].Color()[0] / open, .6F, .01F);
    ASSERT_NO_FATAL_FAILURE(publish({0x9165, 3}, "/fog/invalid", 0.F, false));
    const auto invalid = draw(true, false);
    ASSERT_TRUE(invalid.IsOk()) << FormatError(invalid.GetError());
    EXPECT_NEAR(invalid.Unwrap().pixels[kCenter].Color()[0], open, .001F);
    std::printf("[Froxel indoor] open=%.5f indoor=%.5f (%.1f%% of sky)\n", open, dark,
                100.F * dark / open);
}

TEST_F(ForwardCameraMedium, FroxelPreservesThinInscatterUnlessOpacityIsZero) {
    using namespace duct;
    const auto prepared = PrepareMedium({}, 0x3c00);
    ASSERT_TRUE(prepared.IsOk()) << FormatError(prepared.GetError());
    HideSeedMesh();
    auto& fog = Environment();
    fog.fogVolumetric = true;
    fog.fogDensity = 1.0e-5F; // exp(-1e-4) rounds to 1 in the integrated RGBA16F image.
    fog.fogColor = {1, 1, 1};
    fog.fogHeightFalloff = 0.F;
    const auto view = LitView(LookAtWall(true, 10.F, 10.F), kMediumExtent);
    const auto off = Read({view}, false, "SceneColor");
    ASSERT_TRUE(off.IsOk()) << FormatError(off.GetError());
    fog.fogEnabled = true;
    fog.fogMaxOpacity = 1.F;
    const auto thin = Read({view}, false, "AtmosphereColor");
    ASSERT_TRUE(thin.IsOk()) << FormatError(thin.GetError());
    const float scattering =
        thin.Unwrap().pixels[kCenter].Color()[0] - off.Unwrap().pixels[kCenter].Color()[0];
    EXPECT_NEAR(scattering, 1.0e-4F / math::kPi, 5.0e-6F);
    fog.fogMaxOpacity = 0.F;
    const auto capped = Read({view}, false, "AtmosphereColor");
    ASSERT_TRUE(capped.IsOk()) << FormatError(capped.GetError());
    EXPECT_EQ(capped.Unwrap().pixels, off.Unwrap().pixels);
    std::printf("[Froxel thin] positive inscatter=%.8f\n", scattering);
}

TEST_F(ForwardCameraMedium, FroxelSideLitShadowConvergesOnAStaticCamera) {
    using namespace duct;
    const auto prepared = PrepareMedium({}, 0x3400);
    ASSERT_TRUE(prepared.IsOk()) << FormatError(prepared.GetError());
    HideSeedMesh();
    Surface({0xca36, 1}, "/fog/roof.mesh", MakeQuadMesh(.13F, 6, -8, 8),
            {.position = {0, 1, 5},
             .rotation = math::TryFromToRotation({0, 0, 1}, {0, 1, 0}).Unwrap()});
    scene_->world.ForEachEntityWith<scene::DirectionalLight>([&](auto entity, auto& sun) {
        sun.intensity = 5.F;
        sun.castsShadow = true;
        EXPECT_TRUE(
            scene_->scene
                .SetTransform(entity,
                              {.rotation = math::TryFromToRotation({0, 0, -1}, {0, 1, 0}).Unwrap()})
                .IsOk());
    });
    auto& fog = Environment();
    fog.fogEnabled = fog.fogVolumetric = true;
    fog.fogDensity = .05F;
    fog.fogColor = {1, 1, 1};
    fog.fogHeightFalloff = 0.F;
    fog.fogSunInscattering = 0.F;
    fog.fogVolumetricAnisotropy = .8F;
    constexpr render::Extent2D extent{256, 160};
    auto camera = Camera(true, extent, {0, 0, 10}, {});
    camera.projectionMatrix = float4x4::TryPerspective(.78539816F, 1.6F, .1F, 10.F).Unwrap();
    camera.viewProjectionMatrix = camera.projectionMatrix * camera.viewMatrix;
    auto view = LitView(camera, extent);
    view.exposureContext.cameraCut = true;
    const auto draw = [&] { return Read({view}, false, "AtmosphereColor"); };
    auto image = draw();
    ASSERT_TRUE(image.IsOk()) << FormatError(image.GetError());
    const auto edgeFlicker = [](const auto& before, const auto& after) {
        double sum = 0.0;
        for (unsigned y = 67; y < 91; ++y)
            for (unsigned x = 117; x < 139; ++x) {
                const auto pixel = y * extent.width + x;
                sum += std::abs(before[pixel].Color()[0] - after[pixel].Color()[0]);
            }
        return sum / (24 * 22);
    };
    const auto first = image.Unwrap().pixels;
    image = draw();
    ASSERT_TRUE(image.IsOk()) << FormatError(image.GetError());
    const auto initial = edgeFlicker(first, image.Unwrap().pixels);
    view.exposureContext.cameraCut = false;
    for (unsigned i = 2; i < 24; ++i) {
        image = draw();
        ASSERT_TRUE(image.IsOk()) << FormatError(image.GetError());
    }
    const auto& pixels = image.Unwrap().pixels;
    const auto mean = [&](unsigned x0) {
        float value = 0.0F;
        for (unsigned y = 75; y < 85; ++y)
            for (unsigned x = x0; x < x0 + 16; ++x)
                value += pixels[y * extent.width + x].Color()[0];
        return value / 160.F;
    };
    const float lit = mean(54), shaded = mean(185);
    const auto next = draw();
    ASSERT_TRUE(next.IsOk()) << FormatError(next.GetError());
    const auto steady = edgeFlicker(pixels, next.Unwrap().pixels);
    EXPECT_GT(lit, 3.F * shaded);
    EXPECT_GT(lit - shaded, .03F);
    ASSERT_GT(initial, .0001);
    EXPECT_LT(steady, .6 * initial);
    std::printf("[Froxel side light] sun=%.5f shadow=%.5f edge flicker=%.6f -> %.6f\n", lit, shaded,
                initial, steady);
    WriteTemporalEvidence("froxel_side_light.rgba8", image.Unwrap().viewport.pixels);
}

class ForwardCameraMediumTiming : public ForwardCameraMedium {
  protected:
    auto GpuBasedValidation() const noexcept -> bool override { return false; }
};

TEST_F(ForwardCameraMediumTiming, FroxelCostAt1080p) {
    using namespace duct;
    const auto enabled =
        tests::rendering::detail::ReadEnvironmentVariable("DUCT_FROXEL_GPU_TIMING");
    ASSERT_TRUE(enabled.IsOk());
    if (!enabled.Unwrap())
        GTEST_SKIP() << "Set DUCT_FROXEL_GPU_TIMING to measure 20 samples per mode";
    const auto prepared = PrepareMedium();
    ASSERT_TRUE(prepared.IsOk()) << FormatError(prepared.GetError());
    HideSeedMesh();
    auto& environment = Environment();
    environment.fogEnabled = true;
    Surface({0xca35, 1}, "/froxel/timing-wall.mesh", MakeQuadMesh(-24, 24, -15, 15),
            {.position = {0, 0, -25}});
    Surface({0xca35, 2}, "/froxel/timing-caster.mesh", MakeQuadMesh(-2, 2, -3, 3),
            {.position = {1, 0, -10}});
    scene_->world.ForEachEntityWith<scene::DirectionalLight>([&](auto entity, auto& sun) {
        sun.intensity = 2.F;
        sun.castsShadow = true;
        EXPECT_TRUE(
            scene_->scene
                .SetTransform(
                    entity,
                    {.rotation = math::TryFromToRotation({0, 0, -1}, {-.6F, -.4F, 1.F}).Unwrap()})
                .IsOk());
    });
    for (const float x : {-3.F, 3.F}) {
        const auto entity = scene_->scene.CreateEntity().Unwrap();
        ASSERT_TRUE(scene_->scene.SetTransform(entity, {.position = {x, 2, -11}}).IsOk());
        ASSERT_TRUE(
            scene_->world
                .AddComponent<scene::PointLight>(
                    entity,
                    scene::PointLight{.intensity = 50.F, .range = 12.F, .castsShadow = true})
                .IsOk());
    }
    auto& ctx = setup_->context;
    auto timer = app::GpuFrameTimer::Create(*ctx.device, 4);
    ASSERT_TRUE(timer.IsOk()) << FormatError(timer.GetError());
    ASSERT_TRUE(timer.Unwrap());
    constexpr render::Extent2D extent{1920, 1080};
    const auto camera = Camera(true, extent, {0, 0, 3}, {0, 0, -20});
    const auto view = LitView(camera, extent);
    constexpr std::array<std::string_view, 5> labels{
        "volumetric_fog_inject", "volumetric_fog_temporal", "volumetric_fog_integrate",
        "atmosphere_composite", "total"};
    std::array<std::array<std::array<double, 20>, labels.size()>, 2> samples{};
    for (std::size_t mode = 0; mode < samples.size(); ++mode) {
        environment.fogVolumetric = mode == 1;
        for (unsigned i = 0; i < 24; ++i) {
            const auto frame =
                RenderAndReadViewport(*ctx.platform, *ctx.device, ctx.primaryPresentationTarget,
                                      *scene_->runtime, *scene_->lifecycle, camera, {}, {view},
                                      nullptr, {}, nullptr, {}, {}, 0.F, timer.Unwrap().get());
            ASSERT_TRUE(frame.IsOk()) << FormatError(frame.GetError());
            if (i < 4)
                continue;
            const auto& timing = timer.Unwrap()->Latest();
            ASSERT_EQ(timing.status, app::GpuTimingStatus::Ready);
            ASSERT_FALSE(timing.truncated);
            for (const auto& pass : timing.passes)
                for (unsigned k = 0; k < labels.size() - 1; ++k)
                    if (pass.name.starts_with(labels[k]))
                        samples[mode][k][i - 4] = pass.gpuNs / 1.0e6;
            EXPECT_EQ(samples[mode][0][i - 4] > 0.0, mode == 1);
            samples[mode].back()[i - 4] = timing.frameGpuNs / 1.0e6;
        }
    }
    const auto& lighting =
        scene_->world.GetSingleton<scene_renderer::RenderLightingData>().Unwrap().get();
    ASSERT_TRUE(lighting.localLights);
    const scene_renderer::RenderViewData renderView{.hasActiveCamera = true,
                                                    .viewMatrix = camera.viewMatrix,
                                                    .projectionMatrix = camera.projectionMatrix,
                                                    .viewProjectionMatrix =
                                                        camera.viewProjectionMatrix,
                                                    .cameraPosition = camera.cameraPosition};
    using namespace render_pipeline_forward;
    const auto shadows =
        PlanLocalShadows(*lighting.localLights, std::array{LocalShadowView{renderView, extent}});
    ASSERT_TRUE(shadows.IsOk()) << FormatError(shadows.GetError());
    std::printf("[Froxel 1080p] lights=%zu shadowGrants=%zu samples=20 per mode\n",
                lighting.localLights->size(), shadows.Unwrap().grants.size());
    EXPECT_EQ(shadows.Unwrap().grants.size(), 2U);
    for (std::size_t k = 0; k < labels.size(); ++k) {
        std::array<double, 20> increments{};
        for (std::size_t i = 0; i < increments.size(); ++i)
            increments[i] = samples[1][k][i] - samples[0][k][i];
        std::ranges::sort(increments);
        const auto p50 = .5 * (increments[9] + increments[10]);
        std::printf("[Froxel 1080p] %s delta P50=%.3f ms P95=%.3f ms\n", labels[k].data(), p50,
                    increments[18]);
        if (k == labels.size() - 1)
            EXPECT_LE(p50, 1.20);
    }
}

TEST_F(ForwardCameraMediumTiming, TimestampClassesAt1080p) {
    using namespace duct;
    const auto enabled =
        tests::rendering::detail::ReadEnvironmentVariable("DUCT_MEDIUM_GPU_TIMING");
    ASSERT_TRUE(enabled.IsOk());
    if (!enabled.Unwrap())
        GTEST_SKIP() << "Set DUCT_MEDIUM_GPU_TIMING for the 1080p timestamp fixture";
    const auto prepared = PrepareMedium();
    ASSERT_TRUE(prepared.IsOk()) << FormatError(prepared.GetError());
    HideSeedMesh();
    Surface({0xca33, 1}, "/aerial/timing-wall.mesh", MakeQuadMesh(-25, 25, -20, 20),
            {.position = {0, 2, -25}});
    auto& environment = Environment();
    environment.skyMode = scene::SkyMode::Physical;
    environment.environment = {};
    environment.skyAerialPerspective = true;
    environment.fogEnabled = true;
    ecs::EntityHandle sunlight;
    scene_->world.ForEachEntityWith<scene::DirectionalLight>([&](auto entity, auto& sun) {
        sunlight = entity;
        sun.intensity = 1.F;
        sun.castsShadow = false;
    });
    const auto rotateSun = [&](float degrees) {
        const auto a = degrees * math::kPi / 180.F;
        return scene_->scene.SetTransform(
            sunlight,
            {.rotation =
                 math::TryFromToRotation({0, 0, -1}, {0, std::sin(a), -std::cos(a)}).Unwrap()});
    };
    ASSERT_TRUE(rotateSun(30.F).IsOk());
    auto& ctx = setup_->context;
    ASSERT_TRUE(ctx.adapter.has_value());
    auto timer = app::GpuFrameTimer::Create(*ctx.device, 4);
    ASSERT_TRUE(timer.IsOk()) << FormatError(timer.GetError());
    ASSERT_TRUE(timer.Unwrap());
    constexpr render::Extent2D extent{1920, 1080};
    constexpr std::array labels{"static", "move and turn incl. AP", "drag sun incl. AP and IBL"};
    for (std::size_t type = 0; type < labels.size(); ++type) {
        std::vector<double> times;
        for (int i = 0; i < 24; ++i) {
            const auto x = .1F * static_cast<float>(type == 1 ? i : 0);
            if (type == 2)
                ASSERT_TRUE(rotateSun(15.F + static_cast<float>(i)).IsOk());
            auto camera = Camera(true, extent, {x, 2.F, 3.F}, {0.F, 1.75F, -10.F});
            auto view = LitView(camera, extent);
            const auto frame =
                RenderAndReadViewport(*ctx.platform, *ctx.device, ctx.primaryPresentationTarget,
                                      *scene_->runtime, *scene_->lifecycle, camera, {}, {view},
                                      nullptr, {}, nullptr, {}, {}, 0.F, timer.Unwrap().get());
            ASSERT_TRUE(frame.IsOk()) << FormatError(frame.GetError());
            if (i < 4)
                continue;
            const auto& latest = timer.Unwrap()->Latest();
            ASSERT_EQ(latest.status, app::GpuTimingStatus::Ready);
            double total = 0.0;
            bool integrated = false;
            for (const auto& pass : latest.passes) {
                integrated |= pass.name.starts_with("atmosphere_aerial/");
                if (pass.name.starts_with("atmosphere_") ||
                    pass.name.starts_with("physical_sky/") ||
                    pass.name == "scene_color/taa.fixture" ||
                    pass.name == "scene_depth_normal/taa.fixture")
                    total += pass.gpuNs / 1.0e6;
            }
            EXPECT_EQ(integrated, type != 0);
            ASSERT_GT(total, 0.0);
            times.push_back(total);
        }
        std::ranges::sort(times);
        std::printf("[Camera medium 1080p] %s %s: P50=%.3f ms P95=%.3f ms\n",
                    ctx.adapter->name.c_str(), labels[type], .5 * (times[9] + times[10]),
                    times[18]);
    }
}

class ForwardPhysicalSkyTiming : public ForwardPhysicalSky {
  protected:
    auto GpuBasedValidation() const noexcept -> bool override { return false; }
};

TEST_F(ForwardPhysicalSkyTiming, TimestampClassesAt1080p) {
    using namespace duct;
    const auto enabled = tests::rendering::detail::ReadEnvironmentVariable("DUCT_SKY_GPU_TIMING");
    ASSERT_TRUE(enabled.IsOk());
    if (!enabled.Unwrap())
        GTEST_SKIP() << "Set DUCT_SKY_GPU_TIMING to measure GPU timestamp distributions";
    const auto prepared = SetupSky();
    ASSERT_TRUE(prepared.IsOk()) << FormatError(prepared.GetError());
    auto& context = setup_->context;
    const auto timer = app::GpuFrameTimer::Create(*context.device, 4);
    ASSERT_TRUE(timer.IsOk()) << FormatError(timer.GetError());
    ASSERT_TRUE(timer.Unwrap());
    const auto entity = scene_->scene.CreateEntity().Unwrap();
    auto& sunlight = scene_->world.AddComponent<scene::DirectionalLight>(entity).Unwrap().get();
    sunlight.castsShadow = false;
    constexpr render::Extent2D extent{1920, 1080};
    constexpr std::array names{"static", "turn camera", "drag sun incl. IBL", "change haze"};
    for (std::size_t series = 0; series < names.size(); ++series) {
        std::vector<double> samples;
        for (int i = 0; i < 24; ++i) {
            const auto step = static_cast<float>(i);
            if (series == 2)
                ASSERT_TRUE(
                    scene_->scene
                        .SetTransform(entity, {.rotation = math::TryFromToRotation(
                                                               {0, 0, -1}, Direction(20.F + step))
                                                               .Unwrap()})
                        .IsOk());
            if (series == 3)
                Environment().skyHaze = .5F + step * .02F;
            const auto camera = Aim(series == 1 ? 20.F + .25F * step : 20.F, extent);
            auto view = LitView(camera, extent);
            view.enableDepthNormalPrepass = false;
            const auto result = RenderAndReadViewport(
                *context.platform, *context.device, context.primaryPresentationTarget,
                *scene_->runtime, *scene_->lifecycle, camera, {}, {view}, nullptr, {}, nullptr, {},
                {}, 0.F, timer.Unwrap().get());
            ASSERT_TRUE(result.IsOk()) << FormatError(result.GetError());
            if (i < 4)
                continue;
            const auto& latest = timer.Unwrap()->Latest();
            ASSERT_EQ(latest.status, app::GpuTimingStatus::Ready);
            double total = 0.0;
            for (const auto& pass : latest.passes)
                if (pass.name.starts_with("physical_sky/") ||
                    pass.name == "scene_color/taa.fixture")
                    total += pass.gpuNs / 1.0e6;
            ASSERT_GT(total, 0.0);
            samples.push_back(total);
        }
        std::ranges::sort(samples);
        std::printf("[Physical Sky 1080p] %s %s: P50=%.3f ms P95=%.3f ms\n",
                    context.adapter->name.c_str(), names[series], .5 * (samples[9] + samples[10]),
                    samples[18]);
    }
}

class ForwardTaaPerformance : public ForwardTaa {
  protected:
    auto GpuBasedValidation() const noexcept -> bool override { return false; }
};

TEST_F(ForwardTaaPerformance, ResolveAt1080p) {
    using namespace duct;
    const auto enabled = tests::rendering::detail::ReadEnvironmentVariable("DUCT_TAA_GPU_TIMING");
    ASSERT_TRUE(enabled.IsOk());
    if (!enabled.Unwrap())
        GTEST_SKIP() << "Set DUCT_TAA_GPU_TIMING for the 1080p timestamp fixture";
    ASSERT_TRUE(Prepare(255, false, {}, 0, true).IsOk());
    auto& context = setup_->context;
    ASSERT_TRUE(context.adapter.has_value());
    scene_->runtime->SetTemporalAntiAliasing({.antiAliasing = config::AntiAliasingMode::TAA,
                                              .taaSharpness = 0.F,
                                              .textureMipBias = 0.F});
    const auto timer = app::GpuFrameTimer::Create(*context.device, 4);
    ASSERT_TRUE(timer.IsOk()) << FormatError(timer.GetError());
    ASSERT_TRUE(timer.Unwrap());
    constexpr render::Extent2D extent{1920, 1080};
    const auto camera = Camera(true, extent);
    const auto view = LitView(camera, extent);
    std::vector<double> samples;
    for (int i = 0; i < 24; ++i) {
        const auto result = RenderAndReadViewport(
            *context.platform, *context.device, context.primaryPresentationTarget, *scene_->runtime,
            *scene_->lifecycle, camera, {}, {view}, nullptr, {}, nullptr, {}, {}, 0.F,
            timer.Unwrap().get());
        ASSERT_TRUE(result.IsOk()) << FormatError(result.GetError());
        if (i < 4)
            continue;
        const auto& latest = timer.Unwrap()->Latest();
        ASSERT_EQ(latest.status, app::GpuTimingStatus::Ready);
        const auto pass =
            std::ranges::find(latest.passes, "taa_resolve/taa.fixture", &app::GpuPassTiming::name);
        ASSERT_NE(pass, latest.passes.end());
        samples.push_back(pass->gpuNs / 1.0e6);
    }
    std::ranges::sort(samples);
    std::printf("[TAA timing 1080p] %s: P50=%.3f ms P95=%.3f ms\n", context.adapter->name.c_str(),
                .5 * (samples[9] + samples[10]), samples[18]);
}

TEST_F(ForwardTaaPerformance, CasAt1080p) {
    using namespace duct;
    const auto enabled = tests::rendering::detail::ReadEnvironmentVariable("DUCT_CAS_GPU_TIMING");
    ASSERT_TRUE(enabled.IsOk());
    if (!enabled.Unwrap())
        GTEST_SKIP() << "Set DUCT_CAS_GPU_TIMING for the 1080p timestamp fixture";
    ASSERT_TRUE(Prepare(255, false, {}, 0, true).IsOk());
    auto& context = setup_->context;
    ASSERT_TRUE(context.adapter.has_value());
    scene_->runtime->SetTemporalAntiAliasing({config::AntiAliasingMode::TAA, .30F, -.50F});
    const auto timer = app::GpuFrameTimer::Create(*context.device, 4);
    ASSERT_TRUE(timer.IsOk()) << FormatError(timer.GetError());
    ASSERT_TRUE(timer.Unwrap());
    constexpr render::Extent2D extent{1920, 1080};
    const auto camera = Camera(true, extent);
    const auto view = LitView(camera, extent);
    std::vector<double> samples;
    for (int i = 0; i < 24; ++i) {
        const auto result = RenderAndReadViewport(
            *context.platform, *context.device, context.primaryPresentationTarget, *scene_->runtime,
            *scene_->lifecycle, camera, {}, {view}, nullptr, {}, nullptr, {}, {}, 0.F,
            timer.Unwrap().get());
        ASSERT_TRUE(result.IsOk()) << FormatError(result.GetError());
        if (i < 4)
            continue;
        const auto& latest = timer.Unwrap()->Latest();
        ASSERT_EQ(latest.status, app::GpuTimingStatus::Ready);
        const auto pass =
            std::ranges::find(latest.passes, "cas_sharpen/taa.fixture", &app::GpuPassTiming::name);
        ASSERT_NE(pass, latest.passes.end());
        samples.push_back(pass->gpuNs / 1.0e6);
    }
    std::ranges::sort(samples);
    std::printf("[CAS timing 1080p] %s: P50=%.3f ms P95=%.3f ms\n", context.adapter->name.c_str(),
                .5 * (samples[9] + samples[10]), samples[18]);
}

TEST_F(ForwardGtao, FiveDepthMipsAndTiltedPlanesMatchTheirContracts) {
    using namespace duct;
    ASSERT_TRUE(Prepare(255, false, {}, 0, true).IsOk());
    const auto initialized = SetupReadback();
    ASSERT_TRUE(initialized.IsOk()) << FormatError(initialized.GetError());
    HideSeedMesh();
    Surface({0xa22b, 1}, "/gtao/plane.mesh", MakeQuadMesh(-4.0F, 4.0F, -4.0F, 4.0F));
    constexpr render::Extent2D extent{191, 135};
    constexpr std::uint32_t wp = 192, hp = 144;
    for (bool perspective : {false, true}) {
        SCOPED_TRACE(perspective);
        for (int sign : {-1, 1}) {
            const float yaw = static_cast<float>(sign) * 0.20943951F;
            const float pitch = static_cast<float>(sign) * 0.13962634F;
            auto camera = Camera(perspective, extent, {0, 0, 3},
                                 {std::sin(yaw), std::sin(pitch), 3.0F - std::cos(yaw)});
            if (perspective) {
                camera.projectionMatrix.m[2][0] = 0.08F;
                camera.projectionMatrix.m[2][1] = -0.06F;
            } else {
                camera.projectionMatrix.m[3][0] = 0.08F;
                camera.projectionMatrix.m[3][1] = -0.06F;
            }
            camera.viewProjectionMatrix = camera.projectionMatrix * camera.viewMatrix;
            const auto view = View(camera, extent);
            const auto ao = Read({view}, false, "SceneGTAO", 0, 1);
            ASSERT_TRUE(ao.IsOk()) << FormatError(ao.GetError());
            std::array<std::vector<unsigned>, 5> regions;
            for (std::uint32_t y = 0; y < extent.height; ++y) {
                for (std::uint32_t x = 0; x < extent.width; ++x) {
                    const auto p = ao.Unwrap().pixels[y * extent.width + x];
                    if ((p.normal >> 24U) == 0U)
                        continue;
                    const auto band =
                        x < 12 ? 1
                               : (x + 12 >= extent.width
                                      ? 2
                                      : (y < 12 ? 3 : (y + 12 >= extent.height ? 4 : 0)));
                    regions[band].push_back(Byte(p));
                }
            }
            for (std::size_t region = 0; region < regions.size(); ++region) {
                auto& values = regions[region];
                ASSERT_GT(values.size(), 100U);
                std::ranges::sort(values);
                double sum = 0;
                for (auto value : values)
                    sum += value;
                const double mean = sum / (255.0 * static_cast<double>(values.size()));
                const auto p01 = values[values.size() / 100];
                const double good = static_cast<double>(std::ranges::count_if(
                                        values, [](auto value) { return value >= 243U; })) /
                                    static_cast<double>(values.size());
                std::printf(
                    "[GTAO plane] persp=%d sign=%d ROI=%zu mean=%.7f p01=%u/255 good=%.7f\n",
                    perspective, sign, region, mean, p01, good);
                EXPECT_GE(mean, 0.98);
                EXPECT_GE(good, 0.99);
            }
            if (sign < 0)
                continue;
            const auto hardware = Read({view});
            ASSERT_TRUE(hardware.IsOk()) << FormatError(hardware.GetError());
            std::vector<double> reference(wp * hp);
            for (std::uint32_t y = 0; y < hp; ++y)
                for (std::uint32_t x = 0; x < wp; ++x) {
                    const auto d = hardware.Unwrap()
                                       .pixels[(std::min)(y, extent.height - 1) * extent.width +
                                               (std::min)(x, extent.width - 1)]
                                       .depth;
                    reference[y * wp + x] =
                        LinearDepth(std::bit_cast<float>(d), camera.projectionMatrix);
                }
            for (std::uint32_t mip = 0; mip < 5; ++mip) {
                const auto mipImage = Read({view}, false, "WorkingDepth", mip, 1);
                ASSERT_TRUE(mipImage.IsOk()) << FormatError(mipImage.GetError());
                const auto& actual = mipImage.Unwrap().pixels;
                ASSERT_EQ(actual.size(), reference.size());
                double maxError = 0, maxRatio = 0;
                for (std::size_t i = 0; i < reference.size(); ++i) {
                    const auto error =
                        std::abs(std::bit_cast<float>(actual[i].depth) - reference[i]);
                    maxError = (std::max)(maxError, error);
                    maxRatio = (std::max)(maxRatio, error / (std::max)(1e-5, 2e-6 * reference[i]));
                }
                std::printf("[GTAO MIP] persp=%d mip=%u max_error_m=%.9g tolerance_ratio=%.7g\n",
                            perspective, mip, maxError, maxRatio);
                EXPECT_LE(maxRatio, 1.0) << "mip " << mip;
                if (mip == 4)
                    break;
                const auto parentWidth = wp >> mip;
                const auto nextWidth = parentWidth / 2;
                std::vector<double> next(reference.size() / 4);
                for (std::size_t i = 0; i < next.size(); ++i) {
                    const auto top = (i / nextWidth) * 2 * parentWidth + (i % nextWidth) * 2;
                    const std::array values{reference[top], reference[top + 1],
                                            reference[top + parentWidth],
                                            reference[top + parentWidth + 1]};
                    const double max = *std::ranges::max_element(values);
                    double sum = 0, weight = 0;
                    for (const auto z : values) {
                        const auto wi =
                            std::clamp((0.3375 - (max - z)) / (0.615 * 0.3375), 0.0, 1.0);
                        sum += z * wi;
                        weight += wi;
                    }
                    next[i] = sum / weight;
                }
                reference = std::move(next);
            }
        }
    }
}

TEST_F(ForwardGtao, PerpendicularCornersKeepFourWayContactOcclusionAndRecoverAtRadius) {
    using namespace duct;
    ASSERT_TRUE(Prepare(242, true, {0.05F, 0.03F, 0.01F}, 0x4248, true).IsOk());
    const auto initialized = SetupReadback();
    ASSERT_TRUE(initialized.IsOk()) << FormatError(initialized.GetError());
    HideSeedMesh();
    Surface({0xa22b, 2}, "/gtao/receiver.mesh", MakeQuadMesh(0, 3, -3, 3));
    Surface({0xa22b, 3}, "/gtao/wall.mesh", MakeQuadMesh(-0.9F, 0, -3, 3),
            {.rotation = math::TryFromToRotation({0, 0, 1}, {1, 0, 0}).Unwrap()});
    constexpr render::Extent2D extent{256, 256};
    const float3 eye{1.2F, 0, 3};
    const float3 right = math::Normalize(float3{3, 0, -1.2F});
    const std::array<float3, 4> ups{float3{0, 1, 0}, right, float3{0, -1, 0}, -right};
    std::array<double, 4> corners{};
    for (std::size_t roll = 0; roll < ups.size(); ++roll) {
        SCOPED_TRACE(roll);
        const auto camera = Camera(false, extent, eye, {}, ups[roll]);
        auto view = View(camera, extent);
        // Hold sampling phase and history fixed while comparing exposure and camera roll.
        view.exposureContext.cameraCut = true;
        const auto result = Read({view}, false, "SceneGTAO", 0, 1);
        ASSERT_TRUE(result.IsOk()) << FormatError(result.GetError());
        const auto worldFromView = camera.viewMatrix.TryInverse().Unwrap();
        const auto ray = worldFromView * float4{0, 0, -1, 0};
        struct Bin {
            double sum{};
            std::size_t count{};
        };
        std::array<Bin, 11> bins{};
        Bin contact;
        for (std::uint32_t y = 0; y < extent.height; ++y) {
            for (std::uint32_t x = 0; x < extent.width; ++x) {
                const auto p = result.Unwrap().pixels[y * extent.width + x];
                if ((p.normal >> 24U) == 0U)
                    continue;
                const float dx = (static_cast<float>(x) + 0.5F) / 128.0F - 1.0F;
                const float dy = (static_cast<float>(y) + 0.5F) / 128.0F - 1.0F;
                const auto from = worldFromView * float4{dx * 1.2F, -dy * 1.2F, 0, 1};
                const auto point = from + ray * (-from.z / ray.z);
                if (std::abs(point.y) > 0.7F || point.x < 0.05F || point.x >= 0.60F)
                    continue;
                const auto ao = static_cast<double>(Byte(p)) / 255.0;
                auto& bin = bins[static_cast<std::size_t>((point.x - 0.05F) / 0.05F)];
                bin.sum += ao;
                ++bin.count;
                if (point.x <= 0.12F) {
                    contact.sum += ao;
                    ++contact.count;
                }
            }
        }
        ASSERT_GT(contact.count, 50U);
        corners[roll] = contact.sum / static_cast<double>(contact.count);
        EXPECT_LE(corners[roll], 0.85);
        std::printf("[GTAO corner] roll=%zu near=%.6f bins:", roll * 90, corners[roll]);
        double previous = 0;
        for (std::size_t i = 0; i < bins.size(); ++i) {
            ASSERT_GT(bins[i].count, 30U);
            const auto mean = bins[i].sum / static_cast<double>(bins[i].count);
            std::printf(" %.6f", mean);
            EXPECT_GE(mean + 2.0 / 255.0, previous) << i;
            if (i >= 9)
                EXPECT_GE(mean, 0.98) << i;
            previous = mean;
        }
        std::printf("\n");
        if (roll == 0) {
            const auto& data = result.Unwrap();
            unsigned maxDifference = 0;
            for (std::uint32_t y = 0; y < extent.height; ++y)
                for (std::uint32_t x = 0; x < extent.width; ++x) {
                    const auto p = data.pixels[y * extent.width + x];
                    if ((p.normal >> 24U) == 0U)
                        continue;
                    const auto pixel = ReadPixel(data.viewport, x, y);
                    EXPECT_EQ(pixel.r, pixel.g);
                    EXPECT_EQ(pixel.g, pixel.b);
                    const unsigned expected = (std::min)(242U, Byte(p));
                    maxDifference =
                        (std::max)(maxDifference,
                                   static_cast<unsigned>(std::abs(static_cast<int>(pixel.r) -
                                                                  static_cast<int>(expected))));
                }
            EXPECT_LE(maxDifference, 1U);
            const auto baseline = data.viewport.pixels;
            for (const auto ev : {-8.0F, 8.0F}) {
                Environment().compensationEV = ev;
                const auto compensated = Read({view}, false, "SceneGTAO", 0, 1);
                ASSERT_TRUE(compensated.IsOk()) << FormatError(compensated.GetError());
                EXPECT_EQ(compensated.Unwrap().viewport.pixels, baseline);
            }
            Environment().aoEnabled = false;
            const auto disabled = Read({view}, false, {}, 0, 0);
            ASSERT_TRUE(disabled.IsOk()) << FormatError(disabled.GetError());
            EXPECT_NE(disabled.Unwrap().viewport.pixels, baseline);
            Environment().aoEnabled = true;
            Environment().compensationEV = 0;
        }
    }
    const auto [dark, bright] = std::ranges::minmax_element(corners);
    std::printf("[GTAO corner] max_four_way_delta=%.7f\n", *bright - *dark);
    EXPECT_LE(*bright - *dark, 0.04);
}

TEST_F(ForwardGtao, ContactShadowNoiseDoesNotRepeatOrCollapseIntoStripes) {
    using namespace duct;
    ASSERT_TRUE(Prepare(255, false, {}, 0, true).IsOk());
    const auto initialized = SetupReadback();
    ASSERT_TRUE(initialized.IsOk()) << FormatError(initialized.GetError());
    HideSeedMesh();
    Surface({0xa22b, 2}, "/gtao/receiver.mesh", MakeQuadMesh(0, 3, -3, 3));
    Surface({0xa22b, 3}, "/gtao/wall.mesh", MakeQuadMesh(-0.9F, 0, -3, 3),
            {.rotation = math::TryFromToRotation({0, 0, 1}, {1, 0, 0}).Unwrap()});
    // The middle of the vertical corner is invariant along Y. Keep the ROI away
    // from the corner's geometry edge and large enough for nine 64x64 screen tiles.
    constexpr render::Extent2D extent{1024, 1024};
    auto camera = Camera(false, extent, {1.2F, 0, 3}, {0.144F, 0, 0});
    camera.projectionMatrix = float4x4::Ortho(-0.42F, 0.42F, -0.42F, 0.42F, 0.1F, 100.0F);
    camera.viewProjectionMatrix = camera.projectionMatrix * camera.viewMatrix;
    const auto view = View(camera, extent);
    const auto evidence = tests::rendering::detail::CurrentGpuGateEvidenceRoot();
    ASSERT_TRUE(evidence.IsOk()) << FormatError(evidence.GetError());
    constexpr int side = 192, origin = 384, lag = 64;
    for (const auto* texture : {"WorkingAOTerm", "SceneGTAO"}) {
        SCOPED_TRACE(texture);
        const auto image = Read({view}, false, texture, 0, 1);
        ASSERT_TRUE(image.IsOk()) << FormatError(image.GetError());
        const auto at = [&](int x, int y) -> Pixel {
            return image.Unwrap().pixels[static_cast<std::size_t>(origin + y) * extent.width +
                                         static_cast<std::size_t>(origin + x)];
        };
        std::vector<std::uint8_t> bytes(side * side);
        std::vector<double> high(side * side);
        double sum = 0, squares = 0, residualSquares = 0;
        for (int y = 0; y < side; ++y) {
            for (int x = 0; x < side; ++x) {
                const auto i = y * side + x;
                const auto pixel = at(x, y);
                ASSERT_EQ(pixel.normal >> 24, 255U);
                bytes[i] = static_cast<std::uint8_t>(Byte(pixel));
                const double v = bytes[i] / 255.0;
                sum += v;
                squares += v * v;
                int weighted = 0;
                for (int dy = -1; dy <= 1; ++dy)
                    for (int dx = -1; dx <= 1; ++dx)
                        weighted += (2 - std::abs(dx)) * (2 - std::abs(dy)) *
                                    static_cast<int>(Byte(at(x + dx, y + dy)));
                high[i] = v - weighted / (16.0 * 255.0);
                residualSquares += high[i] * high[i];
            }
        }
        if (evidence.Unwrap()) {
            const auto saved = tests::rendering::detail::WriteEvidenceBytes(
                *evidence.Unwrap(), std::string(texture) + ".r8", std::as_bytes(std::span{bytes}));
            ASSERT_TRUE(saved.IsOk()) << FormatError(saved.GetError());
        }
        const double mean = sum / (side * side);
        const double sigma = std::sqrt((std::max)(0.0, squares / (side * side) - mean * mean));
        EXPECT_LT(mean, 0.99); // A white or uncovered ROI cannot prove spatial uniformity.

        std::array<double, 4> horizontal{}, vertical{};
        for (int y = 0; y + 1 < side; ++y) {
            for (int x = 0; x + 1 < side; ++x) {
                if (x % 32 == 31 || y % 32 == 31)
                    continue; // Compare derivatives only within each 32x32 noise quadrant.
                const auto quadrant = (x / 32 % 2) + 2 * (y / 32 % 2);
                const auto i = y * side + x;
                horizontal[quadrant] += std::abs(high[i + 1] - high[i]);
                vertical[quadrant] += std::abs(high[i + side] - high[i]);
            }
        }
        const auto correlation = [&](int dx, int dy) {
            double a = 0, b = 0, aa = 0, bb = 0, ab = 0;
            const double count = (side - dx) * (side - dy);
            for (int y = 0; y < side - dy; ++y)
                for (int x = 0; x < side - dx; ++x) {
                    const auto u = high[y * side + x];
                    const auto v = high[(y + dy) * side + x + dx];
                    a += u;
                    b += v;
                    aa += u * u;
                    bb += v * v;
                    ab += u * v;
                }
            return (ab - a * b / count) / std::sqrt((aa - a * a / count) * (bb - b * b / count));
        };
        const double corrX = correlation(lag, 0), corrY = correlation(0, lag);
        std::printf("[GTAO uniformity] %s mean=%.6f sigma=%.6f high_rms=%.6f "
                    "lag64_xy=%+.6f,%+.6f vdiff/hdiff=%.6f,%.6f,%.6f,%.6f\n",
                    texture, mean, sigma, std::sqrt(residualSquares / (side * side)), corrX, corrY,
                    vertical[0] / horizontal[0], vertical[1] / horizontal[1],
                    vertical[2] / horizontal[2], vertical[3] / horizontal[3]);
        for (std::size_t q = 0; q < horizontal.size(); ++q) {
            EXPECT_GT(horizontal[q], 0.0) << q;
            EXPECT_GE(vertical[q], 0.45 * horizontal[q]) << q;
            EXPECT_LE(vertical[q], 2.2 * horizontal[q]) << q;
        }
        EXPECT_LT(std::abs(corrX), 0.15);
        EXPECT_LT(std::abs(corrY), 0.15);
    }
}

TEST_F(ForwardGtao, ThinSilhouetteDoesNotDarkenTheSeparatedWallOrBackground) {
    using namespace duct;
    ASSERT_TRUE(Prepare(255, false, {}, 0, true).IsOk());
    const auto initialized = SetupReadback();
    ASSERT_TRUE(initialized.IsOk()) << FormatError(initialized.GetError());
    HideSeedMesh();
    Surface({0xa22b, 4}, "/gtao/background.mesh", MakeQuadMesh(-0.9F, 0.9F, -0.9F, 0.9F));
    const auto front = Surface({0xa22b, 5}, "/gtao/thin-front.mesh",
                               MakeQuadMesh(-0.04F, 0.04F, -0.55F, 0.55F), {.position = {0, 0, 1}});
    const auto back =
        Surface({0xa22b, 6}, "/gtao/thin-back.mesh", MakeQuadMesh(-0.04F, 0.04F, -0.55F, 0.55F),
                {.position = {0, 0, 0.999F}});
    constexpr render::Extent2D extent{191, 165};
    auto view = View(Camera(false, extent), extent);
    const auto withSlab = Read({view}, false, "SceneGTAO", 0, 1);
    ASSERT_TRUE(withSlab.IsOk()) << FormatError(withSlab.GetError());
    auto withDepth = Read({view});
    ASSERT_TRUE(withDepth.IsOk()) << FormatError(withDepth.GetError());
    scene_->world.TryGetComponent<scene::MeshRenderer>(front)->visible = false;
    scene_->world.TryGetComponent<scene::MeshRenderer>(back)->visible = false;
    const auto withoutSlab = Read({view}, false, "SceneGTAO", 0, 1);
    ASSERT_TRUE(withoutSlab.IsOk()) << FormatError(withoutSlab.GetError());
    unsigned maxDarkening = 0;
    std::size_t slab = 0, wall = 0, background = 0, wrongClear = 0;
    for (std::size_t i = 0; i < withSlab.Unwrap().pixels.size(); ++i) {
        const auto pixel = withSlab.Unwrap().pixels[i];
        if ((pixel.normal >> 24U) == 0U) {
            ++background;
            wrongClear += Byte(pixel) != 255U;
        } else if (std::bit_cast<float>(withDepth.Unwrap().pixels[i].depth) > 0.024F) {
            ++wall;
            const auto clean = Byte(withoutSlab.Unwrap().pixels[i]);
            maxDarkening = (std::max)(maxDarkening, clean - (std::min)(clean, Byte(pixel)));
        } else {
            ++slab;
        }
    }
    std::printf(
        "[GTAO thin] max_darkening=%u/255 wall=%zu slab=%zu background=%zu wrong_clear=%zu\n",
        maxDarkening, wall, slab, background, wrongClear);
    EXPECT_GT(slab, 100U);
    EXPECT_GT(wall, 1000U);
    EXPECT_GT(background, 100U);
    EXPECT_EQ(wrongClear, 0U);
    EXPECT_LE(maxDarkening, 2U);
}

TEST_F(ForwardGtao, LinearSceneColorAppliesOcclusionToIndirectLightOnly) {
    using namespace duct;
    constexpr std::array albedo{0.8F, 0.2F, 0.05F};
    constexpr std::array emissive{0.05F, 0.03F, 0.01F};
    constexpr float roughness = 0.6F;
    ASSERT_TRUE(Prepare(242, true, {emissive[0], emissive[1], emissive[2]}, 0x3c00, true,
                        {albedo[0], albedo[1], albedo[2]}, roughness, true)
                    .IsOk());
    const auto initialized = SetupReadback();
    ASSERT_TRUE(initialized.IsOk()) << FormatError(initialized.GetError());
    HideSeedMesh();
    Surface({0xa22b, 2}, "/gtao/receiver.mesh", MakeQuadMesh(0, 3, -3, 3));
    Surface({0xa22b, 3}, "/gtao/wall.mesh", MakeQuadMesh(-0.9F, 0, -3, 3),
            {.rotation = math::TryFromToRotation({0, 0, 1}, {1, 0, 0}).Unwrap()});
    constexpr render::Extent2D extent{256, 256};
    const float3 eye{1.2F, 0, 3};
    const auto camera = Camera(false, extent, eye);
    auto view = View(camera, extent);
    // The analytic response and pixel readback must use the same AO sample.
    view.exposureContext.cameraCut = true;
    const auto ao = Read({view}, false, "SceneGTAO", 0, 1);
    ASSERT_TRUE(ao.IsOk()) << FormatError(ao.GetError());
    view.indirectLightingView = render::IndirectLightingView::IndirectOnly;
    const auto indirect = Read({view}, false, "SceneColor", 0, 1);
    ASSERT_TRUE(indirect.IsOk()) << FormatError(indirect.GetError());
    view.indirectLightingView = render::IndirectLightingView::IndirectOff;
    const auto direct = Read({view}, false, "SceneColor", 0, 1);
    ASSERT_TRUE(direct.IsOk()) << FormatError(direct.GetError());
    Environment().aoEnabled = false;
    const auto directOff = Read({view}, false, "SceneColor", 0, 0);
    ASSERT_TRUE(directOff.IsOk()) << FormatError(directOff.GetError());
    view.indirectLightingView = render::IndirectLightingView::IndirectOnly;
    const auto indirectOff = Read({view}, false, "SceneColor", 0, 0);
    ASSERT_TRUE(indirectOff.IsOk()) << FormatError(indirectOff.GetError());

    const auto worldFromView = camera.viewMatrix.TryInverse().Unwrap();
    const auto ray = worldFromView * float4{0, 0, -1, 0};
    constexpr double materialAo = 242.0 / 255.0;
    std::size_t contacts = 0;
    double maxIndirectError = 0, maxBaselineError = 0, maxDirectError = 0;
    float maxDirectAboveEmissive = 0;
    for (std::uint32_t y = 0; y < extent.height; ++y) {
        for (std::uint32_t x = 0; x < extent.width; ++x) {
            const auto i = y * extent.width + x;
            const auto sample = ao.Unwrap().pixels[i];
            if ((sample.normal >> 24) == 0U || Byte(sample) > 216U)
                continue;
            const float dx = (static_cast<float>(x) + 0.5F) / 128.0F - 1.0F;
            const float dy = (static_cast<float>(y) + 0.5F) / 128.0F - 1.0F;
            const auto from = worldFromView * float4{dx * 1.2F, -dy * 1.2F, 0, 1};
            const auto p = from + ray * (-from.z / ray.z);
            if (p.x < 0.05F || p.x > 0.12F || std::abs(p.y) > 0.7F)
                continue; // Only the +Z receiver, not the wall.
            ++contacts;
            const double v = Byte(sample) / 255.0;
            const double ndv = math::Normalize(eye - float3{p.x, p.y, p.z}).z;
            const double f = 0.04 + (1.0 - roughness - 0.04) * std::pow(1.0 - ndv, 5.0);
            // Unit prefilter radiance and LUT (0, 1) make the specular term exactly 1.
            const double specAo = std::clamp(
                std::pow(ndv + v, std::exp2(-16.0 * roughness * roughness - 1)) - 1.0 + v, 0.0,
                1.0);
            const auto color = indirect.Unwrap().pixels[i].Color();
            const auto noAo = indirectOff.Unwrap().pixels[i].Color();
            const auto directColor = direct.Unwrap().pixels[i].Color();
            const auto directOffColor = directOff.Unwrap().pixels[i].Color();
            for (std::size_t c = 0; c < albedo.size(); ++c) {
                const double rho = albedo[c];
                const double diffuse = (1.0 - f) * rho / 3.14159265358979323846;
                const double bounce = std::clamp(
                    (std::max)(v, v * (0.6903 + 2.7552 * rho +
                                       v * (0.6417 - 4.7951 * rho + v * (2.0404 * rho - 0.3324)))),
                    0.0, 1.0);
                maxIndirectError =
                    (std::max)(maxIndirectError,
                               std::abs(color[c] - (diffuse * bounce + specAo + emissive[c])));
                maxBaselineError =
                    (std::max)(maxBaselineError,
                               std::abs(noAo[c] - ((diffuse + 1.0) * materialAo + emissive[c])));
                maxDirectError =
                    (std::max)(maxDirectError,
                               std::abs(static_cast<double>(directColor[c]) - directOffColor[c]));
                maxDirectAboveEmissive =
                    (std::max)(maxDirectAboveEmissive, directColor[c] - emissive[c]);
            }
        }
    }
    EXPECT_GT(contacts, 100U);
    EXPECT_GT(maxDirectAboveEmissive, 0.05F);
    EXPECT_LE(maxIndirectError, 0.001);
    EXPECT_LE(maxBaselineError, 0.001);
    EXPECT_EQ(maxDirectError, 0.0);
    std::printf("[GTAO HDR] samples=%zu indirect_error=%.9g baseline_error=%.9g "
                "direct_emissive_delta=%.9g\n",
                contacts, maxIndirectError, maxBaselineError, maxDirectError);
}

TEST_F(ForwardGtao, FrameSlotsSurviveResizesAbortsAndViewModeChanges) {
    using namespace duct;
    ASSERT_TRUE(Prepare(255, false, {}, 0, true).IsOk());
    const auto initialized = SetupReadback();
    ASSERT_TRUE(initialized.IsOk()) << FormatError(initialized.GetError());
    HideSeedMesh();
    auto view = View(Camera(false, {1920, 1080}), {1920, 1080});
    for (const auto extent : {render::Extent2D{1920, 1080}, {1919, 1079}, {1, 1}}) {
        view.extent = extent;
        const auto full = Read({view}, false, "SceneGTAO", 0, 1);
        ASSERT_TRUE(full.IsOk()) << FormatError(full.GetError());
        const auto mismatches =
            std::ranges::count_if(full.Unwrap().pixels, [](Pixel p) { return Byte(p) != 255U; });
        std::printf("[GTAO extent] %ux%u background mismatches=%lld\n", extent.width, extent.height,
                    static_cast<long long>(mismatches));
        EXPECT_EQ(mismatches, 0);
    }
    view.extent = {113, 97};
    auto second = view;
    second.outputId = {"gtao.second"};
    second.extent = {67, 55};
    second.enableDepthNormalPrepass = false;
    const auto baseline = Read({view, second}, false, "SceneGTAO", 0, 1);
    ASSERT_TRUE(baseline.IsOk()) << FormatError(baseline.GetError());
    const auto aborted = Read({view, second}, true, "SceneGTAO", 0, 1);
    ASSERT_TRUE(aborted.IsErr());
    EXPECT_EQ(aborted.GetError().Code(), ErrorCode::OperationCancelled);
    const auto recovered = Read({view, second}, false, "SceneGTAO", 0, 1);
    ASSERT_TRUE(recovered.IsOk()) << FormatError(recovered.GetError());
    EXPECT_EQ(recovered.Unwrap().pixels, baseline.Unwrap().pixels);
    Environment().aoIntensity = 0;
    const auto zero = Read({view}, false, {}, 0, 0);
    ASSERT_TRUE(zero.IsOk()) << FormatError(zero.GetError());
    Environment().aoIntensity = 1;
    for (int mode = 0; mode < 4; ++mode) {
        auto isolated = view;
        if (mode == 0)
            isolated.shading = render_runtime::ViewWireframeShading{};
        if (mode == 1)
            isolated.captureIrradiance = true;
        if (mode == 2)
            isolated.captureReflectionRadiance = true;
        if (mode == 3)
            isolated.enableDepthNormalPrepass = false; // Material preview / thumbnail request.
        const auto skipped = Read({isolated}, false, {}, 0, 0);
        ASSERT_TRUE(skipped.IsOk()) << FormatError(skipped.GetError());
    }
    auto invalid = Camera(false, view.extent);
    invalid.projectionMatrix.m[0][1] = 0.1F;
    invalid.viewProjectionMatrix = invalid.projectionMatrix * invalid.viewMatrix;
    view.camera = render_runtime::ViewExternalCamera{invalid};
    const auto bad = Read({view});
    ASSERT_TRUE(bad.IsErr());
    EXPECT_EQ(bad.GetError().Code(), ErrorCode::InvalidData);
    EXPECT_NE(bad.GetError().Message().find(view.outputId.value), std::string_view::npos);
    std::printf("[GTAO isolation] excluded modes: 0 compute passes, 0 AO textures per view\n");
}

class ForwardAutoExposure : public ForwardIndirectLighting {
  protected:
    struct MeteredFrame {
        std::vector<std::array<std::uint32_t, 1027>> words;
        ViewportReadback display;
        std::size_t reductions = 0;
        auto EV(std::size_t view = 0) const -> float {
            return std::bit_cast<float>(words[view][1024]);
        }
        auto Exposure(std::size_t view = 0) const -> float {
            return std::bit_cast<float>(words[view][1025]);
        }
    };

    void SetUp() override {
        ForwardIndirectLighting::SetUp();
        if (HasFatalFailure() || IsSkipped())
            return;
        ASSERT_TRUE(Prepare(255, false, {}, 0).IsOk());
        scene_->world.ForEachEntityWith<duct::scene::EnvironmentComponent>(
            [&](duct::ecs::EntityHandle, auto& value) { exposure_ = &value; });
        ASSERT_NE(exposure_, nullptr);
        exposure_->exposureMode = duct::scene::ExposureMode::Auto;
        scene_->world.ForEachEntityWith<duct::scene::MeshRenderer>(
            [](duct::ecs::EntityHandle, auto& mesh) { mesh.visible = false; });
    }

    auto SetGray(float value, duct::scene::EnvironmentComponent& environment)
        -> duct::Result<void> {
        using namespace duct;
        resource::EnvironmentResourceDesc desc;
        desc.envCubemapSize = desc.irradianceSize = desc.prefilterSize = 1;
        desc.envCubemapMipLevels = desc.prefilterMipLevels = 1;
        const auto gray = math::FloatToHalfBits(value);
        for (int face = 0; face < 6; ++face) {
            for (const std::uint16_t word : {gray, gray, gray, std::uint16_t{0x3c00}}) {
                desc.envCubemapPixels.push_back(static_cast<std::byte>(word));
                desc.envCubemapPixels.push_back(static_cast<std::byte>(word >> 8));
            }
        }
        desc.prefilterPixels.resize(48);
        desc.irradiancePixels.resize(48);
        DUCT_TRY_ASSIGN(auto cpu, resource::CreateEnvironmentResource(std::move(desc)));
        const AssetId id{0xe005, ++environmentCount_};
        const auto path = "/auto_exposure/gray_" + std::to_string(environmentCount_);
        DUCT_TRY(scene_->assets.RegisterAsset(
            id, path, resource::Traits<resource::EnvironmentResource>::GetTypeHash()));
        DUCT_TRY_ASSIGN([[maybe_unused]] auto registered,
                        scene_->resources.RegisterLoaded(path, std::move(cpu)));
        environment.environment = {.assetId = id};
        return Result<void>::Ok();
    }

    auto View(duct::render::Extent2D extent = {128, 128}) -> duct::render_runtime::ViewRequest {
        return {.outputId = {"exposure.main"},
                .camera =
                    duct::render_runtime::ViewExternalCamera{MakeExternalCameraView().Unwrap()},
                .extent = extent,
                .enableDepthNormalPrepass = true};
    }

    auto Meter(std::vector<duct::render_runtime::ViewRequest> views, float dt = 0.0F,
               bool abort = false,
               const std::function<duct::Result<void>(duct::frame_graph::Graph&)>& raw = {},
               std::string_view firstMeteredOutput = {}) -> duct::Result<MeteredFrame> {
        using namespace duct;
        auto& context = setup_->context;
        auto& device = *context.device;
        auto& runtime = *scene_->runtime;
        std::vector<render::OutputId> outputs;
        for (const auto& view : views)
            outputs.push_back(view.outputId);
        if (!firstMeteredOutput.empty())
            outputs.front().value = firstMeteredOutput;
        const auto totalBytes = postprocess::kExposureBufferBytes * outputs.size();
        DUCT_TRY_ASSIGN(auto staging,
                        device.CreateBuffer({.size = totalBytes,
                                             .usage = rhi::BufferUsage::TransferDst,
                                             .memoryUsage = rhi::MemoryUsage::GpuToCpu,
                                             .debugName = "auto_exposure_readback"}));
        MeteredFrame result;
        result.words.resize(outputs.size());
        std::vector<bool> copied(outputs.size());
        const auto read = [&](frame_graph::Graph& graph) -> Result<void> {
            auto& builder = graph.GetBuilder();
            if (raw)
                DUCT_TRY(raw(graph));
            for (const auto& pass : builder.GetDeclarations())
                result.reductions += pass.name.starts_with("exposure_reduce/");
            if (abort)
                return Result<void>::Err(ErrorCode::OperationCancelled, "Discard exposure frame",
                                         ErrorSubsystem::Rendering);
            const auto destination = builder.ImportBuffer(
                "exposure readback", staging,
                {.sizeBytes = totalBytes,
                 .usage = rhi::BufferUsage::TransferDst,
                 .memoryUsage = rhi::MemoryUsage::GpuToCpu,
                 .initialState = rhi::ResourceState::CopyDst,
                 .importedOwnership = frame_graph::ImportedResourceOwnership::ExternalOwner,
                 .lifetime = frame_graph::FrameResourceLifetime::ImportedPersistent});
            for (std::size_t i = 0; i < outputs.size(); ++i) {
                const auto& declarations = builder.GetResourceDeclarations();
                const auto record =
                    std::ranges::find(declarations, "exposure/" + outputs[i].value,
                                      &frame_graph::Builder::ResourceDeclaration::name);
                if (record == declarations.end())
                    continue;
                copied[i] = true;
                const auto source = record->handle;
                DUCT_TRY(builder.BeginPass(
                    "read exposure/" + outputs[i].value, frame_graph::PassType::Copy,
                    [source, destination, i](frame_graph::ExecuteContext& execute) -> Result<void> {
                        DUCT_TRY_ASSIGN(
                            auto buffer,
                            execute.ResolveBuffer(source, frame_graph::FrameAccessIntent::Read));
                        DUCT_TRY_ASSIGN(auto readback,
                                        execute.ResolveBuffer(
                                            destination, frame_graph::FrameAccessIntent::Write));
                        return execute.commandList.CopyBufferRegion(
                            buffer, 0, readback, i * postprocess::kExposureBufferBytes,
                            postprocess::kExposureBufferBytes);
                    },
                    {.hasSideEffects = true}));
                DUCT_TRY(builder.Read(source, rhi::ResourceState::CopySrc,
                                      frame_graph::FrameAccessStage::Transfer,
                                      frame_graph::FrameQueueIntent::Graphics));
                DUCT_TRY(builder.Write(destination, rhi::ResourceState::CopyDst,
                                       frame_graph::FrameAccessStage::Transfer,
                                       frame_graph::FrameQueueIntent::Graphics));
            }
            return Result<void>::Ok();
        };
        auto frame =
            RenderAndReadViewport(*context.platform, device, context.primaryPresentationTarget,
                                  runtime, *scene_->lifecycle, MakeExternalCameraView().Unwrap(),
                                  {}, std::move(views), nullptr, {}, nullptr, {}, read, dt);
        auto captured = [&]() -> Result<MeteredFrame> {
            DUCT_TRY_ASSIGN(result.display, std::move(frame));
            for (std::size_t i = 0; i < outputs.size(); ++i) {
                if (copied[i])
                    DUCT_TRY(device.ReadBuffer(staging, i * postprocess::kExposureBufferBytes,
                                               std::as_writable_bytes(std::span{result.words[i]})));
            }
            return Result<MeteredFrame>::Ok(std::move(result));
        }();
        device.DestroyBuffer(staging);
        return captured;
    }

    auto Raw(std::span<const std::uint16_t> pixels, duct::render::Extent2D extent,
             std::span<const std::uint32_t> seed = {}, std::uint32_t low = 500,
             std::uint32_t high = 9000) -> duct::Result<MeteredFrame> {
        using namespace duct;
        auto& gpu = *setup_->context.gpuRuntime;
        auto& device = gpu.GetDevice();
        postprocess::ExposurePasses passes;
        rhi::TextureHandle source{};
        rhi::BufferHandle buffer{};
        rhi::BindGroupHandle storage{}, histogram{};
        constexpr auto usage = postprocess::kExposureBufferUsage | rhi::BufferUsage::TransferDst;
        constexpr auto textureUsage = rhi::TextureUsage::Sampled | rhi::TextureUsage::TransferDst;
        auto result = [&]() -> Result<MeteredFrame> {
            DUCT_TRY_ASSIGN(auto shaders,
                            shader::Library::LoadFromPackageRoot(DUCT_SHADER_PACKAGE_ROOT));
            DUCT_TRY(passes.Prepare(gpu, shaders));
            DUCT_TRY_ASSIGN(buffer, gpu.CreateBuffer({.size = postprocess::kExposureBufferBytes,
                                                      .usage = usage}));
            DUCT_TRY_ASSIGN(storage, passes.Allocate(gpu, false));
            DUCT_TRY(passes.Bind(gpu, storage, buffer));
            if (seed.empty()) {
                DUCT_TRY_ASSIGN(source,
                                gpu.CreateTexture({.width = extent.width,
                                                   .height = extent.height,
                                                   .format = rhi::Format::R16G16B16A16_SFloat,
                                                   .usage = textureUsage}));
                DUCT_TRY_ASSIGN(auto uploaded,
                                gpu.UploadTexture2D({.dst = source,
                                                     .width = extent.width,
                                                     .height = extent.height,
                                                     .format = rhi::Format::R16G16B16A16_SFloat,
                                                     .data = std::as_bytes(pixels)}));
                DUCT_TRY(gpu.ConsumeUpload(uploaded));
                DUCT_TRY_ASSIGN(histogram, passes.Allocate(gpu, true));
                DUCT_TRY(passes.Bind(gpu, histogram, buffer, source));
            } else {
                DUCT_TRY_ASSIGN(auto uploaded,
                                gpu.UploadBuffer({.dst = buffer, .data = std::as_bytes(seed)}));
                DUCT_TRY(gpu.ConsumeUpload(uploaded));
            }
            exposure_->exposureMode = scene::ExposureMode::Manual;
            return Meter({View()}, 0.0F, false, [&](frame_graph::Graph& rawGraph) -> Result<void> {
                auto& builder = rawGraph.GetBuilder();
                const auto history = builder.ImportBuffer(
                    "exposure/exposure.main", buffer,
                    {.sizeBytes = postprocess::kExposureBufferBytes,
                     .usage = usage,
                     .initialState = rhi::ResourceState::Common,
                     .importedOwnership = frame_graph::ImportedResourceOwnership::ExternalOwner,
                     .lifetime = frame_graph::FrameResourceLifetime::ImportedPersistent});
                const postprocess::ExposureReduction params{-16, 24, 0, 0, 3, 1, low, high};
                if (!seed.empty())
                    return passes.AppendReduce(builder, "raw", history, storage, params);
                const auto image = builder.ImportTexture(
                    "meter input", source,
                    {.width = extent.width,
                     .height = extent.height,
                     .usage = textureUsage,
                     .format = rhi::Format::R16G16B16A16_SFloat,
                     .initialState = rhi::ResourceState::ShaderRead,
                     .importedOwnership = frame_graph::ImportedResourceOwnership::ExternalOwner,
                     .lifetime = frame_graph::FrameResourceLifetime::ImportedPersistent,
                     .outputKind = frame_graph::FrameOutputKind::Offscreen,
                     .outputPolicy = frame_graph::FrameOutputPolicy::SameFrame});
                return passes.Append(builder, "raw", image, history, extent, storage, histogram,
                                     false, true, params);
            });
        }();
        DUCT_TRY_ASSIGN(auto token, device.IssueCompletedRetirementToken(
                                        rhi::GpuQueueClass::Graphics, "exposure raw fixture"));
        for (auto group : {histogram, storage})
            if (group.IsValid())
                DUCT_TRY(gpu.RetireBindGroup(group, token));
        if (source.IsValid())
            DUCT_TRY(gpu.RetireTexture(source, token));
        if (buffer.IsValid())
            DUCT_TRY(gpu.RetireBuffer(buffer, token));
        DUCT_TRY(passes.Destroy(gpu, token));
        gpu.CollectRetired();
        return result;
    }

    duct::scene::EnvironmentComponent* exposure_ = nullptr;
    std::uint64_t environmentCount_ = 0;
};

class ForwardBloom : public ForwardAutoExposure {
  protected:
    void SetUp() override {
        ForwardAutoExposure::SetUp();
        if (HasFatalFailure() || IsSkipped())
            return;
        ASSERT_TRUE(setup_->context.adapter.has_value());
        ASSERT_NE(setup_->context.adapter->type, duct::rhi::AdapterType::Software);
        std::printf("[Bloom adapter] %s\n", setup_->context.adapter->name.c_str());
        exposure_->exposureMode = duct::scene::ExposureMode::Manual;
        exposure_->aoEnabled = false;
    }

    // Place texel centers at pixel centers through the fixture's [-1, 1] orthographic view.
    // Nearest filtering keeps a pulse or a non-finite texel local until Bloom consumes SceneColor.
    auto SetPattern(duct::render::Extent2D extent, std::span<const std::uint16_t> pixels)
        -> duct::Result<void> {
        using namespace duct;
        constexpr AssetId meshId{0xb100, 1};
        if (pattern_.IsNull()) {
            RegisterMesh(scene_->resources, scene_->assets, meshId, "/bloom/pattern.mesh",
                         MakeQuadMesh(-1, 1, -1, 1));
            DUCT_TRY_ASSIGN(pattern_, scene_->scene.CreateEntity());
            DUCT_TRY_ASSIGN(auto renderer,
                            scene_->world.AddComponent<scene::MeshRenderer>(pattern_));
            renderer.get().meshRef.assetId = meshId;
            renderer.get().materials.resize(1);
        }
        const auto generation = ++patternGeneration_;
        const auto name = "/bloom/pattern" + std::to_string(generation);
        const AssetId textureId{0xb101, generation}, materialId{0xb102, generation};
        const auto bytes = std::as_bytes(pixels);
        DUCT_TRY_ASSIGN([[maybe_unused]] auto texture,
                        scene_->resources.RegisterLoaded(
                            name + ".texture",
                            resource::TextureResource(extent.width, extent.height,
                                                      resource::TextureFormat::R16G16B16A16_SFloat,
                                                      {bytes.begin(), bytes.end()}, 1)));
        DUCT_TRY(scene_->assets.RegisterAsset(
            textureId, name + ".texture",
            resource::Traits<resource::TextureResource>::GetTypeHash()));
        resource::MaterialTextureSlots slots;
        slots.emissiveMap.texture.assetId = textureId;
        slots.emissiveMap.sampling.sampler.magFilter = resource::TextureFilter::Nearest;
        slots.emissiveMap.sampling.sampler.minFilter = resource::TextureMinFilter::Nearest;
        DUCT_TRY_ASSIGN(
            [[maybe_unused]] auto material,
            scene_->resources.RegisterLoaded(
                name + ".material", MaterialResource({0, 0, 0, 1}, 0, 1, 0, {1, 1, 1}, slots)));
        DUCT_TRY(scene_->assets.RegisterAsset(materialId, name + ".material",
                                              resource::Traits<MaterialResource>::GetTypeHash()));
        scene_->world.TryGetComponent<scene::MeshRenderer>(pattern_)->materials.front().assetId =
            materialId;
        return Result<void>::Ok();
    }

    using PyramidHandles = std::vector<duct::rhi::TextureHandle>;
    using InspectPyramids = std::function<void(duct::rhi::FrameResourceContext, PyramidHandles)>;

    auto Draw(std::vector<duct::render_runtime::ViewRequest> views, std::size_t bloomPasses,
              duct::app::GpuFrameTimer* timer = nullptr, const InspectPyramids& inspect = {})
        -> duct::Result<ViewportReadback> {
        using namespace duct;
        auto& context = setup_->context;
        std::vector<frame_graph::ResourceHandle> pyramids;
        return RenderAndReadViewport(
            *context.platform, *context.device, context.primaryPresentationTarget, *scene_->runtime,
            *scene_->lifecycle, MakeExternalCameraView().Unwrap(), {}, std::move(views), nullptr,
            {}, nullptr, {},
            [&](frame_graph::Graph& graph) -> Result<void> {
                const auto& builder = graph.GetBuilder();
                const auto passes =
                    std::ranges::count_if(builder.GetDeclarations(), [](const auto& pass) {
                        return pass.name.starts_with("bloom_");
                    });
                EXPECT_EQ(passes, bloomPasses);
                const auto resources = std::ranges::count_if(
                    builder.GetResourceDeclarations(), [](const auto& resource) {
                        return resource.name == "BloomDown" || resource.name == "BloomUp";
                    });
                EXPECT_EQ(resources, bloomPasses);
                if (inspect) {
                    for (const auto& resource : builder.GetResourceDeclarations())
                        if (resource.name == "BloomDown" || resource.name == "BloomUp")
                            pyramids.push_back(resource.handle);
                }
                return Result<void>::Ok();
            },
            1.0F / 60.0F, timer,
            [&](const frame_graph::Physicalization& physical, rhi::FrameResourceContext frame) {
                if (!inspect)
                    return;
                PyramidHandles handles;
                for (const auto id : pyramids) {
                    const auto handle = physical.textureHandles.find(id);
                    ASSERT_NE(handle, physical.textureHandles.end());
                    handles.push_back(handle->second);
                }
                inspect(frame, std::move(handles));
            });
    }

    static auto PatternPixels(duct::render::Extent2D extent, float gray)
        -> std::vector<std::uint16_t> {
        auto pixels = std::vector<std::uint16_t>(extent.width * extent.height * 4,
                                                 duct::math::FloatToHalfBits(gray));
        for (std::size_t index = 3; index < pixels.size(); index += 4)
            pixels[index] = 0x3c00;
        return pixels;
    }

    duct::ecs::EntityHandle pattern_{};
    std::uint64_t patternGeneration_ = 0;
};

TEST_F(ForwardBloom, DisabledAndDebugOrCaptureViewsDeclareNoBloomResources) {
    using namespace duct;
    ASSERT_TRUE(SetGray(1.2F, *exposure_).IsOk());
    auto view = View();
    const auto baseline = Draw({view}, 0);
    ASSERT_TRUE(baseline.IsOk()) << FormatError(baseline.GetError());
    exposure_->bloomEnabled = true;
    exposure_->bloomIntensity = 0;
    const auto zero = Draw({view}, 0);
    ASSERT_TRUE(zero.IsOk()) << FormatError(zero.GetError());
    EXPECT_EQ(zero.Unwrap().pixels, baseline.Unwrap().pixels);

    exposure_->bloomIntensity = 1.0F;
    for (const auto mode :
         {render::IndirectLightingView::IndirectOff, render::IndirectLightingView::IndirectOnly,
          render::IndirectLightingView::AOOnly}) {
        view.indirectLightingView = mode;
        const auto draw = Draw({view}, 0);
        ASSERT_TRUE(draw.IsOk()) << FormatError(draw.GetError());
    }
    view = View();
    view.shading = render_runtime::ViewWireframeShading{};
    const auto wire = Draw({view}, 0);
    ASSERT_TRUE(wire.IsOk()) << FormatError(wire.GetError());
    view = View();
    view.captureIrradiance = true;
    const auto irradiance = Draw({view}, 0);
    ASSERT_TRUE(irradiance.IsOk()) << FormatError(irradiance.GetError());
    view.captureIrradiance = false;
    view.captureReflectionRadiance = true;
    const auto reflection = Draw({view}, 0);
    ASSERT_TRUE(reflection.IsOk()) << FormatError(reflection.GetError());
    view = View({1, 64});
    const auto tiny = Draw({view}, 0);
    ASSERT_TRUE(tiny.IsOk()) << FormatError(tiny.GetError());
}

TEST_F(ForwardBloom, SymmetricPulseWidensWithRadiusAndKeepsEnergyAcrossPixelMotion) {
    using namespace duct;
    // Keep the odd sampling phase without clipping the wide halo at the viewport perimeter.
    constexpr render::Extent2D extent{257, 257};
    constexpr std::uint32_t center = extent.width / 2;
    auto pixels = PatternPixels(extent, 0.05F);
    const auto setPulse = [&](std::uint32_t x, float value) {
        std::fill_n(pixels.begin() + (center * extent.width + x) * 4U, 3,
                    math::FloatToHalfBits(value));
    };
    setPulse(center, 120.0F);
    ASSERT_TRUE(SetPattern(extent, pixels).IsOk());
    const auto view = View(extent);
    auto baseline = Draw({view}, 0);
    ASSERT_TRUE(baseline.IsOk()) << FormatError(baseline.GetError());
    exposure_->bloomEnabled = true;
    exposure_->bloomIntensity = 4.0F;
    exposure_->bloomFilterRadius = 0.25F;
    auto narrow = Draw({view}, 11);
    ASSERT_TRUE(narrow.IsOk()) << FormatError(narrow.GetError());
    exposure_->bloomFilterRadius = 2.0F;
    auto wide = Draw({view}, 11);
    ASSERT_TRUE(wide.IsOk()) << FormatError(wide.GetError());
    const auto metrics = [&](const ViewportReadback& image) {
        double sum = 0, secondMoment = 0;
        for (std::uint32_t y = 0; y < extent.height; ++y) {
            for (std::uint32_t x = 0; x < extent.width; ++x) {
                const double dx = double(x) - center, dy = double(y) - center;
                const auto signal =
                    int(ReadPixel(image, x, y).r) - ReadPixel(baseline.Unwrap(), x, y).r;
                sum += signal;
                secondMoment += signal * (dx * dx + dy * dy);
            }
        }
        return std::pair{sum, std::sqrt(secondMoment / sum)};
    };
    int symmetry = 0;
    for (std::uint32_t y = 0; y < extent.height; ++y) {
        for (std::uint32_t x = 0; x < extent.width; ++x) {
            const auto& image = wide.Unwrap();
            const int r = ReadPixel(image, x, y).r;
            symmetry = (std::max)({symmetry, std::abs(r - ReadPixel(image, 2 * center - x, y).r),
                                   std::abs(r - ReadPixel(image, x, 2 * center - y).r),
                                   std::abs(r - ReadPixel(image, y, x).r)});
        }
    }
    EXPECT_LE(symmetry, 1);
    const auto [narrowEnergy, narrowRadius] = metrics(narrow.Unwrap());
    const auto [wideEnergy, wideRadius] = metrics(wide.Unwrap());
    EXPECT_GT(wideEnergy, 0.0);
    EXPECT_GT(wideRadius, narrowRadius * 1.10);
    std::filesystem::path evidence;
#ifdef _MSC_VER
    char* output = nullptr;
    std::size_t length = 0;
    ASSERT_EQ(_dupenv_s(&output, &length, "DUCT_BLOOM_EVIDENCE_DIR"), 0);
    if (output)
        evidence = output;
    std::free(output);
#else
    if (const char* output = std::getenv("DUCT_BLOOM_EVIDENCE_DIR"))
        evidence = output;
#endif
    if (!evidence.empty()) {
        const auto name = kBackend == rhi::Backend::D3D12 ? "d3d12.rgba" : "vulkan.rgba";
        std::ofstream file(evidence / name, std::ios::binary);
        const auto& bytes = wide.Unwrap().pixels;
        file.write(reinterpret_cast<const char*>(bytes.data()), bytes.size());
        ASSERT_TRUE(file.good());
    }

    std::printf("[Bloom pulse] symmetry=%d/255 radius %.2f -> %.2f px; centered energy %.0f\n",
                symmetry, narrowRadius, wideRadius, wideEnergy);
    for (float shift : {0.5F, 1.0F}) {
        SCOPED_TRACE(shift);
        // A fractional translation splits the same subpixel source energy across its two texels.
        setPulse(center, 0.05F + (120.0F - 0.05F) * (1.0F - shift));
        setPulse(center + 1, 0.05F + (120.0F - 0.05F) * shift);
        ASSERT_TRUE(SetPattern(extent, pixels).IsOk());
        exposure_->bloomEnabled = false;
        baseline = Draw({view}, 0);
        ASSERT_TRUE(baseline.IsOk()) << FormatError(baseline.GetError());
        exposure_->bloomEnabled = true;
        const auto shifted = Draw({view}, 11);
        ASSERT_TRUE(shifted.IsOk()) << FormatError(shifted.GetError());
        const auto [shiftedEnergy, shiftedRadius] = metrics(shifted.Unwrap());
        EXPECT_GT(shiftedEnergy, wideEnergy * 0.65);
        EXPECT_LT(shiftedEnergy, wideEnergy * 1.35);
        std::printf("[Bloom pulse] shift=%.1f px energy %.0f (radius %.2f px)\n",
                    static_cast<double>(shift), shiftedEnergy, shiftedRadius);
    }
}

TEST_F(ForwardBloom, ThresholdKneeAndMipNormalizationComposeInExposedLinearSpace) {
    using namespace duct;
    exposure_->bloomEnabled = true;
    exposure_->bloomIntensity = 1.5F;
    exposure_->bloomThreshold = 1.0F;
    exposure_->bloomSoftKnee = 0.5F;
    const auto aces = [](double v) {
        return std::clamp(v * (2.51 * v + 0.03) / (v * (2.43 * v + 0.59) + 0.14), 0.0, 1.0);
    };
    unsigned last = 0;
    for (float gray : {0.40F, 0.50F, 0.75F, 1.00F, 1.25F, 1.50F, 1.75F}) {
        SCOPED_TRACE(gray);
        ASSERT_TRUE(SetGray(gray, *exposure_).IsOk());
        const auto image = Draw({View({129, 129})}, 11);
        ASSERT_TRUE(image.IsOk()) << FormatError(image.GetError());
        const double measured = math::HalfBitsToFloat(math::FloatToHalfBits(gray));
        const double soft = std::clamp(measured - 0.5, 0.0, 1.0);
        const double radiance = measured + 1.5 * (std::max)(soft * soft / 2, measured - 1);
        const auto encoded = ReadPixel(image.Unwrap(), 64, 64).r;
        EXPECT_NEAR(encoded, 255 * aces(radiance), 1.0);
        EXPECT_GE(encoded, last);
        last = encoded;
    }
    exposure_->bloomThreshold = 0.0F;
    ASSERT_TRUE(SetGray(0.3F, *exposure_).IsOk());
    auto one = Draw({View({3, 3})}, 1);
    auto six = Draw({View({128, 128})}, 11);
    ASSERT_TRUE(one.IsOk()) << FormatError(one.GetError());
    ASSERT_TRUE(six.IsOk()) << FormatError(six.GetError());
    const auto expected = 255 * aces(2.5 * math::HalfBitsToFloat(math::FloatToHalfBits(.3F)));
    EXPECT_NEAR(ReadPixel(one.Unwrap(), 1, 1).r, expected, 1.0);
    EXPECT_NEAR(ReadPixel(six.Unwrap(), 64, 64).r, expected, 1.0);
    EXPECT_NEAR(ReadPixel(one.Unwrap(), 1, 1).r, ReadPixel(six.Unwrap(), 64, 64).r, 1.0);
}

TEST_F(ForwardBloom, LocalNonFiniteInputDoesNotPoisonTheHdrPyramid) {
    using namespace duct;
    constexpr render::Extent2D extent{128, 128};
    auto pixels = PatternPixels(extent, 0.25F);
    const auto view = View(extent);
    exposure_->bloomEnabled = true;
    exposure_->bloomThreshold = 0.5F;
    exposure_->bloomSoftKnee = 0.0F;
    exposure_->bloomIntensity = 4.0F;
    ASSERT_TRUE(SetPattern(extent, pixels).IsOk());
    auto reference = Draw({view}, 11);
    ASSERT_TRUE(reference.IsOk()) << FormatError(reference.GetError());

    for (std::size_t x : {42U, 86U})
        std::fill_n(pixels.begin() + (64U * extent.width + x) * 4U, 3,
                    static_cast<std::uint16_t>(x == 42 ? 0x7c00 : 0x7e00));
    ASSERT_TRUE(SetPattern(extent, pixels).IsOk());
    auto image = Draw({view}, 11);
    ASSERT_TRUE(image.IsOk()) << FormatError(image.GetError());
    std::size_t damagedPixels = 0;
    for (std::uint32_t y = 0; y < extent.height; ++y)
        for (std::uint32_t x = 0; x < extent.width; ++x)
            if (std::abs(int(ReadPixel(image.Unwrap(), x, y).r) -
                         ReadPixel(reference.Unwrap(), x, y).r) > 1)
                ++damagedPixels;
    EXPECT_LE(damagedPixels, 2U);
}

TEST_F(ForwardBloom, AutoExposureMeterAndBloomSeeTheSameFrameExposureAtHundredfoldRadiance) {
    using namespace duct;
    exposure_->exposureMode = scene::ExposureMode::Auto;
    exposure_->bloomEnabled = true;
    exposure_->bloomIntensity = 2.0F;
    exposure_->bloomThreshold = 0.1F;
    auto view = View();
    view.exposureContext.cameraCut = true;
    ASSERT_TRUE(SetGray(.3F, *exposure_).IsOk());
    auto low = Meter({view});
    ASSERT_TRUE(low.IsOk()) << FormatError(low.GetError());
    ASSERT_TRUE(SetGray(30.0F, *exposure_).IsOk());
    auto high = Meter({view});
    ASSERT_TRUE(high.IsOk()) << FormatError(high.GetError());
    EXPECT_EQ(low.Unwrap().reductions, 1U);
    EXPECT_EQ(high.Unwrap().reductions, 1U);
    EXPECT_NEAR(low.Unwrap().Exposure() / high.Unwrap().Exposure(), 100.0F, 0.1F);
    const int a = ReadPixel(low.Unwrap().display, 64, 64).r;
    const int b = ReadPixel(high.Unwrap().display, 64, 64).r;
    EXPECT_NEAR(a, b, .05 * a);
    EXPECT_GT(a, 95); // Neutral gray after the exposure meter alone is about 68/255.
    std::printf("[Bloom Auto Exposure] radiance .3 vs 30: %d vs %d /255\n", a, b);
}

TEST_F(ForwardBloom, FrameSlotBindingsAreReusedAndDetachedOutputRetires) {
    using namespace duct;
    exposure_->bloomEnabled = true;
    ASSERT_TRUE(SetGray(1.3F, *exposure_).IsOk());
    auto main = View();
    auto second = View({96, 96});
    second.outputId.value = "bloom.aux";
    auto& gpu = *setup_->context.gpuRuntime;
    std::vector<PyramidHandles> texturesBySlot;
    const auto inspect = [&](rhi::FrameResourceContext frame, PyramidHandles textures) {
        if (texturesBySlot.empty())
            texturesBySlot.resize(frame.framesInFlight);
        ASSERT_LT(frame.frameSlot, texturesBySlot.size());
        ASSERT_EQ(textures.size(), 20U);
        auto& cached = texturesBySlot[frame.frameSlot];
        if (cached.empty())
            cached = std::move(textures);
        else
            EXPECT_EQ(textures, cached);
    };
    const auto records = [&] {
        const auto report = gpu.CaptureLeakReport();
        std::vector<std::pair<std::uint32_t, std::uint32_t>> live;
        for (const auto& record : report.descriptorAllocations)
            if (record.debugName == "bloom_compute")
                live.emplace_back(record.handleIndex, record.handleGeneration);
        std::ranges::sort(live);
        return live;
    };
    auto first = Draw({main, second}, 20, nullptr, inspect);
    ASSERT_TRUE(first.IsOk()) << FormatError(first.GetError());
    const auto slots = texturesBySlot.size();
    ASSERT_GT(slots, 0U);
    for (std::size_t i = 1; i < slots; ++i) {
        auto frame = Draw({main, second}, 20, nullptr, inspect);
        ASSERT_TRUE(frame.IsOk()) << FormatError(frame.GetError());
    }
    const auto warm = records();
    ASSERT_EQ(warm.size(), 20U * slots);
    for (std::size_t i = 0; i < 3 * slots; ++i) {
        auto frame = Draw({main, second}, 20, nullptr, inspect);
        ASSERT_TRUE(frame.IsOk()) << FormatError(frame.GetError());
        EXPECT_EQ(records(), warm);
    }
    main.extent = {49, 65};
    const auto resized = Draw({main}, 7);
    ASSERT_TRUE(resized.IsOk()) << FormatError(resized.GetError());
    const auto remaining = records();
    EXPECT_LT(remaining.size(), warm.size());
    exposure_->bloomEnabled = false;
    auto off = Draw({main}, 0);
    ASSERT_TRUE(off.IsOk()) << FormatError(off.GetError());
    exposure_->bloomEnabled = true;
    auto back = Draw({main}, 7);
    ASSERT_TRUE(back.IsOk()) << FormatError(back.GetError());
    EXPECT_EQ(back.Unwrap().pixels, resized.Unwrap().pixels);
    auto stopped = scene_->Shutdown();
    ASSERT_TRUE(stopped.IsOk()) << FormatError(stopped.GetError());
    scene_.reset();
    gpu.CollectRetired();
    EXPECT_TRUE(records().empty());
    std::printf("[Bloom slots] warmed=%zu retired output leaves=%zu; shutdown=%zu\n", warm.size(),
                remaining.size(), records().size());
}

class ForwardBloomTiming : public ForwardBloom {
  protected:
    auto GpuBasedValidation() const noexcept -> bool override { return false; }
};

TEST_F(ForwardBloomTiming, ReportsGpuTimestampCostAt1080p) {
    using namespace duct;
    ASSERT_TRUE(SetGray(2.0F, *exposure_).IsOk());
    exposure_->bloomEnabled = true;
    auto timer = app::GpuFrameTimer::Create(*setup_->context.device, 4);
    ASSERT_TRUE(timer.IsOk()) << FormatError(timer.GetError());
    ASSERT_TRUE(timer.Unwrap());
    std::vector<double> milliseconds;
    for (int i = 0; i < 28; ++i) {
        const auto frame = Draw({View({1920, 1080})}, 11, timer.Unwrap().get());
        ASSERT_TRUE(frame.IsOk()) << FormatError(frame.GetError());
        if (i < 4)
            continue;
        const auto& latest = timer.Unwrap()->Latest();
        ASSERT_EQ(latest.status, app::GpuTimingStatus::Ready);
        double ns = 0;
        std::size_t passes = 0;
        for (const auto& pass : latest.passes) {
            if (pass.name.starts_with("bloom_")) {
                ns += pass.gpuNs;
                ++passes;
            }
        }
        ASSERT_EQ(passes, 11U);
        milliseconds.push_back(ns / 1.0e6);
    }
    std::ranges::sort(milliseconds);
    std::printf("[Bloom timing] 1920x1080 n=%zu P50=%.3f ms P95=%.3f ms\n", milliseconds.size(),
                (milliseconds[11] + milliseconds[12]) * .5, milliseconds[22]);
}

TEST_F(ForwardAutoExposure, ConstantGrayUsesActualHalfFloatAndSameFrameTonemap) {
    using namespace duct;
    for (float gray : {0.125F, 0.73F, 8.0F}) {
        SCOPED_TRACE(gray);
        ASSERT_TRUE(SetGray(gray, *exposure_).IsOk());
        auto view = View();
        view.exposureContext.cameraCut = true;
        auto frame = Meter({view});
        ASSERT_TRUE(frame.IsOk()) << FormatError(frame.GetError());
        const float stored = math::HalfBitsToFloat(math::FloatToHalfBits(gray));
        const float measured = frame.Unwrap().Exposure();
        EXPECT_NEAR(stored * measured, .18F, 2e-6F);
        EXPECT_EQ(frame.Unwrap().words[0][1026], 1U);
        EXPECT_NEAR(ReadPixel(frame.Unwrap().display, 32, 32).r, .266899F * 255, 1);
        std::cout << "constant gray " << stored << ", multiplier " << measured << ", error "
                  << std::abs(stored * measured - .18F) << '\n';
    }
}

TEST_F(ForwardAutoExposure, HalfLivesClampDeltaAndPreserveAnAbortedCut) {
    using namespace duct;
    constexpr float dark = .125F, bright = 2.0F;
    const float base = std::log2(dark / .18F);
    auto view = View();
    ASSERT_TRUE(SetGray(dark, *exposure_).IsOk());
    auto initial = Meter({view});
    ASSERT_TRUE(initial.IsOk()) << FormatError(initial.GetError());
    EXPECT_NEAR(initial.Unwrap().EV(), base, 1e-5F);
    ASSERT_TRUE(SetGray(bright, *exposure_).IsOk());
    for (int i = 1; i <= 10; ++i) {
        // Ordinary movement is not a cut: only the view matrix changes.
        std::get<render_runtime::ViewExternalCamera>(view.camera).view.cameraPosition.x += .01F;
        auto frame = Meter({view}, .1F);
        ASSERT_TRUE(frame.IsOk()) << FormatError(frame.GetError());
        if (i == 10) {
            EXPECT_NEAR(frame.Unwrap().EV() - base, 3.5F, 1e-4F);
            std::cout << "bright adaptation " << frame.Unwrap().EV() - base << " EV\n";
        }
    }
    view.exposureContext.cameraCut = true;
    const auto discarded = Meter({view}, 0.0F, true);
    ASSERT_TRUE(discarded.IsErr());
    EXPECT_EQ(discarded.GetError().Code(), ErrorCode::OperationCancelled);
    view.exposureContext.cameraCut = false;
    auto cut = Meter({view});
    ASSERT_TRUE(cut.IsOk()) << FormatError(cut.GetError());
    EXPECT_NEAR(cut.Unwrap().EV() - base, 4.0F, 1e-5F);
    ASSERT_TRUE(SetGray(dark, *exposure_).IsOk());
    for (int i = 1; i <= 10; ++i) {
        auto frame = Meter({view}, .1F);
        ASSERT_TRUE(frame.IsOk()) << FormatError(frame.GetError());
        if (i == 10) {
            EXPECT_NEAR(frame.Unwrap().EV() - base, 2.0F, 1e-4F);
            std::cout << "dark adaptation " << frame.Unwrap().EV() - base << " EV\n";
        }
    }
    const auto afterReset = [&](float dt) -> Result<MeteredFrame> {
        view.exposureContext.cameraCut = true;
        DUCT_TRY(SetGray(dark, *exposure_));
        DUCT_TRY_ASSIGN([[maybe_unused]] auto reset, Meter({view}));
        view.exposureContext.cameraCut = false;
        DUCT_TRY(SetGray(bright, *exposure_));
        return Meter({view}, dt);
    };
    const auto slow = afterReset(3.0F);
    const auto normal = afterReset(.1F);
    ASSERT_TRUE(slow.IsOk()) << FormatError(slow.GetError());
    ASSERT_TRUE(normal.IsOk()) << FormatError(normal.GetError());
    EXPECT_EQ(slow.Unwrap().words[0][1024], normal.Unwrap().words[0][1024]);
}

TEST_F(ForwardAutoExposure, WeightedHighlightsAndFractionalBucketClipping) {
    using namespace duct;
    constexpr render::Extent2D size{20, 20};
    const auto background = math::FloatToHalfBits(.5F);
    const auto hot = math::FloatToHalfBits(8192.0F);
    constexpr std::uint16_t alpha = 0x3c00;
    std::vector<std::uint16_t> pixels(size.width * size.height * 4);
    for (const int start : {-1, 0, 9}) {
        for (std::uint32_t x = 0; x < size.width; ++x) {
            for (std::uint32_t y = 0; y < size.height; ++y) {
                const auto pixel = std::size_t{y * size.width + x} * 4;
                const bool highlight =
                    start == 0 ? y == 0 : start == 9 && x >= 8 && x < 12 && y >= 8 && y < 13;
                const auto gray = highlight ? hot : background;
                std::ranges::copy(std::array{gray, gray, gray, alpha}, pixels.begin() + pixel);
            }
        }
        auto frame = Raw(pixels, size);
        ASSERT_TRUE(frame.IsOk()) << FormatError(frame.GetError());
        const float multiplier = frame.Unwrap().Exposure();
        EXPECT_NEAR(multiplier, .36F, 2e-6F);
        std::cout << "highlight placement " << start << ", multiplier " << multiplier << '\n';
    }
    std::array<std::uint32_t, 1027> seed{};
    for (const auto row :
         std::array{std::array{92U, 20U, 0x3e000000U}, std::array{106U, 60U, 0x3f000000U},
                    std::array{120U, 20U, 0x40000000U}}) {
        seed[row[0]] = row[1];
        seed[512 + row[0]] = seed[768 + row[0]] = row[2];
    }
    auto clipped = Raw({}, {}, seed, 1000, 8500);
    ASSERT_TRUE(clipped.IsOk()) << FormatError(clipped.GetError());
    const float mean = clipped.Unwrap().EV() + std::log2(.18F);
    constexpr float expected = (-3.0F * 10 - 1.0F * 60 + 1.0F * 5) / 75;
    EXPECT_NEAR(mean, expected, 1e-5F);
    std::cout << "partial buckets log2 mean " << mean << ", error " << std::abs(mean - expected)
              << '\n';
}

TEST_F(ForwardAutoExposure, NaNAndInfinityAreNeverMetered) {
    using namespace duct;
    constexpr std::uint16_t nan = 0x7e00, inf = 0x7c00, negativeInf = 0xfc00;
    const std::array<std::uint16_t, 16> rgbs{nan,    0x4000, 0x4000, 0,      0x4000,      inf,
                                             0x4000, 0,      0x4000, 0x4000, negativeInf, 0,
                                             0,      0,      0,      inf};
    auto frame = Raw(rgbs, {4, 1});
    ASSERT_TRUE(frame.IsOk()) << FormatError(frame.GetError());
    EXPECT_EQ(frame.Unwrap().words[0][1026], 0U);
    EXPECT_EQ(frame.Unwrap().EV(), 0.0F);
    EXPECT_EQ(frame.Unwrap().Exposure(), 1.0F);
}

TEST_F(ForwardAutoExposure, BlackPreservesHistoryAndFourKHasExactIntegerBuckets) {
    using namespace duct;
    ASSERT_TRUE(SetGray(0.0F, *exposure_).IsOk());
    const auto view = View();
    auto black = Meter({view});
    ASSERT_TRUE(black.IsOk()) << FormatError(black.GetError());
    EXPECT_EQ(black.Unwrap().Exposure(), 1.0F);
    EXPECT_EQ(black.Unwrap().words[0][1026], 0U);
    ASSERT_TRUE(SetGray(.75F, *exposure_).IsOk());
    const auto fourK = View({3840, 2160});
    std::uint32_t expectedWeight = 0;
    for (int y = 0; y < 2160; ++y) {
        const double py = (2 * y + 1) / 2160.0 - 1;
        for (int x = 0; x < 3840; ++x) {
            const double px = (2 * x + 1) / 3840.0 - 1;
            const double t = (std::max)(0.0, 1.0 - (px * px + py * py));
            expectedWeight += 4U + static_cast<std::uint32_t>(std::lround(4 * t * t * (3 - 2 * t)));
        }
    }
    constexpr std::uint32_t bucket = 110, moment = 52;
    std::uint32_t ev = 0;
    for (int i = 0; i < 2; ++i) {
        auto hdr = Meter({fourK});
        ASSERT_TRUE(hdr.IsOk()) << FormatError(hdr.GetError());
        const auto& words = hdr.Unwrap().words[0];
        EXPECT_EQ(words[bucket], expectedWeight);
        EXPECT_EQ(words[256 + bucket], expectedWeight * moment);
        EXPECT_EQ(words[1026], 1U);
        EXPECT_NEAR(hdr.Unwrap().Exposure() * .75F, .18F, 2e-6F);
        ev = words[1024];
        std::cout << "4K H=" << words[bucket] << ", M=" << words[256 + bucket] << '\n';
    }
    ASSERT_TRUE(SetGray(0.0F, *exposure_).IsOk());
    auto retained = Meter({view});
    ASSERT_TRUE(retained.IsOk()) << FormatError(retained.GetError());
    EXPECT_EQ(retained.Unwrap().words[0][1024], ev);
    EXPECT_EQ(retained.Unwrap().words[0][1026], 1U);
}

TEST_F(ForwardAutoExposure, ViewsAndPlayWorldAreIndependentAndProbePreviewFreezesExposure) {
    using namespace duct;
    ASSERT_TRUE(SetGray(.125F, *exposure_).IsOk());
    ecs::World playWorld;
    scene::World playScene(playWorld);
    scene::ComputeWorldTransforms playTransforms(playWorld);
    camera::CameraSystem cameraSystem(playWorld);
    ASSERT_TRUE(scene_->scene.InitializeSnapshotCodecs().IsOk());
    ASSERT_TRUE(scene_->scene.CloneTo(playScene).IsOk());
    scene::EnvironmentComponent* playEnvironment = nullptr;
    playWorld.ForEachEntityWith<scene::EnvironmentComponent>(
        [&](ecs::EntityHandle, auto& value) { playEnvironment = &value; });
    ASSERT_NE(playEnvironment, nullptr);
    ASSERT_TRUE(SetGray(8.0F, *playEnvironment).IsOk());
    const auto firstCamera = playScene.CreateEntity().Unwrap();
    const auto secondCamera = playScene.CreateEntity().Unwrap();
    ASSERT_TRUE(playWorld
                    .AddComponent<camera::CameraComponent>(firstCamera,
                                                           camera::CameraComponent{.priority = 1})
                    .IsOk());
    auto other = playWorld.AddComponent<camera::CameraComponent>(secondCamera);
    ASSERT_TRUE(other.IsOk());
    auto attached = scene_->runtime->AttachWorld({.world = &playWorld,
                                                  .sceneWorld = &playScene,
                                                  .computeWorldTransforms = &playTransforms,
                                                  .cameraSystem = &cameraSystem});
    ASSERT_TRUE(attached.IsOk()) << FormatError(attached.GetError());
    const auto world = render_runtime::ViewAttachedWorld{attached.Unwrap()};
    auto main = View();
    auto play = main;
    play.outputId = {"exposure.play"};
    play.world = world;
    const auto id = playScene.GetSceneId(playScene.CreateEntity().Unwrap()).value();
    auto preview = main;
    preview.irradianceProbePreview = id;
    auto noHistory = Meter({preview});
    EXPECT_TRUE(noHistory.IsOk()) << FormatError(noHistory.GetError());
    if (noHistory.IsOk()) {
        EXPECT_EQ(noHistory.Unwrap().words[0][1025], 0U); // No buffer imported.
        EXPECT_EQ(noHistory.Unwrap().reductions, 0U);
        EXPECT_NEAR(ReadPixel(noHistory.Unwrap().display, 32, 32).r, AcesByte(.125F), 1);
    }
    auto both = Meter({main, play});
    auto reversed = Meter({play, main});
    EXPECT_TRUE(both.IsOk()) << FormatError(both.GetError());
    EXPECT_TRUE(reversed.IsOk()) << FormatError(reversed.GetError());
    if (both.IsOk() && reversed.IsOk()) {
        EXPECT_NEAR(both.Unwrap().Exposure(0), 1.44F, 2e-6F);
        EXPECT_NEAR(both.Unwrap().Exposure(1), .0225F, 2e-6F);
        EXPECT_EQ(both.Unwrap().words[0][1025], reversed.Unwrap().words[1][1025]);
        EXPECT_EQ(both.Unwrap().words[1][1025], reversed.Unwrap().words[0][1025]);
        EXPECT_NEAR(ReadPixel(reversed.Unwrap().display, 32, 32).r, .266899F * 255, 1);
        std::cout << "view multipliers " << both.Unwrap().Exposure(0) << " and "
                  << both.Unwrap().Exposure(1) << '\n';
    }

    auto check = [&](auto view, float expected, std::size_t reductions, float dt = 0.0F) {
        auto frame = Meter({view}, dt);
        EXPECT_TRUE(frame.IsOk()) << FormatError(frame.GetError());
        if (frame.IsOk()) {
            EXPECT_NEAR(frame.Unwrap().Exposure(), expected, 2e-6F);
            EXPECT_EQ(frame.Unwrap().reductions, reductions);
        }
    };
    const auto buffers = [&] {
        auto& gpu = *setup_->context.gpuRuntime;
        gpu.CollectRetired();
        return std::ranges::count(gpu.CaptureLeakReport().poolAllocations, "exposure_history",
                                  &gpu_runtime::LiveRecord::debugName);
    };
    EXPECT_EQ(buffers(), 2);
    check(main, 1.44F, 1U); // Close the second output; the surviving history is unchanged.
    EXPECT_EQ(buffers(), 1);
    main.irradianceProbePreview = id;
    EXPECT_TRUE(SetGray(.5F, *exposure_).IsOk());
    check(main, 1.44F, 0U, .1F); // History is read but no metering passes are recorded.
    main.world = world;
    auto pendingReset = Meter({main});
    EXPECT_TRUE(pendingReset.IsOk()) << FormatError(pendingReset.GetError());
    if (pendingReset.IsOk()) {
        EXPECT_EQ(pendingReset.Unwrap().reductions, 0U);
        EXPECT_EQ(pendingReset.Unwrap().words[0][1026], 0U); // No buffer imported.
        EXPECT_NEAR(ReadPixel(pendingReset.Unwrap().display, 32, 32).r, AcesByte(8.0F), 1);
    }
    main.irradianceProbePreview = {};
    check(main, .0225F, 1U); // Pending reset is consumed only when this view meters.
    main.camera = render_runtime::ViewEcsCamera{};
    check(main, .0225F, 1U);
    EXPECT_TRUE(SetGray(.25F, *playEnvironment).IsOk());
    check(main, .0225F, 1U); // Same ECS camera with dt == 0 retains exposure.
    other.Unwrap().get().priority = 2;
    check(main, .72F, 1U); // The active ECS entity changed, not the camera pose.
    main.world = render_runtime::ViewMainWorld{};
    main.camera = View().camera;
    check(main, .36F, 1U);
    main.indirectLightingView = render::IndirectLightingView::AOOnly;
    exposure_->compensationEV = -8.0F;
    auto aoLow = Meter({main});
    exposure_->compensationEV = 8.0F;
    auto aoHigh = Meter({main});
    EXPECT_TRUE(aoLow.IsOk()) << FormatError(aoLow.GetError());
    EXPECT_TRUE(aoHigh.IsOk()) << FormatError(aoHigh.GetError());
    if (aoLow.IsOk() && aoHigh.IsOk()) {
        EXPECT_EQ(aoLow.Unwrap().reductions, 0U);
        EXPECT_EQ(aoHigh.Unwrap().reductions, 0U);
        EXPECT_EQ(aoLow.Unwrap().display.pixels, aoHigh.Unwrap().display.pixels);
    }
    EXPECT_TRUE(scene_->runtime->DetachWorld(attached.Unwrap()).IsOk());
}

TEST_F(ForwardAutoExposure, RecreatingTonemapFormatPreservesCommittedExposure) {
    using namespace duct;
    auto& gpu = *setup_->context.gpuRuntime;
    auto& device = gpu.GetDevice();
    const auto& shaders = *scene_->shaderLibrary;
    const auto findShader = [&](shader::Stage stage) {
        return shaders.FindVariantStage(
            {.shader = {"postprocess.tonemap"}, .variant = "default", .entryPoint = {"main"}},
            stage, device.GetBackend());
    };
    auto vertex = findShader(shader::Stage::Vertex);
    auto fragment = findShader(shader::Stage::Fragment);
    ASSERT_TRUE(vertex.IsOk());
    ASSERT_TRUE(fragment.IsOk());
    postprocess::PostChain chain;
    ASSERT_TRUE(
        chain
            .Configure({.gpuRuntime = &gpu,
                        .tonemapVertexShader = {.format = vertex.Unwrap().bytecode.format,
                                                .bytecode = vertex.Unwrap().bytecode.bytes},
                        .tonemapFragmentShader = {.format = fragment.Unwrap().bytecode.format,
                                                  .bytecode = fragment.Unwrap().bytecode.bytes},
                        .shaders = &shaders})
            .IsOk());
    exposure_->exposureMode = scene::ExposureMode::Manual;
    rhi::TextureHandle source{};
    std::array<rhi::TextureHandle, 2> outputs{};
    constexpr auto hdrFormat = rhi::Format::R16G16B16A16_SFloat;
    constexpr auto sourceUsage = rhi::TextureUsage::Sampled | rhi::TextureUsage::TransferDst;
    constexpr auto outputUsage = rhi::TextureUsage::ColorAttachment | rhi::TextureUsage::Sampled |
                                 rhi::TextureUsage::TransferDst;
    const auto result = [&]() -> Result<void> {
        DUCT_TRY_ASSIGN(source,
                        gpu.CreateTexture(
                            {.width = 1, .height = 1, .format = hdrFormat, .usage = sourceUsage}));
        constexpr std::array formats{rhi::Format::R8G8B8A8_UNorm, rhi::Format::B8G8R8A8_UNorm};
        for (std::size_t i = 0; i < formats.size(); ++i) {
            const auto format = formats[i];
            DUCT_TRY_ASSIGN(outputs[i],
                            gpu.CreateTexture(
                                {.width = 1, .height = 1, .format = format, .usage = outputUsage}));
            const std::array<std::byte, 4> initialDisplay{};
            DUCT_TRY_ASSIGN(auto outputUpload, gpu.UploadTexture2D({.dst = outputs[i],
                                                                    .width = 1,
                                                                    .height = 1,
                                                                    .format = format,
                                                                    .data = initialDisplay}));
            DUCT_TRY(gpu.ConsumeUpload(outputUpload));
            const auto gray = math::FloatToHalfBits(i == 0 ? .125F : 8.0F);
            const std::array pixels{gray, gray, gray, std::uint16_t{0x3c00}};
            DUCT_TRY_ASSIGN(auto ticket,
                            gpu.UploadTexture2D({.dst = source,
                                                 .width = 1,
                                                 .height = 1,
                                                 .format = hdrFormat,
                                                 .data = std::as_bytes(std::span{pixels})}));
            DUCT_TRY(gpu.ConsumeUpload(ticket));
            DUCT_TRY(chain.Prepare(format));
            const auto output = View().outputId;
            const render::OutputId key{"exposure.format"};
            auto frame = Meter(
                {View()}, 0.0F, false,
                [&](frame_graph::Graph& graph) -> Result<void> {
                    using namespace frame_graph;
                    auto& builder = graph.GetBuilder();
                    auto identity =
                        scene_->runtime->GetPublishedSceneColor(output)->texture.identity;
                    identity.outputId = key;
                    const auto input = builder.ImportTexture(
                        "format test HDR", source,
                        {.width = 1,
                         .height = 1,
                         .usage = sourceUsage,
                         .format = hdrFormat,
                         .initialState = rhi::ResourceState::ShaderRead,
                         .importedOwnership = ImportedResourceOwnership::ExternalOwner,
                         .lifetime = FrameResourceLifetime::ImportedPersistent,
                         .outputKind = FrameOutputKind::Offscreen,
                         .outputPolicy = FrameOutputPolicy::SameFrame});
                    const auto display = builder.ImportTexture(
                        "format test display", outputs[i],
                        {.width = 1,
                         .height = 1,
                         .usage = outputUsage,
                         .format = format,
                         .initialState = rhi::ResourceState::ShaderRead,
                         .importedOwnership = ImportedResourceOwnership::ExternalOwner,
                         .lifetime = FrameResourceLifetime::ImportedPersistent,
                         .outputKind = FrameOutputKind::Offscreen,
                         .outputPolicy = FrameOutputPolicy::SameFrame});
                    const render::ColorGraphBinding hdr{.texture = {.identity = identity,
                                                                    .scope = builder.GetScope(),
                                                                    .resource = input,
                                                                    .extent = {1, 1},
                                                                    .format = hdrFormat}};
                    const render::ColorGraphBinding ldr{.texture = {.identity = identity,
                                                                    .scope = builder.GetScope(),
                                                                    .resource = display,
                                                                    .extent = {1, 1},
                                                                    .format = format},
                                                        .colorDomain =
                                                            render::ColorDomain::DisplayAcesUnorm};
                    DUCT_TRY_ASSIGN(auto buffer, chain.AppendExposure(graph, hdr, {}, {}, false,
                                                                      {-16.0F, 24.0F, 0.0F, 0.0F,
                                                                       3.0F, 1.0F, 500, 9000}));
                    DUCT_TRY_ASSIGN([[maybe_unused]] auto image,
                                    chain.Build(graph, hdr, ldr, true, 1.0F, 0, buffer));
                    return chain.BindPhysicalized(key, source, {});
                },
                key.value);
            chain.EndFrame(frame.IsOk(), {.progress = device.GetLastSubmittedGpuProgress()});
            DUCT_TRY_ASSIGN(auto measured, std::move(frame));
            EXPECT_NEAR(measured.Exposure(), 1.44F, 2e-6F)
                << "dt=0 must keep the previous exposure after the display PSO changes format";
            std::cout << "display format " << i << ", multiplier " << measured.Exposure() << '\n';
        }
        return Result<void>::Ok();
    }();
    chain.DestroyResourcesOrFatal();
    auto completed = device.IssueCompletedRetirementToken(rhi::GpuQueueClass::Graphics,
                                                          "format exposure regression");
    ASSERT_TRUE(completed.IsOk());
    if (source.IsValid())
        EXPECT_TRUE(gpu.RetireTexture(source, completed.Unwrap()).IsOk());
    for (auto output : outputs)
        if (output.IsValid())
            EXPECT_TRUE(gpu.RetireTexture(output, completed.Unwrap()).IsOk());
    gpu.CollectRetired();
    ASSERT_TRUE(result.IsOk()) << FormatError(result.GetError());
}

class ForwardClusteredLights : public ForwardIndirectLighting {
  protected:
    struct LinearFrame {
        std::vector<std::byte> image;
        std::vector<std::uint32_t> table;
        std::uint32_t rowPitch = 0;
        ViewportReadback display;
    };

    static constexpr duct::render::Extent2D kExtent{129, 97};
    static constexpr float3 kPointPosition{0, 0, 1};
    static constexpr float kRange = 2.0F;

    auto CaptureLinear(
        std::size_t lightCount,
        std::shared_ptr<const duct::scene_renderer::RenderIrradianceVolume> irradiance = {},
        std::optional<duct::scene::CameraView> cameraOverride = {},
        const std::function<void(const duct::frame_graph::Builder&)>& inspect = {})
        -> duct::Result<LinearFrame> {
        using namespace duct;
        auto& context = setup_->context;
        auto& device = *context.device;
        auto& runtime = *scene_->runtime;
        const render::OutputId output{"forward_transparency.viewport"};
        const auto alignment = device.GetFeatureProfile().limits.bufferCopyRowPitchAlignment;
        const auto pitch =
            static_cast<std::uint32_t>((kExtent.width * 8 + alignment - 1) / alignment * alignment);
        const auto imageBytes = std::uint64_t{pitch} * kExtent.height;
        const auto words = (lightCount + 31) / 32;
        const auto tableWords = lightCount * 16 + 5 * 4 * 24 * words;
        const auto tableBytes = tableWords * sizeof(std::uint32_t);
        DUCT_TRY_ASSIGN(auto staging,
                        device.CreateBuffer({.size = imageBytes + tableBytes,
                                             .usage = rhi::BufferUsage::TransferDst,
                                             .memoryUsage = rhi::MemoryUsage::GpuToCpu,
                                             .debugName = "cluster_test_readback"}));
        auto captured = [&]() -> Result<LinearFrame> {
            DUCT_TRY_ASSIGN(auto camera, MakeExternalCameraView());
            if (cameraOverride)
                camera = *cameraOverride;
            DUCT_TRY_ASSIGN(
                [[maybe_unused]] auto display,
                RenderAndReadViewport(
                    *context.platform, device, context.primaryPresentationTarget, runtime,
                    *scene_->lifecycle, camera, {},
                    {{.outputId = output,
                      .camera = render_runtime::ViewExternalCamera{camera},
                      .extent = kExtent,
                      .irradianceVolume = std::move(irradiance)}},
                    nullptr, {}, nullptr, {}, [&](frame_graph::Graph& graph) -> Result<void> {
                        auto& builder = graph.GetBuilder();
                        if (inspect)
                            inspect(builder);
                        const auto& resources = builder.GetResourceDeclarations();
                        const auto table =
                            std::ranges::find(resources, "local_light_table/" + output.value,
                                              &frame_graph::Builder::ResourceDeclaration::name);
                        if ((table == resources.end()) != (lightCount == 0))
                            return Result<void>::Err(ErrorCode::InvalidData,
                                                     "Unexpected clustered table presence",
                                                     ErrorSubsystem::Rendering);
                        const auto cluster = table == resources.end()
                                                 ? frame_graph::kInvalidResourceHandle
                                                 : table->handle;
                        const auto color = runtime.GetPublishedSceneColor(output)->texture.resource;
                        const auto dest = builder.ImportBuffer(
                            "cluster test readback", staging,
                            {.sizeBytes = imageBytes + tableBytes,
                             .usage = rhi::BufferUsage::TransferDst,
                             .memoryUsage = rhi::MemoryUsage::GpuToCpu,
                             .initialState = rhi::ResourceState::CopyDst,
                             .importedOwnership =
                                 frame_graph::ImportedResourceOwnership::ExternalOwner,
                             .lifetime = frame_graph::FrameResourceLifetime::ImportedPersistent});
                        DUCT_TRY(builder.BeginPass(
                            "cluster_test_readback", frame_graph::PassType::Copy,
                            [&, color, cluster,
                             dest](frame_graph::ExecuteContext& execute) -> Result<void> {
                                DUCT_TRY_ASSIGN(auto texture,
                                                execute.ResolveTexture(
                                                    color, frame_graph::FrameAccessIntent::Read));
                                DUCT_TRY_ASSIGN(auto buffer,
                                                execute.ResolveBuffer(
                                                    dest, frame_graph::FrameAccessIntent::Write));
                                DUCT_TRY(execute.commandList.CopyTextureToBuffer(texture, buffer,
                                                                                 pitch));
                                if (cluster != frame_graph::kInvalidResourceHandle) {
                                    DUCT_TRY_ASSIGN(
                                        auto source,
                                        execute.ResolveBuffer(
                                            cluster, frame_graph::FrameAccessIntent::Read));
                                    DUCT_TRY(execute.commandList.CopyBufferRegion(
                                        source, 0, buffer, imageBytes, tableBytes));
                                }
                                return Result<void>::Ok();
                            },
                            {.hasSideEffects = true}));
                        for (auto source : {color, cluster}) {
                            if (source != frame_graph::kInvalidResourceHandle)
                                DUCT_TRY(builder.Read(source, rhi::ResourceState::CopySrc,
                                                      frame_graph::FrameAccessStage::Transfer,
                                                      frame_graph::FrameQueueIntent::Graphics));
                        }
                        return builder.Write(dest, rhi::ResourceState::CopyDst,
                                             frame_graph::FrameAccessStage::Transfer,
                                             frame_graph::FrameQueueIntent::Graphics);
                    }));
            LinearFrame result{.image = std::vector<std::byte>(imageBytes),
                               .table = std::vector<std::uint32_t>(tableWords),
                               .rowPitch = pitch,
                               .display = std::move(display)};
            DUCT_TRY(device.ReadBuffer(staging, 0, result.image));
            if (tableWords)
                DUCT_TRY(device.ReadBuffer(staging, imageBytes,
                                           std::as_writable_bytes(std::span{result.table})));
            return Result<LinearFrame>::Ok(std::move(result));
        }();
        device.DestroyBuffer(staging);
        return captured;
    }

    static auto Sample(const LinearFrame& frame, std::uint32_t x, std::uint32_t y,
                       std::uint32_t channel) -> float {
        std::uint16_t half;
        const auto offset = std::size_t(y) * frame.rowPitch + 8 * x + 2 * channel;
        std::memcpy(&half, frame.image.data() + offset, sizeof(half));
        return duct::math::HalfBitsToFloat(half);
    }

    // Independent double-precision oracle for the known white, dielectric roughness-1 quad.
    static auto Expected(float3 pixel, float3 light, float cd,
                         std::optional<std::array<float, 2>> cone) -> double {
        const auto ray = light - pixel;
        const double d =
            std::sqrt(double(ray.x) * ray.x + double(ray.y) * ray.y + double(ray.z) * ray.z);
        if (d == 0 || d >= kRange)
            return 0;
        const double nl = ray.z / d;
        double a = 1;
        if (cone) {
            const double inner = (*cone)[0], outer = (*cone)[1];
            a = inner <= outer ? double(nl >= outer)
                               : std::pow(std::clamp((nl - outer) / (inner - outer), 0.0, 1.0), 2);
        }
        const auto eye = float3{0, 0, 5} - pixel;
        const double magnitude =
            std::sqrt(double(eye.x) * eye.x + double(eye.y) * eye.y + double(eye.z) * eye.z);
        const double nv = eye.z / magnitude;
        const double lv = (double(eye.x) * ray.x + double(eye.y) * ray.y + double(eye.z) * ray.z) /
                          (magnitude * d);
        const double hv = std::sqrt((1 + lv) * 0.5);
        const double fresnel = 0.04 + 0.96 * std::pow(1 - hv, 5);
        const double pi = std::acos(-1.0);
        const double brdf = ((1 - fresnel) + fresnel / ((1 + nv) * (1 + nl))) / pi;
        return cd * nl * brdf * a * std::pow(1 - std::pow(d / kRange, 4), 2) /
               (std::max)(d * d, 0.0001);
    }
};

class ForwardLocalShadowVisibility : public ForwardClusteredLights {
  protected:
    auto Scene() -> duct::Result<void> {
        using namespace duct;
        DUCT_TRY(Prepare(255));
        scene_->world.ForEachEntityWith<scene::MeshRenderer>(
            [](auto, auto& renderer) { renderer.visible = false; });
        RegisterMaterial(scene_->resources, scene_->assets, kWhite, "/local_visibility/white.mat",
                         {1, 1, 1, 1}, MaterialAlphaMode::Opaque, true);
        RegisterMaterial(scene_->resources, scene_->assets, kBlend, "/local_visibility/blend.mat",
                         {1, 1, 1, .5F}, MaterialAlphaMode::Blend, true);
        RegisterMaterial(scene_->resources, scene_->assets, kMasked, "/local_visibility/mask.mat",
                         {1, 1, 1, 1}, MaterialAlphaMode::Mask, true);
        return Result<void>::Ok();
    }

    auto Plane(float3 origin, float3 normal, float left, float right, float halfHeight,
               AssetId material = kWhite, bool mirror = false)
        -> duct::Result<duct::ecs::EntityHandle> {
        using namespace duct;
        const auto mesh = AssetId{0x3274, ++serial_};
        auto geometry = [&] {
            auto quad = MakeQuadMesh(left, right, -halfHeight, halfHeight);
            if (material != kMasked)
                return quad;
            auto src = quad.GetVertices();
            std::vector<StaticMeshVertex> vertices(src.begin(), src.end());
            for (auto& v : vertices)
                v.color.w = ((v.position.x <= left) != mirror) ? 0.F : 1.F;
            return MeshResource(std::move(vertices), {0, 1, 2, 0, 2, 3},
                                std::vector<MeshResource::SubMesh>{{0, 6, 0}});
        }();
        RegisterMesh(scene_->resources, scene_->assets, mesh,
                     ("/local_visibility/" + std::to_string(serial_) + ".mesh").c_str(),
                     std::move(geometry));
        DUCT_TRY_ASSIGN(auto entity, scene_->scene.CreateEntity());
        DUCT_TRY_ASSIGN(auto rotation, math::TryFromToRotation({0, 0, 1}, normal));
        scene::Transform pose;
        pose.position = origin;
        pose.rotation = rotation;
        if (mirror)
            pose.scale.x = -1.F;
        DUCT_TRY(scene_->scene.SetTransform(entity, pose));
        DUCT_TRY_ASSIGN(auto renderer, scene_->world.AddComponent<scene::MeshRenderer>(entity));
        renderer.get().meshRef.assetId = mesh;
        renderer.get().materials = {{material}};
        return Result<ecs::EntityHandle>::Ok(entity);
    }

    static auto Camera(float3 direction, float distance, bool perspective = false,
                       float halfWidth = 1.F) -> duct::scene::CameraView {
        using namespace duct;
        scene::CameraView camera;
        camera.hasActiveCamera = true;
        camera.cameraPosition = direction * distance;
        const auto up = std::abs(direction.y) > .9F ? float3{0, 0, -1} : float3{0, 1, 0};
        camera.viewMatrix =
            float4x4::TryLookAt(camera.cameraPosition, camera.cameraPosition + direction, up)
                .Unwrap();
        camera.projectionMatrix =
            perspective
                ? float4x4::TryPerspective(.95F, float(kExtent.width) / kExtent.height, .02F, 12.F)
                      .Unwrap()
                : float4x4::Ortho(-halfWidth, halfWidth, -halfWidth, halfWidth, .02F, 12.F);
        camera.viewProjectionMatrix = camera.projectionMatrix * camera.viewMatrix;
        return camera;
    }

    struct Visibility {
        std::vector<float> data;
        auto At(unsigned x, unsigned y) const -> float { return data[y * kExtent.width + x]; }
    };

    template <class Light>
    auto Measure(Light& light, const duct::scene::CameraView& camera,
                 std::string_view artifact = {}) -> duct::Result<Visibility> {
        using namespace duct;
        light.enabled = false;
        DUCT_TRY_ASSIGN(auto baseline, CaptureLinear(0, {}, camera));
        light.enabled = true;
        light.castsShadow = false;
        DUCT_TRY_ASSIGN(auto reference, CaptureLinear(1, {}, camera));
        light.castsShadow = true;
        DUCT_TRY_ASSIGN(auto shadowed, CaptureLinear(1, {}, camera));
        Visibility result{std::vector<float>(kExtent.width * kExtent.height, -1.F)};
        for (unsigned y = 0; y < kExtent.height; ++y) {
            for (unsigned x = 0; x < kExtent.width; ++x) {
                const float off = Sample(baseline, x, y, 0);
                const float full = Sample(reference, x, y, 0) - off;
                const float shadow = Sample(shadowed, x, y, 0) - off;
                if (full > .0005F)
                    result.data[y * kExtent.width + x] = shadow / full;
            }
        }
        if (!artifact.empty()) {
            DUCT_TRY_ASSIGN(auto evidence, tests::rendering::detail::CurrentGpuGateEvidenceRoot());
            if (evidence) {
                const auto name = *evidence / ("visibility_" + std::string(artifact) + ".f32");
                DUCT_TRY(io::WriteBinaryFileAtomic(name, std::as_bytes(std::span{result.data})));
            }
        }
        return Result<Visibility>::Ok(std::move(result));
    }

    void EnableSun(bool active) {
        scene_->world.ForEachEntityWith<duct::scene::DirectionalLight>([&](auto, auto& light) {
            light.intensity = active ? .5F : 0.F;
            light.castsShadow = active;
        });
    }

    static constexpr AssetId kWhite{0x3275, 0}, kBlend{0x3276, 0}, kMasked{0x3277, 0};

  private:
    std::uint64_t serial_ = 0;
};

TEST_F(ForwardLocalShadowVisibility, PointFacesAndTransparentReceiverUseTheirOwnShadowRecord) {
    using namespace duct;
    const auto setup = Scene();
    ASSERT_TRUE(setup.IsOk()) << FormatError(setup.GetError());
    const auto lamp = scene_->scene.CreateEntity().Unwrap();
    auto& light =
        scene_->world
            .AddComponent<scene::PointLight>(lamp, scene::PointLight{.intensity = 8, .range = 4})
            .Unwrap()
            .get();
    unsigned index = 0;
    for (const auto direction : render_assets::kCubeForward) {
        ASSERT_TRUE(
            Plane(direction * 1.6F, -direction, -1.04F, 1.04F, 1.04F, index == 5 ? kBlend : kWhite)
                .IsOk());
        ASSERT_TRUE(Plane(direction * .6F, -direction, -.20F, .20F, .20F).IsOk());
        ++index;
    }
    index = 0;
    for (const auto direction : render_assets::kCubeForward) {
        auto result = Measure(light, Camera(direction, .95F), "point" + std::to_string(index++));
        ASSERT_TRUE(result.IsOk()) << FormatError(result.GetError());
        const auto& visibility = result.Unwrap();
        EXPECT_GE(visibility.At(64, 48), 0.F);
        EXPECT_LE(visibility.At(64, 48), .02F);
        EXPECT_GE(visibility.At(12, 48), .98F);
        std::printf("[Local shadow] point %g,%g,%g: core=%g lit=%g\n", direction.x, direction.y,
                    direction.z, visibility.At(64, 48), visibility.At(12, 48));
    }
    EnableSun(true); // A pure clustered local shadow initialized Set 3 first.
    const auto combined = CaptureLinear(1, {}, Camera({0, 0, 1}, .95F), [](const auto& builder) {
        EXPECT_EQ(std::ranges::count_if(
                      builder.GetDeclarations(),
                      [](const auto& pass) { return pass.name.starts_with("shadow_depth_"); }),
                  4);
        EXPECT_EQ(std::ranges::count_if(builder.GetDeclarations(),
                                        [](const auto& pass) {
                                            return pass.name.starts_with("local_shadow_atlas/");
                                        }),
                  1);
    });
    ASSERT_TRUE(combined.IsOk()) << FormatError(combined.GetError());
}

TEST_F(ForwardLocalShadowVisibility, SpotConeEndpointsAndMaskedReceiverShadow) {
    using namespace duct;
    const auto setup = Scene();
    ASSERT_TRUE(setup.IsOk()) << FormatError(setup.GetError());
    ASSERT_TRUE(Plane({0, 0, 2}, {0, 0, -1}, -1.1F, 1.1F, 1.1F).IsOk());
    const auto mask = Plane({.03F, 0, .6F}, {0, 0, 1}, -.20F, .20F, .24F, kMasked, true);
    ASSERT_TRUE(mask.IsOk()) << FormatError(mask.GetError());
    EnableSun(true);
    const auto first = CaptureLinear(0, {}, Camera({0, 0, 1}, .9F), [](const auto& builder) {
        EXPECT_EQ(std::ranges::count_if(
                      builder.GetDeclarations(),
                      [](const auto& pass) { return pass.name.starts_with("shadow_depth_"); }),
                  4);
    });
    ASSERT_TRUE(first.IsOk()) << FormatError(first.GetError());
    EnableSun(false);
    const auto lamp = scene_->scene.CreateEntity().Unwrap();
    auto& spot =
        scene_->world
            .AddComponent<scene::SpotLight>(lamp, scene::SpotLight{.intensity = 18, .range = 4})
            .Unwrap()
            .get();
    for (float degrees : {30.F, 74.F, 76.F, 89.99F, 90.F}) {
        for (const bool perspective : {false, true}) {
            const auto camera = Camera({0, 0, 1}, .9F, perspective);
            spot.innerHalfAngle = spot.outerHalfAngle = degrees * math::kPi / 180.F;
            const float tilt = (degrees - .5F) * math::kPi / 180.F;
            scene::Transform pose;
            pose.rotation = math::Quat::FromAxisAngle({0, 1, 0}, tilt);
            ASSERT_TRUE(scene_->scene.SetTransform(lamp, pose).IsOk());
            auto result = Measure(spot, camera,
                                  "spot" + std::to_string(degrees) + (perspective ? "_p" : "_o"));
            ASSERT_TRUE(result.IsOk()) << FormatError(result.GetError());
            const auto solid = result.Unwrap().At(44, 48);
            EXPECT_GE(solid, 0.F) << degrees << ' ' << perspective;
            EXPECT_LE(solid, .02F) << degrees << ' ' << perspective;
            EXPECT_GE(result.Unwrap().At(64, 48), .98F) << degrees << ' ' << perspective;
            EXPECT_EQ(result.Unwrap().At(108, 48), -1.F) << degrees << ' ' << perspective;
            std::printf("[Local shadow] spot %g perspective=%d: core=%g hole=%g\n", degrees,
                        perspective ? 1 : 0, solid, result.Unwrap().At(64, 48));
        }
    }
}

TEST_F(ForwardLocalShadowVisibility, RectanglePenumbraGrowsWithBlockerSeparation) {
    using namespace duct;
    const auto setup = Scene();
    ASSERT_TRUE(setup.IsOk()) << FormatError(setup.GetError());
    auto receiver = Plane({0, 0, 2}, {0, 0, -1}, -1.1F, 1.1F, 1.1F);
    ASSERT_TRUE(receiver.IsOk()) << FormatError(receiver.GetError());
    const auto blocker = Plane({0, 0, 1.3F}, {0, 0, 1}, 0.F, .8F, .8F);
    ASSERT_TRUE(blocker.IsOk()) << FormatError(blocker.GetError());
    const auto lamp = scene_->scene.CreateEntity().Unwrap();
    auto& light =
        scene_->world
            .AddComponent<scene::RectangleLight>(
                lamp,
                scene::RectangleLight{.luminance = 750, .width = .16F, .height = .10F, .range = 4})
            .Unwrap()
            .get();
    // At z=2 on the +Z face, the 128 tile has 108 nominal pixels. Even the
    // far blocker's major penumbra radius stays below the filter's 8 px cap.
    EXPECT_LT(.08F * 54.F / 2.F * (2.F / .45F - 1.F), 8.F);
    std::array<unsigned, 2> widths{};
    const auto camera = Camera({0, 0, 1}, 1.5F);
    for (const auto [i, depth] : {std::pair{0U, 1.3F}, {1U, .45F}}) {
        scene::Transform pose;
        pose.position.z = depth;
        ASSERT_TRUE(scene_->scene.SetTransform(blocker.Unwrap(), pose).IsOk());
        const auto measured = Measure(light, camera, "rectangle" + std::to_string(i));
        ASSERT_TRUE(measured.IsOk()) << FormatError(measured.GetError());
        const auto& v = measured.Unwrap();
        EXPECT_GE(v.At(24, 48), 0.F);
        EXPECT_LE(v.At(24, 48), .02F);
        EXPECT_GE(v.At(105, 48), .98F);
        for (unsigned x = 32; x < 97; ++x) {
            float average = 0.F;
            for (unsigned y = 24; y < 73; ++y)
                average += v.At(x, y) / 49.F;
            if (average > .1F && average < .9F)
                ++widths[i];
        }
    }
    EXPECT_GT(widths[1], widths[0]);
    std::printf("[Local shadow] Rectangle 10-90 width: near=%u far=%u pixels\n", widths[0],
                widths[1]);
    for (const float depth : {-.2F, 0.F}) {
        ASSERT_TRUE(
            scene_->scene.SetTransform(blocker.Unwrap(), {.position = {0, 0, depth}}).IsOk());
        const auto unblocked = Measure(light, camera);
        ASSERT_TRUE(unblocked.IsOk()) << FormatError(unblocked.GetError());
        EXPECT_GE(unblocked.Unwrap().At(24, 48), .98F) << depth;
    }
    float worst = 1.F;
    for (const auto direction :
         {math::Normalize(float3{1, 0, 1}), math::Normalize(float3{-1, 0, 1}),
          math::Normalize(float3{0, 1, 1}), math::Normalize(float3{0, -1, 1})}) {
        const auto rotation = math::TryFromToRotation({0, 0, 1}, -direction).Unwrap();
        ASSERT_TRUE(scene_->scene
                        .SetTransform(receiver.Unwrap(),
                                      {.position = 2.F * direction, .rotation = rotation})
                        .IsOk());
        const auto unblocked = Measure(light, Camera(direction, .95F));
        ASSERT_TRUE(unblocked.IsOk()) << FormatError(unblocked.GetError());
        for (unsigned y = 42; y < 55; ++y)
            for (unsigned x = 58; x < 71; ++x)
                worst = (std::min)(worst, unblocked.Unwrap().At(x, y));
    }
    EXPECT_GE(worst, .98F);
    std::printf("[Local shadow] rectangle unoccluded hemisphere seams min=%g\n", worst);
}

TEST_F(ForwardLocalShadowVisibility, TwelveCubeSeamsAndClosedMillimeterWall) {
    using namespace duct;
    const auto setup = Scene();
    ASSERT_TRUE(setup.IsOk()) << FormatError(setup.GetError());
    const auto receiver = Plane({}, {0, 0, 1}, -1.2F, 1.2F, 1.2F);
    ASSERT_TRUE(receiver.IsOk()) << FormatError(receiver.GetError());

    std::vector<StaticMeshVertex> vertices;
    for (const float z : {0.F, .001F}) {
        for (const auto& p :
             {float3{-.45F, -.45F, z}, {.45F, -.45F, z}, {.45F, .45F, z}, {-.45F, .45F, z}}) {
            vertices.push_back({p, {0, 0, 1}, {}, {1, 0, 0, 1}});
        }
    }
    const AssetId wallMesh{0x3281, 0};
    RegisterMesh(scene_->resources, scene_->assets, wallMesh, "/local_visibility/thin.mesh",
                 MeshResource(std::move(vertices),
                              {0, 2, 1, 0, 3, 2, 4, 5, 6, 4, 6, 7, 0, 1, 5, 0, 5, 4,
                               1, 2, 6, 1, 6, 5, 2, 3, 7, 2, 7, 6, 3, 0, 4, 3, 4, 7},
                              std::vector<MeshResource::SubMesh>{{0, 36, 0}}));
    const auto wall = scene_->scene.CreateEntity().Unwrap();
    auto& wallRenderer = scene_->world.AddComponent<scene::MeshRenderer>(wall).Unwrap().get();
    wallRenderer.meshRef.assetId = wallMesh;
    wallRenderer.materials = {{kWhite}};
    const auto lamp = scene_->scene.CreateEntity().Unwrap();
    auto& light =
        scene_->world
            .AddComponent<scene::PointLight>(lamp, scene::PointLight{.intensity = 14, .range = 4})
            .Unwrap()
            .get();
    constexpr std::array axes{float3{1, 0, 0}, float3{0, 1, 0}, float3{0, 0, 1}};
    float maxJump = 0.F;
    float minLitFraction = 1.F;
    unsigned id = 0;
    for (unsigned a = 0; a < axes.size(); ++a) {
        for (unsigned b = a + 1; b < axes.size(); ++b) {
            for (const float u : {-1.F, 1.F}) {
                for (const float v : {-1.F, 1.F}) {
                    const auto direction = math::Normalize(u * axes[a] + v * axes[b]);
                    const auto pose = math::TryFromToRotation({0, 0, 1}, -direction).Unwrap();
                    ASSERT_TRUE(scene_->scene
                                    .SetTransform(receiver.Unwrap(),
                                                  {.position = 2.F * direction, .rotation = pose})
                                    .IsOk());
                    ASSERT_TRUE(
                        scene_->scene
                            .SetTransform(wall, {.position = .7F * direction, .rotation = pose})
                            .IsOk());
                    const auto camera = Camera(direction, .95F);
                    const auto separator = u * axes[a] - v * axes[b];
                    const auto screen =
                        camera.viewMatrix * float4{separator.x, separator.y, separator.z, 0};
                    const bool horizontal = std::abs(screen.x) >= std::abs(screen.y);
                    const auto x = horizontal ? 8U : 0U, y = horizontal ? 0U : 8U;
                    for (const bool blocked : {false, true}) {
                        scene_->world.TryGetComponent<scene::MeshRenderer>(wall)->visible = blocked;
                        const auto m =
                            Measure(light, camera,
                                    "seam" + std::to_string(id) + (blocked ? "_dark" : "_lit"));
                        ASSERT_TRUE(m.IsOk()) << FormatError(m.GetError());
                        const float first = m.Unwrap().At(64 - x, 48 - y);
                        const float second = m.Unwrap().At(64 + x, 48 + y);
                        EXPECT_GE(first, 0.F);
                        EXPECT_GE(second, 0.F);
                        maxJump = (std::max)(maxJump, std::abs(first - second));
                        if (blocked) {
                            EXPECT_LE(first, .02F);
                            EXPECT_LE(second, .02F);
                        } else {
                            unsigned lit = 0;
                            for (unsigned j = 32; j < 65; ++j)
                                for (unsigned i = 48; i < 81; ++i)
                                    lit += m.Unwrap().At(i, j) >= .98F ? 1U : 0U;
                            minLitFraction = (std::min)(minLitFraction, float(lit) / (33 * 33));
                        }
                    }
                    ++id;
                }
            }
        }
    }
    EXPECT_LE(maxJump, .03F);
    EXPECT_GE(minLitFraction, .99F);
    std::printf("[Local shadow] max seam jump=%g, worst unoccluded sloped coverage=%g\n", maxJump,
                minLitFraction);
    auto wallRotation = math::TryFromToRotation({0, 0, 1}, {1, 0, 0}).Unwrap();
    ASSERT_TRUE(
        scene_->scene.SetTransform(wall, {.position = {0, 0, 1.55F}, .rotation = wallRotation})
            .IsOk());
    const auto receiverRotation = math::TryFromToRotation({0, 0, 1}, {0, 0, -1}).Unwrap();
    ASSERT_TRUE(
        scene_->scene
            .SetTransform(receiver.Unwrap(), {.position = {0, 0, 2}, .rotation = receiverRotation})
            .IsOk());
    ASSERT_TRUE(scene_->scene.SetTransform(lamp, {.position = {-.6F, 0, .3F}}).IsOk());
    const auto contact = Measure(light, Camera({0, 0, 1}, 1.1F), "contact");
    ASSERT_TRUE(contact.IsOk()) << FormatError(contact.GetError());
    float separation = 0.F;
    for (unsigned x = 63; x > 45; --x) {
        float line = 0.F;
        for (unsigned y = 36; y < 61; ++y)
            line += contact.Unwrap().At(x, y) / 25.F;
        if (line <= .5F) {
            separation = float(64U - x) * 2.F / kExtent.width;
            break;
        }
        separation = 1.F;
    }
    const float texel = 2.F * 1.7F / (128.F - 20.F);
    EXPECT_LE(separation, texel);
    std::printf("[Local shadow] contact separation=%g internal texels\n", separation / texel);
}

TEST_F(ForwardLocalShadowVisibility, LitTileEdgeIgnoresItsOppositeDepthNeighbor) {
    using namespace duct;
    const auto setup = Scene();
    ASSERT_TRUE(setup.IsOk()) << FormatError(setup.GetError());
    // Morton places +X and -X next to each other. Only +X has the near occluder;
    // the -X receiver approaches both nominal vertical edges without obstruction.
    ASSERT_TRUE(Plane({.6F, 0, 0}, {-1, 0, 0}, -1.1F, 1.1F, 1.1F).IsOk());
    ASSERT_TRUE(Plane({-1.6F, 0, 0}, {1, 0, 0}, -1.7F, 1.7F, 1.7F).IsOk());
    const auto lamp = scene_->scene.CreateEntity().Unwrap();
    auto& light =
        scene_->world
            .AddComponent<scene::PointLight>(lamp, scene::PointLight{.intensity = 14, .range = 4})
            .Unwrap()
            .get();
    const auto result = Measure(light, Camera({-1, 0, 0}, .95F, false, 1.6F), "opposite_neighbor");
    ASSERT_TRUE(result.IsOk()) << FormatError(result.GetError());
    float worst = 1.F;
    for (unsigned y = 34; y < 63; ++y) {
        for (const unsigned x : {0U, 1U, 2U, 126U, 127U, 128U})
            worst = (std::min)(worst, result.Unwrap().At(x, y));
    }
    EXPECT_GE(worst, .98F);
    std::printf("[Local shadow] lit tile edges with opposite-depth neighbor min=%g\n", worst);
}

TEST_F(ForwardLocalShadowVisibility, PixelNoiseDoesNotRepeatAt64Pixels) {
    using namespace duct;
    const auto setup = Scene();
    ASSERT_TRUE(setup.IsOk()) << FormatError(setup.GetError());
    ASSERT_TRUE(Plane({0, 0, 1.5F}, {0, 0, -1}, -1.4F, 1.4F, 1.1F).IsOk());
    ASSERT_TRUE(Plane({.132F, 0, .75F}, {0, 0, 1}, 0, .8F, .8F).IsOk());
    const auto lamp = scene_->scene.CreateEntity().Unwrap();
    auto& light =
        scene_->world
            .AddComponent<scene::PointLight>(lamp, scene::PointLight{.intensity = 12, .range = 4})
            .Unwrap()
            .get();
    auto camera = Camera({0, 0, 1}, .95F);
    const auto first = Measure(light, camera);
    ASSERT_TRUE(first.IsOk()) << FormatError(first.GetError());
    // Pan left in camera space by exactly 64 pixels; the compared samples hit the same surface.
    camera.cameraPosition.x += 128.F / kExtent.width;
    camera.viewMatrix = float4x4::TryLookAt(camera.cameraPosition,
                                            camera.cameraPosition + float3{0, 0, 1}, {0, 1, 0})
                            .Unwrap();
    camera.viewProjectionMatrix = camera.projectionMatrix * camera.viewMatrix;
    const auto shifted = Measure(light, camera);
    ASSERT_TRUE(shifted.IsOk()) << FormatError(shifted.GetError());
    unsigned distinct = 0;
    for (unsigned y = 24; y < 73; ++y)
        for (unsigned x = 44; x < 51; ++x) {
            const auto a = first.Unwrap().At(x, y);
            const auto b = shifted.Unwrap().At(x + 64, y);
            if (a >= 0.F && b >= 0.F && std::abs(a - b) > .03F)
                ++distinct;
        }
    EXPECT_GT(distinct, 10U);
    std::printf("[Local shadow] non-repeating 64px phases: %u of 343 comparisons\n", distinct);
}

TEST_F(ForwardClusteredLights, GrazingNormalMapKeepsDirectionalAndPointLight) {
    using namespace duct;
    using resource::TextureResource;
    scene_ = std::make_unique<duct::tests::rendering::ForwardGpuScene>();
    auto& scene = *scene_;
    const AssetId meshId{0x8105, 0}, materialId{0x8106, 0}, normalId{0x8107, 0};
    RegisterMesh(scene.resources, scene.assets, meshId, "/grazing/quad",
                 MakeQuadMesh(-.75F, .75F, -.75F, .75F));
    // At the center, Ng = +Z and V = +Z; this texture tilts N past the view toward +X.
    auto normal = scene.resources.RegisterLoaded<TextureResource>(
        "/grazing/normal",
        TextureResource(1, 1, resource::TextureFormat::R8G8B8A8_UNorm,
                        {std::byte{250}, std::byte{128}, std::byte{108}, std::byte{255}}));
    ASSERT_TRUE(normal.IsOk()) << FormatError(normal.GetError());
    ASSERT_TRUE(scene.assets
                    .RegisterAsset(normalId, "/grazing/normal",
                                   resource::Traits<TextureResource>::GetTypeHash())
                    .IsOk());
    resource::MaterialTextureSlots slots;
    slots.normalMap.texture.assetId = normalId;
    auto material = scene.resources.RegisterLoaded<MaterialResource>(
        "/grazing/material", MaterialResource({1, 1, 1, 1}, 0, 1, 1, {}, slots));
    ASSERT_TRUE(material.IsOk()) << FormatError(material.GetError());
    ASSERT_TRUE(scene.assets
                    .RegisterAsset(materialId, "/grazing/material",
                                   resource::Traits<MaterialResource>::GetTypeHash())
                    .IsOk());
    AddRenderable(scene.scene, scene.world, meshId, materialId, 0);
    const auto sun = scene.scene.CreateEntity().Unwrap();
    ASSERT_TRUE(scene.scene
                    .SetTransform(
                        sun, {.rotation = math::TryFromToRotation({0, 0, -1}, {1, 0, 0}).Unwrap()})
                    .IsOk());
    ASSERT_TRUE(
        scene.world
            .AddComponent<scene::DirectionalLight>(
                sun,
                scene::DirectionalLight{.color = {1, 0, 0}, .intensity = 2, .ambientStrength = 0})
            .IsOk());
    const auto point = scene.scene.CreateEntity().Unwrap();
    ASSERT_TRUE(scene.scene.SetTransform(point, {.position = {1, 0, .25F}}).IsOk());
    ASSERT_TRUE(scene.world
                    .AddComponent<scene::PointLight>(
                        point, scene::PointLight{.color = {0, 1, 0}, .intensity = 2, .range = 2})
                    .IsOk());
    render_runtime::CreateOptions options;
    options.output = render_runtime::ViewportOutput::ViewportTexture;
    options.environmentPolicy = render_runtime::EnvironmentPolicy::AllowNoEnvironment;
    auto started = scene.Start(setup_->context, DUCT_SHADER_DIR, options, kRenderOwner);
    ASSERT_TRUE(started.IsOk()) << FormatError(started.GetError());
    auto capture = CaptureLinear(1);
    ASSERT_TRUE(capture.IsOk()) << FormatError(capture.GetError());
    EXPECT_GT(Sample(capture.Unwrap(), 64, 48, 0), .1F); // Directional only.
    EXPECT_GT(Sample(capture.Unwrap(), 64, 48, 1), .1F); // Clustered point only.
    EXPECT_FLOAT_EQ(Sample(capture.Unwrap(), 64, 48, 2), 0.F);
}

TEST_F(ForwardClusteredLights, SmoothDielectricKeepsTheAlignedGgxPeak) {
    constexpr float roughness = .05F;
    // A black dielectric isolates the Fresnel specular term from diffuse and ambient.
    auto prepared = Prepare(255, true, {}, std::nullopt, false, {0, 0, 0}, roughness);
    ASSERT_TRUE(prepared.IsOk()) << duct::FormatError(prepared.GetError());
    auto captured = CaptureLinear(0);
    ASSERT_TRUE(captured.IsOk()) << duct::FormatError(captured.GetError());

    // At the center of the odd-sized view, L = V = H = +Z. Account for the flat
    // normal texture's UNORM8 encoding of (0.5, 0.5, 1).
    const double nz = 1.0 / std::sqrt(1.0 + 2.0 / (255.0 * 255.0));
    const double alphaSquared = std::pow(static_cast<double>(roughness), 4.0);
    const double ggxDenominator = (1.0 - nz * nz) + alphaSquared * nz * nz;
    const double distribution = alphaSquared / (std::acos(-1.0) * ggxDenominator * ggxDenominator);
    const double k = std::pow(1.0 + roughness, 2.0) / 8.0;
    const double smith = nz / (nz * (1.0 - k) + k);
    const double reference = 2.0 * .04 * distribution * smith * smith / (4.0 * nz);
    EXPECT_NEAR(Sample(captured.Unwrap(), kExtent.width / 2, kExtent.height / 2, 0), reference,
                reference * .02);
}

TEST_F(ForwardClusteredLights, InertEnvironmentLightsGlossySurfaceFromARectangle) {
    using namespace duct;
    constexpr float roughness = .5F;
    constexpr float halfSize = .35F;
    auto prepared = Prepare(255, false, {}, std::nullopt, false, {0, 0, 0}, roughness);
    ASSERT_TRUE(prepared.IsOk()) << FormatError(prepared.GetError());
    const auto lamp = scene_->scene.CreateEntity().Unwrap();
    ASSERT_TRUE(scene_->scene
                    .SetTransform(lamp, {.position = {0, 0, 1}, .rotation = math::Quat{1, 0, 0, 0}})
                    .IsOk());
    ASSERT_TRUE(
        scene_->world
            .AddComponent<scene::RectangleLight>(lamp, scene::RectangleLight{.luminance = 1,
                                                                             .width = 2 * halfSize,
                                                                             .height = 2 * halfSize,
                                                                             .range = 10})
            .IsOk());
    const auto rendered = CaptureLinear(1);
    ASSERT_TRUE(rendered.IsOk()) << FormatError(rendered.GetError());
    const double nz = 1.0 / std::sqrt(1.0 + 2.0 / (255.0 * 255.0));
    constexpr int count = 128;
    constexpr double step = 2.0 * halfSize / count;
    constexpr double k = (1 + roughness) * (1 + roughness) / 8;
    constexpr double alphaSquared = roughness * roughness * roughness * roughness;
    const double gv = nz / (k + (1 - k) * nz);
    double reference = 0;
    for (int j = 0; j < count; ++j) {
        for (int i = 0; i < count; ++i) {
            const double x = (i + .5) * step - halfSize, y = (j + .5) * step - halfSize;
            const double distance = std::sqrt(1 + x * x + y * y);
            const double lz = 1 / distance;
            const double nl = nz * (1 + (x + y) / 255.0) * lz;
            const double vh = std::sqrt(.5 * (1 + lz));
            const double nh = (nz + nl) / (2 * vh);
            const double denominator = 1 + nh * nh * (alphaSquared - 1);
            const double d = alphaSquared / (std::acos(-1.0) * denominator * denominator);
            const double gl = nl / (k + (1 - k) * nl);
            const double f = .04 + .96 * std::pow(1 - vh, 5);
            reference += (d * gv * gl * f / (4 * nz)) * step * step / std::pow(distance, 3);
        }
    }
    reference *= (1.0 - .0001) * (1.0 - .0001);
    const float measured = Sample(rendered.Unwrap(), kExtent.width / 2, kExtent.height / 2, 0);
    std::printf("[Rectangle LTC] inert center measured=%g reference=%g\n", measured, reference);
    EXPECT_NEAR(measured, reference, reference * .08);
    const auto evidence = tests::rendering::detail::CurrentGpuGateEvidenceRoot();
    ASSERT_TRUE(evidence.IsOk()) << FormatError(evidence.GetError());
    if (evidence.Unwrap()) {
        std::vector<float> luminance;
        luminance.reserve(kExtent.width * kExtent.height);
        for (std::uint32_t y = 0; y < kExtent.height; ++y)
            for (std::uint32_t x = 0; x < kExtent.width; ++x)
                luminance.push_back(.2126F * Sample(rendered.Unwrap(), x, y, 0) +
                                    .7152F * Sample(rendered.Unwrap(), x, y, 1) +
                                    .0722F * Sample(rendered.Unwrap(), x, y, 2));
        const auto written = io::WriteBinaryFileAtomic(*evidence.Unwrap() / "rectangle_inert.f32",
                                                       std::as_bytes(std::span{luminance}));
        ASSERT_TRUE(written.IsOk()) << FormatError(written.GetError());
    }
}

class ForwardRectanglePerformance : public ForwardClusteredLights {
  protected:
    // Keep the debug layer, but do not time GPU-based validation's instrumented shaders.
    auto GpuBasedValidation() const noexcept -> bool override { return false; }
};

TEST_F(ForwardRectanglePerformance, FullViewportRectangleGpuTiming) {
    using namespace duct;
#if defined(_MSC_VER) && defined(_WIN32)
    char* value = nullptr;
    std::size_t length = 0;
    ASSERT_EQ(_dupenv_s(&value, &length, "DUCT_RECTANGLE_GPU_TIMING"), 0);
    const std::unique_ptr<char, decltype(&std::free)> enabled(value, &std::free);
    if (!enabled)
#else
    if (!std::getenv("DUCT_RECTANGLE_GPU_TIMING"))
#endif
        GTEST_SKIP() << "Set DUCT_RECTANGLE_GPU_TIMING for the 1080p timestamp fixture";

    auto prepared = Prepare(255, false, {}, std::nullopt, false, {.5F, .5F, .5F}, .5F);
    ASSERT_TRUE(prepared.IsOk()) << FormatError(prepared.GetError());
    auto& scene = *scene_;
    const auto area = scene.scene.CreateEntity().Unwrap();
    const auto point = scene.scene.CreateEntity().Unwrap();
    const auto spot = scene.scene.CreateEntity().Unwrap();
    const scene::Transform emitter{.position = {0, 0, .25F}, .rotation = math::Quat{1, 0, 0, 0}};
    ASSERT_TRUE(scene.scene.SetTransform(area, emitter).IsOk());
    ASSERT_TRUE(scene.scene.SetTransform(point, emitter).IsOk());
    ASSERT_TRUE(scene.scene.SetTransform(spot, {.position = emitter.position}).IsOk());
    auto& areaLight =
        scene.world
            .AddComponent<scene::RectangleLight>(
                area,
                scene::RectangleLight{
                    .luminance = 3, .width = 1.2F, .height = .8F, .range = 4, .enabled = false})
            .Unwrap()
            .get();
    auto& pointLight =
        scene.world
            .AddComponent<scene::PointLight>(
                point, scene::PointLight{.intensity = .3F, .range = 4, .enabled = false})
            .Unwrap()
            .get();
    auto& spotLight =
        scene.world
            .AddComponent<scene::SpotLight>(
                spot, scene::SpotLight{.intensity = .3F, .range = 4, .enabled = false})
            .Unwrap()
            .get();
    auto camera = MakeExternalCameraView().Unwrap();
    camera.projectionMatrix = float4x4::Ortho(-.7F, .7F, -.394F, .394F, .1F, 20.F);
    camera.viewProjectionMatrix = camera.projectionMatrix * camera.viewMatrix;
    auto& context = setup_->context;
    auto timer = app::GpuFrameTimer::Create(*context.device, 4);
    ASSERT_TRUE(timer.IsOk()) << FormatError(timer.GetError());
    ASSERT_TRUE(timer.Unwrap());
    constexpr render::Extent2D extent{1920, 1080};
    const render::OutputId output{"rectangle-timing"};
    for (std::string_view phase : {"off", "rectangle", "off-return", "point-spot"}) {
        SCOPED_TRACE(phase);
        areaLight.enabled = phase == "rectangle";
        pointLight.enabled = spotLight.enabled = phase == "point-spot";
        std::vector<double> samples;
        for (int frame = 0; frame < 28; ++frame) {
            const auto result = RenderAndReadViewport(
                *context.platform, *context.device, context.primaryPresentationTarget,
                *scene.runtime, *scene.lifecycle, camera, {},
                {{.outputId = output,
                  .camera = render_runtime::ViewExternalCamera{camera},
                  .extent = extent,
                  .enableDepthNormalPrepass = true}},
                nullptr, {}, nullptr, {}, {}, 0.F, timer.Unwrap().get());
            ASSERT_TRUE(result.IsOk()) << FormatError(result.GetError());
            if (frame < 4)
                continue;
            const auto& latest = timer.Unwrap()->Latest();
            ASSERT_EQ(latest.status, app::GpuTimingStatus::Ready);
            const auto pass = std::ranges::find(latest.passes, "scene_color/rectangle-timing",
                                                &app::GpuPassTiming::name);
            ASSERT_NE(pass, latest.passes.end());
            samples.push_back(pass->gpuNs / 1.0e6);
        }
        std::ranges::sort(samples);
        std::printf("[Rectangle timing] %.*s n=%zu P50=%.3f ms P95=%.3f ms\n",
                    static_cast<int>(phase.size()), phase.data(), samples.size(),
                    .5 * (samples[11] + samples[12]), samples[22]);
    }
}

TEST_F(ForwardClusteredLights, AuthoredRectangleKeepsTheNearestEdgeAndUsesOneSidedEmission) {
    using namespace duct;
    ASSERT_TRUE(Prepare(255).IsOk());
    const auto entity = scene_->scene.CreateEntity().Unwrap();
    auto& rectangle =
        scene_->world
            .AddComponent<scene::RectangleLight>(entity, scene::RectangleLight{.luminance = 2.0F,
                                                                               .width = 1.8F,
                                                                               .height = .6F,
                                                                               .range = 1.0F,
                                                                               .enabled = false})
            .Unwrap()
            .get();
    ASSERT_TRUE(
        scene_->scene
            .SetTransform(entity, {.position = {1.2F, 0, .55F}, .rotation = math::Quat{1, 0, 0, 0}})
            .IsOk());
    auto off = CaptureLinear(0);
    ASSERT_TRUE(off.IsOk()) << FormatError(off.GetError());
    rectangle.enabled = true;
    auto on = CaptureLinear(1);
    ASSERT_TRUE(on.IsOk()) << FormatError(on.GetError());
    EXPECT_EQ(on.Unwrap().table[13], 2U);
    EXPECT_FLOAT_EQ(std::bit_cast<float>(on.Unwrap().table[12]), 1.8F);
    EXPECT_FLOAT_EQ(std::bit_cast<float>(on.Unwrap().table[14]), .6F);
    EXPECT_FLOAT_EQ(std::bit_cast<float>(on.Unwrap().table[15]), 1.0F);
    EXPECT_GT(Sample(on.Unwrap(), 64, 48, 0), Sample(off.Unwrap(), 64, 48, 0));
    rectangle.range = .6F;
    auto outside = CaptureLinear(1);
    ASSERT_TRUE(outside.IsOk()) << FormatError(outside.GetError());
    EXPECT_FLOAT_EQ(Sample(outside.Unwrap(), 64, 48, 0), Sample(off.Unwrap(), 64, 48, 0));
    rectangle.range = 1.0F;
    ASSERT_TRUE(scene_->scene.SetTransform(entity, {.position = {1.2F, 0, .55F}}).IsOk());
    auto back = CaptureLinear(1);
    ASSERT_TRUE(back.IsOk()) << FormatError(back.GetError());
    for (const auto x : {44U, 64U, 96U})
        EXPECT_FLOAT_EQ(Sample(back.Unwrap(), x, 48, 0), Sample(off.Unwrap(), x, 48, 0));
}

TEST_F(ForwardClusteredLights, WordBoundariesAndSpotCosinesAgreeWithLinearReference) {
    ASSERT_TRUE(Prepare(255).IsOk());
    auto& world = scene_->world;
    std::vector<duct::ecs::EntityHandle> points;
    for (unsigned i = 0; i < 257; ++i) {
        auto entity = scene_->scene.CreateEntity();
        ASSERT_TRUE(entity.IsOk());
        points.push_back(entity.Unwrap());
        ASSERT_TRUE(
            scene_->scene.SetTransform(entity.Unwrap(), {.position = kPointPosition}).IsOk());
        ASSERT_TRUE(world
                        .AddComponent<duct::scene::PointLight>(
                            entity.Unwrap(), duct::scene::PointLight{.color = {1, 0, 0},
                                                                     .intensity = 0.02F,
                                                                     .range = kRange,
                                                                     .enabled = false})
                        .IsOk());
    }
    auto off = CaptureLinear(0);
    ASSERT_TRUE(off.IsOk()) << duct::FormatError(off.GetError());
    for (const auto count : {1U, 31U, 32U, 33U, 255U, 256U, 257U, 0U, 1U}) {
        SCOPED_TRACE(count);
        for (std::size_t i = 0; i < points.size(); ++i)
            world.TryGetComponent<duct::scene::PointLight>(points[i])->enabled = i < count;
        auto actual = CaptureLinear(count);
        ASSERT_TRUE(actual.IsOk()) << duct::FormatError(actual.GetError());
        for (const auto x : {3U, 32U, 64U, 96U, 125U}) {
            const float px = (2.0F * (static_cast<float>(x) + 0.5F) / kExtent.width) - 1.0F;
            const double delta = std::abs(px) < 0.75F
                                     ? count * Expected({px, 0, 0}, kPointPosition, 0.02F, {})
                                     : 0.0;
            const auto expected = Sample(off.Unwrap(), x, 48, 0) + delta;
            EXPECT_NEAR(Sample(actual.Unwrap(), x, 48, 0), expected, 0.002 + 0.002 * expected);
            EXPECT_FLOAT_EQ(Sample(actual.Unwrap(), x, 48, 1), Sample(off.Unwrap(), x, 48, 1));
            if (count && delta > 0) {
                const auto words = (count + 31) / 32;
                const auto cell = (5 * 4 + 48 / 32) * 5 + x / 32;
                unsigned hits = 0;
                for (unsigned word = 0; word < words; ++word)
                    hits += std::popcount(actual.Unwrap().table[count * 16 + cell * words + word]);
                EXPECT_EQ(hits, count);
            }
        }
    }
    world.TryGetComponent<duct::scene::PointLight>(points.front())->enabled = false;
    auto spot = scene_->scene.CreateEntity();
    ASSERT_TRUE(spot.IsOk());
    const auto rad = duct::math::kPi / 180.0F;
    auto added = world.AddComponent<duct::scene::SpotLight>(
        spot.Unwrap(), duct::scene::SpotLight{.color = {0, 1, 0}, .intensity = 2, .range = kRange});
    ASSERT_TRUE(added.IsOk());
    const auto litX = 88U;
    const float spotX = (2.0F * (static_cast<float>(litX) + 0.5F) / kExtent.width) - 1.0F;
    ASSERT_TRUE(scene_->scene
                    .SetTransform(
                        spot.Unwrap(),
                        {.position = {spotX, 0, 1},
                         .rotation = duct::math::TryFromToRotation({0, 0, 1}, {0, 0, -1}).Unwrap()})
                    .IsOk());
    for (const auto angles : {std::array{0.1F, 0.100001F}, std::array{6.0F, 22.0F}}) {
        added.Unwrap().get().innerHalfAngle = angles[0] * rad;
        added.Unwrap().get().outerHalfAngle = angles[1] * rad;
        const std::array cosines{std::cos(angles[0] * rad), std::cos(angles[1] * rad)};
        EXPECT_EQ(cosines[0] == cosines[1], angles[0] == 0.1F);
        auto actual = CaptureLinear(1);
        ASSERT_TRUE(actual.IsOk()) << duct::FormatError(actual.GetError());
        EXPECT_EQ(actual.Unwrap().table[7], std::bit_cast<std::uint32_t>(cosines[1]));
        EXPECT_EQ(actual.Unwrap().table[12], std::bit_cast<std::uint32_t>(cosines[0]));
        for (const auto x : {litX, litX + 1, litX - 12, litX - 24}) {
            const float px = (2.0F * (static_cast<float>(x) + 0.5F) / kExtent.width) - 1.0F;
            const auto delta = Expected({px, 0, 0}, {spotX, 0, 1}, 2.0F, cosines);
            const auto expected = Sample(off.Unwrap(), x, 48, 1) + delta;
            EXPECT_NEAR(Sample(actual.Unwrap(), x, 48, 1), expected, 0.002 + 0.002 * expected);
            if (delta > 0) {
                const auto cell = (5 * 4 + 48 / 32) * 5 + x / 32;
                EXPECT_EQ(actual.Unwrap().table[16 + cell] & 1U, 1U);
            }
        }
    }
}

TEST_F(ForwardClusteredLights, FourOutputsSelectIndependentTablesAndRetireRemovedView) {
    using namespace duct;
    ASSERT_TRUE(Prepare(255).IsOk());
    auto light = scene_->scene.CreateEntity();
    ASSERT_TRUE(light.IsOk());
    ASSERT_TRUE(scene_->scene.SetTransform(light.Unwrap(), {.position = kPointPosition}).IsOk());
    ASSERT_TRUE(
        scene_->world
            .AddComponent<scene::PointLight>(
                light.Unwrap(), scene::PointLight{.color = {1, 0, 0}, .intensity = 2, .range = 2})
            .IsOk());
    const auto ortho = MakeExternalCameraView().Unwrap();
    auto perspective = ortho;
    perspective.projectionMatrix = float4x4::TryPerspective(.4F, 1.0F, .1F, 20).Unwrap();
    perspective.viewProjectionMatrix = perspective.projectionMatrix * perspective.viewMatrix;
    auto distant = ortho;
    distant.cameraPosition.x = 40;
    distant.viewMatrix =
        float4x4::TryLookAt(distant.cameraPosition, {40, 0, 0}, {0, 1, 0}).Unwrap();
    distant.viewProjectionMatrix = distant.projectionMatrix * distant.viewMatrix;
    std::vector<render_runtime::ViewRequest> requests{
        {.outputId = {"forward_transparency.viewport"},
         .camera = render_runtime::ViewExternalCamera{ortho},
         .extent = kExtent},
        {.outputId = {"second"},
         .camera = render_runtime::ViewExternalCamera{perspective},
         .extent = {79, 81}},
        {.outputId = {"outside"},
         .camera = render_runtime::ViewExternalCamera{distant},
         .extent = {97, 65},
         .clearColor = {0, 0, 0, 1}},
        {.outputId = {"indirect"},
         .camera = render_runtime::ViewExternalCamera{ortho},
         .indirectLightingView = render::IndirectLightingView::IndirectOnly,
         .extent = kExtent}};
    auto& context = setup_->context;
    auto& device = *context.device;
    auto& runtime = *scene_->runtime;
    const auto render = [&](bool expectSecond, bool abort = false) {
        return RenderAndReadViewport(
            *context.platform, device, context.primaryPresentationTarget, runtime,
            *scene_->lifecycle, ortho, {}, requests, nullptr, {}, nullptr, {},
            [&](frame_graph::Graph& graph) -> Result<void> {
                const auto& resources = graph.GetBuilder().GetResourceDeclarations();
                std::vector<rhi::BufferHandle> tables;
                for (const auto& entry : resources) {
                    if (entry.name.starts_with("local_light_table/"))
                        tables.push_back(entry.buffer);
                }
                EXPECT_EQ(tables.size(), expectSecond ? 2U : 1U);
                if (tables.size() == 2)
                    EXPECT_NE(tables[0], tables[1]);
                if (abort)
                    return Result<void>::Err(ErrorCode::OperationCancelled,
                                             "Cancel before submission", ErrorSubsystem::Rendering);
                return Result<void>::Ok();
            });
    };
    auto first = render(true);
    ASSERT_TRUE(first.IsOk()) << FormatError(first.GetError());
    auto second = ReadViewportColor(device, runtime, {"second"});
    auto indirect = ReadViewportColor(device, runtime, {"indirect"});
    auto outside = ReadViewportColor(device, runtime, {"outside"});
    ASSERT_TRUE(second.IsOk());
    ASSERT_TRUE(indirect.IsOk());
    ASSERT_TRUE(outside.IsOk());
    EXPECT_GT(ReadPixel(first.Unwrap(), 64, 48).r, ReadPixel(indirect.Unwrap(), 64, 48).r + 12);
    EXPECT_GT(ReadPixel(second.Unwrap(), 39, 40).r, ReadPixel(indirect.Unwrap(), 64, 48).r + 12);
    EXPECT_EQ(ReadPixel(outside.Unwrap(), 48, 32).r, 0);
    requests.erase(requests.begin() + 1);
    auto next = render(false);
    ASSERT_TRUE(next.IsOk()) << FormatError(next.GetError());
    EXPECT_EQ(first.Unwrap().pixels, next.Unwrap().pixels);
    EXPECT_FALSE(runtime.GetPersistentOutput({"second"}).has_value());
    requests.front().extent = {3840, 2160};
    auto cancelled = render(false, true);
    ASSERT_TRUE(cancelled.IsErr());
    EXPECT_EQ(cancelled.GetError().Code(), ErrorCode::OperationCancelled);
    EXPECT_FALSE(runtime.GetPublishedSceneColor(requests.front().outputId).has_value());
    auto resized = render(false);
    ASSERT_TRUE(resized.IsOk()) << FormatError(resized.GetError());
    EXPECT_EQ(resized.Unwrap().width, 3840U);
    EXPECT_EQ(resized.Unwrap().height, 2160U);
    EXPECT_NEAR(ReadPixel(resized.Unwrap(), 1920, 1080).r, ReadPixel(first.Unwrap(), 64, 48).r, 1);
    requests.front().extent = kExtent;
    auto recovered = render(false);
    ASSERT_TRUE(recovered.IsOk()) << FormatError(recovered.GetError());
    EXPECT_EQ(first.Unwrap().pixels, recovered.Unwrap().pixels);
}

TEST_F(ForwardIndirectLighting, BlackEnvironmentHasCoverageInsteadOfConstantAmbientFallback) {
    ASSERT_TRUE(Prepare(255, false, {}, 0).IsOk());
    auto image = Capture(duct::render::IndirectLightingView::Normal);
    ASSERT_TRUE(image.IsOk()) << image.GetError().Message();
    const auto pixel = ReadPixel(image.Unwrap(), 64, 64);
    EXPECT_EQ(pixel.r, 0);
    EXPECT_EQ(pixel.g, 0);
    EXPECT_EQ(pixel.b, 0);
}

TEST_F(ForwardIndirectLighting, IrradianceIsDividedByPiOnceWithoutAddingConstantAmbient) {
    // Half-float 0x4248 is 3.140625, an independently specified E close to pi.
    ASSERT_TRUE(Prepare(255, false, {}, 0x4248).IsOk());
    auto image = Capture(duct::render::IndirectLightingView::IndirectOnly);
    ASSERT_TRUE(image.IsOk()) << image.GetError().Message();
    const auto pixel = ReadPixel(image.Unwrap(), 64, 64);
    const float expected = AcesByte(.96F * 3.140625F / 3.14159265359F);
    EXPECT_NEAR(pixel.r, expected, 1);
    EXPECT_NEAR(pixel.g, expected, 1);
    EXPECT_NEAR(pixel.b, expected, 1);
}

TEST_F(ForwardIndirectLighting, ZeroAoLeavesDirectAndEmissiveVisible) {
    ASSERT_TRUE(Prepare(0, true, {.1F, .2F, .3F}).IsOk());
    auto normal = Capture(duct::render::IndirectLightingView::Normal);
    auto off = Capture(duct::render::IndirectLightingView::IndirectOff);
    auto indirect = Capture(duct::render::IndirectLightingView::IndirectOnly);
    ASSERT_TRUE(normal.IsOk()) << normal.GetError().Message();
    ASSERT_TRUE(off.IsOk()) << off.GetError().Message();
    ASSERT_TRUE(indirect.IsOk()) << indirect.GetError().Message();
    EXPECT_EQ(normal.Unwrap().pixels, off.Unwrap().pixels);
    const auto emissive = ReadPixel(indirect.Unwrap(), 64, 64);
    EXPECT_NEAR(emissive.r, AcesByte(.1F), 1);
    EXPECT_NEAR(emissive.g, AcesByte(.2F), 1);
    EXPECT_NEAR(emissive.b, AcesByte(.3F), 1);
    EXPECT_GT(ReadPixel(normal.Unwrap(), 64, 64).r, emissive.r);
}

TEST_F(ForwardIndirectLighting, AoOnlyShowsLinearMaterialFactorWithoutLightingOrTonemap) {
    ASSERT_TRUE(Prepare(64, true, {1, 0, 0}).IsOk());
    auto image = Capture(duct::render::IndirectLightingView::AOOnly);
    ASSERT_TRUE(image.IsOk()) << image.GetError().Message();
    const auto pixel = ReadPixel(image.Unwrap(), 64, 64);
    EXPECT_NEAR(pixel.r, 64, 1);
    EXPECT_EQ(pixel.r, pixel.g);
    EXPECT_EQ(pixel.r, pixel.b);
}

TEST_F(ForwardIndirectLighting, InvalidAmbientOcclusionRejectsMainViewsButNotProbeCapture) {
    using namespace duct;
    ASSERT_TRUE(Prepare(153, false, {}, 0).IsOk());
    scene_->world.ForEachEntityWith<scene::EnvironmentComponent>(
        [](ecs::EntityHandle, scene::EnvironmentComponent& environment) {
            environment.aoRadius = 0.0F;
        });
    const auto rejected = Capture(render::IndirectLightingView::Normal);
    ASSERT_TRUE(rejected.IsErr());
    EXPECT_EQ(rejected.GetError().Code(), ErrorCode::InvalidData);
    EXPECT_NE(rejected.GetError().Message().find("Ambient Occlusion Radius"),
              std::string_view::npos);

    auto& ctx = setup_->context;
    const auto camera = MakeExternalCameraView().Unwrap();
    for (const bool reflection : {false, true}) {
        SCOPED_TRACE(reflection);
        const auto captured =
            RenderAndReadViewport(*ctx.platform, *ctx.device, ctx.primaryPresentationTarget,
                                  *scene_->runtime, *scene_->lifecycle, camera, {},
                                  {{.outputId = {"forward.ao.capture"},
                                    .camera = render_runtime::ViewExternalCamera{camera},
                                    .extent = {kCaptureWidth, kCaptureHeight},
                                    .captureReflectionRadiance = reflection,
                                    .captureIrradiance = !reflection,
                                    .enableDepthNormalPrepass = true}});
        EXPECT_TRUE(captured.IsOk()) << FormatError(captured.GetError());
    }
}

TEST_F(ForwardIndirectLighting, SceneExposureAppliesEVAndCompensationBeforeTonemap) {
    using namespace duct;
    ASSERT_TRUE(Prepare(255, false, {.125F, .125F, .125F}, 0).IsOk());
    scene::EnvironmentComponent* exposure = nullptr;
    scene_->world.ForEachEntityWith<scene::EnvironmentComponent>(
        [&](ecs::EntityHandle, scene::EnvironmentComponent& value) { exposure = &value; });
    ASSERT_NE(exposure, nullptr);
    for (const auto& setting : std::array{std::array{0.F, 0.F, 1.F}, std::array{2.F, 0.F, .25F},
                                          std::array{-2.F, 0.F, 4.F}, std::array{2.F, 1.F, .5F}}) {
        SCOPED_TRACE(setting[0]);
        SCOPED_TRACE(setting[1]);
        exposure->manualEV = setting[0];
        exposure->compensationEV = setting[1];
        auto image = Capture(render::IndirectLightingView::Normal);
        ASSERT_TRUE(image.IsOk()) << FormatError(image.GetError());
        EXPECT_NEAR(ReadPixel(image.Unwrap(), 64, 64).r, AcesByte(.125F * setting[2]), 1);
    }
    exposure->exposureMode = scene::ExposureMode::Auto;
    exposure->minEV = 3.0F;
    exposure->compensationEV = 1.0F;
    auto autoImage = Capture(render::IndirectLightingView::Normal);
    ASSERT_TRUE(autoImage.IsOk()) << FormatError(autoImage.GetError());
    EXPECT_NEAR(ReadPixel(autoImage.Unwrap(), 64, 64).r, AcesByte(.125F * .25F), 1);

    exposure->maxEV = 2.0F;
    const auto invalid = Capture(render::IndirectLightingView::Normal);
    ASSERT_TRUE(invalid.IsErr());
    EXPECT_EQ(invalid.GetError().Code(), ErrorCode::InvalidData);
    EXPECT_NE(invalid.GetError().Message().find("Min EV"), std::string_view::npos);
}

TEST_F(ForwardIndirectLighting, SceneExposureDoesNotAffectAoOnlyOrMaterialThumbnail) {
    using namespace duct;
    ASSERT_TRUE(Prepare(64, true, {.25F, .25F, .25F}, 0).IsOk());
    scene::EnvironmentComponent* exposure = nullptr;
    scene_->world.ForEachEntityWith<scene::EnvironmentComponent>(
        [&](ecs::EntityHandle, scene::EnvironmentComponent& value) { exposure = &value; });
    ASSERT_NE(exposure, nullptr);
    editor::ThumbnailPreview thumbnail;
    ASSERT_TRUE(thumbnail.Initialize(*scene_->runtime).IsOk());
    const AssetId mesh{0x8101, 0}, material{0x8102, 0};
    editor::PreparedThumbnail content{.mesh = mesh, .materials = {material}};
    content.resources.push_back(
        {mesh, "/indirect/quad.mesh", MakeQuadMesh(-.75F, .75F, -.75F, .75F)});
    content.resources.push_back({material, "/indirect/white.material",
                                 MaterialResource({1, 1, 1, 1}, 0, 1, 1, {.25F, .25F, .25F}, {})});
    auto adopted = thumbnail.Adopt(std::move(content), scene_->resources);
    EXPECT_TRUE(adopted.IsOk()) << FormatError(adopted.GetError());
    const auto preview = thumbnail.Request(render::FrameKind::Scene, {});
    auto& context = setup_->context;
    const auto camera = MakeExternalCameraView().Unwrap();
    const auto readPreview = [&] {
        return RenderAndReadViewport(
            *context.platform, *context.device, context.primaryPresentationTarget, *scene_->runtime,
            *scene_->lifecycle, camera, {},
            {preview,
             {.outputId = {"forward_transparency.viewport"},
              .camera = render_runtime::ViewExternalCamera{camera},
              .extent = {kCaptureWidth, kCaptureHeight},
              .enableDepthNormalPrepass = true}},
            nullptr, {}, nullptr, {}, [&](frame_graph::Graph& graph) -> Result<void> {
                EXPECT_FALSE(preview.enableDepthNormalPrepass);
                EXPECT_FALSE(
                    scene_->runtime->GetPublishedSceneViewNormal(preview.outputId).has_value());
                EXPECT_TRUE(std::ranges::none_of(
                    graph.GetBuilder().GetDeclarations(), [&](const auto& pass) {
                        return pass.name == "scene_depth_normal/" + preview.outputId.value ||
                               (pass.name.starts_with("gtao_") &&
                                pass.name.ends_with("/" + preview.outputId.value));
                    }));
                return Result<void>::Ok();
            });
    };
    exposure->compensationEV = -8.0F;
    auto lowAo = Capture(render::IndirectLightingView::AOOnly);
    auto lowPreview = readPreview();
    exposure->compensationEV = 0.0F;
    auto neutralAo = Capture(render::IndirectLightingView::AOOnly);
    exposure->compensationEV = 8.0F;
    auto highAo = Capture(render::IndirectLightingView::AOOnly);
    auto highPreview = readPreview();
    EXPECT_TRUE(thumbnail.Shutdown(*scene_->runtime).IsOk());
    ASSERT_TRUE(lowAo.IsOk()) << FormatError(lowAo.GetError());
    ASSERT_TRUE(neutralAo.IsOk()) << FormatError(neutralAo.GetError());
    ASSERT_TRUE(highAo.IsOk()) << FormatError(highAo.GetError());
    EXPECT_EQ(lowAo.Unwrap().pixels, neutralAo.Unwrap().pixels);
    ASSERT_TRUE(lowPreview.IsOk()) << FormatError(lowPreview.GetError());
    ASSERT_TRUE(highPreview.IsOk()) << FormatError(highPreview.GetError());
    EXPECT_EQ(lowAo.Unwrap().pixels, highAo.Unwrap().pixels);
    EXPECT_NEAR(ReadPixel(lowAo.Unwrap(), 64, 64).r, 64, 1);
    EXPECT_EQ(lowPreview.Unwrap().pixels, highPreview.Unwrap().pixels);
    EXPECT_GT(ReadPixel(lowPreview.Unwrap(), 64, 64).r, 16);
}

TEST_F(ForwardIndirectLighting, UnoccludedAoOnlyIsWhite) {
    ASSERT_TRUE(Prepare(255, true, {0, 1, 0}).IsOk());
    auto image = Capture(duct::render::IndirectLightingView::AOOnly);
    ASSERT_TRUE(image.IsOk()) << image.GetError().Message();
    const auto pixel = ReadPixel(image.Unwrap(), 64, 64);
    EXPECT_EQ(pixel.r, 255);
    EXPECT_EQ(pixel.g, 255);
    EXPECT_EQ(pixel.b, 255);
}

TEST_F(ForwardIndirectLighting, TwoViewsAndAnAttachedPlayWorldKeepIndependentModesAcrossFrames) {
    ASSERT_TRUE(Prepare(64).IsOk());
    // Diagnostic modules may first be requested after the creation-time library is gone.
    scene_->shaderLibrary.reset();
    duct::ecs::World playWorld;
    duct::scene::World playScene(playWorld);
    duct::scene::ComputeWorldTransforms playTransforms(playWorld);
    ASSERT_TRUE(scene_->scene.InitializeSnapshotCodecs().IsOk());
    auto cloned = scene_->scene.CloneTo(playScene);
    ASSERT_TRUE(cloned.IsOk()) << cloned.GetError().Message();
    auto attached = scene_->runtime->AttachWorld(
        {.world = &playWorld, .sceneWorld = &playScene, .computeWorldTransforms = &playTransforms});
    ASSERT_TRUE(attached.IsOk()) << attached.GetError().Message();
    auto camera = MakeExternalCameraView();
    ASSERT_TRUE(camera.IsOk());
    std::vector<duct::render_runtime::ViewRequest> views{
        {.outputId = {"forward_transparency.viewport"},
         .camera = duct::render_runtime::ViewExternalCamera{camera.Unwrap()},
         .extent = {kCaptureWidth, kCaptureHeight}},
        {.outputId = {"indirect.play"},
         .world = duct::render_runtime::ViewAttachedWorld{attached.Unwrap()},
         .camera = duct::render_runtime::ViewExternalCamera{camera.Unwrap()},
         .indirectLightingView = duct::render::IndirectLightingView::AOOnly,
         .extent = {kCaptureWidth + 1, kCaptureHeight}}};
    std::optional<std::vector<std::byte>> firstPlay;
    std::optional<std::vector<std::byte>> firstEditor;
    for (auto mode : {duct::render::IndirectLightingView::Normal,
                      duct::render::IndirectLightingView::IndirectOff,
                      duct::render::IndirectLightingView::Normal}) {
        views[0].indirectLightingView = mode;
        auto editor =
            RenderAndReadViewport(*setup_->context.platform, *setup_->context.device,
                                  setup_->context.primaryPresentationTarget, *scene_->runtime,
                                  *scene_->lifecycle, camera.Unwrap(), {}, views);
        ASSERT_TRUE(editor.IsOk()) << editor.GetError().Message();
        auto play = ReadViewportColor(*setup_->context.device, *scene_->runtime, views[1].outputId);
        ASSERT_TRUE(play.IsOk()) << play.GetError().Message();
        EXPECT_EQ(play.Unwrap().width, kCaptureWidth + 1);
        EXPECT_EQ(play.Unwrap().pixels.size(),
                  (kCaptureWidth + 1) * kCaptureHeight * kBytesPerPixel);
        if (!firstPlay)
            firstPlay = play.Unwrap().pixels;
        EXPECT_EQ(play.Unwrap().pixels, *firstPlay);
        const auto center = ReadPixel(editor.Unwrap(), 64, 64);
        if (mode == duct::render::IndirectLightingView::IndirectOff)
            EXPECT_EQ(center.r, 0);
        else
            EXPECT_GT(center.r, 0);
        if (mode == duct::render::IndirectLightingView::Normal) {
            if (!firstEditor)
                firstEditor = editor.Unwrap().pixels;
            EXPECT_EQ(editor.Unwrap().pixels, *firstEditor);
        }
        EXPECT_NEAR(ReadPixel(play.Unwrap(), 64, 64).r, 64, 1);
    }
    ASSERT_TRUE(scene_->runtime->DetachWorld(attached.Unwrap()).IsOk());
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

TEST(ForwardShadow, TexelOffsetsRemainStableWhenCasterDepthRangeChanges) {
    duct::tests::rendering::RequiredValidationDiagnosticsGuard validation;
    auto setup = duct::tests::rendering::CreateGpuWindowTestContext(
        {.windowTitle = "Shadow texel offset units",
         .width = 128,
         .height = 128,
         .validationPolicy = duct::rhi::ValidationPolicy::Required,
         .preferredBackend = kBackend,
         .surfaceIntent = kSurfaceIntent});
    ASSERT_EQ(setup.status, duct::tests::rendering::GpuWindowSetupStatus::Ready) << setup.message;
    auto& device = *setup.context.device;
    validation.Arm(device, kBackend);
    duct::tests::rendering::ForwardGpuScene scene;
    const AssetId receiverMesh{0x5201, 0}, casterMesh{0x5202, 0}, material{0x5203, 0};
    RegisterMesh(scene.resources, scene.assets, receiverMesh, "/shadow/receiver.mesh",
                 MakeQuadMesh(-0.9F, 0.9F, -0.9F, 0.9F));
    RegisterMesh(scene.resources, scene.assets, casterMesh, "/shadow/caster.mesh",
                 MakeQuadMesh(0.2F, 0.65F, -0.25F, 0.25F));
    RegisterMaterial(scene.resources, scene.assets, material, "/shadow/white.material",
                     {1, 1, 1, 1}, MaterialAlphaMode::Opaque);
    AddRenderable(scene.scene, scene.world, receiverMesh, material, 0);
    AddRenderable(scene.scene, scene.world, casterMesh, material, 0.6F);
    const auto entity = scene.scene.CreateEntity().Unwrap();
    auto light = scene.world.AddComponent<duct::scene::DirectionalLight>(entity);
    ASSERT_TRUE(light.IsOk());
    duct::scene::Transform lightPose;
    lightPose.rotation = duct::math::TryFromToRotation({0, 0, -1}, {0.8F, 0, 1}).Unwrap();
    ASSERT_TRUE(scene.scene.SetTransform(entity, lightPose).IsOk());
    light.Unwrap().get().intensity = 2;
    light.Unwrap().get().ambientStrength = 0.02F;
    light.Unwrap().get().castsShadow = true;
    duct::render_runtime::CreateOptions options;
    options.output = duct::render_runtime::ViewportOutput::ViewportTexture;
    options.environmentPolicy = duct::render_runtime::EnvironmentPolicy::AllowNoEnvironment;
    auto started = scene.Start(setup.context, DUCT_SHADER_DIR, options, kRenderOwner);
    ASSERT_TRUE(started.IsOk()) << started.GetError().Message();
    const auto camera = MakeExternalCameraView().Unwrap();
    const std::vector<duct::render_runtime::ViewRequest> views{
        {.outputId = {"forward_transparency.viewport"},
         .camera = duct::render_runtime::ViewExternalCamera{camera},
         .extent = {kCaptureWidth, kCaptureHeight}}};
    auto before = RenderAndReadViewport(*setup.context.platform, device,
                                        setup.context.primaryPresentationTarget, *scene.runtime,
                                        *scene.lifecycle, camera, {}, views);
    ASSERT_TRUE(before.IsOk()) << before.GetError().Message();
    EXPECT_LT(ReadPixel(before.Unwrap(), 57, 64).r + 32, ReadPixel(before.Unwrap(), 30, 64).r);
    // This caster is behind the camera and far outside the receiver's shadow XY footprint,
    // but must extend the upstream depth interval. It must not amplify the world-space bias.
    AddRenderable(scene.scene, scene.world, casterMesh, material, 1000);
    auto after = RenderAndReadViewport(*setup.context.platform, device,
                                       setup.context.primaryPresentationTarget, *scene.runtime,
                                       *scene.lifecycle, camera, {}, views);
    ASSERT_TRUE(after.IsOk()) << after.GetError().Message();
    for (std::uint32_t x = 40; x < 65; ++x) {
        SCOPED_TRACE(x);
        EXPECT_NEAR(ReadPixel(after.Unwrap(), x, 64).r, ReadPixel(before.Unwrap(), x, 64).r, 2);
    }
    scene.runtime->Shutdown();
}

TEST(ForwardShadow, OrthographicDistanceFadeSupportsSignedCoverageEndpoints) {
    duct::tests::rendering::RequiredValidationDiagnosticsGuard validation;
    auto setup = duct::tests::rendering::CreateGpuWindowTestContext(
        {.windowTitle = "Signed orthographic shadow fade",
         .width = 128,
         .height = 128,
         .validationPolicy = duct::rhi::ValidationPolicy::Required,
         .preferredBackend = kBackend,
         .surfaceIntent = kSurfaceIntent});
    ASSERT_EQ(setup.status, duct::tests::rendering::GpuWindowSetupStatus::Ready) << setup.message;
    auto& device = *setup.context.device;
    validation.Arm(device, kBackend);
    for (const auto endpoints : {std::pair{-100.0F, -1.0F}, std::pair{-100.0F, 0.0F},
                                 std::pair{-0.01F, 0.001F}, std::pair{0.1F, 20.0F}}) {
        const auto [nearDepth, farDepth] = endpoints;
        SCOPED_TRACE(::testing::Message() << nearDepth << "," << farDepth);
        // Non-positive view depths put the receiver behind the view origin. Face its
        // authored normal and light toward that origin so the lit control has direct light.
        const float normalZ = farDepth <= 0 ? -1.0F : 1.0F;
        duct::tests::rendering::ForwardGpuScene scene;
        const AssetId receiverMesh{0x5301, 0}, casterMesh{0x5302, 0}, material{0x5303, 0};
        RegisterMesh(scene.resources, scene.assets, receiverMesh, "/shadow/receiver.mesh",
                     MakeQuadMesh(-0.9F, 0.9F, -0.9F, 0.9F, {0, 0, normalZ}));
        RegisterMesh(scene.resources, scene.assets, casterMesh, "/shadow/caster.mesh",
                     MakeQuadMesh(0.2F, 0.65F, -0.25F, 0.25F, {0, 0, normalZ}));
        RegisterMaterial(scene.resources, scene.assets, material, "/shadow/white.material",
                         {1, 1, 1, 1}, MaterialAlphaMode::Opaque, true);
        const auto receiver = scene.scene.CreateEntity().Unwrap();
        const auto caster = scene.scene.CreateEntity().Unwrap();
        for (const auto entity : {receiver, caster}) {
            auto& mesh = scene.world.AddComponent<duct::scene::MeshRenderer>(entity).Unwrap().get();
            mesh.meshRef.assetId = entity == receiver ? receiverMesh : casterMesh;
            mesh.materials.resize(1);
            mesh.materials[0].assetId = material;
        }
        const auto lightEntity = scene.scene.CreateEntity().Unwrap();
        auto& light =
            scene.world.AddComponent<duct::scene::DirectionalLight>(lightEntity).Unwrap().get();
        duct::scene::Transform pose;
        pose.rotation = duct::math::TryFromToRotation({0, 0, -1}, {0.8F, 0, normalZ}).Unwrap();
        ASSERT_TRUE(scene.scene.SetTransform(lightEntity, pose).IsOk());
        light.ambientStrength = 0.02F;
        duct::render_runtime::CreateOptions options;
        options.output = duct::render_runtime::ViewportOutput::ViewportTexture;
        options.environmentPolicy = duct::render_runtime::EnvironmentPolicy::AllowNoEnvironment;
        ASSERT_TRUE(scene.Start(setup.context, DUCT_SHADER_DIR, options, kRenderOwner).IsOk());
        duct::scene::CameraView camera;
        camera.hasActiveCamera = true;
        camera.viewMatrix = float4x4::Identity();
        camera.projectionMatrix = float4x4::Ortho(-1, 1, -1, 1, nearDepth, farDepth);
        camera.viewProjectionMatrix = camera.projectionMatrix;
        const std::vector<duct::render_runtime::ViewRequest> views{
            {.outputId = {"forward_transparency.viewport"},
             .camera = duct::render_runtime::ViewExternalCamera{camera},
             .extent = {kCaptureWidth, kCaptureHeight}}};
        const auto capture = [&]() {
            return RenderAndReadViewport(*setup.context.platform, device,
                                         setup.context.primaryPresentationTarget, *scene.runtime,
                                         *scene.lifecycle, camera, {}, views);
        };
        const auto linear = [](int byte) {
            const double y = byte / 255.0;
            const double a = 2.51 - 2.43 * y;
            const double b = 0.03 - 0.59 * y;
            return (-b + std::sqrt(b * b + 4 * a * 0.14 * y)) / (2 * a);
        };
        const float width = 0.1F * (farDepth > 0 ? farDepth : farDepth - nearDepth);
        for (const float weight : {0.0F, 0.5F, 0.999F}) {
            const float depth = farDepth - width * (1 - weight);
            pose = {};
            pose.position.z = -depth;
            ASSERT_TRUE(scene.scene.SetTransform(receiver, pose).IsOk());
            pose.position.z += 0.6F * normalZ;
            ASSERT_TRUE(scene.scene.SetTransform(caster, pose).IsOk());
            light.intensity = 0;
            light.castsShadow = false;
            auto ambient = capture();
            ASSERT_TRUE(ambient.IsOk()) << ambient.GetError().Message();
            light.intensity = 2;
            auto lit = capture();
            ASSERT_TRUE(lit.IsOk()) << lit.GetError().Message();
            light.castsShadow = true;
            auto faded = capture();
            ASSERT_TRUE(faded.IsOk()) << faded.GetError().Message();
            const int ambientByte = ReadPixel(ambient.Unwrap(), 57, 64).r;
            const int litByte = ReadPixel(lit.Unwrap(), 57, 64).r;
            EXPECT_GT(litByte, ambientByte + 32);
            const double expectedLinear =
                linear(ambientByte) * (1 - weight) + linear(litByte) * weight;
            const double mapped = 255 * expectedLinear * (2.51 * expectedLinear + 0.03) /
                                  (expectedLinear * (2.43 * expectedLinear + 0.59) + 0.14);
            EXPECT_NEAR(ReadPixel(faded.Unwrap(), 57, 64).r, mapped, 4) << "weight=" << weight;
        }
        ASSERT_TRUE(scene.Shutdown().IsOk());
    }
}

TEST(ForwardShadow, OpaqueAndMaskedCastersDarkenReceiverWhileBlendAndDiscardedMaskDoNot) {
    duct::tests::rendering::RequiredValidationDiagnosticsGuard validation;
    auto setup = duct::tests::rendering::CreateGpuWindowTestContext(
        {.windowTitle = "Directional shadow coverage",
         .width = 128,
         .height = 128,
         .validationPolicy = duct::rhi::ValidationPolicy::Required,
         .preferredBackend = kBackend,
         .surfaceIntent = kSurfaceIntent});
    ASSERT_EQ(setup.status, duct::tests::rendering::GpuWindowSetupStatus::Ready) << setup.message;
    auto& device = *setup.context.device;
    validation.Arm(device, kBackend);
    struct Case {
        MaterialAlphaMode mode;
        float alpha;
        bool casts;
    };
    for (const auto test :
         {Case{MaterialAlphaMode::Opaque, 1, true}, Case{MaterialAlphaMode::Mask, 0.75F, true},
          Case{MaterialAlphaMode::Mask, 0.25F, false},
          Case{MaterialAlphaMode::Blend, 0.25F, false}}) {
        SCOPED_TRACE(static_cast<int>(test.mode));
        SCOPED_TRACE(test.alpha);
        duct::tests::rendering::ForwardGpuScene scene;
        const AssetId receiverMesh{0x5101, 0}, casterMesh{0x5102, 0};
        const AssetId receiverMaterial{0x5103, 0}, casterMaterial{0x5104, 0};
        RegisterMesh(scene.resources, scene.assets, receiverMesh, "/shadow/receiver.mesh",
                     MakeQuadMesh(-0.9F, 0.9F, -0.9F, 0.9F));
        RegisterMesh(scene.resources, scene.assets, casterMesh, "/shadow/caster.mesh",
                     MakeQuadMesh(0.2F, 0.65F, -0.25F, 0.25F));
        RegisterMaterial(scene.resources, scene.assets, receiverMaterial,
                         "/shadow/receiver.material", {1, 1, 1, 1}, MaterialAlphaMode::Opaque);
        RegisterMaterial(scene.resources, scene.assets, casterMaterial, "/shadow/caster.material",
                         {1, 1, 1, test.alpha}, test.mode);
        AddRenderable(scene.scene, scene.world, receiverMesh, receiverMaterial, 0);
        AddRenderable(scene.scene, scene.world, casterMesh, casterMaterial, 0.6F);
        auto entity = scene.scene.CreateEntity();
        ASSERT_TRUE(entity.IsOk());
        auto light = scene.world.AddComponent<duct::scene::DirectionalLight>(entity.Unwrap());
        ASSERT_TRUE(light.IsOk());
        duct::scene::Transform lightPose;
        lightPose.rotation = duct::math::TryFromToRotation({0, 0, -1}, {0.8F, 0, 1}).Unwrap();
        ASSERT_TRUE(scene.scene.SetTransform(entity.Unwrap(), lightPose).IsOk());
        light.Unwrap().get().intensity = 2;
        light.Unwrap().get().ambientStrength = 0.02F;
        duct::render_runtime::CreateOptions options;
        options.output = duct::render_runtime::ViewportOutput::ViewportTexture;
        options.environmentPolicy = duct::render_runtime::EnvironmentPolicy::AllowNoEnvironment;
        auto started = scene.Start(setup.context, DUCT_SHADER_DIR, options, kRenderOwner);
        ASSERT_TRUE(started.IsOk()) << started.GetError().Message();
        auto camera = MakeExternalCameraView();
        ASSERT_TRUE(camera.IsOk());
        const std::vector<duct::render_runtime::ViewRequest> views{
            {.outputId = {"forward_transparency.viewport"},
             .camera = duct::render_runtime::ViewExternalCamera{camera.Unwrap()},
             .extent = {kCaptureWidth, kCaptureHeight}}};
        auto baseline = RenderAndReadViewport(
            *setup.context.platform, device, setup.context.primaryPresentationTarget,
            *scene.runtime, *scene.lifecycle, camera.Unwrap(), {}, views);
        ASSERT_TRUE(baseline.IsOk()) << baseline.GetError().Message();
        // Application's creation-time shader library is gone before shadow activation.
        scene.shaderLibrary.reset();
        light.Unwrap().get().castsShadow = true;
        for (int frame = 0; frame < 4; ++frame) {
            auto image = RenderAndReadViewport(
                *setup.context.platform, device, setup.context.primaryPresentationTarget,
                *scene.runtime, *scene.lifecycle, camera.Unwrap(), {}, views);
            ASSERT_TRUE(image.IsOk()) << image.GetError().Message();
            const auto original = ReadPixel(baseline.Unwrap(), 57, 64);
            const auto shadow = ReadPixel(image.Unwrap(), 57, 64);
            const auto lit = ReadPixel(image.Unwrap(), 22, 64);
            if (test.casts)
                EXPECT_LT(shadow.r + 32, original.r);
            else
                EXPECT_NEAR(shadow.r, original.r, 2);
            EXPECT_GT(lit.r, shadow.r - 2);
        }
        if (test.mode == MaterialAlphaMode::Opaque) {
            std::array<int, 5> samples{};
            const std::array distances{6.0F, 5.0F / 0.9F, 5.0F / 0.95F, 5.0F, 4.0F};
            for (std::size_t i = 0; i < distances.size(); ++i) {
                light.Unwrap().get().shadowDistance = distances[i];
                auto image = RenderAndReadViewport(
                    *setup.context.platform, device, setup.context.primaryPresentationTarget,
                    *scene.runtime, *scene.lifecycle, camera.Unwrap(), {}, views);
                ASSERT_TRUE(image.IsOk()) << image.GetError().Message();
                samples[i] = ReadPixel(image.Unwrap(), 57, 64).r;
            }
            // Receiver view depth is 5 m: no fade, 0.9D, 0.95D, D, then outside coverage.
            // Undo the existing ACES output transform to compare the linear-light midpoint.
            const auto hdr = [](int byte) {
                const double y = byte / 255.0;
                const double a = 2.51 - 2.43 * y;
                const double b = 0.03 - 0.59 * y;
                return (-b + std::sqrt(b * b + 4 * a * 0.14 * y)) / (2 * a);
            };
            const double midpoint = (hdr(samples[0]) + hdr(samples[4])) * 0.5;
            const double mapped = (midpoint * (2.51 * midpoint + 0.03)) /
                                  (midpoint * (2.43 * midpoint + 0.59) + 0.14) * 255;
            EXPECT_NEAR(samples[1], samples[0], 2);
            EXPECT_NEAR(samples[2], mapped, 3);
            EXPECT_LT(samples[0] + 8, samples[2]);
            EXPECT_LT(samples[2] + 8, samples[4]);
            EXPECT_NEAR(samples[3], ReadPixel(baseline.Unwrap(), 57, 64).r, 2);
            EXPECT_NEAR(samples[4], ReadPixel(baseline.Unwrap(), 57, 64).r, 2);
        }
        light.Unwrap().get().castsShadow = false;
        auto restored = RenderAndReadViewport(
            *setup.context.platform, device, setup.context.primaryPresentationTarget,
            *scene.runtime, *scene.lifecycle, camera.Unwrap(), {}, views);
        ASSERT_TRUE(restored.IsOk()) << restored.GetError().Message();
        EXPECT_NEAR(ReadPixel(restored.Unwrap(), 57, 64).r, ReadPixel(baseline.Unwrap(), 57, 64).r,
                    1);
        ASSERT_TRUE(scene.Shutdown().IsOk());
    }
}

class ForwardLocalReflections : public ForwardClusteredLights {
  protected:
    auto Capture(duct::render::IndirectLightingView mode) -> duct::Result<ViewportReadback> {
        DUCT_TRY_ASSIGN(auto image, ForwardIndirectLighting::Capture(mode));
        DUCT_TRY_ASSIGN(auto evidence, duct::tests::rendering::GpuFailureEvidence::Create(
                                           "forward-local-reflections"));
        DUCT_TRY(evidence.MarkCaptureStarted());
        const auto name =
            std::string(::testing::UnitTest::GetInstance()->current_test_info()->name()) + "-" +
            std::to_string(++captures_) + ".ppm";
        DUCT_TRY(evidence.WriteRgba8Ppm(std::filesystem::path("actual") / name, image.width,
                                        image.height, image.pixels));
        DUCT_TRY(evidence.MarkEvidenceReady());
        DUCT_TRY(evidence.MarkCompleted());
        return duct::Result<ViewportReadback>::Ok(std::move(image));
    }
    std::uint32_t captures_ = 0;
    auto PrepareLocal(float roughness = .5F, const std::filesystem::path& shaders = DUCT_SHADER_DIR,
                      float metallic = 1, bool diffuseGreen = false,
                      bool allowNoEnvironment = false, bool preserveSceneDepth = false,
                      bool addReceiver = true) -> duct::Result<void> {
        scene_ = std::make_unique<duct::tests::rendering::ForwardGpuScene>();
        auto& scene = *scene_;
        const AssetId meshId{0x9101, 0}, materialId{0x9102, 0}, environmentId{0x9103, 0};
        RegisterMesh(scene.resources, scene.assets, meshId, "/reflection/quad.mesh",
                     MakeQuadMesh(-.75F, .75F, -.75F, .75F));
        const AssetId mrId{0x9104, 0};
        DUCT_TRY_ASSIGN(
            [[maybe_unused]] auto mr,
            scene.resources.RegisterLoaded<duct::resource::TextureResource>(
                "/reflection/mr.texture",
                duct::resource::TextureResource(
                    1, 1, duct::resource::TextureFormat::R8G8B8A8_UNorm,
                    {std::byte{255}, std::byte{255}, std::byte{255}, std::byte{255}}, 1)));
        DUCT_TRY(scene.assets.RegisterAsset(
            mrId, "/reflection/mr.texture",
            duct::resource::Traits<duct::resource::TextureResource>::GetTypeHash()));
        duct::resource::MaterialTextureSlots materialTextures;
        materialTextures.metallicRoughnessMap.texture.assetId = mrId;
        DUCT_TRY_ASSIGN(
            [[maybe_unused]] auto material,
            scene.resources.RegisterLoaded<MaterialResource>(
                "/reflection/white.material",
                MaterialResource({1, 1, 1, 1}, metallic, roughness, 1, {}, materialTextures)));
        DUCT_TRY(
            scene.assets.RegisterAsset(materialId, "/reflection/white.material",
                                       duct::resource::Traits<MaterialResource>::GetTypeHash()));
        if (addReceiver)
            AddRenderable(scene.scene, scene.world, meshId, materialId, 0);
        duct::resource::EnvironmentResourceDesc env;
        env.envCubemapSize = env.irradianceSize = env.prefilterSize = 1;
        env.envCubemapMipLevels = env.prefilterMipLevels = 1;
        env.envCubemapPixels.resize(48);
        env.irradiancePixels.resize(48);
        if (diffuseGreen) {
            for (std::size_t face = 0; face < 6; ++face) {
                env.irradiancePixels[face * 8 + 2] = std::byte{0x48};
                env.irradiancePixels[face * 8 + 3] = std::byte{0x42}; // E green = 3.140625.
            }
        }
        for (int face = 0; face < 6; ++face) {
            // Exact half float blue = (0,0,1,1). Diffuse E is zero.
            for (const auto byte : {0, 0, 0, 0, 0, 60, 0, 60})
                env.prefilterPixels.push_back(static_cast<std::byte>(byte));
        }
        DUCT_TRY_ASSIGN(auto environment,
                        duct::resource::CreateEnvironmentResource(std::move(env)));
        DUCT_TRY_ASSIGN([[maybe_unused]] auto environmentHandle,
                        scene.resources.RegisterLoaded<duct::resource::EnvironmentResource>(
                            "/reflection/global.ductenv", std::move(environment)));
        DUCT_TRY(scene.assets.RegisterAsset(
            environmentId, "/reflection/global.ductenv",
            duct::resource::Traits<duct::resource::EnvironmentResource>::GetTypeHash()));
        // Analytic BRDF LUT (1,0): a white metal returns exactly the sampled radiance.
        DUCT_TRY_ASSIGN([[maybe_unused]] auto lut,
                        scene.resources.RegisterLoaded<duct::resource::TextureResource>(
                            "/reflection/brdf.texture",
                            duct::resource::TextureResource(
                                1, 1, duct::resource::TextureFormat::R16G16_SFloat,
                                {std::byte{0}, std::byte{60}, std::byte{0}, std::byte{0}}, 1)));
        DUCT_TRY(scene.assets.RegisterAsset(
            duct::scene_renderer::kBrdfLutAssetId, "/reflection/brdf.texture",
            duct::resource::Traits<duct::resource::TextureResource>::GetTypeHash()));
        DUCT_TRY_ASSIGN(auto entity, scene.scene.CreateEntity());
        DUCT_TRY_ASSIGN(auto component,
                        scene.world.AddComponent<duct::scene::EnvironmentComponent>(entity));
        component.get().environment.assetId = environmentId;
        duct::render_runtime::CreateOptions options;
        options.output = duct::render_runtime::ViewportOutput::ViewportTexture;
        options.preserveSceneDepth = preserveSceneDepth;
        if (allowNoEnvironment)
            options.environmentPolicy = duct::render_runtime::EnvironmentPolicy::AllowNoEnvironment;
        return scene.Start(setup_->context, shaders, options, kRenderOwner);
    }
    auto AddProbe(std::string_view fixture, std::uint64_t id, float3 lo = {-1, -1, -1},
                  float3 hi = {1, 1, 1}, float3 capture = {}, float blend = .1F,
                  std::int32_t priority = 0) -> duct::Result<duct::ecs::EntityHandle> {
        DUCT_TRY_ASSIGN(auto cube, duct::tests::ReadReflectionProbeFixture(fixture));
        const auto path = "/reflection/" + std::to_string(id) + ".ductreflection";
        const AssetId assetId{0x9200, id};
        DUCT_TRY_ASSIGN([[maybe_unused]] auto resource,
                        scene_->resources.RegisterLoaded<duct::resource::ReflectionProbeResource>(
                            path, std::move(cube)));
        DUCT_TRY(scene_->assets.RegisterAsset(
            assetId, path,
            duct::resource::Traits<duct::resource::ReflectionProbeResource>::GetTypeHash()));
        DUCT_TRY_ASSIGN(auto entity, scene_->scene.CreateEntityWithId({0x9300, id}));
        DUCT_TRY_ASSIGN(auto component,
                        scene_->world.AddComponent<duct::scene::ReflectionProbe>(entity));
        auto& probe = component.get();
        const auto center = (lo + hi) * .5F;
        DUCT_TRY(scene_->scene.SetTransform(entity, {.position = center, .scale = hi - lo}));
        probe.captureOffset = capture - center;
        probe.blendDistance = blend;
        probe.priority = priority;
        probe.reflection.assetId = assetId;
        return duct::Result<duct::ecs::EntityHandle>::Ok(entity);
    }
    static void ExpectRgb(const ViewportReadback& image, std::uint32_t x, std::uint32_t y,
                          float3 expected) {
        const auto pixel = ReadPixel(image, x, y);
        EXPECT_NEAR(pixel.r, AcesByte(expected.x), 2) << x << "," << y;
        EXPECT_NEAR(pixel.g, AcesByte(expected.y), 2) << x << "," << y;
        EXPECT_NEAR(pixel.b, AcesByte(expected.z), 2) << x << "," << y;
    }
};

class ForwardLightmaps : public ForwardLocalReflections {
  protected:
    using Gi = duct::scene_renderer::RenderIrradianceVolume;
    using MeshHandle = duct::resource::Handle<MeshResource>;
    using AtlasHandle = duct::resource::Handle<duct::resource::TextureResource>;
    std::optional<duct::tests::TempDir> temp_;
    std::array<AtlasHandle, 3> atlases_{};
    std::array<duct::ecs::EntityHandle, 2> receivers_{};
    duct::ecs::EntityHandle point_{};
    std::array<std::shared_ptr<const Gi>, 3> probes_;
    duct::scene::LightmapSet input_;
    duct::core::ArtifactId bound_{};
    duct::core::ArtifactId reimport_{};
    duct::core::AssetId mesh_{};
    MeshHandle old_{};
    MeshHandle updated_{};

    auto Activate(bool reimport) -> duct::Result<void> {
        using namespace duct;
        const auto fixture =
            std::filesystem::path(DUCT_REFLECTION_FIXTURE_DIR).parent_path() / "lightmaps";
        std::error_code ec;
        if (!std::filesystem::copy_file(
                fixture / (reimport ? "receiver-reimport.ductmesh" : "receiver-bound.ductmesh"),
                temp_->Path() / "receiver.ductmesh",
                std::filesystem::copy_options::overwrite_existing, ec)) {
            return Result<void>::Err(ErrorCode::PlatformFailure, ec.message(), ErrorSubsystem::IO);
        }
        resource::AssetManifest manifest;
        manifest.rootMeshAssetId = mesh_;
        manifest.assets.push_back({mesh_, reimport ? reimport_ : bound_,
                                   "duct.resource.MeshResource", "receiver.ductmesh",
                                   resource::asset_kind_ids::kMesh, 0});
        DUCT_TRY_ASSIGN(auto mounted, resource::MountAssetManifest(manifest, scene_->assets,
                                                                   {.virtualRoot = "/receivers",
                                                                    .rebindChangedPaths = true}));
        EXPECT_EQ(mounted.reboundCount, reimport ? 1U : 0U);
        return Result<void>::Ok();
    }

    auto Prefill(unsigned i, float3 a, float3 b, float3 direction = {}, float valid = 1)
        -> duct::Result<AtlasHandle> {
        using namespace duct;
        std::array<std::uint16_t, 8 * 8 * 4> rgba{};
        for (unsigned pixel = 0; pixel < 32; ++pixel) {
            const auto c = pixel % 8 < 4 ? a : b;
            unsigned channel = 0;
            for (float v : {c.x, c.y, c.z, valid})
                rgba[4 * pixel + channel++] = math::FloatToHalfBits(v);
            rgba[4 * (pixel + 32)] = math::FloatToHalfBits(direction.x);
            rgba[4 * (pixel + 32) + 1] = math::FloatToHalfBits(direction.y);
            rgba[4 * (pixel + 32) + 2] = math::FloatToHalfBits(direction.z);
        }
        const auto data = std::as_bytes(std::span(rgba));
        return scene_->resources.RegisterLoaded(
            "/lightmaps/atlas" + std::to_string(i),
            resource::TextureResource(8, 8, resource::TextureFormat::R16G16B16A16_SFloat,
                                      std::vector<std::byte>(data.begin(), data.end()), 1));
    }

    auto PrepareReceivers() -> duct::Result<void> {
        using namespace duct;
        DUCT_TRY(PrepareLocal(1.0F, DUCT_SHADER_DIR, 0, false, false, false, false));
        DUCT_TRY_ASSIGN(auto temp, tests::TempDir::Create("forward_lightmap"));
        temp_.emplace(std::move(temp));
        auto& sc = *scene_;
        DUCT_TRY(sc.vfs.Mount({.virtualRoot = "/receivers", .physicalRoot = temp_->Path()}));
        DUCT_TRY_ASSIGN(mesh_, core::ParseAssetId("d4946167-c377-488d-9ef3-291fb47e092d"));
        DUCT_TRY_ASSIGN(bound_, core::ParseArtifactId("8c5d5ab9-0d61-8010-9b01-387d17c2e7f6"));
        DUCT_TRY_ASSIGN(reimport_, core::ParseArtifactId("6e602518-1954-825a-8fc0-0927a90be1db"));
        DUCT_TRY(Activate(false));
        DUCT_TRY_ASSIGN([[maybe_unused]] auto classic,
                        sc.resources.Load<MeshResource>("/receivers/receiver.ductmesh"));
        DUCT_TRY_ASSIGN(old_, resource::LoadMeshArtifact(mesh_, sc.assets, sc.resources));
        for (unsigned i = 0; i < 2; ++i) {
            const core::SceneEntityId id{0x7e00, i + 1U};
            DUCT_TRY_ASSIGN(receivers_[i], sc.scene.CreateEntityWithId(id));
            DUCT_TRY(sc.scene.SetTransform(receivers_[i], {.position = {i ? .2F : -.9F, -.4F, 0},
                                                           .scale = {.35F, .35F, .35F}}));
            DUCT_TRY_ASSIGN(auto mesh, sc.world.AddComponent<scene::MeshRenderer>(receivers_[i]));
            EXPECT_EQ(mesh.get().mobility, scene::MeshMobility::Movable);
            mesh.get().meshRef.assetId = mesh_;
            mesh.get().materials = {{.assetId = {0x9102, 0}}};
            input_.surfaces.emplace(
                id, scene::LightmapSurface{.mesh = mesh_,
                                           .artifact = bound_,
                                           .uvScaleBias = {.5F, 1, .5F * float(i), 0}});
        }
        DUCT_TRY_ASSIGN([[maybe_unused]] auto reflection,
                        AddProbe("red.ductreflection", 1, {-2, -2, -2}, {2, 2, 2}));
        constexpr std::array<float3, 3> energy{{{0, 0, 0}, {.375F, .5F, 1}, {1.25F, .375F, .25F}}};
        for (unsigned i = 0; i < energy.size(); ++i) {
            DUCT_TRY_ASSIGN(auto grid, resource::MakeIrradianceGrid({{-2, -2, -2}, {2, 2, 2}}, 2));
            auto volume = tests::MakeUniformIrradianceVolume({0x7f00, i + 1U}, grid, energy[i]);
            DUCT_TRY_ASSIGN(
                auto handle,
                sc.resources.RegisterLoaded("/lightmaps/gi" + std::to_string(i),
                                            resource::IrradianceVolumeResource(std::move(volume))));
            probes_[i] = std::make_shared<Gi>(handle);
        }
        DUCT_TRY_ASSIGN(auto sun, sc.scene.CreateEntity());
        DUCT_TRY_ASSIGN(auto directional, sc.world.AddComponent<scene::DirectionalLight>(sun));
        directional.get().castsShadow = true;
        directional.get().intensity = .5F;
        directional.get().ambientStrength = 0;
        DUCT_TRY(sc.scene.SetTransform(sun, {.rotation = math::Quat{1, 0, 0, 0}}));
        DUCT_TRY_ASSIGN(point_, sc.scene.CreateEntity());
        DUCT_TRY(sc.scene.SetTransform(point_, {.position = {-.6F, 0, 1}}));
        DUCT_TRY_ASSIGN(auto pl, sc.world.AddComponent<scene::PointLight>(point_));
        pl.get().intensity = .5F;
        pl.get().color = {0, 1, 0};
        DUCT_TRY_ASSIGN(auto spot, sc.scene.CreateEntity());
        DUCT_TRY(sc.scene.SetTransform(
            spot, {.position = {.5F, 0, 1}, .rotation = math::Quat{1, 0, 0, 0}}));
        DUCT_TRY_ASSIGN(auto sl, sc.world.AddComponent<scene::SpotLight>(spot));
        sl.get().intensity = .5F;
        sl.get().color = {0, 0, 1};
        DUCT_TRY_ASSIGN(atlases_[0], Prefill(0, {1, .25F, .125F}, {.125F, .75F, .375F}));
        DUCT_TRY_ASSIGN(atlases_[1], Prefill(1, {.25F, 1.5F, .5F}, {.125F, .75F, .375F}));
        DUCT_TRY_ASSIGN(atlases_[2], Prefill(2, {}, {}));
        return Result<void>::Ok();
    }

    auto Receiver(unsigned i) -> duct::scene::MeshRenderer& {
        return *scene_->world.TryGetComponent<duct::scene::MeshRenderer>(receivers_[i]);
    }

    auto Draw(std::string_view name, unsigned probe, std::optional<unsigned> atlas,
              bool omitRight = false) -> duct::Result<LinearFrame> {
        using namespace duct;
        std::shared_ptr<const scene::LightmapSet> snapshot;
        if (atlas) {
            auto set = std::make_shared<scene::LightmapSet>(input_);
            set->atlas = atlases_[*atlas];
            if (omitRight)
                set->surfaces.erase(core::SceneEntityId{0x7e00, 2});
            snapshot = std::move(set);
        }
        DUCT_TRY(scene_->scene.SetLightmaps(std::move(snapshot)));
        DUCT_TRY_ASSIGN(auto frame, CaptureLinear(2, probes_[probe]));
        EXPECT_FALSE(scene_->runtime->GetFrameDiagnostics().reflectionProbes.empty());
        EXPECT_EQ((frame.table[13] & 0x7fffffffU) + (frame.table[29] & 0x7fffffffU), 1U);
        EXPECT_TRUE(
            std::ranges::any_of(std::span(frame.table).subspan(32), [](auto v) { return v != 0; }));
        DUCT_TRY_ASSIGN(auto output, tests::rendering::detail::CurrentGpuGateEvidenceRoot());
        if (output) {
            std::vector<std::byte> hdr;
            for (std::uint32_t y = 0; y < kExtent.height; ++y) {
                const auto start = frame.image.begin() + std::size_t(y) * frame.rowPitch;
                hdr.insert(hdr.end(), start, start + kExtent.width * 8);
            }
            DUCT_TRY(tests::rendering::detail::WriteEvidenceBytes(
                *output, std::string(name) + ".rgba16f", hdr));
            DUCT_TRY(tests::rendering::detail::WriteEvidenceBytes(
                *output, std::string(name) + ".rgba8", frame.display.pixels));
        }
        return Result<LinearFrame>::Ok(std::move(frame));
    }
};

TEST_F(ForwardLightmaps, DirectionalPageModulatesForPerturbedNormalOnly) {
    using namespace duct;
    auto setup = PrepareReceivers();
    ASSERT_TRUE(setup.IsOk()) << FormatError(setup.GetError());
    Receiver(0).mobility = Receiver(1).mobility = scene::MeshMobility::Static;
    const auto directed = Prefill(3, {1, .25F, .125F}, {.125F, .75F, .375F}, {0, 0, .5F});
    ASSERT_TRUE(directed.IsOk()) << FormatError(directed.GetError());
    atlases_[1] = directed.Unwrap();
    const auto neutral = Draw("neutral-normal-neutral-page", 1, 0);
    const auto neutralDirected = Draw("neutral-normal-directional-page", 1, 1);
    ASSERT_TRUE(neutral.IsOk()) << FormatError(neutral.GetError());
    ASSERT_TRUE(neutralDirected.IsOk()) << FormatError(neutralDirected.GetError());
    EXPECT_NEAR(Sample(neutralDirected.Unwrap(), 28, 49, 0), Sample(neutral.Unwrap(), 28, 49, 0),
                .002F);

    // Tangent-space N = (0.6, 0, 0.8), geometric n = +Z and L1 = 0.5 * +Z give gain 0.9.
    const AssetId normalId{0x9160, 11}, materialId{0x9160, 12};
    const std::array rgba{math::FloatToHalfBits(.8F), math::FloatToHalfBits(.5F),
                          math::FloatToHalfBits(.9F), math::FloatToHalfBits(1)};
    const auto bytes = std::as_bytes(std::span{rgba});
    using Texture = resource::TextureResource;
    auto normal = scene_->resources.RegisterLoaded(
        "/lightmaps/tilted_normal", Texture{1, 1, resource::TextureFormat::R16G16B16A16_SFloat,
                                            std::vector<std::byte>{bytes.begin(), bytes.end()}});
    ASSERT_TRUE(normal.IsOk()) << FormatError(normal.GetError());
    ASSERT_TRUE(scene_->assets
                    .RegisterAsset(normalId, "/lightmaps/tilted_normal",
                                   resource::Traits<Texture>::GetTypeHash())
                    .IsOk());
    resource::MaterialTextureSlots slots;
    slots.normalMap.texture.assetId = normalId;
    auto material = scene_->resources.RegisterLoaded(
        "/lightmaps/test_material", MaterialResource({1, 1, 1, 1}, 0, 1, 1, {}, slots));
    ASSERT_TRUE(material.IsOk()) << FormatError(material.GetError());
    ASSERT_TRUE(scene_->assets
                    .RegisterAsset(materialId, "/lightmaps/test_material",
                                   resource::Traits<MaterialResource>::GetTypeHash())
                    .IsOk());
    Receiver(0).materials = {{.assetId = materialId}};
    const auto tilted = Draw("tilted-normal-neutral-page", 1, 0);
    const auto tiltedDirected = Draw("tilted-normal-directional-page", 1, 1);
    ASSERT_TRUE(tilted.IsOk()) << FormatError(tilted.GetError());
    ASSERT_TRUE(tiltedDirected.IsOk()) << FormatError(tiltedDirected.GetError());
    EXPECT_NEAR(Sample(tiltedDirected.Unwrap(), 28, 49, 0) - Sample(tilted.Unwrap(), 28, 49, 0),
                -.1F * .96F / math::kPi, .002F);
}

TEST_F(ForwardLightmaps, BakedLocalLightSkipsOnlyValidLightmappedSurfaces) {
    using namespace duct;
    auto setup = PrepareReceivers();
    ASSERT_TRUE(setup.IsOk()) << FormatError(setup.GetError());
    Receiver(0).mobility = Receiver(1).mobility = scene::MeshMobility::Static;
    auto& light = *scene_->world.TryGetComponent<scene::PointLight>(point_);
    const auto realtime = Draw("light-realtime-static", 1, 0);
    ASSERT_TRUE(realtime.IsOk()) << FormatError(realtime.GetError());
    light.baked = true;
    const auto baked = Draw("light-baked-static", 1, 0);
    ASSERT_TRUE(baked.IsOk()) << FormatError(baked.GetError());
    EXPECT_GT(Sample(realtime.Unwrap(), 28, 49, 1) - Sample(baked.Unwrap(), 28, 49, 1), .03F);
    const auto invalid = Prefill(4, {1, .25F, .125F}, {.125F, .75F, .375F}, {}, 0);
    ASSERT_TRUE(invalid.IsOk()) << FormatError(invalid.GetError());
    atlases_[1] = invalid.Unwrap();
    const auto missed = Draw("light-baked-invalid-texel", 1, 1);
    ASSERT_TRUE(missed.IsOk()) << FormatError(missed.GetError());
    Receiver(0).mobility = scene::MeshMobility::Movable;
    const auto movableBaked = Draw("light-baked-movable", 1, 0);
    ASSERT_TRUE(movableBaked.IsOk()) << FormatError(movableBaked.GetError());
    light.baked = false;
    const auto movableRealtime = Draw("light-realtime-movable", 1, 0);
    ASSERT_TRUE(movableRealtime.IsOk()) << FormatError(movableRealtime.GetError());
    EXPECT_NEAR(Sample(movableBaked.Unwrap(), 28, 49, 1),
                Sample(movableRealtime.Unwrap(), 28, 49, 1), .002F);
    EXPECT_NEAR(Sample(missed.Unwrap(), 28, 49, 1), Sample(movableBaked.Unwrap(), 28, 49, 1),
                .002F);
}

TEST_F(ForwardLightmaps, LocalLightToggleRebindsClusteredAndLightmappedInputs) {
    using namespace duct;
    const auto setup = PrepareReceivers();
    ASSERT_TRUE(setup.IsOk()) << FormatError(setup.GetError());
    Receiver(0).mobility = Receiver(1).mobility = scene::MeshMobility::Static;
    auto& point = *scene_->world.TryGetComponent<scene::PointLight>(point_);
    point.enabled = false;
    scene_->world.ForEachEntityWith<scene::SpotLight>(
        [](auto, scene::SpotLight& spot) { spot.enabled = false; });
    scene_->world.ForEachEntityWith<scene::DirectionalLight>(
        [](auto, scene::DirectionalLight& sun) { sun.intensity = 0; });
    auto lightmaps = std::make_shared<scene::LightmapSet>(input_);
    lightmaps->atlas = atlases_[0];
    ASSERT_TRUE(scene_->scene.SetLightmaps(std::move(lightmaps)).IsOk());

    const auto before = CaptureLinear(0, probes_[1]);
    ASSERT_TRUE(before.IsOk()) << FormatError(before.GetError());
    EXPECT_NEAR(Sample(before.Unwrap(), 28, 49, 1), .96F * .25F / math::kPi, .003F);
    point.enabled = true;
    const auto after = CaptureLinear(1, probes_[1]);
    ASSERT_TRUE(after.IsOk()) << FormatError(after.GetError());
    ASSERT_GT(after.Unwrap().table.size(), 16U);
    EXPECT_TRUE(std::ranges::any_of(std::span(after.Unwrap().table).subspan(16),
                                    [](auto mask) { return mask == 1; }));
    EXPECT_GT(Sample(after.Unwrap(), 28, 49, 1) - Sample(before.Unwrap(), 28, 49, 1), .03F);

    point.enabled = false;
    const auto disabled = CaptureLinear(0, probes_[1]);
    ASSERT_TRUE(disabled.IsOk()) << FormatError(disabled.GetError());
    EXPECT_TRUE(disabled.Unwrap().table.empty());
    EXPECT_EQ(disabled.Unwrap().display.pixels, before.Unwrap().display.pixels);

    point.enabled = true;
    const auto enabledAgain = CaptureLinear(1, probes_[1]);
    ASSERT_TRUE(enabledAgain.IsOk()) << FormatError(enabledAgain.GetError());
    EXPECT_EQ(enabledAgain.Unwrap().table, after.Unwrap().table);
    EXPECT_EQ(enabledAgain.Unwrap().display.pixels, after.Unwrap().display.pixels);
}

TEST_F(ForwardLightmaps, SceneBindingsReplaceProbeAndRejectStaleMesh) {
    using namespace duct;
    log::SetCategoryLevel("D3D12", log::Level::Debug);
    auto setup = PrepareReceivers();
    ASSERT_TRUE(setup.IsOk()) << FormatError(setup.GetError());
    auto black = Draw("probe-zero", 0, {});
    ASSERT_TRUE(black.IsOk()) << FormatError(black.GetError());
    constexpr float3 probe{.375F, .5F, 1}, probeChange{1.25F, .375F, .25F};
    constexpr float3 a{1, .25F, .125F}, b{.125F, .75F, .375F};
    const auto check = [&](std::string_view name, unsigned gi, std::optional<unsigned> atlas,
                           float3 left, float3 right, bool omitRight = false) {
        auto frame = Draw(name, gi, atlas, omitRight);
        ASSERT_TRUE(frame.IsOk()) << name << ": " << FormatError(frame.GetError());
        float error = 0;
        for (unsigned i = 0; i < 2; ++i) {
            const auto e = i ? right : left;
            const std::array channels{e.x, e.y, e.z};
            for (unsigned y = 43; y < 55; ++y) {
                for (unsigned x = i ? 94 : 21; x < (i ? 109U : 36U); ++x) {
                    for (unsigned c = 0; c < 3; ++c) {
                        const auto delta =
                            Sample(frame.Unwrap(), x, y, c) - Sample(black.Unwrap(), x, y, c);
                        error = (std::max)(error, std::abs(delta - .96F * channels[c] / math::kPi));
                    }
                }
            }
        }
        EXPECT_LE(error, .003F) << name;
        std::printf("Lightmap %.*s max HDR error %.7f\n", int(name.size()), name.data(),
                    double(error));
    };
    ASSERT_NO_FATAL_FAILURE(check("probe-base", 1, {}, probe, probe));
    ASSERT_NO_FATAL_FAILURE(check("probe-change", 2, {}, probeChange, probeChange));
    ASSERT_NO_FATAL_FAILURE(check("default-movable", 1, 0, probe, probe));
    Receiver(0).mobility = Receiver(1).mobility = scene::MeshMobility::Static;
    ASSERT_NO_FATAL_FAILURE(check("valid", 1, 0, a, b));
    EXPECT_EQ(Receiver(0).meshRef.GetCachedHandle(), old_);
    EXPECT_EQ(Receiver(1).meshRef.GetCachedHandle(), old_);
    ASSERT_NO_FATAL_FAILURE(check("atlas-change", 1, 1, {.25F, 1.5F, .5F}, b));
    ASSERT_NO_FATAL_FAILURE(check("valid-probe-change", 2, 0, a, b));
    ASSERT_NO_FATAL_FAILURE(check("valid-black-atlas", 1, 2, {}, {}));
    ASSERT_NO_FATAL_FAILURE(check("unbound-with-valid", 1, 0, a, probe, true));
    Receiver(0).mobility = scene::MeshMobility::Movable;
    ASSERT_NO_FATAL_FAILURE(check("dynamic-unbound", 1, 0, probe, probe, true));
    Receiver(0).mobility = scene::MeshMobility::Static;
    auto reimport = Activate(true);
    ASSERT_TRUE(reimport.IsOk()) << FormatError(reimport.GetError());
    ASSERT_NO_FATAL_FAILURE(check("stale-retains-atlas", 1, 0, probe, probe));
    EXPECT_EQ(Receiver(0).meshRef.GetCachedHandle(), old_);
    input_.surfaces.at(core::SceneEntityId{0x7e00, 2}).artifact = reimport_;
    ASSERT_NO_FATAL_FAILURE(check("new-binding-before-mesh", 1, 0, probe, probe));
    auto current = resource::LoadMeshArtifact(mesh_, scene_->assets, scene_->resources);
    ASSERT_TRUE(current.IsOk()) << FormatError(current.GetError());
    updated_ = current.Unwrap();
    EXPECT_NE(updated_, old_);
    EXPECT_TRUE(scene_->resources.IsValid(old_));
    EXPECT_TRUE(scene_->resources.IsValid(atlases_[0]));
    ASSERT_NO_FATAL_FAILURE(check("stale-left-rebound-right", 1, 0, probe, b));
    EXPECT_EQ(Receiver(0).meshRef.GetCachedHandle(), updated_);
    EXPECT_EQ(Receiver(1).meshRef.GetCachedHandle(), updated_);
    input_.surfaces.at(core::SceneEntityId{0x7e00, 2}).artifact = bound_;
    ASSERT_NO_FATAL_FAILURE(check("new-mesh-old-bindings", 2, 0, probeChange, probeChange));
    ASSERT_NO_FATAL_FAILURE(check("no-atlas-after", 1, {}, probe, probe));
}

// Test observation boundary: capture records GPU copies; only a retired complete capture is
// downloaded here. No production capture/readback or CPU filtering mode is involved.
class CapturedHdrFaces {
  public:
    CapturedHdrFaces(duct::gpu_runtime::Runtime& gpu, std::uint32_t size)
        : gpu_(gpu), size_(size) {}
    ~CapturedHdrFaces() {
        auto token = gpu_.GetDevice().IssueCompletedRetirementToken(
            duct::rhi::GpuQueueClass::Graphics, "captured HDR test images");
        EXPECT_TRUE(token.IsOk());
        if (token.IsOk())
            for (auto image : images_)
                if (image.IsValid())
                    EXPECT_TRUE(gpu_.RetireTexture(image, token.Unwrap()).IsOk());
        gpu_.CollectRetired();
    }
    auto Append(duct::frame_graph::Graph& graph, std::uint32_t face,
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
                             .usage = rhi::TextureUsage::TransferSrc |
                                      rhi::TextureUsage::TransferDst | rhi::TextureUsage::Sampled,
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
                DUCT_TRY_ASSIGN(auto dst,
                                c.ResolveTexture(destination, fg::FrameAccessIntent::Write));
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
    auto Read() -> duct::Result<duct::render_assets::CubeRadiance> {
        using namespace duct;
        auto& device = gpu_.GetDevice();
        const auto alignment = std::max<std::uint64_t>(
            1, device.GetFeatureProfile().limits.bufferCopyRowPitchAlignment);
        const auto pitch = (size_ * 8 + alignment - 1) / alignment * alignment;
        DUCT_TRY_ASSIGN(auto buffer,
                        device.CreateBuffer({.size = pitch * size_,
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
            DUCT_TRY(device.CopyTextureToBuffer(
                images_[face], buffer,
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

  private:
    duct::gpu_runtime::Runtime& gpu_;
    std::uint32_t size_;
    std::array<duct::rhi::TextureHandle, 6> images_{};
};

class ForwardReflectionCapture : public ::testing::Test {
  protected:
    virtual auto GpuBasedValidation() const noexcept -> bool { return true; }
    void SetUp() override {
        setup = duct::tests::rendering::CreateGpuWindowTestContext(
            {.windowTitle = "HDR reflection capture",
             .width = 128,
             .height = 128,
             .validationPolicy = duct::rhi::ValidationPolicy::Required,
             .preferredBackend = kBackend,
             .surfaceIntent = kSurfaceIntent,
             .enableGpuBasedValidation = GpuBasedValidation()});
        ASSERT_EQ(setup.status, duct::tests::rendering::GpuWindowSetupStatus::Ready)
            << setup.message;
        auto& device = *setup.context.device;
        validation.Arm(device, kBackend);
        ASSERT_TRUE(scene.scene.InitializeSnapshotCodecs().IsOk());
        std::vector<StaticMeshVertex> vertices;
        std::vector<std::uint32_t> indices;
        std::vector<MeshResource::SubMesh> submeshes;
        std::vector<AssetId> materials;
        for (std::uint32_t face = 0; face < 6; ++face) {
            const auto center = duct::render_assets::kCubeForward[face] * 2;
            const auto right = duct::render_assets::kCubeRight[face] * 3;
            const auto up = duct::render_assets::kCubeUp[face] * 3;
            const auto normal = -duct::render_assets::kCubeForward[face];
            for (const auto point : {center - right - up, center + right - up, center + right + up,
                                     center - right + up})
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
            ASSERT_TRUE(scene.assets
                            .RegisterAsset(id, path,
                                           duct::resource::Traits<MaterialResource>::GetTypeHash())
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
                .RegisterLoaded("/capture/marker", MaterialResource{{0, 0, 0, 1},
                                                                    0,
                                                                    .5F,
                                                                    1,
                                                                    {5, 5, 5},
                                                                    {},
                                                                    MaterialAlphaMode::Opaque,
                                                                    .5F,
                                                                    false})
                .IsOk());
        for (std::uint32_t face = 0; face < 6; ++face) {
            const auto center = duct::render_assets::kCubeForward[face] * 1.99F +
                                duct::render_assets::kCubeRight[face] * 1.5F +
                                duct::render_assets::kCubeUp[face] * 1.5F;
            const auto right = duct::render_assets::kCubeRight[face] * .35F;
            const auto up = duct::render_assets::kCubeUp[face] * .35F;
            const auto base = static_cast<std::uint32_t>(vertices.size());
            for (const auto point : {center - right - up, center + right - up, center + right + up,
                                     center - right + up})
                vertices.push_back({.position = point,
                                    .normal = -duct::render_assets::kCubeForward[face],
                                    .texCoord0 = {},
                                    .tangent = {right.x, right.y, right.z, 1}});
            submeshes.push_back({static_cast<std::uint32_t>(indices.size()), 6, 6});
            for (auto index : {0U, 2U, 1U, 2U, 0U, 3U})
                indices.push_back(base + index);
        }
        RegisterMesh(scene.resources, scene.assets, kRoomMeshId, "/capture/room",
                     MeshResource{std::move(vertices), std::move(indices), std::move(submeshes)});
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
        ASSERT_TRUE(scene.Start(setup.context, DUCT_SHADER_DIR, options, kRenderOwner).IsOk());
    }
    void TearDown() override {
        EXPECT_TRUE(scene.Shutdown().IsOk());
        if (setup.context.gpuRuntime) {
            setup.context.gpuRuntime->CollectRetired();
            EXPECT_TRUE(setup.context.gpuRuntime->CaptureLeakReport().readbackTickets.empty());
        }
    }
    auto Device() -> duct::rhi::Device& { return *setup.context.device; }
    void Capture(bool cancelAfterSubmission) {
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
            {.world = &frozenWorld,
             .sceneWorld = &frozenScene,
             .computeWorldTransforms = &transforms},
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
    duct::tests::rendering::RequiredValidationDiagnosticsGuard validation;
    duct::tests::rendering::GpuWindowSetupResult setup;
    duct::tests::rendering::ForwardGpuScene scene;
    duct::ecs::EntityHandle room{};
    static constexpr AssetId kRoomMeshId{0x7b82, 1};
    static constexpr std::array<float3, 6> colors{float3{2, 0, 0}, {0, 3, 0}, {0, 0, 4},
                                                  {2, 3, 0},       {0, 3, 4}, {2, 0, 4}};
};
TEST_F(ForwardReflectionCapture, EmptyGpuConsumerIsRejectedBeforeAttachingTheWorld) {
    duct::scene::ComputeWorldTransforms transforms(scene.world);
    const auto created = duct::render_runtime::HdrCubeCapture::Create(
        *setup.context.gpuRuntime, *scene.runtime,
        {.world = &scene.world, .sceneWorld = &scene.scene, .computeWorldTransforms = &transforms},
        std::array{float3{}}, 4, {"missing_consumer"});
    ASSERT_TRUE(created.IsErr());
    EXPECT_EQ(created.GetError().Code(), ErrorCode::InvalidData);
}
TEST_F(ForwardReflectionCapture, SixForwardViewsReadLinearHdrKnownFaces) {
    Capture(false);
}
TEST_F(ForwardReflectionCapture, CancellationKeepsSubmittedFacesUntilRetirement) {
    Capture(true);
}

TEST_F(ForwardReflectionCapture, GpuFacesAdvanceWithoutCpuPollingAndHonorConsumerBackpressure) {
    using namespace duct;
    scene::ComputeWorldTransforms transforms(scene.world);
    bool ready = true;
    std::vector<std::uint32_t> recorded;
    auto started = render_runtime::HdrCubeCapture::Create(
        *setup.context.gpuRuntime, *scene.runtime,
        {.world = &scene.world, .sceneWorld = &scene.scene, .computeWorldTransforms = &transforms},
        std::array{float3{}}, 4, {"gpu_face_schedule"}, .05F, 20,
        {.gpuFace =
             [&](frame_graph::Graph&, rhi::FrameResourceContext, rhi::GpuRetirementToken,
                 std::size_t cube, std::uint32_t face, frame_graph::ResourceHandle image) {
                 EXPECT_EQ(cube, 0U);
                 EXPECT_NE(image, frame_graph::kInvalidResourceHandle);
                 recorded.push_back(face);
                 return Result<void>::Ok();
             },
         .readyForBatch = [&] { return ready; }});
    ASSERT_TRUE(started.IsOk()) << FormatError(started.GetError());
    auto capture = std::move(started).Unwrap();
    const auto camera = MakeExternalCameraView().Unwrap();
    const std::vector<render_runtime::ViewRequest> main{
        {.outputId = {"forward_transparency.viewport"},
         .camera = render_runtime::ViewExternalCamera{camera},
         .extent = {kCaptureWidth, kCaptureHeight}}};
    for (std::uint32_t face = 0; face < 6; ++face) {
        // Deliberately never Poll between faces: submission admits the next face, not CPU drain.
        auto views = capture->NextViews();
        ASSERT_TRUE(views.IsOk());
        EXPECT_EQ(views.Unwrap().size(), 1U) << face;
        auto image = RenderAndReadViewport(*setup.context.platform, Device(),
                                           setup.context.primaryPresentationTarget, *scene.runtime,
                                           *scene.lifecycle, camera, {}, main, capture.get());
        ASSERT_TRUE(image.IsOk()) << FormatError(image.GetError());
        ready = false;
        bool waiting = false;
        EXPECT_TRUE(capture->NextViews(&waiting).Unwrap().empty());
        EXPECT_EQ(waiting, face != 5U);
        ready = true;
    }
    EXPECT_EQ(recorded, (std::vector<std::uint32_t>{0, 1, 2, 3, 4, 5}));
    ASSERT_TRUE(capture->Poll().IsOk());
    EXPECT_TRUE(capture->IsComplete());
    ASSERT_TRUE(capture->Shutdown().IsOk());
}

class ForwardIrradianceCapture : public ForwardReflectionCapture {
  protected:
    auto CaptureGi(float3 position = {}, float energy = 0, float halfExtent = 4,
                   bool irradiance = true) -> duct::Result<duct::render_assets::CubeRadiance> {
        auto data = duct::tests::MakeUniformIrradianceVolume(
            {0x9150, ++sequence},
            duct::resource::MakeIrradianceGrid(
                {{-halfExtent, -halfExtent, -halfExtent}, {halfExtent, halfExtent, halfExtent}}, 8)
                .Unwrap(),
            {energy, energy, energy});
        return CaptureGi(std::move(data), position, irradiance);
    }
    auto CaptureGi(duct::resource::IrradianceVolumeResourceDesc data, float3 position,
                   bool irradiance,
                   std::shared_ptr<duct::render_runtime::IrradianceBakeGpuVolume> gpuAtlas = {},
                   bool preview = false) -> duct::Result<duct::render_assets::CubeRadiance> {
        DUCT_TRY_ASSIGN(auto handle,
                        scene.resources.RegisterLoaded(
                            "/capture/gi/" + std::to_string(sequence),
                            duct::resource::IrradianceVolumeResource{std::move(data)}));
        auto volume = std::make_shared<duct::scene_renderer::RenderIrradianceVolume>();
        if (gpuAtlas)
            *volume = std::shared_ptr<const duct::scene_renderer::GpuIrradianceVolume>(
                gpuAtlas, &gpuAtlas->View());
        else
            *volume = handle;
        duct::scene::ComputeWorldTransforms transforms(scene.world);
        CapturedHdrFaces observed(*setup.context.gpuRuntime, 32);
        DUCT_TRY_ASSIGN(
            auto capture,
            duct::render_runtime::HdrCubeCapture::Create(
                *setup.context.gpuRuntime, *scene.runtime,
                {.world = &scene.world,
                 .sceneWorld = &scene.scene,
                 .computeWorldTransforms = &transforms},
                std::array{position}, 32, {"gi_alpha." + std::to_string(sequence)}, .05F, 20,
                {.viewsPerFrame = 36,
                 .captureIrradiance = irradiance,
                 .irradianceVolume = volume,
                 .gpuFace = [&](duct::frame_graph::Graph& graph, duct::rhi::FrameResourceContext,
                                duct::rhi::GpuRetirementToken, std::size_t cube, std::uint32_t face,
                                duct::frame_graph::ResourceHandle image) {
                     EXPECT_EQ(cube, 0U);
                     return observed.Append(graph, face, image);
                 }}));
        const auto camera = MakeExternalCameraView().Unwrap();
        DUCT_TRY_ASSIGN(auto views, capture->NextViews());
        EXPECT_EQ(views.size(), 6U);
        const std::vector<duct::render_runtime::ViewRequest> main{
            {.outputId = {"forward_transparency.viewport"},
             .camera = duct::render_runtime::ViewExternalCamera{camera},
             .extent = {kCaptureWidth, kCaptureHeight},
             .irradianceVolume = volume,
             .irradianceProbePreview = preview ? gpuAtlas->View().layout.regions[0].volumeId
                                               : duct::core::SceneEntityId{}}};
        DUCT_TRY_ASSIGN(
            auto image,
            RenderAndReadViewport(
                *setup.context.platform, Device(), setup.context.primaryPresentationTarget,
                *scene.runtime, *scene.lifecycle, camera, {}, main, capture.get(), {}, nullptr, {},
                [&](duct::frame_graph::Graph& graph) {
                    if (preview) {
                        bool vertexRead = false;
                        for (const auto& pass : graph.GetBuilder().GetDeclarations())
                            if (pass.name.starts_with("irradiance_probe_previews/"))
                                for (const auto& use : pass.uses)
                                    vertexRead |= use.stage ==
                                                  duct::frame_graph::FrameAccessStage::VertexShader;
                        EXPECT_TRUE(vertexRead)
                            << "GPU sphere preview must declare its vertex atlas reads";
                    }
                    return duct::Result<void>::Ok();
                }));
        (void)image;
        DUCT_TRY(capture->Poll());
        EXPECT_TRUE(capture->IsComplete());
        DUCT_TRY(capture->Shutdown());
        DUCT_TRY(scene.resources.Unload(handle));
        return observed.Read();
    }
    void SetWallMaterial(MaterialAlphaMode mode, bool doubleSided, float opacity = 1,
                         float3 albedo = {}) {
        const AssetId id{0x9151, ++sequence};
        const auto path = "/capture/gi_material/" + std::to_string(sequence);
        ASSERT_TRUE(
            scene.assets
                .RegisterAsset(id, path, duct::resource::Traits<MaterialResource>::GetTypeHash())
                .IsOk());
        ASSERT_TRUE(
            scene.resources
                .RegisterLoaded(path, MaterialResource{{albedo.x, albedo.y, albedo.z, opacity},
                                                       0,
                                                       .5F,
                                                       1,
                                                       {.25F, .25F, .25F},
                                                       {},
                                                       mode,
                                                       .5F,
                                                       doubleSided})
                .IsOk());
        auto* mesh = scene.world.TryGetComponent<duct::scene::MeshRenderer>(room);
        for (auto& material : mesh->materials) {
            material = {};
            material.assetId = id;
        }
    }
    void SetGlobalIrradiance() {
        duct::resource::EnvironmentResourceDesc env;
        env.envCubemapSize = env.irradianceSize = env.prefilterSize = 1;
        env.envCubemapMipLevels = env.prefilterMipLevels = 1;
        env.envCubemapPixels.resize(48);
        env.prefilterPixels.resize(48);
        for (int face = 0; face < 6; ++face)
            for (int channel = 0; channel < 4; ++channel) {
                const auto bits = duct::math::FloatToHalfBits(channel == 3 ? 1 : duct::math::kPi);
                env.irradiancePixels.push_back(static_cast<std::byte>(bits & 255));
                env.irradiancePixels.push_back(static_cast<std::byte>(bits >> 8));
            }
        const AssetId environmentId{0x9153, 1};
        auto environment = duct::resource::CreateEnvironmentResource(std::move(env));
        ASSERT_TRUE(environment.IsOk());
        ASSERT_TRUE(
            scene.resources.RegisterLoaded("/capture/gi_env", std::move(environment).Unwrap())
                .IsOk());
        ASSERT_TRUE(
            scene.assets
                .RegisterAsset(
                    environmentId, "/capture/gi_env",
                    duct::resource::Traits<duct::resource::EnvironmentResource>::GetTypeHash())
                .IsOk());
        const auto entity = scene.scene.CreateEntity().Unwrap();
        scene.world.AddComponent<duct::scene::EnvironmentComponent>(entity)
            .Unwrap()
            .get()
            .environment.assetId = environmentId;
        ASSERT_TRUE(scene.assets
                        .RegisterAsset(
                            duct::scene_renderer::kBrdfLutAssetId, "/capture/gi_brdf",
                            duct::resource::Traits<duct::resource::TextureResource>::GetTypeHash())
                        .IsOk());
        ASSERT_TRUE(
            scene.resources
                .RegisterLoaded("/capture/gi_brdf",
                                duct::resource::TextureResource{
                                    1,
                                    1,
                                    duct::resource::TextureFormat::R16G16_SFloat,
                                    {std::byte{0}, std::byte{60}, std::byte{0}, std::byte{0}},
                                    1})
                .IsOk());
        const auto light = scene.scene.CreateEntity().Unwrap();
        ASSERT_TRUE(
            scene.world
                .AddComponent<duct::scene::DirectionalLight>(
                    light, duct::scene::DirectionalLight{.intensity = 0, .ambientStrength = 0})
                .IsOk());
    }
    std::uint64_t sequence = 0;
};

TEST_F(ForwardIrradianceCapture, PhysicalSkyCapturesKeepTheDiskOutAndPreserveGiAlpha) {
    using namespace duct;
    ASSERT_NO_FATAL_FAILURE(SetGlobalIrradiance());
    scene.world.TryGetComponent<scene::MeshRenderer>(room)->visible = false;
    scene.world.ForEachEntityWith<scene::EnvironmentComponent>([](auto, auto& sky) {
        sky.skyMode = scene::SkyMode::Physical;
        sky.environment = {};
        sky.skyAerialPerspective = true;
        sky.fogEnabled = true;
    });
    ecs::EntityHandle sunlight;
    scene.world.ForEachEntityWith<scene::DirectionalLight>([&](auto entity, auto& sun) {
        sunlight = entity;
        sun.intensity = 1.0F;
        sun.castsShadow = false;
        sun.angularDiameter = scene::kDirectionalLightAngularDiameterMax;
    });
    ASSERT_TRUE(
        scene.scene
            .SetTransform(sunlight,
                          {.rotation = math::TryFromToRotation({0, 0, -1}, {0, 1, 0}).Unwrap()})
            .IsOk());
    const auto gi = CaptureGi();
    ASSERT_TRUE(gi.IsOk()) << FormatError(gi.GetError());
    const auto reflection = CaptureGi({}, 0, 4, false);
    ASSERT_TRUE(reflection.IsOk()) << FormatError(reflection.GetError());
    for (std::size_t f = 0; f < 6; ++f) {
        for (std::size_t i = 0; i < gi.Unwrap().faces[f].size(); ++i) {
            const auto& g = gi.Unwrap().faces[f][i];
            const auto& r = reflection.Unwrap().faces[f][i];
            ASSERT_EQ(g.w, 65504.0F);
            ASSERT_EQ(r.w, 1.0F);
            ASSERT_EQ(g.x, r.x);
            ASSERT_EQ(g.y, r.y);
            ASSERT_EQ(g.z, r.z);
            ASSERT_LT(g.z, 1.0F)
                << "A disk texel would exceed the sky radiance by orders of magnitude";
        }
    }
    EXPECT_GT(gi.Unwrap().faces[2][16 * 32 + 16].z, .01F);
}

TEST_F(ForwardIrradianceCapture, SceneExposureDoesNotAffectProbeRgbOrAlpha) {
    using namespace duct;
    SetGlobalIrradiance();
    scene::EnvironmentComponent* exposure = nullptr;
    scene.world.ForEachEntityWith<scene::EnvironmentComponent>(
        [&](ecs::EntityHandle, scene::EnvironmentComponent& value) { exposure = &value; });
    ASSERT_NE(exposure, nullptr);
    for (bool irradiance : {true, false}) {
        SCOPED_TRACE(irradiance);
        exposure->compensationEV = -8.0F;
        auto low = CaptureGi({}, 0, 4, irradiance);
        ASSERT_TRUE(low.IsOk()) << FormatError(low.GetError());
        exposure->compensationEV = 8.0F;
        auto high = CaptureGi({}, 0, 4, irradiance);
        ASSERT_TRUE(high.IsOk()) << FormatError(high.GetError());
        EXPECT_EQ(low.Unwrap().faces, high.Unwrap().faces);
        EXPECT_GT(low.Unwrap().faces[0][0].x, 0.0F);
    }
}

TEST_F(ForwardIrradianceCapture, ReceiverHalfSpaceRejectsTheProbeBehindTheNormal) {
    using namespace duct;
    const auto light = scene.scene.CreateEntity().Unwrap();
    ASSERT_TRUE(scene.world
                    .AddComponent<scene::DirectionalLight>(
                        light, scene::DirectionalLight{.intensity = 0, .ambientStrength = 0})
                    .IsOk());
    SetWallMaterial(MaterialAlphaMode::Opaque, true, 1, {1, 1, 1});
    auto data = tests::MakeUniformIrradianceVolume(
        {0x9150, ++sequence}, {.bounds = {{-6, -4, -4}, {6, 4, 4}}, .counts = {2, 1, 1}});
    data.irradiance.clear();
    const auto append = [](auto& bytes, float value) {
        const auto bits = math::FloatToHalfBits(value);
        bytes.push_back(static_cast<std::byte>(bits & 255));
        bytes.push_back(static_cast<std::byte>(bits >> 8));
    };
    for (int y = 0; y < 8; ++y)
        for (int x = 0; x < 16; ++x) {
            append(data.irradiance, x < 8 ? math::kPi : 0);
            append(data.irradiance, x >= 8 ? math::kPi : 0);
            append(data.irradiance, 0);
            append(data.irradiance, 1);
        }
    const auto captured = CaptureGi(std::move(data), {}, true);
    ASSERT_TRUE(captured.IsOk()) << FormatError(captured.GetError());
    const auto pixel = captured.Unwrap().faces[0][16 * 32 + 16];
    // At x=2 with inward Ng, only the red probe at x=-3 contributes; green is emissive only.
    EXPECT_NEAR(pixel.x, .25F + .96F, .008F);
    EXPECT_NEAR(pixel.y, .25F, .008F);
    EXPECT_NEAR(pixel.z, .25F, .003F);
}

TEST_F(ForwardIrradianceCapture, BoundaryFacesSelectVolumeByTheReceiverPosition) {
    using namespace duct;
    ASSERT_NO_FATAL_FAILURE(SetGlobalIrradiance());
    SetWallMaterial(MaterialAlphaMode::Opaque, true, 1, {1, 1, 1});
    const auto author = scene.scene.CreateEntity().Unwrap();
    ASSERT_TRUE(scene.scene.SetTransform(author, {.scale = {4, 4, 4}}).IsOk());
    ASSERT_TRUE(
        scene.world
            .AddComponent<scene::IrradianceVolume>(author, scene::IrradianceVolume{.spacing = 8})
            .IsOk());
    auto data = tests::MakeUniformIrradianceVolume(
        *scene.scene.GetSceneId(author),
        resource::MakeIrradianceGrid({{-2, -2, -2}, {2, 2, 2}}, 8).Unwrap());
    const auto handle = scene.resources.RegisterLoaded(
        "/capture/boundary_main", resource::IrradianceVolumeResource(std::move(data)));
    ASSERT_TRUE(handle.IsOk()) << FormatError(handle.GetError());
    auto volume = std::make_shared<scene_renderer::RenderIrradianceVolume>();
    *volume = handle.Unwrap();
    for (const bool inward : {true, false}) {
        SCOPED_TRACE(inward ? "inward front face" : "outward flipped back face");
        const float3 position = inward ? float3{} : float3{3, 0, 0};
        // Both rays hit the same x=2 boundary, owned by [-2,2] regardless of facing.
        const float expected = .25F;
        const auto captured = CaptureGi(position, 0, 2);
        ASSERT_TRUE(captured.IsOk()) << FormatError(captured.GetError());
        EXPECT_NEAR(captured.Unwrap().faces[inward ? 0 : 1][16 * 32 + 16].x, expected, .015F);
        auto camera = MakeExternalCameraView().Unwrap();
        camera.cameraPosition = position;
        camera.viewMatrix = float4x4::TryLookAt(position, {2, 0, 0}, {0, 1, 0}).Unwrap();
        camera.projectionMatrix = float4x4::Ortho(-.4F, .4F, -.4F, .4F, .05F, 20);
        camera.viewProjectionMatrix = camera.projectionMatrix * camera.viewMatrix;
        const auto image = RenderAndReadViewport(
            *setup.context.platform, Device(), setup.context.primaryPresentationTarget,
            *scene.runtime, *scene.lifecycle, camera, {},
            {{.outputId = {"forward_transparency.viewport"},
              .camera = render_runtime::ViewExternalCamera{camera},
              .extent = {kCaptureWidth, kCaptureHeight},
              .irradianceVolume = volume}});
        ASSERT_TRUE(image.IsOk()) << FormatError(image.GetError());
        EXPECT_NEAR(ReadPixel(image.Unwrap(), 64, 64).r, AcesByte(expected), 2);
    }
}

TEST_F(ForwardIrradianceCapture, SignedDistancesMaskBlendAndBackgroundUseColorAlpha) {
    for (const auto mode : {MaterialAlphaMode::Opaque, MaterialAlphaMode::Mask}) {
        SetWallMaterial(mode, false);
        auto inside = CaptureGi();
        ASSERT_TRUE(inside.IsOk()) << duct::FormatError(inside.GetError());
        for (const auto& face : inside.Unwrap().faces) {
            ASSERT_EQ(face.size(), 32U * 32U);
            EXPECT_NEAR(face[16 * 32 + 16].w, 2, .01F);
            EXPECT_NEAR(face[16 * 32 + 16].x, .25F, .002F);
        }
        auto outside = CaptureGi({3, 0, 0});
        ASSERT_TRUE(outside.IsOk()) << duct::FormatError(outside.GetError());
        EXPECT_NEAR(outside.Unwrap().faces[1][16 * 32 + 16].w, -1, .01F);
        EXPECT_EQ(outside.Unwrap().faces[0][16 * 32 + 16].w, 65504);
    }
    SetWallMaterial(MaterialAlphaMode::Opaque, true);
    auto doubleSided = CaptureGi({3, 0, 0});
    ASSERT_TRUE(doubleSided.IsOk()) << duct::FormatError(doubleSided.GetError());
    // The inward room's x=2 face is hit from its back at x=3, distance one metre.
    EXPECT_NEAR(doubleSided.Unwrap().faces[1][16 * 32 + 16].w, -1, .01F);
    SetWallMaterial(MaterialAlphaMode::Blend, true, .5F);
    auto blended = CaptureGi();
    ASSERT_TRUE(blended.IsOk()) << duct::FormatError(blended.GetError());
    EXPECT_EQ(blended.Unwrap().faces[0][16 * 32 + 16].w, 65504);
    EXPECT_NEAR(blended.Unwrap().faces[0][16 * 32 + 16].x,
                .25F * .5F + duct::rhi::ClearColor{}.r * .5F, .002F);
}

TEST_F(ForwardIrradianceCapture, PreviousRoundAtlasChangesDiffuseRadiance) {
    const auto light = scene.scene.CreateEntity().Unwrap();
    ASSERT_TRUE(scene.world
                    .AddComponent<duct::scene::DirectionalLight>(
                        light, duct::scene::DirectionalLight{.intensity = 0, .ambientStrength = 0})
                    .IsOk());
    SetWallMaterial(MaterialAlphaMode::Opaque, true, 1, {1, 1, 1});
    auto first = CaptureGi({}, 0);
    ASSERT_TRUE(first.IsOk()) << duct::FormatError(first.GetError());
    auto feedback = CaptureGi({}, duct::math::kPi);
    ASSERT_TRUE(feedback.IsOk()) << duct::FormatError(feedback.GetError());
    // A known uniform E=pi adds approximately 0.96 diffuse radiance at normal incidence.
    const auto center = 16 * 32 + 16;
    EXPECT_NEAR(first.Unwrap().faces[0][center].x, .25F, .003F);
    EXPECT_NEAR(feedback.Unwrap().faces[0][center].x - first.Unwrap().faces[0][center].x, .96F,
                .015F);
    auto reflection = CaptureGi({}, duct::math::kPi, 4, false);
    ASSERT_TRUE(reflection.IsOk()) << duct::FormatError(reflection.GetError());
    EXPECT_NEAR(reflection.Unwrap().faces[0][center].x, feedback.Unwrap().faces[0][center].x,
                .003F);
    EXPECT_EQ(reflection.Unwrap().faces[0][center].w, 1); // Reflection alpha is not GI distance.
}

TEST_F(ForwardIrradianceCapture, GpuRoundAtlasMatchesPublishedAtlasWithDirectionalTexels) {
    using namespace duct;
    const auto light = scene.scene.CreateEntity().Unwrap();
    ASSERT_TRUE(scene.world
                    .AddComponent<scene::DirectionalLight>(
                        light, scene::DirectionalLight{.intensity = 0, .ambientStrength = 0})
                    .IsOk());
    SetWallMaterial(MaterialAlphaMode::Opaque, true, 1, {1, 1, 1});
    auto data = tests::MakeUniformIrradianceVolume(
        {0x9150, ++sequence}, resource::MakeIrradianceGrid({{-4, -4, -4}, {4, 4, 4}}, 8).Unwrap());
    auto author = scene.scene.CreateEntityWithId(data.volumeId);
    ASSERT_TRUE(author.IsOk());
    ASSERT_TRUE(scene.world
                    .AddComponent<scene::IrradianceVolume>(author.Unwrap(),
                                                           scene::IrradianceVolume{.spacing = 8})
                    .IsOk());
    scene::Transform volumeTransform;
    volumeTransform.scale = {8, 8, 8};
    ASSERT_TRUE(scene.scene.SetTransform(author.Unwrap(), volumeTransform).IsOk());
    // A direction-varying E tile, including its border. Axis normals land between texels;
    // nearest sampling therefore cannot accidentally match the published linear sampler.
    for (std::size_t texel = 0; texel < data.irradiance.size() / 8; ++texel) {
        const float value = (texel % 8 % 2 == 0 ? .5F : 3.5F);
        for (std::size_t channel = 0; channel < 3; ++channel) {
            const auto bits = math::FloatToHalfBits(value);
            data.irradiance[texel * 8 + channel * 2] = static_cast<std::byte>(bits & 255);
            data.irradiance[texel * 8 + channel * 2 + 1] = static_cast<std::byte>(bits >> 8);
        }
    }
    auto cpu = CaptureGi(data, {.17F, -.23F, .31F}, true);
    ASSERT_TRUE(cpu.IsOk()) << FormatError(cpu.GetError());
    auto created = render_runtime::IrradianceBakeGpuVolume::Create(*setup.context.gpuRuntime, data);
    ASSERT_TRUE(created.IsOk()) << FormatError(created.GetError());
    auto atlas = std::move(created).Unwrap();
    ++sequence;
    auto gpu = CaptureGi(data, {.17F, -.23F, .31F}, true, atlas);
    ASSERT_TRUE(gpu.IsOk()) << FormatError(gpu.GetError());
    float maxDifference = 0;
    for (std::size_t face = 0; face < 6; ++face)
        for (std::size_t pixel = 0; pixel < cpu.Unwrap().faces[face].size(); ++pixel) {
            const auto a = cpu.Unwrap().faces[face][pixel], b = gpu.Unwrap().faces[face][pixel];
            maxDifference = (std::max)({maxDifference, std::abs(a.x - b.x), std::abs(a.y - b.y),
                                        std::abs(a.z - b.z), std::abs(a.w - b.w)});
        }
    EXPECT_EQ(maxDifference, 0);
    // Clone initialization writes every atlas on the GPU. Consume the result in a later graph,
    // without exporting/reuploading it. Alternate capture-only and capture + vertex-preview use.
    for (std::uint32_t round = 0; round < 3; ++round) {
        auto cloned = render_runtime::IrradianceBakeGpuVolume::Clone(atlas);
        ASSERT_TRUE(cloned.IsOk());
        auto next = std::move(cloned).Unwrap();
        rhi::FrameResourceContext producerFrame;
        const auto producerCamera = MakeExternalCameraView().Unwrap();
        const std::vector<render_runtime::ViewRequest> producerViews{
            {.outputId = {"forward_transparency.viewport"},
             .camera = render_runtime::ViewExternalCamera{producerCamera},
             .extent = {kCaptureWidth, kCaptureHeight}}};
        auto prepared = RenderAndReadViewport(
            *setup.context.platform, Device(), setup.context.primaryPresentationTarget,
            *scene.runtime, *scene.lifecycle, producerCamera, {}, producerViews, nullptr, {},
            nullptr, {}, [&](frame_graph::Graph& graph) -> Result<void> {
                DUCT_TRY_ASSIGN(producerFrame, Device().GetFrameResourceContext());
                return next->AppendPrepare(graph);
            });
        ASSERT_TRUE(prepared.IsOk()) << FormatError(prepared.GetError());
        ASSERT_TRUE(next->FinishFrame(producerFrame,
                                      rhi::GpuRetirementToken{
                                          .queue = rhi::GpuQueueClass::Graphics,
                                          .progress = Device().GetLastSubmittedGpuProgress(),
                                          .frameSerial = producerFrame.frameSerial})
                        .IsOk());
        ++sequence;
        auto feedback = CaptureGi(data, {.17F, -.23F, .31F}, true, next, round % 2 == 0);
        ASSERT_TRUE(feedback.IsOk()) << FormatError(feedback.GetError());
        for (std::size_t face = 0; face < 6; ++face)
            for (std::size_t pixel = 0; pixel < cpu.Unwrap().faces[face].size(); ++pixel) {
                const auto a = cpu.Unwrap().faces[face][pixel];
                const auto b = feedback.Unwrap().faces[face][pixel];
                EXPECT_EQ(a, b);
            }
        ASSERT_TRUE(next->Shutdown().IsOk());
    }
    ASSERT_TRUE(atlas->Shutdown().IsOk());
}

TEST_F(ForwardIrradianceCapture, OutsideVolumeRetainsGlobalIrradianceWhileFirstRoundInsideIsBlack) {
    ASSERT_NO_FATAL_FAILURE(SetGlobalIrradiance());
    SetWallMaterial(MaterialAlphaMode::Opaque, true, 1, {1, 1, 1});
    auto inside = CaptureGi({}, 0, 4); // Walls at +/-2 are inside this box.
    ASSERT_TRUE(inside.IsOk()) << duct::FormatError(inside.GetError());
    auto outside = CaptureGi({}, 0, 1); // Same walls now lie outside the volume.
    ASSERT_TRUE(outside.IsOk()) << duct::FormatError(outside.GetError());
    const auto center = 16 * 32 + 16;
    EXPECT_NEAR(inside.Unwrap().faces[0][center].x, .25F, .003F);
    EXPECT_NEAR(outside.Unwrap().faces[0][center].x, .25F + .96F, .015F);
}

class ForwardReflectionBake : public ForwardReflectionCapture {
  protected:
    void SetUp() override {
        ForwardReflectionCapture::SetUp();
        if (::testing::Test::HasFatalFailure())
            return;
        ASSERT_TRUE(scene.assets
                        .RegisterAsset(
                            duct::scene_renderer::kBrdfLutAssetId, "/capture/brdf",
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
            ASSERT_TRUE(
                scene.world.AddComponent<duct::scene::ReflectionProbe>(entity.Unwrap()).IsOk());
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
    void TearDown() override {
        if (bake)
            EXPECT_TRUE(bake->Shutdown().IsOk());
        bake.reset();
        projectAssets.Close();
        ForwardReflectionCapture::TearDown();
    }
    void CreateDocument() {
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

        bake = std::make_unique<duct::editor::LightingBake>(
            scene.resources, scene.assets, *setup.context.gpuRuntime, *scene.runtime, scene.Jobs(),
            &documentResources);
        ASSERT_TRUE(bake->InitializeShaders(*scene.shaderLibrary).IsOk());
        camera = MakeExternalCameraView().Unwrap();
    }
    void SettleAssets() {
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
    void UseProjectSource() {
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
        source =
            duct::editor::SceneDocumentSource::ProjectSceneFile(path, "Content/Room.ductscene");
        source.sourceAssetId = metadata.Unwrap().assetId;

        ASSERT_TRUE(bake->Shutdown().IsOk());
        bake.reset();
        ++generation;
        CreateDocument();
    }
    void AddReceiver() {
        const auto light = scene.scene.CreateEntity().Unwrap();
        ASSERT_TRUE(
            scene.world
                .AddComponent<duct::scene::DirectionalLight>(
                    light, duct::scene::DirectionalLight{.intensity = 0, .ambientStrength = 0})
                .IsOk());
        const AssetId receiverMesh{0x7b90, 1}, receiverMaterial{0x7b91, 1}, mrId{0x7b92, 1};
        RegisterMesh(scene.resources, scene.assets, receiverMesh, "/capture/receiver.mesh",
                     MakeQuadMesh(-.2F, .2F, -.2F, .2F));
        ASSERT_TRUE(scene.assets
                        .RegisterAsset(
                            mrId, "/capture/receiver.mr",
                            duct::resource::Traits<duct::resource::TextureResource>::GetTypeHash())
                        .IsOk());
        ASSERT_TRUE(scene.resources
                        .RegisterLoaded(
                            "/capture/receiver.mr",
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
        camera.viewMatrix =
            float4x4::TryLookAt(camera.cameraPosition, {0, 0, 0}, {0, 1, 0}).Unwrap();
        camera.projectionMatrix = float4x4::Ortho(-.4F, .4F, -.4F, .4F, .05F, 20);
        camera.viewProjectionMatrix = camera.projectionMatrix * camera.viewMatrix;
    }
    void ExpectReceiver(const ViewportReadback& image, bool lit = true) {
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
    void Request() { ASSERT_TRUE(bake->Request(editorRequest).IsOk()); }
    void EditSource(const char* = "Changed source") {
        const auto before = *scene.world.TryGetComponent<duct::scene::Transform>(room);
        auto after = before;
        after.position.x += .01F;
        ASSERT_TRUE(commands
                        .Execute(std::make_unique<duct::editor_documents::SetTransformCommand>(
                                     *scene.scene.GetSceneId(room), before, after),
                                 document->CommandContext())
                        .IsOk());
    }
    auto Draw(const std::function<void()>& before = {}) -> duct::Result<ViewportReadback> {
        return RenderAndReadViewport(
            *setup.context.platform, Device(), setup.context.primaryPresentationTarget,
            *scene.runtime, *scene.lifecycle, camera, {}, Views(), nullptr, {}, bake.get(), before);
    }
    auto ReadGpuIrradiance(const duct::scene_renderer::GpuIrradianceVolume& volume,
                           std::size_t imageIndex = 0) -> duct::Result<std::vector<std::byte>> {
        auto& device = Device();
        DUCT_TRY_ASSIGN(auto info, device.GetTextureInfo(volume.images[imageIndex].texture));
        const auto bpp = imageIndex == 1 ? 4U : 8U;
        const auto alignment =
            (std::max<std::uint64_t>)(1, device.GetFeatureProfile()
                                             .limits.bufferCopyRowPitchAlignment);
        const auto pitch =
            device.GetBackend() == duct::rhi::Backend::Vulkan
                ? info.width * bpp
                : static_cast<std::uint32_t>((std::uint64_t(info.width) * bpp + alignment - 1) /
                                             alignment * alignment);
        DUCT_TRY_ASSIGN(auto buffer, device.CreateBuffer(
                                         {.size = static_cast<std::uint64_t>(pitch) * info.height,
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
    auto Views() const -> std::vector<duct::render_runtime::ViewRequest> {
        return {{.outputId = {"forward_transparency.viewport"},
                 .camera = duct::render_runtime::ViewExternalCamera{camera},
                 .extent = {kCaptureWidth, kCaptureHeight}}};
    }
    void AdvanceUntil(const std::function<bool()>& ready) {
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
    void Low() {
        AdvanceUntil([&] { return bake->Status().samples == 1; });
    }
    void Complete() {
        AdvanceUntil(
            [&] { return bake->Status().phase == duct::editor::LightingBakePhase::Complete; });
    }
    void PublishFinal() {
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
    void PublishUnassociatedResult() {
        ASSERT_TRUE(bake->Observe(editorRequest, false, projectAssets).IsOk());
        bake->Bake();
        ASSERT_TRUE(bake->Observe(editorRequest, false, projectAssets).IsOk());
        ASSERT_NO_FATAL_FAILURE(Complete());
        ASSERT_NO_FATAL_FAILURE(PublishFinal());
    }
    void ExpectRetained(duct::editor::LightingPreviewValidity validity) {
        EXPECT_EQ(bake->Status().preview, validity);
        EXPECT_EQ(bake->Status().samples, 1U);
        EXPECT_TRUE(bake->CompleteResources().empty());
        const auto retained = bake->PreviewForFrame();
        ASSERT_TRUE(retained.IsOk());
        ASSERT_TRUE(retained.Unwrap());
        EXPECT_EQ(retained.Unwrap()->size(), 2U);
    }
    duct::core::TypeRegistry types;
    duct::scene::Serializer serializer{types};
    duct::editor_framework::CommandStack commands;
    duct::editor::SceneDocumentSource source =
        duct::editor::SceneDocumentSource::Unsaved("Reflection room.ductscene");
    std::optional<duct::tests::TempDir> projectDirectory;
    duct::editor::ProjectAssets projectAssets;
    std::vector<duct::asset_database::LightingBakeTarget> targets;
    std::vector<std::byte> savedScene;
    std::vector<duct::ecs::EntityHandle> probeEntities;
    std::unique_ptr<duct::editor::SceneDocument> document;
    std::uint64_t generation = 1;
    duct::editor_framework::DocumentRegistry resourceDocuments;
    duct::editor_framework::EditContext resourceEdit{.sceneWorld = &scene.scene};
    duct::editor::SceneInteractionSession resourceInteraction;
    duct::editor::SelectionController resourceSelection;
    duct::editor::SceneEditCoordinator resourceEdits{resourceEdit, resourceInteraction,
                                                     resourceSelection};
    duct::editor::SceneBinding resourceBinding;
    duct::editor::ProjectSession resourceProject;
    duct::editor::DocumentController documentResources;
    std::unique_ptr<duct::editor::LightingBake> bake;
    duct::editor::LightingBakeRequest editorRequest;
    duct::scene::CameraView camera;
};

class ForwardIrradianceIsolation : public ForwardReflectionBake {
  protected:
    static constexpr float kPanelRadiance = 16;
    static constexpr std::uint32_t kWallPixels = 128;
    duct::rhi::BufferHandle hdrBuffer;
    std::uint32_t rowPitch = 0;
    duct::ecs::EntityHandle environmentEntity{};
    std::array<AssetId, 2> environments{{{0x9160, 1}, {0x9160, 2}}};
    std::uint64_t metricSequence = 0;

    void SetUp() override {
        ForwardReflectionBake::SetUp();
        if (::testing::Test::HasFatalFailure())
            return;
        ASSERT_TRUE(scene.scene.DestroyEntity(room).IsOk());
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
        RegisterMesh(scene.resources, scene.assets, walls, "/isolation/walls",
                     MeshResource{std::move(vertices), std::move(indices),
                                  std::vector<MeshResource::SubMesh>{{0, 6 * 6 * 6, 0}}});
        AddRenderable(scene.scene, scene.world, walls, wallMaterial, 0);
        vertices.clear();
        indices.clear();
        AddFace(vertices, indices, {0, 2.95F, 0}, {.5F, 0, 0}, {0, 0, .5F}, {0, -1, 0});
        RegisterMesh(scene.resources, scene.assets, panel, "/isolation/panel",
                     MeshResource{std::move(vertices), std::move(indices),
                                  std::vector<MeshResource::SubMesh>{{0, 6, 0}}});
        AddRenderable(scene.scene, scene.world, panel, panelMaterial, 0);
        const auto volume = scene.scene.CreateEntity().Unwrap();
        ASSERT_TRUE(scene.scene.SetTransform(volume, {.position = {0, 1.5F, 0}, .scale = {6, 3, 6}})
                        .IsOk());
        ASSERT_TRUE(scene.world.AddComponent<duct::scene::IrradianceVolume>(volume).IsOk());
        const auto reflection = scene.scene.CreateEntity().Unwrap();
        ASSERT_TRUE(
            scene.scene.SetTransform(reflection, {.position = {0, 1.5F, 0}, .scale = {6, 3, 6}})
                .IsOk());
        // A sealed-room author volume has no transition to the outside sky at its walls.
        duct::scene::ReflectionProbe probe;
        probe.blendDistance = 0;
        ASSERT_TRUE(
            scene.world.AddComponent<duct::scene::ReflectionProbe>(reflection, probe).IsOk());
        probeEntities.push_back(reflection);
        const auto sun = scene.scene.CreateEntity().Unwrap();
        ASSERT_TRUE(
            scene.scene
                .SetTransform(
                    sun,
                    {.rotation =
                         duct::math::TryFromToRotation({0, 0, -1}, {.35F, .8F, .45F}).Unwrap()})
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
        const auto alignment = std::max<std::uint64_t>(
            1, Device().GetFeatureProfile().limits.bufferCopyRowPitchAlignment);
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
    void TearDown() override {
        if (setup.context.device && hdrBuffer.IsValid()) {
            if (!Device().IsDeviceLost())
                Device().WaitIdle();
            Device().DestroyBuffer(hdrBuffer);
            hdrBuffer.Reset();
        }
        ForwardReflectionBake::TearDown();
    }

  public:
    static void AddFace(std::vector<StaticMeshVertex>& vertices,
                        std::vector<std::uint32_t>& indices, float3 center, float3 right, float3 up,
                        float3 normal) {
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
    static void AddSlab(std::vector<StaticMeshVertex>& vertices,
                        std::vector<std::uint32_t>& indices, float3 lo, float3 hi) {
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

  protected:
    auto Wall(std::size_t face, duct::editor::IrradiancePreview gi, float3 position = {0, 1.5F, 0},
              duct::core::SceneEntityId preview = {}, float width = 6, float orthographicHeight = 0)
        -> duct::Result<std::vector<float4>> {
        using namespace duct;
        camera.cameraPosition = position;
        DUCT_TRY_ASSIGN(
            camera.viewMatrix,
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
                            DUCT_TRY_ASSIGN(auto texture,
                                            context.ResolveTexture(
                                                source, frame_graph::FrameAccessIntent::Read));
                            DUCT_TRY_ASSIGN(auto buffer,
                                            context.ResolveBuffer(
                                                target, frame_graph::FrameAccessIntent::Write));
                            return context.commandList.CopyTextureToBuffer(texture, buffer,
                                                                           rowPitch);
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
    struct Metrics {
        double mean = 0, maximum = 0, corners = 0, middle = 0;
        double diffuseMean = 0, diffuseMaximum = 0, specularMean = 0, specularMaximum = 0;
    };
    auto Measure(std::size_t sky) -> duct::Result<Metrics> {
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
        DUCT_TRY_ASSIGN(auto resource,
                        scene.resources.Get(
                            std::get<resource::Handle<resource::IrradianceVolumeResource>>(*gi)));
        auto black = resource.get().GetDesc();
        for (std::size_t i = 0; i < black.irradiance.size(); i += 8)
            std::fill_n(black.irradiance.begin() + i, 6, std::byte{0});
        auto specular = std::make_shared<scene_renderer::RenderIrradianceVolume>();
        DUCT_TRY_ASSIGN(
            auto blackHandle,
            scene.resources.RegisterLoaded("/isolation/black/" + std::to_string(++metricSequence),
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
                    sky, result.mean, result.maximum, result.corners, result.middle,
                    result.diffuseMean, result.diffuseMaximum, result.specularMean,
                    result.specularMaximum);
        return Result<Metrics>::Ok(result);
    }
};

class ForwardIrradianceUniformSky : public ForwardIrradianceIsolation {
  protected:
    void SetUp() override {
        ForwardIrradianceIsolation::SetUp();
        if (::testing::Test::HasFatalFailure())
            return;
        std::vector<duct::ecs::EntityHandle> remove;
        scene.world.ForEachEntityWith<const duct::scene::MeshRenderer>(
            [&](auto entity, const auto&) { remove.push_back(entity); });
        scene.world.ForEachEntityWith<const duct::scene::ReflectionProbe>(
            [&](auto entity, const auto&) { remove.push_back(entity); });
        scene.world.ForEachEntityWith<const duct::scene::DirectionalLight>(
            [&](auto entity, const auto&) { remove.push_back(entity); });
        for (auto entity : remove)
            ASSERT_TRUE(scene.scene.DestroyEntity(entity).IsOk());
        probeEntities.clear();
        scene.world.ForEachEntityWith<duct::scene::IrradianceVolume>(
            [&](auto entity, auto& volume) {
                volume.spacing = 2;
                EXPECT_TRUE(scene.scene.SetTransform(entity, {.scale = {4, 4, 4}}).IsOk());
            });
        scene.world.TryGetComponent<duct::scene::EnvironmentComponent>(environmentEntity)
            ->environment = {.assetId = environments[1]};
    }
};

TEST_F(ForwardIrradianceUniformSky, FitBoundsExteriorRoofPreservesGlobalDiffuseIrradiance) {
    using namespace duct;
    std::vector<StaticMeshVertex> vertices;
    std::vector<std::uint32_t> indices;
    for (const auto& [lo, hi] : {std::pair{float3{-3.3F, -.3F, -3.3F}, float3{-3, 3.3F, 3.3F}},
                                 {{3, -.3F, -3.3F}, {3.3F, 3.3F, 3.3F}},
                                 {{-3.3F, -.3F, -3.3F}, {3.3F, 0, 3.3F}},
                                 {{-3.3F, 3, -3.3F}, {3.3F, 3.3F, 3.3F}},
                                 {{-3.3F, -.3F, -3.3F}, {3.3F, 3.3F, -3}},
                                 {{-3.3F, -.3F, 3}, {3.3F, 3.3F, 3.3F}},
                                 {{-2.8F, 3.3F, -2.8F}, {-2.5F, 3.7F, -2.5F}}})
        AddSlab(vertices, indices, lo, hi);
    // A roof feature keeps the main exterior roof inside the true building AABB after bias.
    // A flat face exactly at the AABB maximum would use global irradiance even before this fix.
    MeshResource building{std::move(vertices), std::move(indices),
                          std::vector<MeshResource::SubMesh>{{0, 7 * 6 * 6, 0}}};
    const auto bounds = building.GetBoundingBox();
    const AssetId mesh{0x9163, 20}, sky{0x9163, 21}, material{0x9163, 22};
    RegisterMesh(scene.resources, scene.assets, mesh, "/fit_roof/building", std::move(building));
    RegisterMaterial(scene.resources, scene.assets, material, "/fit_roof/material", {1, 1, 1, 1},
                     MaterialAlphaMode::Opaque);
    AddRenderable(scene.scene, scene.world, mesh, material, 0);
    resourceEdits.SetActiveDocument(document.get());
    scene::ComputeWorldTransforms(scene.world).OnUpdate();
    scene.world.ForEachEntityWith<scene::IrradianceVolume>([&](auto entity, auto&) {
        const auto id = scene.scene.GetSceneId(entity);
        ASSERT_TRUE(id.has_value());
        ASSERT_TRUE(resourceEdits.FitIrradianceVolume(*id, bounds).IsOk());
    });
    resource::EnvironmentResourceDesc environment;
    environment.envCubemapSize = environment.irradianceSize = environment.prefilterSize = 1;
    environment.envCubemapMipLevels = environment.prefilterMipLevels = 1;
    const auto append = [](auto& bytes, float value) {
        const auto bits = math::FloatToHalfBits(value);
        bytes.push_back(static_cast<std::byte>(bits & 255));
        bytes.push_back(static_cast<std::byte>(bits >> 8));
    };
    for (int face = 0; face < 6; ++face)
        for (float value : {4.0F, 6.0F, 10.0F, 1.0F}) {
            append(environment.envCubemapPixels, value);
            append(environment.irradiancePixels, value == 1 ? 1 : value * math::kPi);
            append(environment.prefilterPixels, value == 1 ? 1.0F : 0.0F);
        }
    auto resource = resource::CreateEnvironmentResource(std::move(environment));
    ASSERT_TRUE(resource.IsOk());
    ASSERT_TRUE(
        scene.resources.RegisterLoaded("/fit_roof/sky", std::move(resource).Unwrap()).IsOk());
    ASSERT_TRUE(scene.assets
                    .RegisterAsset(sky, "/fit_roof/sky",
                                   resource::Traits<resource::EnvironmentResource>::GetTypeHash())
                    .IsOk());
    scene.world.TryGetComponent<scene::EnvironmentComponent>(environmentEntity)->environment = {
        .assetId = sky};
    const auto global = Wall(3, {}, {0, 6.5F, 0});
    ASSERT_TRUE(global.IsOk()) << FormatError(global.GetError());
    Request();
    ASSERT_FALSE(::testing::Test::HasFatalFailure());
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::minutes(10);
    while (bake->Status().phase != editor::LightingBakePhase::Complete &&
           std::chrono::steady_clock::now() < deadline) {
        ASSERT_TRUE(bake->Poll().IsOk());
        auto image = Draw();
        ASSERT_TRUE(image.IsOk()) << FormatError(image.GetError());
    }
    ASSERT_EQ(bake->Status().phase, editor::LightingBakePhase::Complete);
    const auto baked = Wall(3, bake->IrradianceForFrame(), {0, 6.5F, 0});
    ASSERT_TRUE(baked.IsOk()) << FormatError(baked.GetError());
    const auto mean = [](const auto& pixels) {
        double total = 0;
        for (std::uint32_t y = 32; y < 96; ++y)
            for (std::uint32_t x = 32; x < 96; ++x) {
                const auto p = pixels[y * kWallPixels + x];
                total += .2126 * p.x + .7152 * p.y + .0722 * p.z;
            }
        return total / (64 * 64);
    };
    ASSERT_GT(mean(global.Unwrap()), .01);
    const auto ratio = mean(baked.Unwrap()) / mean(global.Unwrap());
    std::printf("[FIT_ROOF_DIFFUSE] global=%.9g baked=%.9g ratio=%.9g\n", mean(global.Unwrap()),
                mean(baked.Unwrap()), ratio);
    EXPECT_GE(ratio, .95);
    EXPECT_LE(ratio, 1.05);
}

TEST_F(ForwardIrradianceUniformSky, FullBakePreservesUniformSkyThroughAtlasSurfaceAndPreview) {
    using namespace duct;
    Request();
    ASSERT_FALSE(::testing::Test::HasFatalFailure());
    std::array<editor::IrradiancePreview, 2> results;
    std::set<std::pair<editor::LightingBakeStage, std::uint32_t>> rounds;
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::minutes(2);
    while (bake->Status().phase != editor::LightingBakePhase::Complete &&
           std::chrono::steady_clock::now() < deadline) {
        ASSERT_TRUE(bake->Poll().IsOk());
        const auto& status = bake->Status();
        rounds.emplace(status.stage, status.round);
        if (!results[0] && status.stage == editor::LightingBakeStage::IrradianceFinal)
            results[0] = bake->IrradianceForFrame();
        auto image = Draw();
        ASSERT_TRUE(image.IsOk()) << FormatError(image.GetError());
    }
    ASSERT_EQ(bake->Status().phase, editor::LightingBakePhase::Complete);
    results[1] = bake->IrradianceForFrame();
    EXPECT_TRUE(rounds.contains({editor::LightingBakeStage::IrradianceFinal, 1}));
    EXPECT_FALSE(rounds.contains({editor::LightingBakeStage::IrradianceFinal, 2}));
    for (std::uint32_t round = 1; round <= 2; ++round)
        EXPECT_TRUE(rounds.contains({editor::LightingBakeStage::IrradiancePreview, round}));
    const auto halfAt = [](std::span<const std::byte> bytes, std::size_t offset) {
        return math::HalfBitsToFloat(
            static_cast<std::uint16_t>(std::to_integer<unsigned>(bytes[offset]) |
                                       (std::to_integer<unsigned>(bytes[offset + 1]) << 8)));
    };
    const std::array radiance{4.0F, 6.0F, 10.0F};
    core::SceneEntityId volumeId;
    for (std::size_t stage = 0; stage < results.size(); ++stage) {
        ASSERT_TRUE(results[stage]) << "Missing complete irradiance stage " << stage;
        auto loaded = scene.resources.Get(
            std::get<duct::resource::Handle<duct::resource::IrradianceVolumeResource>>(
                *results[stage]));
        ASSERT_TRUE(loaded.IsOk());
        const auto& data = loaded.Unwrap().get().GetDesc();
        volumeId = data.volumeId;
        ASSERT_EQ(data.grid.ProbeCount(), 8U);
        const auto layout = resource::MakeIrradianceAtlasLayout(8);
        float largestError = 0, largestOffset = 0;
        std::uint32_t invalid = 0;
        for (std::uint32_t probe = 0; probe < 8; ++probe) {
            invalid += halfAt(data.probeData, data.grid.SkyIndex(probe) * 8 + 6) == 0 ? 1U : 0U;
            for (std::size_t c = 0; c < 3; ++c)
                largestOffset = (std::max)(largestOffset,
                                           std::abs(halfAt(data.probeData,
                                                           data.grid.SkyIndex(probe) * 8 + c * 2)));
            for (std::uint32_t y = 0; y < 8; ++y)
                for (std::uint32_t x = 0; x < 8; ++x)
                    for (std::size_t c = 0; c < 3; ++c) {
                        const auto offset =
                            (((probe / layout.columns * 8 + y) * layout.columns * 8 +
                              probe % layout.columns * 8 + x) *
                                 4 +
                             c) *
                            2;
                        const float expected =
                            math::HalfBitsToFloat(math::FloatToHalfBits(radiance[c] * math::kPi));
                        largestError =
                            (std::max)(largestError,
                                       std::abs(halfAt(data.irradiance, offset) - expected) /
                                           expected);
                    }
        }
        EXPECT_EQ(invalid, 0U);
        EXPECT_FLOAT_EQ(largestOffset, 0);
        EXPECT_LT(largestError, .02F);
        std::printf("[UNIFORM_SKY] stage=%zu invalid=%u maxOffsetMeters=%.9g maxTexelError=%.9g\n",
                    stage, invalid, largestOffset, largestError);
    }
    // Add the receiver only after baking: the transport fixture has no geometry or sunlight.
    const AssetId meshId{0x9190, 1}, materialId{0x9190, 2};
    std::vector<StaticMeshVertex> vertices;
    std::vector<std::uint32_t> indices;
    AddFace(vertices, indices, {}, {1.5F, 0, 0}, {0, 0, -1.5F}, {0, 1, 0});
    RegisterMesh(scene.resources, scene.assets, meshId, "/uniform_sky/receiver",
                 MeshResource{std::move(vertices), std::move(indices),
                              std::vector<MeshResource::SubMesh>{{0, 6, 0}}});
    RegisterMaterial(scene.resources, scene.assets, materialId, "/uniform_sky/white", {1, 1, 1, 1},
                     MaterialAlphaMode::Opaque);
    const auto receiver = scene.scene.CreateEntity().Unwrap();
    auto& renderer = scene.world.AddComponent<scene::MeshRenderer>(receiver).Unwrap().get();
    renderer.meshRef.assetId = meshId;
    renderer.materials.push_back({.assetId = materialId});
    const auto global = Wall(3, {}, {0, 1, 0});
    ASSERT_TRUE(global.IsOk()) << FormatError(global.GetError());
    const auto volume = Wall(3, results[1], {0, 1, 0});
    ASSERT_TRUE(volume.IsOk()) << FormatError(volume.GetError());
    float surfaceError = 0;
    for (std::uint32_t y = 40; y < 88; ++y)
        for (std::uint32_t x = 40; x < 88; ++x) {
            const auto a = global.Unwrap()[y * kWallPixels + x];
            const auto b = volume.Unwrap()[y * kWallPixels + x];
            for (const auto [expected, measured] : {std::pair{a.x, b.x}, {a.y, b.y}, {a.z, b.z}}) {
                ASSERT_GT(expected, 0);
                surfaceError = (std::max)(surfaceError, std::abs(measured - expected) / expected);
            }
        }
    EXPECT_LT(surfaceError, .02F);
    ASSERT_TRUE(scene.scene.DestroyEntity(receiver).IsOk());
    const auto preview = Wall(5, results[1], {-1, -1, 3}, volumeId);
    ASSERT_TRUE(preview.IsOk()) << FormatError(preview.GetError());
    const auto pixel = preview.Unwrap()[64 * kWallPixels + 64];
    const std::array measured{pixel.x, pixel.y, pixel.z};
    float previewError = 0;
    for (std::size_t c = 0; c < 3; ++c)
        previewError = (std::max)(previewError, std::abs(measured[c] - radiance[c]) / radiance[c]);
    EXPECT_LT(previewError, .02F);
    std::printf(
        "[UNIFORM_SKY] surfaceMaxError=%.9g preview=(%.9g,%.9g,%.9g) previewMaxError=%.9g\n",
        surfaceError, pixel.x, pixel.y, pixel.z, previewError);
}

class ForwardIrradianceThinWall : public ForwardIrradianceIsolation {
  protected:
    void MeasurePartition(bool requireDark, float requiredSpacing = 1);
    void SetProbeGrid(float spacing, float3 position, float3 extent) {
        scene.world.ForEachEntityWith<duct::scene::IrradianceVolume>([&](auto entity,
                                                                         auto& volume) {
            volume.spacing = spacing;
            EXPECT_TRUE(
                scene.scene.SetTransform(entity, {.position = position, .scale = extent}).IsOk());
        });
    }
    void SetUp() override {
        ForwardIrradianceIsolation::SetUp();
        if (::testing::Test::HasFatalFailure())
            return;
        std::vector<duct::ecs::EntityHandle> remove;
        scene.world.ForEachEntityWith<const duct::scene::MeshRenderer>(
            [&](auto entity, const auto&) { remove.push_back(entity); });
        scene.world.ForEachEntityWith<const duct::scene::ReflectionProbe>(
            [&](auto entity, const auto&) { remove.push_back(entity); });
        for (auto entity : remove)
            ASSERT_TRUE(scene.scene.DestroyEntity(entity).IsOk());
        probeEntities.clear();
        scene.world.ForEachEntityWith<duct::scene::DirectionalLight>(
            [](auto, auto& light) { light.intensity = 0; });
        scene.world.TryGetComponent<duct::scene::EnvironmentComponent>(environmentEntity)
            ->environment.assetId = environments[0];
        scene.world.ForEachEntityWith<duct::scene::IrradianceVolume>([&](auto entity, auto&) {
            EXPECT_TRUE(
                scene.scene.SetTransform(entity, {.position = {0, 1.5F, 0}, .scale = {12.1F, 3, 6}})
                    .IsOk());
        });
        std::vector<StaticMeshVertex> vertices;
        std::vector<std::uint32_t> indices;
        // Two sealed 6 x 3 x 6 m interiors; a solid 0.1 m partition, outer walls 0.3 m.
        for (const auto& [lo, hi] :
             {std::pair{float3{-6.35F, -.3F, -3.3F}, float3{-6.05F, 3.3F, 3.3F}},
              {{6.05F, -.3F, -3.3F}, {6.35F, 3.3F, 3.3F}},
              {{-6.35F, -.3F, -3.3F}, {6.35F, 0, 3.3F}},
              {{-6.35F, 3, -3.3F}, {6.35F, 3.3F, 3.3F}},
              {{-6.35F, -.3F, -3.3F}, {6.35F, 3.3F, -3}},
              {{-6.35F, -.3F, 3}, {6.35F, 3.3F, 3.3F}},
              {{-.05F, 0, -3}, {.05F, 3, 3}}})
            AddSlab(vertices, indices, lo, hi);
        RegisterMesh(scene.resources, scene.assets, {0x9182, 1}, "/thin_wall/walls",
                     MeshResource{std::move(vertices), std::move(indices),
                                  std::vector<MeshResource::SubMesh>{{0, 7 * 6 * 6, 0}}});
        AddRenderable(scene.scene, scene.world, {0x9182, 1}, {0x9161, 1}, 0);
        vertices.clear();
        indices.clear();
        AddFace(vertices, indices, {-3.05F, 2.95F, 0}, {.5F, 0, 0}, {0, 0, .5F}, {0, -1, 0});
        RegisterMesh(scene.resources, scene.assets, {0x9182, 2}, "/thin_wall/panel",
                     MeshResource{std::move(vertices), std::move(indices),
                                  std::vector<MeshResource::SubMesh>{{0, 6, 0}}});
        AddRenderable(scene.scene, scene.world, {0x9182, 2}, {0x9161, 2}, 0);
    }
};

class ForwardIrradianceVisibilityBake : public ForwardIrradianceIsolation,
                                        public ::testing::WithParamInterface<int> {
  protected:
    std::vector<std::pair<float3, float3>> solids;
    bool open = false;
    float phase = 0;
    float spacing = 1;
    void SetUp() override {
        ForwardIrradianceIsolation::SetUp();
        if (::testing::Test::HasFatalFailure())
            return;
        open = GetParam() % 2 != 0;
        const bool floorBand = GetParam() >= 6;
        spacing = floorBand ? .25F : (GetParam() >= 4 ? .5F : 1);
        phase = GetParam() >= 2 ? .5F * spacing : 0;
        std::vector<duct::ecs::EntityHandle> remove;
        scene.world.ForEachEntityWith<const duct::scene::MeshRenderer>(
            [&](auto entity, const auto&) { remove.push_back(entity); });
        scene.world.ForEachEntityWith<const duct::scene::ReflectionProbe>(
            [&](auto entity, const auto&) { remove.push_back(entity); });
        for (auto entity : remove)
            ASSERT_TRUE(scene.scene.DestroyEntity(entity).IsOk());
        probeEntities.clear();
        scene.world.ForEachEntityWith<duct::scene::DirectionalLight>(
            [](auto, auto& light) { light.intensity = 0; });
        scene.world.TryGetComponent<duct::scene::EnvironmentComponent>(environmentEntity)
            ->environment.assetId = environments[0];
        scene.world.ForEachEntityWith<duct::scene::IrradianceVolume>([&](auto entity,
                                                                         auto& volume) {
            volume.spacing = spacing;
            // Crop only the .5m control volume, not geometry: the receiver neighbors match
            // the full [-2,2]^3 lattice while this remains a 32-probe experiment.
            constexpr float kFloor = -.1F, kCaptureNear = .05F, kGeometryEpsilon = .0001F;
            // Existing single-volume capability: one Y cell just beyond capture's near plane,
            // with the true receiver inside the bounds. No new placement/authoring feature.
            const float3 extent = floorBand
                                      ? float3{2, 2 * (kCaptureNear + 2 * kGeometryEpsilon), 2}
                                  : GetParam() >= 4 ? float3{2, 1, 2}
                                                    : float3{4, 4, 4};
            const float3 position =
                floorBand         ? float3{phase, kFloor + kCaptureNear + kGeometryEpsilon, phase}
                : GetParam() >= 4 ? float3{phase, -phase, phase}
                                  : float3{phase, phase, phase};
            EXPECT_TRUE(
                scene.scene.SetTransform(entity, {.position = position, .scale = extent}).IsOk());
        });
        solids = {{{-1.1F, -.2F, -1.1F}, {-1, .2F, 1.1F}},
                  {{1, -.2F, -1.1F}, {1.1F, .2F, 1.1F}},
                  {{-1.1F, -.2F, -1.1F}, {1.1F, .2F, -1}},
                  {{-1.1F, -.2F, 1}, {1.1F, .2F, 1.1F}},
                  {{-1, -.2F, -1}, {1, -.1F, 1}}};
        if (open) {
            for (const auto& slab : {std::pair{float3{-1, .1F, -1}, float3{-.5F, .2F, 1}},
                                     {{.5F, .1F, -1}, {1, .2F, 1}},
                                     {{-.5F, .1F, -1}, {.5F, .2F, -.5F}},
                                     {{-.5F, .1F, .5F}, {.5F, .2F, 1}}})
                solids.push_back(slab);
        } else
            solids.push_back({{-1, .1F, -1}, {1, .2F, 1}});
        std::vector<StaticMeshVertex> vertices;
        std::vector<std::uint32_t> indices;
        for (const auto& [lo, hi] : solids)
            AddSlab(vertices, indices, lo, hi);
        const auto count = static_cast<std::uint32_t>(indices.size());
        RegisterMesh(scene.resources, scene.assets, {0x9184, 1}, "/cavity/walls",
                     MeshResource{std::move(vertices), std::move(indices),
                                  std::vector<MeshResource::SubMesh>{{0, count, 0}}});
        AddRenderable(scene.scene, scene.world, {0x9184, 1}, {0x9161, 1}, 0);
        vertices.clear();
        indices.clear();
        AddFace(vertices, indices, {0, .8F, 0}, {.5F, 0, 0}, {0, 0, .5F}, {0, -1, 0});
        RegisterMesh(scene.resources, scene.assets, {0x9184, 2}, "/cavity/panel",
                     MeshResource{std::move(vertices), std::move(indices),
                                  std::vector<MeshResource::SubMesh>{{0, 6, 0}}});
        AddRenderable(scene.scene, scene.world, {0x9184, 2}, {0x9161, 2}, 0);
    }
    // Independent segment/slab intersection, not the distance-moment query.
    bool Visible(float3 a, float3 b) const {
        const auto d = b - a;
        const std::array<double, 3> origin{a.x, a.y, a.z}, direction{d.x, d.y, d.z};
        for (const auto& [lo, hi] : solids) {
            const std::array<double, 3> lower{lo.x, lo.y, lo.z}, upper{hi.x, hi.y, hi.z};
            double begin = 0, end = 1;
            for (int axis = 0; axis < 3; ++axis) {
                if (std::abs(direction[axis]) < 1e-12) {
                    if (origin[axis] < lower[axis] || origin[axis] > upper[axis])
                        end = -1;
                } else {
                    const double t0 = (lower[axis] - origin[axis]) / direction[axis];
                    const double t1 = (upper[axis] - origin[axis]) / direction[axis];
                    begin = (std::max)(begin, (std::min)(t0, t1));
                    end = (std::min)(end, (std::max)(t0, t1));
                }
            }
            if (end >= begin && begin < 1 - 1e-6)
                return false;
        }
        return true;
    }
    double DirectReference(double x, int size) const {
        double sum = 0;
        const double h = .9;
        for (int j = 0; j < size; ++j)
            for (int i = 0; i < size; ++i) {
                const double px = (i + .5) / size - .5, pz = (j + .5) / size - .5;
                bool visible = open;
                for (double y : {.1, .2}) {
                    const double t = (y + .1) / h;
                    visible &= std::abs(x + (px - x) * t) < .5 && std::abs(pz * t) < .5;
                }
                const double r2 = (px - x) * (px - x) + pz * pz + h * h;
                if (visible)
                    sum += 16 * h * h / (r2 * r2 * size * size);
            }
        return sum;
    }
    double ProbeDirectReference(float3 probe) const {
        const double h = .8 - probe.y;
        if (h <= 0)
            return 0;
        constexpr int kSteps = 128;
        double irradiance = 0;
        for (int z = 0; z < kSteps; ++z)
            for (int x = 0; x < kSteps; ++x) {
                const float3 emitter{(x + .5F) / kSteps - .5F, .8F, (z + .5F) / kSteps - .5F};
                if (!Visible(probe, emitter))
                    continue;
                const double dx = emitter.x - probe.x, dz = emitter.z - probe.z;
                const double r2 = dx * dx + dz * dz + h * h;
                irradiance += 16 * h * h / (r2 * r2 * kSteps * kSteps);
            }
        return irradiance;
    }
    auto Floor(duct::editor::IrradiancePreview gi, float x) -> duct::Result<double> {
        // 0.1 mm pixel footprint at the requested world point, viewed from inside the air.
        DUCT_TRY_ASSIGN(auto image, Wall(3, std::move(gi), {x, 0, 0}, {}, .0128F));
        const auto p = image[64 * kWallPixels + 64];
        return duct::Result<double>::Ok((.2126 * p.x + .7152 * p.y + .0722 * p.z) *
                                        duct::math::kPi / (.96 * .75));
    }
};

TEST_P(ForwardIrradianceVisibilityBake, ClosedAndOpenCavityKeepTheirIndependentEnergyTargets) {
    using namespace duct;
    const std::array<float, 3> positions{0, .4F, .8F};
    const std::array<double, 3> reference{14.051684943059453, 11.46047883523175, 0};
    for (std::size_t i = 0; i < positions.size(); ++i) {
        const double fine = DirectReference(positions[i], 400);
        EXPECT_NEAR(fine, open ? reference[i] : 0, 1e-5);
        EXPECT_LT(std::abs(fine - DirectReference(positions[i], 200)) / reference[0], .001);
    }
    Request();
    const bool coarseOpen = open && GetParam() < 6;
    std::array<double, positions.size()> directEnergy{};
    bool measuredDirect = false;
    // The fine floor band takes more than five minutes with Vulkan validation in Debug.
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::minutes(8);
    while (bake->Status().phase != editor::LightingBakePhase::Complete &&
           std::chrono::steady_clock::now() < deadline) {
        ASSERT_TRUE(bake->Poll().IsOk()) << bake->Status().diagnostic;
        if (!measuredDirect &&
            bake->Status().stage == editor::LightingBakeStage::IrradiancePreview &&
            bake->Status().round == 2 && bake->Capture()) {
            const auto views = bake->Capture()->NextViews();
            ASSERT_TRUE(views.IsOk());
            if (!views.Unwrap().empty()) {
                const auto gi = views.Unwrap().front().request.irradianceVolume;
                ASSERT_TRUE(gi);
                for (std::size_t i = 0; i < positions.size(); ++i) {
                    const auto e = Floor(gi, positions[i]);
                    ASSERT_TRUE(e.IsOk()) << FormatError(e.GetError());
                    directEnergy[i] = e.Unwrap();
                    std::printf(
                        "[GI_CAVITY] open=%d spacing=%g phase=%g P=%zu firstRoundE=%.9g ref=%.9g\n",
                        int(open), spacing, phase, i, e.Unwrap(), reference[i]);
                    if (!coarseOpen) {
                        if (open && i < 2)
                            EXPECT_NEAR(e.Unwrap(), reference[i], .1 * reference[i]);
                        else
                            EXPECT_LE(e.Unwrap(), .01 * reference[i < 2 ? i : 0]);
                    }
                }
                measuredDirect = true;
            }
        }
        const auto image = Draw();
        ASSERT_TRUE(image.IsOk()) << FormatError(image.GetError());
    }
    ASSERT_TRUE(measuredDirect);
    ASSERT_EQ(bake->Status().phase, editor::LightingBakePhase::Complete);
    ASSERT_TRUE(bake->IrradianceForFrame());
    const auto loaded =
        scene.resources.Get(std::get<resource::Handle<resource::IrradianceVolumeResource>>(
            *bake->IrradianceForFrame()));
    ASSERT_TRUE(loaded.IsOk());
    const auto& data = loaded.Unwrap().get().GetDesc();
    const auto read = [&](std::uint32_t index, int channel) {
        const auto at = data.grid.SkyIndex(index) * 8 + channel * 2;
        return math::HalfBitsToFloat(
            static_cast<std::uint16_t>(std::to_integer<unsigned>(data.probeData[at]) |
                                       (std::to_integer<unsigned>(data.probeData[at + 1]) << 8)));
    };
    for (std::size_t sample = 0; sample < positions.size(); ++sample) {
        const auto step = data.grid.Spacing();
        const auto bias = (std::min)(.02F * (std::min)({step.x, step.y, step.z}), .02F);
        const float3 p{positions[sample], -.1F, 0}, q = p + float3{0, bias, 0};
        std::array<int, 3> base{};
        const std::array<float, 3> query{q.x, q.y, q.z},
            lower{data.grid.bounds.min.x, data.grid.bounds.min.y, data.grid.bounds.min.z},
            delta{step.x, step.y, step.z};
        std::array<float, 3> fraction{};
        for (int axis = 0; axis < 3; ++axis) {
            base[axis] =
                std::clamp(int(std::floor((query[axis] - lower[axis]) / delta[axis] - .5F)), 0,
                           (std::max)(int(data.grid.counts[axis]) - 2, 0));
            fraction[axis] = std::clamp((query[axis] - lower[axis]) / delta[axis] - .5F, 0.0F,
                                        float(data.grid.counts[axis] - 1)) -
                             base[axis];
        }
        unsigned support = 0;
        double geometryWeight = 0, visibleWeight = 0, probeEnergy = 0;
        for (int z = 0; z < 2; ++z)
            for (int y = 0; y < 2; ++y)
                for (int x = 0; x < 2; ++x) {
                    if (base[0] + x >= int(data.grid.counts[0]) ||
                        base[1] + y >= int(data.grid.counts[1]) ||
                        base[2] + z >= int(data.grid.counts[2]))
                        continue;
                    const auto i = data.grid.Index(base[0] + x, base[1] + y, base[2] + z);
                    const auto pos =
                        data.grid.Position(i) + float3{read(i, 0), read(i, 1), read(i, 2)};
                    const bool valid = read(i, 3) != 0;
                    const bool visible = Visible(p + float3{0, .0001F, 0}, pos);
                    const float trilinear = (x ? fraction[0] : 1 - fraction[0]) *
                                            (y ? fraction[1] : 1 - fraction[1]) *
                                            (z ? fraction[2] : 1 - fraction[2]);
                    support += valid && visible && trilinear > 0;
                    if (coarseOpen && valid && trilinear > 0 && pos.y >= p.y) {
                        const auto d = pos - p;
                        const float distance = math::Length(d);
                        const float cosine =
                            distance > 0 ? std::clamp(d.y / distance, 0.F, 1.F) : 1;
                        const double angular = .5 + .5 * cosine;
                        const double weight = trilinear * angular * angular;
                        geometryWeight += weight;
                        if (visible) {
                            visibleWeight += weight;
                            probeEnergy += weight * ProbeDirectReference(pos);
                        }
                    }
                    if (sample == 0)
                        std::printf("[GI_CAVITY_NEIGHBOR] open=%d spacing=%g phase=%g i=%u "
                                    "p=(%g,%g,%g) valid=%d visible=%d trilinear=%g\n",
                                    int(open), spacing, phase, i, pos.x, pos.y, pos.z, int(valid),
                                    int(visible), trilinear);
                }
        if (coarseOpen) {
            // The same probe can see the panel from the aperture and be visible from a
            // shadowed floor point. Check the discrete field against independent slab rays
            // and emitter quadrature, not against radiance at an unsampled floor point.
            const double divisor = (std::max)(visibleWeight, .2 * geometryWeight);
            const double discrete = divisor > 0 ? probeEnergy / divisor : 0;
            std::printf("[GI_CAVITY_REFERENCE] spacing=%g phase=%g P=%zu direct=%.9g "
                        "discrete=%.9g floor=%.9g\n",
                        spacing, phase, sample, directEnergy[sample], discrete, reference[sample]);
            if (discrete > 0)
                EXPECT_NEAR(directEnergy[sample], discrete, .1 * discrete);
            else
                EXPECT_LE(directEnergy[sample], .01 * reference[sample < 2 ? sample : 0]);
        }
        const auto e = Floor(bake->IrradianceForFrame(), positions[sample]);
        ASSERT_TRUE(e.IsOk());
        // Test-only exact visibility control: retain captured E, mask only geometrically
        // blocked neighbors. This is not a production classification or rendering path.
        auto exact = data;
        for (std::uint32_t i = 0; i < data.grid.ProbeCount(); ++i) {
            const auto pos = data.grid.Position(i) + float3{read(i, 0), read(i, 1), read(i, 2)};
            if (!Visible(p + float3{0, .0001F, 0}, pos)) {
                const auto at = data.grid.SkyIndex(i) * 8 + 6;
                exact.probeData[at] = exact.probeData[at + 1] = std::byte{0};
            }
        }
        const auto handle =
            scene.resources.RegisterLoaded("/cavity/exact/" + std::to_string(sample),
                                           resource::IrradianceVolumeResource(std::move(exact)));
        ASSERT_TRUE(handle.IsOk());
        auto control = std::make_shared<scene_renderer::RenderIrradianceVolume>(handle.Unwrap());
        const auto exactE = Floor(control, positions[sample]);
        ASSERT_TRUE(exactE.IsOk());
        std::printf("[GI_CAVITY_FINAL] open=%d spacing=%g phase=%g P=%zu support=%u E=%.9g "
                    "exactVisibilityE=%.9g\n",
                    int(open), spacing, phase, sample, support, e.Unwrap(), exactE.Unwrap());
        if (!open)
            EXPECT_LE(e.Unwrap(), .01 * reference[sample < 2 ? sample : 0]);
    }
}
INSTANTIATE_TEST_SUITE_P(GridSupport, ForwardIrradianceVisibilityBake,
                         ::testing::Values(0, 1, 2, 3, 4, 5, 6, 7));

// Fixed held-out receivers: none are the earlier P0/P1/P2 calibration points.
// One global grid and one anisotropic local grid are baked together, at a half-cell X/Z phase.
class ForwardIrradianceVolumeSetBake : public ForwardIrradianceVisibilityBake {
  protected:
    auto GpuBasedValidation() const noexcept -> bool override { return false; }
    void SetUp() override {
        ForwardIrradianceVisibilityBake::SetUp();
        if (::testing::Test::HasFatalFailure())
            return;
        scene.world.ForEachEntityWith<duct::scene::IrradianceVolume>([&](auto e, auto& v) {
            v.spacing = 1;
            v.spacingScale = {1, 1, 1};
            EXPECT_TRUE(scene.scene.SetTransform(e, {.scale = {4, 4, 4}}).IsOk());
        });
        const auto local = scene.scene.CreateEntity().Unwrap();
        ASSERT_TRUE(scene.scene.SetName(local, "Cavity detail").IsOk());
        // Boundaries lie inside the opaque slabs, not on reconstructed receiver surfaces.
        // Otherwise a sub-ULP raster position outside the local box selects coarse global GI
        // and feeds that wrong illumination into subsequent transport rounds.
        ASSERT_TRUE(scene.scene.SetTransform(local, {.scale = {2.1F, .22F, 2.1F}}).IsOk());
        duct::scene::IrradianceVolume detail;
        detail.spacing = .25F;
        detail.spacingScale = {.5F, .2F, .5F};
        ASSERT_TRUE(scene.world.AddComponent<duct::scene::IrradianceVolume>(local, detail).IsOk());
        std::vector<StaticMeshVertex> vertices;
        std::vector<std::uint32_t> indices;
        AddFace(vertices, indices, {1.6F, .4F, .6F}, {.025F, 0, 0}, {0, 0, -.025F}, {0, 1, 0});
        RegisterMesh(scene.resources, scene.assets, {0x91a1, 1}, "/set/global_receiver",
                     MeshResource{std::move(vertices), std::move(indices),
                                  std::vector<MeshResource::SubMesh>{{0, 6, 0}}});
        AddRenderable(scene.scene, scene.world, {0x91a1, 1}, {0x9161, 1}, 0);
    }
    void SaveEvidence(const duct::scene_renderer::GpuIrradianceVolume& gpu, const char* stage) {
        using namespace duct;
        if (!std::filesystem::is_directory("build/verification/irradiance-visibility"))
            return;
        std::array<std::vector<std::byte>, 3> images;
        for (std::size_t i = 0; i < images.size(); ++i) {
            auto read = ReadGpuIrradiance(gpu, i);
            ASSERT_TRUE(read.IsOk());
            images[i] = std::move(read).Unwrap();
        }
        std::size_t regionIndex = 0;
        for (const auto& region : gpu.layout.regions) {
            resource::IrradianceVolumeResourceDesc desc{.volumeId = region.volumeId,
                                                        .grid = region.grid,
                                                        .maxDistance = region.maxDistance};
            const auto dimensions = region.Dimensions();
            const std::array outputs{&desc.irradiance, &desc.geometry, &desc.probeData};
            for (std::size_t i = 0; i < images.size(); ++i) {
                const auto bpp = i == 1 ? 4U : 8U;
                const auto rowBytes = dimensions[i][0] * bpp;
                outputs[i]->resize(std::size_t(rowBytes) * dimensions[i][1]);
                for (std::uint32_t y = 0; y < dimensions[i][1]; ++y)
                    std::memcpy(outputs[i]->data() + std::size_t(y) * rowBytes,
                                images[i].data() + std::size_t(region.rowOffsets[i] + y) *
                                                       gpu.layout.dimensions[i][0] * bpp,
                                rowBytes);
            }
            auto bytes = resource::WriteIrradianceVolumeToBytes(
                resource::IrradianceVolumeResource{std::move(desc)});
            ASSERT_TRUE(bytes.IsOk());
            const auto name =
                std::string("build/verification/irradiance-visibility/set-") +
                (Device().GetBackend() == rhi::Backend::Vulkan ? "vulkan-" : "d3d12-") +
                (open ? "open-" : "closed-") + stage + "-" + std::to_string(regionIndex++) +
                ".ductirradiance";
            ASSERT_TRUE(io::WriteBinaryFileAtomic(name, bytes.Unwrap()).IsOk());
        }
    }
    struct Receiver {
        float3 p, normal;
        std::size_t face;
    };
    static constexpr std::array<Receiver, 6> receivers{{{{.13F, -.1F, .07F}, {0, 1, 0}, 3},
                                                        {{.37F, -.1F, .13F}, {0, 1, 0}, 3},
                                                        {{.83F, -.1F, -.19F}, {0, 1, 0}, 3},
                                                        {{.71F, .1F, .29F}, {0, -1, 0}, 2},
                                                        {{-1, .023F, .37F}, {1, 0, 0}, 1},
                                                        {{1.6F, .4F, .6F}, {0, 1, 0}, 3}}};
    double Reference(const Receiver& receiver, int size) const {
        double result = 0;
        for (int y = 0; y < size; ++y)
            for (int x = 0; x < size; ++x) {
                const double px = (x + .5) / size - .5, pz = (y + .5) / size - .5;
                const double dx = px - receiver.p.x, dy = .8 - receiver.p.y, dz = pz - receiver.p.z;
                const double cosine =
                    dx * receiver.normal.x + dy * receiver.normal.y + dz * receiver.normal.z;
                if (cosine <= 0)
                    continue;
                bool visible = true;
                // Exact line intersections with both window planes; these fixed receivers
                // and the panel lie between the side walls, or entirely above their tops.
                for (const double plane : {.1, .2}) {
                    const double t = (plane - receiver.p.y) / dy;
                    if (t > 0 && t < 1)
                        visible &= std::abs(receiver.p.x + dx * t) < .5 &&
                                   std::abs(receiver.p.z + dz * t) < .5;
                }
                const double r2 = dx * dx + dy * dy + dz * dz;
                if (visible)
                    result += 16 * cosine * dy / (r2 * r2 * size * size);
            }
        return result;
    }
    auto Sample(const Receiver& receiver, duct::editor::IrradiancePreview gi)
        -> duct::Result<double> {
        DUCT_TRY_ASSIGN(auto image, Wall(receiver.face, std::move(gi),
                                         receiver.p + receiver.normal * .1F, {}, .0128F, .0128F));
        const auto p = image[64 * kWallPixels + 64];
        return duct::Result<double>::Ok((.2126 * p.x + .7152 * p.y + .0722 * p.z) *
                                        duct::math::kPi / (.75 * .96));
    }
};
TEST_P(ForwardIrradianceVolumeSetBake, GlobalCoverageAndHeldOutCavityReceiversSurviveTogether) {
    using namespace duct;
    std::array<double, receivers.size()> references;
    for (std::size_t i = 0; i < receivers.size(); ++i) {
        references[i] = Reference(receivers[i], 400);
        EXPECT_LT(std::abs(references[i] - Reference(receivers[i], 200)), .001);
    }
    ASSERT_GT(references[0], 0);
    ASSERT_GT(references[1], 0);
    ASSERT_GT(references.back(), 0);
    EXPECT_EQ(references[2], 0);
    EXPECT_EQ(references[3], 0);
    EXPECT_EQ(references[4], 0);
    Request();
    bool direct = false;
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::minutes(12);
    while (bake->Status().phase != editor::LightingBakePhase::Complete &&
           std::chrono::steady_clock::now() < deadline) {
        ASSERT_TRUE(bake->Poll().IsOk()) << bake->Status().diagnostic;
        if (!direct && bake->Status().stage == editor::LightingBakeStage::IrradiancePreview &&
            bake->Status().round == 2 && bake->Capture()) {
            const auto views = bake->Capture()->NextViews();
            ASSERT_TRUE(views.IsOk());
            if (!views.Unwrap().empty()) {
                const auto gi = views.Unwrap().front().request.irradianceVolume;
                ASSERT_TRUE(gi);
                const auto& gpu =
                    *std::get<std::shared_ptr<const scene_renderer::GpuIrradianceVolume>>(*gi);
                ASSERT_EQ(gpu.layout.regions.size(), 2);
                SaveEvidence(gpu, "direct");
                for (const auto& region : gpu.layout.regions) {
                    const auto d = region.grid.Spacing();
                    std::printf("[GI_SET_GRID] id=%s count=%llu spacing=(%g,%g,%g) "
                                "bounds=(%g,%g,%g)-(%g,%g,%g)\n",
                                core::FormatGuid(region.volumeId).c_str(),
                                static_cast<unsigned long long>(region.grid.ProbeCount()), d.x, d.y,
                                d.z, region.grid.bounds.min.x, region.grid.bounds.min.y,
                                region.grid.bounds.min.z, region.grid.bounds.max.x,
                                region.grid.bounds.max.y, region.grid.bounds.max.z);
                }
                for (std::size_t i = 0; i < receivers.size(); ++i) {
                    const auto e = Sample(receivers[i], gi);
                    ASSERT_TRUE(e.IsOk()) << FormatError(e.GetError());
                    std::printf("[GI_SET_DIRECT] open=%d P=%zu E=%.9g ref=%.9g\n", int(open), i,
                                e.Unwrap(), references[i]);
                    if (i == receivers.size() - 1)
                        EXPECT_GT(e.Unwrap(), .001);
                    else if (open && i < 2)
                        EXPECT_NEAR(e.Unwrap(), references[i], .1 * references[i]);
                    else
                        EXPECT_LE(e.Unwrap(), .01 * references[0]);
                }
                direct = true;
            }
        }
        const auto frame = Draw();
        ASSERT_TRUE(frame.IsOk()) << FormatError(frame.GetError());
    }
    ASSERT_TRUE(direct);
    ASSERT_EQ(bake->Status().phase, editor::LightingBakePhase::Complete);
    const auto gi = bake->IrradianceForFrame();
    ASSERT_TRUE(gi);
    const auto* set =
        std::get_if<std::shared_ptr<const scene_renderer::IrradianceVolumeSet>>(gi.get());
    ASSERT_NE(set, nullptr);
    ASSERT_EQ((*set)->regions.size(), 2);
    for (std::size_t i = 0; i < receivers.size(); ++i) {
        const auto e = Sample(receivers[i], gi);
        ASSERT_TRUE(e.IsOk());
        std::printf("[GI_SET_FINAL] open=%d P=%zu E=%.9g\n", int(open), i, e.Unwrap());
        if (i == receivers.size() - 1 || (open && i < 2))
            EXPECT_GT(e.Unwrap(), .001);
        else if (!open)
            EXPECT_LE(e.Unwrap(), .01 * references[0]);
    }
}
INSTANTIATE_TEST_SUITE_P(ClosedAndOpen, ForwardIrradianceVolumeSetBake, ::testing::Values(8, 9));

class ForwardIrradianceVisibility : public ForwardIrradianceCapture {
  protected:
    void SetGeometry(bool slab) {
        std::vector<StaticMeshVertex> vertices;
        std::vector<std::uint32_t> indices;
        if (slab)
            ForwardIrradianceIsolation::AddSlab(vertices, indices, {-.05F, -1, -1}, {.05F, 1, 1});
        else
            ForwardIrradianceIsolation::AddFace(vertices, indices, {}, {1, 0, 0}, {0, 0, -1},
                                                {0, 1, 0});
        const auto count = static_cast<std::uint32_t>(indices.size());
        const AssetId mesh{0x9183, 1};
        RegisterMesh(scene.resources, scene.assets, mesh, "/visibility/geometry",
                     MeshResource{std::move(vertices), std::move(indices),
                                  std::vector<MeshResource::SubMesh>{{0, count, 0}}});
        scene.world.TryGetComponent<duct::scene::MeshRenderer>(room)->meshRef.assetId = mesh;
    }
};

TEST_F(ForwardIrradianceVisibility, ClosedDoubleSidedSlabRetainsSignedGeometricDistance) {
    SetGeometry(true);
    for (const bool doubleSided : {false, true}) {
        SetWallMaterial(MaterialAlphaMode::Opaque, doubleSided);
        const auto captured = CaptureGi();
        ASSERT_TRUE(captured.IsOk()) << duct::FormatError(captured.GetError());
        for (std::uint32_t face = 0; face < 6; ++face) {
            const auto direction = duct::render_assets::CubeDirection(face, 2 * (16.5F / 32) - 1,
                                                                      2 * (16.5F / 32) - 1);
            // Independent ray/axis-plane exit of the closed box, from a known interior point.
            const double exit =
                (std::min)({.05 / std::abs(double(direction.x)), 1 / std::abs(double(direction.y)),
                            1 / std::abs(double(direction.z))});
            const auto measured = captured.Unwrap().faces[face][16 * 32 + 16].w;
            std::printf("[GI_VISIBILITY_CAPTURE] shape=slab doubleSided=%d face=%u "
                        "expected=%.9g measured=%.9g\n",
                        int(doubleSided), face, -exit, measured);
            EXPECT_NEAR(measured, -exit, .01);
        }
    }
}

TEST_F(ForwardIrradianceVisibility, OpenSheetBackHitDoesNotEstablishSolidInterior) {
    SetGeometry(false);
    SetWallMaterial(MaterialAlphaMode::Opaque, false);
    const auto captured = CaptureGi({0, -.1F, 0});
    ASSERT_TRUE(captured.IsOk()) << duct::FormatError(captured.GetError());
    double total = 0, back = 0, discreteBack = 0;
    const auto area = [](double u, double v) {
        return std::atan2(u * v, std::sqrt(1 + u * u + v * v));
    };
    for (std::size_t faceIndex = 0; faceIndex < 6; ++faceIndex) {
        const auto& face = captured.Unwrap().faces[faceIndex];
        for (std::uint32_t y = 0; y < 32; ++y)
            for (std::uint32_t x = 0; x < 32; ++x) {
                const double u0 = 2.0 * x / 32 - 1, u1 = 2.0 * (x + 1) / 32 - 1;
                const double v0 = 2.0 * y / 32 - 1, v1 = 2.0 * (y + 1) / 32 - 1;
                const double angle = area(u0, v0) - area(u0, v1) - area(u1, v0) + area(u1, v1);
                total += angle;
                if (face[y * 32 + x].w < 0)
                    back += angle;
                const auto direction = duct::render_assets::CubeDirection(
                    static_cast<std::uint32_t>(faceIndex), 2 * (x + .5F) / 32 - 1,
                    2 * (y + .5F) / 32 - 1);
                if (direction.y > 0 && std::abs(.1 * direction.x / direction.y) < 1 &&
                    std::abs(.1 * direction.z / direction.y) < 1)
                    discreteBack += angle;
            }
    }
    // The point below one open sheet is in air. Its analytic solid angle is not containment.
    const double expected = std::atan2(1.0, .1 * std::sqrt(2.01)) / duct::math::kPi;
    EXPECT_NEAR(back / total, discreteBack / total, 1e-5);
    EXPECT_GT(back / total, .25);
    std::printf("[GI_VISIBILITY_CAPTURE] shape=open_sheet fraction=%.9g analytic=%.9g "
                "geometryInside=0 currentClassificationInside=%d\n",
                back / total, expected, int(back / total > .25));
}

void ForwardIrradianceThinWall::MeasurePartition(bool requireDark, float requiredSpacing) {
    Request();
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::minutes(5);
    while (bake->Status().phase != duct::editor::LightingBakePhase::Complete &&
           std::chrono::steady_clock::now() < deadline) {
        ASSERT_TRUE(bake->Poll().IsOk());
        auto image = Draw();
        ASSERT_TRUE(image.IsOk()) << duct::FormatError(image.GetError());
    }
    ASSERT_EQ(bake->Status().phase, duct::editor::LightingBakePhase::Complete);
    const auto gi = bake->IrradianceForFrame();
    ASSERT_TRUE(gi);
    if (requireDark) {
        const auto volume = scene.resources.Get(
            std::get<duct::resource::Handle<duct::resource::IrradianceVolumeResource>>(*gi));
        ASSERT_TRUE(volume.IsOk());
        const auto spacing = volume.Unwrap().get().GetDesc().grid.Spacing();
        EXPECT_FLOAT_EQ(spacing.x, requiredSpacing);
        EXPECT_FLOAT_EQ(spacing.y, requiredSpacing);
        EXPECT_FLOAT_EQ(spacing.z, requiredSpacing);
        const auto& grid = volume.Unwrap().get().GetDesc().grid;
        std::printf("[GI_THIN_WALL_GRID] spacing=(%g,%g,%g) min=(%g,%g,%g) max=(%g,%g,%g)\n",
                    spacing.x, spacing.y, spacing.z, grid.bounds.min.x, grid.bounds.min.y,
                    grid.bounds.min.z, grid.bounds.max.x, grid.bounds.max.y, grid.bounds.max.z);
    }
    const auto bright = Wall(0, gi, {-3.05F, 1.5F, 0});
    const auto dark = Wall(1, gi, {3.05F, 1.5F, 0});
    ASSERT_TRUE(bright.IsOk());
    ASSERT_TRUE(dark.IsOk());
    for (float y : {.5F, 1.5F, 2.5F})
        for (float z : {-1.0F, 0.0F, 1.0F}) {
            const float u = duct::render_assets::kCubeRight[0].z * z;
            const auto x = static_cast<std::uint32_t>((u / 6 + .5F) * kWallPixels);
            const auto row = static_cast<std::uint32_t>((1 - y / 3) * kWallPixels);
            const auto sample = [&](const auto& pixels, std::uint32_t column) {
                const auto p = pixels[row * kWallPixels + column];
                // The black environment and absence of local reflections remove specular IBL.
                // Roughness=1 makes kD=.96 at every view angle; wall albedo=.75, AO=1.
                return (.2126 * p.x + .7152 * p.y + .0722 * p.z) * duct::math::kPi / (.96 * .75);
            };
            // Opposite wall views mirror columns; match the actual world-space pixel centers.
            const double lit = sample(bright.Unwrap(), x);
            const double unlit = sample(dark.Unwrap(), kWallPixels - 1 - x);
            EXPECT_GT(lit, 0);
            EXPECT_TRUE(std::isfinite(unlit));
            if (requireDark)
                EXPECT_LE(unlit, .01 * lit);
            const float sampleY = 3 * (1 - (row + .5F) / kWallPixels);
            const float sampleZ =
                duct::render_assets::kCubeRight[0].z * 6 * ((x + .5F) / kWallPixels - .5F);
            std::printf("[GI_THIN_WALL] y=%.8g z=%.8g brightE=%.9g darkE=%.9g ratio=%.9g\n",
                        sampleY, sampleZ, lit, unlit, unlit / lit);
        }
}

TEST_F(ForwardIrradianceThinWall,
       ReportsCorrespondingPartitionSamplesWithoutAnAcceptanceThreshold) {
    ASSERT_NO_FATAL_FAILURE(MeasurePartition(false));
}

TEST_F(ForwardIrradianceThinWall, OneMetreGridKeepsTheSealedRoomBelowOnePercent) {
    // Exact integer extents make actual spacing one metre, not 12.1/ceil(12.1).
    SetProbeGrid(1, {0, 1.5F, 0}, {12, 3, 6});
    ASSERT_NO_FATAL_FAILURE(MeasurePartition(true));
}

TEST_F(ForwardIrradianceThinWall, HalfCellPhaseKeepsTheSealedRoomBelowOnePercent) {
    SetProbeGrid(1, {.5F, 2, .5F}, {12, 3, 6});
    ASSERT_NO_FATAL_FAILURE(MeasurePartition(true));
}

TEST_F(ForwardIrradianceThinWall, HalfMetreLocalGridKeepsTheSealedRoomBelowOnePercent) {
    // Keep walls/light/camera fixed. Crop only the diagnostic volume: identical receiver
    // neighbors to the full .5m lattice, without 1728 diffuse probes and 1184 outer samples.
    SetProbeGrid(.5F, {0, 1.5F, 0}, {2, 3, 4});
    ASSERT_NO_FATAL_FAILURE(MeasurePartition(true, .5F));
}

TEST_F(ForwardIrradianceIsolation, AuthoredLocalBlackAndUnsupportedSamplesDoNotFallBackToGlobal) {
    using namespace duct;
    // Exercise the ordinary author-ref -> extraction -> residency -> Forward path, no preview
    // override.
    scene.world.ForEachEntityWith<scene::DirectionalLight>(
        [](auto, auto& sun) { sun.intensity = 0; });
    scene.world.TryGetComponent<scene::EnvironmentComponent>(environmentEntity)
        ->environment.assetId = environments[0];
    const auto global = [&] {
        ecs::EntityHandle result;
        scene.world.ForEachEntityWith<scene::IrradianceVolume>(
            [&](auto e, const auto&) { result = e; });
        return result;
    }();
    const auto local = scene.scene.CreateEntity().Unwrap();
    ASSERT_TRUE(
        scene.scene.SetTransform(local, {.position = {0, .5F, 0}, .scale = {1, 1, 1}}).IsOk());
    ASSERT_TRUE(scene.world.AddComponent<scene::IrradianceVolume>(local).IsOk());
    const auto setData = [&](auto entity, AssetId asset, float energy, bool supported) {
        scene::ComputeWorldTransforms(scene.world).OnUpdate();
        auto& volume = *scene.world.TryGetComponent<scene::IrradianceVolume>(entity);
        volume.spacing = entity == local ? .25F : 2;
        auto grid = scene::ComputeIrradianceGrid(
            volume, *scene.world.TryGetComponent<scene::LocalToWorld>(entity));
        ASSERT_TRUE(grid.IsOk());
        auto data = tests::MakeUniformIrradianceVolume(*scene.scene.GetSceneId(entity),
                                                       grid.Unwrap(), {energy, energy, energy});
        if (!supported)
            for (std::size_t i = 6; i < data.probeData.size(); i += 8) {
                data.probeData[i] = std::byte{0};
                data.probeData[i + 1] = std::byte{0};
            }
        const auto path = "/set/" + core::FormatGuid(asset);
        ASSERT_TRUE(
            scene.assets
                .RegisterAsset(asset, path,
                               resource::Traits<resource::IrradianceVolumeResource>::GetTypeHash())
                .IsOk());
        ASSERT_TRUE(scene.resources
                        .RegisterLoaded(path, resource::IrradianceVolumeResource{std::move(data)})
                        .IsOk());
        volume.irradiance.assetId = asset;
    };
    ASSERT_NO_FATAL_FAILURE(setData(global, {0x91a0, 1}, 4, true));
    ASSERT_NO_FATAL_FAILURE(setData(local, {0x91a0, 2}, 0, true));
    const auto sample = [&](float x) -> Result<double> {
        DUCT_TRY_ASSIGN(auto image, Wall(3, {}, {x, .1F, 0}, {}, .0128F));
        const auto p = image[64 * kWallPixels + 64];
        return Result<double>::Ok((.2126 * p.x + .7152 * p.y + .0722 * p.z) * math::kPi /
                                  (.75 * .96));
    };
    auto inside = sample(.13F), outside = sample(.8F);
    ASSERT_TRUE(inside.IsOk());
    ASSERT_TRUE(outside.IsOk());
    EXPECT_NEAR(inside.Unwrap(), 0, .001);
    EXPECT_NEAR(outside.Unwrap(), 4, .01);
    ASSERT_NO_FATAL_FAILURE(setData(local, {0x91a0, 3}, 8, false));
    inside = sample(.13F);
    ASSERT_TRUE(inside.IsOk());
    EXPECT_NEAR(inside.Unwrap(), 0, .001);
    // Not baked is a distinct author state; it contributes no local result yet.
    scene.world.TryGetComponent<scene::IrradianceVolume>(local)->irradiance = {};
    inside = sample(.13F);
    ASSERT_TRUE(inside.IsOk());
    EXPECT_NEAR(inside.Unwrap(), 4, .01);
    ASSERT_NO_FATAL_FAILURE(setData(local, {0x91a0, 4}, 4, true));
    for (float x : {.499F, .501F}) {
        const auto boundary = sample(x);
        ASSERT_TRUE(boundary.IsOk());
        EXPECT_NEAR(boundary.Unwrap(), 4, .01);
    }
}

TEST_F(ForwardIrradianceIsolation, SkyBoundaryKeepsExteriorReflectionAndBlocksTheSealedInterior) {
    using namespace duct;
    for (auto entity : probeEntities)
        ASSERT_TRUE(scene.scene.DestroyEntity(entity).IsOk());
    probeEntities.clear();
    scene.world.ForEachEntityWith<scene::IrradianceVolume>([&](auto entity, auto& volume) {
        volume.spacing = 4;
        // Both wall surfaces are inside the authored bounds, but every irradiance probe
        // remains inside the room. Only the new boundary samples can see the exterior sky.
        EXPECT_TRUE(
            scene.scene
                .SetTransform(entity, {.position = {0, 1.5F, 0}, .scale = {7.2F, 4.2F, 7.2F}})
                .IsOk());
    });
    scene.world.TryGetComponent<scene::EnvironmentComponent>(environmentEntity)
        ->environment.assetId = environments[1];
    resource::IrradianceVolumeResourceDesc data;
    // Explicit diagnostic input reuses an actual complete capture when iterating the query.
    // Normal regression runs still execute the real bake below with exactly the same gates.
    std::string frozenPath;
#if defined(_WIN32)
    char* path = nullptr;
    std::size_t length = 0;
    ASSERT_EQ(_dupenv_s(&path, &length, "DUCT_GI_FROZEN_SKY"), 0);
    if (path)
        frozenPath = path;
    std::free(path);
#else
    if (const auto* path = std::getenv("DUCT_GI_FROZEN_SKY"))
        frozenPath = path;
#endif
    if (!frozenPath.empty()) {
        std::ifstream file(frozenPath, std::ios::binary | std::ios::ate);
        ASSERT_TRUE(file.is_open());
        const auto size = file.tellg();
        ASSERT_GT(size, 0);
        std::vector<std::byte> bytes(static_cast<std::size_t>(size));
        file.seekg(0);
        file.read(reinterpret_cast<char*>(bytes.data()), bytes.size());
        ASSERT_FALSE(file.fail());
        auto loaded = resource::Traits<resource::IrradianceVolumeResource>::LoadFromBytes(bytes);
        ASSERT_TRUE(loaded.IsOk()) << FormatError(loaded.GetError());
        data = loaded.Unwrap().GetDesc();
        // Fixture instances have fresh SceneEntityIds; retain captured pixels, associate only
        // their existing v3 payload with this instance's equivalent authored volume.
        scene.world.ForEachEntityWith<const scene::IrradianceVolume>(
            [&](auto entity, const auto&) { data.volumeId = *scene.scene.GetSceneId(entity); });
    } else {
        Request();
        ASSERT_FALSE(::testing::Test::HasFatalFailure());
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::minutes(3);
        while (bake->Status().phase != editor::LightingBakePhase::Complete &&
               std::chrono::steady_clock::now() < deadline) {
            ASSERT_TRUE(bake->Poll().IsOk());
            auto image = Draw();
            ASSERT_TRUE(image.IsOk()) << FormatError(image.GetError());
        }
        ASSERT_EQ(bake->Status().phase, editor::LightingBakePhase::Complete);
        ASSERT_TRUE(bake->IrradianceForFrame());
        auto loaded = scene.resources.Get(
            std::get<duct::resource::Handle<duct::resource::IrradianceVolumeResource>>(
                *bake->IrradianceForFrame()));
        ASSERT_TRUE(loaded.IsOk());
        data = loaded.Unwrap().get().GetDesc();
    }
    EXPECT_EQ(data.grid.counts, (std::array<std::uint32_t, 3>{2, 2, 2}));
    EXPECT_EQ(data.grid.ProbeCount(), 8U);
    for (std::size_t i = 0; i < data.irradiance.size(); i += 8)
        std::fill_n(data.irradiance.begin() + i, 6, std::byte{0});
    auto unoccluded = data;
    auto missingBoundary = data;
    const auto layout = resource::MakeIrradianceGeometryLayout(data.grid);
    for (std::uint32_t sample = 0; sample < data.grid.SkyProbeCount(); ++sample)
        for (std::uint32_t y = 16; y < 24; ++y)
            for (std::uint32_t x = 0; x < 16; ++x) {
                const auto offset = ((sample / layout.columns * 24 + y) * layout.columns * 16 +
                                     sample % layout.columns * 16 + x) *
                                    4;
                unoccluded.geometry[offset] = unoccluded.geometry[offset + 2] = std::byte{0};
                unoccluded.geometry[offset + 1] = unoccluded.geometry[offset + 3] = std::byte{0x3c};
                if (!data.grid.IrradianceIndex(sample))
                    std::fill_n(missingBoundary.geometry.begin() + offset, 4, std::byte{0});
            }
    const auto registerData = [&](const char* path, auto description) {
        auto handle = scene.resources.RegisterLoaded(
            path, resource::IrradianceVolumeResource{std::move(description)});
        EXPECT_TRUE(handle.IsOk());
        auto result = std::make_shared<scene_renderer::RenderIrradianceVolume>();
        if (handle.IsOk())
            *result = handle.Unwrap();
        return result;
    };
    const auto full = registerData("/sky_boundary/full", std::move(data));
    const auto reference = registerData("/sky_boundary/unoccluded", std::move(unoccluded));
    const auto missing = registerData("/sky_boundary/missing", std::move(missingBoundary));
    const auto mean = [](const auto& pixels) {
        double total = 0;
        for (std::uint32_t y = 32; y < 96; ++y)
            for (std::uint32_t x = 32; x < 96; ++x) {
                const auto p = pixels[y * kWallPixels + x];
                total += .2126 * p.x + .7152 * p.y + .0722 * p.z;
            }
        return total / (64 * 64);
    };
    auto exterior = Wall(4, full, {0, 1.5F, -6});
    auto exteriorReference = Wall(4, reference, {0, 1.5F, -6});
    auto exteriorMissing = Wall(4, missing, {0, 1.5F, -6});
    auto interior = Wall(5, full);
    auto interiorReference = Wall(5, reference);
    ASSERT_TRUE(exterior.IsOk());
    ASSERT_TRUE(exteriorReference.IsOk());
    ASSERT_TRUE(exteriorMissing.IsOk());
    ASSERT_TRUE(interior.IsOk());
    ASSERT_TRUE(interiorReference.IsOk());
    ASSERT_GT(mean(exteriorReference.Unwrap()), .01);
    ASSERT_GT(mean(interiorReference.Unwrap()), .01);
    const auto exteriorRatio = mean(exterior.Unwrap()) / mean(exteriorReference.Unwrap());
    const auto interiorRatio = mean(interior.Unwrap()) / mean(interiorReference.Unwrap());
    const auto missingRatio = mean(exteriorMissing.Unwrap()) / mean(exteriorReference.Unwrap());
    const auto luminance = [](float4 p) { return .2126 * p.x + .7152 * p.y + .0722 * p.z; };
    constexpr auto center = 64 * kWallPixels + 64;
    ASSERT_GT(luminance(exteriorReference.Unwrap()[center]), 0);
    ASSERT_GT(luminance(interiorReference.Unwrap()[center]), 0);
    std::printf(
        "[SKY_BOUNDARY_PIXEL] x=64 y=64 exterior=%.9g interior=%.9g\n",
        luminance(exterior.Unwrap()[center]) / luminance(exteriorReference.Unwrap()[center]),
        luminance(interior.Unwrap()[center]) / luminance(interiorReference.Unwrap()[center]));
    EXPECT_GT(exteriorRatio, .95);
    EXPECT_LT(interiorRatio, .01);
    EXPECT_LT(missingRatio, .05);
    std::printf("[SKY_BOUNDARY] exterior=%.9g interior=%.9g missingBoundary=%.9g\n", exteriorRatio,
                interiorRatio, missingRatio);
}

TEST_F(ForwardIrradianceIsolation, ClosedRoomSeparatesExteriorSkyAndKeepsCornersBelowWallMiddle) {
    const auto sky = Measure(1);
    ASSERT_TRUE(sky.IsOk()) << duct::FormatError(sky.GetError());
    const auto dark = Measure(0);
    ASSERT_TRUE(dark.IsOk()) << duct::FormatError(dark.GetError());
    EXPECT_GT(dark.Unwrap().mean, .001);
    EXPECT_LT(std::abs(sky.Unwrap().mean - dark.Unwrap().mean) / dark.Unwrap().mean, .01);
    EXPECT_LT(std::abs(sky.Unwrap().maximum - dark.Unwrap().maximum) / dark.Unwrap().maximum, .01);
    EXPECT_LT(std::abs(sky.Unwrap().diffuseMean - dark.Unwrap().diffuseMean) /
                  dark.Unwrap().diffuseMean,
              .01);
    EXPECT_LT(std::abs(sky.Unwrap().diffuseMaximum - dark.Unwrap().diffuseMaximum) /
                  dark.Unwrap().diffuseMaximum,
              .01);
    for (const auto& result : {sky.Unwrap(), dark.Unwrap()})
        EXPECT_LE(result.corners, result.middle * 1.1);
}

TEST_F(ForwardReflectionBake, UnsupportedIrradianceResultIsNotBakedWithoutBreakingTheViewport) {
    using namespace duct;
    for (auto entity : probeEntities)
        ASSERT_TRUE(scene.world.RemoveComponent<scene::ReflectionProbe>(entity).IsOk());
    auto directory = tests::TempDir::Create("unsupported_irradiance");
    ASSERT_TRUE(directory.IsOk());
    auto temporary = std::move(directory).Unwrap();
    const std::array bytes{std::byte{'D'}, std::byte{'I'}, std::byte{'R'}, std::byte{'V'},
                           std::byte{2},   std::byte{0},   std::byte{0},   std::byte{0}};
    ASSERT_TRUE(
        io::WriteBinaryFileAtomic(temporary.Subpath("volume.ductirradiance"), bytes).IsOk());
    ASSERT_TRUE(scene.vfs.Mount({"/unsupported_gi", temporary.Path()}).IsOk());
    const AssetId id{0x9163, 1};
    ASSERT_TRUE(
        scene.assets
            .RegisterAsset(id, "/unsupported_gi/volume.ductirradiance",
                           resource::Traits<resource::IrradianceVolumeResource>::GetTypeHash())
            .IsOk());
    const auto entity = scene.scene.CreateEntity().Unwrap();
    auto& volume = scene.world.AddComponent<scene::IrradianceVolume>(entity).Unwrap().get();
    volume.irradiance.assetId = id;
    documentResources.AcquireSceneResources(scene.scene);
    EXPECT_TRUE(volume.irradiance.GetCachedHandle().IsNull());
    EXPECT_EQ(volume.irradiance.assetId, id);
    ASSERT_TRUE(bake->Observe(editorRequest, false, projectAssets).IsOk());
    EXPECT_EQ(bake->StatusText(), "GI not baked");
    const auto image = Draw();
    ASSERT_TRUE(image.IsOk()) << FormatError(image.GetError());
    EXPECT_EQ(volume.irradiance.assetId, id);
    EXPECT_FALSE(bake->HasWork());
}

class ForwardRayLightmaps : public ForwardReflectionBake {
  protected:
    using float2 = duct::math::float2;
    void SetUp() override {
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
        ASSERT_TRUE(
            scene.vfs.Mount({.virtualRoot = "/ray", .physicalRoot = fixtures->Path()}).IsOk());
        RegisterMaterial(scene.resources, scene.assets, white, "/ray/white", {1, 1, 1, 1},
                         MaterialAlphaMode::Opaque);
        RegisterMaterial(scene.resources, scene.assets, black, "/ray/black", {0, 0, 0, 1},
                         MaterialAlphaMode::Opaque);
        camera.cameraPosition = {0, 0, 2};
        camera.viewMatrix = float4x4::TryLookAt({0, 0, 2}, {0, 0, 0}, {0, 1, 0}).Unwrap();
        camera.projectionMatrix = float4x4::Ortho(-1, 1, -1, 1, .05F, 10);
        camera.viewProjectionMatrix = camera.projectionMatrix * camera.viewMatrix;
        editorRequest.quality.lightmapPairs = 8;
    }
    std::optional<duct::tests::TempDir> fixtures;
    const AssetId white{0x73c1, 1}, black{0x73c1, 2};

    struct ProbeReadback {
        duct::render_assets::CubeRadiance hdr;
        unsigned shadowFaces = 0;
        unsigned clears = 0;
        unsigned loads = 0;
    };
    auto ReadProbe() -> duct::Result<ProbeReadback> {
        using namespace duct;
        constexpr std::uint32_t size = 32;
        ProbeReadback result;
        auto& gpu = *setup.context.gpuRuntime;
        CapturedHdrFaces pixels(gpu, size);
        scene::ComputeWorldTransforms transforms(scene.world);
        DUCT_TRY_ASSIGN(
            auto capture,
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
            const auto shadows =
                offered.empty() ? nullptr : offered.front().request.reflectionShadows;
            DUCT_TRY_ASSIGN(
                [[maybe_unused]] auto rendered,
                RenderAndReadViewport(
                    *setup.context.platform, Device(), setup.context.primaryPresentationTarget,
                    *scene.runtime, *scene.lifecycle, camera, {}, Views(), capture.get(), {},
                    nullptr, {}, [&](frame_graph::Graph& graph) -> Result<void> {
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

    auto AddMesh(std::uint64_t index, MeshResource mesh, AssetId material, float3 position = {},
                 bool isStatic = true) -> duct::Result<duct::ecs::EntityHandle> {
        using namespace duct;
        const AssetId asset{0x73c2, index};
        const core::ArtifactId artifact{0x73c3, index};
        const auto name = std::to_string(index) + ".ductmesh";
        DUCT_TRY_ASSIGN(const auto bytes, resource::WriteMeshToBytes(mesh));
        DUCT_TRY(io::WriteBinaryFileAtomic(fixtures->Subpath(name), bytes));
        DUCT_TRY(scene.assets.RegisterAsset(
            asset, "/ray/" + name, resource::Traits<MeshResource>::GetTypeHash(), artifact));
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
    auto Quad(float half) -> MeshResource {
        auto quad = MakeQuadMesh(-half, half, -half, half);
        std::vector<StaticMeshVertex> vertices(quad.GetVertices().begin(),
                                               quad.GetVertices().end());
        for (auto& vertex : vertices)
            vertex.texCoord1 = vertex.texCoord0;
        return MeshResource{std::move(vertices), {0, 1, 2, 0, 2, 3}};
    }
    auto Box(float3 lo, float3 hi) -> MeshResource {
        std::vector<StaticMeshVertex> vertices;
        std::vector<std::uint32_t> indices;
        ForwardIrradianceIsolation::AddSlab(vertices, indices, lo, hi);
        for (std::uint32_t i = 0; i < vertices.size(); ++i) {
            const auto face = i / 4;
            const float x = (face % 3) / 3.F + .025F;
            const float y = (face / 3) / 2.F + .025F;
            constexpr std::array<float2, 4> corners{{{0, 0}, {.28F, 0}, {.28F, .45F}, {0, .45F}}};
            vertices[i].texCoord1 = corners[i % 4] + float2{x, y};
        }
        return MeshResource{std::move(vertices), std::move(indices)};
    }
    auto Sky(float level) -> duct::Result<void> {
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
    auto Bake() -> duct::Result<void> {
        using namespace duct;
        DUCT_TRY(bake->Observe(editorRequest, false, projectAssets));
        bake->Bake();
        for (const auto start = std::chrono::steady_clock::now();
             std::chrono::steady_clock::now() - start < std::chrono::minutes(3);) {
            DUCT_TRY(bake->Observe(editorRequest, false, projectAssets));
            if (bake->Status().phase == editor::LightingBakePhase::Failed)
                break;
            if (bake->Status().phase == editor::LightingBakePhase::Complete &&
                scene.scene.GetLightmaps()) {
                std::printf("[LIGHTMAP_BAKE] seconds=%.3f\n",
                            std::chrono::duration<double>(std::chrono::steady_clock::now() - start)
                                .count());
                return Result<void>::Ok();
            }
            DUCT_TRY_ASSIGN([[maybe_unused]] const auto viewport, Draw());
        }
        return Result<void>::Err(ErrorCode::InvalidState,
                                 "Lightmap did not publish: " + bake->Status().diagnostic,
                                 ErrorSubsystem::Editor);
    }
    auto SampleLightmap(std::uint64_t id, float2 uv = {.5F, .5F}, bool l1 = false) -> float4 {
        const auto* set = scene.scene.GetLightmaps();
        const auto& surface = set->surfaces.at({0x73c4, id});
        const auto tex = scene.resources.Get(set->atlas);
        const auto& t = tex.Unwrap().get();
        const auto r = surface.uvScaleBias;
        const auto x = static_cast<std::uint32_t>((uv.x * r.x + r.z) * t.GetWidth());
        const auto y = static_cast<std::uint32_t>((uv.y * r.y + r.w) * (t.GetHeight() / 2) +
                                                  (l1 ? t.GetHeight() / 2 : 0));
        std::array<std::uint16_t, 4> half;
        std::memcpy(half.data(), t.GetData().data() + (y * t.GetWidth() + x) * 8, sizeof(half));
        return {duct::math::HalfBitsToFloat(half[0]), duct::math::HalfBitsToFloat(half[1]),
                duct::math::HalfBitsToFloat(half[2]), duct::math::HalfBitsToFloat(half[3])};
    }
};

TEST_F(ForwardRayLightmaps, ProbeCapturesLocalShadowAndLightmapInLinearRadiance) {
    using namespace duct;
    ASSERT_TRUE(Sky(0).IsOk());
    constexpr AssetId polished{0x73c6, 42};
    ASSERT_TRUE(scene.assets
                    .RegisterAsset(polished, "/ray/polished",
                                   resource::Traits<MaterialResource>::GetTypeHash())
                    .IsOk());
    ASSERT_TRUE(
        scene.resources
            .RegisterLoaded(
                "/ray/polished",
                MaterialResource{
                    {1, 1, 1, 1}, .5F, .12F, 0, {}, {}, MaterialAlphaMode::Opaque, .5F, true})
            .IsOk());
    const auto receiver = AddMesh(1, Quad(.7F), polished);
    ASSERT_TRUE(receiver.IsOk()) << FormatError(receiver.GetError());
    const auto lamp = scene.scene.CreateEntity().Unwrap();
    ASSERT_TRUE(scene.scene.SetTransform(lamp, {.position = {.55F, 0, .5F}}).IsOk());
    auto& light = scene.world
                      .AddComponent<scene::PointLight>(lamp, scene::PointLight{.intensity = 3,
                                                                               .range = 2,
                                                                               .enabled = false,
                                                                               .castsShadow = true})
                      .Unwrap()
                      .get();
    const auto off = ReadProbe();
    ASSERT_TRUE(off.IsOk()) << FormatError(off.GetError());
    light.enabled = true;
    const auto lit = ReadProbe();
    ASSERT_TRUE(lit.IsOk()) << FormatError(lit.GetError());
    EXPECT_EQ(off.Unwrap().clears, 0U);
    EXPECT_EQ(lit.Unwrap().clears, 1U);
    EXPECT_LE(lit.Unwrap().shadowFaces, 6U);
    // Texel (7,16) on -Z sees the receiver at x=.53125. The camera ray crosses the
    // shield plane at x=.3984375, while the lamp ray crosses at x=.540625.
    constexpr std::size_t rayTexel = 16 * 32 + 7;
    const auto energy = [&](const ProbeReadback& probe) { return probe.hdr.faces[5][rayTexel].x; };
    const auto delta = energy(lit.Unwrap()) - energy(off.Unwrap());
    ASSERT_GT(delta, .1F);
    // The lamp ray intersects x=.54 at z=.25 while the camera ray is near x=.40.
    // The shield must hide the lamp without replacing the measured receiver pixel.
    const auto blocker = AddMesh(2, Quad(.065F), black, {.54F, 0, .25F}, false);
    ASSERT_TRUE(blocker.IsOk());
    const auto shadowed = ReadProbe();
    ASSERT_TRUE(shadowed.IsOk()) << FormatError(shadowed.GetError());
    const auto shadowDelta = energy(shadowed.Unwrap()) - energy(off.Unwrap());
    std::printf("[PROBE_SHADOW] x=%zu y=%zu open=%g blocked=%g draw_faces=%u clears=%u loads=%u\n",
                rayTexel % 32, rayTexel / 32, delta, shadowDelta, shadowed.Unwrap().shadowFaces,
                shadowed.Unwrap().clears, shadowed.Unwrap().loads);
    EXPECT_LE(shadowDelta, .02F * delta);
    ASSERT_TRUE(scene.scene.DestroyEntity(blocker.Unwrap()).IsOk());

    light.baked = true;
    const auto baked = Bake();
    ASSERT_TRUE(baked.IsOk()) << FormatError(baked.GetError());
    auto atlas = scene.scene.ShareLightmaps();
    ASSERT_TRUE(atlas);
    const auto combined = ReadProbe();
    ASSERT_TRUE(combined.IsOk()) << FormatError(combined.GetError());
    light.enabled = false;
    const auto bakedOnly = ReadProbe();
    ASSERT_TRUE(bakedOnly.IsOk()) << FormatError(bakedOnly.GetError());
    ASSERT_GT(energy(bakedOnly.Unwrap()), 0.F);
    const float bakedError = std::abs(energy(combined.Unwrap()) - energy(bakedOnly.Unwrap())) /
                             energy(bakedOnly.Unwrap());
    EXPECT_LE(bakedError, .02F);
    light.enabled = true;
    scene.world.ForEachEntityWith<scene::EnvironmentComponent>(
        [](auto, auto& environment) { environment.compensationEV = 8; });
    const auto adjusted = ReadProbe();
    ASSERT_TRUE(adjusted.IsOk()) << FormatError(adjusted.GetError());
    EXPECT_EQ(adjusted.Unwrap().hdr.faces, combined.Unwrap().hdr.faces);
    ASSERT_TRUE(scene.scene.SetLightmaps(nullptr).IsOk());
    const auto restored = ReadProbe();
    ASSERT_TRUE(restored.IsOk()) << FormatError(restored.GetError());
    EXPECT_NEAR(energy(restored.Unwrap()), energy(lit.Unwrap()), .02F * delta);
    std::printf("[PROBE_SHADOW] baked_overlap_relative_error=%g realtime_restored=%g\n", bakedError,
                energy(restored.Unwrap()));

    const auto image = scene.resources.Get(atlas->atlas);
    ASSERT_TRUE(image.IsOk()) << FormatError(image.GetError());
    const auto& bakedImage = image.Unwrap().get();
    auto invalid = std::make_shared<scene::LightmapSet>(*atlas);
    auto zeroAlpha =
        std::vector<std::byte>(bakedImage.GetData().begin(), bakedImage.GetData().end());
    for (std::size_t offset = 6; offset < zeroAlpha.size() / 2; offset += 8)
        zeroAlpha[offset] = zeroAlpha[offset + 1] = std::byte{};
    auto invalidAtlas = scene.resources.RegisterLoaded(
        "/ray/uncovered-lightmap",
        resource::TextureResource{bakedImage.GetWidth(), bakedImage.GetHeight(),
                                  resource::TextureFormat::R16G16B16A16_SFloat,
                                  std::move(zeroAlpha)});
    ASSERT_TRUE(invalidAtlas.IsOk()) << FormatError(invalidAtlas.GetError());
    invalid->atlas = invalidAtlas.Unwrap();
    const auto shield = AddMesh(3, Quad(.065F), black, {.54F, 0, .25F}, false);
    ASSERT_TRUE(shield.IsOk()) << FormatError(shield.GetError());
    auto& mesh = *scene.world.TryGetComponent<scene::MeshRenderer>(receiver.Unwrap());
    auto& shieldMesh = *scene.world.TryGetComponent<scene::MeshRenderer>(shield.Unwrap());
    for (const auto mode : {"Uncovered UV1", "Static backface", "Movable"}) {
        SCOPED_TRACE(mode);
        const auto backface = std::string_view{mode} == "Static backface";
        const auto movable = std::string_view{mode} == "Movable";
        ASSERT_TRUE(
            scene.scene
                .SetTransform(receiver.Unwrap(),
                              {.rotation = backface ? math::Quat{1, 0, 0, 0} : math::Quat{}})
                .IsOk());
        mesh.mobility = movable ? scene::MeshMobility::Movable : scene::MeshMobility::Static;
        ASSERT_TRUE(scene.scene.SetLightmaps(backface || movable ? atlas : invalid).IsOk());
        shieldMesh.visible = false;
        const auto open = ReadProbe();
        ASSERT_TRUE(open.IsOk()) << FormatError(open.GetError());
        EXPECT_NEAR(energy(open.Unwrap()), energy(lit.Unwrap()), .02F * delta);
        shieldMesh.visible = true;
        const auto closed = ReadProbe();
        ASSERT_TRUE(closed.IsOk()) << FormatError(closed.GetError());
        EXPECT_LE(energy(closed.Unwrap()) - energy(off.Unwrap()), .02F * delta);
        std::printf("[PROBE_SHADOW] %s open=%g blocked=%g\n", mode, energy(open.Unwrap()),
                    energy(closed.Unwrap()));
    }
    ASSERT_TRUE(scene.scene.SetLightmaps(nullptr).IsOk());
    ASSERT_TRUE(scene.resources.Unload(invalidAtlas.Unwrap()).IsOk());
}

TEST_F(ForwardRayLightmaps, ProbeCapturesAOneSidedRectangleWithItsShadowAtlas) {
    using namespace duct;
    ASSERT_TRUE(Sky(0).IsOk());
    ASSERT_TRUE(AddMesh(1, Quad(.7F), white).IsOk());
    const auto lamp = scene.scene.CreateEntity().Unwrap();
    const scene::Transform front{.position = {.55F, 0, .5F}, .rotation = math::Quat{1, 0, 0, 0}};
    ASSERT_TRUE(scene.scene.SetTransform(lamp, front).IsOk());
    auto& light =
        scene.world
            .AddComponent<scene::RectangleLight>(lamp, scene::RectangleLight{.luminance = 18,
                                                                             .width = .12F,
                                                                             .height = .08F,
                                                                             .range = 2,
                                                                             .castsShadow = true})
            .Unwrap()
            .get();
    const auto lit = ReadProbe();
    ASSERT_TRUE(lit.IsOk()) << FormatError(lit.GetError());
    EXPECT_EQ(lit.Unwrap().clears, 1U);
    EXPECT_GT(lit.Unwrap().shadowFaces, 0U);
    EXPECT_LE(lit.Unwrap().shadowFaces, 5U);
    const auto& face = lit.Unwrap().hdr.faces[5];
    const auto brightest =
        std::ranges::max_element(face, {}, [](const auto& rgb) { return rgb.x; }) - face.begin();
    ASSERT_GT(face[brightest].x, .025F);

    auto back = front;
    back.rotation = {};
    ASSERT_TRUE(scene.scene.SetTransform(lamp, back).IsOk());
    const auto away = ReadProbe();
    ASSERT_TRUE(away.IsOk()) << FormatError(away.GetError());
    light.enabled = false;
    const auto off = ReadProbe();
    ASSERT_TRUE(off.IsOk()) << FormatError(off.GetError());
    EXPECT_FLOAT_EQ(away.Unwrap().hdr.faces[5][brightest].x,
                    off.Unwrap().hdr.faces[5][brightest].x);
}

TEST_F(ForwardRayLightmaps, ProbeAtlasBatchesLoadAndRetireAtAllCancellationBoundaries) {
    using namespace duct;
    ASSERT_TRUE(Sky(0).IsOk());
    ASSERT_TRUE(AddMesh(1, Box({-2, -2, -2}, {2, 2, 2}), black, {}, false).IsOk());
    const auto probe = scene.scene.CreateEntity().Unwrap();
    ASSERT_TRUE(scene.world.AddComponent<scene::ReflectionProbe>(probe).IsOk());
    const auto lamp = scene.scene.CreateEntity().Unwrap();
    ASSERT_TRUE(scene.world
                    .AddComponent<scene::PointLight>(
                        lamp, scene::PointLight{.intensity = 2, .castsShadow = true})
                    .IsOk());
    auto& gpu = *setup.context.gpuRuntime;
    const auto settle = [&] {
        for (int slot = 0; slot < 2; ++slot) {
            const auto frame = Draw();
            ASSERT_TRUE(frame.IsOk()) << FormatError(frame.GetError());
        }
        gpu.CollectRetired();
    };
    ASSERT_NO_FATAL_FAILURE(settle());
    const auto refs = scene.resources.GetHeldRefCountTotal();
    std::optional<gpu_runtime::LedgerSnapshot> warmed;
    const auto run = [&](int cancelAt) {
        SCOPED_TRACE(cancelAt);
        auto frozen =
            editor::FrozenLightingScene::Freeze(scene.scene, scene.assets, scene.resources);
        ASSERT_TRUE(frozen.IsOk()) << FormatError(frozen.GetError());
        unsigned faces = 0, draws = 0, clears = 0, loads = 0;
        std::shared_ptr<render::ReflectionShadowCapture> group;
        const std::array probePositions{float3{0, 0, 1}, float3{0, .125F, 1}};
        auto created = render_runtime::HdrCubeCapture::Create(
            gpu, *scene.runtime, frozen.Unwrap()->RenderWorld(),
            std::span{probePositions}.first(cancelAt < 0 ? 2 : 1), 16, {"retire-probe-atlas"}, .05F,
            20,
            {.gpuFace =
                 [&](auto&, auto, auto, auto, auto, auto) {
                     ++faces;
                     return Result<void>::Ok();
                 },
             .strictLocalShadowBudget = true});
        ASSERT_TRUE(created.IsOk()) << FormatError(created.GetError());
        auto capture = std::move(created).Unwrap();
        rhi::TextureHandle atlas;
        for (unsigned frame = 0; frame < 24 && !capture->IsComplete(); ++frame) {
            auto next = capture->NextViews();
            ASSERT_TRUE(next.IsOk());
            if (!next.Unwrap().empty())
                group = next.Unwrap().front().request.reflectionShadows;
            ASSERT_TRUE(group);
            if (group->probeIndex == 1)
                EXPECT_GE(capture->CompletedCubeCount(), 1U);
            auto rendered = RenderAndReadViewport(
                *setup.context.platform, Device(), setup.context.primaryPresentationTarget,
                *scene.runtime, *scene.lifecycle, camera, {}, Views(), capture.get(), {}, nullptr,
                {}, [&](frame_graph::Graph& graph) -> Result<void> {
                    if (group->atlas.IsValid()) {
                        if (atlas.IsValid())
                            EXPECT_EQ(atlas, group->atlas);
                        atlas = group->atlas;
                    }
                    if (group->recording)
                        draws += group->recording->faces;
                    for (const auto& pass : graph.GetBuilder().GetDeclarations()) {
                        if (!pass.name.starts_with("reflection_shadow_prep/"))
                            continue;
                        for (const auto& use : pass.uses) {
                            clears += use.loadOp == rhi::LoadOp::Clear ? 1U : 0U;
                            loads += use.loadOp == rhi::LoadOp::Load ? 1U : 0U;
                        }
                    }
                    if (cancelAt == 0) {
                        EXPECT_TRUE(atlas.IsValid());
                        capture->Cancel();
                        return Result<void>::Err(ErrorCode::OperationCancelled,
                                                 "Cancel before atlas submission",
                                                 ErrorSubsystem::Rendering);
                    }
                    return Result<void>::Ok();
                });
            if (cancelAt == 0) {
                ASSERT_TRUE(rendered.IsErr());
                EXPECT_EQ(rendered.GetError().Code(), ErrorCode::OperationCancelled);
                EXPECT_EQ(group->submittedFaces, 0U);
                break;
            }
            ASSERT_TRUE(rendered.IsOk()) << FormatError(rendered.GetError());
            if ((cancelAt == 1 && clears != 0) || (cancelAt == 2 && faces == 3)) {
                capture->Cancel();
                break;
            }
            ASSERT_TRUE(capture->Poll().IsOk());
        }
        if (cancelAt < 0) {
            EXPECT_TRUE(capture->IsComplete());
            EXPECT_EQ(faces, 12U);
            EXPECT_EQ(draws, 12U);
            EXPECT_EQ(clears, 2U);
            EXPECT_GE(loads, 2U);
        } else {
            EXPECT_FALSE(capture->IsComplete());
            EXPECT_EQ(faces, cancelAt == 2 ? 3U : 0U);
        }
        ASSERT_TRUE(capture->Poll().IsOk());
        EXPECT_TRUE(capture->IsRetired());
        ASSERT_TRUE(capture->Shutdown().IsOk());
        gpu.CollectRetired();
        ASSERT_TRUE(atlas.IsValid());
        EXPECT_TRUE(Device().GetTextureInfo(atlas).IsErr());
        frozen.Unwrap().reset();
        EXPECT_EQ(scene.resources.GetHeldRefCountTotal(), refs);
        ASSERT_NO_FATAL_FAILURE(settle());
        const auto ledger = gpu.CaptureLedgerSnapshot();
        if (warmed) {
            EXPECT_EQ(ledger.committedRhiResourceMirrorCount,
                      warmed->committedRhiResourceMirrorCount);
            EXPECT_EQ(ledger.committedRhiMirrorBytes, warmed->committedRhiMirrorBytes);
            EXPECT_EQ(ledger.runtimeAllocationLiveCount, warmed->runtimeAllocationLiveCount);
            EXPECT_EQ(ledger.runtimeAllocationRetiringCount,
                      warmed->runtimeAllocationRetiringCount);
            EXPECT_EQ(ledger.descriptorLiveCount, warmed->descriptorLiveCount);
            EXPECT_EQ(ledger.descriptorRetiredCount, warmed->descriptorRetiredCount);
        } else {
            warmed = ledger;
        }
        std::printf("[PROBE_ATLAS] cancel=%d faces=%u draws=%u clear=%u load=%u\n", cancelAt, faces,
                    draws, clears, loads);
    };
    for (const auto cancellation : {-1, 0, 1, 2})
        ASSERT_NO_FATAL_FAILURE(run(cancellation));
}

TEST_F(ForwardRayLightmaps, DocumentMeshArtifactBindsAtBakeAndBlocksRealtimeLightThroughWall) {
    using namespace duct;
    ASSERT_TRUE(Sky(0).IsOk());
    auto receiver = AddMesh(1, Quad(.16F), white, {-.45F, 0, 0});
    ASSERT_TRUE(receiver.IsOk());
    ASSERT_TRUE(AddMesh(2, Quad(.16F), white, {.45F, 0, 0}).IsOk());
    ASSERT_TRUE(AddMesh(3, Box({-.34F, -.6F, .2495F}, {-.12F, .6F, .2505F}), black).IsOk());
    const auto lamp = scene.scene.CreateEntity().Unwrap();
    ASSERT_TRUE(scene.scene.SetTransform(lamp, {.position = {0, 0, .5F}}).IsOk());
    ASSERT_TRUE(
        scene.world
            .AddComponent<scene::PointLight>(
                lamp,
                scene::PointLight{.color = {1, 0, 0}, .intensity = 1, .range = 2, .baked = true})
            .IsOk());
    const auto& ref = scene.world.TryGetComponent<scene::MeshRenderer>(receiver.Unwrap())->meshRef;
    const auto resolve = [&] {
        return scene_renderer::FindLoadedSceneMesh(ref, scene.assets, scene.resources, true);
    };
    ASSERT_TRUE(resolve().IsOk());
    EXPECT_TRUE(resolve().Unwrap().artifact.IsNull());
    const auto before = Draw();
    ASSERT_TRUE(before.IsOk()) << FormatError(before.GetError());
    const auto beforeDark = ReadPixel(before.Unwrap(), 35, 64).r;
    ASSERT_GT(beforeDark, 20);

    ASSERT_TRUE(bake->Observe(editorRequest, false, projectAssets).IsOk());
    bake->BakeLightmapsOnly();
    bool progressed = false;
    auto percent = 0;
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(30);
    while (bake->HasWork() && std::chrono::steady_clock::now() < deadline) {
        ASSERT_TRUE(bake->Observe(editorRequest, false, projectAssets).IsOk())
            << bake->Status().diagnostic;
        const auto text = bake->StatusText();
        if (text.starts_with("Lightmaps ") && text.ends_with('%')) {
            const auto current = std::stoi(text.substr(10));
            EXPECT_GE(current, percent);
            percent = current;
            progressed |= current > 0;
        }
        ASSERT_TRUE(Draw().IsOk());
    }
    ASSERT_FALSE(bake->HasWork());
    EXPECT_TRUE(progressed);
    const auto* lightmaps = scene.scene.GetLightmaps();
    ASSERT_NE(lightmaps, nullptr);
    ASSERT_TRUE(resolve().IsOk());
    EXPECT_EQ(resolve().Unwrap().artifact,
              scene.assets.GetRegisteredArtifact(ref.assetId).Unwrap());

    scene_renderer::SceneRenderer renderer(scene.world, scene.resources, scene.assets);
    ASSERT_TRUE(renderer.OnUpdate({.hasActiveCamera = true}, {}, nullptr, false, lightmaps).IsOk());
    const auto extracted = renderer.GetRenderItemBatch().GetItems();
    const auto item = std::ranges::find(extracted, *scene.scene.GetSceneId(receiver.Unwrap()),
                                        &scene_renderer::RenderItem::sourceSceneEntity);
    ASSERT_NE(item, extracted.end());
    ASSERT_TRUE(item->lightmapUvScaleBias);
    EXPECT_GT(item->lightmapUvScaleBias->x, 0.0F);

    const auto after = Draw();
    ASSERT_TRUE(after.IsOk()) << FormatError(after.GetError());
    const auto dark = ReadPixel(after.Unwrap(), 35, 64);
    const auto lit = ReadPixel(after.Unwrap(), 93, 64);
    std::printf(
        "[LIGHTMAP_DOCUMENT] uv_scale=%.6f realtime_dark=%u baked_dark=(%u,%u,%u) lit_r=%u\n",
        item->lightmapUvScaleBias->x, unsigned(beforeDark), unsigned(dark.r), unsigned(dark.g),
        unsigned(dark.b), unsigned(lit.r));
    EXPECT_EQ(dark.r, 0);
    EXPECT_EQ(dark.g, 0);
    EXPECT_EQ(dark.b, 0);
    EXPECT_GT(lit.r, 20);

    const auto oldAtlas = lightmaps->atlas;
    const auto meshHandle = resolve().Unwrap().handle;
    bake->BakeLightmapsOnly();
    ASSERT_TRUE(bake->Observe(editorRequest, false, projectAssets).IsOk());
    ASSERT_TRUE(bake->HasWork());
    ASSERT_EQ(scene.scene.GetLightmaps(), lightmaps);

    std::size_t refsWithPlay = 0;
    {
        ecs::World playWorld;
        scene::World playScene(playWorld);
        scene::ComputeWorldTransforms playTransforms(playWorld);
        const auto cloned = scene.scene.CloneTo(playScene);
        ASSERT_TRUE(cloned.IsOk()) << FormatError(cloned.GetError());
        ASSERT_EQ(playScene.GetLightmaps(), lightmaps);

        const auto attached =
            scene.runtime->AttachWorld({.world = &playWorld,
                                        .sceneWorld = &playScene,
                                        .computeWorldTransforms = &playTransforms});
        ASSERT_TRUE(attached.IsOk()) << FormatError(attached.GetError());
        const auto play = [&]() -> Result<ViewportReadback> {
            const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(30);
            while (bake->HasWork() && std::chrono::steady_clock::now() < deadline) {
                DUCT_TRY_ASSIGN([[maybe_unused]] const auto viewport, Draw());
                DUCT_TRY(bake->Observe(editorRequest, false, projectAssets));
            }
            return RenderAndReadViewport(
                *setup.context.platform, Device(), setup.context.primaryPresentationTarget,
                *scene.runtime, *scene.lifecycle, camera, {},
                {{.outputId = {"lightmap.play"},
                  .world = render_runtime::ViewAttachedWorld{attached.Unwrap()},
                  .camera = render_runtime::ViewExternalCamera{camera},
                  .extent = {kCaptureWidth, kCaptureHeight}}});
        }();
        ASSERT_TRUE(scene.runtime->DetachWorld(attached.Unwrap()).IsOk());
        ASSERT_FALSE(bake->HasWork()) << bake->Status().diagnostic;
        ASSERT_NE(scene.scene.GetLightmaps(), nullptr);
        const auto newAtlas = scene.scene.GetLightmaps()->atlas;
        ASSERT_NE(newAtlas, oldAtlas);
        EXPECT_TRUE(scene.resources.IsValid(newAtlas));
        ASSERT_EQ(playScene.GetLightmaps()->atlas, oldAtlas);
        EXPECT_TRUE(scene.resources.IsValid(oldAtlas));
        EXPECT_TRUE(scene.resources.IsValid(meshHandle));
        EXPECT_TRUE(play.IsOk()) << FormatError(play.GetError());
        if (play.IsOk()) {
            const auto playDark = ReadPixel(play.Unwrap(), 35, 64);
            const auto playLit = ReadPixel(play.Unwrap(), 93, 64);
            std::printf("[LIGHTMAP_PLAY] dark=(%u,%u,%u) lit_r=%u\n", unsigned(playDark.r),
                        unsigned(playDark.g), unsigned(playDark.b), unsigned(playLit.r));
            EXPECT_EQ(playDark.r, dark.r);
            EXPECT_EQ(playDark.g, dark.g);
            EXPECT_EQ(playDark.b, dark.b);
            EXPECT_NEAR(playLit.r, lit.r, 1);
        }
        refsWithPlay = scene.resources.GetHeldRefCountTotal();
    }
    // Count after detaching so the only change is destruction of Play's baked snapshot.
    const auto refsAfterPlay = scene.resources.GetHeldRefCountTotal();
    EXPECT_EQ(refsWithPlay, refsAfterPlay + 4); // The old atlas and three unique receiver meshes.
    EXPECT_FALSE(scene.resources.IsValid(oldAtlas));
    EXPECT_TRUE(scene.resources.IsValid(scene.scene.GetLightmaps()->atlas));
    EXPECT_TRUE(scene.resources.IsValid(meshHandle));
    std::printf("[LIGHTMAP_PLAY_STOP] refs_before=%zu refs_after=%zu old_atlas_loaded=%d\n",
                refsWithPlay, refsAfterPlay, int(scene.resources.IsValid(oldAtlas)));

    ASSERT_TRUE(bake->Clear().IsOk());
    ASSERT_TRUE(resolve().IsOk());
    EXPECT_TRUE(resolve().Unwrap().artifact.IsNull());
}

TEST_F(ForwardRayLightmaps, PublishedLightmapSurvivesReopenClearUndoAndStandaloneStartup) {
    using namespace duct;
    ASSERT_TRUE(Sky(0).IsOk());
    ASSERT_TRUE(AddMesh(1, Quad(.16F), white, {-.45F, 0, 0}).IsOk());
    ASSERT_TRUE(AddMesh(2, Quad(.16F), white, {.45F, 0, 0}).IsOk());
    ASSERT_TRUE(AddMesh(3, Box({-.34F, -.6F, .2495F}, {-.12F, .6F, .2505F}), black).IsOk());
    const auto lamp = scene.scene.CreateEntity().Unwrap();
    ASSERT_TRUE(scene.scene.SetTransform(lamp, {.position = {0, 0, .5F}}).IsOk());
    ASSERT_TRUE(
        scene.world
            .AddComponent<scene::PointLight>(
                lamp,
                scene::PointLight{.color = {1, 0, 0}, .intensity = 1, .range = 2, .baked = true})
            .IsOk());
    const auto lampId = *scene.scene.GetSceneId(lamp);
    const auto startupCamera = scene.scene.CreateEntity().Unwrap();
    ASSERT_TRUE(scene.scene.SetTransform(startupCamera, {.position = {0, 0, 2}}).IsOk());
    const auto cameraId = *scene.scene.GetSceneId(startupCamera);
    const auto bakeCamera = camera;
    ASSERT_NO_FATAL_FAILURE(UseProjectSource());
    camera = bakeCamera;
    editorRequest.quality.lightmapPairs = 8;
    const auto sourceId = *document->Source().sourceAssetId;
    const auto catalog = projectAssets.Snapshot();
    const config::Project project{.id = catalog->projectId,
                                  .projectRoot = catalog->catalog.projectRoot,
                                  .contentRoot = catalog->catalog.contentRoot,
                                  .defaultScene = "Room.ductscene"};
    resourceProject.project = project;

    // Both products use the project artifact locator. No fixture holds an exact mesh lease.
    resource::AssetManifest manifest;
    const auto stage = [&]<typename T>(core::AssetId asset, core::ArtifactId artifact,
                                       std::string name, resource::AssetKindId kind,
                                       std::span<const std::byte> bytes) {
        const std::string relative = ".duct/artifacts/test-room/" + name;
        ASSERT_TRUE(io::WriteBinaryFileAtomic(project.projectRoot / relative, bytes).IsOk());
        ASSERT_TRUE(scene.assets.Unregister(asset).IsOk());
        ASSERT_TRUE(
            scene.assets
                .RegisterAsset(asset,
                               "/project-assets/" + core::FormatGuid(project.id) + "/" + relative,
                               resource::Traits<T>::GetTypeHash(), artifact)
                .IsOk());
        manifest.assets.push_back({asset, artifact, std::string(resource::Traits<T>::GetTypeName()),
                                   relative, kind,
                                   static_cast<std::uint32_t>(manifest.assets.size())});
    };
    ASSERT_TRUE(
        std::filesystem::create_directories(project.projectRoot / ".duct/artifacts/test-room"));
    for (const auto index : {1U, 2U, 3U}) {
        const auto name = std::to_string(index) + ".ductmesh";
        const auto bytes = editor::ReadBinaryFile(fixtures->Subpath(name));
        ASSERT_TRUE(bytes.IsOk());
        ASSERT_NO_FATAL_FAILURE(
            stage.operator()<MeshResource>({0x73c2, index}, {0x73c3, index}, name,
                                           resource::asset_kind_ids::kMesh, bytes.Unwrap()));
    }
    for (const auto [asset, name] :
         {std::pair{white, "white.ductmat"}, std::pair{black, "black.ductmat"}}) {
        const auto handle =
            scene.resources.FindLoaded<MaterialResource>(scene.assets.GetPath(asset).Unwrap())
                .Unwrap();
        const auto bytes =
            resource::WriteMaterialToBytes(scene.resources.Get(handle).Unwrap().get());
        ASSERT_TRUE(bytes.IsOk()) << FormatError(bytes.GetError());
        ASSERT_NO_FATAL_FAILURE(stage.operator()<MaterialResource>(
            asset, {asset.hi + 10, asset.lo}, name, resource::asset_kind_ids::kMaterial,
            bytes.Unwrap()));
    }
    const auto sky = scene.resources.FindLoaded<resource::EnvironmentResource>("/ray/sky").Unwrap();
    const auto skyBytes =
        resource::WriteEnvironmentToBytes(scene.resources.Get(sky).Unwrap().get());
    ASSERT_TRUE(skyBytes.IsOk()) << FormatError(skyBytes.GetError());
    ASSERT_NO_FATAL_FAILURE(stage.operator()<resource::EnvironmentResource>(
        {0x73c5, 1}, {0x73cf, 1}, "sky.ductenv", resource::asset_kind_ids::kEnvironmentMap,
        skyBytes.Unwrap()));
    documentResources.AcquireSceneResources(scene.scene);
    const auto initialSave = document->Save();
    ASSERT_TRUE(initialSave.IsOk()) << FormatError(initialSave.GetError());
    ASSERT_NO_FATAL_FAILURE(SettleAssets());
    ASSERT_FALSE(document->IsDirty());
    const auto initialScene = editor::ReadBinaryFile(document->Source().absolutePath);
    ASSERT_TRUE(initialScene.IsOk());
    const auto before = Draw();
    ASSERT_TRUE(before.IsOk()) << FormatError(before.GetError());
    ASSERT_GT(ReadPixel(before.Unwrap(), 35, 64).r, 20);

    ASSERT_TRUE(bake->Observe(editorRequest, false, projectAssets).IsOk());
    const auto began = std::chrono::steady_clock::now();
    bake->BakeLightmapsOnly();
    bool shownBeforePublication = false;
    while (bake->HasWork() && std::chrono::steady_clock::now() - began < std::chrono::seconds(40)) {
        ASSERT_TRUE(projectAssets.Poll().IsOk()) << projectAssets.Diagnostic();
        ASSERT_TRUE(bake->Observe(editorRequest, false, projectAssets).IsOk());
        ASSERT_NE(bake->Status().phase, editor::LightingBakePhase::Failed)
            << bake->Status().diagnostic;
        shownBeforePublication |=
            scene.scene.GetLightmaps() && scene.scene.GetBakedLightmapAssetId().IsNull();
        ASSERT_TRUE(Draw().IsOk()) << bake->Status().diagnostic;
    }
    ASSERT_FALSE(bake->HasWork()) << bake->Status().diagnostic;
    ASSERT_TRUE(shownBeforePublication);
    const auto id = scene.scene.GetBakedLightmapAssetId();
    ASSERT_FALSE(id.IsNull()) << bake->Status().diagnostic;
    ASSERT_TRUE(document->IsDirty());
    const auto recipes = projectAssets.ReadLightingBakeTargets(sourceId, std::array{id});
    ASSERT_TRUE(recipes.IsOk()) << FormatError(recipes.GetError());
    const auto recipe =
        std::ranges::find(recipes.Unwrap(), id, &asset_database::LightingBakeTarget::assetId);
    ASSERT_NE(recipe, recipes.Unwrap().end());
    EXPECT_EQ(recipe->kind, resource::asset_kind_ids::kSurfaceLightmap);
    EXPECT_FALSE(recipe->inputRevision.empty());
    const auto outputPath = scene.assets.GetPath(id);
    ASSERT_TRUE(outputPath.IsOk());
    const auto output = scene.vfs.Resolve(outputPath.Unwrap());
    ASSERT_TRUE(output.IsOk()) << FormatError(output.GetError());
    ASSERT_TRUE(std::filesystem::exists(output.Unwrap()));
    const auto outputArtifact = scene.assets.GetRegisteredArtifact(id).Unwrap();
    const auto unchangedScene = editor::ReadBinaryFile(document->Source().absolutePath);
    ASSERT_TRUE(unchangedScene.IsOk());
    EXPECT_EQ(unchangedScene.Unwrap(), initialScene.Unwrap());
    const auto save = document->Save();
    ASSERT_TRUE(save.IsOk()) << FormatError(save.GetError());
    ASSERT_NO_FATAL_FAILURE(SettleAssets());

    const auto scenePath = project.contentRoot / project.defaultScene;
    const auto saved = editor::ReadBinaryFile(scenePath);
    ASSERT_TRUE(saved.IsOk());
    ASSERT_GE(saved.Unwrap().size(), 28U);
    EXPECT_EQ(saved.Unwrap()[4], std::byte{7});

    ASSERT_TRUE(bake->Shutdown().IsOk());
    const auto registered = resourceDocuments.Register(std::move(document));
    ASSERT_TRUE(registered.IsOk()) << FormatError(registered.GetError());
    resourceDocuments.SetActiveDocument(registered.Unwrap());
    resourceEdits.SetActiveDocument(resourceDocuments.GetActiveDocument());
    editor::SceneDocumentController controller({
        .documents = &resourceDocuments,
        .sceneWorld = &scene.scene,
        .serializer = &serializer,
        .commandStack = &commands,
        .sceneEdit = &resourceEdits,
        .binding = &resourceBinding,
        .projectSession = &resourceProject,
        .projectAssets = &projectAssets,
    });
    const auto reopen = [&] {
        const auto opened =
            controller.OpenScene(scenePath, editor::OpenSceneDirtyPolicy::ReplaceDirty);
        ASSERT_TRUE(opened.IsOk()) << FormatError(opened.GetError());
        editorRequest.document =
            static_cast<editor::SceneDocument*>(resourceDocuments.GetActiveDocument());
        ++generation;
        documentResources.AcquireSceneResources(scene.scene);
        ASSERT_TRUE(bake->Observe(editorRequest, false, projectAssets).IsOk())
            << bake->Status().diagnostic;
    };
    ASSERT_NO_FATAL_FAILURE(reopen());
    ASSERT_EQ(scene.scene.GetBakedLightmapAssetId(), id);
    ASSERT_NE(scene.scene.GetLightmaps(), nullptr);
    EXPECT_FALSE(editorRequest.document->IsDirty());
    const auto assertBaked = [&](const Result<ViewportReadback>& rendered, const char* phase) {
        ASSERT_TRUE(rendered.IsOk()) << FormatError(rendered.GetError());
        const auto dark = ReadPixel(rendered.Unwrap(), 35, 64);
        const auto lit = ReadPixel(rendered.Unwrap(), 93, 64);
        std::printf("[DLM0_GPU] phase=%s dark=(%u,%u,%u) lit=(%u,%u,%u)\n", phase, unsigned(dark.r),
                    unsigned(dark.g), unsigned(dark.b), unsigned(lit.r), unsigned(lit.g),
                    unsigned(lit.b));
        EXPECT_EQ(dark.r, 0);
        EXPECT_EQ(dark.g, 0);
        EXPECT_EQ(dark.b, 0);
        EXPECT_GT(lit.r, 20);
    };
    ASSERT_NO_FATAL_FAILURE(assertBaked(Draw(), "reopen"));
    bake->Bake();
    ASSERT_TRUE(bake->Observe(editorRequest, false, projectAssets).IsOk());
    EXPECT_FALSE(bake->HasWork());
    EXPECT_FALSE(bake->BakeStartedNs());
    EXPECT_EQ(bake->StatusText(), "Up to date.");
    EXPECT_FALSE(projectAssets.IsScanning());
    std::printf("[DLM0_GPU] reopen_lightmap_submissions=0 status=%s\n", bake->StatusText().c_str());

    ASSERT_TRUE(bake->Clear().IsOk());
    EXPECT_TRUE(scene.scene.GetBakedLightmapAssetId().IsNull());
    EXPECT_EQ(scene.scene.GetLightmaps(), nullptr);
    const auto cleared = Draw();
    ASSERT_TRUE(cleared.IsOk()) << FormatError(cleared.GetError());
    const auto clearedDark = ReadPixel(cleared.Unwrap(), 35, 64);
    std::printf("[DLM0_GPU] phase=clear dark=(%u,%u,%u)\n", unsigned(clearedDark.r),
                unsigned(clearedDark.g), unsigned(clearedDark.b));
    EXPECT_GT(clearedDark.r, 20);
    ASSERT_TRUE(commands.Undo(editorRequest.document->CommandContext()).IsOk());
    ASSERT_TRUE(bake->Observe(editorRequest, false, projectAssets).IsOk());
    EXPECT_EQ(scene.scene.GetBakedLightmapAssetId(), id);
    ASSERT_NO_FATAL_FAILURE(assertBaked(Draw(), "undo"));
    ASSERT_TRUE(commands.Redo(editorRequest.document->CommandContext()).IsOk());
    EXPECT_TRUE(scene.scene.GetBakedLightmapAssetId().IsNull());
    EXPECT_EQ(scene.scene.GetLightmaps(), nullptr);
    ASSERT_TRUE(commands.Undo(editorRequest.document->CommandContext()).IsOk());
    ASSERT_NE(scene.scene.GetLightmaps(), nullptr);

    const auto runtimePayload = project.contentRoot / "lightmap.ductlightmap";
    ASSERT_TRUE(std::filesystem::copy_file(output.Unwrap(), runtimePayload));
    manifest.assets.push_back(
        {id, outputArtifact,
         std::string(resource::Traits<resource::LightmapResource>::GetTypeName()),
         "lightmap.ductlightmap", resource::asset_kind_ids::kSurfaceLightmap,
         static_cast<std::uint32_t>(manifest.assets.size())});
    const auto manifestBytes = asset_manifest_io::WriteManifestToJson(manifest);
    ASSERT_TRUE(manifestBytes.IsOk()) << FormatError(manifestBytes.GetError());
    ASSERT_TRUE(io::WriteBinaryFileAtomic(project.contentRoot / "runtime.ductmanifest",
                                          manifestBytes.Unwrap())
                    .IsOk());
    const auto standalone = [&](bool fresh, const char* phase) {
        tests::rendering::ForwardGpuScene runtime;
        ASSERT_TRUE(runtime.vfs.Mount({"/project", project.contentRoot}).IsOk());
        ASSERT_TRUE(runtime.vfs.Mount({"/engine", DUCT_ENGINE_RESOURCE_DIR}).IsOk());
        ASSERT_TRUE(runtime.assets
                        .RegisterAsset(scene_renderer::kBrdfLutAssetId,
                                       scene_renderer::kBrdfLutVfsPath,
                                       resource::Traits<resource::TextureResource>::GetTypeHash())
                        .IsOk());
        scene::ComputeWorldTransforms transforms(runtime.world);
        camera::CameraSystem cameras(runtime.world);
        runtime.world.SetSingleton<scene::Viewport>(1.F);
        app::EngineContext engine{.vfs = &runtime.vfs,
                                  .assetRegistry = &runtime.assets,
                                  .resourceRegistry = &runtime.resources,
                                  .project = &project,
                                  .world = &runtime.world,
                                  .sceneWorld = &runtime.scene,
                                  .computeWorldTransforms = &transforms,
                                  .cameraSystem = &cameras};
        config::EngineConfig config;
        config.runtime = {.startupCamera = cameraId,
                          .assetManifest = "runtime.ductmanifest",
                          .fovYDegrees = 53.1301F,
                          .nearPlane = .05F,
                          .farPlane = 10};
        const auto prepared = duct::runtime::PrepareProjectScene(engine, config);
        ASSERT_TRUE(prepared.IsOk()) << FormatError(prepared.GetError());
        EXPECT_EQ(runtime.scene.GetBakedLightmapAssetId(), id);
        if (fresh) {
            ASSERT_NE(runtime.scene.GetLightmaps(), nullptr);
            EXPECT_EQ(runtime.scene.GetLightmaps()->artifactId, outputArtifact);
        } else {
            EXPECT_EQ(runtime.scene.GetLightmaps(), nullptr);
        }
        render_runtime::CreateOptions options;
        options.output = render_runtime::ViewportOutput::ViewportTexture;
        options.environmentPolicy = render_runtime::EnvironmentPolicy::AllowNoEnvironment;
        ASSERT_TRUE(
            runtime.Start(setup.context, DUCT_SHADER_DIR, options, kRenderOwner, &cameras).IsOk());
        const auto drawn = RenderAndReadViewport(*setup.context.platform, Device(),
                                                 setup.context.primaryPresentationTarget,
                                                 *runtime.runtime, *runtime.lifecycle, camera, {},
                                                 {{.outputId = {"runtime.lightmap"},
                                                   .camera = render_runtime::ViewEcsCamera{},
                                                   .extent = {kCaptureWidth, kCaptureHeight}}});
        if (fresh) {
            ASSERT_NO_FATAL_FAILURE(assertBaked(drawn, phase));
        } else {
            ASSERT_TRUE(drawn.IsOk()) << FormatError(drawn.GetError());
            const auto dark = ReadPixel(drawn.Unwrap(), 35, 64);
            std::printf("[DLM0_GPU] phase=%s realtime_r=%u\n", phase, unsigned(dark.r));
            EXPECT_GT(dark.r, 20);
        }
        ASSERT_TRUE(runtime.Shutdown().IsOk());
        ASSERT_TRUE(runtime.scene.SetLightmaps(nullptr).IsOk());
        runtime.world = ecs::World{};
        EXPECT_EQ(runtime.resources.GetHeldRefCountTotal(), 0U);
        EXPECT_EQ(runtime.resources.GetLoadedCount(), 0U);
    };

    const auto saveCurrent = [&] {
        const auto output = editorRequest.document->Save();
        ASSERT_TRUE(output.IsOk()) << FormatError(output.GetError());
        ASSERT_NO_FATAL_FAILURE(SettleAssets());
    };
    const auto expectEdited = [&](const char* phase) {
        ASSERT_TRUE(bake->Observe(editorRequest, false, projectAssets).IsOk());
        ASSERT_NE(scene.scene.GetLightmaps(), nullptr);
        EXPECT_EQ(scene.scene.GetLightmaps()->artifactId, outputArtifact);
        EXPECT_TRUE(bake->LightmapsNeedRebake());
        ASSERT_NO_FATAL_FAILURE(saveCurrent());
        ASSERT_NO_FATAL_FAILURE(standalone(false, phase));
    };

    const core::SceneEntityId receiverId{0x73c4, 2};
    const scene::Transform receiverBefore{.position = {.45F, 0, 0}};
    auto receiverAfter = receiverBefore;
    receiverAfter.position.y += .1F;
    auto& commandContext = editorRequest.document->CommandContext();
    ASSERT_TRUE(commands
                    .Execute(std::make_unique<editor_documents::SetTransformCommand>(
                                 receiverId, receiverBefore, receiverAfter),
                             commandContext)
                    .IsOk());
    ASSERT_NO_FATAL_FAILURE(expectEdited("runtime-moved"));
    ASSERT_TRUE(commands.Undo(commandContext).IsOk());
    ASSERT_TRUE(bake->Observe(editorRequest, false, projectAssets).IsOk());
    ASSERT_NE(scene.scene.GetLightmaps(), nullptr);
    EXPECT_FALSE(bake->LightmapsNeedRebake());
    ASSERT_NO_FATAL_FAILURE(saveCurrent());
    ASSERT_NO_FATAL_FAILURE(standalone(true, "runtime-transform-undo"));

    auto& editedLamp =
        *scene.world.TryGetComponent<scene::PointLight>(*scene.scene.FindBySceneId(lampId));
    editedLamp.intensity *= 2;
    ASSERT_NO_FATAL_FAILURE(expectEdited("runtime-light-edited"));
    ASSERT_NO_FATAL_FAILURE(reopen());
    EXPECT_EQ(scene.scene.GetBakedLightmapAssetId(), id);
    ASSERT_NE(scene.scene.GetLightmaps(), nullptr);
    EXPECT_EQ(scene.scene.GetLightmaps()->artifactId, outputArtifact);
    EXPECT_TRUE(bake->LightmapsNeedRebake());
    ASSERT_NO_FATAL_FAILURE(assertBaked(Draw(), "reopen-stale-preview"));

    ASSERT_TRUE(io::WriteBinaryFileAtomic(scenePath, saved.Unwrap()).IsOk());
    ASSERT_NO_FATAL_FAILURE(reopen());
    auto& receiver =
        *scene.world.TryGetComponent<scene::MeshRenderer>(*scene.scene.FindBySceneId(receiverId));
    receiver.materials[0] = {.assetId = black};
    ASSERT_NO_FATAL_FAILURE(expectEdited("runtime-material-edited"));
    ASSERT_TRUE(io::WriteBinaryFileAtomic(scenePath, saved.Unwrap()).IsOk());

    ASSERT_TRUE(std::filesystem::remove(output.Unwrap()));
    const auto warningCursor = log::SnapshotRecentEntries().nextSequence;
    ASSERT_NO_FATAL_FAILURE(reopen());
    EXPECT_EQ(scene.scene.GetBakedLightmapAssetId(), id);
    EXPECT_EQ(scene.scene.GetLightmaps(), nullptr);
    EXPECT_TRUE(bake->LightmapsNeedRebake());
    ASSERT_TRUE(bake->Shutdown().IsOk());
    ASSERT_TRUE(scene.Shutdown().IsOk());
    ASSERT_NO_FATAL_FAILURE(standalone(true, "runtime-clean"));
    Device().WaitIdle();
    setup.context.gpuRuntime->CollectRetired();
    const auto ledger = setup.context.gpuRuntime->CaptureLedgerSnapshot();
    std::printf("[DLM0_GPU] exit_allocations=%u retiring=%u descriptors=%u/%u readbacks=%u\n",
                ledger.runtimeAllocationLiveCount, ledger.runtimeAllocationRetiringCount,
                ledger.descriptorLiveCount, ledger.descriptorRetiredCount,
                ledger.readbackTicketCount);
    EXPECT_EQ(ledger.runtimeAllocationLiveCount, 0U);
    EXPECT_EQ(ledger.runtimeAllocationRetiringCount, 0U);
    EXPECT_EQ(ledger.descriptorLiveCount, 0U);
    EXPECT_EQ(ledger.descriptorRetiredCount, 0U);
    EXPECT_EQ(ledger.readbackTicketCount, 0U);
    ASSERT_TRUE(std::filesystem::remove(runtimePayload));
    ASSERT_NO_FATAL_FAILURE(standalone(false, "runtime-missing"));
    const auto warnings = log::ReadRecentDelta(warningCursor - 1);
    for (const auto category : {"EditorDocumentController", "RuntimeProjectScene"}) {
        EXPECT_TRUE(std::ranges::any_of(warnings.entries, [&](const auto& event) {
            return event.entry.level == log::Level::Warn && event.entry.category == category &&
                   event.entry.message.find("Surface lightmap") != std::string::npos;
        })) << category;
    }
}

TEST_F(ForwardRayLightmaps, StandaloneConstantSkyPublishesAndRendersShelfReceivers) {
    using namespace duct;
    editorRequest.quality.lightmapPairs = editor::LightingBakeQuality{}.lightmapPairs;
    ASSERT_TRUE(Sky(.5F).IsOk());
    ASSERT_TRUE(AddMesh(1, Quad(.29F), white, {-.5F, 0, 0}).IsOk());
    ASSERT_TRUE(AddMesh(2, Quad(.22F), white, {.5F, 0, 0}).IsOk());
    ASSERT_TRUE(AddMesh(3, Quad(.17F), white, {0, .62F, 0}).IsOk());
    ASSERT_FALSE(scene.world.HasEntitiesWith<const scene::IrradianceVolume>());
    const auto before = Draw();
    ASSERT_TRUE(before.IsOk()) << FormatError(before.GetError());
    auto run = Bake();
    ASSERT_TRUE(run.IsOk()) << FormatError(run.GetError());
    ASSERT_NE(scene.scene.GetLightmaps(), nullptr);
    const auto& set = *scene.scene.GetLightmaps();
    EXPECT_EQ(set.surfaces.size(), 3U);
    EXPECT_EQ(scene.resources.Get(set.atlas).Unwrap().get().GetWidth(), 64U);
    for (std::uint64_t id : {1U, 2U, 3U}) {
        // Each 32-wide tile resides in a 64-wide atlas. In particular the last
        // receiver is followed by an empty tile, not by another valid row.
        const auto energy = SampleLightmap(id, {.67F, .8F});
        const auto direction = SampleLightmap(id, {.67F, .8F}, true);
        const float error = std::abs(energy.x - .5F * math::kPi);
        std::printf("[LIGHTMAP_SKY] recv=%llu L0=%.8f absError=%.8f L1=(%.8f,%.8f,%.8f)\n",
                    static_cast<unsigned long long>(id), energy.x, error, direction.x, direction.y,
                    direction.z);
        EXPECT_NEAR(energy.x, .5F * math::kPi, .001F);
        EXPECT_NEAR(energy.y, energy.x, .001F);
        EXPECT_NEAR(energy.z, energy.x, .001F);
        EXPECT_FLOAT_EQ(energy.w, 1.F);
        EXPECT_FLOAT_EQ(direction.x, 0.F);
        EXPECT_FLOAT_EQ(direction.y, 0.F);
        EXPECT_FLOAT_EQ(direction.z, 0.F);
    }
    const auto after = Draw();
    ASSERT_TRUE(after.IsOk()) << FormatError(after.GetError());
    for (auto x : {32U, 96U})
        EXPECT_GT(ReadPixel(after.Unwrap(), x, 64).r, ReadPixel(before.Unwrap(), x, 64).r + 30);
}

TEST_F(ForwardRayLightmaps, ReflectionsWaitForThePublishedAtlasAndStayFreshAcrossReopen) {
    using namespace duct;
    ASSERT_TRUE(Sky(.25F).IsOk());
    ASSERT_TRUE(AddMesh(1, Quad(.3F), white).IsOk());
    const auto lamp = scene.scene.CreateEntity().Unwrap();
    ASSERT_TRUE(scene.scene.SetTransform(lamp, {.position = {0, 0, .5F}}).IsOk());
    ASSERT_TRUE(
        scene.world
            .AddComponent<scene::PointLight>(
                lamp,
                scene::PointLight{.intensity = 1, .range = 2, .baked = true, .castsShadow = true})
            .IsOk());
    const auto probe = scene.scene.CreateEntity().Unwrap();
    const auto probeId = *scene.scene.GetSceneId(probe);
    ASSERT_TRUE(scene.scene.SetTransform(probe, {.position = {0, 0, 1}}).IsOk());
    ASSERT_TRUE(scene.world.AddComponent<scene::ReflectionProbe>(probe).IsOk());
    ASSERT_NO_FATAL_FAILURE(UseProjectSource());
    editorRequest.quality.lightmapPairs = 8;
    editorRequest.quality.sampleStages = {4};
    ASSERT_TRUE(bake->Observe(editorRequest, false, projectAssets).IsOk());
    // Match Bake from an already running editor viewport.
    const auto initialFrame = Draw();
    ASSERT_TRUE(initialFrame.IsOk()) << FormatError(initialFrame.GetError());
    const auto drive = [&](bool expectCapture) {
        bool sawCapture = false;
        // Cold GPU-validation PSO creation is not bake progress. Bound submitted frames, and let
        // the asset worker settle separately so it cannot exhaust the frame budget.
        for (int frame = 0; frame < 80 && bake->HasWork(); ++frame) {
            ASSERT_NO_FATAL_FAILURE(SettleAssets());
            ASSERT_TRUE(bake->Observe(editorRequest, false, projectAssets).IsOk());
            ASSERT_NE(bake->Status().phase, editor::LightingBakePhase::Failed)
                << bake->Status().diagnostic;
            if (bake->Capture()) {
                ASSERT_TRUE(expectCapture);
                ASSERT_EQ(bake->Status().stage, editor::LightingBakeStage::Reflections);
                EXPECT_EQ(bake->Status().targetSamples, editorRequest.quality.sampleStages.back());
                ASSERT_NE(scene.scene.GetLightmaps(), nullptr);
                EXPECT_FALSE(scene.scene.GetLightmaps()->artifactId.IsNull());
                EXPECT_FALSE(scene.scene.GetBakedLightmapAssetId().IsNull());
                sawCapture = true;
            }
            const auto rendered = Draw();
            ASSERT_TRUE(rendered.IsOk()) << FormatError(rendered.GetError());
        }
        EXPECT_FALSE(bake->HasWork()) << bake->StatusText() << ": " << bake->Status().diagnostic;
        EXPECT_EQ(sawCapture, expectCapture);
    };
    bake->Bake();
    ASSERT_NO_FATAL_FAILURE(drive(true));
    ASSERT_TRUE(bake->Status().published);
    ASSERT_TRUE(document->Save().IsOk());
    ASSERT_NO_FATAL_FAILURE(SettleAssets());
    const auto savedPath = document->Source().absolutePath;
    const auto expectedAtlas = scene.scene.GetLightmaps()->artifactId;
    const auto getReflection = [&] {
        return scene.world.TryGetComponent<scene::ReflectionProbe>(
            *scene.scene.FindBySceneId(probeId));
    };
    const auto bakedReflection = getReflection()->reflection.assetId;
    ASSERT_FALSE(bakedReflection.IsNull());

    ASSERT_TRUE(bake->Shutdown().IsOk());
    const auto catalog = projectAssets.Snapshot();
    resourceProject.project = config::Project{.id = catalog->projectId,
                                              .projectRoot = catalog->catalog.projectRoot,
                                              .contentRoot = catalog->catalog.contentRoot,
                                              .defaultScene = "Room.ductscene"};
    const auto registered = resourceDocuments.Register(std::move(document));
    ASSERT_TRUE(registered.IsOk()) << FormatError(registered.GetError());
    resourceDocuments.SetActiveDocument(registered.Unwrap());
    resourceEdits.SetActiveDocument(resourceDocuments.GetActiveDocument());
    editor::SceneDocumentController controller({
        .documents = &resourceDocuments,
        .sceneWorld = &scene.scene,
        .serializer = &serializer,
        .commandStack = &commands,
        .sceneEdit = &resourceEdits,
        .binding = &resourceBinding,
        .projectSession = &resourceProject,
        .projectAssets = &projectAssets,
    });
    const auto reopen = controller.OpenScene(savedPath, editor::OpenSceneDirtyPolicy::ReplaceDirty);
    ASSERT_TRUE(reopen.IsOk()) << FormatError(reopen.GetError());
    editorRequest.document =
        static_cast<editor::SceneDocument*>(resourceDocuments.GetActiveDocument());
    documentResources.AcquireSceneResources(scene.scene);
    ++generation;
    ASSERT_TRUE(bake->Observe(editorRequest, false, projectAssets).IsOk());
    ASSERT_NE(scene.scene.GetLightmaps(), nullptr);
    EXPECT_EQ(scene.scene.GetLightmaps()->artifactId, expectedAtlas);
    bake->Bake();
    ASSERT_TRUE(bake->Observe(editorRequest, false, projectAssets).IsOk());
    EXPECT_EQ(bake->StatusText(), "Up to date.");
    EXPECT_FALSE(bake->HasWork());

    // Unchanged receiver geometry, different energy: replace the atlas, not the probe.
    scene.world.ForEachEntityWith<scene::PointLight>(
        [](auto, auto& light) { light.intensity *= 2; });
    bake->BakeLightmapsOnly();
    ASSERT_NO_FATAL_FAILURE(drive(false));
    EXPECT_NE(scene.scene.GetLightmaps()->artifactId, expectedAtlas);
    EXPECT_EQ(getReflection()->reflection.assetId, bakedReflection);
    EXPECT_EQ(bake->ProbeState(probeId).validity, editor::LightingProbeValidity::OutOfDate);
    bake->Bake();
    ASSERT_NO_FATAL_FAILURE(drive(true));
    EXPECT_EQ(bake->ProbeState(probeId).validity, editor::LightingProbeValidity::Baked);

    const auto reflectionArtifact = scene.assets.GetRegisteredArtifact(bakedReflection).Unwrap();
    const auto lightmapAsset = scene.scene.GetBakedLightmapAssetId();
    const auto lightmapArtifact = scene.assets.GetRegisteredArtifact(lightmapAsset).Unwrap();
    const auto assertPreviousPublication = [&] {
        EXPECT_EQ(bake->Capture(), nullptr);
        EXPECT_EQ(getReflection()->reflection.assetId, bakedReflection);
        EXPECT_EQ(scene.assets.GetRegisteredArtifact(bakedReflection).Unwrap(), reflectionArtifact);
        EXPECT_EQ(scene.scene.GetBakedLightmapAssetId(), lightmapAsset);
        EXPECT_EQ(scene.assets.GetRegisteredArtifact(lightmapAsset).Unwrap(), lightmapArtifact);
    };
    bake->RebuildAll();
    ASSERT_TRUE(bake->Observe(editorRequest, false, projectAssets).IsOk());
    ASSERT_NO_FATAL_FAILURE(assertPreviousPublication());
    bake->Cancel();
    ASSERT_NO_FATAL_FAILURE(drive(false));
    ASSERT_NO_FATAL_FAILURE(assertPreviousPublication());

    bake->RebuildAll();
    ASSERT_TRUE(bake->Observe(editorRequest, false, projectAssets).IsOk());
    scene.world.ForEachEntityWith<scene::PointLight>(
        [](auto, auto& light) { light.shadowDepthBias = 2; });
    ASSERT_NO_FATAL_FAILURE(drive(false));
    ASSERT_NO_FATAL_FAILURE(assertPreviousPublication());

    // 22 Point lights request 132 faces, above the hard 128-face budget at any tile size.
    std::vector<ecs::EntityHandle> excess;
    for (unsigned i = 0; i < 22; ++i) {
        const auto extra = scene.scene.CreateEntity().Unwrap();
        ASSERT_TRUE(scene.world
                        .AddComponent<scene::PointLight>(
                            extra, scene::PointLight{.intensity = 1, .castsShadow = true})
                        .IsOk());
        excess.push_back(extra);
    }
    auto shadowBudgetRequest = editorRequest;
    shadowBudgetRequest.mode = editor::LightingBakeMode::RebuildAll;
    auto& receiver =
        *scene.world.TryGetComponent<scene::MeshRenderer>(*scene.scene.FindBySceneId({0x73c4, 1}));
    receiver.mobility = scene::MeshMobility::Movable; // Isolate the failing reflection stage.
    ASSERT_TRUE(bake->Request(shadowBudgetRequest).IsOk());
    const auto overBudget = Draw();
    ASSERT_TRUE(overBudget.IsErr());
    EXPECT_EQ(overBudget.GetError().Code(), ErrorCode::PoolExhausted);
    EXPECT_NE(overBudget.GetError().Message().find("local shadow atlas budget"), std::string::npos);
    EXPECT_TRUE(scene.runtime->GetFrameDiagnostics().reflectionShadowBudgetExceeded);
    bake->Fail(overBudget.GetError());
    ASSERT_TRUE(bake->Poll().IsOk());
    ASSERT_NO_FATAL_FAILURE(assertPreviousPublication());
    receiver.mobility = scene::MeshMobility::Static;
    for (const auto extra : excess)
        ASSERT_TRUE(scene.scene.DestroyEntity(extra).IsOk());

    // A static receiver with no UV1 fails during CPU preparation, before any reflection face.
    ASSERT_TRUE(AddMesh(2, MakeQuadMesh(-.1F, .1F, -.1F, .1F), white).IsOk());
    bake->Bake();
    const auto failureDeadline = std::chrono::steady_clock::now() + std::chrono::seconds(15);
    while (bake->HasWork() && std::chrono::steady_clock::now() < failureDeadline) {
        const auto advanced = bake->Observe(editorRequest, false, projectAssets);
        if (advanced.IsErr())
            break;
        ASSERT_NO_FATAL_FAILURE(assertPreviousPublication());
    }
    EXPECT_EQ(bake->Status().phase, editor::LightingBakePhase::Failed);
    EXPECT_NE(bake->Status().diagnostic.find("UV"), std::string::npos);
    ASSERT_NO_FATAL_FAILURE(assertPreviousPublication());
}

TEST_F(ForwardRayLightmaps, IrradianceCaptureIgnoresTheMountedAtlasAndRetainedLocalLights) {
    using namespace duct;
    ASSERT_TRUE(Sky(.5F).IsOk());
    ASSERT_TRUE(AddMesh(1, Quad(.3F), white).IsOk());
    const auto lamp = scene.scene.CreateEntity().Unwrap();
    ASSERT_TRUE(scene.scene.SetTransform(lamp, {.position = {0, 0, .5F}}).IsOk());
    auto& light =
        scene.world
            .AddComponent<scene::PointLight>(
                lamp,
                scene::PointLight{.intensity = 3, .range = 2, .baked = true, .castsShadow = true})
            .Unwrap()
            .get();
    const auto baked = Bake();
    ASSERT_TRUE(baked.IsOk()) << FormatError(baked.GetError());
    auto atlas = scene.scene.ShareLightmaps();
    ASSERT_TRUE(atlas);
    ASSERT_GT(SampleLightmap(1).x, 1.0F);

    const auto read = [&]() -> Result<render_assets::CubeRadiance> {
        scene::ComputeWorldTransforms transforms(scene.world);
        auto& gpu = *setup.context.gpuRuntime;
        CapturedHdrFaces radiance(gpu, 8);
        DUCT_TRY_ASSIGN(auto capture,
                        render_runtime::HdrCubeCapture::Create(
                            gpu, *scene.runtime,
                            {.world = &scene.world,
                             .sceneWorld = &scene.scene,
                             .computeWorldTransforms = &transforms},
                            std::array{float3{0, 0, 1}}, 8, {"gi-isolation"}, .05F, 20,
                            {.viewsPerFrame = 6,
                             .captureIrradiance = true,
                             .gpuFace = [&](auto& graph, auto, auto, auto, auto face, auto source) {
                                 return radiance.Append(graph, face, source);
                             }}));
        DUCT_TRY_ASSIGN([[maybe_unused]] auto frame,
                        RenderAndReadViewport(*setup.context.platform, Device(),
                                              setup.context.primaryPresentationTarget,
                                              *scene.runtime, *scene.lifecycle, camera, {}, Views(),
                                              capture.get()));
        DUCT_TRY(capture->Poll());
        DUCT_TRY(capture->Shutdown());
        return radiance.Read();
    };
    auto populated = read();
    ASSERT_TRUE(populated.IsOk()) << FormatError(populated.GetError());
    ASSERT_TRUE(scene.scene.SetLightmaps(nullptr).IsOk());
    light.enabled = false;
    auto empty = read();
    ASSERT_TRUE(empty.IsOk()) << FormatError(empty.GetError());
    // A covered receiver has radial alpha, not the environment's 65504 sentinel.
    EXPECT_LT(empty.Unwrap().faces[5][4 * 8 + 4].w, 2.0F);
    EXPECT_EQ(populated.Unwrap().faces, empty.Unwrap().faces);
}

TEST_F(ForwardRayLightmaps, LastTraceTileOf1024ReceiverRetainsConstantSky) {
    using namespace duct;
    ASSERT_TRUE(Sky(.5F).IsOk());
    auto quad = Quad(.2F);
    std::vector<StaticMeshVertex> vertices(quad.GetVertices().begin(), quad.GetVertices().end());
    for (auto& v : vertices)
        v.texCoord1 = float2{.98F, .98F} + v.texCoord0 * .01F;
    ASSERT_TRUE(AddMesh(1, MeshResource{std::move(vertices), {0, 1, 2, 0, 2, 3}}, white).IsOk());
    // Cancel the CPU job before its first poll can create or submit any GPU work.
    ASSERT_TRUE(bake->Observe(editorRequest, false, projectAssets).IsOk());
    auto preparing = editorRequest;
    preparing.mode = editor::LightingBakeMode::LightmapsOnly;
    ASSERT_TRUE(bake->Request(std::move(preparing)).IsOk());
    EXPECT_EQ(bake->StatusText(), "Preparing lightmaps\xE2\x80\xA6");
    EXPECT_TRUE(bake->HasWork());
    bake->Cancel();
    ASSERT_TRUE(bake->Shutdown().IsOk());
    EXPECT_FALSE(bake->HasWork());
    EXPECT_EQ(scene.scene.GetLightmaps(), nullptr);
    const auto run = Bake();
    ASSERT_TRUE(run.IsOk()) << FormatError(run.GetError());
    const auto& atlas = scene.resources.Get(scene.scene.GetLightmaps()->atlas).Unwrap().get();
    EXPECT_EQ(atlas.GetWidth(), 1024U);
    EXPECT_EQ(atlas.GetHeight(), 2048U);
    const auto energy = SampleLightmap(1, {.985F, .985F});
    EXPECT_NEAR(energy.x, .5F * math::kPi, .001F);
    EXPECT_FLOAT_EQ(energy.w, 1.F);
    const auto direction = SampleLightmap(1, {.985F, .985F}, true);
    EXPECT_FLOAT_EQ(direction.x, 0.F);
    EXPECT_FLOAT_EQ(direction.y, 0.F);
    EXPECT_FLOAT_EQ(direction.z, 0.F);
}

TEST_F(ForwardRayLightmaps, SponzaFroxelCorridorReadback) {
    using namespace duct;
    const auto path =
        tests::rendering::detail::ReadEnvironmentVariable("DUCT_FROXEL_SPONZA_PROJECT");
    ASSERT_TRUE(path.IsOk()) << FormatError(path.GetError());
    if (!path.Unwrap())
        GTEST_SKIP() << "Set DUCT_FROXEL_SPONZA_PROJECT to a scratch Sponza project";
    const auto loaded = config::LoadProject(*path.Unwrap());
    ASSERT_TRUE(loaded.IsOk()) << FormatError(loaded.GetError());
    const auto& project = loaded.Unwrap();
    const auto opened = projectAssets.Open(project, scene.Jobs(), &scene.assets, &scene.vfs);
    ASSERT_TRUE(opened.IsOk()) << FormatError(opened.GetError());
    ASSERT_TRUE(projectAssets.CompleteInitialQuery().IsOk());
    ASSERT_TRUE(scene.vfs.Mount({"/engine", DUCT_ENGINE_RESOURCE_DIR}).IsOk());
    const auto bytes = editor::ReadBinaryFile(project.contentRoot / project.defaultScene);
    ASSERT_TRUE(bytes.IsOk()) << FormatError(bytes.GetError());
    ASSERT_TRUE(serializer.LoadForEditing(scene.scene, bytes.Unwrap()).IsOk());
    // Isolate the unbaked fallback from any existing indirect/live preview overrides.
    scene.world.ForEachEntityWith<scene::IrradianceVolume>(
        [](auto, auto& volume) { volume.irradiance = {}; });
    scene.world.ForEachEntityWith<scene::ReflectionProbe>(
        [](auto, auto& probe) { probe.reflection = {}; });
    scene::EnvironmentComponent* environment = nullptr;
    scene.world.ForEachEntityWith<scene::EnvironmentComponent>([&](auto, auto& env) {
        environment = &env;
        env.skyMode = scene::SkyMode::Physical;
        env.environment = {};
        env.skyAerialPerspective = false;
        env.fogEnabled = true;
        env.fogVolumetric = true;
        env.fogDensity = .045F;
        env.fogHeightFalloff = 0.F;
        env.fogColor = {1, 1, 1};
        env.fogVolumetricAnisotropy = .8F;
    });
    ASSERT_NE(environment, nullptr);
    scene.world.ForEachEntityWith<scene::DirectionalLight>([&](auto entity, auto& sun) {
        sun.castsShadow = true;
        sun.intensity = 4.F;
        EXPECT_TRUE(
            scene.scene
                .SetTransform(
                    entity,
                    {.rotation = math::TryFromToRotation({0, 0, -1}, {-.1F, .8F, -.6F}).Unwrap()})
                .IsOk());
    });
    documentResources.AcquireSceneResources(scene.scene);
    constexpr render::Extent2D extent{960, 540};
    const float3 eye{8.F, 1.75F, 2.2F};
    camera.cameraPosition = eye;
    camera.viewMatrix = float4x4::TryLookAt(eye, {-6.F, 2.F, -.5F}, {0, 1, 0}).Unwrap();
    camera.projectionMatrix = float4x4::TryPerspective(1.F, 16.F / 9.F, .1F, 80.F).Unwrap();
    camera.viewProjectionMatrix = camera.projectionMatrix * camera.viewMatrix;
    std::vector<render_runtime::ViewRequest> view{
        {.outputId = {"sponza.froxel"},
         .camera = render_runtime::ViewExternalCamera{camera},
         .extent = extent,
         .enableDepthNormalPrepass = true}};
    const auto draw = [&] {
        return RenderAndReadViewport(
            *setup.context.platform, Device(), setup.context.primaryPresentationTarget,
            *scene.runtime, *scene.lifecycle, camera, {}, view, nullptr, {}, nullptr, {},
            [&](frame_graph::Graph&) -> Result<void> {
                EXPECT_GT(scene.runtime->GetFrameDiagnostics().preparedGeometryCount, 0U);
                return Result<void>::Ok();
            });
    };
    auto frame = draw();
    ASSERT_TRUE(frame.IsOk()) << FormatError(frame.GetError());
    const auto first = frame.Unwrap().pixels;
    for (unsigned i = 0; i < 23; ++i) {
        frame = draw();
        ASSERT_TRUE(frame.IsOk()) << FormatError(frame.GetError());
    }
    EXPECT_NE(frame.Unwrap().pixels, first);
    WriteTemporalEvidence("sponza_froxel_steady.rgba8", frame.Unwrap().pixels);
    environment->fogVolumetric = false;
    const auto analytic = draw();
    ASSERT_TRUE(analytic.IsOk()) << FormatError(analytic.GetError());
    EXPECT_NE(analytic.Unwrap().pixels, frame.Unwrap().pixels);
    WriteTemporalEvidence("sponza_fog_analytic.rgba8", analytic.Unwrap().pixels);

    // Exercise the Editor's TAA/packed-atlas combination while crossing the reference
    // sky-view height, so camera motion must regenerate the aerial atlas and reproject fog.
    environment->fogVolumetric = true;
    environment->skyAerialPerspective = true;
    scene.runtime->SetTemporalAntiAliasing({.antiAliasing = config::AntiAliasingMode::TAA});
    for (unsigned i = 0; i < 8; ++i) {
        const float step = static_cast<float>(i);
        camera.cameraPosition = eye + float3{-.25F * step, .10F * step, -.12F * step};
        camera.viewMatrix =
            float4x4::TryLookAt(camera.cameraPosition, {-6.F, 2.F, -.5F}, {0, 1, 0}).Unwrap();
        camera.viewProjectionMatrix = camera.projectionMatrix * camera.viewMatrix;
        view.front().camera = render_runtime::ViewExternalCamera{camera};
        const auto moving = draw();
        ASSERT_TRUE(moving.IsOk()) << "Camera step " << i << ": " << FormatError(moving.GetError());
    }
}

TEST_F(ForwardRayLightmaps, SponzaLocalShadowTimingAt1080p) {
    using namespace duct;
    const auto path =
        tests::rendering::detail::ReadEnvironmentVariable("DUCT_SHADOW_PROFILE_PROJECT");
    ASSERT_TRUE(path.IsOk()) << FormatError(path.GetError());
    if (!path.Unwrap())
        GTEST_SKIP() << "Set DUCT_SHADOW_PROFILE_PROJECT to the imported Sponza .ductproj";
    const auto project = config::LoadProject(*path.Unwrap());
    ASSERT_TRUE(project.IsOk()) << FormatError(project.GetError());
    const auto opened =
        projectAssets.Open(project.Unwrap(), scene.Jobs(), &scene.assets, &scene.vfs);
    ASSERT_TRUE(opened.IsOk()) << FormatError(opened.GetError());
    ASSERT_TRUE(projectAssets.CompleteInitialQuery().IsOk());
    ASSERT_TRUE(scene.vfs.Mount({"/engine", DUCT_ENGINE_RESOURCE_DIR}).IsOk());
    ASSERT_TRUE(scene.assets
                    .RegisterAsset(scene_renderer::kDefaultEnvironmentAssetId,
                                   scene_renderer::kDefaultEnvironmentVfsPath,
                                   resource::Traits<resource::EnvironmentResource>::GetTypeHash())
                    .IsOk());
    const auto bytes =
        editor::ReadBinaryFile(project.Unwrap().contentRoot / project.Unwrap().defaultScene);
    ASSERT_TRUE(bytes.IsOk()) << FormatError(bytes.GetError());
    const auto loaded = serializer.LoadForEditing(scene.scene, bytes.Unwrap());
    ASSERT_TRUE(loaded.IsOk()) << FormatError(loaded.GetError());
    const scene_renderer::RenderSceneEnvironmentFallback environment{
        .environmentAssetId = scene_renderer::kDefaultEnvironmentAssetId};
    documentResources.SetLightingEnvironmentFallback(environment);
    documentResources.AcquireSceneResources(scene.scene);

    auto& world = scene.world;
    world.ForEachEntityWith<scene::PointLight>([](auto, auto& light) { light.enabled = false; });
    world.ForEachEntityWith<scene::SpotLight>([](auto, auto& light) { light.enabled = false; });
    world.ForEachEntityWith<scene::RectangleLight>(
        [](auto, auto& light) { light.enabled = false; });
    world.ForEachEntityWith<scene::DirectionalLight>(
        [](auto, auto& light) { light.castsShadow = false; });
    const auto point = scene.scene.CreateEntity().Unwrap();
    const auto spot = scene.scene.CreateEntity().Unwrap();
    const auto rectangle = scene.scene.CreateEntity().Unwrap();
    ASSERT_TRUE(scene.scene.SetTransform(point, {.position = {3.5F, 2.6F, 0.7F}}).IsOk());
    const auto down = math::Quat::FromAxisAngle({1, 0, 0}, math::kPi / 2.F);
    ASSERT_TRUE(
        scene.scene.SetTransform(spot, {.position = {0, 3.2F, -.8F}, .rotation = down}).IsOk());
    ASSERT_TRUE(scene.scene.SetTransform(rectangle, {.position = {-4, 3.5F, .2F}, .rotation = down})
                    .IsOk());
    ASSERT_TRUE(
        world.AddComponent<scene::PointLight>(point, scene::PointLight{.intensity = 45, .range = 8})
            .IsOk());
    ASSERT_TRUE(
        world.AddComponent<scene::SpotLight>(spot, scene::SpotLight{.intensity = 70, .range = 8})
            .IsOk());
    ASSERT_TRUE(
        world
            .AddComponent<scene::RectangleLight>(
                rectangle,
                scene::RectangleLight{.luminance = 80, .width = .7F, .height = .35F, .range = 8})
            .IsOk());

    constexpr render::Extent2D extent{1920, 1080};
    constexpr float3 eye{10.0F, 1.75F, 0.2F};
    scene::CameraView view;
    view.hasActiveCamera = true;
    view.cameraPosition = eye;
    view.viewMatrix = float4x4::TryLookAt(eye, {-8, 1.5F, 0}, {0, 1, 0}).Unwrap();
    view.projectionMatrix = float4x4::TryPerspective(1.04719755F, 16.0F / 9.0F, .1F, 80.F).Unwrap();
    view.viewProjectionMatrix = view.projectionMatrix * view.viewMatrix;
    auto& device = Device();
    auto timer = app::GpuFrameTimer::Create(device, 4);
    ASSERT_TRUE(timer.IsOk()) << FormatError(timer.GetError());
    ASSERT_TRUE(timer.Unwrap());
    using Samples = std::map<std::string, std::vector<double>>;
    std::array<Samples, 2> samples;
    const auto atlasPass = "local_shadow_atlas/";
    for (const bool active : {false, true}) {
        world.TryGetComponent<scene::PointLight>(point)->castsShadow = active;
        world.TryGetComponent<scene::SpotLight>(spot)->castsShadow = active;
        world.TryGetComponent<scene::RectangleLight>(rectangle)->castsShadow = active;
        for (int i = 0; i < 30; ++i) {
            const auto drawn = RenderAndReadViewport(
                *setup.context.platform, device, setup.context.primaryPresentationTarget,
                *scene.runtime, *scene.lifecycle, view, {},
                {{.outputId = {"sponza.shadows"},
                  .camera = render_runtime::ViewExternalCamera{view},
                  .extent = extent,
                  .environmentFallback =
                      render_runtime::EnvironmentOverride{environment.environmentAssetId},
                  .enableDepthNormalPrepass = true}},
                nullptr, {}, nullptr, {},
                [&](frame_graph::Graph&) -> Result<void> {
                    if (scene.runtime->GetFrameDiagnostics().preparedGeometryCount == 0)
                        return Result<void>::Err(ErrorCode::InvalidData,
                                                 "Sponza camera has no prepared geometry",
                                                 ErrorSubsystem::Rendering);
                    return Result<void>::Ok();
                },
                0.F, timer.Unwrap().get());
            ASSERT_TRUE(drawn.IsOk()) << FormatError(drawn.GetError());
            if (i < 6)
                continue;
            const auto& timing = timer.Unwrap()->Latest();
            ASSERT_EQ(timing.status, app::GpuTimingStatus::Ready);
            ASSERT_FALSE(timing.truncated);
            auto& values = samples[active ? 1 : 0];
            values["total"].push_back(timing.frameGpuNs / 1e6);
            EXPECT_EQ(std::ranges::count_if(
                          timing.passes,
                          [&](const auto& pass) { return pass.name.starts_with(atlasPass); }),
                      active ? 1 : 0);
            for (const auto& pass : timing.passes)
                values[pass.name].push_back(pass.gpuNs / 1e6);
        }
    }
    const auto& lights = world.GetSingleton<scene_renderer::RenderLightingData>().Unwrap().get();
    const scene_renderer::RenderViewData renderView{.hasActiveCamera = true,
                                                    .viewMatrix = view.viewMatrix,
                                                    .projectionMatrix = view.projectionMatrix,
                                                    .viewProjectionMatrix =
                                                        view.viewProjectionMatrix,
                                                    .cameraPosition = view.cameraPosition};
    using namespace render_pipeline_forward;
    const auto plan =
        PlanLocalShadows(*lights.localLights, std::array{LocalShadowView{renderView, extent}});
    ASSERT_TRUE(plan.IsOk()) << FormatError(plan.GetError());
    ASSERT_EQ(plan.Unwrap().grants.size(), 3U);
    EXPECT_EQ(plan.Unwrap().stats.allocatedFaces, 12U);
    for (const auto& grant : plan.Unwrap().grants)
        std::printf("[Sponza shadows] kind=%u faces=%u tile=%u\n",
                    static_cast<unsigned>(grant.key.kind), grant.faceCount, grant.tileSize);
    for (std::size_t active = 0; active < samples.size(); ++active)
        for (auto& [name, values] : samples[active]) {
            std::ranges::sort(values);
            const auto p50 = values[(values.size() - 1) / 2];
            const auto p95 = values[static_cast<std::size_t>(
                                        std::ceil(.95 * static_cast<double>(values.size()))) -
                                    1];
            std::printf("[Sponza shadows] active=%zu pass=%s N=%zu P50=%.3f ms P95=%.3f ms\n",
                        active, name.c_str(), values.size(), p50, p95);
        }
    const double increment = samples[1].at("total")[22] - samples[0].at("total")[22];
    std::printf("[Sponza shadows] P95 increment=%.3f ms\n", increment);
    EXPECT_LE(increment, 4.0);
}

TEST_F(ForwardRayLightmaps, ImportedProjectMeshPublishesLightmap) {
    using namespace duct;
    std::filesystem::path projectPath;
#if defined(_MSC_VER) && defined(_WIN32)
    char* path = nullptr;
    std::size_t length = 0;
    ASSERT_EQ(_dupenv_s(&path, &length, "DUCT_LIGHTMAP_TEST_PROJECT"), 0);
    const std::unique_ptr<char, decltype(&std::free)> storage(path, &std::free);
    if (path)
        projectPath = path;
#else
    if (const auto* path = std::getenv("DUCT_LIGHTMAP_TEST_PROJECT"))
        projectPath = path;
#endif
    if (projectPath.empty())
        GTEST_SKIP() << "Set DUCT_LIGHTMAP_TEST_PROJECT to an imported .ductproj";

    const auto project = config::LoadProject(projectPath);
    ASSERT_TRUE(project.IsOk()) << FormatError(project.GetError());
    const auto opened =
        projectAssets.Open(project.Unwrap(), scene.Jobs(), &scene.assets, &scene.vfs);
    ASSERT_TRUE(opened.IsOk()) << FormatError(opened.GetError());
    const auto adopted = projectAssets.CompleteInitialQuery();
    ASSERT_TRUE(adopted.IsOk()) << FormatError(adopted.GetError());
    ASSERT_TRUE(
        scene.vfs.Mount({.virtualRoot = "/engine", .physicalRoot = DUCT_ENGINE_RESOURCE_DIR})
            .IsOk());
    ASSERT_TRUE(scene.assets
                    .RegisterAsset(scene_renderer::kDefaultEnvironmentAssetId,
                                   scene_renderer::kDefaultEnvironmentVfsPath,
                                   resource::Traits<resource::EnvironmentResource>::GetTypeHash())
                    .IsOk());
    const auto bytes =
        editor::ReadBinaryFile(project.Unwrap().contentRoot / project.Unwrap().defaultScene);
    ASSERT_TRUE(bytes.IsOk()) << FormatError(bytes.GetError());
    const auto loaded = serializer.LoadForEditing(scene.scene, bytes.Unwrap());
    ASSERT_TRUE(loaded.IsOk()) << FormatError(loaded.GetError());

    core::ArtifactId reopenedArtifact{};
    if (!scene.scene.GetBakedLightmapAssetId().IsNull()) {
        const scene_renderer::RenderSceneEnvironmentFallback fallback{
            .environmentAssetId = scene_renderer::kDefaultEnvironmentAssetId};
        editorRequest.environmentFallback = fallback;
        documentResources.SetLightingEnvironmentFallback(fallback);
        documentResources.AcquireSceneResources(scene.scene);
        ASSERT_NE(scene.scene.GetLightmaps(), nullptr);
        reopenedArtifact = scene.scene.GetLightmaps()->artifactId;
        ASSERT_FALSE(reopenedArtifact.IsNull());
    }

    // Isolate the surface stage in memory; the copied scene and probe assets stay untouched.
    const auto remove = [&]<typename T>() {
        std::vector<ecs::EntityHandle> entities;
        scene.world.ForEachEntityWith<const T>(
            [&](auto entity, const auto&) { entities.push_back(entity); });
        for (const auto entity : entities)
            ASSERT_TRUE(scene.world.RemoveComponent<T>(entity).IsOk());
    };
    ASSERT_NO_FATAL_FAILURE(remove.operator()<scene::IrradianceVolume>());
    ASSERT_NO_FATAL_FAILURE(remove.operator()<scene::ReflectionProbe>());

    if (!reopenedArtifact.IsNull()) {
        documentResources.AcquireSceneResources(scene.scene);
        ASSERT_NE(scene.scene.GetLightmaps(), nullptr);
        ASSERT_EQ(scene.scene.GetLightmaps()->artifactId, reopenedArtifact);
        auto actualDocument = editor::SceneDocument::Create(
            editor::SceneDocumentSource::ProjectSceneFile(project.Unwrap().contentRoot /
                                                              project.Unwrap().defaultScene,
                                                          project.Unwrap().defaultScene),
            scene.scene, serializer, commands, project.Unwrap().contentRoot, 0, false,
            project.Unwrap().projectRoot, &projectAssets);
        ASSERT_TRUE(actualDocument.IsOk()) << FormatError(actualDocument.GetError());
        editorRequest.document = actualDocument.Unwrap().get();
        ++generation;
        ASSERT_TRUE(bake->Observe(editorRequest, false, projectAssets).IsOk());
        bake->Bake();
        ASSERT_TRUE(bake->Observe(editorRequest, false, projectAssets).IsOk());
        EXPECT_EQ(bake->StatusText(), "Up to date.");
        EXPECT_FALSE(bake->HasWork());
        EXPECT_FALSE(bake->BakeStartedNs());
        std::printf("[LIGHTMAP_PROJECT_REOPEN] artifact=%s receivers=%zu status=%s\n",
                    core::FormatGuid(reopenedArtifact).c_str(),
                    scene.scene.GetLightmaps()->surfaces.size(), bake->StatusText().c_str());
        ASSERT_TRUE(bake->Shutdown().IsOk());
        editorRequest.document = document.get();
        ASSERT_TRUE(scene.scene.SetLightmaps(nullptr).IsOk());
        scene.scene.SetBakedLightmapAssetId({});
    }
    scene.world.ForEachEntityWith<scene::MeshRenderer>(
        [](auto, auto& mesh) { mesh.mobility = scene::MeshMobility::Static; });
    documentResources.AcquireSceneResources(scene.scene);
    editorRequest.quality.lightmapPairs = editor::LightingBakeQuality{}.lightmapPairs;

    const auto run = Bake();
    ASSERT_TRUE(run.IsOk()) << FormatError(run.GetError());
    const auto& set = *scene.scene.GetLightmaps();
    const auto& atlas = scene.resources.Get(set.atlas).Unwrap().get();
    const auto data = atlas.GetData();
    const auto upperBytes = data.size() / 2;
    std::size_t valid = 0;
    for (std::size_t alpha = 6; alpha < upperBytes; alpha += 8) {
        std::uint16_t value;
        std::memcpy(&value, data.data() + alpha, sizeof(value));
        valid += math::HalfBitsToFloat(value) > 0.F;
    }
    std::printf("[LIGHTMAP_PROJECT] %u x %u, receivers=%zu, valid texels=%zu\n", atlas.GetWidth(),
                atlas.GetHeight(), set.surfaces.size(), valid);
    EXPECT_GT(valid, 0U);
}

TEST_F(ForwardRayLightmaps, ReflectionAndSurfaceBakeShareSerialGpuWork) {
    using namespace duct;
    ASSERT_TRUE(Sky(.25F).IsOk());
    ASSERT_TRUE(AddMesh(1, Quad(.2F), white).IsOk());
    const auto probe = scene.scene.CreateEntity().Unwrap();
    ASSERT_TRUE(scene.scene.SetTransform(probe, {.position = {0, 0, .6F}}).IsOk());
    ASSERT_TRUE(scene.world.AddComponent<scene::ReflectionProbe>(probe).IsOk());
    ASSERT_TRUE(bake->Observe(editorRequest, false, projectAssets).IsOk());
    bake->Bake();
    bool captured = false, traced = false;
    for (int frame = 0; frame < 180 && bake->HasWork(); ++frame) {
        const auto advance = bake->Observe(editorRequest, false, projectAssets);
        ASSERT_TRUE(advance.IsOk()) << FormatError(advance.GetError());
        if (bake->Capture()) {
            EXPECT_TRUE(traced);
            EXPECT_NE(scene.scene.GetLightmaps(), nullptr);
            captured = true;
        }
        if (bake->Status().stage == editor::LightingBakeStage::Lightmaps) {
            EXPECT_FALSE(captured);
            EXPECT_EQ(bake->Capture(), nullptr);
            traced = true;
        }
        const auto draw = Draw();
        ASSERT_TRUE(draw.IsOk()) << FormatError(draw.GetError());
    }
    EXPECT_TRUE(traced);
    EXPECT_TRUE(captured);
    EXPECT_FALSE(bake->HasWork());
    ASSERT_NE(scene.scene.GetLightmaps(), nullptr) << bake->Status().diagnostic;
    EXPECT_EQ(bake->ProbeState(*scene.scene.GetSceneId(probe)).validity,
              editor::LightingProbeValidity::NotSaved);
    EXPECT_NEAR(SampleLightmap(1).x, .25F * math::kPi, .001F);
}

TEST_F(ForwardRayLightmaps, PhysicalSkyPublishesAndRebindsAllThreeLightingStages) {
    using namespace duct;
    // Register the fixture BRDF LUT, then remove the HDRI input from the scene contract.
    ASSERT_TRUE(Sky(.25F).IsOk());
    scene.world.ForEachEntityWith<scene::EnvironmentComponent>([](auto, auto& value) {
        value.skyMode = scene::SkyMode::Physical;
        value.environment = {};
        value.fogEnabled = value.fogVolumetric = true;
    });
    ASSERT_TRUE(AddMesh(1, Quad(.2F), white).IsOk());
    const auto volume = scene.scene.CreateEntity().Unwrap();
    ASSERT_TRUE(scene.scene.SetTransform(volume, {.scale = {3, 2, 2}}).IsOk());
    ASSERT_TRUE(
        scene.world
            .AddComponent<scene::IrradianceVolume>(volume, scene::IrradianceVolume{.spacing = 1.F})
            .IsOk());
    const auto probe = scene.scene.CreateEntity().Unwrap();
    ASSERT_TRUE(scene.scene.SetTransform(probe, {.position = {0, 0, .6F}}).IsOk());
    ASSERT_TRUE(scene.world.AddComponent<scene::ReflectionProbe>(probe).IsOk());
    ASSERT_NO_FATAL_FAILURE(UseProjectSource());
    camera.projectionMatrix = float4x4::TryPerspective(.8F, 1.F, .05F, 10.F).Unwrap();
    camera.viewProjectionMatrix = camera.projectionMatrix * camera.viewMatrix;
    ASSERT_TRUE(bake->Observe(editorRequest, false, projectAssets).IsOk());
    auto& gpu = *setup.context.gpuRuntime;
    const auto count = [&](std::string_view name) {
        const auto live = gpu.CaptureLeakReport();
        const auto matches = [&](const auto& record) { return record.debugName == name; };
        return std::ranges::count_if(live.poolAllocations, matches) +
               std::ranges::count_if(live.descriptorAllocations, matches);
    };
    for (int i = 0; i < 3; ++i)
        ASSERT_TRUE(Draw().IsOk());
    const auto frameBindings = count("scene_frame_binding");
    const auto references = count("physical_sky_reference_draw");
    ASSERT_GT(frameBindings, 0);
    ASSERT_EQ(count("froxel"), 4);
    const auto viewportSuffix = "/" + Views().front().outputId.value;
    ASSERT_EQ(references, 1);

    bake->RebuildAll();
    std::uint64_t catalogRevision = 0;
    unsigned relocatingBatches = 0, previewBatches = 0, peakRelocation = 0, peakPreview = 0;
    const auto end = std::chrono::steady_clock::now() + std::chrono::minutes(5);
    while (bake->HasWork() && std::chrono::steady_clock::now() < end) {
        ASSERT_TRUE(projectAssets.Poll().IsOk());
        if (const auto snapshot = projectAssets.Snapshot();
            snapshot && snapshot->revision != catalogRevision) {
            catalogRevision = snapshot->revision;
            if (!snapshot->reboundAssets.empty()) {
                documentResources.AcquireSceneResources(scene.scene);
                bake->NotifyAssetsChanged(snapshot->reboundAssets);
            }
        }
        const auto advanced = bake->Observe(editorRequest, false, projectAssets);
        ASSERT_TRUE(advanced.IsOk()) << FormatError(advanced.GetError());
        if (auto* capture = bake->Capture()) {
            const auto offered = capture->NextViews();
            ASSERT_TRUE(offered.IsOk()) << FormatError(offered.GetError());
            if (!offered.Unwrap().empty() && offered.Unwrap().front().request.captureIrradiance) {
                const auto& views = offered.Unwrap();
                const auto faces = static_cast<unsigned>(views.size());
                const auto size = views.front().request.extent.width;
                if (size == 16) {
                    ++relocatingBatches;
                    peakRelocation = (std::max)(peakRelocation, faces);
                    EXPECT_LE(faces, 24U);
                } else if (size == 32) {
                    ++previewBatches;
                    peakPreview = (std::max)(peakPreview, faces);
                    EXPECT_LE(faces, 18U);
                } else {
                    EXPECT_LE(faces, 12U);
                }
            }
        }
        const auto draw = RenderAndReadViewport(
            *setup.context.platform, Device(), setup.context.primaryPresentationTarget,
            *scene.runtime, *scene.lifecycle, camera, {}, Views(), nullptr, {}, bake.get(), {},
            [&](frame_graph::Graph& graph) -> Result<void> {
                unsigned froxelPasses = 0;
                for (const auto& declaration : graph.GetBuilder().GetDeclarations()) {
                    if (declaration.name.starts_with("volumetric_fog_")) {
                        EXPECT_TRUE(declaration.name.ends_with(viewportSuffix));
                        ++froxelPasses;
                    }
                    EXPECT_FALSE(declaration.name.starts_with("physical_sky/viewport/"));
                    EXPECT_FALSE(declaration.name.starts_with("physical_sky/capture_height/"));
                }
                EXPECT_EQ(froxelPasses, 3U);
                return Result<void>::Ok();
            });
        ASSERT_TRUE(draw.IsOk()) << FormatError(draw.GetError());
        EXPECT_EQ(count("froxel"), 4);
        EXPECT_EQ(count("Viewport sky view"), 0);
        EXPECT_EQ(count("physical_sky_view_compute"), 0);
        EXPECT_EQ(count("physical_sky_view_draw"), 0);
    }
    ASSERT_FALSE(bake->HasWork()) << bake->Status().diagnostic;
    ASSERT_NE(scene.scene.GetLightmaps(), nullptr) << bake->Status().diagnostic;
    EXPECT_FALSE(scene.scene.GetLightmaps()->artifactId.IsNull());
    EXPECT_FALSE(scene.world.TryGetComponent<scene::IrradianceVolume>(volume)->irradiance.IsNull());
    EXPECT_FALSE(scene.world.TryGetComponent<scene::ReflectionProbe>(probe)->reflection.IsNull());
    EXPECT_GT(SampleLightmap(1).z, .001F);
    EXPECT_GE(relocatingBatches, 2U);
    EXPECT_GE(previewBatches, 2U);
    EXPECT_EQ(peakRelocation, 24U);
    EXPECT_EQ(peakPreview, 18U);
    for (int i = 0; i < 3; ++i)
        ASSERT_TRUE(Draw().IsOk());
    gpu.CollectRetired();
    EXPECT_EQ(count("scene_frame_binding"), frameBindings);
    EXPECT_EQ(count("physical_sky_reference_draw"), references);
    std::printf("[Sky capture budget] relocation=%u batches peak=%u; preview=%u batches peak=%u; "
                "private sky LUTs/groups=0; capture Frame bindings retired\n",
                relocatingBatches, peakRelocation, previewBatches, peakPreview);
}

TEST_F(ForwardRayLightmaps, SponzaPhysicalSkyRebuildAll) {
    using namespace duct;
    const auto path = tests::rendering::detail::ReadEnvironmentVariable("DUCT_SPONZA_BAKE_PROJECT");
    ASSERT_TRUE(path.IsOk()) << FormatError(path.GetError());
    if (!path.Unwrap())
        GTEST_SKIP() << "Set DUCT_SPONZA_BAKE_PROJECT to a disposable imported Sponza .ductproj; "
                        "Rebuild All writes lighting assets.";
    const auto loadedProject = config::LoadProject(*path.Unwrap());
    ASSERT_TRUE(loadedProject.IsOk()) << FormatError(loadedProject.GetError());
    const auto& project = loadedProject.Unwrap();
    const auto opened = projectAssets.Open(project, scene.Jobs(), &scene.assets, &scene.vfs);
    ASSERT_TRUE(opened.IsOk()) << FormatError(opened.GetError());
    const auto adopted = projectAssets.CompleteInitialQuery();
    ASSERT_TRUE(adopted.IsOk()) << FormatError(adopted.GetError());
    ASSERT_TRUE(scene.vfs.Mount({"/engine", DUCT_ENGINE_RESOURCE_DIR}).IsOk());

    const auto scenePath = project.contentRoot / project.defaultScene;
    const auto bytes = editor::ReadBinaryFile(scenePath);
    ASSERT_TRUE(bytes.IsOk()) << FormatError(bytes.GetError());
    const auto loaded = serializer.LoadForEditing(scene.scene, bytes.Unwrap());
    ASSERT_TRUE(loaded.IsOk()) << FormatError(loaded.GetError());
    bool physicalSky = false;
    scene.world.ForEachEntityWith<scene::EnvironmentComponent>([&](auto, auto& sky) {
        sky.skyMode = scene::SkyMode::Physical;
        sky.environment = {};
        physicalSky = true;
    });
    ASSERT_TRUE(physicalSky);
    scene.world.ForEachEntityWith<scene::MeshRenderer>(
        [](auto, auto& mesh) { mesh.mobility = scene::MeshMobility::Static; });
    std::vector<ecs::EntityHandle> volumes, probes;
    scene.world.ForEachEntityWith<scene::IrradianceVolume>([&](auto entity, auto& volume) {
        // Imported Sponza copies can contain irradiance from an older resource schema.
        volume.irradiance = {};
        // Keep the authored volume bounds and the 24-face peak without repeating hundreds
        // of equivalent batches in an opt-in validation-layer run.
        volume.spacing = (std::max)(volume.spacing, 8.F);
        volumes.push_back(entity);
    });
    scene.world.ForEachEntityWith<const scene::ReflectionProbe>(
        [&](auto entity, const auto&) { probes.push_back(entity); });
    ASSERT_FALSE(volumes.empty());
    ASSERT_FALSE(probes.empty());

    auto documentSource =
        editor::SceneDocumentSource::ProjectSceneFile(scenePath, project.defaultScene);
    const auto metadata = asset_database::LoadSourceMeta(scenePath);
    ASSERT_TRUE(metadata.IsOk()) << FormatError(metadata.GetError());
    documentSource.sourceAssetId = metadata.Unwrap().assetId;
    auto actualDocument = editor::SceneDocument::Create(documentSource, scene.scene, serializer,
                                                        commands, project.contentRoot, 0, false,
                                                        project.projectRoot, &projectAssets);
    ASSERT_TRUE(actualDocument.IsOk()) << FormatError(actualDocument.GetError());
    document = std::move(actualDocument).Unwrap();
    editorRequest.document = document.get();
    editorRequest.quality = {};
    documentResources.AcquireSceneResources(scene.scene);

    camera.cameraPosition = {10.F, 1.75F, .2F};
    camera.viewMatrix =
        float4x4::TryLookAt(camera.cameraPosition, {-8, 1.5F, 0}, {0, 1, 0}).Unwrap();
    camera.projectionMatrix = float4x4::TryPerspective(math::kPi / 3.F, 1.F, .1F, 80.F).Unwrap();
    camera.viewProjectionMatrix = camera.projectionMatrix * camera.viewMatrix;
    std::size_t preparedGeometry = 0;
    const auto warm = RenderAndReadViewport(
        *setup.context.platform, Device(), setup.context.primaryPresentationTarget, *scene.runtime,
        *scene.lifecycle, camera, {}, Views(), nullptr, {}, nullptr, {},
        [&](frame_graph::Graph&) -> Result<void> {
            preparedGeometry = scene.runtime->GetFrameDiagnostics().preparedGeometryCount;
            return Result<void>::Ok();
        });
    ASSERT_TRUE(warm.IsOk()) << FormatError(warm.GetError());
    ASSERT_GT(preparedGeometry, 0U);
    const auto observe = [&] {
        return bake->Observe(editorRequest, false, projectAssets,
                             document->CommandStack().EditSequence());
    };
    const auto observed = observe();
    ASSERT_TRUE(observed.IsOk()) << FormatError(observed.GetError());
    std::printf("[Sponza Rebuild All] geometry draws=%zu; irradiance volumes=%zu; "
                "reflection probes=%zu\n",
                preparedGeometry, volumes.size(), probes.size());
    std::fflush(stdout);
    bake->RebuildAll();
    std::uint64_t catalogRevision = 0;
    bool capturedGi = false, capturedReflection = false, bakedLightmaps = false;
    unsigned fullRelocationBatches = 0;
    std::optional<editor::LightingBakeStage> lastStage;
    const auto end = std::chrono::steady_clock::now() + std::chrono::minutes(18);
    while (bake->HasWork() && std::chrono::steady_clock::now() < end) {
        ASSERT_TRUE(projectAssets.Poll().IsOk()) << projectAssets.Diagnostic();
        if (const auto snapshot = projectAssets.Snapshot();
            snapshot && snapshot->revision != catalogRevision) {
            catalogRevision = snapshot->revision;
            if (!snapshot->reboundAssets.empty()) {
                documentResources.AcquireSceneResources(scene.scene);
                bake->NotifyAssetsChanged(snapshot->reboundAssets);
            }
        }
        const auto advanced = observe();
        ASSERT_TRUE(advanced.IsOk()) << FormatError(advanced.GetError());
        const auto status = bake->Status();
        if (lastStage != status.stage) {
            std::printf("[Sponza Rebuild All] %s\n", bake->StatusText().c_str());
            std::fflush(stdout);
            lastStage = status.stage;
        }
        if (auto* capture = bake->Capture()) {
            capturedGi |= status.stage == editor::LightingBakeStage::IrradiancePreview;
            capturedReflection |= status.stage == editor::LightingBakeStage::Reflections;
            if (status.stage == editor::LightingBakeStage::IrradiancePreview) {
                const auto offered = capture->NextViews();
                ASSERT_TRUE(offered.IsOk()) << FormatError(offered.GetError());
                const auto& views = offered.Unwrap();
                if (views.size() == 24 && views.front().request.extent.width == 16)
                    ++fullRelocationBatches;
            }
        }
        bakedLightmaps |= status.stage == editor::LightingBakeStage::Lightmaps;
        const auto frame = Draw();
        ASSERT_TRUE(frame.IsOk()) << FormatError(frame.GetError());
    }
    ASSERT_FALSE(bake->HasWork()) << bake->StatusText();
    ASSERT_TRUE(bake->Status().published) << bake->StatusText();
    EXPECT_TRUE(capturedGi);
    EXPECT_GE(fullRelocationBatches, 2U);
    EXPECT_TRUE(capturedReflection);
    EXPECT_TRUE(bakedLightmaps);
    for (const auto volume : volumes)
        EXPECT_FALSE(
            scene.world.TryGetComponent<scene::IrradianceVolume>(volume)->irradiance.IsNull());
    EXPECT_TRUE(std::ranges::any_of(probes, [&](const auto probe) {
        return !scene.world.TryGetComponent<scene::ReflectionProbe>(probe)->reflection.IsNull();
    }));
    ASSERT_NE(scene.scene.GetLightmaps(), nullptr);
    EXPECT_FALSE(scene.scene.GetLightmaps()->artifactId.IsNull());
    std::printf("[Sponza Rebuild All] irradiance volumes=%zu; reflection probes=%zu; "
                "lightmap receivers=%zu\n",
                volumes.size(), probes.size(), scene.scene.GetLightmaps()->surfaces.size());
}

TEST_F(ForwardRayLightmaps, RegisteredLightingReusesFreshStagesAndRebuildsOnlyOnRequest) {
    using namespace duct;
    ASSERT_TRUE(Sky(.25F).IsOk());
    ASSERT_TRUE(AddMesh(1, Quad(.2F), white).IsOk());
    const auto volume = scene.scene.CreateEntity().Unwrap();
    ASSERT_TRUE(scene.world.AddComponent<scene::IrradianceVolume>(volume).IsOk());
    const auto probe = scene.scene.CreateEntity().Unwrap();
    ASSERT_TRUE(scene.world.AddComponent<scene::ReflectionProbe>(probe).IsOk());
    const auto lamp = scene.scene.CreateEntity().Unwrap();
    auto& light = scene.world.AddComponent<scene::PointLight>(lamp).Unwrap().get();
    ASSERT_NO_FATAL_FAILURE(UseProjectSource());
    ASSERT_TRUE(bake->Observe(editorRequest, false, projectAssets).IsOk());
    auto& world = scene.world;
    std::uint64_t catalogRevision = 0;
    const auto run = [&](bool expectGi, bool expectReflection, bool expectLightmap) {
        bool gi = false, reflection = false, lightmap = false;
        // This exercises stage reuse, including the extra full bake after changing probe spacing.
        const auto end = std::chrono::steady_clock::now() + std::chrono::minutes(2);
        while (bake->HasWork() && std::chrono::steady_clock::now() < end) {
            ASSERT_TRUE(projectAssets.Poll().IsOk());
            if (const auto snapshot = projectAssets.Snapshot();
                snapshot && snapshot->revision != catalogRevision) {
                catalogRevision = snapshot->revision;
                if (!snapshot->reboundAssets.empty()) {
                    documentResources.AcquireSceneResources(scene.scene);
                    bake->NotifyAssetsChanged(snapshot->reboundAssets);
                }
            }
            ASSERT_TRUE(bake->Observe(editorRequest, false, projectAssets).IsOk());
            const auto stage = bake->Status().stage;
            if (bake->Capture()) {
                if (stage == editor::LightingBakeStage::Reflections) {
                    EXPECT_EQ(lightmap, expectLightmap);
                    ASSERT_NE(scene.scene.GetLightmaps(), nullptr);
                    EXPECT_FALSE(scene.scene.GetLightmaps()->artifactId.IsNull());
                    reflection = true;
                } else {
                    EXPECT_FALSE(lightmap);
                    gi = true;
                }
            }
            if (stage == editor::LightingBakeStage::Lightmaps) {
                EXPECT_EQ(bake->Capture(), nullptr);
                EXPECT_EQ(gi, expectGi);
                EXPECT_FALSE(reflection);
                lightmap = true;
            }
            ASSERT_TRUE(Draw().IsOk()) << bake->Status().diagnostic;
        }
        ASSERT_FALSE(bake->HasWork()) << bake->StatusText() << ": " << bake->Status().diagnostic;
        EXPECT_EQ(gi, expectGi);
        EXPECT_EQ(reflection, expectReflection);
        EXPECT_EQ(lightmap, expectLightmap);
        ASSERT_NE(scene.scene.GetLightmaps(), nullptr) << bake->Status().diagnostic;
    };
    bake->Bake();
    ASSERT_NO_FATAL_FAILURE(run(true, true, true));
    const auto irradiance =
        world.TryGetComponent<scene::IrradianceVolume>(volume)->irradiance.assetId;
    const auto reflection =
        world.TryGetComponent<scene::ReflectionProbe>(probe)->reflection.assetId;
    const auto* atlas = scene.scene.GetLightmaps();
    bake->NotifyAssetsChanged(
        std::array{irradiance, reflection, scene.scene.GetBakedLightmapAssetId()});
    ASSERT_TRUE(bake->Observe(editorRequest, false, projectAssets).IsOk());
    EXPECT_TRUE(bake->StatusText().empty());
    EXPECT_EQ(bake->TakeFeedback(), "Lighting baked");
    bake->Bake();
    ASSERT_TRUE(bake->Observe(editorRequest, false, projectAssets).IsOk());
    EXPECT_FALSE(bake->HasWork());
    EXPECT_EQ(bake->Capture(), nullptr);
    EXPECT_EQ(bake->StatusText(), "Up to date.");
    EXPECT_EQ(scene.scene.GetLightmaps(), atlas);

    world.ForEachEntityWith<scene::EnvironmentComponent>([](auto, auto& environment) {
        environment.fogEnabled = environment.fogVolumetric = true;
        environment.fogVolumetricDistance = 100.F;
        environment.fogVolumetricAnisotropy = -.25F;
        environment.fogVolumetricExtinctionScale = 2.F;
    });
    light.volumetricScattering = 0.F;
    bake->Bake();
    ASSERT_TRUE(bake->Observe(editorRequest, false, projectAssets).IsOk());
    EXPECT_FALSE(bake->HasWork());
    EXPECT_EQ(bake->StatusText(), "Up to date.");
    EXPECT_EQ(scene.scene.GetLightmaps(), atlas);
    EXPECT_EQ(world.TryGetComponent<scene::IrradianceVolume>(volume)->irradiance.assetId,
              irradiance);
    EXPECT_EQ(world.TryGetComponent<scene::ReflectionProbe>(probe)->reflection.assetId, reflection);

    light.intensity = 3;
    ASSERT_TRUE(bake->Observe(editorRequest, false, projectAssets).IsOk());
    EXPECT_EQ(bake->StatusText(), "Lightmaps, Reflections out of date");
    EXPECT_EQ(scene.scene.GetLightmaps(), atlas);
    bake->BakeLightmapsOnly();
    ASSERT_NO_FATAL_FAILURE(run(false, false, true));
    bake->NotifyAssetsChanged(std::array{scene.scene.GetBakedLightmapAssetId()});
    ASSERT_TRUE(bake->Observe(editorRequest, false, projectAssets).IsOk());
    EXPECT_FALSE(bake->HasWork());
    EXPECT_EQ(bake->StatusText(), "Reflections out of date");
    EXPECT_EQ(bake->TakeFeedback(), "Lightmaps baked");
    bake->Bake();
    ASSERT_NO_FATAL_FAILURE(run(false, true, false));
    EXPECT_TRUE(bake->StatusText().empty());
    EXPECT_EQ(world.TryGetComponent<scene::IrradianceVolume>(volume)->irradiance.assetId,
              irradiance);

    auto& bounds = *world.TryGetComponent<scene::IrradianceVolume>(volume);
    bounds.spacing *= .5F;
    ASSERT_TRUE(bake->Observe(editorRequest, false, projectAssets).IsOk());
    EXPECT_EQ(bake->VolumeState(*scene.scene.GetSceneId(volume)).validity,
              editor::LightingProbeValidity::OutOfDate);
    bake->BakeLightmapsOnly();
    ASSERT_NO_FATAL_FAILURE(run(false, false, true));
    EXPECT_EQ(bake->StatusText(), "GI, Reflections out of date");
    EXPECT_EQ(bake->TakeFeedback(), "Lightmaps baked");
    EXPECT_EQ(bounds.irradiance.assetId, irradiance);
    EXPECT_EQ(world.TryGetComponent<scene::ReflectionProbe>(probe)->reflection.assetId, reflection);
    const auto oldTargets = projectAssets.ReadLightingBakeTargets(
        *editorRequest.document->Source().sourceAssetId, std::array{reflection});
    ASSERT_TRUE(oldTargets.IsOk()) << FormatError(oldTargets.GetError());
    const auto prior = std::ranges::find(oldTargets.Unwrap(), reflection,
                                         &asset_database::LightingBakeTarget::assetId);
    ASSERT_NE(prior, oldTargets.Unwrap().end());
    ASSERT_EQ(prior->kind, resource::asset_kind_ids::kReflectionProbe);
    EXPECT_TRUE(bake->Publish(projectAssets, std::span{&*prior, 1}).IsErr());

    // Refreshing only the stale probes must not rebake the freshly attached surface atlas.
    const auto* currentAtlas = scene.scene.GetLightmaps();
    bake->Bake();
    ASSERT_NO_FATAL_FAILURE(run(true, true, false));
    EXPECT_EQ(scene.scene.GetLightmaps(), currentAtlas);
    bake->RebuildAll();
    ASSERT_NO_FATAL_FAILURE(run(true, true, true));
}

TEST_F(ForwardRayLightmaps, ClosedMillimetreWallAndPerpendicularWallBlockBakedEmitters) {
    using namespace duct;
    ASSERT_TRUE(Sky(0).IsOk());
    constexpr AssetId normals{0x73c6, 1}, bumped{0x73c6, 2};
    const std::array texels{math::FloatToHalfBits(.5F),  math::FloatToHalfBits(.5F),
                            math::FloatToHalfBits(1),    math::FloatToHalfBits(1),
                            math::FloatToHalfBits(.01F), math::FloatToHalfBits(.5F),
                            math::FloatToHalfBits(.6F),  math::FloatToHalfBits(1)};
    const auto bytes = std::as_bytes(std::span{texels});
    ASSERT_TRUE(scene.assets
                    .RegisterAsset(normals, "/ray/normal",
                                   resource::Traits<resource::TextureResource>::GetTypeHash())
                    .IsOk());
    ASSERT_TRUE(
        scene.resources
            .RegisterLoaded("/ray/normal",
                            resource::TextureResource{2,
                                                      1,
                                                      resource::TextureFormat::R16G16B16A16_SFloat,
                                                      {bytes.begin(), bytes.end()}})
            .IsOk());
    resource::MaterialTextureSlots slots;
    slots.normalMap.texture.assetId = normals;
    ASSERT_TRUE(
        scene.assets
            .RegisterAsset(bumped, "/ray/bumped", resource::Traits<MaterialResource>::GetTypeHash())
            .IsOk());
    ASSERT_TRUE(
        scene.resources
            .RegisterLoaded("/ray/bumped", MaterialResource{{1, 1, 1, 1}, 0, 1, 1, {}, slots})
            .IsOk());
    ASSERT_TRUE(AddMesh(1, Quad(.1F), bumped, {-.4F, 0, .45F}).IsOk());
    ASSERT_TRUE(AddMesh(2, Quad(.1F), white, {-.4F, 0, -.35F}).IsOk());
    ASSERT_TRUE(AddMesh(3, Quad(.1F), white, {.55F, 0, .45F}).IsOk());
    ASSERT_TRUE(AddMesh(4, Box({-.95F, -.7F, -.0005F}, {.95F, .7F, .0005F}), black).IsOk());
    ASSERT_TRUE(AddMesh(5, Box({.2495F, -.7F, .01F}, {.2505F, .7F, .99F}), black).IsOk());
    const auto point = scene.scene.CreateEntity().Unwrap();
    ASSERT_TRUE(scene.scene.SetTransform(point, {.position = {-.34F, 0, .85F}}).IsOk());
    ASSERT_TRUE(
        scene.world
            .AddComponent<scene::PointLight>(
                point,
                scene::PointLight{.color = {1, 0, 0}, .intensity = .2F, .range = 2, .baked = true})
            .IsOk());
    const auto rectangle = scene.scene.CreateEntity().Unwrap();
    ASSERT_TRUE(scene.scene
                    .SetTransform(rectangle, {.position = {-.43F, 0, .85F},
                                              .rotation = math::Quat{1, 0, 0, 0}})
                    .IsOk());
    ASSERT_TRUE(scene.world
                    .AddComponent<scene::RectangleLight>(rectangle,
                                                         scene::RectangleLight{.color = {0, 1, 0},
                                                                               .luminance = 6,
                                                                               .width = .1F,
                                                                               .height = .1F,
                                                                               .range = 2,
                                                                               .baked = true})
                    .IsOk());
    const auto run = Bake();
    ASSERT_TRUE(run.IsOk()) << FormatError(run.GetError());
    const auto lit = SampleLightmap(1);
    const auto thin = SampleLightmap(2);
    const auto perpendicular = SampleLightmap(3);
    const auto directional = SampleLightmap(1, {.5F, .5F}, true);
    std::printf("[LIGHTMAP_WALL] lit=(%.8f,%.8f), thin=(%.8f,%.8f), corner=(%.8f,%.8f), L1z=%.8f\n",
                lit.x, lit.y, thin.x, thin.y, perpendicular.x, perpendicular.y, directional.z);
    EXPECT_GT(lit.x, .5F);
    EXPECT_GT(lit.y, .05F);
    EXPECT_GT(directional.z, .1F);
    for (const auto blocked : {thin, perpendicular}) {
        EXPECT_FLOAT_EQ(blocked.x, 0);
        EXPECT_FLOAT_EQ(blocked.y, 0);
        EXPECT_FLOAT_EQ(blocked.w, 1);
    }
    const auto rendered = Draw();
    ASSERT_TRUE(rendered.IsOk()) << FormatError(rendered.GetError());
    const auto flat = ReadPixel(rendered.Unwrap(), 35, 64);
    const auto tilted = ReadPixel(rendered.Unwrap(), 41, 64);
    std::printf("[LIGHTMAP_NORMALS] flatR=%u tiltedR=%u\n", unsigned(flat.r), unsigned(tilted.r));
    EXPECT_GT(flat.r, tilted.r + 20);
}

TEST_F(ForwardRayLightmaps, AdjacentUvChartsDoNotMixRedAndGreen) {
    using namespace duct;
    ASSERT_TRUE(Sky(0).IsOk());
    auto quad = Quad(.23F);
    std::vector<StaticMeshVertex> vertices;
    for (int side = 0; side < 2; ++side)
        for (auto v : quad.GetVertices()) {
            v.position.x += side == 0 ? -.48F : .48F;
            v.texCoord1.x = v.texCoord1.x * .39F + (side == 0 ? .05F : .56F);
            vertices.push_back(v);
        }
    ASSERT_TRUE(
        AddMesh(1, MeshResource{std::move(vertices), {0, 1, 2, 0, 2, 3, 4, 5, 6, 4, 6, 7}}, white)
            .IsOk());
    for (int side = 0; side < 2; ++side) {
        const auto lamp = scene.scene.CreateEntity().Unwrap();
        ASSERT_TRUE(scene.scene.SetTransform(lamp, {.position = {side == 0 ? -.48F : .48F, 0, .3F}})
                        .IsOk());
        ASSERT_TRUE(
            scene.world
                .AddComponent<scene::PointLight>(
                    lamp, scene::PointLight{.color = side == 0 ? float3{1, 0, 0} : float3{0, 1, 0},
                                            .intensity = .6F,
                                            .range = .65F,
                                            .baked = true})
                .IsOk());
    }
    const auto run = Bake();
    ASSERT_TRUE(run.IsOk()) << FormatError(run.GetError());
    const auto left = SampleLightmap(1, {.436F, .5F});
    const auto right = SampleLightmap(1, {.564F, .5F});
    EXPECT_GT(left.x, 0.3F);
    EXPECT_FLOAT_EQ(left.y, 0);
    EXPECT_GT(right.y, 0.3F);
    EXPECT_FLOAT_EQ(right.x, 0);
    const auto after = Draw();
    ASSERT_TRUE(after.IsOk()) << FormatError(after.GetError());
    const auto l = ReadPixel(after.Unwrap(), 47, 64), r = ReadPixel(after.Unwrap(), 80, 64);
    std::printf("[LIGHTMAP_CHARTS] atlas crossed=(%.8f,%.8f), rendered crossed=(%u,%u)\n", left.y,
                right.x, unsigned(l.g), unsigned(r.r));
    EXPECT_GT(l.r, 20);
    EXPECT_GT(r.g, 20);
    EXPECT_EQ(l.g, 0);
    EXPECT_EQ(r.r, 0);
}

TEST_F(ForwardRayLightmaps, LampEditKeepsStaleAtlasAndCancelDrainsSubmittedWork) {
    using namespace duct;
    ASSERT_TRUE(Sky(0).IsOk());
    ASSERT_TRUE(AddMesh(1, Quad(.2F), white, {-.35F, 0, 0}).IsOk());
    ASSERT_TRUE(AddMesh(2, Quad(.2F), white, {.35F, 0, 0}, false).IsOk());
    const auto lamp = scene.scene.CreateEntity().Unwrap();
    ASSERT_TRUE(scene.scene.SetTransform(lamp, {.position = {0, 0, .6F}}).IsOk());
    auto& light =
        scene.world
            .AddComponent<scene::PointLight>(
                lamp,
                scene::PointLight{.color = {1, 0, 0}, .intensity = .4F, .range = 2, .baked = true})
            .Unwrap()
            .get();
    const auto run = Bake();
    ASSERT_TRUE(run.IsOk()) << FormatError(run.GetError());
    const auto frame = Draw();
    ASSERT_TRUE(frame.IsOk()) << FormatError(frame.GetError());
    const auto staticColor = ReadPixel(frame.Unwrap(), 42, 64);
    const auto dynamicColor = ReadPixel(frame.Unwrap(), 86, 64);
    EXPECT_GT(staticColor.r, 15);
    EXPECT_GT(dynamicColor.r, 15);
    EXPECT_NEAR(staticColor.r, dynamicColor.r, 8);

    const auto* retained = scene.scene.GetLightmaps();
    ASSERT_NE(retained, nullptr);
    light.baked = false;
    ASSERT_TRUE(bake->Observe(editorRequest, true, projectAssets).IsOk());
    EXPECT_EQ(scene.scene.GetLightmaps(), retained);
    EXPECT_TRUE(bake->LightmapsNeedRebake());
    const auto realtime = Draw();
    ASSERT_TRUE(realtime.IsOk()) << FormatError(realtime.GetError());
    EXPECT_EQ(ReadPixel(realtime.Unwrap(), 86, 64).r, dynamicColor.r);
    EXPECT_GT(ReadPixel(realtime.Unwrap(), 42, 64).r, 15);
    const auto fresh = Bake();
    ASSERT_TRUE(fresh.IsOk()) << FormatError(fresh.GetError());
    retained = scene.scene.GetLightmaps();
    ASSERT_NE(retained, nullptr);
    light.intensity *= 2;
    ASSERT_TRUE(bake->Observe(editorRequest, true, projectAssets).IsOk());
    EXPECT_EQ(scene.scene.GetLightmaps(), retained);
    ASSERT_TRUE(Draw().IsOk());
    auto& gpu = *setup.context.gpuRuntime;
    gpu.CollectRetired();
    const auto ledger = gpu.CaptureLedgerSnapshot();
    bake->Bake();
    ASSERT_TRUE(bake->Observe(editorRequest, false, projectAssets).IsOk());
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(10);
    while (bake->Status().phase != editor::LightingBakePhase::Filtering && bake->HasWork() &&
           std::chrono::steady_clock::now() < deadline) {
        ASSERT_TRUE(Draw().IsOk());
        ASSERT_TRUE(bake->Observe(editorRequest, false, projectAssets).IsOk());
    }
    ASSERT_EQ(bake->Status().stage, editor::LightingBakeStage::Lightmaps);
    ASSERT_EQ(bake->Status().phase, editor::LightingBakePhase::Filtering);
    ASSERT_TRUE(Draw().IsOk()); // One submitted trace batch, no published receiver.
    bake->Cancel();
    ASSERT_TRUE(bake->Observe(editorRequest, false, projectAssets).IsOk());
    EXPECT_EQ(bake->Status().phase, duct::editor::LightingBakePhase::Cancelled);
    EXPECT_EQ(scene.scene.GetLightmaps(), retained);
    EXPECT_FALSE(bake->HasWork());
    ASSERT_TRUE(bake->Shutdown().IsOk());
    gpu.CollectRetired();
    const auto after = gpu.CaptureLedgerSnapshot();
    EXPECT_LE(after.committedRhiResourceMirrorCount, ledger.committedRhiResourceMirrorCount);
    EXPECT_LE(after.descriptorLiveCount, ledger.descriptorLiveCount);
    EXPECT_EQ(after.readbackQueueInFlightBytes, 0U);
}

class ForwardIrradiancePreview : public ForwardIrradianceIsolation {
  protected:
    void SetUp() override {
        ForwardIrradianceIsolation::SetUp();
        if (::testing::Test::HasFatalFailure())
            return;
        for (auto entity : probeEntities)
            ASSERT_TRUE(scene.scene.DestroyEntity(entity).IsOk());
        probeEntities.clear();
        scene.world.ForEachEntityWith<duct::scene::IrradianceVolume>(
            [&](auto entity, auto& volume) {
                volume.spacing = 8;
                volumeId = *scene.scene.GetSceneId(entity);
                volumeEntity = entity;
            });
        scene.world.TryGetComponent<duct::scene::EnvironmentComponent>(environmentEntity)
            ->environment = {.assetId = environments[0]};
        editorRequest.mode = duct::editor::LightingBakeMode::Preview;
    }
    auto Description() -> duct::resource::IrradianceVolumeResourceDesc {
        const auto preview = bake->IrradianceForFrame();
        const auto handle =
            std::get<duct::resource::Handle<duct::resource::IrradianceVolumeResource>>(*preview);
        return scene.resources.Get(handle).Unwrap().get().GetDesc();
    }
    void FinishFinal(std::uint32_t expectedFaces) {
        using Stage = duct::editor::LightingBakeStage;
        std::uint32_t faces = 0;
        for (int frame = 0;
             frame < 80 && bake->Status().phase != duct::editor::LightingBakePhase::Complete;
             ++frame) {
            ASSERT_TRUE(bake->Poll().IsOk()) << bake->Status().diagnostic;
            if (auto* capture = bake->Capture()) {
                auto views = capture->NextViews();
                ASSERT_TRUE(views.IsOk());
                for (const auto& view : views.Unwrap()) {
                    EXPECT_EQ(bake->Status().stage, Stage::IrradianceFinal);
                    EXPECT_EQ(bake->Status().round, 1U);
                    EXPECT_EQ(bake->Status().rounds, 1U);
                    EXPECT_EQ(view.output.extent.width, 64U);
                    EXPECT_TRUE(bake->StatusText().starts_with("Irradiance "));
                    ++faces;
                }
            }
            auto image = Draw();
            ASSERT_TRUE(image.IsOk()) << duct::FormatError(image.GetError());
        }
        EXPECT_EQ(bake->Status().phase, duct::editor::LightingBakePhase::Complete);
        EXPECT_EQ(faces, expectedFaces);
    }
    duct::core::SceneEntityId volumeId;
    duct::ecs::EntityHandle volumeEntity;
};

TEST_F(ForwardIrradiancePreview, SameInputResumesOnceAndCancelFinalRetainsPreview) {
    ASSERT_TRUE(bake->Observe(editorRequest, false, projectAssets).IsOk());
    ASSERT_NO_FATAL_FAILURE(Request());
    ASSERT_NO_FATAL_FAILURE(Complete());
    EXPECT_EQ(bake->VolumeState(volumeId).validity, duct::editor::LightingProbeValidity::Preview);
    const auto preview = bake->IrradianceForFrame();
    const auto metadata = Description().probeData;
    editorRequest.mode = duct::editor::LightingBakeMode::Bake;
    ASSERT_NO_FATAL_FAILURE(Request());
    ASSERT_TRUE(bake->Poll().IsOk());
    ASSERT_EQ(bake->Status().stage, duct::editor::LightingBakeStage::IrradianceFinal);
    ASSERT_NE(bake->Capture(), nullptr);
    bake->Cancel();
    ASSERT_NO_FATAL_FAILURE(AdvanceUntil([&] { return !bake->HasWork(); }));
    EXPECT_EQ(bake->IrradianceForFrame(), preview);
    EXPECT_EQ(bake->VolumeState(volumeId).validity, duct::editor::LightingProbeValidity::Preview);
    ASSERT_NO_FATAL_FAILURE(Request());
    ASSERT_NO_FATAL_FAILURE(FinishFinal(6));
    EXPECT_EQ(Description().probeData, metadata); // Offsets and validity are reused byte-for-byte.
    EXPECT_EQ(bake->VolumeState(volumeId).validity, duct::editor::LightingProbeValidity::NotSaved);
    const auto undo = commands.GetUndoCursor();
    ASSERT_TRUE(bake->Clear().IsOk());
    EXPECT_FALSE(bake->IrradianceForFrame());
    EXPECT_EQ(commands.GetUndoCursor(), undo);
    EXPECT_EQ(bake->TakeFeedback(), "Baked lighting cleared");
    ASSERT_NO_FATAL_FAILURE(Request());
    EXPECT_EQ(bake->Status().stage, duct::editor::LightingBakeStage::IrradiancePreview);
    bake->Cancel();
}

TEST_F(ForwardIrradiancePreview, BakeDuringPreviewReflectionsDoesNotReplaceTheActiveRequest) {
    const auto reflection = scene.scene.CreateEntity().Unwrap();
    ASSERT_TRUE(scene.world.AddComponent<duct::scene::ReflectionProbe>(reflection).IsOk());
    probeEntities.push_back(reflection);
    editorRequest.quality = {.cubeSize = 4, .sampleStages = {1}};
    ASSERT_NO_FATAL_FAILURE(Request());
    ASSERT_NO_FATAL_FAILURE(AdvanceUntil([&] {
        return bake->Status().stage == duct::editor::LightingBakeStage::Reflections &&
               bake->Capture();
    }));
    const auto preview = bake->IrradianceForFrame();
    EXPECT_EQ(bake->VolumeState(volumeId).validity, duct::editor::LightingProbeValidity::Preview);
    bake->Bake();
    std::uint32_t finalFaces = 0, reflectionFaces = 0;
    for (int frame = 0;
         frame < 80 && bake->Status().phase != duct::editor::LightingBakePhase::Complete; ++frame) {
        ASSERT_TRUE(bake->Poll().IsOk()) << bake->Status().diagnostic;
        if (auto* capture = bake->Capture()) {
            auto views = capture->NextViews();
            ASSERT_TRUE(views.IsOk());
            for (const auto& view : views.Unwrap()) {
                if (view.request.captureIrradiance) {
                    EXPECT_EQ(bake->Status().stage,
                              duct::editor::LightingBakeStage::IrradianceFinal);
                    EXPECT_EQ(view.output.extent.width, 64U);
                    ++finalFaces;
                } else {
                    EXPECT_EQ(bake->Status().stage, duct::editor::LightingBakeStage::Reflections);
                    ASSERT_TRUE(view.request.irradianceVolume);
                    EXPECT_EQ(bake->IrradianceForFrame(), preview);
                    ++reflectionFaces;
                }
            }
        }
        auto image = Draw();
        ASSERT_TRUE(image.IsOk()) << duct::FormatError(image.GetError());
    }
    EXPECT_EQ(bake->Status().phase, duct::editor::LightingBakePhase::Complete);
    EXPECT_EQ(finalFaces, 0U);
    EXPECT_EQ(reflectionFaces, 6U);
    EXPECT_EQ(bake->ProbeState(*scene.scene.GetSceneId(reflection)).validity,
              duct::editor::LightingProbeValidity::Preview);
}

TEST_F(ForwardIrradiancePreview, AutoPreviewWithLinkedGiSettlesWithoutFinalOrPublication) {
    using namespace duct;
    const AssetId linked{0x91b8, 1};
    const auto grid = resource::MakeIrradianceGrid({{-3, 0, -3}, {3, 3, 3}}, 8).Unwrap();
    ASSERT_TRUE(
        scene.resources
            .RegisterLoaded("/preview/linked.gi",
                            resource::IrradianceVolumeResource{
                                tests::MakeUniformIrradianceVolume(volumeId, grid, {1, 1, 1})})
            .IsOk());
    ASSERT_TRUE(
        scene.assets
            .RegisterAsset(linked, "/preview/linked.gi",
                           resource::Traits<resource::IrradianceVolumeResource>::GetTypeHash())
            .IsOk());
    scene.world.TryGetComponent<scene::IrradianceVolume>(volumeEntity)->irradiance.assetId = linked;
    ASSERT_TRUE(bake->Observe(editorRequest, false, projectAssets).IsOk());
    bake->SetAutoPreview(true);
    const auto before = *scene.world.TryGetComponent<scene::Transform>(volumeEntity);
    auto after = before;
    after.position.x += .125F;
    ASSERT_TRUE(commands
                    .Execute(std::make_unique<editor_documents::SetTransformCommand>(volumeId,
                                                                                     before, after),
                             document->CommandContext())
                    .IsOk());
    const auto undo = commands.GetUndoCursor();
    int settled = 0;
    for (int frame = 0; frame < 100 && settled < 3; ++frame) {
        ASSERT_TRUE(bake->Observe(editorRequest, false, projectAssets).IsOk());
        EXPECT_NE(bake->Status().stage, editor::LightingBakeStage::IrradianceFinal);
        EXPECT_FALSE(bake->Status().saving);
        auto image = Draw();
        ASSERT_TRUE(image.IsOk()) << FormatError(image.GetError());
        settled = bake->Status().phase == editor::LightingBakePhase::Complete ? settled + 1 : 0;
    }
    ASSERT_EQ(settled, 3) << bake->Status().diagnostic;
    EXPECT_FALSE(
        bake->BakeStartedNs()); // Completed memory previews must stop recording idle frames.
    EXPECT_FALSE(bake->HasWork());
    EXPECT_FALSE(bake->Status().published);
    EXPECT_FALSE(projectAssets.IsScanning());
    EXPECT_EQ(commands.GetUndoCursor(), undo);
    EXPECT_EQ(
        scene.world.TryGetComponent<scene::IrradianceVolume>(volumeEntity)->irradiance.assetId,
        linked);
    EXPECT_EQ(bake->VolumeState(volumeId).validity, editor::LightingProbeValidity::Preview);
    // Removing only a derived association retains the current memory Preview. Clear must
    // then rebase its result identity, rather than treating its removal as another auto edit.
    scene.world.TryGetComponent<scene::IrradianceVolume>(volumeEntity)->irradiance = {};
    ASSERT_TRUE(bake->Observe(editorRequest, false, projectAssets).IsOk());
    ASSERT_FALSE(bake->HasWork());
    ASSERT_TRUE(bake->Clear().IsOk());
    ASSERT_TRUE(bake->Observe(editorRequest, false, projectAssets).IsOk());
    EXPECT_FALSE(bake->HasWork());
    EXPECT_EQ(bake->Capture(), nullptr);
    EXPECT_FALSE(bake->IrradianceForFrame());
}

TEST_F(ForwardIrradiancePreview, ChangedInputAndCancelledPreviewRequireFreshPlacement) {
    ASSERT_NO_FATAL_FAILURE(Request());
    ASSERT_NO_FATAL_FAILURE(Complete());
    // This known author transform is a physical input, not a UI-only change.
    const auto before = *scene.world.TryGetComponent<duct::scene::Transform>(volumeEntity);
    auto after = before;
    after.position.x += .1F;
    ASSERT_TRUE(commands
                    .Execute(std::make_unique<duct::editor_documents::SetTransformCommand>(
                                 volumeId, before, after),
                             document->CommandContext())
                    .IsOk());
    editorRequest.mode = duct::editor::LightingBakeMode::Bake;
    ASSERT_NO_FATAL_FAILURE(Request());
    ASSERT_TRUE(bake->Poll().IsOk());
    EXPECT_EQ(bake->Status().stage, duct::editor::LightingBakeStage::IrradiancePreview);
    EXPECT_TRUE(bake->StatusText().starts_with("Placing probes "));
    bake->Cancel();
    ASSERT_NO_FATAL_FAILURE(AdvanceUntil([&] { return !bake->HasWork(); }));
    ASSERT_NO_FATAL_FAILURE(Request());
    ASSERT_TRUE(bake->Poll().IsOk());
    EXPECT_EQ(bake->Status().stage, duct::editor::LightingBakeStage::IrradiancePreview);
    EXPECT_TRUE(bake->StatusText().starts_with("Placing probes "));
    bake->Cancel();
}

TEST_F(ForwardIrradiancePreview, MixedValidityCapturesOnlyTheAirCoreInEveryRound) {
    // Centers x=2.875 (air) and x=3.125 (inside the closed x=[3,3.3] wall).
    // The inside core's 0.125 m exit exceeds its 0.1125 m allowed X movement.
    ASSERT_TRUE(
        scene.scene
            .SetTransform(volumeEntity, {.position = {3, 1.5F, 0}, .scale = {.5F, .125F, .125F}})
            .IsOk());
    auto& volume = *scene.world.TryGetComponent<duct::scene::IrradianceVolume>(volumeEntity);
    volume.spacing = .25F;
    volume.spacingScale = {1, .5F, .5F};
    ASSERT_NO_FATAL_FAILURE(Request());
    std::uint32_t faces = 0;
    for (int frame = 0;
         frame < 80 && bake->Status().phase != duct::editor::LightingBakePhase::Complete; ++frame) {
        ASSERT_TRUE(bake->Poll().IsOk());
        if (auto* capture = bake->Capture()) {
            auto views = capture->NextViews();
            ASSERT_TRUE(views.IsOk());
            for (const auto& view : views.Unwrap()) {
                if (view.output.extent.width == 32) {
                    EXPECT_EQ(bake->Status().totalProbes, 1U);
                    const auto position =
                        std::get<duct::render_runtime::ViewExternalCamera>(view.request.camera)
                            .view.cameraPosition;
                    EXPECT_LT(position.x, 3);
                    ++faces;
                }
            }
        }
        auto image = Draw();
        ASSERT_TRUE(image.IsOk()) << duct::FormatError(image.GetError());
    }
    ASSERT_EQ(bake->Status().phase, duct::editor::LightingBakePhase::Complete);
    EXPECT_EQ(faces, 2U * 6);
    const auto preview = Description();
    ASSERT_EQ(preview.grid.ProbeCount(), 2U);
    EXPECT_EQ(preview.probeData[preview.grid.SkyIndex(0) * 8 + 7], std::byte{0x3c});
    EXPECT_EQ(preview.probeData[preview.grid.SkyIndex(1) * 8 + 7], std::byte{0});
    editorRequest.mode = duct::editor::LightingBakeMode::Bake;
    ASSERT_NO_FATAL_FAILURE(Request());
    ASSERT_NO_FATAL_FAILURE(FinishFinal(6));
    EXPECT_EQ(Description().probeData, preview.probeData);
}

TEST_F(ForwardIrradiancePreview, ReflectionEditReusesPreviewGiAndUpdatesCapturePosition) {
    using namespace duct;
    const auto probe = scene.scene.CreateEntity().Unwrap();
    ASSERT_TRUE(scene.world.AddComponent<scene::ReflectionProbe>(probe).IsOk());
    probeEntities.push_back(probe);
    const auto id = *scene.scene.GetSceneId(probe);
    ASSERT_TRUE(bake->Observe(editorRequest, false, projectAssets).IsOk());
    ASSERT_NO_FATAL_FAILURE(Request());
    ASSERT_NO_FATAL_FAILURE(Complete());
    const auto irradiance = Description().irradiance;
    const auto before = *scene.world.TryGetComponent<scene::Transform>(probe);
    auto after = before;
    after.position.x = .125F;
    ASSERT_TRUE(
        commands
            .Execute(std::make_unique<editor_documents::SetTransformCommand>(id, before, after),
                     document->CommandContext())
            .IsOk());
    ASSERT_TRUE(bake->Observe(editorRequest, false, projectAssets).IsOk());
    EXPECT_EQ(bake->VolumeState(volumeId).validity, editor::LightingProbeValidity::Preview);
    bake->Preview();
    ASSERT_TRUE(bake->Observe(editorRequest, false, projectAssets).IsOk());
    EXPECT_EQ(bake->Status().stage, editor::LightingBakeStage::Reflections);
    EXPECT_TRUE(bake->StatusText().starts_with("Reflections "));
    std::uint32_t faces = 0;
    for (int frame = 0; frame < 80 && bake->Status().phase != editor::LightingBakePhase::Complete;
         ++frame) {
        ASSERT_TRUE(bake->Poll().IsOk());
        if (auto* capture = bake->Capture()) {
            ASSERT_EQ(bake->Status().stage, editor::LightingBakeStage::Reflections);
            const auto views = capture->NextViews();
            ASSERT_TRUE(views.IsOk());
            for (const auto& view : views.Unwrap()) {
                EXPECT_FALSE(view.request.captureIrradiance);
                ASSERT_TRUE(view.request.irradianceVolume);
                const auto captureCamera =
                    std::get<render_runtime::ViewExternalCamera>(view.request.camera);
                EXPECT_FLOAT_EQ(captureCamera.view.cameraPosition.x, after.position.x);
                ++faces;
            }
        }
        const auto frameResult = Draw();
        ASSERT_TRUE(frameResult.IsOk()) << FormatError(frameResult.GetError());
    }
    ASSERT_EQ(bake->Status().phase, editor::LightingBakePhase::Complete);
    EXPECT_EQ(faces, 6U);
    EXPECT_EQ(Description().irradiance, irradiance);
    EXPECT_EQ(bake->ProbeState(id).validity, editor::LightingProbeValidity::Preview);
}

TEST_F(ForwardIrradiancePreview, PublishedGiIsReusedAndFullyFreshBakeDoesNotStartWork) {
    using namespace duct;
    const auto probe = scene.scene.CreateEntity().Unwrap();
    ASSERT_TRUE(scene.world.AddComponent<scene::ReflectionProbe>(probe).IsOk());
    probeEntities.push_back(probe);
    const auto id = *scene.scene.GetSceneId(probe);
    ASSERT_NO_FATAL_FAILURE(UseProjectSource());
    editorRequest.mode = duct::editor::LightingBakeMode::Bake;
    ASSERT_NO_FATAL_FAILURE(PublishUnassociatedResult());
    ASSERT_TRUE(bake->Observe(editorRequest, false, projectAssets).IsOk());
    const auto irradiance = Description().irradiance;
    const auto linked =
        scene.world.TryGetComponent<scene::IrradianceVolume>(volumeEntity)->irradiance;
    ASSERT_FALSE(linked.IsNull());
    const auto before = *scene.world.TryGetComponent<scene::Transform>(probe);
    auto after = before;
    after.position.x = .125F;
    ASSERT_TRUE(
        commands
            .Execute(std::make_unique<editor_documents::SetTransformCommand>(id, before, after),
                     document->CommandContext())
            .IsOk());
    ASSERT_TRUE(bake->Observe(editorRequest, false, projectAssets).IsOk());
    EXPECT_EQ(bake->VolumeState(volumeId).validity, editor::LightingProbeValidity::Baked);
    bake->Bake();
    ASSERT_TRUE(bake->Observe(editorRequest, false, projectAssets).IsOk());
    EXPECT_EQ(bake->Status().stage, editor::LightingBakeStage::Reflections);
    for (int frame = 0; frame < 80 && bake->Status().phase != editor::LightingBakePhase::Complete;
         ++frame) {
        ASSERT_TRUE(bake->Poll().IsOk());
        EXPECT_EQ(bake->Status().stage, editor::LightingBakeStage::Reflections);
        const auto frameResult = Draw();
        ASSERT_TRUE(frameResult.IsOk()) << FormatError(frameResult.GetError());
    }
    ASSERT_EQ(bake->Status().phase, editor::LightingBakePhase::Complete);
    EXPECT_EQ(Description().irradiance, irradiance);
    ASSERT_NO_FATAL_FAILURE(PublishFinal());
    ASSERT_TRUE(bake->Observe(editorRequest, false, projectAssets).IsOk());
    EXPECT_EQ(
        scene.world.TryGetComponent<scene::IrradianceVolume>(volumeEntity)->irradiance.assetId,
        linked.assetId);
    bake->Bake();
    ASSERT_TRUE(bake->Observe(editorRequest, false, projectAssets).IsOk());
    EXPECT_FALSE(bake->HasWork());
    EXPECT_EQ(bake->Capture(), nullptr);
    EXPECT_EQ(bake->StatusText(), "Up to date.");
}

TEST_F(ForwardIrradiancePreview, OpenCavityCoreIsInvalidAfterRecapture) {
    // Five cube faces cover 5/6 of the sphere at the center. The missing face makes
    // containment false, and the .15 m exit exceeds the grid's .05625 m offset bound.
    std::vector<StaticMeshVertex> vertices;
    std::vector<std::uint32_t> indices;
    AddSlab(vertices, indices, {-.15F, 1.35F, -.15F}, {.15F, 1.65F, .15F});
    indices.resize(5 * 6);
    const AssetId cavity{0x9162, 3};
    RegisterMesh(scene.resources, scene.assets, cavity, "/isolation/open_cavity",
                 MeshResource{std::move(vertices), std::move(indices),
                              std::vector<MeshResource::SubMesh>{{0, 5 * 6, 0}}});
    AddRenderable(scene.scene, scene.world, cavity, {0x9161, 1}, 0);
    ASSERT_TRUE(
        scene.scene
            .SetTransform(volumeEntity, {.position = {0, 1.5F, 0}, .scale = {.125F, .125F, .125F}})
            .IsOk());
    scene.world.TryGetComponent<duct::scene::IrradianceVolume>(volumeEntity)->spacing = .25F;
    ASSERT_NO_FATAL_FAILURE(Request());
    ASSERT_NO_FATAL_FAILURE(Complete());
    const auto preview = Description();
    const auto validity = preview.grid.SkyIndex(0) * 8 + 6;
    EXPECT_EQ(preview.probeData[validity], std::byte{0});
    EXPECT_EQ(preview.probeData[validity + 1], std::byte{0});
    editorRequest.mode = duct::editor::LightingBakeMode::Bake;
    ASSERT_NO_FATAL_FAILURE(Request());
    ASSERT_NO_FATAL_FAILURE(FinishFinal(0));
    EXPECT_EQ(Description().probeData, preview.probeData);
}

TEST_F(ForwardIrradiancePreview, InvalidCoreSkipsEveryTransportAndKeepsCanonicalExport) {
    // Independent geometry: the +X wall is the closed box x=[3,3.3]. This grid and
    // every allowed relocation remain inside it, so its sole core probe is invalid.
    ASSERT_TRUE(scene.scene
                    .SetTransform(volumeEntity,
                                  {.position = {3.15F, 1.5F, 0}, .scale = {.125F, .125F, .125F}})
                    .IsOk());
    scene.world.TryGetComponent<duct::scene::IrradianceVolume>(volumeEntity)->spacing = .25F;
    ASSERT_NO_FATAL_FAILURE(Request());
    std::uint32_t transportFaces = 0, placementFaces = 0, skyFaces = 0;
    for (int frame = 0;
         frame < 80 && bake->Status().phase != duct::editor::LightingBakePhase::Complete; ++frame) {
        ASSERT_TRUE(bake->Poll().IsOk());
        if (auto* capture = bake->Capture()) {
            auto views = capture->NextViews();
            ASSERT_TRUE(views.IsOk());
            for (const auto& view : views.Unwrap()) {
                if (view.output.extent.width == 16)
                    ++placementFaces;
                else if (bake->StatusText().starts_with("Sky visibility "))
                    ++skyFaces;
                else
                    ++transportFaces;
            }
        }
        auto image = Draw();
        ASSERT_TRUE(image.IsOk()) << duct::FormatError(image.GetError());
    }
    ASSERT_EQ(bake->Status().phase, duct::editor::LightingBakePhase::Complete);
    EXPECT_EQ(placementFaces, 2U * 27 * 6);
    EXPECT_EQ(skyFaces, 26U * 6);
    EXPECT_EQ(transportFaces, 0U);
    const auto preview = Description();
    ASSERT_EQ(preview.grid.ProbeCount(), 1U);
    const auto core = preview.grid.SkyIndex(0);
    EXPECT_EQ(preview.probeData[core * 8 + 6], std::byte{0});
    EXPECT_EQ(preview.probeData[core * 8 + 7], std::byte{0});
    for (std::size_t pixel = 0; pixel < 64; ++pixel) {
        for (std::size_t c = 0; c < 7; ++c)
            EXPECT_EQ(preview.irradiance[pixel * 8 + c], std::byte{0});
        EXPECT_EQ(preview.irradiance[pixel * 8 + 7], std::byte{0x3c});
    }
    // The core is sky index 13, at geometry tile (6,1) in this independent 7-column layout.
    for (std::size_t y = 0; y < 24; ++y)
        for (std::size_t x = 0; x < 16; ++x)
            for (std::size_t c = 0; c < 4; ++c)
                EXPECT_EQ(preview.geometry[((24 + y) * 112 + 96 + x) * 4 + c], std::byte{0});
    editorRequest.mode = duct::editor::LightingBakeMode::Bake;
    ASSERT_NO_FATAL_FAILURE(Request());
    ASSERT_NO_FATAL_FAILURE(FinishFinal(0));
    const auto final = Description();
    EXPECT_EQ(final.irradiance, preview.irradiance);
    EXPECT_EQ(final.geometry, preview.geometry);
    EXPECT_EQ(final.probeData, preview.probeData);
    const auto previewBytes = duct::resource::WriteIrradianceVolumeToBytes(
        duct::resource::IrradianceVolumeResource{preview});
    const auto finalBytes = duct::resource::WriteIrradianceVolumeToBytes(
        duct::resource::IrradianceVolumeResource{final});
    ASSERT_TRUE(previewBytes.IsOk());
    ASSERT_TRUE(finalBytes.IsOk());
    EXPECT_EQ(finalBytes.Unwrap(), previewBytes.Unwrap());
}

TEST_F(ForwardReflectionBake, IrradiancePublishesWholeTiersAndFinalContinuesPreview) {
    ASSERT_NO_FATAL_FAILURE(AddReceiver());
    for (auto entity : probeEntities)
        ASSERT_TRUE(scene.world.RemoveComponent<duct::scene::ReflectionProbe>(entity).IsOk());
    const auto entity = scene.scene.CreateEntity().Unwrap();
    ASSERT_TRUE(scene.world.AddComponent<duct::scene::IrradianceVolume>(entity).IsOk());
    ASSERT_TRUE(bake->Request(editorRequest).IsOk());
    using Stage = duct::editor::LightingBakeStage;
    std::set<std::pair<Stage, std::uint32_t>> rounds;
    std::set<std::string> relocationPasses, skyRelocationPasses;
    std::set<Stage> skyCaptureStages;
    duct::editor::IrradiancePreview accepted, previewCheckpoint;
    std::size_t publishedTiers = 0;
    for (int frame = 0;
         frame < 240 && bake->Status().phase != duct::editor::LightingBakePhase::Complete;
         ++frame) {
        ASSERT_TRUE(bake->Poll().IsOk()) << bake->Status().diagnostic;
        const auto& status = bake->Status();
        if (auto* capture = bake->Capture()) {
            const auto views = capture->NextViews();
            ASSERT_TRUE(views.IsOk());
            if (!views.Unwrap().empty()) {
                const auto width = views.Unwrap().front().output.extent.width;
                EXPECT_LE(views.Unwrap().size(),
                          width == 16 ? 72U
                                      : (status.stage == Stage::IrradiancePreview ? 36U : 12U));
                const auto& request = views.Unwrap().front().request;
                ASSERT_TRUE(request.captureIrradiance);
                if (width == 16) {
                    EXPECT_FALSE(request.irradianceVolume);
                    auto prefix = request.outputId.value;
                    prefix.resize(prefix.rfind('.'));
                    prefix.resize(prefix.rfind('.'));
                    const bool sky = bake->StatusText().starts_with("Placing sky samples ");
                    (sky ? skyRelocationPasses : relocationPasses).insert(prefix);
                    if (!sky && prefix.ends_with(".1"))
                        EXPECT_FLOAT_EQ(
                            std::get<duct::render_runtime::ViewExternalCamera>(request.camera)
                                .view.cameraPosition.z,
                            0);
                } else {
                    if (bake->StatusText().starts_with("Sky visibility ")) {
                        EXPECT_EQ(width, 64U);
                        EXPECT_FALSE(request.irradianceVolume);
                        EXPECT_EQ(status.totalProbes, 26U);
                        skyCaptureStages.insert(status.stage);
                    } else {
                        EXPECT_EQ(width, status.stage == Stage::IrradiancePreview ? 32U : 64U);
                        ASSERT_TRUE(request.irradianceVolume);
                        ASSERT_TRUE(
                            std::holds_alternative<
                                std::shared_ptr<const duct::scene_renderer::GpuIrradianceVolume>>(
                                *request.irradianceVolume));
                        const auto previous = ReadGpuIrradiance(
                            *std::get<
                                std::shared_ptr<const duct::scene_renderer::GpuIrradianceVolume>>(
                                *request.irradianceVolume));
                        ASSERT_TRUE(previous.IsOk()) << duct::FormatError(previous.GetError());
                        const auto& bytes = previous.Unwrap();
                        float largest = 0;
                        for (std::size_t i = 0; i < bytes.size(); i += 2)
                            if (i % 8 != 6) {
                                const auto bits =
                                    std::to_integer<std::uint16_t>(bytes[i]) |
                                    (std::to_integer<std::uint16_t>(bytes[i + 1]) << 8);
                                largest =
                                    (std::max)(largest, duct::math::HalfBitsToFloat(
                                                            static_cast<std::uint16_t>(bits)));
                            }
                        if (status.stage == Stage::IrradiancePreview && status.round == 1)
                            EXPECT_EQ(largest, 0);
                        else
                            EXPECT_GT(largest, .1F);
                        rounds.emplace(status.stage, status.round);
                    }
                }
            }
        }
        const auto offered = bake->IrradianceForFrame();
        if (status.phase == duct::editor::LightingBakePhase::Uploading) {
            ASSERT_TRUE(offered);
            EXPECT_EQ(status.completedProbes, 1U);
            EXPECT_EQ(status.totalProbes, 1U);
            EXPECT_NE(offered, accepted);
        } else
            EXPECT_EQ(offered, accepted); // No partial round replaces an accepted tier.
        auto drawn = Draw();
        ASSERT_TRUE(drawn.IsOk()) << duct::FormatError(drawn.GetError());
        const auto current = bake->IrradianceForFrame();
        if (current != accepted) {
            accepted = current;
            if (++publishedTiers == 1)
                previewCheckpoint = current;
        }
    }
    EXPECT_EQ(rounds.size(), 3U);
    EXPECT_EQ(relocationPasses.size(), 2U);
    EXPECT_EQ(skyRelocationPasses.size(), 2U);
    EXPECT_EQ(skyCaptureStages.size(), 1U);
    EXPECT_EQ(publishedTiers, 2U);
    EXPECT_EQ(bake->Status().phase, duct::editor::LightingBakePhase::Complete);
    ASSERT_TRUE(accepted);
    const auto data = scene.resources.Get(
        std::get<duct::resource::Handle<duct::resource::IrradianceVolumeResource>>(*accepted));
    ASSERT_TRUE(data.IsOk());
    EXPECT_TRUE(duct::resource::ValidateIrradianceVolume(data.Unwrap().get().GetDesc()).IsOk());
    const auto& description = data.Unwrap().get().GetDesc();
    const auto& offsets = description.probeData;
    const auto previewData = scene.resources.Get(
        std::get<duct::resource::Handle<duct::resource::IrradianceVolumeResource>>(
            *previewCheckpoint));
    ASSERT_TRUE(previewData.IsOk());
    EXPECT_EQ(offsets, previewData.Unwrap().get().GetDesc().probeData);
    const auto firstProbe = description.grid.SkyIndex(0) * 8;
    const auto zBits =
        static_cast<std::uint16_t>(std::to_integer<unsigned>(offsets[firstProbe + 4]) |
                                   (std::to_integer<unsigned>(offsets[firstProbe + 5]) << 8));
    EXPECT_GT(duct::math::HalfBitsToFloat(zBits), .02F);
    const auto retained = previewCheckpoint;
    ASSERT_TRUE(bake->Request(editorRequest).IsOk());
    auto drawn = Draw();
    ASSERT_TRUE(drawn.IsOk()) << duct::FormatError(drawn.GetError());
    bake->Cancel();
    EXPECT_EQ(bake->IrradianceForFrame(), retained);
    ASSERT_TRUE(bake->Poll().IsOk());
    EXPECT_FALSE(bake->HasWork());
}

TEST_F(ForwardReflectionBake,
       FinalGiPrecedesReflectionAndBothPublishAssociateClearAndUndoTogether) {
    using namespace duct;
    const std::array volumeEntities{scene.scene.CreateEntity().Unwrap(),
                                    scene.scene.CreateEntity().Unwrap()};
    const std::array volumeIds{*scene.scene.GetSceneId(volumeEntities[0]),
                               *scene.scene.GetSceneId(volumeEntities[1])};
    ASSERT_TRUE(scene.world.AddComponent<scene::IrradianceVolume>(volumeEntities[0]).IsOk());
    ASSERT_TRUE(scene.world
                    .AddComponent<scene::IrradianceVolume>(volumeEntities[1],
                                                           scene::IrradianceVolume{.spacing = .5F})
                    .IsOk());
    ASSERT_NO_FATAL_FAILURE(UseProjectSource());
    ASSERT_TRUE(bake->Observe(editorRequest, false, projectAssets).IsOk());
    bake->Bake();
    ASSERT_TRUE(bake->Observe(editorRequest, false, projectAssets).IsOk());
    bool reflectionUsedFinalGi = false;
    for (int frame = 0;
         frame < 240 && bake->Status().phase != duct::editor::LightingBakePhase::Complete;
         ++frame) {
        ASSERT_TRUE(bake->Poll().IsOk()) << bake->Status().diagnostic;
        if (bake->Status().stage == duct::editor::LightingBakeStage::Reflections &&
            bake->Capture()) {
            const auto views = bake->Capture()->NextViews();
            ASSERT_TRUE(views.IsOk());
            if (!views.Unwrap().empty()) {
                const auto& view = views.Unwrap().front().request;
                EXPECT_FALSE(view.captureIrradiance);
                ASSERT_TRUE(view.irradianceVolume);
                const auto& expected =
                    *std::get<std::shared_ptr<const scene_renderer::IrradianceVolumeSet>>(
                        *bake->IrradianceForFrame());
                const auto& gpu =
                    *std::get<std::shared_ptr<const scene_renderer::GpuIrradianceVolume>>(
                        *view.irradianceVolume);
                ASSERT_EQ(expected.regions.size(), 2);
                ASSERT_EQ(gpu.layout.regions.size(), 2);
                const auto actual = ReadGpuIrradiance(gpu);
                ASSERT_TRUE(actual.IsOk()) << FormatError(actual.GetError());
                for (const auto& region : expected.regions) {
                    ASSERT_TRUE(region.source);
                    const auto loaded = scene.resources.Get(
                        std::get<resource::Handle<resource::IrradianceVolumeResource>>(
                            *region.source));
                    ASSERT_TRUE(loaded.IsOk());
                    const auto& desc = loaded.Unwrap().get().GetDesc();
                    const auto part =
                        std::ranges::find(gpu.layout.regions, region.volumeId,
                                          &render_assets::IrradianceAtlasRegion::volumeId);
                    ASSERT_NE(part, gpu.layout.regions.end());
                    const auto dimensions = part->Dimensions()[0];
                    std::vector<std::byte> bytes(std::size_t(dimensions[0]) * dimensions[1] * 8);
                    for (std::uint32_t row = 0; row < dimensions[1]; ++row)
                        std::memcpy(bytes.data() + std::size_t(row) * dimensions[0] * 8,
                                    actual.Unwrap().data() +
                                        std::size_t(part->rowOffsets[0] + row) *
                                            gpu.layout.dimensions[0][0] * 8,
                                    std::size_t(dimensions[0]) * 8);
                    EXPECT_EQ(bytes, desc.irradiance);
                }
                reflectionUsedFinalGi = true;
            }
        }
        auto drawn = Draw();
        ASSERT_TRUE(drawn.IsOk()) << duct::FormatError(drawn.GetError());
    }
    ASSERT_TRUE(reflectionUsedFinalGi);
    ASSERT_EQ(bake->Status().phase, duct::editor::LightingBakePhase::Complete);
    ASSERT_NO_FATAL_FAILURE(PublishFinal());
    ASSERT_TRUE(bake->Observe(editorRequest, false, projectAssets).IsOk());
    std::array<core::AssetId, 2> giAssets;
    std::array<std::vector<std::byte>, 2> expected;
    for (std::size_t i = 0; i < volumeEntities.size(); ++i) {
        const auto* volume =
            scene.world.TryGetComponent<scene::IrradianceVolume>(volumeEntities[i]);
        ASSERT_FALSE(volume->irradiance.IsNull());
        giAssets[i] = volume->irradiance.assetId;
        EXPECT_TRUE(scene.resources.IsValid(volume->irradiance.GetCachedHandle()));
        expected[i] = scene.resources.Get(volume->irradiance.GetCachedHandle())
                          .Unwrap()
                          .get()
                          .GetDesc()
                          .irradiance;
    }
    EXPECT_NE(giAssets[0], giAssets[1]);
    EXPECT_TRUE(bake->Status().published);
    EXPECT_EQ(commands.GetUndoCursor(), 1U);
    for (auto entity : probeEntities)
        EXPECT_FALSE(
            scene.world.TryGetComponent<scene::ReflectionProbe>(entity)->reflection.IsNull());
    const auto sourceSequence = commands.SourceEditSequence();
    ASSERT_TRUE(document->Save().IsOk());
    duct::ecs::World reopenedWorld;
    duct::scene::World reopened(reopenedWorld);
    const auto saved = duct::editor::ReadBinaryFile(source.absolutePath);
    ASSERT_TRUE(saved.IsOk());
    ASSERT_TRUE(serializer.Load(reopened, saved.Unwrap()).IsOk());
    for (std::size_t i = 0; i < volumeIds.size(); ++i) {
        const auto reopenedVolume = reopened.FindBySceneId(volumeIds[i]);
        ASSERT_TRUE(reopenedVolume);
        EXPECT_EQ(reopenedWorld.TryGetComponent<scene::IrradianceVolume>(*reopenedVolume)
                      ->irradiance.assetId,
                  giAssets[i]);
    }
    ASSERT_TRUE(bake->Clear().IsOk());
    for (auto entity : volumeEntities)
        EXPECT_TRUE(
            scene.world.TryGetComponent<scene::IrradianceVolume>(entity)->irradiance.IsNull());
    EXPECT_FALSE(bake->IrradianceForFrame());
    for (auto entity : probeEntities)
        EXPECT_TRUE(
            scene.world.TryGetComponent<scene::ReflectionProbe>(entity)->reflection.IsNull());
    ASSERT_TRUE(commands.Undo(document->CommandContext()).IsOk());
    for (std::size_t i = 0; i < volumeEntities.size(); ++i) {
        const auto* volume =
            scene.world.TryGetComponent<scene::IrradianceVolume>(volumeEntities[i]);
        EXPECT_EQ(volume->irradiance.assetId, giAssets[i]);
        ASSERT_TRUE(scene.resources.IsValid(volume->irradiance.GetCachedHandle()));
        EXPECT_EQ(scene.resources.Get(volume->irradiance.GetCachedHandle())
                      .Unwrap()
                      .get()
                      .GetDesc()
                      .irradiance,
                  expected[i]);
    }
    ASSERT_TRUE(bake->Observe(editorRequest, false, projectAssets).IsOk());
    EXPECT_FALSE(bake->HasWork());
    EXPECT_EQ(commands.SourceEditSequence(), sourceSequence);
    scene.world.TryGetComponent<scene::IrradianceVolume>(volumeEntities[1])->spacingScale.y = .5F;
    ASSERT_TRUE(bake->Observe(editorRequest, false, projectAssets).IsOk());
    for (auto id : volumeIds)
        EXPECT_EQ(bake->VolumeState(id).validity, editor::LightingProbeValidity::OutOfDate);
    EXPECT_FALSE(bake->HasWork());
}

TEST_F(ForwardReflectionBake, ClearWithAutoPreviewKeepsMovingViewsEqualToNoVolume) {
    AddReceiver();
    const AssetId white{0x7b93, 1};
    RegisterMaterial(scene.resources, scene.assets, white, "/capture/clear_diffuse", {1, 1, 1, 1},
                     MaterialAlphaMode::Opaque);
    scene.world.ForEachEntityWith<duct::scene::MeshRenderer>([&](auto entity, auto& mesh) {
        if (entity != room)
            mesh.materials = {{.assetId = white}};
    });
    const auto volumeEntity = scene.scene.CreateEntity().Unwrap();
    ASSERT_TRUE(scene.world.AddComponent<duct::scene::IrradianceVolume>(volumeEntity).IsOk());
    ASSERT_TRUE(scene.scene.SetTransform(volumeEntity, {.scale = {1, 1, 1}}).IsOk());
    UseProjectSource();
    ASSERT_TRUE(bake->Observe(editorRequest, false, projectAssets).IsOk());
    bake->Bake();
    ASSERT_TRUE(bake->Observe(editorRequest, false, projectAssets).IsOk());
    for (int frame = 0;
         frame < 240 && bake->Status().phase != duct::editor::LightingBakePhase::Complete;
         ++frame) {
        ASSERT_TRUE(bake->Poll().IsOk());
        ASSERT_TRUE(Draw().IsOk());
    }
    ASSERT_EQ(bake->Status().phase, duct::editor::LightingBakePhase::Complete);
    ASSERT_NO_FATAL_FAILURE(PublishFinal());
    ASSERT_TRUE(bake->Observe(editorRequest, false, projectAssets).IsOk());
    ASSERT_TRUE(bake->IrradianceForFrame());
    bake->SetAutoPreview(true);
    ASSERT_TRUE(bake->Clear().IsOk());
    std::vector<ViewportReadback> cleared;
    for (int frame = 0; frame < 4; ++frame) {
        SCOPED_TRACE(frame);
        camera.cameraPosition = {.01F * frame, 0, 1};
        camera.viewMatrix =
            float4x4::TryLookAt(camera.cameraPosition, {0, 0, 0}, {0, 1, 0}).Unwrap();
        camera.viewProjectionMatrix = camera.projectionMatrix * camera.viewMatrix;
        ASSERT_TRUE(bake->Observe(editorRequest, false, projectAssets).IsOk());
        ASSERT_FALSE(bake->HasWork()) << "Clear is not an Auto Preview input";
        EXPECT_FALSE(bake->IrradianceForFrame());
        auto preview = bake->PreviewForFrame();
        ASSERT_TRUE(preview.IsOk());
        EXPECT_FALSE(preview.Unwrap());
        auto image = Draw();
        ASSERT_TRUE(image.IsOk()) << duct::FormatError(image.GetError());
        cleared.push_back(std::move(image).Unwrap());
    }
    ASSERT_TRUE(scene.world.RemoveComponent<duct::scene::IrradianceVolume>(volumeEntity).IsOk());
    for (int frame = 0; frame < 4; ++frame) {
        SCOPED_TRACE(frame);
        camera.cameraPosition = {.01F * frame, 0, 1};
        camera.viewMatrix =
            float4x4::TryLookAt(camera.cameraPosition, {0, 0, 0}, {0, 1, 0}).Unwrap();
        camera.viewProjectionMatrix = camera.projectionMatrix * camera.viewMatrix;
        auto reference = Draw();
        ASSERT_TRUE(reference.IsOk()) << duct::FormatError(reference.GetError());
        ASSERT_EQ(reference.Unwrap().pixels.size(), cleared[frame].pixels.size());
        for (std::size_t pixel = 0; pixel < cleared[frame].pixels.size(); ++pixel)
            ASSERT_NEAR(std::to_integer<int>(cleared[frame].pixels[pixel]),
                        std::to_integer<int>(reference.Unwrap().pixels[pixel]), 1)
                << "RGBA byte " << pixel;
    }
}

TEST_F(ForwardReflectionBake, ReflectionEditsReuseGiAndGeometryEditsRestartCapture) {
    const auto volumeEntity = scene.scene.CreateEntity().Unwrap();
    ASSERT_TRUE(scene.world.AddComponent<duct::scene::IrradianceVolume>(volumeEntity).IsOk());
    ASSERT_TRUE(scene.scene.SetTransform(volumeEntity, {.scale = {1, 1, 1}}).IsOk());
    ASSERT_TRUE(bake->Observe(editorRequest, false, projectAssets).IsOk());
    EXPECT_FALSE(bake->AutoPreview());
    Request();
    const auto finish = [&](bool expectGi) {
        bool sawGi = false, sawReflection = false;
        for (int frame = 0;
             frame < 240 && bake->Status().phase != duct::editor::LightingBakePhase::Complete;
             ++frame) {
            ASSERT_TRUE(bake->Poll().IsOk()) << bake->Status().diagnostic;
            if (bake->Capture()) {
                const auto views = bake->Capture()->NextViews();
                ASSERT_TRUE(views.IsOk());
                for (const auto& view : views.Unwrap()) {
                    sawGi |= view.request.captureIrradiance;
                    if (!view.request.captureIrradiance) {
                        sawReflection = true;
                        ASSERT_TRUE(view.request.irradianceVolume);
                    }
                }
            }
            auto image = Draw();
            ASSERT_TRUE(image.IsOk()) << duct::FormatError(image.GetError());
        }
        ASSERT_EQ(bake->Status().phase, duct::editor::LightingBakePhase::Complete);
        EXPECT_EQ(sawGi, expectGi);
        EXPECT_TRUE(sawReflection);
    };
    ASSERT_NO_FATAL_FAILURE(finish(true));
    const auto originalGi =
        scene.resources
            .Get(std::get<duct::resource::Handle<duct::resource::IrradianceVolumeResource>>(
                *bake->IrradianceForFrame()))
            .Unwrap()
            .get()
            .GetDesc()
            .irradiance;
    const auto before = *scene.world.TryGetComponent<duct::scene::Transform>(probeEntities[0]);
    auto after = before;
    after.position.x += .1F;
    ASSERT_TRUE(commands
                    .Execute(std::make_unique<duct::editor_documents::SetTransformCommand>(
                                 *scene.scene.GetSceneId(probeEntities[0]), before, after),
                             document->CommandContext())
                    .IsOk());
    ASSERT_TRUE(bake->Observe(editorRequest, false, projectAssets).IsOk());
    EXPECT_FALSE(bake->HasWork());
    EXPECT_EQ(bake->StatusText(), "Reflections out of date");
    ASSERT_TRUE(bake->IrradianceForFrame());
    EXPECT_EQ(scene.resources
                  .Get(std::get<duct::resource::Handle<duct::resource::IrradianceVolumeResource>>(
                      *bake->IrradianceForFrame()))
                  .Unwrap()
                  .get()
                  .GetDesc()
                  .irradiance,
              originalGi);
    Request();
    EXPECT_EQ(bake->Status().stage, duct::editor::LightingBakeStage::Reflections);
    ASSERT_NO_FATAL_FAILURE(finish(false));
    EXPECT_EQ(scene.resources
                  .Get(std::get<duct::resource::Handle<duct::resource::IrradianceVolumeResource>>(
                      *bake->IrradianceForFrame()))
                  .Unwrap()
                  .get()
                  .GetDesc()
                  .irradiance,
              originalGi);
    // Both final stages already match. An unchanged incremental request must not start capture.
    const auto freshGi = bake->IrradianceForFrame();
    Request();
    EXPECT_EQ(bake->Status().phase, duct::editor::LightingBakePhase::Idle);
    EXPECT_EQ(bake->StatusText(), "Up to date.");
    EXPECT_FALSE(bake->HasWork());
    EXPECT_EQ(bake->Capture(), nullptr);
    EXPECT_EQ(bake->IrradianceForFrame(), freshGi);
    bake->SetAutoPreview(true);
    auto next = after;
    next.position.z += .1F;
    ASSERT_TRUE(commands
                    .Execute(std::make_unique<duct::editor_documents::SetTransformCommand>(
                                 *scene.scene.GetSceneId(probeEntities[0]), after, next),
                             document->CommandContext())
                    .IsOk());
    ASSERT_TRUE(bake->Observe(editorRequest, false, projectAssets).IsOk());
    EXPECT_EQ(bake->Status().stage, duct::editor::LightingBakeStage::Reflections);
    ASSERT_NO_FATAL_FAILURE(finish(false));
    ASSERT_NO_FATAL_FAILURE(EditSource());
    ASSERT_TRUE(bake->Observe(editorRequest, false, projectAssets).IsOk());
    EXPECT_EQ(bake->Status().stage, duct::editor::LightingBakeStage::IrradiancePreview);
    ASSERT_NO_FATAL_FAILURE(finish(true));
}

TEST_F(ForwardReflectionBake, StageFreshnessSurvivesReopenWithoutChangingSceneOrUndoFormats) {
    const auto volumeEntity = scene.scene.CreateEntity().Unwrap();
    ASSERT_TRUE(scene.world.AddComponent<duct::scene::IrradianceVolume>(volumeEntity).IsOk());
    ASSERT_NO_FATAL_FAILURE(UseProjectSource());
    ASSERT_TRUE(bake->Observe(editorRequest, false, projectAssets).IsOk());
    bake->Bake();
    ASSERT_TRUE(bake->Observe(editorRequest, false, projectAssets).IsOk());
    for (int frame = 0;
         frame < 240 && bake->Status().phase != duct::editor::LightingBakePhase::Complete;
         ++frame) {
        ASSERT_TRUE(bake->Poll().IsOk());
        auto image = Draw();
        ASSERT_TRUE(image.IsOk()) << duct::FormatError(image.GetError());
    }
    ASSERT_EQ(bake->Status().phase, duct::editor::LightingBakePhase::Complete);
    ASSERT_NO_FATAL_FAILURE(PublishFinal());
    ASSERT_TRUE(bake->Observe(editorRequest, false, projectAssets).IsOk());
    ASSERT_TRUE(bake->Status().published);
    ASSERT_TRUE(document->Save().IsOk());
    const auto sourceSequence = commands.SourceEditSequence();
    ASSERT_TRUE(bake->Shutdown().IsOk());
    bake.reset();
    ++generation;
    CreateDocument();
    ASSERT_TRUE(bake->Observe(editorRequest, false, projectAssets).IsOk());
    EXPECT_TRUE(bake->StatusText().empty());
    EXPECT_FALSE(bake->HasWork());
    EXPECT_EQ(commands.SourceEditSequence(), sourceSequence);
    bake->Bake();
    ASSERT_TRUE(bake->Observe(editorRequest, false, projectAssets).IsOk());
    EXPECT_EQ(bake->StatusText(), "Up to date.");
    EXPECT_FALSE(bake->HasWork());
    EXPECT_EQ(bake->Capture(), nullptr);
    const auto before = *scene.world.TryGetComponent<duct::scene::Transform>(probeEntities[0]);
    auto after = before;
    after.position.x += .1F;
    ASSERT_TRUE(commands
                    .Execute(std::make_unique<duct::editor_documents::SetTransformCommand>(
                                 *scene.scene.GetSceneId(probeEntities[0]), before, after),
                             document->CommandContext())
                    .IsOk());
    ASSERT_TRUE(bake->Observe(editorRequest, false, projectAssets).IsOk());
    EXPECT_EQ(bake->StatusText(), "Reflections out of date");
    Request();
    EXPECT_EQ(bake->Status().stage, duct::editor::LightingBakeStage::Reflections);
    const auto views = bake->Capture()->NextViews();
    ASSERT_TRUE(views.IsOk());
    ASSERT_FALSE(views.Unwrap().empty());
    EXPECT_TRUE(views.Unwrap().front().request.irradianceVolume);
}

TEST_F(ForwardReflectionBake, DeletedGiAuthorIsNotReusedByReflectionAndUndoRestoresIt) {
    using namespace duct;
    const AssetId white{0x7ba5, 1};
    RegisterMaterial(scene.resources, scene.assets, white, "/capture/gi_delete_white", {1, 1, 1, 1},
                     MaterialAlphaMode::Opaque, true);
    auto* walls = scene.world.TryGetComponent<scene::MeshRenderer>(room);
    ASSERT_NE(walls, nullptr);
    for (auto& material : walls->materials)
        material.assetId = white;
    ASSERT_TRUE(bake->Observe(editorRequest, false, projectAssets).IsOk());
    Request();
    ASSERT_NO_FATAL_FAILURE(Complete());
    const auto baseline = bake->CompleteResources();
    const std::vector<resource::ReflectionProbeData> withoutGi(baseline.begin(), baseline.end());
    ASSERT_FALSE(withoutGi.empty());
    ASSERT_TRUE(bake->Shutdown().IsOk());
    bake = std::make_unique<editor::LightingBake>(scene.resources, scene.assets,
                                                  *setup.context.gpuRuntime, *scene.runtime,
                                                  scene.Jobs(), &documentResources);
    ASSERT_TRUE(bake->InitializeShaders(*scene.shaderLibrary).IsOk());
    const auto author = scene.scene.CreateEntity().Unwrap();
    const auto id = *scene.scene.GetSceneId(author);
    auto& component = scene.world.AddComponent<scene::IrradianceVolume>(author).Unwrap().get();
    component.spacing = 8;
    ASSERT_TRUE(scene.scene.SetTransform(author, {.scale = {8, 8, 8}}).IsOk());
    const AssetId asset{0x7ba5, 2};
    auto data = tests::MakeUniformIrradianceVolume(
        id, resource::MakeIrradianceGrid({{-4, -4, -4}, {4, 4, 4}}, 8).Unwrap(),
        {math::kPi, math::kPi, math::kPi});
    const auto registeredGi = scene.resources.RegisterLoaded(
        "/capture/gi_delete.ductirradiance", resource::IrradianceVolumeResource{std::move(data)});
    ASSERT_TRUE(registeredGi.IsOk());
    ASSERT_TRUE(
        scene.assets
            .RegisterAsset(asset, "/capture/gi_delete.ductirradiance",
                           resource::Traits<resource::IrradianceVolumeResource>::GetTypeHash())
            .IsOk());
    component.irradiance.assetId = asset;
    // A Bake now recomputes GI when no live Preview checkpoint exists. Keep the independent
    // known-GI radiance positive control on the actual reflection capture consumer, not on a
    // promise that Bake leaves this authored atlas untouched.
    scene::ComputeWorldTransforms transforms(scene.world);
    CapturedHdrFaces knownGiFaces(*setup.context.gpuRuntime, 4);
    const auto loadedGi = registeredGi.Unwrap();
    auto direct = render_runtime::HdrCubeCapture::Create(
        *setup.context.gpuRuntime, *scene.runtime,
        {.world = &scene.world, .sceneWorld = &scene.scene, .computeWorldTransforms = &transforms},
        std::array{float3{}}, 4, {"gi_delete_positive"}, .05F, 20,
        {.viewsPerFrame = 6,
         .irradianceVolume =
             std::make_shared<const scene_renderer::RenderIrradianceVolume>(loadedGi),
         .gpuFace = [&](frame_graph::Graph& graph, rhi::FrameResourceContext,
                        rhi::GpuRetirementToken, std::size_t, std::uint32_t face,
                        frame_graph::ResourceHandle image) {
             return knownGiFaces.Append(graph, face, image);
         }});
    ASSERT_TRUE(direct.IsOk());
    auto directCapture = std::move(direct).Unwrap();
    auto directFrame = RenderAndReadViewport(
        *setup.context.platform, Device(), setup.context.primaryPresentationTarget, *scene.runtime,
        *scene.lifecycle, camera, {}, Views(), directCapture.get());
    ASSERT_TRUE(directFrame.IsOk());
    ASSERT_TRUE(directCapture->Poll().IsOk());
    ASSERT_TRUE(directCapture->IsComplete());
    ASSERT_TRUE(directCapture->Shutdown().IsOk());
    auto knownGi = knownGiFaces.Read();
    ASSERT_TRUE(knownGi.IsOk());
    float knownGiEnergy = 0;
    for (const auto& face : knownGi.Unwrap().faces)
        for (const auto& pixel : face)
            knownGiEnergy = (std::max)({knownGiEnergy, pixel.x, pixel.y, pixel.z});
    const auto startCapture = [&] {
        Request();
        AdvanceUntil([&] {
            return bake->Capture() &&
                   bake->Status().stage == editor::LightingBakeStage::Reflections;
        });
    };
    ASSERT_TRUE(bake->Observe(editorRequest, false, projectAssets).IsOk());
    ASSERT_NO_FATAL_FAILURE(startCapture());
    ASSERT_EQ(bake->Status().stage, editor::LightingBakeStage::Reflections);
    ASSERT_NO_FATAL_FAILURE(Complete());
    const auto captured = bake->CompleteResources();
    const std::vector<resource::ReflectionProbeData> before(captured.begin(), captured.end());
    ASSERT_FALSE(before.empty());
    const auto energy = [](const auto& desc) {
        float maximum = 0;
        for (std::size_t texel = 0; texel < desc.pixels.size(); texel += 8)
            for (std::size_t channel = 0; channel < 3; ++channel) {
                std::uint16_t bits;
                std::memcpy(&bits, desc.pixels.data() + texel + channel * 2, 2);
                maximum = (std::max)(maximum, math::HalfBitsToFloat(bits));
            }
        return maximum;
    };
    EXPECT_GT(knownGiEnergy, energy(*withoutGi.front()) + .1F);

    auto deletion = editor_documents::DeleteEntityCommand::Create(scene.scene, id);
    ASSERT_TRUE(deletion.IsOk());
    ASSERT_TRUE(commands.Execute(std::move(deletion).Unwrap(), document->CommandContext()).IsOk());
    ASSERT_TRUE(bake->Observe(editorRequest, false, projectAssets).IsOk());
    ASSERT_FALSE(bake->IrradianceForFrame());
    ASSERT_NO_FATAL_FAILURE(startCapture());
    ASSERT_EQ(bake->Status().stage, editor::LightingBakeStage::Reflections);
    auto views = bake->Capture()->NextViews();
    ASSERT_TRUE(views.IsOk());
    ASSERT_FALSE(views.Unwrap().empty());
    ASSERT_FALSE(views.Unwrap().front().request.irradianceVolume);
    ASSERT_NO_FATAL_FAILURE(Complete());
    const auto deleted = bake->CompleteResources();
    ASSERT_EQ(deleted.size(), withoutGi.size());
    for (std::size_t probe = 0; probe < deleted.size(); ++probe)
        EXPECT_EQ(deleted[probe]->pixels, withoutGi[probe]->pixels);
    ASSERT_TRUE(commands.Undo(document->CommandContext()).IsOk());
    ASSERT_TRUE(bake->Observe(editorRequest, false, projectAssets).IsOk());
    ASSERT_NO_FATAL_FAILURE(startCapture());
    views = bake->Capture()->NextViews();
    ASSERT_TRUE(views.IsOk());
    ASSERT_FALSE(views.Unwrap().empty());
    ASSERT_TRUE(views.Unwrap().front().request.irradianceVolume);
    ASSERT_NO_FATAL_FAILURE(Complete());
    ASSERT_EQ(bake->CompleteResources().size(), before.size());
    for (std::size_t probe = 0; probe < before.size(); ++probe)
        EXPECT_EQ(bake->CompleteResources()[probe]->pixels, before[probe]->pixels);
    ASSERT_TRUE(commands.Redo(document->CommandContext()).IsOk());
    const auto replacement = scene.scene.CreateEntity().Unwrap();
    ASSERT_NE(*scene.scene.GetSceneId(replacement), id);
    ASSERT_TRUE(scene.world.AddComponent<scene::IrradianceVolume>(replacement).IsOk());
    ASSERT_TRUE(bake->Observe(editorRequest, false, projectAssets).IsOk());
    ASSERT_FALSE(bake->IrradianceForFrame());
    ASSERT_NO_FATAL_FAILURE(Request());
    EXPECT_EQ(bake->Status().stage, editor::LightingBakeStage::IrradiancePreview);
    bake->Cancel();
}

TEST_F(ForwardReflectionBake, NonPhysicalCommandsDoNotStopAutoWorkOrStaleCompletePreview) {
    using namespace duct;
    const auto light = scene.scene.CreateEntity().Unwrap();
    ASSERT_TRUE(scene.world.AddComponent<scene::DirectionalLight>(light).IsOk());
    ASSERT_TRUE(bake->Observe(editorRequest, false, projectAssets).IsOk());
    bake->SetAutoPreview(true);
    EditSource(); // A physical command starts automatic work, without a manual save intent.
    ASSERT_TRUE(bake->Observe(editorRequest, false, projectAssets).IsOk());
    ASSERT_TRUE(bake->HasWork());
    ASSERT_TRUE(Draw().IsOk());
    const auto started = bake->BakeStartedNs();
    ASSERT_TRUE(started.has_value());
    ASSERT_TRUE(commands
                    .Execute(std::make_unique<editor_documents::RenameEntityCommand>(
                                 *scene.scene.GetSceneId(room), scene.scene.GetName(room),
                                 "Renamed while baking"),
                             document->CommandContext())
                    .IsOk());
    ASSERT_TRUE(bake->Observe(editorRequest, false, projectAssets).IsOk());
    ASSERT_TRUE(bake->HasWork());
    EXPECT_EQ(bake->BakeStartedNs(), started);
    const auto original = *scene.world.TryGetComponent<scene::Transform>(light);
    auto translated = original;
    translated.position = {4, -2, 7};
    translated.scale = {2, 3, 4};
    ASSERT_TRUE(commands
                    .Execute(std::make_unique<editor_documents::SetTransformCommand>(
                                 *scene.scene.GetSceneId(light), original, translated),
                             document->CommandContext())
                    .IsOk());
    ASSERT_TRUE(bake->Observe(editorRequest, false, projectAssets).IsOk());
    ASSERT_TRUE(bake->HasWork());
    EXPECT_EQ(bake->BakeStartedNs(), started);
    ASSERT_TRUE(commands.Undo(document->CommandContext()).IsOk());
    ASSERT_TRUE(bake->Observe(editorRequest, false, projectAssets).IsOk());
    ASSERT_TRUE(bake->HasWork());
    ASSERT_TRUE(commands.Redo(document->CommandContext()).IsOk());
    ASSERT_TRUE(bake->Observe(editorRequest, false, projectAssets).IsOk());
    ASSERT_TRUE(bake->HasWork());
    ASSERT_NO_FATAL_FAILURE(Complete());
    ASSERT_EQ(bake->Status().preview, editor::LightingPreviewValidity::Current);
    const auto complete = bake->PreviewForFrame().Unwrap();
    ASSERT_TRUE(complete);
    ASSERT_TRUE(commands
                    .Execute(std::make_unique<editor_documents::RenameEntityCommand>(
                                 *scene.scene.GetSceneId(room), scene.scene.GetName(room),
                                 "Renamed complete preview"),
                             document->CommandContext())
                    .IsOk());
    for (int command = 0; command < 3; ++command) {
        ASSERT_TRUE(bake->Observe(editorRequest, false, projectAssets).IsOk());
        EXPECT_FALSE(bake->HasWork());
        EXPECT_EQ(bake->Status().preview, editor::LightingPreviewValidity::Current);
        EXPECT_EQ(bake->PreviewForFrame().Unwrap(), complete);
        if (command == 0)
            ASSERT_TRUE(commands.Undo(document->CommandContext()).IsOk());
        else if (command == 1)
            ASSERT_TRUE(commands.Redo(document->CommandContext()).IsOk());
    }
    EditSource();
    ASSERT_TRUE(bake->Observe(editorRequest, false, projectAssets).IsOk());
    ASSERT_TRUE(bake->HasWork()); // A real physical change still queues automatic work.
    bake->SetAutoPreview(false);
    bake->Cancel();
}

TEST_F(ForwardReflectionBake, StatusUsesExactInvalidFailureQueuedAndCancelledText) {
    ASSERT_TRUE(bake->Observe(editorRequest, false, projectAssets).IsOk());
    const auto firstId = *scene.scene.GetSceneId(probeEntities[0]);
    auto transform = *scene.world.TryGetComponent<duct::scene::Transform>(probeEntities[0]);
    transform.scale = {};
    ASSERT_TRUE(scene.scene.SetTransform(probeEntities[0], transform).IsOk());
    auto* second = scene.world.TryGetComponent<duct::scene::ReflectionProbe>(probeEntities[1]);
    second->captureOffset = {1, 0, 0};
    ASSERT_TRUE(bake->Observe(editorRequest, false, projectAssets).IsOk());
    EXPECT_EQ(bake->ProbeText(firstId), "Box size must be positive");
    EXPECT_EQ(bake->ProbeText(*scene.scene.GetSceneId(probeEntities[1])),
              "Capture point outside box");
    EXPECT_TRUE(bake->StatusText().empty());
    transform.scale = {1, 1, 1};
    ASSERT_TRUE(scene.scene.SetTransform(probeEntities[0], transform).IsOk());
    second->captureOffset = {};
    ASSERT_TRUE(bake->Observe(editorRequest, false, projectAssets).IsOk());
    bake->Fail(duct::Error{ErrorCode::OutOfMemory, "Fixture allocation failure",
                           duct::ErrorSubsystem::Rendering}
                   .WithContext("Publishing fixture"));
    ASSERT_TRUE(bake->Observe(editorRequest, false, projectAssets).IsOk());
    EXPECT_EQ(bake->ProbeText(firstId), "Not baked · Failed");
    EXPECT_EQ(bake->StatusText(), "Reflections not baked");
    EXPECT_EQ(bake->ActivityText(), "Failed");
    EXPECT_EQ(bake->TakeFeedback(), "Lighting bake failed: Fixture allocation failure");
    const auto logs = duct::log::SnapshotRecentEntries();
    EXPECT_TRUE(std::ranges::any_of(logs.entries, [](const auto& entry) {
        return entry.entry.level == duct::log::Level::Warn &&
               entry.entry.message.find("Fixture allocation failure") != std::string::npos &&
               entry.entry.detail.find("Publishing fixture") != std::string::npos;
    }));
    // A derived reflection output is never a source asset, even after failure.
    bake->NotifyAssetsChanged(std::array{AssetId{0x3344, 99}});
    ASSERT_TRUE(bake->Observe(editorRequest, false, projectAssets).IsOk());
    EXPECT_EQ(bake->ActivityText(), "Failed");
    EXPECT_TRUE(bake->TakeFeedback().empty());
    bake->Bake();
    bake->Bake(); // The public command ignores reentry while queued.
    ASSERT_TRUE(bake->Observe(editorRequest, true, projectAssets).IsOk());
    ASSERT_EQ(bake->Status().phase, duct::editor::LightingBakePhase::Queued);
    EXPECT_EQ(bake->Capture(), nullptr);
    EXPECT_EQ(bake->ProbeText(firstId), "Not baked · Queued");
    EXPECT_EQ(bake->StatusText(), "Reflections not baked");
    EXPECT_EQ(bake->ActivityText(), "Queued");
    bake->Cancel();
    EXPECT_EQ(bake->ProbeText(firstId), "Not baked · Cancelled");
    EXPECT_EQ(bake->StatusText(), "Reflections not baked");
    EXPECT_EQ(bake->ActivityText(), "Cancelled");
}

TEST_F(ForwardReflectionBake, AutoPolicyWaitsForGestureAndManualIntentSurvivesEditsUntilCancel) {
    ASSERT_NO_FATAL_FAILURE(UseProjectSource());
    ASSERT_TRUE(bake->Observe(editorRequest, false, projectAssets).IsOk());
    EXPECT_FALSE(bake->AutoPreview());
    EXPECT_FALSE(bake->HasWork());
    EXPECT_EQ(bake->ProbeText(*scene.scene.GetSceneId(probeEntities[0])), "Not baked");
    EXPECT_EQ(bake->StatusText(), "Reflections not baked");
    const auto editSource = [&](const char*) {
        const auto before = *scene.world.TryGetComponent<duct::scene::Transform>(room);
        auto after = before;
        after.position.x += .01F;
        ASSERT_TRUE(commands
                        .Execute(std::make_unique<duct::editor_documents::SetTransformCommand>(
                                     *scene.scene.GetSceneId(room), before, after),
                                 document->CommandContext())
                        .IsOk());
    };
    bake->SetAutoPreview(false);
    editSource("Auto disabled");
    ASSERT_TRUE(bake->Observe(editorRequest, false, projectAssets).IsOk());
    EXPECT_FALSE(bake->HasWork());
    EXPECT_EQ(bake->Capture(), nullptr);
    bake->SetAutoPreview(true);
    editSource("Dragging");
    ASSERT_TRUE(bake->Observe(editorRequest, true, projectAssets).IsOk());
    EXPECT_EQ(bake->Status().phase, duct::editor::LightingBakePhase::Idle);
    EXPECT_FALSE(bake->HasWork());
    EXPECT_TRUE(bake->ActivityText().empty());
    bake->SetAutoPreview(false); // Turning it off before release must remove the auto request.
    ASSERT_TRUE(bake->Observe(editorRequest, false, projectAssets).IsOk());
    EXPECT_EQ(bake->Capture(), nullptr);
    bake->SetAutoPreview(true);
    editSource("Dragging again");
    ASSERT_TRUE(bake->Observe(editorRequest, true, projectAssets).IsOk());
    EXPECT_FALSE(bake->HasWork());
    ASSERT_TRUE(bake->Observe(editorRequest, false, projectAssets).IsOk());
    EXPECT_EQ(bake->Status().phase, duct::editor::LightingBakePhase::Capturing);
    EXPECT_EQ(bake->ProbeText(*scene.scene.GetSceneId(probeEntities[0])), "Not baked · Baking 1/4");
    EXPECT_EQ(bake->StatusText(), "Reflections 0/2");
    bake->Cancel();
    EXPECT_EQ(bake->TakeFeedback(), "Lighting bake cancelled");
    ASSERT_TRUE(bake->Observe(editorRequest, false, projectAssets).IsOk());
    EXPECT_FALSE(bake->HasWork());
    EXPECT_EQ(bake->ActivityText(), "Cancelled");
    // Cancelled/failed work must still recover on an actual source-asset reload.
    bake->NotifyAssetsChanged(std::array{kRoomMeshId});
    ASSERT_TRUE(bake->Observe(editorRequest, true, projectAssets).IsOk());
    EXPECT_EQ(bake->Status().phase, duct::editor::LightingBakePhase::Idle);
    EXPECT_FALSE(bake->HasWork());
    ASSERT_TRUE(bake->Observe(editorRequest, false, projectAssets).IsOk());
    EXPECT_EQ(bake->Status().phase, duct::editor::LightingBakePhase::Capturing);
    bake->Cancel();
    ASSERT_TRUE(bake->Observe(editorRequest, false, projectAssets).IsOk());
    bake->SetAutoPreview(false);
    bake->Bake();
    editSource("Manual intent survives editing");
    ASSERT_TRUE(bake->Observe(editorRequest, true, projectAssets).IsOk());
    EXPECT_TRUE(bake->HasWork()); // Explicit pending intent can be cancelled during the gesture.
    ASSERT_TRUE(bake->Observe(editorRequest, false, projectAssets).IsOk());
    EXPECT_EQ(bake->Status().phase, duct::editor::LightingBakePhase::Capturing);
    bake->Cancel();
    editSource("Cancel clears intent");
    ASSERT_TRUE(bake->Observe(editorRequest, false, projectAssets).IsOk());
    EXPECT_FALSE(bake->HasWork());
}

TEST_F(ForwardReflectionBake, NoProbeSceneStaysIdleWithoutStartingCapture) {
    for (auto entity : probeEntities) {
        ASSERT_TRUE(scene.world.RemoveComponent<duct::scene::ReflectionProbe>(entity).IsOk());
    }
    ASSERT_TRUE(bake->Observe(editorRequest, false, projectAssets).IsOk());
    Request();
    EXPECT_EQ(bake->Status().phase, duct::editor::LightingBakePhase::Idle);
    EXPECT_EQ(bake->Capture(), nullptr);
    EXPECT_TRUE(bake->CompleteResources().empty());
    EXPECT_TRUE(bake->StatusText().empty());
}

TEST_F(ForwardReflectionBake, AllNonfiniteProbesAreInvalidWithoutWorkOrStatusSegment) {
    for (auto entity : probeEntities) {
        scene.world.TryGetComponent<duct::scene::ReflectionProbe>(entity)->captureOffset.x =
            std::numeric_limits<float>::infinity();
    }
    ASSERT_TRUE(bake->Observe(editorRequest, false, projectAssets).IsOk());
    Request();
    EXPECT_EQ(bake->Status().phase, duct::editor::LightingBakePhase::Idle);
    EXPECT_EQ(bake->Capture(), nullptr);
    EXPECT_TRUE(bake->CompleteResources().empty());
    EXPECT_TRUE(bake->StatusText().empty());
    EXPECT_EQ(bake->Status().invalidProbes.size(), 2U);
    EXPECT_EQ(bake->ProbeText(*scene.scene.GetSceneId(probeEntities[0])), "Invalid value");
}

TEST_F(ForwardReflectionBake, SourceEditDiscardsEarlierGpuRefinementAndKeepsLastCompletePreview) {
    ASSERT_NO_FATAL_FAILURE(Request());
    ASSERT_NO_FATAL_FAILURE(Low());
    EditSource();
    ASSERT_TRUE(bake->Poll().IsOk());
    ExpectRetained(duct::editor::LightingPreviewValidity::Stale);
}

TEST_F(ForwardReflectionBake, SourceAssetVersionDiscardsOldRefinement) {
    ASSERT_NO_FATAL_FAILURE(Request());
    ASSERT_NO_FATAL_FAILURE(Low());
    ASSERT_TRUE(scene.assets.Unregister(kRoomMeshId).IsOk());
    ASSERT_TRUE(scene.assets
                    .RegisterAsset(kRoomMeshId, "/capture/reimported-room",
                                   duct::resource::Traits<MeshResource>::GetTypeHash())
                    .IsOk());
    ASSERT_TRUE(bake->Poll().IsOk());
    ExpectRetained(duct::editor::LightingPreviewValidity::Stale);
}

TEST_F(ForwardReflectionBake, ReplacedDocumentIsCheckedBeforeBorrowedSourceAccess) {
    ASSERT_NO_FATAL_FAILURE(Request());
    ASSERT_NO_FATAL_FAILURE(Low());
    ++generation;
    document.reset();
    ASSERT_TRUE(bake->Poll().IsOk());
    ExpectRetained(duct::editor::LightingPreviewValidity::Stale);
}

TEST_F(ForwardReflectionBake, ActiveRequestRejectsReplacementBeforeDocumentDestruction) {
    ASSERT_NO_FATAL_FAILURE(Request());
    ASSERT_NO_FATAL_FAILURE(Low());
    ASSERT_TRUE(bake->Request(editorRequest).IsErr());
    ++generation;
    document.reset();
    ASSERT_TRUE(bake->Poll().IsOk());
    ASSERT_NO_FATAL_FAILURE(AdvanceUntil([&] { return !bake->HasWork(); }));
    ExpectRetained(duct::editor::LightingPreviewValidity::Stale);
    EXPECT_EQ(bake->Capture(), nullptr);
}

TEST_F(ForwardReflectionBake, CancellationKeepsLastCompletePreview) {
    ASSERT_NO_FATAL_FAILURE(Request());
    ASSERT_NO_FATAL_FAILURE(Low());
    bake->Cancel();
    ExpectRetained(duct::editor::LightingPreviewValidity::Current);
}

TEST_F(ForwardReflectionBake, ReportedUploadFailureKeepsLastCompletePreview) {
    ASSERT_NO_FATAL_FAILURE(Request());
    ASSERT_NO_FATAL_FAILURE(Low());
    bake->Fail(duct::Error{ErrorCode::OutOfMemory, "Reported preview failure",
                           duct::ErrorSubsystem::Rendering});
    EXPECT_EQ(bake->Status().phase, duct::editor::LightingBakePhase::Failed);
    ExpectRetained(duct::editor::LightingPreviewValidity::Current);
}

TEST_F(ForwardReflectionBake, SourceEditAfterGpuUploadCannotPublishOldSnapshot) {
    ASSERT_NO_FATAL_FAILURE(Request());
    ASSERT_NO_FATAL_FAILURE(Low());
    ASSERT_NO_FATAL_FAILURE(AdvanceUntil(
        [&] { return bake->Status().phase == duct::editor::LightingBakePhase::Uploading; }));
    auto image = Draw([&] { EditSource(); });
    EXPECT_TRUE(image.IsErr());
    ASSERT_TRUE(bake->Poll().IsOk());
    ExpectRetained(duct::editor::LightingPreviewValidity::Stale);
}

TEST_F(ForwardReflectionBake, EditingACompleteBakeMarksStaleWithoutUserCancellation) {
    ASSERT_TRUE(bake->Observe(editorRequest, false, projectAssets).IsOk());
    ASSERT_NO_FATAL_FAILURE(Request());
    ASSERT_NO_FATAL_FAILURE(Low());
    ASSERT_NO_FATAL_FAILURE(Complete());
    const auto lastComplete = bake->PreviewForFrame().Unwrap();
    EditSource();
    ASSERT_TRUE(bake->Observe(editorRequest, false, projectAssets).IsOk());
    EXPECT_EQ(bake->Status().phase, duct::editor::LightingBakePhase::Complete);
    EXPECT_EQ(bake->Status().preview, duct::editor::LightingPreviewValidity::Stale);
    EXPECT_FALSE(bake->HasWork());
    EXPECT_EQ(bake->PreviewForFrame().Unwrap(), lastComplete);
}

TEST_F(ForwardReflectionBake, PublicationAssociationWaitsForInspectorGestureAndRemainsOneUndo) {
    ASSERT_NO_FATAL_FAILURE(UseProjectSource());
    ASSERT_NO_FATAL_FAILURE(PublishUnassociatedResult());
    const auto sourceSequence = commands.SourceEditSequence();
    const duct::editor_framework::CommandMergeKey gesture{42};
    ASSERT_TRUE(commands.BeginMergeGesture(gesture).IsOk());
    ASSERT_TRUE(bake->Observe(editorRequest, true, projectAssets).IsOk());
    EXPECT_EQ(bake->Status().phase, duct::editor::LightingBakePhase::Complete)
        << bake->Status().diagnostic;
    EXPECT_TRUE(bake->Status().saving);
    EXPECT_EQ(commands.GetUndoCursor(), 0U);
    for (auto entity : probeEntities) {
        EXPECT_TRUE(
            scene.world.TryGetComponent<duct::scene::ReflectionProbe>(entity)->reflection.IsNull());
        EXPECT_EQ(bake->ProbeText(*scene.scene.GetSceneId(entity)), "Not saved · Saving");
    }
    ASSERT_TRUE(commands.CancelMergeGesture(gesture, document->CommandContext()).IsOk());
    ASSERT_TRUE(bake->Observe(editorRequest, false, projectAssets).IsOk());
    EXPECT_FALSE(bake->HasWork());
    EXPECT_EQ(commands.SourceEditSequence(), sourceSequence);
    EXPECT_EQ(commands.GetUndoCursor(), 1U);
    for (auto entity : probeEntities)
        EXPECT_EQ(bake->ProbeText(*scene.scene.GetSceneId(entity)), "Baked");
    ASSERT_TRUE(commands.Undo(document->CommandContext()).IsOk());
    for (auto entity : probeEntities)
        EXPECT_TRUE(
            scene.world.TryGetComponent<duct::scene::ReflectionProbe>(entity)->reflection.IsNull());
}

TEST_F(ForwardReflectionBake, AutoPreviewAfterSaveAsNeverPublishesEvenWithLinkedResults) {
    ASSERT_NO_FATAL_FAILURE(UseProjectSource());
    bake->SetAutoPreview(true);
    ASSERT_NO_FATAL_FAILURE(PublishUnassociatedResult());
    ASSERT_TRUE(bake->Observe(editorRequest, false, projectAssets).IsOk());
    const auto originalScene = document->Source().sourceAssetId;
    std::vector<AssetId> originalResults;
    for (auto entity : probeEntities)
        originalResults.push_back(
            scene.world.TryGetComponent<duct::scene::ReflectionProbe>(entity)->reflection.assetId);
    ASSERT_TRUE(document->SaveAs(projectDirectory->Subpath("Content/Copy.ductscene")).IsOk());
    ASSERT_NE(document->Source().sourceAssetId, originalScene);
    ASSERT_NO_FATAL_FAILURE(SettleAssets());
    ASSERT_TRUE(bake->Observe(editorRequest, false, projectAssets).IsOk());
    EXPECT_FALSE(bake->HasWork());
    ASSERT_NO_FATAL_FAILURE(EditSource("Changed copy"));
    ASSERT_TRUE(bake->Observe(editorRequest, false, projectAssets).IsOk());
    ASSERT_NO_FATAL_FAILURE(Complete());
    const auto undoCursor = commands.GetUndoCursor();
    const duct::editor_framework::CommandMergeKey gesture{42};
    ASSERT_TRUE(commands.BeginMergeGesture(gesture).IsOk());
    ASSERT_TRUE(bake->Observe(editorRequest, true, projectAssets).IsOk());
    EXPECT_EQ(bake->Status().phase, duct::editor::LightingBakePhase::Complete)
        << bake->Status().diagnostic;
    EXPECT_FALSE(bake->Status().saving);
    EXPECT_EQ(commands.GetUndoCursor(), undoCursor);
    ASSERT_TRUE(commands.CommitMergeGesture(gesture).IsOk());
    ASSERT_TRUE(bake->Observe(editorRequest, false, projectAssets).IsOk());
    EXPECT_FALSE(bake->HasWork());
    EXPECT_EQ(commands.GetUndoCursor(), undoCursor);
    for (std::size_t index = 0; index < probeEntities.size(); ++index) {
        const auto entity = probeEntities[index];
        EXPECT_EQ(
            scene.world.TryGetComponent<duct::scene::ReflectionProbe>(entity)->reflection.assetId,
            originalResults[index]);
        EXPECT_EQ(bake->ProbeText(*scene.scene.GetSceneId(entity)), "Preview");
    }
}

TEST_F(ForwardReflectionBake, NonPhysicalDeferredEditKeepsCaptureProvenanceAndAssociatesOnce) {
    ASSERT_NO_FATAL_FAILURE(UseProjectSource());
    ASSERT_NO_FATAL_FAILURE(PublishUnassociatedResult());
    const auto capturedRevision = document->SourceRevision().Unwrap();
    const duct::editor_framework::CommandMergeKey gesture{42};
    ASSERT_TRUE(commands.BeginMergeGesture(gesture).IsOk());
    ASSERT_TRUE(bake->Observe(editorRequest, true, projectAssets).IsOk());
    ASSERT_TRUE(
        commands
            .Execute(std::make_unique<duct::editor_documents::RenameEntityCommand>(
                         *scene.scene.GetSceneId(room), scene.scene.GetName(room), "Latest room"),
                     document->CommandContext(), gesture)
            .IsOk());
    ASSERT_TRUE(bake->Observe(editorRequest, true, projectAssets).IsOk());
    for (auto entity : probeEntities)
        EXPECT_TRUE(
            scene.world.TryGetComponent<duct::scene::ReflectionProbe>(entity)->reflection.IsNull());
    ASSERT_TRUE(commands.CommitMergeGesture(gesture).IsOk());
    ASSERT_TRUE(bake->Observe(editorRequest, false, projectAssets).IsOk());
    EXPECT_NE(document->SourceRevision().Unwrap(), capturedRevision);
    EXPECT_EQ(bake->Status().phase, duct::editor::LightingBakePhase::Complete);
    EXPECT_FALSE(bake->HasWork());
    EXPECT_EQ(commands.GetUndoCursor(), 2U); // Source edit and one result association.
    for (auto entity : probeEntities) {
        EXPECT_EQ(bake->ProbeText(*scene.scene.GetSceneId(entity)), "Baked");
        const auto& ref =
            scene.world.TryGetComponent<duct::scene::ReflectionProbe>(entity)->reflection;
        auto loaded = scene.resources.Load<duct::resource::ReflectionProbeResource>(
            scene.assets.GetPath(ref.assetId).Unwrap());
        ASSERT_TRUE(loaded.IsOk());
        EXPECT_EQ(scene.resources.Get(loaded.Unwrap()).Unwrap().get().GetDesc().sourceSceneRevision,
                  capturedRevision);
    }
}

TEST_F(ForwardReflectionBake, BakeRetryAfterCommittedAdoptionFailureReusesItsOwnTargets) {
    using namespace duct;
    ASSERT_NO_FATAL_FAILURE(UseProjectSource());
    ASSERT_TRUE(bake->Observe(editorRequest, false, projectAssets).IsOk());
    bake->Bake();
    ASSERT_TRUE(bake->Observe(editorRequest, false, projectAssets).IsOk());
    ASSERT_NO_FATAL_FAILURE(Complete());
    ASSERT_TRUE(bake->Observe(editorRequest, false, projectAssets).IsOk());
    for (int frame = 0; frame < 80 && !projectAssets.IsScanning(); ++frame) {
        ASSERT_TRUE(bake->Poll().IsOk());
        ASSERT_TRUE(bake->Observe(editorRequest, false, projectAssets).IsOk());
        if (!projectAssets.IsScanning()) {
            auto rendered = Draw();
            ASSERT_TRUE(rendered.IsOk()) << rendered.GetError().Message();
        }
    }
    ASSERT_TRUE(projectAssets.IsScanning());
    const auto folder = projectDirectory->Subpath("Content/Room_Lighting");
    std::vector<std::pair<core::SceneEntityId, core::AssetId>> committed;
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
    while (committed.size() != probeEntities.size() &&
           std::chrono::steady_clock::now() < deadline) {
        committed.clear();
        std::error_code ec;
        for (std::filesystem::directory_iterator files(folder, ec), end; !ec && files != end;
             files.increment(ec)) {
            if (files->path().extension() != ".ductbake")
                continue;
            auto bytes = editor::ReadBinaryFile(files->path());
            auto metadata = asset_database::LoadSourceMeta(files->path());
            if (bytes.IsOk() && metadata.IsOk()) {
                auto recipe = asset_database::InspectLightingBakeRecipe(bytes.Unwrap());
                ASSERT_TRUE(recipe.IsOk());
                committed.emplace_back(recipe.Unwrap().entity, metadata.Unwrap().assetId);
            }
        }
        if (committed.size() != probeEntities.size())
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    ASSERT_EQ(committed.size(), probeEntities.size());
    const auto faulted = committed.front().second;
    ASSERT_TRUE(scene.assets
                    .RegisterAsset(faulted, "/wrong-bake-type",
                                   resource::Traits<resource::MeshResource>::GetTypeHash())
                    .IsOk());
    bool failed = false;
    while (projectAssets.IsScanning() && std::chrono::steady_clock::now() < deadline) {
        auto polled = projectAssets.Poll();
        failed |= polled.IsErr();
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    ASSERT_FALSE(projectAssets.IsScanning());
    ASSERT_TRUE(failed);
    EXPECT_EQ(projectAssets.OperationReceipt().commitState, editor::AssetCommitState::Committed);
    EXPECT_EQ(projectAssets.OperationReceipt().catalogState, editor::AssetCatalogState::Failed);
    ASSERT_TRUE(bake->Observe(editorRequest, false, projectAssets).IsOk());
    ASSERT_EQ(bake->Status().phase, editor::LightingBakePhase::Failed);
    ASSERT_TRUE(scene.assets.Unregister(faulted).IsOk());
    bake->Bake(); // No Refresh, reopen or caller-supplied old target.
    ASSERT_TRUE(bake->Observe(editorRequest, false, projectAssets).IsOk());
    ASSERT_NO_FATAL_FAILURE(Complete());
    ASSERT_NO_FATAL_FAILURE(PublishFinal());
    ASSERT_TRUE(bake->Observe(editorRequest, false, projectAssets).IsOk());
    EXPECT_FALSE(bake->HasWork());
    for (const auto& [entityId, assetId] : committed) {
        const auto entity = scene.scene.FindBySceneId(entityId);
        ASSERT_TRUE(entity);
        EXPECT_EQ(scene.world.TryGetComponent<scene::ReflectionProbe>(*entity)->reflection.assetId,
                  assetId);
        EXPECT_EQ(bake->ProbeText(entityId), "Baked");
    }
}

TEST_F(ForwardReflectionBake, ForeignBrokenRecipeDoesNotBlockOpeningOrPublishingTheCurrentScene) {
    using namespace duct;
    ASSERT_NO_FATAL_FAILURE(UseProjectSource());
    const auto path = projectDirectory->Subpath("Content/Other.ductscene");
    ASSERT_TRUE(io::WriteBinaryFileAtomic(path, savedScene).IsOk());
    ASSERT_TRUE(projectAssets.RegisterAuthoredSource(path).IsOk());
    ASSERT_NO_FATAL_FAILURE(SettleAssets());
    const auto otherScene = asset_database::LoadSourceMeta(path).Unwrap().assetId;
    const auto otherProbe = core::GenerateSceneEntityIdV4();
    auto otherTargets =
        projectAssets.PrepareLightingBakeTargets(otherScene, std::array{otherProbe});
    ASSERT_TRUE(otherTargets.IsOk());
    resource::ReflectionProbeResourceDesc black{.probeId = otherProbe,
                                                .size = 1,
                                                .mipLevels = 1,
                                                .pixels = std::vector<std::byte>(48),
                                                .sourceScene = otherScene,
                                                .sourceSceneRevision = "registered-other-scene"};
    auto published = projectAssets.PublishLightingBake(
        otherTargets.Unwrap(),
        {std::make_shared<const resource::ReflectionProbeResourceDesc>(std::move(black))}, 1);
    ASSERT_TRUE(published.IsOk());
    ASSERT_NO_FATAL_FAILURE(SettleAssets());
    const auto recipe = projectDirectory->Path() / otherTargets.Unwrap().front().sourcePath;
    ASSERT_TRUE(io::WriteTextFileAtomic(recipe, "{").IsOk());
    ASSERT_TRUE(projectAssets.Refresh().IsOk());
    ASSERT_NO_FATAL_FAILURE(SettleAssets());
    ASSERT_TRUE(bake->Observe(editorRequest, false, projectAssets).IsOk());
    bake->Bake();
    ASSERT_TRUE(bake->Observe(editorRequest, false, projectAssets).IsOk());
    ASSERT_NO_FATAL_FAILURE(Complete());
    ASSERT_NO_FATAL_FAILURE(PublishFinal());
    ASSERT_TRUE(bake->Observe(editorRequest, false, projectAssets).IsOk());
    for (const auto entity : probeEntities)
        EXPECT_EQ(bake->ProbeText(*scene.scene.GetSceneId(entity)), "Baked");
    const auto row = std::ranges::find(projectAssets.Snapshot()->bakedLighting,
                                       otherTargets.Unwrap().front().assetId,
                                       &editor::BakedLightingAsset::assetId);
    ASSERT_NE(row, projectAssets.Snapshot()->bakedLighting.end());
    EXPECT_FALSE(row->diagnostic.empty());
}

TEST_F(ForwardReflectionBake, CancelledDeferredAssociationDoesNotAttachResultsAfterGestureEnds) {
    ASSERT_NO_FATAL_FAILURE(UseProjectSource());
    ASSERT_NO_FATAL_FAILURE(PublishUnassociatedResult());
    const duct::editor_framework::CommandMergeKey gesture{42};
    ASSERT_TRUE(commands.BeginMergeGesture(gesture).IsOk());
    ASSERT_TRUE(bake->Observe(editorRequest, true, projectAssets).IsOk());
    bake->Cancel();
    ASSERT_TRUE(commands.CancelMergeGesture(gesture, document->CommandContext()).IsOk());
    ASSERT_TRUE(bake->Observe(editorRequest, false, projectAssets).IsOk());
    EXPECT_EQ(bake->Status().phase, duct::editor::LightingBakePhase::Cancelled);
    EXPECT_FALSE(bake->HasWork());
    EXPECT_EQ(commands.GetUndoCursor(), 0U);
    for (auto entity : probeEntities)
        EXPECT_TRUE(
            scene.world.TryGetComponent<duct::scene::ReflectionProbe>(entity)->reflection.IsNull());
}

TEST_F(ForwardReflectionBake, LinkedAutoPreviewNeverPublishesDuringUnchangedInspectorGesture) {
    ASSERT_NO_FATAL_FAILURE(UseProjectSource());
    bake->SetAutoPreview(true);
    ASSERT_NO_FATAL_FAILURE(PublishUnassociatedResult());
    ASSERT_TRUE(bake->Observe(editorRequest, false, projectAssets).IsOk());
    std::vector<AssetId> refs;
    for (auto entity : probeEntities)
        refs.push_back(
            scene.world.TryGetComponent<duct::scene::ReflectionProbe>(entity)->reflection.assetId);
    ASSERT_NO_FATAL_FAILURE(EditSource());
    ASSERT_TRUE(bake->Observe(editorRequest, false, projectAssets).IsOk());
    ASSERT_NO_FATAL_FAILURE(Complete());
    const auto undoCursor = commands.GetUndoCursor();
    const duct::editor_framework::CommandMergeKey gesture{42};
    ASSERT_TRUE(commands.BeginMergeGesture(gesture).IsOk());
    ASSERT_TRUE(bake->Observe(editorRequest, true, projectAssets).IsOk());
    EXPECT_FALSE(bake->HasWork());
    EXPECT_EQ(commands.GetUndoCursor(), undoCursor);
    for (std::size_t index = 0; index < probeEntities.size(); ++index) {
        const auto entity = probeEntities[index];
        EXPECT_EQ(bake->ProbeText(*scene.scene.GetSceneId(entity)), "Preview");
        EXPECT_EQ(
            scene.world.TryGetComponent<duct::scene::ReflectionProbe>(entity)->reflection.assetId,
            refs[index]);
    }
    ASSERT_TRUE(commands.CancelMergeGesture(gesture, document->CommandContext()).IsOk());
}

TEST_F(ForwardReflectionBake, ManualBakePublishesAndAssociatesOneUndoWithoutRecaptureOnUndoRedo) {
    ASSERT_NO_FATAL_FAILURE(UseProjectSource());
    ASSERT_NO_FATAL_FAILURE(AddReceiver());
    auto unbaked = Draw();
    ASSERT_TRUE(unbaked.IsOk());
    ExpectReceiver(unbaked.Unwrap(), false);
    ASSERT_TRUE(bake->Observe(editorRequest, false, projectAssets).IsOk());
    bake->Bake();
    ASSERT_TRUE(bake->Observe(editorRequest, false, projectAssets).IsOk());
    ASSERT_NO_FATAL_FAILURE(Low());
    auto low = Draw();
    ASSERT_TRUE(low.IsOk());
    ExpectReceiver(low.Unwrap());
    EXPECT_EQ(bake->ProbeText(*scene.scene.GetSceneId(probeEntities[0])), "Not saved · Baking 4/4");
    ASSERT_NO_FATAL_FAILURE(Complete());
    auto final = Draw();
    ASSERT_TRUE(final.IsOk());
    ExpectReceiver(final.Unwrap());
    ASSERT_TRUE(bake->Observe(editorRequest, true, projectAssets).IsOk());
    EXPECT_EQ(commands.GetUndoCursor(), 0U);
    for (auto entity : probeEntities)
        EXPECT_TRUE(
            scene.world.TryGetComponent<duct::scene::ReflectionProbe>(entity)->reflection.IsNull());
    for (int frame = 0;
         frame < 240 &&
         (bake->HasWork() ||
          scene.world.TryGetComponent<duct::scene::ReflectionProbe>(probeEntities[0])
              ->reflection.IsNull());
         ++frame) {
        ASSERT_TRUE(projectAssets.Poll().IsOk());
        ASSERT_TRUE(bake->Observe(editorRequest, false, projectAssets).IsOk());
        auto image = Draw();
        ASSERT_TRUE(image.IsOk()) << image.GetError().Message();
    }
    ASSERT_EQ(bake->Status().phase, duct::editor::LightingBakePhase::Complete)
        << bake->Status().diagnostic;
    ASSERT_FALSE(bake->Status().saving);
    const auto sourceSequence = commands.SourceEditSequence();
    const auto fullSequence = commands.EditSequence();
    EXPECT_EQ(commands.GetUndoCursor(), 1U);
    for (auto entity : probeEntities) {
        const auto& probe = *scene.world.TryGetComponent<duct::scene::ReflectionProbe>(entity);
        EXPECT_FALSE(probe.reflection.IsNull());
        EXPECT_TRUE(scene.assets.IsRegistered(probe.reflection.assetId));
        EXPECT_EQ(bake->ProbeText(*scene.scene.GetSceneId(entity)), "Baked");
    }
    EXPECT_TRUE(bake->StatusText().empty());
    auto published =
        duct::scene_renderer::ExtractReflectionProbes(scene.world, scene.assets, scene.resources);
    ASSERT_TRUE(published.IsOk()) << published.GetError().Message();
    EXPECT_EQ(published.Unwrap().size(),
              2U); // The real renderer can resolve published refs.
    const std::vector<duct::render_runtime::ViewRequest> publishedViews{
        {.outputId = {"forward_transparency.viewport"},
         .camera = duct::render_runtime::ViewExternalCamera{camera},
         .extent = {kCaptureWidth, kCaptureHeight}}};
    auto renderedPublished = RenderAndReadViewport(
        *setup.context.platform, Device(), setup.context.primaryPresentationTarget, *scene.runtime,
        *scene.lifecycle, camera, {}, publishedViews);
    ASSERT_TRUE(renderedPublished.IsOk()) << renderedPublished.GetError().Message();
    ExpectReceiver(renderedPublished.Unwrap());
    ASSERT_TRUE(commands.Undo(document->CommandContext()).IsOk());
    ASSERT_TRUE(bake->Observe(editorRequest, false, projectAssets).IsOk());
    EXPECT_EQ(commands.SourceEditSequence(), sourceSequence);
    EXPECT_EQ(bake->Capture(), nullptr);
    EXPECT_EQ(bake->ProbeText(*scene.scene.GetSceneId(probeEntities[0])), "Not saved");
    EXPECT_EQ(bake->StatusText(), "Reflections not saved");
    EXPECT_TRUE(
        duct::scene_renderer::ExtractReflectionProbes(scene.world, scene.assets, scene.resources)
            .Unwrap()
            .empty());
    ASSERT_TRUE(commands.Redo(document->CommandContext()).IsOk());
    ASSERT_TRUE(bake->Observe(editorRequest, false, projectAssets).IsOk());
    EXPECT_EQ(commands.SourceEditSequence(), sourceSequence);
    EXPECT_EQ(commands.EditSequence(), fullSequence + 2);
    EXPECT_EQ(bake->Capture(), nullptr);
    EXPECT_EQ(bake->ProbeText(*scene.scene.GetSceneId(probeEntities[0])), "Baked");
    published =
        duct::scene_renderer::ExtractReflectionProbes(scene.world, scene.assets, scene.resources);
    ASSERT_TRUE(published.IsOk()) << published.GetError().Message();
    EXPECT_EQ(published.Unwrap().size(), 2U);
    renderedPublished = RenderAndReadViewport(
        *setup.context.platform, Device(), setup.context.primaryPresentationTarget, *scene.runtime,
        *scene.lifecycle, camera, {}, publishedViews);
    ASSERT_TRUE(renderedPublished.IsOk()) << renderedPublished.GetError().Message();
    ExpectReceiver(renderedPublished.Unwrap());
    bake->Bake();
    EXPECT_TRUE(bake->HasWork());
    EXPECT_EQ(bake->ActivityText(), "Queued");
    EXPECT_EQ(bake->Status().phase, duct::editor::LightingBakePhase::Queued);
    EXPECT_EQ(bake->Capture(),
              nullptr); // The fresh-scene re-bake waits for the active gesture.
    ASSERT_TRUE(bake->Observe(editorRequest, true, projectAssets).IsOk());
    EXPECT_EQ(commands.GetUndoCursor(), 1U);
    bake->Cancel();
    EXPECT_EQ(bake->TakeFeedback(), "Lighting bake cancelled");
    EXPECT_EQ(duct::editor::ReadBinaryFile(source.absolutePath).Unwrap(), savedScene);
    ASSERT_TRUE(bake->Observe(editorRequest, false, projectAssets).IsOk());
    ASSERT_FALSE(bake->HasWork()); // Clear is enabled once the cancelled work has retired.
    // Clear removes the retained in-memory preview as well as every published link.
    // Undo must render the original packages, not silently reuse that preview.
    ASSERT_FALSE(bake->AutoPreview());
    auto previewBeforeClear = bake->PreviewForFrame();
    ASSERT_TRUE(previewBeforeClear.IsOk());
    ASSERT_TRUE(previewBeforeClear.Unwrap());
    ASSERT_TRUE(bake->Clear().IsOk());
    EXPECT_EQ(commands.GetUndoCursor(), 2U);
    EXPECT_EQ(bake->TakeFeedback(), "Baked lighting cleared");
    for (auto entity : probeEntities)
        EXPECT_EQ(bake->ProbeText(*scene.scene.GetSceneId(entity)), "Not baked");
    EXPECT_EQ(bake->StatusText(), "Reflections not baked");
    ASSERT_TRUE(bake->Observe(editorRequest, false, projectAssets).IsOk());
    EXPECT_FALSE(bake->HasWork());
    EXPECT_EQ(commands.SourceEditSequence(), sourceSequence);
    EXPECT_FALSE(bake->PreviewForFrame().Unwrap());
    EXPECT_FALSE(bake->CanSubmitPreview(previewBeforeClear.Unwrap()));
    EXPECT_TRUE(
        duct::scene_renderer::ExtractReflectionProbes(scene.world, scene.assets, scene.resources)
            .Unwrap()
            .empty());
    auto cleared = RenderAndReadViewport(*setup.context.platform, Device(),
                                         setup.context.primaryPresentationTarget, *scene.runtime,
                                         *scene.lifecycle, camera, {}, publishedViews);
    ASSERT_TRUE(cleared.IsOk());
    ExpectReceiver(cleared.Unwrap(), false);
    ASSERT_TRUE(commands.Undo(document->CommandContext()).IsOk());
    ASSERT_TRUE(bake->Observe(editorRequest, false, projectAssets).IsOk());
    EXPECT_FALSE(bake->HasWork());
    EXPECT_EQ(commands.SourceEditSequence(), sourceSequence);
    EXPECT_FALSE(bake->PreviewForFrame().Unwrap());
    for (auto entity : probeEntities)
        EXPECT_EQ(bake->ProbeText(*scene.scene.GetSceneId(entity)), "Baked");
    auto restored = RenderAndReadViewport(
        *setup.context.platform, Device(), setup.context.primaryPresentationTarget, *scene.runtime,
        *scene.lifecycle, camera, {}, publishedViews, nullptr, {}, bake.get());
    ASSERT_TRUE(restored.IsOk()) << restored.GetError().Message();
    EXPECT_EQ(restored.Unwrap().pixels, renderedPublished.Unwrap().pixels);
    ExpectReceiver(restored.Unwrap());
    ASSERT_TRUE(commands.Redo(document->CommandContext()).IsOk());
    ASSERT_TRUE(bake->Observe(editorRequest, false, projectAssets).IsOk());
    EXPECT_FALSE(bake->HasWork());
    EXPECT_EQ(bake->ProbeText(*scene.scene.GetSceneId(probeEntities[0])), "Not baked");
    ASSERT_TRUE(commands.Undo(document->CommandContext()).IsOk());
    EXPECT_EQ(bake->ProbeText(*scene.scene.GetSceneId(probeEntities[0])), "Baked");
    bake->SetAutoPreview(false);
    EditSource();
    ASSERT_TRUE(bake->Observe(editorRequest, false, projectAssets).IsOk());
    EXPECT_EQ(bake->ProbeText(*scene.scene.GetSceneId(probeEntities[0])), "Out of date");
    EXPECT_EQ(bake->StatusText(), "Reflections out of date");
    bake->Bake();
    bake->Bake();
    ASSERT_TRUE(bake->Observe(editorRequest, true, projectAssets).IsOk());
    EXPECT_EQ(bake->ProbeText(*scene.scene.GetSceneId(probeEntities[0])), "Out of date · Queued");
    EXPECT_EQ(bake->StatusText(), "Reflections out of date");
    EXPECT_EQ(bake->ActivityText(), "Queued");
}

TEST_F(ForwardReflectionBake, CancellingFinalEncodingDoesNotPublishOrLoseTheFp16Preview) {
    ASSERT_NO_FATAL_FAILURE(UseProjectSource());
    ASSERT_TRUE(bake->Observe(editorRequest, false, projectAssets).IsOk());
    ASSERT_NO_FATAL_FAILURE(Request());
    ASSERT_NO_FATAL_FAILURE(Complete());
    bake->RebuildAll();
    ASSERT_TRUE(bake->Observe(editorRequest, false, projectAssets).IsOk());
    ASSERT_NO_FATAL_FAILURE(Complete());
    ASSERT_TRUE(bake->Observe(editorRequest, false, projectAssets).IsOk());
    ASSERT_TRUE(bake->Status().saving);
    ASSERT_FALSE(projectAssets.IsScanning());
    auto submitted = Draw();
    ASSERT_TRUE(submitted.IsOk()) << submitted.GetError().Message();
    bake->Cancel();
    ASSERT_TRUE(bake->Poll().IsOk());
    EXPECT_EQ(bake->Status().phase, duct::editor::LightingBakePhase::Cancelled);
    EXPECT_FALSE(bake->Status().published);
    auto preview = bake->PreviewForFrame();
    ASSERT_TRUE(preview.IsOk());
    ASSERT_NE(preview.Unwrap(), nullptr);
    ASSERT_EQ(preview.Unwrap()->size(), 2U);
    for (const auto& probe : *preview.Unwrap()) {
        auto resource = scene.resources.Get(probe.resource);
        ASSERT_TRUE(resource.IsOk());
        EXPECT_EQ(resource.Unwrap().get().GetDesc().format,
                  duct::resource::TextureFormat::R16G16B16A16_SFloat);
    }
    for (const auto& entry :
         std::filesystem::recursive_directory_iterator(projectDirectory->Path()))
        EXPECT_NE(entry.path().extension(), ".ductbake");
}

TEST_F(ForwardReflectionBake, SourceEditDuringFinalEncodingCannotCommitStaleBytes) {
    ASSERT_NO_FATAL_FAILURE(UseProjectSource());
    ASSERT_TRUE(bake->Observe(editorRequest, false, projectAssets).IsOk());
    ASSERT_NO_FATAL_FAILURE(Request());
    ASSERT_NO_FATAL_FAILURE(Complete());
    bake->RebuildAll();
    ASSERT_TRUE(bake->Observe(editorRequest, false, projectAssets).IsOk());
    ASSERT_NO_FATAL_FAILURE(Complete());
    ASSERT_TRUE(bake->Observe(editorRequest, false, projectAssets).IsOk());
    ASSERT_TRUE(bake->Status().saving);
    auto submitted = Draw();
    ASSERT_TRUE(submitted.IsOk()) << submitted.GetError().Message();
    ASSERT_NO_FATAL_FAILURE(EditSource());
    ASSERT_TRUE(bake->Observe(editorRequest, true, projectAssets).IsOk());
    ASSERT_TRUE(bake->Poll().IsOk());
    EXPECT_FALSE(bake->Status().saving);
    EXPECT_FALSE(bake->Status().published);
    EXPECT_EQ(bake->Status().preview, duct::editor::LightingPreviewValidity::Stale);
    for (const auto& entry :
         std::filesystem::recursive_directory_iterator(projectDirectory->Path()))
        EXPECT_NE(entry.path().extension(), ".ductbake");
}

TEST_F(ForwardReflectionBake, WholeLowAndFinalStagesReachTheRealForwardConsumer) {
    ASSERT_NO_FATAL_FAILURE(UseProjectSource());
    ASSERT_NO_FATAL_FAILURE(AddReceiver());
    auto unbaked = Draw();
    ASSERT_TRUE(unbaked.IsOk());
    ExpectReceiver(unbaked.Unwrap(), false);
    for (std::size_t i = 0; i < probeEntities.size(); ++i) {
        auto target = duct::asset_database::PrepareLightingBakeTarget(
            projectDirectory->Path(), projectDirectory->Subpath("Content"),
            "Probe_" + std::to_string(i) + ".ductbake", *source.sourceAssetId,
            *scene.scene.GetSceneId(probeEntities[i]));
        ASSERT_TRUE(target.IsOk());
        targets.push_back(std::move(target).Unwrap());
    }
    ASSERT_NO_FATAL_FAILURE(Request());
    // A second document owner shares the Registry, not request-local version paths.
    duct::editor::LightingBake sibling(scene.resources, scene.assets, *setup.context.gpuRuntime,
                                       *scene.runtime, scene.Jobs());
    ASSERT_TRUE(sibling.InitializeShaders(*scene.shaderLibrary).IsOk());
    auto parallel = sibling.Request({.world = &scene.scene,
                                     .document = document.get(),
                                     .documentGeneration = [&] { return generation; },
                                     .quality = {.cubeSize = 4, .sampleStages = {1, 4}}});
    ASSERT_TRUE(parallel.IsOk()) << parallel.GetError().Message();
    ASSERT_TRUE(sibling.Shutdown().IsOk());
    ASSERT_NO_FATAL_FAILURE(Low());
    auto low = Draw();
    ASSERT_TRUE(low.IsOk());
    ExpectReceiver(low.Unwrap());
    auto offer = bake->PreviewForFrame();
    ASSERT_TRUE(offer.IsOk());
    ASSERT_TRUE(offer.Unwrap());
    ASSERT_EQ(offer.Unwrap()->size(), 2U);
    for (const auto& probe : *offer.Unwrap()) {
        auto cpu = scene.resources.Get(probe.resource);
        ASSERT_TRUE(cpu.IsOk());
        EXPECT_TRUE(duct::resource::ValidateReflectionProbe(cpu.Unwrap().get().GetDesc()).IsOk());
        EXPECT_EQ(cpu.Unwrap().get().GetDesc().mipLevels, 3U);
    }
    // Counterfactual: the same composed path with a valid black snapshot must be dark.
    auto blackDesc = scene.resources.Get(offer.Unwrap()->front().resource).Unwrap().get().GetDesc();
    std::fill(blackDesc.pixels.begin(), blackDesc.pixels.end(), std::byte{0});
    auto black = scene.resources.RegisterLoaded(
        "/capture/black-control", duct::resource::ReflectionProbeResource{std::move(blackDesc)});
    ASSERT_TRUE(black.IsOk());
    auto blackProbes =
        std::make_shared<std::vector<duct::scene_renderer::RenderReflectionProbe>>(*offer.Unwrap());
    for (auto& probe : *blackProbes)
        probe.resource = black.Unwrap();
    auto blackViews = Views();
    blackViews.front().reflectionPreview = blackProbes;
    auto blackImage = RenderAndReadViewport(*setup.context.platform, Device(),
                                            setup.context.primaryPresentationTarget, *scene.runtime,
                                            *scene.lifecycle, camera, {}, blackViews);
    ASSERT_TRUE(blackImage.IsOk());
    ExpectReceiver(blackImage.Unwrap(), false);
    ASSERT_NO_FATAL_FAILURE(Complete());
    auto final = Draw();
    ASSERT_TRUE(final.IsOk());
    ExpectReceiver(final.Unwrap());
    EXPECT_EQ(bake->Status().phase, duct::editor::LightingBakePhase::Complete);
    EXPECT_EQ(bake->Status().samples, 4U);
    EXPECT_EQ(bake->CompleteResources().size(), 2U);
    EXPECT_FALSE(bake->Status().published);
    auto published = bake->Publish(projectAssets, targets);
    ASSERT_TRUE(published.IsOk()) << published.GetError().Message();
    EXPECT_FALSE(bake->Status().published);
    AdvanceUntil([&] { return projectAssets.IsScanning(); });
    ASSERT_NO_FATAL_FAILURE(SettleAssets());
    ASSERT_TRUE(bake->Poll().IsOk());
    EXPECT_TRUE(bake->Status().published);
    for (std::size_t i = 0; i < targets.size(); ++i) {
        const auto* component =
            scene.world.TryGetComponent<duct::scene::ReflectionProbe>(probeEntities[i]);
        EXPECT_TRUE(component->reflection.IsNull());
        auto path = scene.assets.GetPath(targets[i].assetId);
        ASSERT_TRUE(path.IsOk());
        auto loaded = scene.resources.Load<duct::resource::ReflectionProbeResource>(path.Unwrap());
        ASSERT_TRUE(loaded.IsOk()) << loaded.GetError().Message();
        auto cpu = scene.resources.Get(loaded.Unwrap());
        ASSERT_TRUE(cpu.IsOk());
        EXPECT_EQ(cpu.Unwrap().get().GetDesc().format, duct::resource::TextureFormat::BC6H_UFloat);
        EXPECT_EQ(cpu.Unwrap().get().GetDesc().sourceScene, *source.sourceAssetId);
        EXPECT_EQ(cpu.Unwrap().get().GetDesc().sourceSceneRevision,
                  document->SourceRevision().Unwrap());
    }
    EXPECT_EQ(duct::editor::ReadBinaryFile(source.absolutePath).Unwrap(), savedScene);
    // Publishing output does not invalidate its own input; an incremental request for
    // identical input preserves the published snapshot and schedules no work.
    ASSERT_TRUE(bake->Request({.world = &scene.scene,
                               .document = document.get(),
                               .documentGeneration = [&] { return generation; },
                               .quality = {.cubeSize = 4, .sampleStages = {1, 4}}})
                    .IsOk());
    EXPECT_EQ(bake->Status().phase, duct::editor::LightingBakePhase::Idle);
    EXPECT_EQ(bake->StatusText(), "Up to date.");
    EXPECT_FALSE(bake->HasWork());
    EXPECT_EQ(bake->Capture(), nullptr);
    EXPECT_EQ(bake->Status().preview, duct::editor::LightingPreviewValidity::Current);
    EXPECT_TRUE(bake->Status().published);
}

TEST_F(ForwardLocalReflections, OneDrawCrossesTwoBoxesAndOutsideReturnsGlobalWithEdgeTransition) {
    ASSERT_TRUE(PrepareLocal().IsOk());
    ASSERT_TRUE(AddProbe("red.ductreflection", 1, {-.5F, -1, -1}, {0, 1, 1}, {-.25F, 0, 0}).IsOk());
    ASSERT_TRUE(AddProbe("green.ductreflection", 2, {0, -1, -1}, {.5F, 1, 1}, {.25F, 0, 0}).IsOk());
    auto image = Capture(duct::render::IndirectLightingView::Normal);
    ASSERT_TRUE(image.IsOk()) << image.GetError().Message();
    ExpectRgb(image.Unwrap(), 48, 64, {1, 0, 0});
    ExpectRgb(image.Unwrap(), 80, 64, {0, 1, 0});
    ExpectRgb(image.Unwrap(), 18, 64, {0, 0, 1});
    // Pixel 33 has world x=-0.4765625, 0.0234375m inside the left edge. Width=0.1m.
    ExpectRgb(image.Unwrap(), 33, 64, {.234375F, 0, .765625F});
    const auto diagnostics = scene_->runtime->GetFrameDiagnostics();
    ASSERT_EQ(diagnostics.reflectionProbes.size(), 1U);
    EXPECT_EQ(diagnostics.reflectionProbes[0].candidateCount, 2U);
    EXPECT_EQ(diagnostics.reflectionProbes[0].limit, 8U);
    EXPECT_EQ(diagnostics.reflectionProbes[0].specularSources,
              duct::render::IndirectLightingSource::GlobalAndLocalReflection);
}

TEST_F(ForwardLocalReflections, IrradianceSpheresUseRelocatedPositionsNormalEnergyAndInvalidRed) {
    using namespace duct;
    ASSERT_TRUE(PrepareLocal().IsOk());
    const auto entity = scene_->scene.CreateEntity().Unwrap();
    const auto id = *scene_->scene.GetSceneId(entity);
    auto& volume = scene_->world.AddComponent<scene::IrradianceVolume>(entity).Unwrap().get();
    // This finer, off-screen source sorts before the selected scalar-spacing source.
    // All existing expected sphere pixels now also exercise a nonzero packed atlas offset.
    const auto neighbor = scene_->scene.CreateEntity().Unwrap();
    const auto neighborId = *scene_->scene.GetSceneId(neighbor);
    auto other = tests::MakeUniformIrradianceVolume(
        neighborId, resource::MakeIrradianceGrid({{-3, -1, 1}, {-1, 1, 3}}, 1).Unwrap(), {0, 2, 0});
    ASSERT_TRUE(scene_->resources
                    .RegisterLoaded("/preview/neighbor",
                                    resource::IrradianceVolumeResource{std::move(other)})
                    .IsOk());
    const AssetId neighborAsset{0x9401, 3};
    ASSERT_TRUE(
        scene_->assets
            .RegisterAsset(neighborAsset, "/preview/neighbor",
                           resource::Traits<resource::IrradianceVolumeResource>::GetTypeHash())
            .IsOk());
    ASSERT_TRUE(scene_->world
                    .AddComponent<scene::IrradianceVolume>(
                        neighbor, scene::IrradianceVolume{.spacing = 1,
                                                          .irradiance = {.assetId = neighborAsset}})
                    .IsOk());
    ASSERT_TRUE(
        scene_->scene.SetTransform(neighbor, {.position = {-2, 0, 2}, .scale = {2, 2, 2}}).IsOk());
    auto camera = MakeExternalCameraView().Unwrap();
    for (const bool valid : {true, false}) {
        auto data = tests::MakeUniformIrradianceVolume(
            id, resource::MakeIrradianceGrid({{-1, -1, 1}, {1, 1, 3}}, 8).Unwrap());
        const std::array probe{math::FloatToHalfBits(.5F), math::FloatToHalfBits(.25F),
                               std::uint16_t{0}, math::FloatToHalfBits(valid ? 1.0F : 0.0F)};
        std::memcpy(data.probeData.data() + data.grid.SkyIndex(0) * 8, probe.data(), sizeof(probe));
        for (std::size_t y = 0; y < 8; ++y)
            for (std::size_t x = 0; x < 8; ++x) {
                const auto bits = math::FloatToHalfBits((static_cast<float>(x) - .5F) / 6.0F);
                std::memcpy(data.irradiance.data() + (y * 8 + x) * 8, &bits, sizeof(bits));
            }
        const auto path = valid ? "/preview/irradiance_valid" : "/preview/irradiance_invalid";
        ASSERT_TRUE(scene_->resources
                        .RegisterLoaded(path, resource::IrradianceVolumeResource{std::move(data)})
                        .IsOk());
        const AssetId asset{0x9401, valid ? 1U : 2U};
        ASSERT_TRUE(
            scene_->assets
                .RegisterAsset(asset, path,
                               resource::Traits<resource::IrradianceVolumeResource>::GetTypeHash())
                .IsOk());
        volume.irradiance = {.assetId = asset};
        std::vector<render_runtime::ViewRequest> views{
            {.outputId = {"forward_transparency.viewport"},
             .camera = render_runtime::ViewExternalCamera{camera},
             .extent = {kCaptureWidth, kCaptureHeight}}};
        const auto capture = [&] {
            return RenderAndReadViewport(*setup_->context.platform, *setup_->context.device,
                                         setup_->context.primaryPresentationTarget,
                                         *scene_->runtime, *scene_->lifecycle, camera, {}, views);
        };
        auto baseline = capture();
        ASSERT_TRUE(baseline.IsOk()) << FormatError(baseline.GetError());
        views[0].irradianceProbePreview = id;
        auto selected = capture();
        ASSERT_TRUE(selected.IsOk()) << FormatError(selected.GetError());
        // Ortho view maps actual (.5,.25,2) to (96,48); the nominal (0,0,2) stays blue.
        ExpectRgb(selected.Unwrap(), 64, 64, {0, 0, 1});
        if (valid) {
            EXPECT_GT(ReadPixel(selected.Unwrap(), 100, 48).r,
                      ReadPixel(selected.Unwrap(), 92, 48).r + 15);
            EXPECT_NEAR(ReadPixel(selected.Unwrap(), 96, 48).r, AcesByte(.534F / math::kPi), 3);
        } else {
            ExpectRgb(selected.Unwrap(), 96, 48, {1, 0, 0});
            ExpectRgb(selected.Unwrap(), 90, 48, {1, 0, 0});
        }
        // Two-meter spacing uses a .1m radius (6.4px); the old .2m radius covers this pixel.
        EXPECT_EQ(ReadPixel(selected.Unwrap(), 104, 48).r, ReadPixel(baseline.Unwrap(), 104, 48).r);
        views[0].irradianceProbePreview = {};
        auto hidden = capture();
        ASSERT_TRUE(hidden.IsOk());
        EXPECT_EQ(hidden.Unwrap().pixels, baseline.Unwrap().pixels);
        views[0].captureReflectionRadiance = true;
        auto captureWithout = capture();
        ASSERT_TRUE(captureWithout.IsOk());
        views[0].irradianceProbePreview = id;
        auto captureWith = capture();
        ASSERT_TRUE(captureWith.IsOk());
        EXPECT_EQ(captureWith.Unwrap().pixels, captureWithout.Unwrap().pixels);
    }
}

TEST_F(ForwardLocalReflections, BoxOutlinesDistinguishVisibleAndOccludedEdgesWithRotatedCameras) {
    ASSERT_TRUE(PrepareLocal(.5F, DUCT_SHADER_DIR, 1, false, true, true).IsOk());
    auto& device = *setup_->context.device;
    auto pass = duct::render_overlays::WorldLinePass::Create(device, *scene_->shaderLibrary);
    ASSERT_TRUE(pass.IsOk()) << pass.GetError().Message();
    ASSERT_TRUE(scene_->runtime
                    ->ConfigureOverlayPasses({.passes = {{.id = "volume_bounds",
                                                          .readsSceneDepth = true,
                                                          .pass = pass.Unwrap()}}})
                    .IsOk());
    auto evidence = duct::tests::rendering::GpuFailureEvidence::Create("volume-box");
    ASSERT_TRUE(evidence.IsOk());
    ASSERT_TRUE(evidence.Unwrap().MarkCaptureStarted().IsOk());
    for (std::size_t index = 0; const auto eye : {float3{0, 0, 5}, float3{1.1F, .6F, 5}}) {
        SCOPED_TRACE(index);
        auto camera = MakeExternalCameraView().Unwrap();
        camera.cameraPosition = eye;
        camera.viewMatrix = float4x4::TryLookAt(eye, {.2F, .1F, 0}, {0, 1, 0}).Unwrap();
        camera.viewProjectionMatrix = camera.projectionMatrix * camera.viewMatrix;
        auto capture = [&](std::string_view name) {
            const std::vector<duct::render_runtime::ViewRequest> views{
                {.outputId = {"forward_transparency.viewport"},
                 .camera = duct::render_runtime::ViewExternalCamera{camera},
                 .extent = {kCaptureWidth, kCaptureHeight}}};
            auto image = RenderAndReadViewport(
                *setup_->context.platform, device, setup_->context.primaryPresentationTarget,
                *scene_->runtime, *scene_->lifecycle, camera, {}, views);
            if (image.IsOk())
                EXPECT_TRUE(evidence.Unwrap()
                                .WriteRgba8Ppm(
                                    std::filesystem::path("actual") /
                                        (std::to_string(index) + "-" + std::string(name) + ".ppm"),
                                    image.Unwrap().width, image.Unwrap().height,
                                    image.Unwrap().pixels)
                                .IsOk());
            return image;
        };
        ASSERT_TRUE(pass.Unwrap()->SetConfigs({}).IsOk());
        auto baseline = capture("baseline");
        ASSERT_TRUE(baseline.IsOk()) << baseline.GetError().Message();
        std::array configs{duct::render_overlays::WorldLineViewConfig{
            {"forward_transparency.viewport"},
            {{.visibleColor = {1, 0, 1, .4F},
              .occludedColor = {.6F, .2F, .6F, .1F},
              .bounds = {{-.5F, .1F, -.6F}, {.1F, .55F, -.4F}}}}}};
        ASSERT_TRUE(pass.Unwrap()->SetConfigs(configs).IsOk());
        auto behind = capture("behind");
        ASSERT_TRUE(behind.IsOk()) << behind.GetError().Message();
        const auto signal = [&](const ViewportReadback& image) {
            std::uint64_t total = 0;
            for (std::size_t pixel = 0; pixel < image.pixels.size(); pixel += 4)
                for (std::size_t channel = 0; channel < 3; ++channel)
                    total += static_cast<std::uint64_t>(
                        std::abs(std::to_integer<int>(image.pixels[pixel + channel]) -
                                 std::to_integer<int>(baseline.Unwrap().pixels[pixel + channel])));
            return total;
        };
        EXPECT_GT(signal(behind.Unwrap()), 0U) << "Occluded edges must remain faintly visible";
        const duct::math::AABB frontBounds{{-.5F, .1F, .4F}, {.1F, .55F, .6F}};
        configs.front().boxes.front().bounds = frontBounds;
        ASSERT_TRUE(pass.Unwrap()->SetConfigs(configs).IsOk());
        auto front = capture("front");
        ASSERT_TRUE(front.IsOk());
        float minX = kCaptureWidth, minY = kCaptureHeight, maxX = 0, maxY = 0;
        for (unsigned corner = 0; corner < 8; ++corner) {
            const float3 point{corner & 1 ? frontBounds.max.x : frontBounds.min.x,
                               corner & 2 ? frontBounds.max.y : frontBounds.min.y,
                               corner & 4 ? frontBounds.max.z : frontBounds.min.z};
            const auto screen =
                duct::math::TryProjectWorldToScreen(point, camera.viewProjectionMatrix,
                                                    kCaptureWidth, kCaptureHeight)
                    .Unwrap();
            minX = (std::min)(minX, screen.x);
            minY = (std::min)(minY, screen.y);
            maxX = (std::max)(maxX, screen.x);
            maxY = (std::max)(maxY, screen.y);
        }
        std::size_t changed = 0;
        for (std::size_t pixel = 0; pixel < front.Unwrap().pixels.size(); pixel += 4)
            if (!std::equal(front.Unwrap().pixels.begin() + pixel,
                            front.Unwrap().pixels.begin() + pixel + 4,
                            baseline.Unwrap().pixels.begin() + pixel)) {
                ++changed;
                const float x = static_cast<float>((pixel / 4) % kCaptureWidth);
                const float y = static_cast<float>((pixel / 4) / kCaptureWidth);
                EXPECT_GE(x, minX - 2);
                EXPECT_LE(x, maxX + 2);
                EXPECT_GE(y, minY - 2);
                EXPECT_LE(y, maxY + 2);
            }
        EXPECT_GT(changed, 40U) << "The same box in front of the quad must remain visible";
        EXPECT_LT(signal(behind.Unwrap()), signal(front.Unwrap()) * .6)
            << "Occluded edges must be substantially weaker than visible edges";
        configs.front().boxes.front().bounds = {{-1, .1F, -.6F}, {-.4F, .55F, -.4F}};
        ASSERT_TRUE(pass.Unwrap()->SetConfigs(configs).IsOk());
        auto partial = capture("partial");
        ASSERT_TRUE(partial.IsOk());
        std::size_t visiblePixels = 0, occludedPixels = 0;
        for (std::size_t pixel = 0; pixel < partial.Unwrap().pixels.size(); pixel += 4) {
            const int red = std::to_integer<int>(partial.Unwrap().pixels[pixel]);
            const int baseRed = std::to_integer<int>(baseline.Unwrap().pixels[pixel]);
            if (red == baseRed)
                continue;
            const int baseBlue = std::to_integer<int>(baseline.Unwrap().pixels[pixel + 2]);
            if (baseBlue > 20) {
                ++occludedPixels;
                EXPECT_LT(red - baseRed, 60) << "The wall-covered portion must use the faint layer";
            } else {
                ++visiblePixels;
                EXPECT_GT(red - baseRed, 60) << "The exposed portion must use the visible layer";
            }
        }
        EXPECT_GT(visiblePixels, 5U);
        EXPECT_GT(occludedPixels, 5U);
        configs.front().boxes.clear();
        configs.front().segments = {{.visibleColor = {1, 0, 1, .4F},
                                     .occludedColor = {.6F, .2F, .6F, .1F},
                                     .start = {-.75F, .93F, -.55F},
                                     .end = {-.4F, .30F, -.55F}}};
        ASSERT_TRUE(pass.Unwrap()->SetConfigs(configs).IsOk());
        auto line = capture("world-segment");
        ASSERT_TRUE(line.IsOk());
        std::size_t bright = 0, faint = 0;
        for (std::size_t pixel = 0; pixel < line.Unwrap().pixels.size(); pixel += 4) {
            const int red = std::to_integer<int>(line.Unwrap().pixels[pixel]) -
                            std::to_integer<int>(baseline.Unwrap().pixels[pixel]);
            if (red <= 0)
                continue;
            const bool covered = std::to_integer<int>(baseline.Unwrap().pixels[pixel + 2]) > 20;
            if (covered) {
                EXPECT_LT(red, 60);
                ++faint;
            } else {
                EXPECT_GT(red, 60);
                ++bright;
            }
        }
        EXPECT_GT(bright, 5U);
        EXPECT_GT(faint, 5U);
        ASSERT_TRUE(pass.Unwrap()->SetConfigs({}).IsOk());
        auto cleared = capture("cleared");
        ASSERT_TRUE(cleared.IsOk());
        EXPECT_EQ(cleared.Unwrap().pixels, baseline.Unwrap().pixels);
        ++index;
    }
    ASSERT_TRUE(evidence.Unwrap().MarkEvidenceReady().IsOk());
    ASSERT_TRUE(evidence.Unwrap().MarkCompleted().IsOk());
}

TEST_F(ForwardLocalReflections, PreviewSphereSamplesItsOwnCubeAndNeverEntersReflectionCapture) {
    ASSERT_TRUE(PrepareLocal(.5F, DUCT_SHADER_DIR, 1, false, true, true).IsOk());
    // The real editor's grid reads depth after the depth-writing preview pass.
    auto grid = duct::render_overlays::AnalyticGridPass::Create(
        {.device = setup_->context.device.get(), .shaderLibrary = &scene_->shaderLibrary.value()});
    ASSERT_TRUE(grid.IsOk());
    const std::array gridConfigs{duct::render_overlays::AnalyticGridViewConfig{
        {"forward_transparency.viewport"}, {.planeOffset = -1000}}};
    ASSERT_TRUE(grid.Unwrap()->SetConfigs(gridConfigs).IsOk());
    ASSERT_TRUE(
        scene_->runtime
            ->ConfigureOverlayPasses(
                {.passes = {{.id = "grid", .readsSceneDepth = true, .pass = grid.Unwrap()}}})
            .IsOk());
    scene_->world.ForEachEntityWith<duct::scene::EnvironmentComponent>(
        [](auto, auto& environment) { environment.isActive = false; });
    auto target = AddProbe("red.ductreflection", 99);
    ASSERT_TRUE(target.IsOk());
    const auto id = *scene_->scene.GetSceneId(target.Unwrap());
    const auto asset = scene_->world.TryGetComponent<duct::scene::ReflectionProbe>(target.Unwrap())
                           ->reflection.assetId;
    auto path = scene_->assets.GetPath(asset).Unwrap();
    auto handle =
        scene_->resources.FindLoaded<duct::resource::ReflectionProbeResource>(path).Unwrap();
    auto desc = scene_->resources.Get(handle).Unwrap().get().GetDesc();
    // Only +X is red; every other face is black. This is not an expected-value selector.
    const auto bytesPerFace = desc.pixels.size() / 6;
    std::fill(desc.pixels.begin() + bytesPerFace, desc.pixels.end(), std::byte{0});
    auto directional = scene_->resources.RegisterLoaded(
        "/preview/directional", duct::resource::ReflectionProbeResource{std::move(desc)});
    ASSERT_TRUE(directional.IsOk());
    auto& component = *scene_->world.TryGetComponent<duct::scene::ReflectionProbe>(target.Unwrap());
    const AssetId directionalId{0x9201, 99};
    ASSERT_TRUE(
        scene_->assets
            .RegisterAsset(
                directionalId, "/preview/directional",
                duct::resource::Traits<duct::resource::ReflectionProbeResource>::GetTypeHash())
            .IsOk());
    component.reflection.assetId = directionalId;
    // Eight higher-priority candidates exclude this sphere's probe from local shading slots.
    for (std::uint64_t i = 1; i <= 8; ++i)
        ASSERT_TRUE(
            AddProbe("green.ductreflection", i, {-1, -1, -1}, {1, 1, 1}, {}, .1F, 10).IsOk());
    auto camera = MakeExternalCameraView().Unwrap();
    camera.cameraPosition = {4, 0, 0};
    camera.viewMatrix =
        duct::math::float4x4::TryLookAt(camera.cameraPosition, {}, {0, 1, 0}).Unwrap();
    camera.viewProjectionMatrix = camera.projectionMatrix * camera.viewMatrix;
    for (const auto mode : {duct::render::IndirectLightingView::Normal,
                            duct::render::IndirectLightingView::IndirectOff,
                            duct::render::IndirectLightingView::IndirectOnly}) {
        const std::vector<duct::render_runtime::ViewRequest> views{
            {.outputId = {"forward_transparency.viewport"},
             .camera = duct::render_runtime::ViewExternalCamera{camera},
             .indirectLightingView = mode,
             .extent = {kCaptureWidth, kCaptureHeight},
             .clearColor = {.r = .02F, .g = .03F, .b = .04F, .a = 1},
             .reflectionProbePreviews = {id}}};
        auto image = RenderAndReadViewport(*setup_->context.platform, *setup_->context.device,
                                           setup_->context.primaryPresentationTarget,
                                           *scene_->runtime, *scene_->lifecycle, camera, {}, views);
        ASSERT_TRUE(image.IsOk()) << image.GetError().Message();
        ExpectRgb(image.Unwrap(), 64, 64, {1, 0, 0});
        ExpectRgb(image.Unwrap(), 4, 4, {.02F, .03F, .04F});
    }
    std::vector<duct::render_runtime::ViewRequest> captured{
        {.outputId = {"forward_transparency.viewport"},
         .camera = duct::render_runtime::ViewExternalCamera{camera},
         .extent = {kCaptureWidth, kCaptureHeight},
         .clearColor = {.r = .02F, .g = .03F, .b = .04F, .a = 1},
         .captureReflectionRadiance = true}};
    auto captureWithout =
        RenderAndReadViewport(*setup_->context.platform, *setup_->context.device,
                              setup_->context.primaryPresentationTarget, *scene_->runtime,
                              *scene_->lifecycle, camera, {}, captured);
    ASSERT_TRUE(captureWithout.IsOk()) << captureWithout.GetError().Message();
    captured[0].reflectionProbePreviews = {id};
    auto captureWith =
        RenderAndReadViewport(*setup_->context.platform, *setup_->context.device,
                              setup_->context.primaryPresentationTarget, *scene_->runtime,
                              *scene_->lifecycle, camera, {}, captured);
    ASSERT_TRUE(captureWith.IsOk()) << captureWith.GetError().Message();
    EXPECT_EQ(captureWith.Unwrap().pixels, captureWithout.Unwrap().pixels);

    // A complete in-progress snapshot takes precedence over the published red cube.
    auto extracted = duct::scene_renderer::ExtractReflectionProbes(scene_->world, scene_->assets,
                                                                   scene_->resources);
    ASSERT_TRUE(extracted.IsOk());
    auto preview = std::move(extracted).Unwrap();
    const auto green = std::ranges::find(preview, duct::core::SceneEntityId{0x9300, 1},
                                         &duct::scene_renderer::RenderReflectionProbe::sceneEntity);
    const auto targetPreview =
        std::ranges::find(preview, id, &duct::scene_renderer::RenderReflectionProbe::sceneEntity);
    ASSERT_NE(green, preview.end());
    ASSERT_NE(targetPreview, preview.end());
    targetPreview->resource = green->resource;
    captured[0].captureReflectionRadiance = false;
    captured[0].reflectionPreview =
        std::make_shared<const std::vector<duct::scene_renderer::RenderReflectionProbe>>(
            std::move(preview));
    auto progressing =
        RenderAndReadViewport(*setup_->context.platform, *setup_->context.device,
                              setup_->context.primaryPresentationTarget, *scene_->runtime,
                              *scene_->lifecycle, camera, {}, captured);
    ASSERT_TRUE(progressing.IsOk()) << progressing.GetError().Message();
    ExpectRgb(progressing.Unwrap(), 64, 64, {0, 1, 0});
    // Unbaked shading follows the maintainer's smooth gray-metal reference, not a scene cube.
    auto notBaked = scene_->scene.CreateEntity().Unwrap();
    ASSERT_TRUE(scene_->world.AddComponent<duct::scene::ReflectionProbe>(notBaked).IsOk());
    captured[0].reflectionPreview.reset();
    captured[0].reflectionProbePreviews.clear();
    auto withoutMarkers =
        RenderAndReadViewport(*setup_->context.platform, *setup_->context.device,
                              setup_->context.primaryPresentationTarget, *scene_->runtime,
                              *scene_->lifecycle, camera, {}, captured);
    ASSERT_TRUE(withoutMarkers.IsOk());
    captured[0].reflectionProbePreviews = {*scene_->scene.GetSceneId(notBaked), {0xdead, 0xbeef}};
    auto unavailable =
        RenderAndReadViewport(*setup_->context.platform, *setup_->context.device,
                              setup_->context.primaryPresentationTarget, *scene_->runtime,
                              *scene_->lifecycle, camera, {}, captured);
    ASSERT_TRUE(unavailable.IsOk()) << unavailable.GetError().Message();
    // Gray-metal reference: soft upper highlight, dark lower-left, weaker bottom bounce.
    // Reference bytes come from the supplied 150x144 image; 20/255 allows its compression
    // and the analytical approximation. Existing cube/background tolerances stay unchanged.
    const std::array referenceSamples{std::array{64, 64, 91}, std::array{64, 57, 224},
                                      std::array{56, 66, 23}, std::array{65, 76, 139}};
    for (const auto& sample : referenceSamples) {
        SCOPED_TRACE(::testing::Message()
                     << "unbaked metal pixel " << sample[0] << ',' << sample[1]);
        const auto pixel = ReadPixel(unavailable.Unwrap(), sample[0], sample[1]);
        // Viewport readback is linear UNorm; the editor displays it through an sRGB target.
        EXPECT_NEAR(255 * duct::math::Color::LinearToSRGB(pixel.r / 255.0F), sample[2], 20);
        EXPECT_NEAR(255 * duct::math::Color::LinearToSRGB(pixel.g / 255.0F), sample[2], 20);
        EXPECT_NEAR(255 * duct::math::Color::LinearToSRGB(pixel.b / 255.0F), sample[2], 20);
    }
    ExpectRgb(unavailable.Unwrap(), 4, 4, {.02F, .03F, .04F});
    // An invalid author volume uses the same placeholder, even with a published red cube.
    auto& invalidProbe =
        *scene_->world.TryGetComponent<duct::scene::ReflectionProbe>(target.Unwrap());
    invalidProbe.blendDistance = -1;
    captured[0].reflectionProbePreviews = {id};
    auto invalid =
        RenderAndReadViewport(*setup_->context.platform, *setup_->context.device,
                              setup_->context.primaryPresentationTarget, *scene_->runtime,
                              *scene_->lifecycle, camera, {}, captured);
    ASSERT_TRUE(invalid.IsOk()) << invalid.GetError().Message();
    EXPECT_EQ(invalid.Unwrap().pixels, unavailable.Unwrap().pixels);
    invalidProbe.blendDistance = .5F;
    captured[0].reflectionProbePreviews = {{0xdead, 0xbeef}};
    auto missing =
        RenderAndReadViewport(*setup_->context.platform, *setup_->context.device,
                              setup_->context.primaryPresentationTarget, *scene_->runtime,
                              *scene_->lifecycle, camera, {}, captured);
    ASSERT_TRUE(missing.IsOk()) << missing.GetError().Message();
    EXPECT_EQ(missing.Unwrap().pixels, withoutMarkers.Unwrap().pixels);
    camera.projectionMatrix = duct::math::float4x4::Ortho(-2, 2, -2, 2, .1F, 100);
    camera.viewProjectionMatrix = camera.projectionMatrix * camera.viewMatrix;
    captured[0].camera = duct::render_runtime::ViewExternalCamera{camera};
    captured[0].reflectionProbePreviews = {id};
    auto orthographic =
        RenderAndReadViewport(*setup_->context.platform, *setup_->context.device,
                              setup_->context.primaryPresentationTarget, *scene_->runtime,
                              *scene_->lifecycle, camera, {}, captured);
    ASSERT_TRUE(orthographic.IsOk()) << orthographic.GetError().Message();
    ExpectRgb(orthographic.Unwrap(), 64, 64, {1, 0, 0});
    ExpectRgb(orthographic.Unwrap(), 4, 4, {.02F, .03F, .04F});
}

TEST_F(ForwardLocalReflections, OverlapSamplesOnlyTheTwoSmallestHighestPriorityBoxes) {
    ASSERT_TRUE(PrepareLocal().IsOk());
    ASSERT_TRUE(
        AddProbe("red.ductreflection", 1, {-.5F, -.5F, -.5F}, {.5F, .5F, .5F}, {}, .1F, -2).IsOk());
    ASSERT_TRUE(
        AddProbe("green.ductreflection", 2, {-.75F, -.75F, -.75F}, {.75F, .75F, .75F}, {}, .1F, -2)
            .IsOk());
    ASSERT_TRUE(
        AddProbe("directions.ductreflection", 3, {-1, -1, -1}, {1, 1, 1}, {}, .1F, -2).IsOk());
    auto image = Capture(duct::render::IndirectLightingView::IndirectOnly);
    ASSERT_TRUE(image.IsOk()) << image.GetError().Message();
    ExpectRgb(image.Unwrap(), 64, 64, {.5F, .5F, 0});
    scene_->world.ForEachEntityWith<duct::scene::ReflectionProbe>([](auto, auto& probe) {
        if (probe.reflection.assetId.lo == 1)
            probe.priority = -1;
    });
    image = Capture(duct::render::IndirectLightingView::IndirectOnly);
    ASSERT_TRUE(image.IsOk()) << image.GetError().Message();
    ExpectRgb(image.Unwrap(), 64, 64, {1, 0, 0});
}

TEST_F(ForwardLocalReflections, BoxParallaxUsesCapturePositionToAlignDirectionFaces) {
    ASSERT_TRUE(PrepareLocal().IsOk());
    auto added =
        AddProbe("directions.ductreflection", 1, {-1, -1, -.1F}, {1, 1, .1F}, {-.9F, 0, 0}, 0);
    ASSERT_TRUE(added.IsOk());
    auto image = Capture(duct::render::IndirectLightingView::Normal);
    ASSERT_TRUE(image.IsOk()) << image.GetError().Message();
    ExpectRgb(image.Unwrap(), 64, 64,
              {1, 0, 0}); // Corrected ray hits +X, not the uncorrected blue +Z.
    scene_->world.TryGetComponent<duct::scene::ReflectionProbe>(added.Unwrap())->captureOffset.x =
        .9F;
    image = Capture(duct::render::IndirectLightingView::Normal);
    ASSERT_TRUE(image.IsOk()) << image.GetError().Message();
    ExpectRgb(image.Unwrap(), 64, 64, {0, 1, 1}); // -X is cyan.
}

TEST_F(ForwardLocalReflections, RoughnessUsesKnownMipColorsWithExplicitLod) {
    for (const auto roughness : {.045F, .5F, 1.0F}) {
        ASSERT_TRUE(PrepareLocal(roughness).IsOk());
        ASSERT_TRUE(AddProbe("roughness.ductreflection", 1).IsOk());
        auto image = Capture(duct::render::IndirectLightingView::Normal);
        ASSERT_TRUE(image.IsOk()) << image.GetError().Message();
        const float3 expected = roughness == .045F ? float3{.91F, .09F, 0}
                                : roughness == .5F ? float3{0, 1, 0}
                                                   : float3{0, 0, 1};
        ExpectRgb(image.Unwrap(), 64, 64, expected);
        ASSERT_TRUE(scene_->Shutdown().IsOk());
    }
}

TEST_F(ForwardLocalReflections, LocalSpecularLeavesGlobalDiffuseIrradianceUnchanged) {
    ASSERT_TRUE(PrepareLocal(.5F, DUCT_SHADER_DIR, 0, true).IsOk());
    ASSERT_TRUE(AddProbe("red.ductreflection", 1).IsOk());
    auto image = Capture(duct::render::IndirectLightingView::IndirectOnly);
    ASSERT_TRUE(image.IsOk()) << image.GetError().Message();
    ExpectRgb(image.Unwrap(), 64, 64, {.04F, .96F * 3.140625F / 3.14159265359F, 0});
}

TEST_F(ForwardLocalReflections, SkyVisibilityUsesDirectionRoughnessAndOnlyTheGlobalResidual) {
    using namespace duct;
    for (float roughness : {.045F, .5F, 1.0F}) {
        SCOPED_TRACE(roughness);
        ASSERT_TRUE(PrepareLocal(roughness).IsOk());
        auto& scene = *scene_;
        const core::SceneEntityId volumeId{0x9171, 1};
        const auto entity = scene.scene.CreateEntityWithId(volumeId).Unwrap();
        auto& volume = scene.world.AddComponent<scene::IrradianceVolume>(entity).Unwrap().get();
        ASSERT_TRUE(scene.scene.SetTransform(entity, {.scale = {2, 2, 2}}).IsOk());
        for (bool openForward : {false, true}) {
            auto data = tests::MakeUniformIrradianceVolume(
                volumeId, resource::MakeIrradianceGrid({{-1, -1, -1}, {1, 1, 1}}, 2).Unwrap());
            const auto geometry = resource::MakeIrradianceGeometryLayout(data.grid);
            for (std::uint32_t sample = 0; sample < data.grid.SkyProbeCount(); ++sample)
                for (std::uint32_t y = 0; y < 8; ++y)
                    for (std::uint32_t x = 0; x < 8; ++x) {
                        const auto source = resource::IrradianceBorderSource(x, y, 6);
                        const auto direction = math::UnpackNormalOctahedral(
                            {(source[0] - .5F) / 6, (source[1] - .5F) / 6});
                        const bool visible = openForward ? direction.z > 0 : direction.z < 0;
                        const std::array levels{0.0F, .25F, .75F, 1.0F};
                        for (std::uint32_t level = 0; level < levels.size(); ++level) {
                            const auto px = sample % geometry.columns * 16 + level / 2 * 8 + x;
                            const auto py = sample / geometry.columns * 24 + 16 + y;
                            const auto offset =
                                (py * geometry.columns * 16 + px) * 4 + level % 2 * 2;
                            const auto bits = math::FloatToHalfBits(visible ? levels[level] : 0);
                            data.geometry[offset] = static_cast<std::byte>(bits & 255);
                            data.geometry[offset + 1] = static_cast<std::byte>(bits >> 8);
                        }
                    }
            const auto index = openForward ? 2U : 1U;
            const AssetId asset{0x9172, index};
            const auto path = "/gi/sky_visibility/" + std::to_string(index);
            ASSERT_TRUE(
                scene.resources
                    .RegisterLoaded(path, resource::IrradianceVolumeResource(std::move(data)))
                    .IsOk());
            ASSERT_TRUE(scene.assets
                            .RegisterAsset(
                                asset, path,
                                resource::Traits<resource::IrradianceVolumeResource>::GetTypeHash())
                            .IsOk());
            volume.irradiance = {.assetId = asset};
            const float visibility = !openForward         ? 0
                                     : roughness == .045F ? .03375F
                                     : roughness == .5F   ? .5F
                                                          : 1.0F;
            auto global = Capture(render::IndirectLightingView::IndirectOnly);
            ASSERT_TRUE(global.IsOk()) << FormatError(global.GetError());
            ExpectRgb(global.Unwrap(), 64, 64, {0, 0, visibility});
            // The receiver is halfway through a local box's fade. Its red cube is already
            // captured lighting; only the remaining blue sky receives geometric occlusion.
            auto local =
                AddProbe("red.ductreflection", index, {-1, -1, -.1F}, {1, 1, .1F}, {}, .2F);
            ASSERT_TRUE(local.IsOk());
            auto mixed = Capture(render::IndirectLightingView::IndirectOnly);
            ASSERT_TRUE(mixed.IsOk()) << FormatError(mixed.GetError());
            ExpectRgb(mixed.Unwrap(), 64, 64, {.5F, 0, .5F * visibility});
            ASSERT_TRUE(scene.scene.DestroyEntity(local.Unwrap()).IsOk());
        }
        ASSERT_TRUE(scene_->Shutdown().IsOk());
    }
}

TEST_F(ForwardLocalReflections, UniformVolumeMatchesGlobalDiffuseWithoutChangingAoOrSpecular) {
    using namespace duct;
    ASSERT_TRUE(PrepareLocal(.5F, DUCT_SHADER_DIR, .25F, true).IsOk());
    auto& scene = *scene_;
    const AssetId aoId{0x9160, 1}, materialId{0x9160, 2};
    ASSERT_TRUE(scene.resources
                    .RegisterLoaded("/gi/ao", resource::TextureResource(
                                                  1, 1, resource::TextureFormat::R8G8B8A8_UNorm,
                                                  {std::byte{128}, std::byte{128}, std::byte{128},
                                                   std::byte{255}}))
                    .IsOk());
    ASSERT_TRUE(scene.assets
                    .RegisterAsset(aoId, "/gi/ao",
                                   resource::Traits<resource::TextureResource>::GetTypeHash())
                    .IsOk());
    resource::MaterialTextureSlots textures;
    textures.occlusionMap.texture.assetId = aoId;
    textures.metallicRoughnessMap.texture.assetId = {0x9104, 0};
    ASSERT_TRUE(scene.resources
                    .RegisterLoaded("/gi/material",
                                    MaterialResource({1, 1, 1, 1}, .25F, .5F, 1, {}, textures))
                    .IsOk());
    ASSERT_TRUE(scene.assets
                    .RegisterAsset(materialId, "/gi/material",
                                   resource::Traits<MaterialResource>::GetTypeHash())
                    .IsOk());
    scene.world.ForEachEntityWith<scene::MeshRenderer>(
        [&](auto, auto& renderer) { renderer.materials = {{.assetId = materialId}}; });
    const auto entity = scene.scene.CreateEntityWithId({0x9161, 1}).Unwrap();
    auto& volume = scene.world.AddComponent<scene::IrradianceVolume>(entity).Unwrap().get();
    ASSERT_TRUE(
        scene.scene.SetTransform(entity, {.position = {.5F, 0, 0}, .scale = {1, 2, 2}}).IsOk());
    auto data = tests::MakeUniformIrradianceVolume(
        {0x9161, 1}, resource::MakeIrradianceGrid({{0, -1, -1}, {1, 1, 1}}, 2).Unwrap(),
        {0, math::HalfBitsToFloat(0x4248), 0});
    const auto layout =
        resource::MakeIrradianceAtlasLayout(static_cast<std::uint32_t>(data.grid.ProbeCount()));
    const AssetId equalId{0x9162, 1}, blackId{0x9162, 2};
    ASSERT_TRUE(
        scene.resources.RegisterLoaded("/gi/equal", resource::IrradianceVolumeResource(data))
            .IsOk());
    ASSERT_TRUE(
        scene.assets
            .RegisterAsset(equalId, "/gi/equal",
                           resource::Traits<resource::IrradianceVolumeResource>::GetTypeHash())
            .IsOk());
    for (std::size_t pixel = 0; pixel < layout.SlotCount() * 64; ++pixel)
        for (std::size_t byte = 0; byte < 6; ++byte)
            data.irradiance[pixel * 8 + byte] = std::byte{0};
    ASSERT_TRUE(
        scene.resources
            .RegisterLoaded("/gi/black", resource::IrradianceVolumeResource(std::move(data)))
            .IsOk());
    ASSERT_TRUE(
        scene.assets
            .RegisterAsset(blackId, "/gi/black",
                           resource::Traits<resource::IrradianceVolumeResource>::GetTypeHash())
            .IsOk());
    const auto lightEntity = scene.scene.CreateEntity().Unwrap();
    auto& light = scene.world.AddComponent<scene::DirectionalLight>(lightEntity).Unwrap().get();
    light.intensity = 0;
    for (bool local : {false, true}) {
        if (local)
            ASSERT_TRUE(AddProbe("red.ductreflection", 1).IsOk());
        for (bool shadows : {false, true}) {
            light.castsShadow = shadows;
            for (auto mode :
                 {render::IndirectLightingView::Normal, render::IndirectLightingView::IndirectOnly,
                  render::IndirectLightingView::IndirectOff,
                  render::IndirectLightingView::AOOnly}) {
                SCOPED_TRACE(local);
                SCOPED_TRACE(shadows);
                SCOPED_TRACE(static_cast<int>(mode));
                volume.irradiance = {};
                auto global = Capture(mode);
                ASSERT_TRUE(global.IsOk()) << global.GetError().Message();
                volume.irradiance = {.assetId = equalId};
                auto equal = Capture(mode);
                ASSERT_TRUE(equal.IsOk()) << equal.GetError().Message();
                for (auto x : {48U, 80U}) {
                    const auto actual = ReadPixel(equal.Unwrap(), x, 64);
                    const auto expected = ReadPixel(global.Unwrap(), x, 64);
                    EXPECT_NEAR(actual.r, expected.r, 1);
                    EXPECT_NEAR(actual.g, expected.g, 1);
                    EXPECT_NEAR(actual.b, expected.b, 1);
                }
                const auto outside = ReadPixel(equal.Unwrap(), 48, 64);
                const auto inside = ReadPixel(equal.Unwrap(), 80, 64);
                EXPECT_NEAR(inside.r, outside.r, 1);
                EXPECT_NEAR(inside.g, outside.g, 1);
                EXPECT_NEAR(inside.b, outside.b, 1);
                if (mode == render::IndirectLightingView::Normal ||
                    mode == render::IndirectLightingView::IndirectOnly) {
                    EXPECT_GT(inside.g, 16);
                    EXPECT_GT(local ? inside.r : inside.b, 8);
                    volume.irradiance = {.assetId = blackId};
                    auto black = Capture(mode);
                    ASSERT_TRUE(black.IsOk()) << black.GetError().Message();
                    const auto dark = ReadPixel(black.Unwrap(), 80, 64);
                    EXPECT_LT(dark.g + 16, inside.g); // Proves the atlas is actually consumed.
                    EXPECT_NEAR(dark.r, inside.r, 1);
                    EXPECT_NEAR(dark.b, inside.b, 1);
                }
            }
        }
    }
}

TEST_F(ForwardLocalReflections, ShadowedProfileAndItsDiagnosticVariantKeepLocalSpecular) {
    ASSERT_TRUE(PrepareLocal().IsOk());
    ASSERT_TRUE(AddProbe("red.ductreflection", 1).IsOk());
    auto light = scene_->scene.CreateEntity();
    ASSERT_TRUE(light.IsOk());
    auto added = scene_->world.AddComponent<duct::scene::DirectionalLight>(light.Unwrap());
    ASSERT_TRUE(added.IsOk());
    added.Unwrap().get().castsShadow = true;
    added.Unwrap().get().intensity = 0;
    for (const auto mode : {duct::render::IndirectLightingView::Normal,
                            duct::render::IndirectLightingView::IndirectOnly}) {
        auto image = Capture(mode);
        ASSERT_TRUE(image.IsOk()) << image.GetError().Message();
        ExpectRgb(image.Unwrap(), 64, 64, {1, 0, 0});
    }
}

TEST_F(ForwardLocalReflections, ClusteredShadowedProfileKeepsProbeAndLightsTransparentReceiver) {
    ASSERT_TRUE(PrepareLocal().IsOk());
    ASSERT_TRUE(AddProbe("red.ductreflection", 1).IsOk());
    auto& scene = *scene_;
    const AssetId meshId{0x9130, 0}, materialId{0x9131, 0};
    RegisterMesh(scene.resources, scene.assets, meshId, "/reflection/transparent.mesh",
                 MakeQuadMesh(.25F, .70F, -.5F, .5F));
    RegisterMaterial(scene.resources, scene.assets, materialId, "/reflection/transparent.material",
                     {1, 1, 1, .5F}, MaterialAlphaMode::Blend);
    AddRenderable(scene.scene, scene.world, meshId, materialId, .15F);
    auto sun = scene.scene.CreateEntity();
    ASSERT_TRUE(sun.IsOk());
    auto directional = scene.world.AddComponent<duct::scene::DirectionalLight>(sun.Unwrap());
    ASSERT_TRUE(directional.IsOk());
    directional.Unwrap().get().castsShadow = true;
    directional.Unwrap().get().intensity = 0;
    auto local = scene.scene.CreateEntity();
    ASSERT_TRUE(local.IsOk());
    ASSERT_TRUE(scene.scene.SetTransform(local.Unwrap(), {.position = {0, 0, 1}}).IsOk());
    auto point = scene.world.AddComponent<duct::scene::PointLight>(local.Unwrap());
    ASSERT_TRUE(point.IsOk());
    point.Unwrap().get().color = {0, 1, 0};
    point.Unwrap().get().range = 5.0F;
    point.Unwrap().get().intensity = 0.0F;
    auto off = Capture(duct::render::IndirectLightingView::Normal);
    ASSERT_TRUE(off.IsOk()) << duct::FormatError(off.GetError());
    point.Unwrap().get().intensity = 2.0F;
    auto on = Capture(duct::render::IndirectLightingView::Normal);
    ASSERT_TRUE(on.IsOk()) << duct::FormatError(on.GetError());
    const auto offPixel = ReadPixel(off.Unwrap(), 64, 64);
    const auto onPixel = ReadPixel(on.Unwrap(), 64, 64);
    EXPECT_GT(offPixel.r, 100);
    EXPECT_EQ(onPixel.r, offPixel.r);
    EXPECT_GT(onPixel.g, offPixel.g + 8);
    EXPECT_EQ(onPixel.b, offPixel.b);
    EXPECT_GT(ReadPixel(on.Unwrap(), 93, 64).g, ReadPixel(off.Unwrap(), 93, 64).g + 8);
    auto indirect = Capture(duct::render::IndirectLightingView::IndirectOnly);
    ASSERT_TRUE(indirect.IsOk()) << duct::FormatError(indirect.GetError());
    EXPECT_EQ(indirect.Unwrap().pixels, off.Unwrap().pixels);
}

TEST_F(ForwardLocalReflections, RectangleMatchesDiffuseAndUnitFresnelSpecularReference) {
    using namespace duct;
    constexpr float roughness = .5F;
    constexpr double halfSize = .35;
    const auto prepared = PrepareLocal(roughness);
    ASSERT_TRUE(prepared.IsOk()) << FormatError(prepared.GetError());
    auto& scene = *scene_;
    const auto lamp = scene.scene.CreateEntity().Unwrap();
    ASSERT_TRUE(
        scene.scene.SetTransform(lamp, {.position = {0, 0, 1}, .rotation = math::Quat{1, 0, 0, 0}})
            .IsOk());
    ASSERT_TRUE(scene.world
                    .AddComponent<scene::RectangleLight>(
                        lamp, scene::RectangleLight{.luminance = 1,
                                                    .width = 2 * float(halfSize),
                                                    .height = 2 * float(halfSize),
                                                    .range = 10})
                    .IsOk());
    // PrepareLocal's global IBL is blue. Red isolates the local light in all three runs.
    const auto specular = CaptureLinear(1);
    ASSERT_TRUE(specular.IsOk()) << FormatError(specular.GetError());
    const auto setDielectric = [&](float albedo, AssetId id, const char* path) {
        const auto material = scene.resources.RegisterLoaded<MaterialResource>(
            path, MaterialResource({albedo, albedo, albedo, 1}, 0, roughness));
        ASSERT_TRUE(material.IsOk()) << FormatError(material.GetError());
        ASSERT_TRUE(
            scene.assets.RegisterAsset(id, path, resource::Traits<MaterialResource>::GetTypeHash())
                .IsOk());
        scene.world.ForEachEntityWith<scene::MeshRenderer>(
            [&](auto, auto& mesh) { mesh.materials = {{.assetId = id}}; });
    };
    ASSERT_NO_FATAL_FAILURE(setDielectric(1, {0x9130, 1}, "/reflection/white_dielectric"));
    const auto white = CaptureLinear(1);
    ASSERT_TRUE(white.IsOk()) << FormatError(white.GetError());
    ASSERT_NO_FATAL_FAILURE(setDielectric(0, {0x9130, 2}, "/reflection/black_dielectric"));
    const auto black = CaptureLinear(1);
    ASSERT_TRUE(black.IsOk()) << FormatError(black.GetError());

    using Vec = std::array<double, 3>;
    const auto dot = [](Vec a, Vec b) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; };
    const auto unit = [&](Vec a) {
        const double scale = 1 / std::sqrt(dot(a, a));
        return Vec{a[0] * scale, a[1] * scale, a[2] * scale};
    };
    const Vec normal = unit({1.0 / 255.0, 1.0 / 255.0, 1.0});
    constexpr double smithK = (1 + roughness) * (1 + roughness) / 8;
    constexpr double a2 = roughness * roughness * roughness * roughness;
    const double pi = std::acos(-1.0);
    constexpr int slices = 96;
    constexpr double step = 2 * halfSize / slices;
    std::vector<std::pair<double, double>> response;
    double sumMeasured = 0, sumReference = 0;
    double peakMeasured = 0, peakReference = 0, maxDiffuseError = 0;
    for (std::uint32_t y = 21; y < 78; y += 7) {
        for (std::uint32_t x = 29; x < 101; x += 9) {
            const double px = 2 * (x + .5) / kExtent.width - 1;
            const double py = 1 - 2 * (y + .5) / kExtent.height;
            const auto view = unit({-px, -py, 5});
            const double nv = dot(normal, view);
            const double gv = nv / (smithK + (1 - smithK) * nv);
            double specRef = 0, diffRef = 0;
            for (int j = 0; j < slices; ++j) {
                for (int i = 0; i < slices; ++i) {
                    const Vec ray{(i + .5) * step - halfSize - px, (j + .5) * step - halfSize - py,
                                  1};
                    const double distanceSq = dot(ray, ray);
                    const auto light = unit(ray);
                    const auto h =
                        unit({view[0] + light[0], view[1] + light[1], view[2] + light[2]});
                    const double nl = dot(normal, light);
                    const double nh = std::clamp(dot(normal, h), 0.0, 1.0);
                    const double denom = (1 - nh * nh) + a2 * nh * nh;
                    const double d = a2 / (pi * denom * denom);
                    const double gl = nl / (smithK + (1 - smithK) * nl);
                    const double vh = std::clamp(dot(view, h), 0.0, 1.0);
                    const double solid = step * step / (distanceSq * std::sqrt(distanceSq));
                    specRef += (d * gv * gl / (4 * nv)) * solid;
                    diffRef += .96 * (1 - std::pow(1 - vh, 5)) * nl / pi * solid;
                }
            }
            const double dx = (std::max)(std::abs(px) - halfSize, 0.0);
            const double dy = (std::max)(std::abs(py) - halfSize, 0.0);
            const double rr = (1 + dx * dx + dy * dy) / 100;
            const double window = (1 - rr * rr) * (1 - rr * rr);
            specRef *= window;
            diffRef *= window;
            const float spec = Sample(specular.Unwrap(), x, y, 0);
            const float diff = Sample(white.Unwrap(), x, y, 0) - Sample(black.Unwrap(), x, y, 0);
            ASSERT_TRUE(std::isfinite(spec) && std::isfinite(diff)) << x << ',' << y;
            EXPECT_GE(spec, 0.F);
            EXPECT_GE(diff, 0.F);
            maxDiffuseError = (std::max)(maxDiffuseError, std::abs(diff / diffRef - 1));
            response.emplace_back(spec, specRef);
            sumMeasured += spec;
            sumReference += specRef;
            peakMeasured = (std::max)(peakMeasured, double(spec));
            peakReference = (std::max)(peakReference, specRef);
        }
    }
    std::vector<double> localError;
    for (const auto [measured, reference] : response)
        if (reference >= .05 * peakReference)
            localError.push_back(std::abs(measured / reference - 1));
    ASSERT_FALSE(localError.empty());
    std::ranges::sort(localError);
    const auto p95 = localError[static_cast<std::size_t>(std::ceil(.95 * localError.size())) - 1];
    std::printf("[Rectangle LTC] unit-Fresnel integrated=%.3f%% peak=%.3f%% P95=%.3f%%; "
                "diffuse max=%.3f%%\n",
                100 * (sumMeasured / sumReference - 1), 100 * (peakMeasured / peakReference - 1),
                100 * p95, 100 * maxDiffuseError);
    EXPECT_NEAR(sumMeasured, sumReference, .08 * sumReference);
    EXPECT_NEAR(peakMeasured, peakReference, .12 * peakReference);
    EXPECT_LE(p95, .10);
    EXPECT_LE(maxDiffuseError, .03);
}

TEST_F(ForwardLocalReflections, ColoredRectangleResponseIsContinuousAcrossTheShadingHorizon) {
    using namespace duct;
    const auto prepared = PrepareLocal(.9F, DUCT_SHADER_DIR, 1, false, true);
    ASSERT_TRUE(prepared.IsOk()) << FormatError(prepared.GetError());
    auto& scene = *scene_;
    // Measure dim local radiance directly instead of subtracting two large FP16 IBL values.
    scene.world.ForEachEntityWith<scene::EnvironmentComponent>(
        [](auto, auto& environment) { environment.isActive = false; });
    const auto sun = scene.scene.CreateEntity().Unwrap();
    ASSERT_TRUE(scene.world
                    .AddComponent<scene::DirectionalLight>(
                        sun, scene::DirectionalLight{.intensity = 0, .ambientStrength = 0})
                    .IsOk());
    const AssetId normalId{0x9131, 0}, materialId{0x9131, 1};
    const float peak = std::sqrt(1.F - .35F * .35F);
    const std::array normal{math::FloatToHalfBits(.325F), math::FloatToHalfBits(.5F),
                            math::FloatToHalfBits(.5F + .5F * peak), math::FloatToHalfBits(1)};
    const auto bytes = std::as_bytes(std::span{normal});
    const auto loaded = scene.resources.RegisterLoaded<resource::TextureResource>(
        "/reflection/horizon_normal",
        resource::TextureResource(1, 1, resource::TextureFormat::R16G16B16A16_SFloat,
                                  {bytes.begin(), bytes.end()}));
    ASSERT_TRUE(loaded.IsOk()) << FormatError(loaded.GetError());
    ASSERT_TRUE(scene.assets
                    .RegisterAsset(normalId, "/reflection/horizon_normal",
                                   resource::Traits<resource::TextureResource>::GetTypeHash())
                    .IsOk());
    resource::MaterialTextureSlots slots;
    slots.metallicRoughnessMap.texture.assetId = {0x9104, 0};
    slots.normalMap.texture.assetId = normalId;
    ASSERT_TRUE(scene.resources
                    .RegisterLoaded<MaterialResource>(
                        "/reflection/horizon_metal",
                        MaterialResource({.9F, .04F, .04F, 1}, 1, .9F, 1, {}, slots))
                    .IsOk());
    ASSERT_TRUE(scene.assets
                    .RegisterAsset(materialId, "/reflection/horizon_metal",
                                   resource::Traits<MaterialResource>::GetTypeHash())
                    .IsOk());
    scene.world.ForEachEntityWith<scene::MeshRenderer>(
        [&](auto, auto& mesh) { mesh.materials = {{.assetId = materialId}}; });

    const auto lamp = scene.scene.CreateEntity().Unwrap();
    const float3 center{-.99F, 0, .14F};
    const auto rotation = math::TryFromToRotation({0, 0, 1}, math::Normalize(-center)).Unwrap();
    ASSERT_TRUE(scene.scene.SetTransform(lamp, {.position = center, .rotation = rotation}).IsOk());
    auto& light = scene.world
                      .AddComponent<scene::RectangleLight>(
                          lamp, scene::RectangleLight{.luminance = 1, .width = .1F, .height = .1F})
                      .Unwrap()
                      .get();
    std::array<float, 3> previous{};
    for (const auto vz : {.348F, .350F, .352F}) {
        SCOPED_TRACE(vz);
        auto camera = MakeExternalCameraView().Unwrap();
        camera.cameraPosition = 5 * float3{std::sqrt(1 - vz * vz), 0, vz};
        camera.viewMatrix = float4x4::TryLookAt(camera.cameraPosition, {}, {0, 1, 0}).Unwrap();
        camera.viewProjectionMatrix = camera.projectionMatrix * camera.viewMatrix;
        light.enabled = false;
        const auto off = CaptureLinear(0, {}, camera);
        ASSERT_TRUE(off.IsOk()) << FormatError(off.GetError());
        light.enabled = true;
        const auto on = CaptureLinear(1, {}, camera);
        ASSERT_TRUE(on.IsOk()) << FormatError(on.GetError());
        for (unsigned channel = 0; channel < previous.size(); ++channel) {
            SCOPED_TRACE(channel);
            const float radiance = Sample(on.Unwrap(), 64, 48, channel);
            const float dark = Sample(off.Unwrap(), 64, 48, channel);
            ASSERT_TRUE(std::isfinite(radiance));
            EXPECT_FLOAT_EQ(dark, 0.F);
            EXPECT_GE(radiance, dark);
            EXPECT_LE(radiance - dark, 1.01F); // Unit source luminance and metallic surface.
            if (vz != .348F)
                EXPECT_NEAR(radiance - dark, previous[channel], .2F * previous[channel] + .00001F);
            previous[channel] = radiance - dark;
        }
        EXPECT_GT(previous[0], .00001F);
    }
}

TEST_F(ForwardLocalReflections, AuthoredRectangleContributesWithShadowsReflectionsAndIrradiance) {
    using namespace duct;
    ASSERT_TRUE(PrepareLocal(.4F, DUCT_SHADER_DIR, .5F).IsOk());
    ASSERT_TRUE(AddProbe("red.ductreflection", 1).IsOk());
    auto& scene = *scene_;
    const core::SceneEntityId volumeId{0xa301, 1};
    const auto volumeEntity = scene.scene.CreateEntityWithId(volumeId).Unwrap();
    ASSERT_TRUE(scene.scene.SetTransform(volumeEntity, {.scale = {2, 2, 2}}).IsOk());
    auto& volume = scene.world.AddComponent<scene::IrradianceVolume>(volumeEntity).Unwrap().get();
    auto volumeData = tests::MakeUniformIrradianceVolume(
        volumeId, resource::MakeIrradianceGrid({{-1, -1, -1}, {1, 1, 1}}, 2).Unwrap(),
        {.1F, .2F, .3F});
    const AssetId volumeAsset{0xa302, 1};
    ASSERT_TRUE(scene.resources
                    .RegisterLoaded("/rectangle/irradiance",
                                    resource::IrradianceVolumeResource(std::move(volumeData)))
                    .IsOk());
    ASSERT_TRUE(
        scene.assets
            .RegisterAsset(volumeAsset, "/rectangle/irradiance",
                           resource::Traits<resource::IrradianceVolumeResource>::GetTypeHash())
            .IsOk());
    volume.irradiance = {.assetId = volumeAsset};
    const math::Quat towardReceiver{1, 0, 0, 0};
    auto sun = scene.scene.CreateEntity().Unwrap();
    ASSERT_TRUE(scene.scene.SetTransform(sun, {.rotation = towardReceiver}).IsOk());
    auto& directional = scene.world.AddComponent<scene::DirectionalLight>(sun).Unwrap().get();
    directional.castsShadow = true;
    directional.intensity = .25F;
    auto local = scene.scene.CreateEntity().Unwrap();
    ASSERT_TRUE(scene.scene.SetTransform(local, {.position = {0, 0, 1}, .rotation = towardReceiver})
                    .IsOk());
    ASSERT_TRUE(scene.world
                    .AddComponent<scene::PointLight>(
                        local, scene::PointLight{.color = {0, 1, 0}, .intensity = .1F})
                    .IsOk());
    ASSERT_TRUE(scene.world
                    .AddComponent<scene::SpotLight>(
                        local, scene::SpotLight{.color = {0, 0, 1}, .intensity = .1F})
                    .IsOk());
    auto panel = scene.scene.CreateEntity().Unwrap();
    ASSERT_TRUE(
        scene.scene.SetTransform(panel, {.position = {0, 0, .55F}, .rotation = towardReceiver})
            .IsOk());
    auto& rectangle = scene.world
                          .AddComponent<scene::RectangleLight>(
                              panel,
                              scene::RectangleLight{
                                  .luminance = 2, .width = 1.8F, .height = .6F, .enabled = false})
                          .Unwrap()
                          .get();
    auto off = CaptureLinear(2);
    ASSERT_TRUE(off.IsOk()) << FormatError(off.GetError());
    ASSERT_FALSE(scene.runtime->GetFrameDiagnostics().reflectionProbes.empty());
    rectangle.enabled = true;
    auto on = CaptureLinear(3);
    ASSERT_TRUE(on.IsOk()) << FormatError(on.GetError());
    auto evidence = tests::rendering::detail::CurrentGpuGateEvidenceRoot();
    ASSERT_TRUE(evidence.IsOk()) << FormatError(evidence.GetError());
    for (unsigned channel = 0; channel < 3; ++channel) {
        const auto before = Sample(off.Unwrap(), 64, 48, channel);
        const auto after = Sample(on.Unwrap(), 64, 48, channel);
        EXPECT_GT(after, before);
        std::printf("Full Forward center HDR channel %u: %.7g -> %.7g\n", channel, before, after);
    }
    if (evidence.Unwrap()) {
        for (const auto* frame : {&off.Unwrap(), &on.Unwrap()}) {
            std::vector<std::byte> packed;
            for (std::uint32_t y = 0; y < kExtent.height; ++y) {
                const auto start = frame->image.begin() + std::size_t(y) * frame->rowPitch;
                packed.insert(packed.end(), start, start + kExtent.width * 8);
            }
            auto written = tests::rendering::detail::WriteEvidenceBytes(
                *evidence.Unwrap(),
                frame == &off.Unwrap() ? "product-full-off.rgba16f" : "product-full-on.rgba16f",
                packed);
            ASSERT_TRUE(written.IsOk()) << FormatError(written.GetError());
        }
    }
    rectangle.enabled = false;
    auto restored = CaptureLinear(2);
    ASSERT_TRUE(restored.IsOk()) << FormatError(restored.GetError());
    EXPECT_EQ(restored.Unwrap().display.pixels, off.Unwrap().display.pixels);
}

TEST_F(ForwardLocalReflections, RepeatedFramesReuseResidencyAndClearingReferenceAllowsUnload) {
    ASSERT_TRUE(PrepareLocal().IsOk());
    auto added = AddProbe("red.ductreflection", 1);
    ASSERT_TRUE(added.IsOk());
    for (int i = 0; i < 4; ++i)
        ASSERT_TRUE(Capture(duct::render::IndirectLightingView::Normal).IsOk());
    const auto before = setup_->context.gpuRuntime->CaptureLedgerSnapshot();
    const auto resident = scene_->runtime->GetFrameDiagnostics().residency.current;
    EXPECT_EQ(resident.environmentCount, 2U);
    for (int i = 0; i < 6; ++i) {
        auto image = Capture(duct::render::IndirectLightingView::Normal);
        ASSERT_TRUE(image.IsOk()) << image.GetError().Message();
        ExpectRgb(image.Unwrap(), 64, 64, {1, 0, 0});
    }
    const auto after = setup_->context.gpuRuntime->CaptureLedgerSnapshot();
    EXPECT_EQ(after.runtimeAllocationLiveCount, before.runtimeAllocationLiveCount);
    EXPECT_EQ(after.descriptorLiveCount, before.descriptorLiveCount);
    EXPECT_EQ(scene_->runtime->GetFrameDiagnostics().residency.current.environmentBytes,
              resident.environmentBytes);
    auto* probe = scene_->world.TryGetComponent<duct::scene::ReflectionProbe>(added.Unwrap());
    probe->reflection = {};
    auto handle = scene_->resources.FindLoaded<duct::resource::ReflectionProbeResource>(
        "/reflection/1.ductreflection");
    ASSERT_TRUE(handle.IsOk());
    ASSERT_TRUE(scene_->resources.Unload(handle.Unwrap()).IsOk());
    auto cleared = Capture(duct::render::IndirectLightingView::Normal);
    ASSERT_TRUE(cleared.IsOk()) << cleared.GetError().Message();
    ExpectRgb(cleared.Unwrap(), 64, 64, {0, 0, 1});
    EXPECT_EQ(scene_->runtime->GetFrameDiagnostics().residency.current.environmentCount, 1U);
}

TEST_F(ForwardLocalReflections, LazyProfileOutlivesTheCreationShaderLibrary) {
    ASSERT_TRUE(PrepareLocal().IsOk());
    scene_->shaderLibrary.reset();
    ASSERT_TRUE(AddProbe("red.ductreflection", 1).IsOk());
    auto image = Capture(duct::render::IndirectLightingView::Normal);
    ASSERT_TRUE(image.IsOk()) << image.GetError().Message();
    ExpectRgb(image.Unwrap(), 64, 64, {1, 0, 0});
}

TEST_F(ForwardLocalReflections, NotBakedDoesNotChangeAnyPixel) {
    ASSERT_TRUE(PrepareLocal().IsOk());
    auto before = Capture(duct::render::IndirectLightingView::Normal);
    ASSERT_TRUE(before.IsOk());
    auto entity = scene_->scene.CreateEntity();
    ASSERT_TRUE(entity.IsOk());
    ASSERT_TRUE(scene_->world.AddComponent<duct::scene::ReflectionProbe>(entity.Unwrap()).IsOk());
    auto after = Capture(duct::render::IndirectLightingView::Normal);
    ASSERT_TRUE(after.IsOk()) << after.GetError().Message();
    EXPECT_EQ(before.Unwrap().pixels, after.Unwrap().pixels);
    EXPECT_TRUE(scene_->runtime->GetFrameDiagnostics().reflectionProbes.empty());
}

TEST_F(ForwardLocalReflections, GlobalOnlyMatchesVersionedRendererBaseline) {
    const auto path = std::filesystem::path(DUCT_INDIRECT_BASELINE_DIR) /
#if defined(DUCT_FORWARD_PIPELINE_TEST_BACKEND_D3D12)
                      "global-only-36121686.d3d12.rgba8";
#else
                      "global-only-36121686.vulkan.rgba8";
#endif
    std::ifstream file(path, std::ios::binary | std::ios::ate);
    ASSERT_TRUE(file.is_open()) << path;
    ASSERT_EQ(file.tellg(), static_cast<std::streamoff>(kCaptureWidth * kCaptureHeight * 4));
    std::vector<std::byte> expected(kCaptureWidth * kCaptureHeight * 4);
    file.seekg(0);
    file.read(reinterpret_cast<char*>(expected.data()), expected.size());
    ASSERT_FALSE(file.fail()) << path;
    ASSERT_TRUE(PrepareLocal().IsOk());
    auto image = Capture(duct::render::IndirectLightingView::Normal);
    auto repeat = Capture(duct::render::IndirectLightingView::Normal);
    ASSERT_TRUE(image.IsOk()) << image.GetError().Message();
    ASSERT_TRUE(repeat.IsOk()) << repeat.GetError().Message();
    EXPECT_EQ(image.Unwrap().pixels, repeat.Unwrap().pixels);
    EXPECT_EQ(image.Unwrap().pixels, expected);
}

TEST(ForwardMaterialNormals, Bc5ReconstructsZBeforeNormalScale) {
    using duct::resource::TextureFormat;
    using duct::resource::TextureResource;
    duct::tests::rendering::RequiredValidationDiagnosticsGuard validation;
    auto setup = duct::tests::rendering::CreateGpuWindowTestContext(
        {.windowTitle = "Forward BC5 normal sampling",
         .width = 128,
         .height = 128,
         .validationPolicy = duct::rhi::ValidationPolicy::Required,
         .preferredBackend = kBackend,
         .surfaceIntent = kSurfaceIntent});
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

#if defined(DUCT_FORWARD_PIPELINE_TEST_BACKEND_D3D12)
TEST(D3D12ForwardPipeline, MipFilteringAndPerSlotUvTransform) {
    RunMaterialSamplingCapture();
}
TEST(D3D12ForwardPipeline, MaterialCullMaskAndReflectedWorldNormals) {
    RunMaterialRasterizationCapture();
}
TEST(D3D12ForwardPipeline, LitAndWireframeViewsProduceDistinctOutputs) {
    RunLitAndWireframeCapture();
}
TEST(D3D12ForwardPipeline, ReadOnlyDepthPreservesSampledValuesAndRejectsWritingPipeline) {
    VerifyReadOnlyDepthPreservation();
}
TEST(D3D12ForwardPipeline, SortedBlendAndDepthReadReachViewportReadback) {
    RunForwardDepthCapture(false);
}
TEST(D3D12ForwardPipeline, TransparentGridOutlinePreservesDepthClassification) {
    RunForwardDepthCapture(true);
}
TEST(D3D12ForwardPipeline, WarningPressureEvictsAgedResidencyAndKeepsPins) {
    RunAgedResidencyPressureScenario(duct::gpu_runtime::MemoryPressureLevel::Warning, true);
}
TEST(D3D12ForwardPipeline, NormalPressureKeepsAgedResidencyResident) {
    RunAgedResidencyPressureScenario(duct::gpu_runtime::MemoryPressureLevel::Normal, false);
}
#else
TEST(ForwardTransparency, MipFilteringAndPerSlotUvTransform) {
    RunMaterialSamplingCapture();
}
TEST(ForwardTransparency, MaterialCullMaskAndReflectedWorldNormals) {
    RunMaterialRasterizationCapture();
}
TEST(ForwardTransparency, LitAndWireframeViewsProduceDistinctOutputs) {
    RunLitAndWireframeCapture();
}
TEST(ForwardTransparency, ReadOnlyDepthPreservesSampledValuesAndRejectsWritingPipeline) {
    VerifyReadOnlyDepthPreservation();
}
TEST(ForwardTransparency, SortedBlendAndDepthReadReachViewportReadback) {
    RunForwardDepthCapture(false);
}
TEST(ForwardTransparency, TransparentGridOutlinePreservesDepthClassification) {
    RunForwardDepthCapture(true);
}
TEST(ForwardTransparency, WarningPressureEvictsAgedResidencyAndKeepsPins) {
    RunAgedResidencyPressureScenario(duct::gpu_runtime::MemoryPressureLevel::Warning, true);
}
TEST(ForwardTransparency, NormalPressureKeepsAgedResidencyResident) {
    RunAgedResidencyPressureScenario(duct::gpu_runtime::MemoryPressureLevel::Normal, false);
}
#endif
