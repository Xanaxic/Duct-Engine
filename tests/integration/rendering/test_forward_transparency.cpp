#include "editor-app/app/product/editor_lighting_bake.h"
#include "editor-app/app/workbench/document/editor_scene_document.h"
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
#include "engine/rendering/pipelines/forward/forward_render_pipeline.h"
#include "engine/rendering/pipelines/forward_runtime_provider/forward_runtime_provider.h"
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
#include "engine/rendering/scene_renderer/render_camera.h"
#include "engine/rendering/shader_system/shader_library.h"
#include "engine/resource/asset_manifest.h"
#include "engine/resource/asset_registry.h"
#include "engine/resource/mesh_artifact.h"
#include "engine/resource/resource_registry.h"
#include "engine/resource/resource_traits.h"
#include "engine/resource/resource_types/environment_resource.h"
#include "engine/resource/resource_types/material_resource.h"
#include "engine/resource/resource_types/mesh_resource.h"
#include "engine/resource/resource_types/texture_resource.h"
#include "engine/scene/components/environment.h"
#include "engine/scene/components/irradiance_volume.h"
#include "engine/scene/components/light.h"
#include "engine/scene/components/mesh_renderer.h"
#include "engine/scene/components/reflection_probe.h"
#include "engine/scene/components/transform.h"
#include "engine/scene/scene_world.h"
#include "engine/scene/systems/compute_world_transforms.h"
#include "engine/ui/editor_framework/edit_context.h"
#include "engine/ui/editor_framework/editor_document_registry.h"
#include "engine/ui/editor_framework/editor_project_session.h"
#include "tests/shared/irradiance_volume_fixture.h"
#include "tests/shared/normal_transform_gltf.h"
#include "tests/shared/reflection_probe_fixture.h"
#include "tests/shared/rendering/forward_gpu_scene.h"
#include "tests/shared/rendering/gpu_failure_evidence.h"
#include "tests/shared/rendering/gpu_test_helpers.h"
#include "tests/shared/rendering/presentation_clear_frame.h"
#include "tests/shared/rendering/required_validation_diagnostics_guard.h"
#include "tests/shared/temp_dir.h"
#include "tools/asset_importer/mesh_import.h"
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
#include <limits>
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
    const std::function<duct::Result<void>(duct::frame_graph::Graph&)>& appendReadback = {})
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
    auto extract = runtime.Extract(frame.snapshot, frame.frameContext, std::move(views));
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

    auto execute = graph.Execute(device, *commandList, *physicalization);
    if (execute.IsErr()) {
        return abortFrame(execute.GetError().Code(),
                          "FrameGraph::Execute: " + std::string(execute.GetError().Message()));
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
            {.passes = {{.id = "grid",
                         .phases = {duct::render::OverlayPhase::SceneColorBeforeTonemap},
                         .readsSceneDepth = true,
                         .writesSceneColor = true,
                         .pass = grid.Unwrap()},
                        {.id = "outline",
                         .phases = {duct::render::OverlayPhase::ViewportColorAfterTonemap},
                         .readsSceneDepth = true,
                         .writesSceneColor = false,
                         .readsViewportColor = true,
                         .writesViewportColor = true,
                         .pass = outline.Unwrap()}}});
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
    auto resourcesResult = pp::CreateTonemapPassResources(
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
    ASSERT_TRUE(pp::BindTonemapPassInput(gpu, resources, depth.Unwrap()).IsOk());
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
        auto probe = pp::AddTonemapPass(graph, resources,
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
         .extent = {kCaptureWidth, kCaptureHeight}},
        {.outputId = {"forward_transparency.wireframe"},
         .camera = duct::render_runtime::ViewExternalCamera{camera.Unwrap()},
         .shading = duct::render_runtime::ViewWireframeShading{{0, 1, 0, 1}},
         .extent = {kCaptureWidth, kCaptureHeight}}};
    auto lit = RenderAndReadViewport(*setup.context.platform, device,
                                     setup.context.primaryPresentationTarget, *scene.runtime,
                                     *scene.lifecycle, camera.Unwrap(), {}, views);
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
    void SetUp() override {
        setup_.emplace(duct::tests::rendering::CreateGpuWindowTestContext(
            {.windowTitle = "Forward mesh attributes",
             .width = 128,
             .height = 128,
             .validationPolicy = duct::rhi::ValidationPolicy::Required,
             .preferredBackend = kBackend,
             .surfaceIntent = kSurfaceIntent}));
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

class ForwardIndirectLighting : public ForwardMeshAttributes {
  protected:
    auto Prepare(std::uint8_t ao, bool direct = false, float3 emissive = {},
                 std::optional<std::uint16_t> irradiance = std::nullopt) -> duct::Result<void> {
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
        DUCT_TRY_ASSIGN([[maybe_unused]] auto materialHandle,
                        scene.resources.RegisterLoaded<MaterialResource>(
                            "/indirect/white.material",
                            MaterialResource({1, 1, 1, 1}, 0, 1, 1, emissive, slots)));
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
            for (int face = 0; face != 6; ++face) {
                for (int component = 0; component != 4; ++component) {
                    const std::uint16_t value = component == 3 ? 0x3c00 : *irradiance;
                    desc.irradiancePixels.push_back(static_cast<std::byte>(value & 255));
                    desc.irradiancePixels.push_back(static_cast<std::byte>(value >> 8));
                }
            }
            DUCT_TRY_ASSIGN(auto environment,
                            duct::resource::CreateEnvironmentResource(std::move(desc)));
            const AssetId environmentId{0x8104, 0};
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
                                    std::vector<std::byte>(4), 1)));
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
                                       .extent = {kCaptureWidth, kCaptureHeight}}});
    }
    void TearDown() override {
        if (scene_) {
            auto stopped = scene_->Shutdown();
            EXPECT_TRUE(stopped.IsOk()) << stopped.GetError().Message();
        }
    }
    std::unique_ptr<duct::tests::rendering::ForwardGpuScene> scene_;
};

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
        std::shared_ptr<const duct::scene_renderer::RenderIrradianceVolume> irradiance = {})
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

    auto Prefill(unsigned i, float3 a, float3 b) -> duct::Result<AtlasHandle> {
        using namespace duct;
        std::array<std::uint16_t, 8 * 4 * 4> rgba{};
        for (unsigned pixel = 0; pixel < 32; ++pixel) {
            const auto c = pixel % 8 < 4 ? a : b;
            unsigned channel = 0;
            for (float v : {c.x, c.y, c.z, 1.0F})
                rgba[4 * pixel + channel++] = math::FloatToHalfBits(v);
        }
        const auto data = std::as_bytes(std::span(rgba));
        return scene_->resources.RegisterLoaded(
            "/lightmaps/atlas" + std::to_string(i),
            resource::TextureResource(8, 4, resource::TextureFormat::R16G16B16A16_SFloat,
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
        DUCT_TRY_ASSIGN(auto point, sc.scene.CreateEntity());
        DUCT_TRY(sc.scene.SetTransform(point, {.position = {-.6F, 0, 1}}));
        DUCT_TRY_ASSIGN(auto pl, sc.world.AddComponent<scene::PointLight>(point));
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
        EXPECT_EQ(frame.table[13] + frame.table[29], 1U);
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

TEST_F(ForwardIrradianceCapture, WrappedWeightsRetainTheProbeBehindTheReceiverNormal) {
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
    // Receiver x=2, probes x=+/-3: trilinear weights (1/6,5/6), wrapped weights (1.2,.2).
    // The finite center-texel footprint perturbs these by less than the stated tolerance.
    EXPECT_NEAR(pixel.x, .25F + .96F * 6 / 11, .008F);
    EXPECT_NEAR(pixel.y, .25F + .96F * 5 / 11, .008F);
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

        bake = std::make_unique<duct::editor::LightingBake>(scene.resources, scene.assets,
                                                            *setup.context.gpuRuntime,
                                                            *scene.runtime, &documentResources);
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
    bool measuredDirect = false;
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::minutes(5);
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
                    std::printf(
                        "[GI_CAVITY] open=%d spacing=%g phase=%g P=%zu firstRoundE=%.9g ref=%.9g\n",
                        int(open), spacing, phase, i, e.Unwrap(), reference[i]);
                    if (open && i < 2)
                        EXPECT_NEAR(e.Unwrap(), reference[i], .1 * reference[i]);
                    else
                        EXPECT_LE(e.Unwrap(), .01 * reference[i < 2 ? i : 0]);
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
        const float3 p{positions[sample], -.1F, 0}, q = p + float3{0, .02F, 0};
        std::array<int, 3> base{};
        const auto step = data.grid.Spacing();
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
                    if (sample == 0)
                        std::printf("[GI_CAVITY_NEIGHBOR] open=%d spacing=%g phase=%g i=%u "
                                    "p=(%g,%g,%g) valid=%d visible=%d trilinear=%g\n",
                                    int(open), spacing, phase, i, pos.x, pos.y, pos.z, int(valid),
                                    int(visible), trilinear);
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
    EXPECT_EQ(bake->StatusText(), "Not baked");
    const auto image = Draw();
    ASSERT_TRUE(image.IsOk()) << FormatError(image.GetError());
    EXPECT_EQ(volume.irradiance.assetId, id);
    EXPECT_FALSE(bake->HasWork());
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
        editorRequest.previewOnly = true;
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
    editorRequest.previewOnly = false;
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

TEST_F(ForwardIrradiancePreview, BakeDuringPreviewReflectionsResumesCompletedGiBeforeRecapture) {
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
                    EXPECT_NE(bake->IrradianceForFrame(), preview);
                    ++reflectionFaces;
                }
            }
        }
        auto image = Draw();
        ASSERT_TRUE(image.IsOk()) << duct::FormatError(image.GetError());
    }
    EXPECT_EQ(bake->Status().phase, duct::editor::LightingBakePhase::Complete);
    EXPECT_EQ(finalFaces, 6U);
    EXPECT_EQ(reflectionFaces, 6U);
    EXPECT_EQ(bake->ProbeState(*scene.scene.GetSceneId(reflection)).validity,
              duct::editor::LightingProbeValidity::NotSaved);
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
    editorRequest.previewOnly = false;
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
    editorRequest.previewOnly = false;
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

TEST_F(ForwardIrradiancePreview, PublishedGiIsReusedOnlyWhileReflectionsAreStale) {
    using namespace duct;
    const auto probe = scene.scene.CreateEntity().Unwrap();
    ASSERT_TRUE(scene.world.AddComponent<scene::ReflectionProbe>(probe).IsOk());
    probeEntities.push_back(probe);
    const auto id = *scene.scene.GetSceneId(probe);
    ASSERT_NO_FATAL_FAILURE(UseProjectSource());
    editorRequest.previewOnly = false;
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
    // With no stale stage left, a manual Bake is deliberately a fresh complete bake.
    bake->Bake();
    ASSERT_TRUE(bake->Observe(editorRequest, false, projectAssets).IsOk());
    EXPECT_EQ(bake->Status().stage, editor::LightingBakeStage::IrradiancePreview);
    EXPECT_TRUE(bake->StatusText().starts_with("Placing probes "));
    bake->Cancel();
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
    editorRequest.previewOnly = false;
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
    EXPECT_EQ(bake->StatusText(), "Out of date");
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
    // A complete matching checkpoint continues at Final, without placement or Preview recapture.
    Request();
    EXPECT_EQ(bake->Status().stage, duct::editor::LightingBakeStage::IrradianceFinal);
    ASSERT_NO_FATAL_FAILURE(finish(true));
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
    const auto before = *scene.world.TryGetComponent<duct::scene::Transform>(probeEntities[0]);
    auto after = before;
    after.position.x += .1F;
    ASSERT_TRUE(commands
                    .Execute(std::make_unique<duct::editor_documents::SetTransformCommand>(
                                 *scene.scene.GetSceneId(probeEntities[0]), before, after),
                             document->CommandContext())
                    .IsOk());
    ASSERT_TRUE(bake->Observe(editorRequest, false, projectAssets).IsOk());
    EXPECT_EQ(bake->StatusText(), "Out of date");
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
                                                  &documentResources);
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
    EXPECT_EQ(bake->StatusText(), "Not baked");
    EXPECT_EQ(bake->ActivityText(), "Failed");
    EXPECT_EQ(bake->TakeFeedback(), "Lighting bake failed: Fixture allocation failure");
    const auto logs = duct::log::SnapshotRecentEntries();
    EXPECT_TRUE(std::ranges::any_of(logs.entries, [](const auto& entry) {
        return entry.entry.level == duct::log::Level::Warn &&
               entry.entry.message.find("Fixture allocation failure") != std::string::npos &&
               entry.entry.message.find("Publishing fixture") != std::string::npos;
    }));
    // A derived reflection output is never a source asset, even after failure.
    bake->NotifyAssetsChanged(std::array{AssetId{0x3344, 99}});
    ASSERT_TRUE(bake->Observe(editorRequest, false, projectAssets).IsOk());
    EXPECT_EQ(bake->ActivityText(), "Failed");
    EXPECT_TRUE(bake->TakeFeedback().empty());
    ASSERT_TRUE(bake->Request(editorRequest).IsOk());
    ASSERT_TRUE(bake->Request(editorRequest).IsOk());
    EXPECT_EQ(bake->ProbeText(firstId), "Not baked · Queued");
    EXPECT_EQ(bake->StatusText(), "Not baked");
    EXPECT_EQ(bake->ActivityText(), "Queued");
    bake->Cancel();
    EXPECT_EQ(bake->ProbeText(firstId), "Not baked · Cancelled");
    EXPECT_EQ(bake->StatusText(), "Not baked");
    EXPECT_EQ(bake->ActivityText(), "Cancelled");
}

TEST_F(ForwardReflectionBake, AutoPolicyWaitsForGestureAndManualIntentSurvivesEditsUntilCancel) {
    ASSERT_NO_FATAL_FAILURE(UseProjectSource());
    ASSERT_TRUE(bake->Observe(editorRequest, false, projectAssets).IsOk());
    EXPECT_FALSE(bake->AutoPreview());
    EXPECT_FALSE(bake->HasWork());
    EXPECT_EQ(bake->ProbeText(*scene.scene.GetSceneId(probeEntities[0])), "Not baked");
    EXPECT_EQ(bake->StatusText(), "Not baked");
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

TEST_F(ForwardReflectionBake, QueuedRequestCannotRestartADestroyedDocument) {
    ASSERT_NO_FATAL_FAILURE(Request());
    ASSERT_NO_FATAL_FAILURE(Low());
    Request();
    EXPECT_EQ(bake->Status().phase, duct::editor::LightingBakePhase::Queued);
    ++generation;
    document.reset();
    ASSERT_TRUE(bake->Poll().IsOk());
    ASSERT_NO_FATAL_FAILURE(AdvanceUntil(
        [&] { return bake->Status().diagnostic == "Queued document changed; request discarded"; }));
    ExpectRetained(duct::editor::LightingPreviewValidity::Stale);
    EXPECT_EQ(bake->Status().diagnostic, "Queued document changed; request discarded");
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
    ASSERT_NO_FATAL_FAILURE(Request());
    ASSERT_NO_FATAL_FAILURE(Low());
    ASSERT_NO_FATAL_FAILURE(Complete());
    EditSource();
    ASSERT_TRUE(bake->Poll().IsOk());
    EXPECT_EQ(bake->Status().phase, duct::editor::LightingBakePhase::Idle);
    EXPECT_EQ(bake->Status().preview, duct::editor::LightingPreviewValidity::Stale);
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
    EXPECT_EQ(bake->StatusText(), "Not saved");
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
    EXPECT_EQ(bake->StatusText(), "Not baked");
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
    EXPECT_EQ(bake->StatusText(), "Out of date");
    ASSERT_TRUE(bake->Request(editorRequest).IsOk());
    ASSERT_TRUE(bake->Request(editorRequest).IsOk());
    EXPECT_EQ(bake->ProbeText(*scene.scene.GetSceneId(probeEntities[0])), "Out of date · Queued");
    EXPECT_EQ(bake->StatusText(), "Out of date");
    EXPECT_EQ(bake->ActivityText(), "Queued");
}

TEST_F(ForwardReflectionBake, CancellingFinalEncodingDoesNotPublishOrLoseTheFp16Preview) {
    ASSERT_NO_FATAL_FAILURE(UseProjectSource());
    ASSERT_TRUE(bake->Observe(editorRequest, false, projectAssets).IsOk());
    ASSERT_NO_FATAL_FAILURE(Request());
    ASSERT_NO_FATAL_FAILURE(Complete());
    bake->Bake();
    ASSERT_TRUE(bake->Observe(editorRequest, false, projectAssets).IsOk());
    ASSERT_NO_FATAL_FAILURE(Complete()); // An entirely fresh manual Bake re-captures first.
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
    bake->Bake();
    ASSERT_TRUE(bake->Observe(editorRequest, false, projectAssets).IsOk());
    ASSERT_NO_FATAL_FAILURE(Complete()); // An entirely fresh manual Bake re-captures first.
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
                                       *scene.runtime);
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
    // Publishing output does not invalidate its own input; rebaking identical input
    // changes phase, not the validity or saved state of the retained final snapshot.
    ASSERT_TRUE(bake->Request({.world = &scene.scene,
                               .document = document.get(),
                               .documentGeneration = [&] { return generation; },
                               .quality = {.cubeSize = 4, .sampleStages = {1, 4}}})
                    .IsOk());
    EXPECT_EQ(bake->Status().phase, duct::editor::LightingBakePhase::Capturing);
    EXPECT_EQ(bake->Status().preview, duct::editor::LightingPreviewValidity::Current);
    EXPECT_TRUE(bake->Status().published);
    bake->Cancel();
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
    ASSERT_TRUE(
        scene_->runtime
            ->ConfigureOverlayPasses(
                {.passes = {{.id = "volume_bounds",
                             .phases = {duct::render::OverlayPhase::ViewportColorAfterTonemap},
                             .readsSceneDepth = true,
                             .writesSceneColor = false,
                             .writesViewportColor = true,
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
                {.passes = {{.id = "grid",
                             .phases = {duct::render::OverlayPhase::SceneColorBeforeTonemap},
                             .readsSceneDepth = true,
                             .writesSceneColor = true,
                             .pass = grid.Unwrap()}}})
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
