#include "engine/rendering/render_runtime/render_runtime_instance.h"

#include "engine/camera/camera_system.h"
#include "engine/core/io/vfs.h"
#include "engine/ecs/world.h"
#include "engine/jobs/job_system.h"
#include "engine/rendering/frame_graph/frame_graph.h"
#include "engine/rendering/frame_graph/frame_graph_compile_plan.h"
#include "engine/rendering/gpu_runtime/gpu_runtime.h"
#include "engine/rendering/pipelines/forward/forward_render_pipeline.h"
#include "engine/rendering/pipelines/forward_runtime_provider/forward_runtime_provider.h"
#include "engine/rendering/render_core/render_frame_lifecycle.h"
#include "engine/rendering/render_core/render_overlay.h"
#include "engine/rendering/render_runtime/render_runtime_pipeline_registry.h"
#include "engine/rendering/scene_renderer/builtin_assets.h"
#include "engine/rendering/shader_system/shader_library.h"
#include "engine/resource/asset_registry.h"
#include "engine/resource/resource_registry.h"
#include "engine/resource/resource_traits.h"
#include "engine/resource/resource_types/environment_resource.h"
#include "engine/resource/resource_types/texture_resource.h"
#include "engine/scene/scene_world.h"
#include "engine/scene/systems/compute_world_transforms.h"
#include "tests/shared/rendering/mock_rhi_device.h"

#include <gtest/gtest.h>

#include <cstdint>
#include <memory>
#include <string>
#include <type_traits>
#include <utility>
#include <vector>

#ifndef DUCT_SHADER_PACKAGE_ROOT
#define DUCT_SHADER_PACKAGE_ROOT "../../../../shaders"
#endif

#ifndef DUCT_ENGINE_RESOURCE_DIR
#define DUCT_ENGINE_RESOURCE_DIR "resources/engine"
#endif

namespace {

constexpr duct::render::OwnerThreadToken kTestRenderOwner{1};

static_assert(
    std::is_same_v<decltype(std::declval<const duct::render_runtime::RenderRuntimeInstance&>()
                                .GetFrameDiagnostics()),
                   duct::render_runtime::RenderRuntimeFrameDiagnostics>);

[[nodiscard]] auto TestWindow() noexcept -> duct::platform::Window* {
    return reinterpret_cast<duct::platform::Window*>(static_cast<std::uintptr_t>(1U));
}

[[nodiscard]] auto MakeOutputSet() -> duct::render::RenderOutputSetDesc {
    duct::render::RenderOutputSetDesc outputSet;
    outputSet.outputs.push_back(duct::render::RenderOutputDesc{
        .outputId = duct::render::RenderOutputId{"test.swapchain"},
        .surfaceId = duct::render::RenderSurfaceId{"test.surface"},
        .kind = duct::render::RenderOutputKind::Swapchain,
        .format = duct::rhi::Format::B8G8R8A8_UNorm,
        .extent = duct::render::RenderExtent2D{.width = 1280, .height = 720},
        .extentPolicy = duct::render::RenderViewportExtentPolicy::SameFrameLayoutResolved,
    });
    return outputSet;
}

struct RuntimePipelineRegistration {
    duct::render_runtime::RenderRuntimePipelineRegistry registry;
};

[[nodiscard]] auto CreateForwardPipelineRegistration()
    -> duct::Result<RuntimePipelineRegistration> {
    RuntimePipelineRegistration registration;
    auto forwardProvider =
        duct::render_pipeline_forward_runtime::CreateForwardRenderRuntimeProvider();
    auto registerResult = registration.registry.Register(std::move(forwardProvider));
    if (registerResult.IsErr()) {
        return duct::PropagateError(std::move(registerResult).TakeError(),
                                    "forward runtime provider registration failed");
    }
    return duct::Result<RuntimePipelineRegistration>::Ok(std::move(registration));
}

void SelectForwardPipeline(duct::render_runtime::RenderRuntimeCreateDesc& desc,
                           const RuntimePipelineRegistration& registration) {
    desc.pipelineId = duct::render_pipeline_forward::kForwardRenderPipelineId;
    desc.pipelineRegistry = &registration.registry;
}

void MountEnvironmentTestResources(duct::io::VFS& vfs,
                                   duct::resource::AssetRegistry& assetRegistry) {
    duct::io::MountDesc mountDesc;
    mountDesc.virtualRoot = "/engine";
    mountDesc.physicalRoot = DUCT_ENGINE_RESOURCE_DIR;
    mountDesc.priority = 200;
    auto mount = vfs.Mount(mountDesc);
    ASSERT_TRUE(mount.IsOk()) << mount.GetError().Message();

    auto registerBrdf = assetRegistry.RegisterAsset(
        duct::scene_renderer::kBrdfLutAssetId, duct::scene_renderer::kBrdfLutVfsPath,
        duct::resource::ResourceTraits<duct::resource::TextureResource>::GetTypeHash());
    ASSERT_TRUE(registerBrdf.IsOk()) << registerBrdf.GetError().Message();

    auto registerEnvironment = assetRegistry.RegisterAsset(
        duct::scene_renderer::kDefaultEnvironmentAssetId,
        duct::scene_renderer::kDefaultEnvironmentVfsPath,
        duct::resource::ResourceTraits<duct::resource::EnvironmentResource>::GetTypeHash());
    ASSERT_TRUE(registerEnvironment.IsOk()) << registerEnvironment.GetError().Message();
}

[[nodiscard]] auto MakeActiveCameraView() -> duct::scene::SceneCameraView {
    duct::scene::SceneCameraView view;
    view.hasActiveCamera = true;
    view.viewMatrix = duct::math::float4x4::Identity();
    view.projectionMatrix = duct::math::float4x4::Identity();
    view.viewProjectionMatrix = duct::math::float4x4::Identity();
    return view;
}

[[nodiscard]] auto FindPassIndexByName(const duct::frame_graph::FrameGraphCompilePlan& plan,
                                       std::string_view name) -> std::uint32_t {
    for (const auto passIndex : plan.execution.passes) {
        if (passIndex < plan.passes.size() && plan.passes[passIndex].name == name) {
            return passIndex;
        }
    }
    return duct::frame_graph::kInvalidPassIndex;
}

class RecordingOverlayPass final : public duct::render::RenderOverlayPass {
  public:
    explicit RecordingOverlayPass(std::string debugName = "test_overlay")
        : debugName_(std::move(debugName)) {}

    [[nodiscard]] auto Build(duct::render::RenderOverlayFrameContext& context,
                             duct::render::RenderOverlayPhase phase)
        -> duct::Result<void> override {
        ++callCount;
        seenSceneColor = context.sceneColorResource;
        seenSceneDepth = context.sceneDepthResource;
        seenWidth = context.viewportWidth;
        seenHeight = context.viewportHeight;
        seenSceneColorFormat = context.sceneColorFormat;
        seenSceneDepthFormat = context.sceneDepthFormat;

        auto& builder = context.frameGraph.GetBuilder();
        const std::string passName =
            phase == duct::render::RenderOverlayPhase::SceneColorBeforeTonemap
                ? debugName_
                : debugName_ + "_post";
        auto pass = builder.BeginPass(passName, duct::frame_graph::PassType::Graphics,
                                      [](duct::frame_graph::ExecuteContext&) -> duct::Result<void> {
                                          return duct::Result<void>::Ok();
                                      });
        if (pass.IsErr()) {
            return pass;
        }
        if (phase == duct::render::RenderOverlayPhase::ViewportColorAfterTonemap) {
            auto depthRead =
                builder.Read(context.sceneDepthResource, duct::rhi::ResourceState::ShaderRead,
                             duct::frame_graph::FrameAccessStage::FragmentShader,
                             duct::frame_graph::FrameQueueIntent::Graphics);
            if (depthRead.IsErr()) {
                return depthRead;
            }
            return builder.SetColorAttachment(context.viewportColorResource,
                                              duct::rhi::LoadOp::Load, duct::rhi::StoreOp::Store);
        }
        auto color = builder.SetColorAttachment(context.sceneColorResource, duct::rhi::LoadOp::Load,
                                                duct::rhi::StoreOp::Store);
        if (color.IsErr()) {
            return color;
        }
        return builder.SetDepthReadAttachment(context.sceneDepthResource, duct::rhi::LoadOp::Load,
                                              duct::rhi::StoreOp::DontCare);
    }

    int callCount = 0;
    duct::frame_graph::ResourceHandle seenSceneColor = duct::frame_graph::kInvalidResourceHandle;
    duct::frame_graph::ResourceHandle seenSceneDepth = duct::frame_graph::kInvalidResourceHandle;
    std::uint32_t seenWidth = 0;
    std::uint32_t seenHeight = 0;
    duct::rhi::Format seenSceneColorFormat = duct::rhi::Format::Undefined;
    duct::rhi::Format seenSceneDepthFormat = duct::rhi::Format::Undefined;

  private:
    std::string debugName_;
};

[[nodiscard]] auto MakeOverlaySet(std::shared_ptr<duct::render::RenderOverlayPass> pass,
                                  std::string id = "duct.test.overlay")
    -> duct::render::RenderOverlaySetDesc {
    return duct::render::RenderOverlaySetDesc{
        .passes =
            {
                duct::render::RenderOverlayPassDesc{
                    .id = std::move(id),
                    .phases = {duct::render::RenderOverlayPhase::SceneColorBeforeTonemap},
                    .readsSceneDepth = true,
                    .writesSceneColor = true,
                    .pass = std::move(pass),
                },
            },
    };
}

class MismatchedProvider final : public duct::render_runtime::RenderRuntimePipelineProvider {
  public:
    [[nodiscard]] auto PipelineId() const noexcept -> duct::render::RenderPipelineId override {
        return duct::render::RenderPipelineId{"duct.mismatch"};
    }

    [[nodiscard]] auto Descriptor() const noexcept
        -> const duct::render::RenderRegistryDescriptor& override {
        return descriptor_;
    }

    [[nodiscard]] auto Create(const duct::render_runtime::RenderRuntimePipelineCreateRequest&) const
        -> duct::Result<duct::render_runtime::RenderRuntimePipelineCreation> override {
        return duct::Result<duct::render_runtime::RenderRuntimePipelineCreation>::Err(
            duct::ErrorCode::InvalidData, "mismatched provider should not create",
            duct::ErrorSubsystem::Rendering);
    }

  private:
    duct::render::RenderRegistryDescriptor descriptor_{
        .entryId = duct::render::RenderRegistryEntryId{"duct.other"},
        .extensionDomain = "render.pipeline",
        .declaringModuleId = "duct_test_render_runtime",
        .declaringPluginId = "duct.test",
    };
};

class CountingProvider final : public duct::render_runtime::RenderRuntimePipelineProvider {
  public:
    explicit CountingProvider(bool& destroyed) noexcept : destroyed_(&destroyed) {}
    ~CountingProvider() override { *destroyed_ = true; }

    [[nodiscard]] static auto Id() -> duct::render::RenderPipelineId {
        return duct::render::RenderPipelineId{"duct.counting"};
    }

    [[nodiscard]] auto PipelineId() const noexcept -> duct::render::RenderPipelineId override {
        return Id();
    }

    [[nodiscard]] auto Descriptor() const noexcept
        -> const duct::render::RenderRegistryDescriptor& override {
        return descriptor_;
    }

    [[nodiscard]] auto Create(const duct::render_runtime::RenderRuntimePipelineCreateRequest&) const
        -> duct::Result<duct::render_runtime::RenderRuntimePipelineCreation> override {
        return duct::Result<duct::render_runtime::RenderRuntimePipelineCreation>::Err(
            duct::ErrorCode::InvalidData, "counting provider should not create",
            duct::ErrorSubsystem::Rendering);
    }

  private:
    bool* destroyed_ = nullptr;
    duct::render::RenderRegistryDescriptor descriptor_{
        .entryId = duct::render::RenderRegistryEntryId{"duct.counting"},
        .extensionDomain = "render.pipeline",
        .declaringModuleId = "duct_test_render_runtime",
        .declaringPluginId = "duct.test",
    };
};

TEST(RenderRuntimePipelineRegistry, RejectsNullProvider) {
    duct::render_runtime::RenderRuntimePipelineRegistry registry;

    auto result = registry.Register(nullptr);

    EXPECT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError().Code(), duct::ErrorCode::InvalidData);
}

TEST(RenderRuntimePipelineRegistry, RejectsProviderDescriptorEntryIdMismatch) {
    duct::render_runtime::RenderRuntimePipelineRegistry registry;

    auto result = registry.Register(std::make_unique<MismatchedProvider>());

    EXPECT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError().Code(), duct::ErrorCode::InvalidData);
}

TEST(RenderRuntimePipelineRegistry, OwnsRegisteredProviderLifetime) {
    bool destroyed = false;
    const duct::render_runtime::RenderRuntimePipelineProvider* rawProvider = nullptr;
    {
        duct::render_runtime::RenderRuntimePipelineRegistry registry;
        auto provider = std::make_unique<CountingProvider>(destroyed);
        rawProvider = provider.get();

        auto registered = registry.Register(std::move(provider));

        ASSERT_TRUE(registered.IsOk()) << registered.GetError().Message();
        auto found = registry.Find(CountingProvider::Id());
        ASSERT_TRUE(found.IsOk()) << found.GetError().Message();
        EXPECT_EQ(&found.Unwrap().get(), rawProvider);
        EXPECT_FALSE(destroyed);
    }

    EXPECT_TRUE(destroyed);
}

TEST(RenderRuntimeInstance, DefaultsDoNotBootstrapSampleScene) {
    duct::tests::rendering::MockDevice device;
    device.SetPrimaryPresentationTarget(1280, 720, duct::rhi::Format::B8G8R8A8_UNorm);
    duct::io::VFS vfs;
    duct::resource::ResourceRegistry resources(vfs);
    duct::resource::AssetRegistry assets;
    duct::ecs::World world;
    duct::scene::SceneWorld sceneWorld(world);
    duct::scene::ComputeWorldTransforms transforms(world);
    duct::camera::CameraSystem cameraSystem(world);
    duct::jobs::JobSystem jobs;
    ASSERT_TRUE(jobs.Initialize(duct::jobs::JobSystemDesc{}).IsOk());
    auto runtimeResult = duct::gpu_runtime::GpuRuntime::Create(
        duct::gpu_runtime::GpuRuntimeCreateDesc{.device = &device});
    ASSERT_TRUE(runtimeResult.IsOk()) << runtimeResult.GetError().Message();
    auto gpuRuntime = std::move(runtimeResult).Unwrap();
    auto shaderLibrary = duct::shader::ShaderLibrary::LoadFromPackageRoot(DUCT_SHADER_PACKAGE_ROOT);
    ASSERT_TRUE(shaderLibrary.IsOk()) << std::string(shaderLibrary.GetError().Message());
    auto library = std::move(shaderLibrary).Unwrap();
    auto pipelines = CreateForwardPipelineRegistration();
    ASSERT_TRUE(pipelines.IsOk()) << std::string(pipelines.GetError().Message());
    auto pipelineRegistration = std::move(pipelines).Unwrap();

    duct::render_runtime::RenderRuntimeCreateDesc desc{.shaderLibrary = library};
    SelectForwardPipeline(desc, pipelineRegistration);
    desc.context.window = TestWindow();
    desc.context.rhiDevice = &device;
    desc.context.primaryPresentationTarget = device.PrimaryPresentationTarget();
    desc.context.gpuRuntime = &gpuRuntime;
    desc.context.vfs = &vfs;
    desc.context.assetRegistry = &assets;
    desc.context.resourceRegistry = &resources;
    desc.context.world = &world;
    desc.context.sceneWorld = &sceneWorld;
    desc.context.computeWorldTransforms = &transforms;
    desc.context.cameraSystem = &cameraSystem;
    desc.context.jobSystem = &jobs;

    auto instance = duct::render_runtime::RenderRuntimeInstance::Create(std::move(desc));

    ASSERT_TRUE(instance.IsOk()) << std::string(instance.GetError().Message());
    auto runtime = std::move(instance).Unwrap();
    EXPECT_EQ(runtime->PipelineId(), duct::render_pipeline_forward::kForwardRenderPipelineId);
    EXPECT_EQ(world.GetEntityCount(), 0U);

    auto viewportOverride = runtime->SetViewportRenderSize(640, 360);
    ASSERT_TRUE(viewportOverride.IsErr());
    EXPECT_EQ(viewportOverride.GetError().Code(), duct::ErrorCode::InvalidData);
    EXPECT_NE(std::string(viewportOverride.GetError().Message()).find("swapchain output requires"),
              std::string::npos);

    runtime->Shutdown();
    EXPECT_TRUE(jobs.Shutdown().IsOk());
}

TEST(RenderRuntimeInstance, RequireActiveEnvironmentRejectsMissingEnvironmentOnExtract) {
    duct::tests::rendering::MockDevice device;
    device.SetPrimaryPresentationTarget(1280, 720, duct::rhi::Format::B8G8R8A8_UNorm);
    duct::io::VFS vfs;
    duct::resource::ResourceRegistry resources(vfs);
    duct::resource::AssetRegistry assets;
    duct::ecs::World world;
    duct::scene::SceneWorld sceneWorld(world);
    duct::scene::ComputeWorldTransforms transforms(world);
    duct::camera::CameraSystem cameraSystem(world);
    duct::jobs::JobSystem jobs;
    ASSERT_TRUE(jobs.Initialize(duct::jobs::JobSystemDesc{}).IsOk());
    auto runtimeResult = duct::gpu_runtime::GpuRuntime::Create(
        duct::gpu_runtime::GpuRuntimeCreateDesc{.device = &device});
    ASSERT_TRUE(runtimeResult.IsOk()) << runtimeResult.GetError().Message();
    auto gpuRuntime = std::move(runtimeResult).Unwrap();
    auto shaderLibrary = duct::shader::ShaderLibrary::LoadFromPackageRoot(DUCT_SHADER_PACKAGE_ROOT);
    ASSERT_TRUE(shaderLibrary.IsOk()) << std::string(shaderLibrary.GetError().Message());
    auto library = std::move(shaderLibrary).Unwrap();
    auto pipelines = CreateForwardPipelineRegistration();
    ASSERT_TRUE(pipelines.IsOk()) << std::string(pipelines.GetError().Message());
    auto pipelineRegistration = std::move(pipelines).Unwrap();

    duct::render_runtime::RenderRuntimeCreateDesc desc{.shaderLibrary = library};
    SelectForwardPipeline(desc, pipelineRegistration);
    desc.context.window = TestWindow();
    desc.context.rhiDevice = &device;
    desc.context.primaryPresentationTarget = device.PrimaryPresentationTarget();
    desc.context.gpuRuntime = &gpuRuntime;
    desc.context.vfs = &vfs;
    desc.context.assetRegistry = &assets;
    desc.context.resourceRegistry = &resources;
    desc.context.world = &world;
    desc.context.sceneWorld = &sceneWorld;
    desc.context.computeWorldTransforms = &transforms;
    desc.context.cameraSystem = &cameraSystem;
    desc.context.jobSystem = &jobs;
    auto instance = duct::render_runtime::RenderRuntimeInstance::Create(std::move(desc));
    ASSERT_TRUE(instance.IsOk()) << std::string(instance.GetError().Message());
    auto runtime = std::move(instance).Unwrap();

    auto lifecycle =
        duct::render::RenderFrameLifecycle::Create(duct::render::RenderFrameLifecycleDesc{
            .framesInFlight =
                duct::render::FramesInFlightConfig{.maxFramesInFlight = 2, .cpuSubmitLead = 1},
            .backPressurePolicy = duct::render::FrameBackPressurePolicy::RejectWhenUnsafe,
            .ownerThreadPolicy = duct::render::OwnerThreadAccessPolicy::SingleOwnerThread,
            .ownerToken = kTestRenderOwner,
        });
    ASSERT_TRUE(lifecycle.IsOk()) << std::string(lifecycle.GetError().Message());
    auto frameLifecycle = std::move(lifecycle).Unwrap();
    auto outputSet = MakeOutputSet();
    auto token = frameLifecycle.BeginFrame(duct::render::RenderFrameBeginDesc{
        .kind = duct::render::RenderFrameKind::Scene,
        .ownerToken = kTestRenderOwner,
        .outputSet = outputSet,
    });
    ASSERT_TRUE(token.IsOk()) << std::string(token.GetError().Message());
    auto frameToken = std::move(token).Unwrap();
    auto serial = frameToken.GetFrameSerial();
    ASSERT_TRUE(serial.IsOk()) << std::string(serial.GetError().Message());
    auto snapshotResult = duct::render::CreateRenderFrameSnapshot(
        duct::render::RenderFrameKind::Scene, serial.Unwrap(), outputSet, 0.0, 0.0);
    ASSERT_TRUE(snapshotResult.IsOk()) << std::string(snapshotResult.GetError().Message());
    const auto& snapshot = snapshotResult.Unwrap();
    duct::render::FrameContext frameContext;

    ASSERT_TRUE(runtime->BeginFrame(snapshot, frameToken).IsOk());
    auto extract = runtime->Extract(snapshot, frameContext);

    ASSERT_TRUE(extract.IsErr());
    EXPECT_EQ(extract.GetError().Code(), duct::ErrorCode::InvalidData);
    EXPECT_NE(
        std::string(extract.GetError().Message()).find("requires an active EnvironmentComponent"),
        std::string::npos);
    EXPECT_TRUE(runtime->EndFrame(serial.Unwrap(), false).IsOk());
    runtime->Shutdown();
    EXPECT_TRUE(jobs.Shutdown().IsOk());
}

TEST(RenderRuntimeInstance, AllowNoEnvironmentRecordsPolicyDiagnostic) {
    duct::tests::rendering::MockDevice device;
    device.SetPrimaryPresentationTarget(1280, 720, duct::rhi::Format::B8G8R8A8_UNorm);
    duct::io::VFS vfs;
    duct::resource::ResourceRegistry resources(vfs);
    duct::resource::AssetRegistry assets;
    duct::ecs::World world;
    duct::scene::SceneWorld sceneWorld(world);
    duct::scene::ComputeWorldTransforms transforms(world);
    duct::camera::CameraSystem cameraSystem(world);
    duct::jobs::JobSystem jobs;
    ASSERT_TRUE(jobs.Initialize(duct::jobs::JobSystemDesc{}).IsOk());
    auto runtimeResult = duct::gpu_runtime::GpuRuntime::Create(
        duct::gpu_runtime::GpuRuntimeCreateDesc{.device = &device});
    ASSERT_TRUE(runtimeResult.IsOk()) << runtimeResult.GetError().Message();
    auto gpuRuntime = std::move(runtimeResult).Unwrap();
    auto shaderLibrary = duct::shader::ShaderLibrary::LoadFromPackageRoot(DUCT_SHADER_PACKAGE_ROOT);
    ASSERT_TRUE(shaderLibrary.IsOk()) << std::string(shaderLibrary.GetError().Message());
    auto library = std::move(shaderLibrary).Unwrap();
    auto pipelines = CreateForwardPipelineRegistration();
    ASSERT_TRUE(pipelines.IsOk()) << std::string(pipelines.GetError().Message());
    auto pipelineRegistration = std::move(pipelines).Unwrap();

    duct::render_runtime::RenderRuntimeCreateDesc desc{.shaderLibrary = library};
    SelectForwardPipeline(desc, pipelineRegistration);
    desc.context.window = TestWindow();
    desc.context.rhiDevice = &device;
    desc.context.primaryPresentationTarget = device.PrimaryPresentationTarget();
    desc.context.gpuRuntime = &gpuRuntime;
    desc.context.vfs = &vfs;
    desc.context.assetRegistry = &assets;
    desc.context.resourceRegistry = &resources;
    desc.context.world = &world;
    desc.context.sceneWorld = &sceneWorld;
    desc.context.computeWorldTransforms = &transforms;
    desc.context.cameraSystem = &cameraSystem;
    desc.context.jobSystem = &jobs;
    desc.options.environmentPolicy =
        duct::render_runtime::RuntimeEnvironmentPolicy::AllowNoEnvironment;
    auto instance = duct::render_runtime::RenderRuntimeInstance::Create(std::move(desc));
    ASSERT_TRUE(instance.IsOk()) << std::string(instance.GetError().Message());
    auto runtime = std::move(instance).Unwrap();

    auto lifecycle =
        duct::render::RenderFrameLifecycle::Create(duct::render::RenderFrameLifecycleDesc{
            .framesInFlight =
                duct::render::FramesInFlightConfig{.maxFramesInFlight = 2, .cpuSubmitLead = 1},
            .backPressurePolicy = duct::render::FrameBackPressurePolicy::RejectWhenUnsafe,
            .ownerThreadPolicy = duct::render::OwnerThreadAccessPolicy::SingleOwnerThread,
            .ownerToken = kTestRenderOwner,
        });
    ASSERT_TRUE(lifecycle.IsOk()) << std::string(lifecycle.GetError().Message());
    auto frameLifecycle = std::move(lifecycle).Unwrap();
    auto outputSet = MakeOutputSet();
    auto token = frameLifecycle.BeginFrame(duct::render::RenderFrameBeginDesc{
        .kind = duct::render::RenderFrameKind::Scene,
        .ownerToken = kTestRenderOwner,
        .outputSet = outputSet,
    });
    ASSERT_TRUE(token.IsOk()) << std::string(token.GetError().Message());
    auto frameToken = std::move(token).Unwrap();
    auto serial = frameToken.GetFrameSerial();
    ASSERT_TRUE(serial.IsOk()) << std::string(serial.GetError().Message());
    auto snapshotResult = duct::render::CreateRenderFrameSnapshot(
        duct::render::RenderFrameKind::Scene, serial.Unwrap(), outputSet, 0.0, 0.0);
    ASSERT_TRUE(snapshotResult.IsOk()) << std::string(snapshotResult.GetError().Message());
    const auto& snapshot = snapshotResult.Unwrap();
    duct::render::FrameContext frameContext;

    ASSERT_TRUE(runtime->BeginFrame(snapshot, frameToken).IsOk());
    auto extract = runtime->Extract(snapshot, frameContext);

    ASSERT_TRUE(extract.IsOk()) << std::string(extract.GetError().Message());
    EXPECT_EQ(runtime->GetFrameDiagnostics().allowedNoEnvironmentUseCount, 1U);
    EXPECT_TRUE(runtime->EndFrame(serial.Unwrap(), false).IsOk());
    runtime->Shutdown();
    EXPECT_TRUE(jobs.Shutdown().IsOk());
}

TEST(RenderRuntimeInstance, PreviewEnvironmentOverrideUsesLightingWithoutInertDiagnostic) {
    duct::tests::rendering::MockDevice device;
    device.SetPrimaryPresentationTarget(1280, 720, duct::rhi::Format::B8G8R8A8_UNorm);
    duct::io::VFS vfs;
    duct::resource::ResourceRegistry resources(vfs);
    duct::resource::AssetRegistry assets;
    MountEnvironmentTestResources(vfs, assets);
    duct::ecs::World world;
    duct::scene::SceneWorld sceneWorld(world);
    duct::scene::ComputeWorldTransforms transforms(world);
    duct::camera::CameraSystem cameraSystem(world);
    duct::jobs::JobSystem jobs;
    ASSERT_TRUE(jobs.Initialize(duct::jobs::JobSystemDesc{}).IsOk());
    auto runtimeResult = duct::gpu_runtime::GpuRuntime::Create(
        duct::gpu_runtime::GpuRuntimeCreateDesc{.device = &device});
    ASSERT_TRUE(runtimeResult.IsOk()) << runtimeResult.GetError().Message();
    auto gpuRuntime = std::move(runtimeResult).Unwrap();
    auto shaderLibrary = duct::shader::ShaderLibrary::LoadFromPackageRoot(DUCT_SHADER_PACKAGE_ROOT);
    ASSERT_TRUE(shaderLibrary.IsOk()) << std::string(shaderLibrary.GetError().Message());
    auto library = std::move(shaderLibrary).Unwrap();
    auto pipelines = CreateForwardPipelineRegistration();
    ASSERT_TRUE(pipelines.IsOk()) << std::string(pipelines.GetError().Message());
    auto pipelineRegistration = std::move(pipelines).Unwrap();

    duct::render_runtime::RenderRuntimeCreateDesc desc{.shaderLibrary = library};
    SelectForwardPipeline(desc, pipelineRegistration);
    desc.context.window = TestWindow();
    desc.context.rhiDevice = &device;
    desc.context.primaryPresentationTarget = device.PrimaryPresentationTarget();
    desc.context.gpuRuntime = &gpuRuntime;
    desc.context.vfs = &vfs;
    desc.context.assetRegistry = &assets;
    desc.context.resourceRegistry = &resources;
    desc.context.world = &world;
    desc.context.sceneWorld = &sceneWorld;
    desc.context.computeWorldTransforms = &transforms;
    desc.context.cameraSystem = &cameraSystem;
    desc.context.jobSystem = &jobs;
    desc.options.environmentPolicy =
        duct::render_runtime::RuntimeEnvironmentPolicy::AllowNoEnvironment;
    auto instance = duct::render_runtime::RenderRuntimeInstance::Create(std::move(desc));
    ASSERT_TRUE(instance.IsOk()) << std::string(instance.GetError().Message());
    auto runtime = std::move(instance).Unwrap();

    auto invalidOverride =
        runtime->SetEnvironmentOverride(duct::render_runtime::RenderRuntimeEnvironmentOverride{});
    ASSERT_TRUE(invalidOverride.IsErr());
    EXPECT_EQ(invalidOverride.GetError().Code(), duct::ErrorCode::InvalidData);

    auto previewOverride =
        runtime->SetEnvironmentOverride(duct::render_runtime::RenderRuntimeEnvironmentOverride{
            .environmentAssetId = duct::scene_renderer::kDefaultEnvironmentAssetId,
            .drawSkybox = false,
        });
    ASSERT_TRUE(previewOverride.IsOk()) << previewOverride.GetError().Message();
    auto clearColor = runtime->SetClearColor(duct::rhi::ClearColor{0.2F, 0.2F, 0.2F, 1.0F});
    ASSERT_TRUE(clearColor.IsOk()) << clearColor.GetError().Message();

    auto lifecycle =
        duct::render::RenderFrameLifecycle::Create(duct::render::RenderFrameLifecycleDesc{
            .framesInFlight =
                duct::render::FramesInFlightConfig{.maxFramesInFlight = 2, .cpuSubmitLead = 1},
            .backPressurePolicy = duct::render::FrameBackPressurePolicy::RejectWhenUnsafe,
            .ownerThreadPolicy = duct::render::OwnerThreadAccessPolicy::SingleOwnerThread,
            .ownerToken = kTestRenderOwner,
        });
    ASSERT_TRUE(lifecycle.IsOk()) << std::string(lifecycle.GetError().Message());
    auto frameLifecycle = std::move(lifecycle).Unwrap();
    auto outputSet = MakeOutputSet();
    auto token = frameLifecycle.BeginFrame(duct::render::RenderFrameBeginDesc{
        .kind = duct::render::RenderFrameKind::Scene,
        .ownerToken = kTestRenderOwner,
        .outputSet = outputSet,
    });
    ASSERT_TRUE(token.IsOk()) << std::string(token.GetError().Message());
    auto frameToken = std::move(token).Unwrap();
    auto serial = frameToken.GetFrameSerial();
    ASSERT_TRUE(serial.IsOk()) << std::string(serial.GetError().Message());
    auto snapshotResult = duct::render::CreateRenderFrameSnapshot(
        duct::render::RenderFrameKind::Scene, serial.Unwrap(), outputSet, 0.0, 0.0);
    ASSERT_TRUE(snapshotResult.IsOk()) << std::string(snapshotResult.GetError().Message());
    const auto& snapshot = snapshotResult.Unwrap();
    duct::render::FrameContext frameContext;

    ASSERT_TRUE(runtime->BeginFrame(snapshot, frameToken).IsOk());
    auto extract = runtime->Extract(snapshot, frameContext);

    ASSERT_TRUE(extract.IsOk()) << std::string(extract.GetError().Message());
    EXPECT_EQ(runtime->GetFrameDiagnostics().allowedNoEnvironmentUseCount, 0U);
    EXPECT_TRUE(runtime->EndFrame(serial.Unwrap(), false).IsOk());
    runtime->Shutdown();
    EXPECT_TRUE(jobs.Shutdown().IsOk());
}

TEST(RenderRuntimeInstance, OverlayPassRequiresPreservedSceneDepthAndRunsBeforeTonemap) {
    duct::tests::rendering::MockDevice device;
    device.SetPrimaryPresentationTarget(1280, 720, duct::rhi::Format::B8G8R8A8_UNorm);
    duct::io::VFS vfs;
    duct::resource::ResourceRegistry resources(vfs);
    duct::resource::AssetRegistry assets;
    MountEnvironmentTestResources(vfs, assets);
    duct::ecs::World world;
    duct::scene::SceneWorld sceneWorld(world);
    duct::scene::ComputeWorldTransforms transforms(world);
    duct::camera::CameraSystem cameraSystem(world);
    duct::jobs::JobSystem jobs;
    ASSERT_TRUE(jobs.Initialize(duct::jobs::JobSystemDesc{}).IsOk());
    auto runtimeResult = duct::gpu_runtime::GpuRuntime::Create(
        duct::gpu_runtime::GpuRuntimeCreateDesc{.device = &device});
    ASSERT_TRUE(runtimeResult.IsOk()) << runtimeResult.GetError().Message();
    auto gpuRuntime = std::move(runtimeResult).Unwrap();
    auto shaderLibrary = duct::shader::ShaderLibrary::LoadFromPackageRoot(DUCT_SHADER_PACKAGE_ROOT);
    ASSERT_TRUE(shaderLibrary.IsOk()) << std::string(shaderLibrary.GetError().Message());
    auto library = std::move(shaderLibrary).Unwrap();
    auto pipelines = CreateForwardPipelineRegistration();
    ASSERT_TRUE(pipelines.IsOk()) << std::string(pipelines.GetError().Message());
    auto pipelineRegistration = std::move(pipelines).Unwrap();

    duct::render_runtime::RenderRuntimeCreateDesc desc{.shaderLibrary = library};
    SelectForwardPipeline(desc, pipelineRegistration);
    desc.context.window = TestWindow();
    desc.context.rhiDevice = &device;
    desc.context.primaryPresentationTarget = device.PrimaryPresentationTarget();
    desc.context.gpuRuntime = &gpuRuntime;
    desc.context.vfs = &vfs;
    desc.context.assetRegistry = &assets;
    desc.context.resourceRegistry = &resources;
    desc.context.world = &world;
    desc.context.sceneWorld = &sceneWorld;
    desc.context.computeWorldTransforms = &transforms;
    desc.context.cameraSystem = &cameraSystem;
    desc.context.jobSystem = &jobs;
    desc.options.output = duct::render_runtime::RuntimeViewportOutput::ViewportTexture;
    desc.options.cameraSource = duct::render_runtime::RuntimeCameraSource::ExternalSceneCameraView;
    desc.options.environmentPolicy =
        duct::render_runtime::RuntimeEnvironmentPolicy::AllowNoEnvironment;

    auto instanceWithoutDepth = duct::render_runtime::RenderRuntimeInstance::Create(desc);
    ASSERT_TRUE(instanceWithoutDepth.IsOk())
        << std::string(instanceWithoutDepth.GetError().Message());
    auto overlay = std::make_shared<RecordingOverlayPass>();
    auto rejectedOverlay = instanceWithoutDepth.Unwrap()->ConfigureOverlayPasses(
        MakeOverlaySet(overlay, "duct.test.overlay.depth"));
    ASSERT_TRUE(rejectedOverlay.IsErr());
    EXPECT_EQ(rejectedOverlay.GetError().Code(), duct::ErrorCode::InvalidData);
    EXPECT_NE(std::string(rejectedOverlay.GetError().Message()).find("preserveSceneDepth"),
              std::string::npos);
    instanceWithoutDepth.Unwrap()->Shutdown();

    desc.options.preserveSceneDepth = true;
    auto instance = duct::render_runtime::RenderRuntimeInstance::Create(std::move(desc));
    ASSERT_TRUE(instance.IsOk()) << std::string(instance.GetError().Message());
    auto runtime = std::move(instance).Unwrap();

    duct::render::RenderOverlaySetDesc duplicateOverlaySet;
    duplicateOverlaySet.passes.push_back(duct::render::RenderOverlayPassDesc{
        .id = "duct.test.overlay.duplicate",
        .phases = {duct::render::RenderOverlayPhase::SceneColorBeforeTonemap},
        .readsSceneDepth = true,
        .writesSceneColor = true,
        .pass = overlay,
    });
    duplicateOverlaySet.passes.push_back(duct::render::RenderOverlayPassDesc{
        .id = "duct.test.overlay.duplicate",
        .phases = {duct::render::RenderOverlayPhase::SceneColorBeforeTonemap},
        .readsSceneDepth = true,
        .writesSceneColor = true,
        .pass = overlay,
    });
    auto duplicateOverlay = runtime->ConfigureOverlayPasses(std::move(duplicateOverlaySet));
    ASSERT_TRUE(duplicateOverlay.IsErr());
    EXPECT_EQ(duplicateOverlay.GetError().Code(), duct::ErrorCode::InvalidData);

    auto nullOverlay = runtime->ConfigureOverlayPasses(duct::render::RenderOverlaySetDesc{
        .passes =
            {
                duct::render::RenderOverlayPassDesc{
                    .id = "duct.test.overlay.null",
                    .phases = {duct::render::RenderOverlayPhase::SceneColorBeforeTonemap},
                    .readsSceneDepth = true,
                    .writesSceneColor = true,
                    .pass = {},
                },
            },
    });
    ASSERT_TRUE(nullOverlay.IsErr());
    EXPECT_EQ(nullOverlay.GetError().Code(), duct::ErrorCode::InvalidData);

    std::vector<duct::render::RenderOverlayPassDesc> invalidPhaseContracts;
    invalidPhaseContracts.push_back({
        .id = "duct.test.overlay.empty_phases",
        .phases = {},
        .readsSceneDepth = false,
        .writesSceneColor = false,
        .pass = overlay,
    });
    invalidPhaseContracts.push_back({
        .id = "duct.test.overlay.duplicate_phase",
        .phases = {duct::render::RenderOverlayPhase::SceneColorBeforeTonemap,
                   duct::render::RenderOverlayPhase::SceneColorBeforeTonemap},
        .readsSceneDepth = false,
        .writesSceneColor = true,
        .pass = overlay,
    });
    invalidPhaseContracts.push_back({
        .id = "duct.test.overlay.scene_write_without_pre",
        .phases = {duct::render::RenderOverlayPhase::ViewportColorAfterTonemap},
        .readsSceneDepth = false,
        .writesSceneColor = true,
        .readsViewportColor = true,
        .writesViewportColor = true,
        .pass = overlay,
    });
    invalidPhaseContracts.push_back({
        .id = "duct.test.overlay.viewport_access_without_post",
        .phases = {duct::render::RenderOverlayPhase::SceneColorBeforeTonemap},
        .readsSceneDepth = false,
        .writesSceneColor = true,
        .readsViewportColor = true,
        .pass = overlay,
    });
    invalidPhaseContracts.push_back({
        .id = "duct.test.overlay.post_without_viewport_access",
        .phases = {duct::render::RenderOverlayPhase::ViewportColorAfterTonemap},
        .readsSceneDepth = false,
        .writesSceneColor = false,
        .pass = overlay,
    });
    for (auto& invalidContract : invalidPhaseContracts) {
        SCOPED_TRACE(invalidContract.id);
        auto rejected = runtime->ConfigureOverlayPasses(duct::render::RenderOverlaySetDesc{
            .passes = {std::move(invalidContract)},
        });
        ASSERT_TRUE(rejected.IsErr());
        EXPECT_EQ(rejected.GetError().Code(), duct::ErrorCode::InvalidData);
    }

    auto acceptedOverlay =
        runtime->ConfigureOverlayPasses(MakeOverlaySet(overlay, "duct.test.overlay.accepted"));
    ASSERT_TRUE(acceptedOverlay.IsOk()) << acceptedOverlay.GetError().Message();
    auto previewEnvironment =
        runtime->SetEnvironmentOverride(duct::render_runtime::RenderRuntimeEnvironmentOverride{
            .environmentAssetId = duct::scene_renderer::kDefaultEnvironmentAssetId,
            .drawSkybox = false,
        });
    ASSERT_TRUE(previewEnvironment.IsOk()) << previewEnvironment.GetError().Message();
    ASSERT_TRUE(runtime->SetExternalCameraView(MakeActiveCameraView()).IsOk());

    auto lifecycle =
        duct::render::RenderFrameLifecycle::Create(duct::render::RenderFrameLifecycleDesc{
            .framesInFlight =
                duct::render::FramesInFlightConfig{.maxFramesInFlight = 2, .cpuSubmitLead = 1},
            .backPressurePolicy = duct::render::FrameBackPressurePolicy::RejectWhenUnsafe,
            .ownerThreadPolicy = duct::render::OwnerThreadAccessPolicy::SingleOwnerThread,
            .ownerToken = kTestRenderOwner,
        });
    ASSERT_TRUE(lifecycle.IsOk()) << std::string(lifecycle.GetError().Message());
    auto frameLifecycle = std::move(lifecycle).Unwrap();
    auto outputSet = MakeOutputSet();
    auto token = frameLifecycle.BeginFrame(duct::render::RenderFrameBeginDesc{
        .kind = duct::render::RenderFrameKind::Scene,
        .ownerToken = kTestRenderOwner,
        .outputSet = outputSet,
    });
    ASSERT_TRUE(token.IsOk()) << std::string(token.GetError().Message());
    auto frameToken = std::move(token).Unwrap();
    auto serial = frameToken.GetFrameSerial();
    ASSERT_TRUE(serial.IsOk()) << std::string(serial.GetError().Message());
    auto snapshotResult = duct::render::CreateRenderFrameSnapshot(
        duct::render::RenderFrameKind::Scene, serial.Unwrap(), outputSet, 0.0, 0.0);
    ASSERT_TRUE(snapshotResult.IsOk()) << std::string(snapshotResult.GetError().Message());
    const auto& snapshot = snapshotResult.Unwrap();
    duct::render::FrameContext frameContext;

    ASSERT_TRUE(runtime->BeginFrame(snapshot, frameToken).IsOk());
    ASSERT_TRUE(runtime->Extract(snapshot, frameContext).IsOk());
    duct::frame_graph::FrameGraph graph;
    duct::rhi::FrameResourceContext frameResource{
        .frameSlot = 0,
        .framesInFlight = 2,
        .frameSerial = serial.Unwrap().value,
    };
    auto primaryInfo = device.GetPresentationTargetInfo(device.PrimaryPresentationTarget());
    ASSERT_TRUE(primaryInfo.IsOk()) << primaryInfo.GetError().Message();
    const duct::rhi::AcquiredPresentationTarget acquiredPrimary[]{
        duct::rhi::AcquiredPresentationTarget{
            .target = device.PrimaryPresentationTarget(),
            .info = primaryInfo.Unwrap(),
        },
    };
    auto build = runtime->BuildFrameGraph(snapshot, frameContext,
                                          duct::render_runtime::RenderRuntimeFrameGraphContext{
                                              .frameGraph = graph,
                                              .frameResource = frameResource,
                                              .acquiredPresentationTargets = acquiredPrimary,
                                          });
    ASSERT_TRUE(build.IsOk()) << build.GetError().Message();
    ASSERT_TRUE(graph.Compile().IsOk());
    auto planResult = graph.GetCompilePlan();
    ASSERT_TRUE(planResult.IsOk()) << planResult.GetError().Message();
    const auto& plan = planResult.Unwrap().get();

    const auto scenePass = FindPassIndexByName(plan, "scene_color");
    const auto overlayPass = FindPassIndexByName(plan, "test_overlay");
    const auto tonemapPass = FindPassIndexByName(plan, "tonemap");
    ASSERT_NE(scenePass, duct::frame_graph::kInvalidPassIndex);
    ASSERT_NE(overlayPass, duct::frame_graph::kInvalidPassIndex);
    ASSERT_NE(tonemapPass, duct::frame_graph::kInvalidPassIndex);
    EXPECT_LT(scenePass, overlayPass);
    EXPECT_LT(overlayPass, tonemapPass);

    ASSERT_EQ(overlay->callCount, 1);
    EXPECT_EQ(overlay->seenSceneColor, runtime->GetSceneColorFrameGraphResource());
    EXPECT_EQ(overlay->seenSceneDepth, runtime->GetSceneDepthFrameGraphResource());
    EXPECT_NE(overlay->seenSceneColor, duct::frame_graph::kInvalidResourceHandle);
    EXPECT_NE(overlay->seenSceneDepth, duct::frame_graph::kInvalidResourceHandle);
    EXPECT_EQ(overlay->seenWidth, 1280U);
    EXPECT_EQ(overlay->seenHeight, 720U);
    EXPECT_EQ(overlay->seenSceneColorFormat, duct::rhi::Format::R16G16B16A16_SFloat);
    EXPECT_TRUE(duct::rhi::IsDepthFormat(overlay->seenSceneDepthFormat));

    const auto sceneDepthUses = duct::frame_graph::GetDepthAttachments(plan.passes[scenePass]);
    ASSERT_EQ(sceneDepthUses.size(), 1U);
    EXPECT_EQ(sceneDepthUses[0].storeOp, duct::rhi::StoreOp::Store);

    const auto overlayDepthUses = duct::frame_graph::GetDepthAttachments(plan.passes[overlayPass]);
    ASSERT_EQ(overlayDepthUses.size(), 1U);
    EXPECT_EQ(overlayDepthUses[0].kind, duct::frame_graph::FrameGraphUseKind::DepthReadAttachment);
    EXPECT_EQ(overlayDepthUses[0].state, duct::frame_graph::FrameResourceState::DepthRead);

    EXPECT_TRUE(runtime->EndFrame(serial.Unwrap(), false).IsOk());
    ASSERT_TRUE(
        frameLifecycle.Abort(frameToken, duct::render::RenderFrameAbortReason::ValidationFailed)
            .IsOk());
    ASSERT_TRUE(frameLifecycle.RetireFrame(serial.Unwrap()).IsOk());
    ASSERT_TRUE(frameLifecycle.CancelUnsubmittedFrame(serial.Unwrap()).IsOk());

    auto buildFrameAndCheckPlan = [&](auto&& checkPlan) {
        auto camera = runtime->SetExternalCameraView(MakeActiveCameraView());
        ASSERT_TRUE(camera.IsOk()) << camera.GetError().Message();
        auto nextToken = frameLifecycle.BeginFrame(duct::render::RenderFrameBeginDesc{
            .kind = duct::render::RenderFrameKind::Scene,
            .ownerToken = kTestRenderOwner,
            .outputSet = outputSet,
        });
        ASSERT_TRUE(nextToken.IsOk()) << std::string(nextToken.GetError().Message());
        auto nextFrameToken = std::move(nextToken).Unwrap();
        auto nextSerial = nextFrameToken.GetFrameSerial();
        ASSERT_TRUE(nextSerial.IsOk()) << std::string(nextSerial.GetError().Message());
        auto nextSlot = nextFrameToken.GetFrameSlot();
        ASSERT_TRUE(nextSlot.IsOk()) << std::string(nextSlot.GetError().Message());
        const auto nextSerialValue = nextSerial.Unwrap();
        auto nextSnapshotResult = duct::render::CreateRenderFrameSnapshot(
            duct::render::RenderFrameKind::Scene, nextSerialValue, outputSet, 0.0, 0.0);
        ASSERT_TRUE(nextSnapshotResult.IsOk())
            << std::string(nextSnapshotResult.GetError().Message());
        const auto& nextSnapshot = nextSnapshotResult.Unwrap();
        duct::render::FrameContext nextFrameContext;

        auto begin = runtime->BeginFrame(nextSnapshot, nextFrameToken);
        ASSERT_TRUE(begin.IsOk()) << begin.GetError().Message();
        auto extract = runtime->Extract(nextSnapshot, nextFrameContext);
        ASSERT_TRUE(extract.IsOk()) << extract.GetError().Message();
        duct::frame_graph::FrameGraph nextGraph;
        duct::rhi::FrameResourceContext nextFrameResource{
            .frameSlot = nextSlot.Unwrap().value,
            .framesInFlight = 2,
            .frameSerial = nextSerialValue.value,
        };
        auto nextBuild =
            runtime->BuildFrameGraph(nextSnapshot, nextFrameContext,
                                     duct::render_runtime::RenderRuntimeFrameGraphContext{
                                         .frameGraph = nextGraph,
                                         .frameResource = nextFrameResource,
                                         .acquiredPresentationTargets = acquiredPrimary,
                                     });
        ASSERT_TRUE(nextBuild.IsOk()) << nextBuild.GetError().Message();
        ASSERT_TRUE(nextGraph.Compile().IsOk());
        auto nextPlanResult = nextGraph.GetCompilePlan();
        ASSERT_TRUE(nextPlanResult.IsOk()) << nextPlanResult.GetError().Message();
        checkPlan(nextPlanResult.Unwrap().get());
        EXPECT_TRUE(runtime->EndFrame(nextSerialValue, false).IsOk());
        ASSERT_TRUE(
            frameLifecycle
                .Abort(nextFrameToken, duct::render::RenderFrameAbortReason::ValidationFailed)
                .IsOk());
        ASSERT_TRUE(frameLifecycle.RetireFrame(nextSerialValue).IsOk());
        ASSERT_TRUE(frameLifecycle.CancelUnsubmittedFrame(nextSerialValue).IsOk());
    };

    runtime->ClearOverlayPasses();
    buildFrameAndCheckPlan([&](const duct::frame_graph::FrameGraphCompilePlan& clearedPlan) {
        EXPECT_EQ(FindPassIndexByName(clearedPlan, "test_overlay"),
                  duct::frame_graph::kInvalidPassIndex);
        EXPECT_EQ(overlay->callCount, 1);
    });

    auto replacementOverlay = std::make_shared<RecordingOverlayPass>("test_overlay_reconfigured");
    auto replacementInstall = runtime->ConfigureOverlayPasses(
        MakeOverlaySet(replacementOverlay, "duct.test.overlay.reconfigured"));
    ASSERT_TRUE(replacementInstall.IsOk()) << replacementInstall.GetError().Message();
    buildFrameAndCheckPlan([&](const duct::frame_graph::FrameGraphCompilePlan& reconfiguredPlan) {
        EXPECT_EQ(overlay->callCount, 1);
        EXPECT_EQ(replacementOverlay->callCount, 1);
        EXPECT_NE(FindPassIndexByName(reconfiguredPlan, "test_overlay_reconfigured"),
                  duct::frame_graph::kInvalidPassIndex);
    });

    auto phasedOverlay = std::make_shared<RecordingOverlayPass>("test_overlay_phased");
    auto phasedInstall = runtime->ConfigureOverlayPasses({
        .passes =
            {
                {
                    .id = "duct.test.overlay.phased",
                    .phases = {duct::render::RenderOverlayPhase::SceneColorBeforeTonemap,
                               duct::render::RenderOverlayPhase::ViewportColorAfterTonemap},
                    .readsSceneDepth = true,
                    .writesSceneColor = true,
                    .readsViewportColor = true,
                    .writesViewportColor = true,
                    .pass = phasedOverlay,
                },
            },
    });
    ASSERT_TRUE(phasedInstall.IsOk()) << phasedInstall.GetError().Message();
    buildFrameAndCheckPlan([&](const duct::frame_graph::FrameGraphCompilePlan& phasedPlan) {
        const auto pre = FindPassIndexByName(phasedPlan, "test_overlay_phased");
        const auto tonemap = FindPassIndexByName(phasedPlan, "tonemap");
        const auto post = FindPassIndexByName(phasedPlan, "test_overlay_phased_post");
        ASSERT_NE(pre, duct::frame_graph::kInvalidPassIndex);
        ASSERT_NE(tonemap, duct::frame_graph::kInvalidPassIndex);
        ASSERT_NE(post, duct::frame_graph::kInvalidPassIndex);
        EXPECT_LT(pre, tonemap);
        EXPECT_LT(tonemap, post);
        EXPECT_EQ(phasedOverlay->callCount, 2);
    });

    runtime->Shutdown();
    EXPECT_TRUE(jobs.Shutdown().IsOk());
}

TEST(RenderRuntimeInstance, RejectsMissingRhiDevice) {
    auto shaderLibrary = duct::shader::ShaderLibrary::LoadFromPackageRoot(DUCT_SHADER_PACKAGE_ROOT);
    ASSERT_TRUE(shaderLibrary.IsOk()) << std::string(shaderLibrary.GetError().Message());
    auto library = std::move(shaderLibrary).Unwrap();
    auto pipelines = CreateForwardPipelineRegistration();
    ASSERT_TRUE(pipelines.IsOk()) << std::string(pipelines.GetError().Message());
    auto pipelineRegistration = std::move(pipelines).Unwrap();
    duct::render_runtime::RenderRuntimeCreateDesc desc{.shaderLibrary = library};
    SelectForwardPipeline(desc, pipelineRegistration);
    desc.options.output = duct::render_runtime::RuntimeViewportOutput::ViewportTexture;
    desc.options.bootstrapSampleScene = false;
    desc.options.cameraSource = duct::render_runtime::RuntimeCameraSource::ExternalSceneCameraView;
    desc.options.environmentPolicy =
        duct::render_runtime::RuntimeEnvironmentPolicy::AllowNoEnvironment;

    auto instance = duct::render_runtime::RenderRuntimeInstance::Create(std::move(desc));

    EXPECT_TRUE(instance.IsErr());
    EXPECT_EQ(instance.GetError().Code(), duct::ErrorCode::InvalidData);
}

} // namespace
