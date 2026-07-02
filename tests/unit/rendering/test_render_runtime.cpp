#include "engine/rendering/render_runtime/render_runtime_instance.h"

#include "engine/camera/camera_system.h"
#include "engine/core/io/vfs.h"
#include "engine/ecs/world.h"
#include "engine/jobs/job_system.h"
#include "engine/rendering/gpu_runtime/gpu_runtime.h"
#include "engine/rendering/pipelines/forward/forward_render_pipeline.h"
#include "engine/rendering/pipelines/forward_runtime_provider/forward_runtime_provider.h"
#include "engine/rendering/render_core/render_frame_lifecycle.h"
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
        return duct::Result<RuntimePipelineRegistration>::Err(
            registerResult.GetError(), "forward runtime provider registration failed: " +
                                           std::string(registerResult.GetMessage()));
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
    ASSERT_TRUE(mount.IsOk()) << mount.GetMessage();

    auto registerBrdf = assetRegistry.RegisterAsset(
        duct::scene_renderer::kBrdfLutAssetId, duct::scene_renderer::kBrdfLutVfsPath,
        duct::resource::ResourceTraits<duct::resource::TextureResource>::GetTypeHash());
    ASSERT_TRUE(registerBrdf.IsOk()) << registerBrdf.GetMessage();

    auto registerEnvironment = assetRegistry.RegisterAsset(
        duct::scene_renderer::kDefaultEnvironmentAssetId,
        duct::scene_renderer::kDefaultEnvironmentVfsPath,
        duct::resource::ResourceTraits<duct::resource::EnvironmentResource>::GetTypeHash());
    ASSERT_TRUE(registerEnvironment.IsOk()) << registerEnvironment.GetMessage();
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
            duct::ErrorCode::InvalidData, "mismatched provider should not create");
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
            duct::ErrorCode::InvalidData, "counting provider should not create");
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
    EXPECT_EQ(result.GetError(), duct::ErrorCode::InvalidData);
}

TEST(RenderRuntimePipelineRegistry, RejectsProviderDescriptorEntryIdMismatch) {
    duct::render_runtime::RenderRuntimePipelineRegistry registry;

    auto result = registry.Register(std::make_unique<MismatchedProvider>());

    EXPECT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError(), duct::ErrorCode::InvalidData);
}

TEST(RenderRuntimePipelineRegistry, OwnsRegisteredProviderLifetime) {
    bool destroyed = false;
    const duct::render_runtime::RenderRuntimePipelineProvider* rawProvider = nullptr;
    {
        duct::render_runtime::RenderRuntimePipelineRegistry registry;
        auto provider = std::make_unique<CountingProvider>(destroyed);
        rawProvider = provider.get();

        auto registered = registry.Register(std::move(provider));

        ASSERT_TRUE(registered.IsOk()) << registered.GetMessage();
        auto found = registry.Find(CountingProvider::Id());
        ASSERT_TRUE(found.IsOk()) << found.GetMessage();
        EXPECT_EQ(&found.Unwrap().get(), rawProvider);
        EXPECT_FALSE(destroyed);
    }

    EXPECT_TRUE(destroyed);
}

TEST(RenderRuntimeInstance, DefaultsDoNotBootstrapSampleScene) {
    duct::tests::rendering::MockDevice device;
    device.SetSwapchain(1280, 720, duct::rhi::Format::B8G8R8A8_UNorm);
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
    ASSERT_TRUE(runtimeResult.IsOk()) << runtimeResult.GetMessage();
    auto gpuRuntime = std::move(runtimeResult).Unwrap();
    auto shaderLibrary = duct::shader::ShaderLibrary::LoadFromPackageRoot(DUCT_SHADER_PACKAGE_ROOT);
    ASSERT_TRUE(shaderLibrary.IsOk()) << std::string(shaderLibrary.GetMessage());
    auto library = std::move(shaderLibrary).Unwrap();
    auto pipelines = CreateForwardPipelineRegistration();
    ASSERT_TRUE(pipelines.IsOk()) << std::string(pipelines.GetMessage());
    auto pipelineRegistration = std::move(pipelines).Unwrap();

    duct::render_runtime::RenderRuntimeCreateDesc desc{.shaderLibrary = library};
    SelectForwardPipeline(desc, pipelineRegistration);
    desc.context.window = TestWindow();
    desc.context.rhiDevice = &device;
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

    ASSERT_TRUE(instance.IsOk()) << std::string(instance.GetMessage());
    auto runtime = std::move(instance).Unwrap();
    EXPECT_EQ(runtime->PipelineId(), duct::render_pipeline_forward::kForwardRenderPipelineId);
    EXPECT_EQ(world.GetEntityCount(), 0U);

    auto viewportOverride = runtime->SetViewportRenderSize(640, 360);
    ASSERT_TRUE(viewportOverride.IsErr());
    EXPECT_EQ(viewportOverride.GetError(), duct::ErrorCode::InvalidData);
    EXPECT_NE(std::string(viewportOverride.GetMessage()).find("swapchain output requires"),
              std::string::npos);

    runtime->Shutdown();
    EXPECT_TRUE(jobs.Shutdown().IsOk());
}

TEST(RenderRuntimeInstance, RequireActiveEnvironmentRejectsMissingEnvironmentOnExtract) {
    duct::tests::rendering::MockDevice device;
    device.SetSwapchain(1280, 720, duct::rhi::Format::B8G8R8A8_UNorm);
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
    ASSERT_TRUE(runtimeResult.IsOk()) << runtimeResult.GetMessage();
    auto gpuRuntime = std::move(runtimeResult).Unwrap();
    auto shaderLibrary = duct::shader::ShaderLibrary::LoadFromPackageRoot(DUCT_SHADER_PACKAGE_ROOT);
    ASSERT_TRUE(shaderLibrary.IsOk()) << std::string(shaderLibrary.GetMessage());
    auto library = std::move(shaderLibrary).Unwrap();
    auto pipelines = CreateForwardPipelineRegistration();
    ASSERT_TRUE(pipelines.IsOk()) << std::string(pipelines.GetMessage());
    auto pipelineRegistration = std::move(pipelines).Unwrap();

    duct::render_runtime::RenderRuntimeCreateDesc desc{.shaderLibrary = library};
    SelectForwardPipeline(desc, pipelineRegistration);
    desc.context.window = TestWindow();
    desc.context.rhiDevice = &device;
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
    ASSERT_TRUE(instance.IsOk()) << std::string(instance.GetMessage());
    auto runtime = std::move(instance).Unwrap();

    auto lifecycle =
        duct::render::RenderFrameLifecycle::Create(duct::render::RenderFrameLifecycleDesc{
            .framesInFlight =
                duct::render::FramesInFlightConfig{.maxFramesInFlight = 2, .cpuSubmitLead = 1},
            .backPressurePolicy = duct::render::FrameBackPressurePolicy::RejectWhenUnsafe,
            .ownerThreadPolicy = duct::render::OwnerThreadAccessPolicy::SingleOwnerThread,
            .ownerToken = kTestRenderOwner,
        });
    ASSERT_TRUE(lifecycle.IsOk()) << std::string(lifecycle.GetMessage());
    auto frameLifecycle = std::move(lifecycle).Unwrap();
    auto outputSet = MakeOutputSet();
    auto token = frameLifecycle.BeginFrame(duct::render::RenderFrameBeginDesc{
        .kind = duct::render::RenderFrameKind::Scene,
        .ownerToken = kTestRenderOwner,
        .outputSet = outputSet,
    });
    ASSERT_TRUE(token.IsOk()) << std::string(token.GetMessage());
    auto frameToken = std::move(token).Unwrap();
    auto serial = frameToken.GetFrameSerial();
    ASSERT_TRUE(serial.IsOk()) << std::string(serial.GetMessage());
    auto snapshotResult = duct::render::CreateRenderFrameSnapshot(
        duct::render::RenderFrameKind::Scene, serial.Unwrap(), outputSet, 0.0, 0.0);
    ASSERT_TRUE(snapshotResult.IsOk()) << std::string(snapshotResult.GetMessage());
    const auto& snapshot = snapshotResult.Unwrap();
    duct::render::FrameContext frameContext;

    ASSERT_TRUE(runtime->BeginFrame(snapshot, frameToken).IsOk());
    auto extract = runtime->Extract(snapshot, frameContext);

    ASSERT_TRUE(extract.IsErr());
    EXPECT_EQ(extract.GetError(), duct::ErrorCode::InvalidData);
    EXPECT_NE(std::string(extract.GetMessage()).find("requires an active EnvironmentComponent"),
              std::string::npos);
    EXPECT_TRUE(runtime->EndFrame(serial.Unwrap(), false).IsOk());
    runtime->Shutdown();
    EXPECT_TRUE(jobs.Shutdown().IsOk());
}

TEST(RenderRuntimeInstance, AllowNoEnvironmentRecordsPolicyDiagnostic) {
    duct::tests::rendering::MockDevice device;
    device.SetSwapchain(1280, 720, duct::rhi::Format::B8G8R8A8_UNorm);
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
    ASSERT_TRUE(runtimeResult.IsOk()) << runtimeResult.GetMessage();
    auto gpuRuntime = std::move(runtimeResult).Unwrap();
    auto shaderLibrary = duct::shader::ShaderLibrary::LoadFromPackageRoot(DUCT_SHADER_PACKAGE_ROOT);
    ASSERT_TRUE(shaderLibrary.IsOk()) << std::string(shaderLibrary.GetMessage());
    auto library = std::move(shaderLibrary).Unwrap();
    auto pipelines = CreateForwardPipelineRegistration();
    ASSERT_TRUE(pipelines.IsOk()) << std::string(pipelines.GetMessage());
    auto pipelineRegistration = std::move(pipelines).Unwrap();

    duct::render_runtime::RenderRuntimeCreateDesc desc{.shaderLibrary = library};
    SelectForwardPipeline(desc, pipelineRegistration);
    desc.context.window = TestWindow();
    desc.context.rhiDevice = &device;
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
    ASSERT_TRUE(instance.IsOk()) << std::string(instance.GetMessage());
    auto runtime = std::move(instance).Unwrap();

    auto lifecycle =
        duct::render::RenderFrameLifecycle::Create(duct::render::RenderFrameLifecycleDesc{
            .framesInFlight =
                duct::render::FramesInFlightConfig{.maxFramesInFlight = 2, .cpuSubmitLead = 1},
            .backPressurePolicy = duct::render::FrameBackPressurePolicy::RejectWhenUnsafe,
            .ownerThreadPolicy = duct::render::OwnerThreadAccessPolicy::SingleOwnerThread,
            .ownerToken = kTestRenderOwner,
        });
    ASSERT_TRUE(lifecycle.IsOk()) << std::string(lifecycle.GetMessage());
    auto frameLifecycle = std::move(lifecycle).Unwrap();
    auto outputSet = MakeOutputSet();
    auto token = frameLifecycle.BeginFrame(duct::render::RenderFrameBeginDesc{
        .kind = duct::render::RenderFrameKind::Scene,
        .ownerToken = kTestRenderOwner,
        .outputSet = outputSet,
    });
    ASSERT_TRUE(token.IsOk()) << std::string(token.GetMessage());
    auto frameToken = std::move(token).Unwrap();
    auto serial = frameToken.GetFrameSerial();
    ASSERT_TRUE(serial.IsOk()) << std::string(serial.GetMessage());
    auto snapshotResult = duct::render::CreateRenderFrameSnapshot(
        duct::render::RenderFrameKind::Scene, serial.Unwrap(), outputSet, 0.0, 0.0);
    ASSERT_TRUE(snapshotResult.IsOk()) << std::string(snapshotResult.GetMessage());
    const auto& snapshot = snapshotResult.Unwrap();
    duct::render::FrameContext frameContext;

    ASSERT_TRUE(runtime->BeginFrame(snapshot, frameToken).IsOk());
    auto extract = runtime->Extract(snapshot, frameContext);

    ASSERT_TRUE(extract.IsOk()) << std::string(extract.GetMessage());
    EXPECT_EQ(runtime->GetFrameDiagnostics().allowedNoEnvironmentUseCount, 1U);
    EXPECT_TRUE(runtime->EndFrame(serial.Unwrap(), false).IsOk());
    runtime->Shutdown();
    EXPECT_TRUE(jobs.Shutdown().IsOk());
}

TEST(RenderRuntimeInstance, PreviewEnvironmentOverrideUsesLightingWithoutInertDiagnostic) {
    duct::tests::rendering::MockDevice device;
    device.SetSwapchain(1280, 720, duct::rhi::Format::B8G8R8A8_UNorm);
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
    ASSERT_TRUE(runtimeResult.IsOk()) << runtimeResult.GetMessage();
    auto gpuRuntime = std::move(runtimeResult).Unwrap();
    auto shaderLibrary = duct::shader::ShaderLibrary::LoadFromPackageRoot(DUCT_SHADER_PACKAGE_ROOT);
    ASSERT_TRUE(shaderLibrary.IsOk()) << std::string(shaderLibrary.GetMessage());
    auto library = std::move(shaderLibrary).Unwrap();
    auto pipelines = CreateForwardPipelineRegistration();
    ASSERT_TRUE(pipelines.IsOk()) << std::string(pipelines.GetMessage());
    auto pipelineRegistration = std::move(pipelines).Unwrap();

    duct::render_runtime::RenderRuntimeCreateDesc desc{.shaderLibrary = library};
    SelectForwardPipeline(desc, pipelineRegistration);
    desc.context.window = TestWindow();
    desc.context.rhiDevice = &device;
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
    ASSERT_TRUE(instance.IsOk()) << std::string(instance.GetMessage());
    auto runtime = std::move(instance).Unwrap();

    auto invalidOverride =
        runtime->SetEnvironmentOverride(duct::render_runtime::RenderRuntimeEnvironmentOverride{});
    ASSERT_TRUE(invalidOverride.IsErr());
    EXPECT_EQ(invalidOverride.GetError(), duct::ErrorCode::InvalidData);

    auto previewOverride =
        runtime->SetEnvironmentOverride(duct::render_runtime::RenderRuntimeEnvironmentOverride{
            .environmentAssetId = duct::scene_renderer::kDefaultEnvironmentAssetId,
            .drawSkybox = false,
        });
    ASSERT_TRUE(previewOverride.IsOk()) << previewOverride.GetMessage();
    auto clearColor = runtime->SetClearColor(duct::rhi::ClearColor{0.2F, 0.2F, 0.2F, 1.0F});
    ASSERT_TRUE(clearColor.IsOk()) << clearColor.GetMessage();

    auto lifecycle =
        duct::render::RenderFrameLifecycle::Create(duct::render::RenderFrameLifecycleDesc{
            .framesInFlight =
                duct::render::FramesInFlightConfig{.maxFramesInFlight = 2, .cpuSubmitLead = 1},
            .backPressurePolicy = duct::render::FrameBackPressurePolicy::RejectWhenUnsafe,
            .ownerThreadPolicy = duct::render::OwnerThreadAccessPolicy::SingleOwnerThread,
            .ownerToken = kTestRenderOwner,
        });
    ASSERT_TRUE(lifecycle.IsOk()) << std::string(lifecycle.GetMessage());
    auto frameLifecycle = std::move(lifecycle).Unwrap();
    auto outputSet = MakeOutputSet();
    auto token = frameLifecycle.BeginFrame(duct::render::RenderFrameBeginDesc{
        .kind = duct::render::RenderFrameKind::Scene,
        .ownerToken = kTestRenderOwner,
        .outputSet = outputSet,
    });
    ASSERT_TRUE(token.IsOk()) << std::string(token.GetMessage());
    auto frameToken = std::move(token).Unwrap();
    auto serial = frameToken.GetFrameSerial();
    ASSERT_TRUE(serial.IsOk()) << std::string(serial.GetMessage());
    auto snapshotResult = duct::render::CreateRenderFrameSnapshot(
        duct::render::RenderFrameKind::Scene, serial.Unwrap(), outputSet, 0.0, 0.0);
    ASSERT_TRUE(snapshotResult.IsOk()) << std::string(snapshotResult.GetMessage());
    const auto& snapshot = snapshotResult.Unwrap();
    duct::render::FrameContext frameContext;

    ASSERT_TRUE(runtime->BeginFrame(snapshot, frameToken).IsOk());
    auto extract = runtime->Extract(snapshot, frameContext);

    ASSERT_TRUE(extract.IsOk()) << std::string(extract.GetMessage());
    EXPECT_EQ(runtime->GetFrameDiagnostics().allowedNoEnvironmentUseCount, 0U);
    EXPECT_TRUE(runtime->EndFrame(serial.Unwrap(), false).IsOk());
    runtime->Shutdown();
    EXPECT_TRUE(jobs.Shutdown().IsOk());
}

TEST(RenderRuntimeInstance, RejectsMissingRhiDevice) {
    auto shaderLibrary = duct::shader::ShaderLibrary::LoadFromPackageRoot(DUCT_SHADER_PACKAGE_ROOT);
    ASSERT_TRUE(shaderLibrary.IsOk()) << std::string(shaderLibrary.GetMessage());
    auto library = std::move(shaderLibrary).Unwrap();
    auto pipelines = CreateForwardPipelineRegistration();
    ASSERT_TRUE(pipelines.IsOk()) << std::string(pipelines.GetMessage());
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
    EXPECT_EQ(instance.GetError(), duct::ErrorCode::InvalidData);
}

} // namespace
