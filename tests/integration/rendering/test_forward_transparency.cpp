// Integration test: Forward transparency product path.
//
// Builds a small deterministic ECS scene and renders it through:
// Instance -> ForwardPipeline -> FrameGraph -> RHI.
// The test reads back the product ViewportTexture output and verifies sorted
// alpha blending plus read-only depth behavior. It is not a command-list-only
// smoke test and does not inspect screenshots manually.

#include "engine/core/error/error_code.h"
#include "engine/core/error/result.h"
#include "engine/core/identity/asset_id.h"
#include "engine/core/io/vfs.h"
#include "engine/core/log/log.h"
#include "engine/core/math/mat4.h"
#include "engine/core/math/quat.h"
#include "engine/core/math/vec3.h"
#include "engine/core/math/vec4.h"
#include "engine/ecs/world.h"
#include "engine/jobs/job_system.h"
#include "engine/rendering/frame_graph/frame_graph.h"
#include "engine/rendering/gpu_runtime/gpu_runtime.h"
#include "engine/rendering/overlays/analytic_grid_overlay.h"
#include "engine/rendering/overlays/editor_selection_outline.h"
#include "engine/rendering/pipelines/forward/forward_render_pipeline.h"
#include "engine/rendering/pipelines/forward_runtime_provider/forward_runtime_provider.h"
#include "engine/rendering/postprocess/tonemap_pass.h"
#include "engine/rendering/render_core/render_frame_lifecycle.h"
#include "engine/rendering/render_residency/render_residency_manager.h"
#include "engine/rendering/render_runtime/render_runtime_instance.h"
#include "engine/rendering/render_runtime/render_view_request.h"
#include "engine/rendering/rhi/rhi_config.h"
#include "engine/rendering/rhi/rhi_device.h"
#include "engine/rendering/scene_renderer/render_camera.h"
#include "engine/rendering/shader_system/shader_library.h"
#include "engine/resource/asset_registry.h"
#include "engine/resource/resource_registry.h"
#include "engine/resource/resource_traits.h"
#include "engine/resource/resource_types/material_resource.h"
#include "engine/resource/resource_types/mesh_resource.h"
#include "engine/scene/components/light.h"
#include "engine/scene/components/mesh_renderer.h"
#include "engine/scene/components/transform.h"
#include "engine/scene/scene_world.h"
#include "engine/scene/systems/compute_world_transforms.h"
#include "tests/shared/rendering/gpu_failure_evidence.h"
#include "tests/shared/rendering/gpu_test_helpers.h"
#include "tests/shared/rendering/presentation_clear_frame.h"
#include "tests/shared/rendering/required_validation_diagnostics_guard.h"

#include <gtest/gtest.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <memory>
#include <optional>
#include <span>
#include <string>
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

[[nodiscard]] auto CreateForwardPipelineGpuWindowTestContext(
    const duct::tests::rendering::GpuWindowTestContextDesc& desc,
    duct::gpu_runtime::MemoryPressureLevel deterministicPressureLevel =
        duct::gpu_runtime::MemoryPressureLevel::Normal)
    -> duct::tests::rendering::GpuWindowSetupResult {
#if defined(DUCT_FORWARD_PIPELINE_TEST_BACKEND_D3D12)
    duct::tests::rendering::GpuWindowSetupResult result;

    duct::platform::InitDesc platformDesc;
    platformDesc.appName = desc.appName;
    auto platformResult = duct::platform::Platform::Create(platformDesc);
    if (platformResult.IsErr()) {
        result.status = duct::tests::rendering::GpuWindowSetupStatus::Skip;
        result.error = platformResult.GetError().Code();
        result.step = "Platform::Create";
        result.message = platformResult.GetError().Message();
        return result;
    }
    result.context.platform.emplace(std::move(platformResult).Unwrap());

    duct::platform::WindowDesc windowDesc;
    windowDesc.title = desc.windowTitle;
    windowDesc.width = desc.width;
    windowDesc.height = desc.height;
    windowDesc.resizable = desc.resizable;
    windowDesc.vsync = duct::platform::VsyncMode::Off;
    windowDesc.surfaceIntent = duct::platform::WindowSurfaceIntent::NativeHandleOnly;
    auto windowResult = result.context.platform->CreateWindow(windowDesc);
    if (windowResult.IsErr()) {
        result.status = duct::tests::rendering::GpuWindowSetupStatus::Skip;
        result.error = windowResult.GetError().Code();
        result.step = "Platform::CreateWindow";
        result.message = windowResult.GetError().Message();
        return result;
    }
    result.context.window.emplace(std::move(windowResult).Unwrap());

    duct::rhi::Config rhiConfig;
    rhiConfig.preferredBackend = duct::rhi::Backend::D3D12;
    rhiConfig.validationPolicy = desc.validationPolicy;
    rhiConfig.maxFramesInFlight = desc.maxFramesInFlight;

    auto adapterSelection =
        duct::tests::rendering::SelectGpuTestAdapter(rhiConfig, *result.context.window);
    if (adapterSelection.status != duct::tests::rendering::GpuWindowSetupStatus::Ready) {
        result.status = adapterSelection.status;
        result.error = adapterSelection.error;
        result.step = adapterSelection.step;
        result.message = std::move(adapterSelection.message);
        return result;
    }
    result.context.adapter = *adapterSelection.adapter;

    auto deviceResult =
        duct::rhi::CreateDevice(rhiConfig, *adapterSelection.adapter, *result.context.window);
    if (deviceResult.IsErr()) {
        result.status = duct::tests::rendering::GpuWindowSetupStatus::Skip;
        result.error = deviceResult.GetError().Code();
        result.step = "CreateRHIDevice";
        result.message = deviceResult.GetError().Message();
        return result;
    }
    auto created = std::move(deviceResult).Unwrap();
    result.context.device = std::move(created.device);
    result.context.primaryPresentationTarget = created.primaryPresentationTarget;

    if (result.context.device->GetBackend() != duct::rhi::Backend::D3D12) {
        result.status = duct::tests::rendering::GpuWindowSetupStatus::Fail;
        result.error = duct::ErrorCode::InvalidData;
        result.step = "CreateRHIDevice";
        result.message = "RHI device backend is not D3D12";
        return result;
    }

    auto runtimeResult = duct::gpu_runtime::Runtime::Create(
        duct::gpu_runtime::CreateDesc{.device = result.context.device.get(),
                                      .deterministicPressureLevel = deterministicPressureLevel});
    if (runtimeResult.IsErr()) {
        result.status = duct::tests::rendering::GpuWindowSetupStatus::Fail;
        result.error = runtimeResult.GetError().Code();
        result.step = "GpuRuntime::Create";
        result.message = runtimeResult.GetError().Message();
        return result;
    }
    result.context.gpuRuntime =
        std::make_unique<duct::gpu_runtime::Runtime>(std::move(runtimeResult).Unwrap());
    result.status = duct::tests::rendering::GpuWindowSetupStatus::Ready;
    result.step = "CreateForwardPipelineGpuWindowTestContext";
    return result;
#else
    auto result = duct::tests::rendering::CreateGpuWindowTestContext(desc);
    if (result.status != duct::tests::rendering::GpuWindowSetupStatus::Ready ||
        deterministicPressureLevel == duct::gpu_runtime::MemoryPressureLevel::Normal) {
        return result;
    }
    // The shared non-D3D12 context cannot inject a deterministic pressure level, so replace its
    // fresh runtime before any pipeline is created against it.
    auto runtimeResult = duct::gpu_runtime::Runtime::Create(duct::gpu_runtime::CreateDesc{
        .device = result.context.device.get(),
        .deterministicPressureLevel = deterministicPressureLevel,
    });
    if (runtimeResult.IsErr()) {
        result.status = duct::tests::rendering::GpuWindowSetupStatus::Fail;
        result.error = runtimeResult.GetError().Code();
        result.step = "GpuRuntime::Create";
        result.message = runtimeResult.GetError().Message();
        return result;
    }
    result.context.gpuRuntime =
        std::make_unique<duct::gpu_runtime::Runtime>(std::move(runtimeResult).Unwrap());
    return result;
#endif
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

[[nodiscard]] auto CreateFrameLifecycle()
    -> duct::Result<std::unique_ptr<duct::render::FrameLifecycle>> {
    auto lifecycleResult = duct::render::FrameLifecycle::Create(duct::render::FrameLifecycleDesc{
        .framesInFlight =
            duct::render::FramesInFlightConfig{.maxFramesInFlight = 2, .cpuSubmitLead = 1},
        .backPressurePolicy = duct::render::FrameBackPressurePolicy::RejectWhenUnsafe,
        .ownerThreadPolicy = duct::render::OwnerThreadAccessPolicy::SingleOwnerThread,
        .ownerToken = kRenderOwner,
    });
    if (lifecycleResult.IsErr()) {
        return duct::PropagateError(std::move(lifecycleResult).TakeError(),
                                    "RenderFrameLifecycle::Create");
    }

    return duct::Result<std::unique_ptr<duct::render::FrameLifecycle>>::Ok(
        std::make_unique<duct::render::FrameLifecycle>(std::move(lifecycleResult).Unwrap()));
}

[[nodiscard]] auto BeginRuntimeFrame(duct::render::FrameLifecycle& lifecycle)
    -> duct::Result<ForwardTransparencyRuntimeFrame> {
    auto outputSet = MakeViewportOutputSet();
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

[[nodiscard]] auto MakeQuadMesh(float left, float right, float bottom, float top) -> MeshResource {
    std::vector<StaticMeshVertex> vertices = {
        {{left, bottom, 0.0f}, {0.0f, 0.0f, 1.0f}, {0.0f, 0.0f}, {1.0f, 0.0f, 0.0f, 1.0f}},
        {{right, bottom, 0.0f}, {0.0f, 0.0f, 1.0f}, {1.0f, 0.0f}, {1.0f, 0.0f, 0.0f, 1.0f}},
        {{right, top, 0.0f}, {0.0f, 0.0f, 1.0f}, {1.0f, 1.0f}, {1.0f, 0.0f, 0.0f, 1.0f}},
        {{left, top, 0.0f}, {0.0f, 0.0f, 1.0f}, {0.0f, 1.0f}, {1.0f, 0.0f, 0.0f, 1.0f}},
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
                      MaterialAlphaMode alphaMode) {
    MaterialResource material(baseColor, 0.0f, 1.0f, 1.0f, float3{0.0f, 0.0f, 0.0f},
                              duct::resource::MaterialTextureSlots{}, alphaMode, 0.5f, false);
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
    meshRenderer.materialRef.assetId = materialAssetId;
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
    light.directionTowardLight = float3{0.0f, 0.0f, 1.0f};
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
    const auto* sceneColor = FindPass(plan, "scene_color");
    if (sceneColor == nullptr) {
        return duct::Result<void>::Err(ErrorCode::InvalidData,
                                       "Forward transparency plan missing scene_color pass",
                                       duct::ErrorSubsystem::Rendering);
    }
    const auto* transparent = FindPass(plan, "scene_transparent");
    if (transparent == nullptr) {
        return duct::Result<void>::Err(ErrorCode::InvalidData,
                                       "Forward transparency plan missing scene_transparent pass",
                                       duct::ErrorSubsystem::Rendering);
    }
    const auto* tonemap = FindPass(plan, "tonemap");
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
        sceneColorDepth[0].state != duct::frame_graph::FrameResourceState::DepthWrite) {
        return duct::Result<void>::Err(
            ErrorCode::InvalidData,
            "scene_color must own the depth-writing opaque/alpha-test attachment",
            duct::ErrorSubsystem::Rendering);
    }

    const auto transparentDepth = duct::frame_graph::GetDepthAttachments(*transparent);
    if (transparentDepth.empty() ||
        transparentDepth[0].kind != duct::frame_graph::UseKind::DepthReadAttachment ||
        transparentDepth[0].state != duct::frame_graph::FrameResourceState::DepthRead ||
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

[[nodiscard]] auto ReadViewportColor(duct::rhi::Device& device,
                                     duct::render_runtime::Instance& runtime)
    -> duct::Result<ViewportReadback> {
    const auto output = runtime.GetPersistentOutput();
    if (!output.has_value() || !output->texture.IsValid() || output->extent.width == 0 ||
        output->extent.height == 0) {
        return duct::Result<ViewportReadback>::Err(ErrorCode::InvalidData,
                                                   "ViewportColor output is invalid",
                                                   duct::ErrorSubsystem::Rendering);
    }
    if (output->format != duct::rhi::Format::R8G8B8A8_UNorm) {
        return duct::Result<ViewportReadback>::Err(ErrorCode::InvalidData,
                                                   "ViewportColor format is not RGBA8",
                                                   duct::ErrorSubsystem::Rendering);
    }
    const auto viewport = output->texture;
    const auto width = output->extent.width;
    const auto height = output->extent.height;

    duct::rhi::BufferDesc readbackDesc;
    readbackDesc.size = static_cast<std::uint64_t>(width) * height * kBytesPerPixel;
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
    auto copy = device.CopyTextureToBuffer(viewport, readbackBuffer, region);
    if (copy.IsErr()) {
        return fail(copy.GetError().Code(), "CopyTextureToBuffer(ViewportColor): " +
                                                std::string(copy.GetError().Message()));
    }

    ViewportReadback image;
    image.width = width;
    image.height = height;
    image.pixels.assign(static_cast<std::size_t>(readbackDesc.size), std::byte{0});
    auto read = device.ReadBuffer(readbackBuffer, 0, std::span<std::byte>(image.pixels));
    if (read.IsErr()) {
        return fail(read.GetError().Code(),
                    "ReadBuffer(ViewportColor): " + std::string(read.GetError().Message()));
    }
    device.DestroyBuffer(readbackBuffer);
    return duct::Result<ViewportReadback>::Ok(std::move(image));
}

[[nodiscard]] auto RenderAndReadViewport(
    duct::platform::Platform& platform, duct::rhi::Device& device,
    duct::rhi::PresentationTargetHandle primaryTarget, duct::render_runtime::Instance& runtime,
    duct::render::FrameLifecycle& lifecycle, const duct::scene::CameraView& cameraView,
    const duct::render::ObjectMaskRequest& selection = {}) -> duct::Result<ViewportReadback> {
    (void)platform.PollEvents();

    auto frameResult = BeginRuntimeFrame(lifecycle);
    if (frameResult.IsErr()) {
        return duct::Result<ViewportReadback>::Err(std::move(frameResult).TakeError());
    }
    auto frame = std::move(frameResult).Unwrap();
    bool runtimeFrameBegun = false;
    auto abortCpuFrame = [&runtime, &frame, &runtimeFrameBegun](
                             ErrorCode code,
                             std::string message) -> duct::Result<ViewportReadback> {
        if (runtimeFrameBegun) {
            (void)runtime.EndFrame(frame.serial, false);
            runtimeFrameBegun = false;
        }
        (void)frame.lifecycle->Abort(frame.token, duct::render::FrameAbortReason::ValidationFailed);
        (void)frame.lifecycle->RetireFrame(frame.serial);
        (void)frame.lifecycle->MarkGpuFenceRetired(frame.serial);
        return duct::Result<ViewportReadback>::Err(code, std::move(message),
                                                   duct::ErrorSubsystem::Rendering);
    };

    auto runtimeBegin = runtime.BeginFrame(frame.snapshot, frame.token);
    if (runtimeBegin.IsErr()) {
        return abortCpuFrame(runtimeBegin.GetError().Code(),
                             "RenderRuntimeInstance::BeginFrame: " +
                                 std::string(runtimeBegin.GetError().Message()));
    }
    runtimeFrameBegun = true;
    auto extract = runtime.Extract(
        frame.snapshot, frame.frameContext,
        duct::render_runtime::ViewRequest{
            .outputId = duct::render::OutputId{"forward_transparency.viewport"},
            .frameKind = duct::render::FrameKind::Scene,
            .camera = duct::render_runtime::ViewExternalCamera{.view = cameraView},
            .extent = duct::render::Extent2D{.width = kCaptureWidth, .height = kCaptureHeight},
            .clearColor = duct::rhi::ClearColor{},
            .environmentFallback = std::nullopt,
            .objectMask = selection,
        });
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
        if (physicalization.has_value() && !physicalization->IsEmpty()) {
            auto abortPhysicalized =
                runtime.AbortPhysicalizedFrame(active.frame, rollbackToken.Unwrap());
            physicalization.reset();
            if (abortPhysicalized.IsErr()) {
                message += "; AbortPhysicalizedFrame: " +
                           std::string(abortPhysicalized.GetError().Message());
            }
        }
        (void)device.AbortPresentationBatch(std::move(active.batch));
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
    auto planValidation = ValidateTransparencyCompilePlan(plan.Unwrap().get());
    if (planValidation.IsErr()) {
        return abortFrame(planValidation.GetError().Code(),
                          std::string(planValidation.GetError().Message()));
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

    auto confirm = frame.lifecycle->ConfirmGpuSubmission(frame.serial);
    if (confirm.IsErr()) {
        auto error = std::move(confirm).TakeError().WithContext(
            "RenderFrameLifecycle::ConfirmGpuSubmission failed");
        return enterTerminalSafety(std::move(error),
                                   "GPU submission occurred but lifecycle confirmation failed");
    }

    if (auto* untrackable = std::get_if<duct::rhi::UntrackableSubmission>(&submitOutcome)) {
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
    return ReadViewportColor(device, runtime);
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
    auto setup =
        CreateForwardPipelineGpuWindowTestContext(duct::tests::rendering::GpuWindowTestContextDesc{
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
    auto& gpuRuntime = *setup.context.gpuRuntime;
    validationDiagnostics.Arm(device, device.GetBackend());

    duct::io::VFS vfs;
    duct::resource::AssetRegistry assetRegistry;
    duct::resource::Registry resourceRegistry(vfs);
    duct::ecs::World world;
    duct::scene::World sceneWorld(world);
    duct::scene::ComputeWorldTransforms computeWorldTransforms(world);
    duct::jobs::JobSystem jobSystem;
    auto jobInit = jobSystem.Initialize(duct::jobs::JobSystemDesc{});
    ASSERT_TRUE(jobInit.IsOk()) << jobInit.GetError().Message();

    const AssetId fullQuadMeshId{0x1101, 0};
    const AssetId blockerMeshId{0x1102, 0};
    const AssetId redMaterialId{0x2101, 0};
    const AssetId greenMaterialId{0x2102, 0};
    const AssetId blueMaterialId{0x2103, 0};

    RegisterMesh(resourceRegistry, assetRegistry, fullQuadMeshId, "/test/full_quad.mesh",
                 MakeQuadMesh(-0.85f, 0.85f, -0.85f, 0.85f));
    RegisterMesh(resourceRegistry, assetRegistry, blockerMeshId, "/test/right_blocker.mesh",
                 MakeQuadMesh(0.25f, 0.85f, -0.45f, 0.45f));
    RegisterMaterial(resourceRegistry, assetRegistry, redMaterialId, "/test/red_blend.material",
                     float4{1.0f, 0.0f, 0.0f, 0.5f}, MaterialAlphaMode::Blend);
    RegisterMaterial(resourceRegistry, assetRegistry, greenMaterialId, "/test/green_blend.material",
                     float4{0.0f, 1.0f, 0.0f, 0.5f}, MaterialAlphaMode::Blend);
    RegisterMaterial(resourceRegistry, assetRegistry, blueMaterialId, "/test/blue_opaque.material",
                     float4{0.0f, 0.0f, 1.0f, 1.0f}, MaterialAlphaMode::Opaque);

    AddAmbientOnlyLight(sceneWorld, world);
    AddRenderable(sceneWorld, world, blockerMeshId, blueMaterialId, 0.5f);
    // Near transparent is inserted before far transparent. The readback assertion
    // therefore proves depth sorting, not insertion-order blending.
    AddRenderable(sceneWorld, world, fullQuadMeshId, greenMaterialId, 0.0f);
    AddRenderable(sceneWorld, world, fullQuadMeshId, redMaterialId, -1.0f);

    duct::render::ObjectMaskRequest selection;
    if (composition) {
        AddRenderable(sceneWorld, world, fullQuadMeshId, blueMaterialId, -2.0f, &selection);
    }
    auto shaderLibrary = duct::shader::Library::LoadFromPackageRoot(DUCT_SHADER_DIR);
    ASSERT_TRUE(shaderLibrary.IsOk()) << shaderLibrary.GetError().Message();
    auto shaderService = std::move(shaderLibrary).Unwrap();

    duct::render_runtime::PipelineRegistry pipelineRegistry;
    auto provider = duct::render_pipeline_forward_runtime::CreateForwardRuntimeProvider();
    auto providerRegistration = pipelineRegistry.Register(std::move(provider));
    ASSERT_TRUE(providerRegistration.IsOk()) << providerRegistration.GetError().Message();

    duct::render_runtime::Context runtimeContext{
        .rhiDevice = &device,
        .primaryPresentationTarget = setup.context.primaryPresentationTarget,
        .gpuRuntime = &gpuRuntime,
        .vfs = &vfs,
        .assetRegistry = &assetRegistry,
        .resourceRegistry = &resourceRegistry,
        .world = &world,
        .sceneWorld = &sceneWorld,
        .computeWorldTransforms = &computeWorldTransforms,
        .cameraSystem = nullptr,
        .jobSystem = &jobSystem,
    };
    duct::render_runtime::CreateOptions options;
    options.output = duct::render_runtime::ViewportOutput::ViewportTexture;
    options.preserveSceneDepth = composition;
    options.cameraSource = duct::render_runtime::CameraSource::ExternalSceneCameraView;
    options.environmentPolicy = duct::render_runtime::EnvironmentPolicy::AllowNoEnvironment;

    auto lifecycleResult = CreateFrameLifecycle();
    ASSERT_TRUE(lifecycleResult.IsOk()) << lifecycleResult.GetError().Message();
    auto frameLifecycle = std::move(lifecycleResult).Unwrap();

    auto runtimeResult = duct::render_runtime::Instance::Create(duct::render_runtime::CreateDesc{
        .context = runtimeContext,
        .shaderLibrary = shaderService,
        .options = options,
        .pipelineId = duct::render_pipeline_forward::kRenderPipelineId,
        .pipelineRegistry = &pipelineRegistry,
    });
    ASSERT_TRUE(runtimeResult.IsOk()) << runtimeResult.GetError().Message();
    auto runtime = std::move(runtimeResult).Unwrap();
    auto lifecycleBinding = runtime->BindFrameLifecycle(*frameLifecycle);
    ASSERT_TRUE(lifecycleBinding.IsOk()) << lifecycleBinding.GetError().Message();

    std::shared_ptr<duct::render_overlays::AnalyticGridPass> configuredGrid;
    if (composition) {
        auto grid = duct::render_overlays::AnalyticGridPass::Create(
            {.device = &device, .shaderLibrary = &shaderService});
        ASSERT_TRUE(grid.IsOk()) << grid.GetError().Message();
        configuredGrid = grid.Unwrap();
        ASSERT_TRUE(configuredGrid->SetConfig({.minorSpacing = 0.1F, .planeY = -0.4F}).IsOk());
        auto outline = duct::render_overlays::EditorSelectionOutlinePass::Create(
            {.device = &device, .shaderLibrary = &shaderService});
        ASSERT_TRUE(outline.IsOk()) << outline.GetError().Message();
        ASSERT_TRUE(outline.Unwrap()
                        ->SetConfig({.visibleColor = {1, 0, 0, 1}, .occludedColor = {0, 1, 0, 1}})
                        .IsOk());
        auto configured = runtime->ConfigureOverlayPasses(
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
                                       *runtime, *frameLifecycle, cameraView.Unwrap(), selection);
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
        auto hiddenGrid = configuredGrid->GetConfig();
        hiddenGrid.visible = false;
        ASSERT_TRUE(configuredGrid->SetConfig(hiddenGrid).IsOk());
        auto noGrid =
            RenderAndReadViewport(platform, device, setup.context.primaryPresentationTarget,
                                  *runtime, *frameLifecycle, cameraView.Unwrap(), selection);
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
    runtime->Shutdown();
    auto shutdown = jobSystem.Shutdown();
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
    auto setup = CreateForwardPipelineGpuWindowTestContext({
        .appName = "Depth Preservation",
        .probeAppName = "Depth Preservation Probe",
        .windowTitle = "Depth Preservation",
        .width = 64,
        .height = 64,
        .resizable = false,
        .validationPolicy = duct::tests::rendering::kRequiredGpuValidationPolicy,
        .maxFramesInFlight = 1,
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
    auto setup = CreateForwardPipelineGpuWindowTestContext(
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
        },
        pressureLevel);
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
    auto& gpuRuntime = *setup.context.gpuRuntime;
    validationDiagnostics.Arm(device, device.GetBackend());

    duct::io::VFS vfs;
    duct::resource::AssetRegistry assetRegistry;
    duct::resource::Registry resourceRegistry(vfs);
    duct::ecs::World world;
    duct::scene::World sceneWorld(world);
    duct::scene::ComputeWorldTransforms computeWorldTransforms(world);
    duct::jobs::JobSystem jobSystem;
    auto jobInit = jobSystem.Initialize(duct::jobs::JobSystemDesc{});
    ASSERT_TRUE(jobInit.IsOk()) << jobInit.GetError().Message();

    const AssetId fullQuadMeshId{0x1101, 0};
    const AssetId blockerMeshId{0x1102, 0};
    const AssetId redMaterialId{0x2101, 0};
    const AssetId greenMaterialId{0x2102, 0};
    const AssetId blueMaterialId{0x2103, 0};

    RegisterMesh(resourceRegistry, assetRegistry, fullQuadMeshId, "/test/full_quad.mesh",
                 MakeQuadMesh(-0.85f, 0.85f, -0.85f, 0.85f));
    RegisterMesh(resourceRegistry, assetRegistry, blockerMeshId, "/test/right_blocker.mesh",
                 MakeQuadMesh(0.25f, 0.85f, -0.45f, 0.45f));
    RegisterMaterial(resourceRegistry, assetRegistry, redMaterialId, "/test/red_blend.material",
                     float4{1.0f, 0.0f, 0.0f, 0.5f}, MaterialAlphaMode::Blend);
    RegisterMaterial(resourceRegistry, assetRegistry, greenMaterialId, "/test/green_blend.material",
                     float4{0.0f, 1.0f, 0.0f, 0.5f}, MaterialAlphaMode::Blend);
    RegisterMaterial(resourceRegistry, assetRegistry, blueMaterialId, "/test/blue_opaque.material",
                     float4{0.0f, 0.0f, 1.0f, 1.0f}, MaterialAlphaMode::Opaque);

    AddAmbientOnlyLight(sceneWorld, world);
    AddRenderable(sceneWorld, world, blockerMeshId, blueMaterialId, 0.5f);
    AddRenderable(sceneWorld, world, fullQuadMeshId, greenMaterialId, 0.0f);
    AddRenderable(sceneWorld, world, fullQuadMeshId, redMaterialId, -1.0f);

    auto shaderLibrary = duct::shader::Library::LoadFromPackageRoot(DUCT_SHADER_DIR);
    ASSERT_TRUE(shaderLibrary.IsOk()) << shaderLibrary.GetError().Message();
    auto shaderService = std::move(shaderLibrary).Unwrap();

    duct::render_runtime::PipelineRegistry pipelineRegistry;
    auto provider = duct::render_pipeline_forward_runtime::CreateForwardRuntimeProvider();
    auto providerRegistration = pipelineRegistry.Register(std::move(provider));
    ASSERT_TRUE(providerRegistration.IsOk()) << providerRegistration.GetError().Message();

    duct::render_runtime::Context runtimeContext{
        .rhiDevice = &device,
        .primaryPresentationTarget = setup.context.primaryPresentationTarget,
        .gpuRuntime = &gpuRuntime,
        .vfs = &vfs,
        .assetRegistry = &assetRegistry,
        .resourceRegistry = &resourceRegistry,
        .world = &world,
        .sceneWorld = &sceneWorld,
        .computeWorldTransforms = &computeWorldTransforms,
        .cameraSystem = nullptr,
        .jobSystem = &jobSystem,
    };
    duct::render_runtime::CreateOptions options;
    options.output = duct::render_runtime::ViewportOutput::ViewportTexture;
    options.cameraSource = duct::render_runtime::CameraSource::ExternalSceneCameraView;
    options.environmentPolicy = duct::render_runtime::EnvironmentPolicy::AllowNoEnvironment;

    auto lifecycleResult = CreateFrameLifecycle();
    ASSERT_TRUE(lifecycleResult.IsOk()) << lifecycleResult.GetError().Message();
    auto frameLifecycle = std::move(lifecycleResult).Unwrap();

    auto runtimeResult = duct::render_runtime::Instance::Create(duct::render_runtime::CreateDesc{
        .context = runtimeContext,
        .shaderLibrary = shaderService,
        .options = options,
        .pipelineId = duct::render_pipeline_forward::kRenderPipelineId,
        .pipelineRegistry = &pipelineRegistry,
    });
    ASSERT_TRUE(runtimeResult.IsOk()) << runtimeResult.GetError().Message();
    auto runtime = std::move(runtimeResult).Unwrap();
    auto lifecycleBinding = runtime->BindFrameLifecycle(*frameLifecycle);
    ASSERT_TRUE(lifecycleBinding.IsOk()) << lifecycleBinding.GetError().Message();

    auto cameraView = MakeExternalCameraView();
    ASSERT_TRUE(cameraView.IsOk()) << cameraView.GetError().Message();

    // One extracted product frame populates the evictable cache (two meshes, three materials) and
    // the pinned entries (inert environment, explicit standard PBR fallback textures).
    auto captureStarted = evidence.MarkCaptureStarted();
    ASSERT_TRUE(captureStarted.IsOk()) << captureStarted.GetError().Message();
    auto image = RenderAndReadViewport(platform, device, setup.context.primaryPresentationTarget,
                                       *runtime, *frameLifecycle, cameraView.Unwrap());
    ASSERT_TRUE(image.IsOk()) << image.GetError().Message();
    const auto viewport = std::move(image).Unwrap();
    auto actualEvidence = evidence.WriteRgba8Ppm("actual/viewport.ppm", viewport.width,
                                                 viewport.height, viewport.pixels);
    ASSERT_TRUE(actualEvidence.IsOk()) << actualEvidence.GetError().Message();

    const auto before = runtime->GetFrameDiagnostics().residency;
    ASSERT_EQ(before.evictionsPerformed, 0U);
    ASSERT_GT(before.residentMeshCount, 0U);
    ASSERT_GT(before.residentMaterialCount, 0U);
    ASSERT_GT(before.residentBytes, 0U);
    ASSERT_GE(before.residentTextureCount, 4U)
        << "standard PBR fallback textures must be resident before pressure";
    ASSERT_GE(before.residentEnvironmentCount, 1U)
        << "inert environment must be resident before pressure";

    for (std::uint64_t tick = 0; tick < kBelowAgeGateTicks; ++tick) {
        auto tickResult = RunEmptyRuntimeFrame(*frameLifecycle, *runtime);
        ASSERT_TRUE(tickResult.IsOk()) << tickResult.GetError().Message();
    }
    const auto belowAgeGate = runtime->GetFrameDiagnostics().residency;
    EXPECT_EQ(belowAgeGate.appliedFrameIndex, before.appliedFrameIndex + kBelowAgeGateTicks);
    EXPECT_EQ(belowAgeGate.evictionsPerformed, 0U)
        << "residency records must survive below kMinimumEvictionAgeFrames";
    EXPECT_EQ(belowAgeGate.residentMeshCount, before.residentMeshCount);
    EXPECT_EQ(belowAgeGate.residentMaterialCount, before.residentMaterialCount);
    EXPECT_EQ(belowAgeGate.residentBytes, before.residentBytes);

    for (std::uint64_t tick = 0; tick < kPressureAgeGateTicks; ++tick) {
        auto tickResult = RunEmptyRuntimeFrame(*frameLifecycle, *runtime);
        ASSERT_TRUE(tickResult.IsOk()) << tickResult.GetError().Message();
    }
    const auto after = runtime->GetFrameDiagnostics().residency;
    EXPECT_EQ(after.appliedFrameIndex,
              before.appliedFrameIndex + kBelowAgeGateTicks + kPressureAgeGateTicks);

    EXPECT_GE(after.residentEnvironmentCount, 1U)
        << "inert environment is hard-pinned against memory pressure";
    EXPECT_EQ(after.residentEnvironmentBytes, before.residentEnvironmentBytes);
    EXPECT_GE(after.residentTextureCount, 4U)
        << "explicit fallback textures are hard-pinned against memory pressure";
    EXPECT_EQ(after.residentTextureBytes, before.residentTextureBytes);

    if (expectEviction) {
        EXPECT_GT(after.evictionsPerformed, 0U);
        EXPECT_GT(after.evictedBytes, 0U);
        EXPECT_LT(after.residentMeshCount, before.residentMeshCount);
        EXPECT_LT(after.residentMaterialCount, before.residentMaterialCount);
        EXPECT_LT(after.residentBytes, before.residentBytes);
    } else {
        EXPECT_EQ(after.evictionsPerformed, 0U)
            << "Normal pressure must not evict aged residency records";
        EXPECT_EQ(after.residentMeshCount, before.residentMeshCount);
        EXPECT_EQ(after.residentMaterialCount, before.residentMaterialCount);
        EXPECT_EQ(after.residentBytes, before.residentBytes);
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
                                           std::to_string(after.evictionsPerformed) +
                                           ",\n"
                                           "  \"evictedBytes\": " +
                                           std::to_string(after.evictedBytes) +
                                           ",\n"
                                           "  \"residentBytesBefore\": " +
                                           std::to_string(before.residentBytes) +
                                           ",\n"
                                           "  \"residentBytesAfter\": " +
                                           std::to_string(after.residentBytes) +
                                           "\n"
                                           "}\n";
    auto comparisonEvidence = evidence.WriteText("metadata/comparison.json", comparisonMetadata);
    ASSERT_TRUE(comparisonEvidence.IsOk()) << comparisonEvidence.GetError().Message();
    auto evidenceReady = evidence.MarkEvidenceReady();
    ASSERT_TRUE(evidenceReady.IsOk()) << evidenceReady.GetError().Message();

    runtime->Shutdown();
    auto shutdown = jobSystem.Shutdown();
    EXPECT_TRUE(shutdown.IsOk()) << shutdown.GetError().Message();
    auto evidenceCompleted = evidence.MarkCompleted();
    EXPECT_TRUE(evidenceCompleted.IsOk()) << evidenceCompleted.GetError().Message();
}

#if defined(DUCT_FORWARD_PIPELINE_TEST_BACKEND_D3D12)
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
