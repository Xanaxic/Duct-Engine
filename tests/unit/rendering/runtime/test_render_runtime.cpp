#include "engine/rendering/render_runtime/render_runtime_instance.h"

#include "engine/camera/camera_component.h"
#include "engine/camera/camera_system.h"
#include "engine/core/error/error_code.h"
#include "engine/core/error/result_macros.h"
#include "engine/core/io/vfs.h"
#include "engine/core/math/constants.h"
#include "engine/core/math/epsilon.h"
#include "engine/core/math/mat4.h"
#include "engine/ecs/world.h"
#include "engine/jobs/job_system.h"
#include "engine/rendering/frame_graph/frame_graph.h"
#include "engine/rendering/frame_graph/frame_graph_compile_plan.h"
#include "engine/rendering/gpu_runtime/gpu_runtime.h"
#include "engine/rendering/pipelines/forward/forward_frame_uniforms.h"
#include "engine/rendering/pipelines/forward/forward_render_pipeline.h"
#include "engine/rendering/pipelines/forward_runtime_provider/forward_runtime_provider.h"
#include "engine/rendering/render_core/render_frame_lifecycle.h"
#include "engine/rendering/render_core/render_graph_semantics.h"
#include "engine/rendering/render_core/render_overlay.h"
#include "engine/rendering/render_core/render_setup.h"
#include "engine/rendering/render_runtime/ray_bake_gpu_scene.h"
#include "engine/rendering/render_runtime/render_runtime_pipeline_registry.h"
#include "tests/shared/irradiance_volume_fixture.h"

#include "engine/rendering/scene_renderer/builtin_assets.h"
#include "engine/rendering/scene_renderer/render_scene_frame.h"
#include "engine/rendering/scene_renderer/render_scene_source.h"
#include "engine/rendering/shader_system/shader_library.h"
#include "engine/resource/asset_registry.h"
#include "engine/resource/resource_registry.h"
#include "engine/resource/resource_traits.h"
#include "engine/resource/resource_types/environment_resource.h"
#include "engine/resource/resource_types/material_resource.h"
#include "engine/resource/resource_types/mesh_resource.h"
#include "engine/resource/resource_types/texture_resource.h"
#include "engine/scene/components/environment.h"
#include "engine/scene/components/irradiance_volume.h"
#include "engine/scene/components/mesh_renderer.h"
#include "engine/scene/components/transform.h"
#include "engine/scene/components/viewport.h"
#include "engine/scene/scene_world.h"
#include "engine/scene/systems/compute_world_transforms.h"
#include "engine/scene/transform_dirty.h"
#include "tests/shared/rendering/mock_rhi_device.h"
#include "tests/shared/rendering/preview_sample_scene.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <cstdint>
#include <cstring>
#include <limits>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>
#include <vector>

#ifndef DUCT_SHADER_PACKAGE_ROOT
#define DUCT_SHADER_PACKAGE_ROOT "../../../../shaders"
#endif

#ifndef DUCT_ENGINE_RESOURCE_DIR
#define DUCT_ENGINE_RESOURCE_DIR "resources/engine"
#endif

#include "render_runtime_fixture.h"

namespace duct::tests::rendering::runtime_fixture {

TEST(RenderRuntimeInstance, HardwareRayPreparationBoundsUploadsAndReleasesPartialScene) {
    using namespace render_runtime;
    SceneRuntimeHarness harness;
    harness.device.SetAccelerationStructureSupport(true);
    harness.device.SetInlineRayQuerySupport(true);
    auto limits = harness.device.GetFeatureProfile().limits;
    limits.maxStorageBufferRange = rhi::IndexedTableReservation{}.storageBufferBytes;
    limits.maxAccelerationStructureInstanceCount = 32;
    limits.maxAccelerationStructureGeometryCount = 32;
    limits.maxAccelerationStructurePrimitiveCount = 32;
    harness.device.SetDeviceLimits(limits);
    ASSERT_TRUE(harness.CreateRuntime(false));
    auto& gpu = *harness.gpuRuntime;
    using Mesh = resource::MeshResource;
    const auto registerMesh = [&](const char* path) {
        return harness.resources.RegisterLoaded(
            path, Mesh{std::vector<resource::StaticMeshVertex>(4), {0, 1, 2, 0, 2, 3}});
    };
    const auto a = registerMesh("/a.mesh"), b = registerMesh("/b.mesh"),
               c = registerMesh("/c.mesh");
    ASSERT_TRUE(a.IsOk() && b.IsOk() && c.IsOk());
    const RayBakeHardwareInstance first{
        .mesh = a.Unwrap(), .geometryKey = {1, 1}, .ranges = {{0, 3}}};
    auto secondRange = first;
    secondRange.ranges[0].indexOffset = 3;
    const std::array instances{
        first, first, secondRange,
        RayBakeHardwareInstance{.mesh = b.Unwrap(), .geometryKey = {1, 2}, .ranges = {{0, 3}}},
        RayBakeHardwareInstance{.mesh = c.Unwrap(), .geometryKey = {1, 3}, .ranges = {{0, 3}}}};
    const std::array<BakeUint4, sizeof(SceneHeader) / sizeof(BakeUint4)> metadata{};
    const auto uploaded = [&] { return gpu.CaptureUploadSubmissionDiagnostics().stagingCopyBytes; };
    const auto countAs = [&] {
        return std::ranges::count_if(
            harness.device.CaptureResourceLeakReport().committedResources,
            [](const auto& r) { return r.handleKind == "AccelerationStructure"; });
    };
    const auto before = uploaded();
    auto created = RayBakeGpuScene::CreateHardware(gpu, *harness.runtime, metadata, instances, 0);
    ASSERT_TRUE(created.IsOk()) << created.GetError().Message();
    auto ray = std::move(created).Unwrap();
    EXPECT_EQ(uploaded() - before, sizeof(metadata) + sizeof(std::uint32_t));
    EXPECT_EQ(countAs(), 1); // TLAS only
    EXPECT_EQ(ray->HardwareBuildStats().uniqueBlas, 4U);
    EXPECT_EQ(ray->HardwareBuildStats().instances, 5U);
    frame_graph::Builder graph;
    auto early = ray->AppendHardwareBuild(graph);
    ASSERT_TRUE(early.IsErr());
    EXPECT_EQ(early.GetError().Code(), ErrorCode::InvalidState);
    const auto firstStep = ray->PrepareHardwareStep(1);
    ASSERT_TRUE(firstStep.IsOk()) << firstStep.GetError().Message();
    EXPECT_FALSE(firstStep.Unwrap());
    EXPECT_EQ(countAs(), 2);
    const auto afterFirst = uploaded();
    EXPECT_GT(afterFirst, before + sizeof(metadata) + sizeof(std::uint32_t));

    // The first partition shares the resident mesh and spends no upload budget;
    // the next mesh exceeds the one-byte test budget and yields before the last BLAS.
    const auto secondStep = ray->PrepareHardwareStep(8, 1);
    ASSERT_TRUE(secondStep.IsOk()) << secondStep.GetError().Message();
    EXPECT_FALSE(secondStep.Unwrap());
    EXPECT_GT(uploaded(), afterFirst);
    EXPECT_EQ(countAs(), 4);
    ASSERT_TRUE(ray->Shutdown().IsOk());
    gpu.CollectRetired();
    EXPECT_EQ(countAs(), 0);
    EXPECT_TRUE(
        std::ranges::none_of(harness.device.CaptureResourceLeakReport().committedResources,
                             [](const auto& r) { return r.debugName.starts_with("ray_bake_"); }));

    auto retry = RayBakeGpuScene::CreateHardware(gpu, *harness.runtime, metadata, instances, 0);
    ASSERT_TRUE(retry.IsOk()) << retry.GetError().Message();
    ray = std::move(retry).Unwrap();
    const auto completed = ray->PrepareHardwareStep();
    ASSERT_TRUE(completed.IsOk()) << completed.GetError().Message();
    EXPECT_TRUE(completed.Unwrap());
    EXPECT_TRUE(ray->IsHardwarePrepared());
    EXPECT_EQ(countAs(), 5);
    ASSERT_TRUE(ray->Shutdown().IsOk());
    harness.Shutdown();
}

static_assert(std::is_same_v<
              decltype(std::declval<const duct::render_runtime::Instance&>().GetFrameDiagnostics()),
              duct::render_runtime::FrameDiagnostics>);

class MismatchedProvider final : public duct::render_runtime::PipelineProvider {
  public:
    [[nodiscard]] auto PipelineId() const noexcept -> duct::render::PipelineId override {
        return duct::render::PipelineId{"duct.mismatch"};
    }

    [[nodiscard]] auto Descriptor() const noexcept
        -> const duct::render::RegistryDescriptor& override {
        return descriptor_;
    }

    [[nodiscard]] auto Create(const duct::render_runtime::PipelineCreateRequest&) const
        -> duct::Result<duct::render_runtime::PipelineCreation> override {
        return duct::Result<duct::render_runtime::PipelineCreation>::Err(
            duct::ErrorCode::InvalidData, "mismatched provider should not create",
            duct::ErrorSubsystem::Rendering);
    }

  private:
    duct::render::RegistryDescriptor descriptor_{
        .entryId = duct::render::RegistryEntryId{"duct.other"},
        .extensionDomain = "render.pipeline",
        .declaringModuleId = "duct_test_render_runtime",
        .declaringPluginId = "duct.test",
    };
};

class CountingProvider final : public duct::render_runtime::PipelineProvider {
  public:
    explicit CountingProvider(bool& destroyed) noexcept : destroyed_(&destroyed) {}
    ~CountingProvider() override { *destroyed_ = true; }

    [[nodiscard]] static auto Id() -> duct::render::PipelineId {
        return duct::render::PipelineId{"duct.counting"};
    }

    [[nodiscard]] auto PipelineId() const noexcept -> duct::render::PipelineId override {
        return Id();
    }

    [[nodiscard]] auto Descriptor() const noexcept
        -> const duct::render::RegistryDescriptor& override {
        return descriptor_;
    }

    [[nodiscard]] auto Create(const duct::render_runtime::PipelineCreateRequest&) const
        -> duct::Result<duct::render_runtime::PipelineCreation> override {
        return duct::Result<duct::render_runtime::PipelineCreation>::Err(
            duct::ErrorCode::InvalidData, "counting provider should not create",
            duct::ErrorSubsystem::Rendering);
    }

  private:
    bool* destroyed_ = nullptr;
    duct::render::RegistryDescriptor descriptor_{
        .entryId = duct::render::RegistryEntryId{"duct.counting"},
        .extensionDomain = "render.pipeline",
        .declaringModuleId = "duct_test_render_runtime",
        .declaringPluginId = "duct.test",
    };
};

class RecordingProvider final : public duct::render_runtime::PipelineProvider {
  public:
    struct PipelineState {
        const duct::scene_renderer::RenderSceneSource* sceneSource = nullptr;
        bool failExtract = false;
        bool failBuild = false;
        bool failEnd = false;
        int endCount = 0;
        int beginCount = 0;
        int extractCount = 0;
        int buildCount = 0;
        duct::render::FrameSerial extractedSerial{};
        duct::render::OutputId extractedOutputId{};
        duct::render::Extent2D extractedExtent{};
        std::optional<duct::render::ColorGraphBinding> publishedDisplay;
    };

    [[nodiscard]] static auto Id() -> duct::render::PipelineId {
        return duct::render::PipelineId{"duct.recording"};
    }

    [[nodiscard]] auto PipelineId() const noexcept -> duct::render::PipelineId override {
        return Id();
    }

    [[nodiscard]] auto Descriptor() const noexcept
        -> const duct::render::RegistryDescriptor& override {
        return descriptor_;
    }

    [[nodiscard]] auto Create(const duct::render_runtime::PipelineCreateRequest& request) const
        -> duct::Result<duct::render_runtime::PipelineCreation> override {
        ++createCount;
        seenCapabilities = request.capabilities;
        borrowedSource = &request.sceneSource;
        if (failCreate) {
            return duct::Result<duct::render_runtime::PipelineCreation>::Err(
                duct::ErrorCode::InvalidData, "recording provider create failed",
                duct::ErrorSubsystem::Rendering);
        }

        auto state = std::make_shared<PipelineState>();
        state->sceneSource = &request.sceneSource;
        state->failExtract = failExtract;
        state->failBuild = failBuild;
        lastState = state;
        return duct::Result<duct::render_runtime::PipelineCreation>::Ok(
            duct::render_runtime::PipelineCreation{
                .instance = std::make_unique<RecordingPipelineInstance>(state),
                .controls = std::make_unique<RecordingPipelineControls>(state),
            });
    }

    bool failCreate = true;
    bool failExtract = false;
    bool failBuild = false;
    mutable int createCount = 0;
    mutable duct::render::CapabilityReport seenCapabilities{};
    mutable const duct::scene_renderer::RenderSceneSource* borrowedSource = nullptr;
    mutable std::shared_ptr<PipelineState> lastState;

  private:
    class RecordingPipelineInstance final : public duct::render::PipelineInstance {
      public:
        explicit RecordingPipelineInstance(std::shared_ptr<PipelineState> state) noexcept
            : state_(std::move(state)) {}

        [[nodiscard]] auto BeginFrame(const duct::render::FrameBeginContext&)
            -> duct::Result<void> override {
            ++state_->beginCount;
            return duct::Result<void>::Ok();
        }

        [[nodiscard]] auto Extract(const duct::render::ExtractContext& context)
            -> duct::Result<void> override {
            ++state_->extractCount;
            if (state_->sceneSource == nullptr) {
                return duct::Result<void>::Err(duct::ErrorCode::NotInitialized,
                                               "recording pipeline has no scene source",
                                               duct::ErrorSubsystem::Rendering);
            }
            auto frame = state_->sceneSource->ReadFrame(context.snapshot.serial,
                                                        duct::render::OutputId{"test.swapchain"});
            if (frame.IsErr()) {
                return duct::Result<void>::Err(std::move(frame).TakeError());
            }
            const auto& published = frame.Unwrap().get();
            state_->extractedSerial = published.serial;
            state_->extractedOutputId = published.view.outputId;
            state_->extractedExtent = published.view.extent;
            if (state_->failExtract) {
                return duct::Result<void>::Err(duct::ErrorCode::InvalidData,
                                               "recording pipeline extract failed",
                                               duct::ErrorSubsystem::Rendering);
            }
            return duct::Result<void>::Ok();
        }

        [[nodiscard]] auto BuildGraph(const duct::render::GraphBuildContext& context)
            -> duct::Result<void> override {
            ++state_->buildCount;
            if (state_->failBuild) {
                return duct::Result<void>::Err(duct::ErrorCode::InvalidData,
                                               "recording pipeline build failed",
                                               duct::ErrorSubsystem::Rendering);
            }
            state_->publishedDisplay = duct::render::ColorGraphBinding{
                .texture =
                    {
                        .identity = {.frameSerial = context.snapshot.serial,
                                     .outputId = state_->extractedOutputId},
                        .resource = 1,
                        .extent = state_->extractedExtent,
                        .format = duct::rhi::Format::B8G8R8A8_UNorm,
                        .sampleCount = 1,
                    },
                .colorDomain = duct::render::ColorDomain::DisplaySwapchainSrgb,
            };
            return duct::Result<void>::Ok();
        }

        [[nodiscard]] auto EndFrame(const duct::render::FrameEndContext&)
            -> duct::Result<void> override {
            ++state_->endCount;
            state_->publishedDisplay.reset();
            if (state_->failEnd) {
                return duct::Result<void>::Err(
                    duct::Error(duct::ErrorCode::BackendFailure, "frame retirement failed",
                                duct::ErrorSubsystem::Rendering)
                        .WithRelated(duct::Error(duct::ErrorCode::InvalidState, "release failed",
                                                 duct::ErrorSubsystem::Rendering)));
            }
            return duct::Result<void>::Ok();
        }

      private:
        std::shared_ptr<PipelineState> state_;
    };

    class RecordingPipelineControls final : public duct::render_runtime::PipelineControls {
      public:
        explicit RecordingPipelineControls(std::shared_ptr<PipelineState> state) noexcept
            : state_(std::move(state)) {}

        void SetFrameResourceContext(
            std::optional<duct::rhi::FrameResourceContext> context) noexcept override {
            (void)context;
        }

        void OnFramebufferResized(std::uint32_t, std::uint32_t) override {}

        void Shutdown() override { InvalidateFrameInputs(); }

        void InvalidateFrameInputs() noexcept override { state_->publishedDisplay.reset(); }

        [[nodiscard]] auto GetPersistentOutput(const duct::render::OutputId&) const noexcept
            -> std::optional<duct::render::OutputTexture> override {
            return std::nullopt;
        }

        [[nodiscard]] auto GetPublishedSceneColor(const duct::render::OutputId&) const noexcept
            -> std::optional<duct::render::ColorGraphBinding> override {
            return std::nullopt;
        }

        [[nodiscard]] auto GetPublishedSceneDepth(const duct::render::OutputId&) const noexcept
            -> std::optional<duct::render::DepthGraphBinding> override {
            return std::nullopt;
        }

        [[nodiscard]] auto GetPublishedDisplayColor(const duct::render::OutputId&) const noexcept
            -> std::optional<duct::render::ColorGraphBinding> override {
            return state_->publishedDisplay;
        }

        [[nodiscard]] auto GetMaterialStreamingMetrics() const noexcept
            -> duct::render::MaterialStreamingMetrics override {
            return {};
        }

        [[nodiscard]] auto GetFrameDiagnostics() const noexcept
            -> duct::render_runtime::FrameDiagnostics override {
            return {};
        }

        [[nodiscard]] auto GetOutputContent(const duct::render::OutputId&) const
            -> std::optional<duct::render::OutputContent> override {
            return std::nullopt;
        }

        [[nodiscard]] auto SetFrameSettings(duct::render_runtime::PipelineFrameSettings)
            -> duct::Result<void> override {
            return duct::Result<void>::Ok();
        }

        [[nodiscard]] auto ConfigureOverlayPasses(duct::render::OverlaySetDesc)
            -> duct::Result<void> override {
            return duct::Result<void>::Ok();
        }

        auto ClearOverlayPasses() -> duct::Result<void> override {
            return duct::Result<void>::Ok();
        }

        [[nodiscard]] auto BindFrameLifecycle(duct::render::FrameLifecycle&)
            -> duct::Result<void> override {
            return duct::Result<void>::Ok();
        }

        [[nodiscard]] auto PhysicalizeFrameGraph(duct::frame_graph::Graph&,
                                                 duct::rhi::FrameResourceContext,
                                                 duct::rhi::GpuRetirementToken)
            -> duct::Result<duct::frame_graph::Physicalization> override {
            return duct::Result<duct::frame_graph::Physicalization>::Ok({});
        }

        [[nodiscard]] auto SubmitPhysicalizedFrame(duct::rhi::FrameResourceContext,
                                                   duct::rhi::GpuRetirementToken)
            -> duct::Result<void> override {
            return duct::Result<void>::Ok();
        }

        [[nodiscard]] auto AbortPhysicalizedFrame(duct::rhi::FrameResourceContext,
                                                  duct::rhi::GpuRetirementToken)
            -> duct::Result<void> override {
            return duct::Result<void>::Ok();
        }

      private:
        std::shared_ptr<PipelineState> state_;
    };

    duct::render::RegistryDescriptor descriptor_{
        .entryId = duct::render::RegistryEntryId{"duct.recording"},
        .extensionDomain = "render.pipeline",
        .declaringModuleId = "duct_test_render_runtime",
        .declaringPluginId = "duct.test",
    };
};

TEST(RenderRuntimePipelineRegistry, RejectsNullProvider) {
    duct::render_runtime::PipelineRegistry registry;

    auto result = registry.Register(nullptr);

    EXPECT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError().Code(), duct::ErrorCode::InvalidData);
}

TEST(RenderRuntimePipelineRegistry, RejectsProviderDescriptorEntryIdMismatch) {
    duct::render_runtime::PipelineRegistry registry;

    auto result = registry.Register(std::make_unique<MismatchedProvider>());

    EXPECT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError().Code(), duct::ErrorCode::InvalidData);
}

TEST(RenderRuntimePipelineRegistry, OwnsRegisteredProviderLifetime) {
    bool destroyed = false;
    const duct::render_runtime::PipelineProvider* rawProvider = nullptr;
    {
        duct::render_runtime::PipelineRegistry registry;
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
    device.EnableIndexedMaterials();
    device.SetPrimaryPresentationTarget(1280, 720, duct::rhi::Format::B8G8R8A8_UNorm);
    duct::io::VFS vfs;
    duct::resource::Registry resources(vfs);
    duct::resource::AssetRegistry assets;
    duct::ecs::World world;
    duct::scene::World sceneWorld(world);
    duct::scene::ComputeWorldTransforms transforms(world);
    duct::camera::CameraSystem cameraSystem(world);
    duct::jobs::JobSystem jobs;
    ASSERT_TRUE(jobs.Initialize(duct::jobs::JobSystemDesc{}).IsOk());
    auto runtimeResult =
        duct::gpu_runtime::Runtime::Create(duct::gpu_runtime::CreateDesc{.device = &device});
    ASSERT_TRUE(runtimeResult.IsOk()) << runtimeResult.GetError().Message();
    auto gpuRuntime = std::move(runtimeResult).Unwrap();
    auto shaderLibrary = duct::shader::Library::LoadFromPackageRoot(DUCT_SHADER_PACKAGE_ROOT);
    ASSERT_TRUE(shaderLibrary.IsOk()) << std::string(shaderLibrary.GetError().Message());
    auto library = std::move(shaderLibrary).Unwrap();
    auto pipelines = CreateForwardPipelineRegistration();
    ASSERT_TRUE(pipelines.IsOk()) << std::string(pipelines.GetError().Message());
    auto pipelineRegistration = std::move(pipelines).Unwrap();

    duct::render_runtime::CreateDesc desc{.shaderLibrary = library};
    SelectForwardPipeline(desc, pipelineRegistration);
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

    auto instance = duct::render_runtime::Instance::Create(std::move(desc));

    ASSERT_TRUE(instance.IsOk()) << std::string(instance.GetError().Message());
    auto runtime = std::move(instance).Unwrap();
    EXPECT_EQ(runtime->PipelineId(), duct::render_pipeline_forward::kRenderPipelineId);
    EXPECT_EQ(world.GetEntityCount(), 0U);

    runtime->Shutdown();
    EXPECT_TRUE(jobs.Shutdown().IsOk());
}

TEST(RenderRuntimeInstance, RejectsMissingRhiDevice) {
    auto shaderLibrary = duct::shader::Library::LoadFromPackageRoot(DUCT_SHADER_PACKAGE_ROOT);
    ASSERT_TRUE(shaderLibrary.IsOk()) << std::string(shaderLibrary.GetError().Message());
    auto library = std::move(shaderLibrary).Unwrap();
    auto pipelines = CreateForwardPipelineRegistration();
    ASSERT_TRUE(pipelines.IsOk()) << std::string(pipelines.GetError().Message());
    auto pipelineRegistration = std::move(pipelines).Unwrap();
    duct::render_runtime::CreateDesc desc{.shaderLibrary = library};
    SelectForwardPipeline(desc, pipelineRegistration);
    desc.options.output = duct::render_runtime::ViewportOutput::ViewportTexture;
    desc.options.environmentPolicy = duct::render_runtime::EnvironmentPolicy::AllowNoEnvironment;

    auto instance = duct::render_runtime::Instance::Create(std::move(desc));

    EXPECT_TRUE(instance.IsErr());
    EXPECT_EQ(instance.GetError().Code(), duct::ErrorCode::InvalidData);
}

TEST(RenderRuntimeInstance, DefaultViewShadingIsLit) {
    EXPECT_TRUE(std::holds_alternative<duct::render_runtime::ViewLitShading>(
        duct::render_runtime::ViewRequest{}.shading));
}

TEST(RenderRuntimeInstance, SetupValidationFailureDoesNotCreatePipelineAndReportIsForwarded) {
    auto available = std::vector<duct::render::Capability>{
        duct::render::Capability::SwapchainOutput,
        duct::render::Capability::FrameGraphBuild,
    };
    duct::render::SetupDesc invalid;
    invalid.pipelineId = duct::render_pipeline_forward::kRenderPipelineId;
    invalid.outputSet = MakeOutputSet();
    invalid.capabilityRequest.required = {duct::render::Capability::XRViewArrayOutput};
    invalid.framesInFlight = {.maxFramesInFlight = 2, .cpuSubmitLead = 1};
    auto failedValidation = duct::render::ValidateSetupDesc(invalid, available);
    ASSERT_TRUE(failedValidation.IsErr());

    duct::render_runtime::PipelineRegistry registry;
    auto provider = std::make_unique<RecordingProvider>();
    auto* recording = provider.get();
    ASSERT_TRUE(registry.Register(std::move(provider)).IsOk());
    EXPECT_EQ(recording->createCount, 0);

    duct::render::SetupDesc valid;
    valid.pipelineId = duct::render_pipeline_forward::kRenderPipelineId;
    valid.outputSet = MakeOutputSet();
    valid.capabilityRequest.required = {duct::render::Capability::SwapchainOutput,
                                        duct::render::Capability::FrameGraphBuild};
    valid.framesInFlight = {.maxFramesInFlight = 2, .cpuSubmitLead = 1};
    auto report = duct::render::ValidateSetupDesc(valid, available);
    ASSERT_TRUE(report.IsOk()) << report.GetError().Message();

    SceneRuntimeHarness harness;
    harness.device.SetPrimaryPresentationTarget(1280, 720, duct::rhi::Format::B8G8R8A8_UNorm);
    ASSERT_TRUE(harness.jobs.Initialize(duct::jobs::JobSystemDesc{}).IsOk());
    auto gpu = duct::gpu_runtime::Runtime::Create(
        duct::gpu_runtime::CreateDesc{.device = &harness.device});
    ASSERT_TRUE(gpu.IsOk()) << gpu.GetError().Message();
    harness.gpuRuntime = std::move(gpu).Unwrap();
    auto shaderLibrary = duct::shader::Library::LoadFromPackageRoot(DUCT_SHADER_PACKAGE_ROOT);
    ASSERT_TRUE(shaderLibrary.IsOk()) << std::string(shaderLibrary.GetError().Message());
    harness.library = std::move(shaderLibrary).Unwrap();
    duct::render_runtime::CreateDesc desc{.shaderLibrary = *harness.library};
    desc.pipelineId = RecordingProvider::Id();
    desc.pipelineRegistry = &registry;
    desc.capabilities = report.Unwrap().capabilities;
    desc.context.rhiDevice = &harness.device;
    desc.context.primaryPresentationTarget = harness.device.PrimaryPresentationTarget();
    desc.context.gpuRuntime = &*harness.gpuRuntime;
    desc.context.vfs = &harness.vfs;
    desc.context.assetRegistry = &harness.assets;
    desc.context.resourceRegistry = &harness.resources;
    desc.context.world = &harness.world;
    desc.context.sceneWorld = &harness.sceneWorld;
    desc.context.computeWorldTransforms = &harness.transforms;
    desc.context.cameraSystem = &harness.cameraSystem;
    desc.context.jobSystem = &harness.jobs;
    auto created = duct::render_runtime::Instance::Create(std::move(desc));
    ASSERT_TRUE(created.IsErr());
    EXPECT_EQ(recording->createCount, 1);
    EXPECT_TRUE(recording->seenCapabilities.Supports(duct::render::Capability::SwapchainOutput));
    EXPECT_TRUE(recording->seenCapabilities.Supports(duct::render::Capability::FrameGraphBuild));
    EXPECT_TRUE(harness.jobs.Shutdown().IsOk());
}

TEST(RenderRuntimeInstance, RecordingProviderCreateForwardsCapabilityReportAndBorrowsSource) {
    auto available = std::vector<duct::render::Capability>{
        duct::render::Capability::SwapchainOutput,
        duct::render::Capability::FrameGraphBuild,
    };
    duct::render::SetupDesc valid;
    valid.pipelineId = RecordingProvider::Id();
    valid.outputSet = MakeOutputSet();
    valid.capabilityRequest.required = {duct::render::Capability::SwapchainOutput,
                                        duct::render::Capability::FrameGraphBuild};
    valid.framesInFlight = {.maxFramesInFlight = 2, .cpuSubmitLead = 1};
    auto report = duct::render::ValidateSetupDesc(valid, available);
    ASSERT_TRUE(report.IsOk()) << report.GetError().Message();
    const auto capabilities = report.Unwrap().capabilities;
    ASSERT_FALSE(capabilities.enabled.empty());

    duct::render_runtime::PipelineRegistry registry;
    auto provider = std::make_unique<RecordingProvider>();
    auto* recording = provider.get();
    recording->failCreate = false;
    ASSERT_TRUE(registry.Register(std::move(provider)).IsOk());

    SceneRuntimeHarness harness;
    ASSERT_TRUE(
        harness.CreateRuntimeFromRegistry(registry, RecordingProvider::Id(), false, capabilities));
    EXPECT_EQ(recording->createCount, 1);
    EXPECT_EQ(recording->seenCapabilities.enabled.size(), capabilities.enabled.size());
    EXPECT_TRUE(recording->seenCapabilities.Supports(duct::render::Capability::SwapchainOutput));
    EXPECT_TRUE(recording->seenCapabilities.Supports(duct::render::Capability::FrameGraphBuild));
    ASSERT_NE(recording->borrowedSource, nullptr);
    EXPECT_TRUE(
        recording->borrowedSource
            ->ReadFrame(duct::render::FrameSerial{1}, duct::render::OutputId{"test.swapchain"})
            .IsErr());

    auto begun = harness.BeginSceneFrame();
    ASSERT_TRUE(begun.IsOk()) << begun.GetError().Message();
    auto [token, snapshot] = std::move(begun).Unwrap();
    ASSERT_TRUE(harness.runtime->BeginFrame(snapshot, token).IsOk());
    duct::render::FrameContext frameContext;
    ASSERT_TRUE(harness.runtime->Extract(snapshot, frameContext, {MakeEcsViewRequest()}).IsOk());
    auto published = recording->borrowedSource->ReadFrame(snapshot.serial,
                                                          duct::render::OutputId{"test.swapchain"});
    ASSERT_TRUE(published.IsOk()) << published.GetError().Message();
    EXPECT_EQ(published.Unwrap().get().view.outputId.value, "test.swapchain");
    ASSERT_TRUE(harness.runtime->EndFrame(snapshot.serial, false).IsOk());
    ASSERT_TRUE(
        harness.lifecycle->Abort(token, duct::render::FrameAbortReason::ValidationFailed).IsOk());
    ASSERT_TRUE(harness.lifecycle->RetireFrame(snapshot.serial).IsOk());
    harness.Shutdown();
}

TEST(RenderRuntimeInstance, RecordingProviderExtractBeforeBeginDoesNotMutateWorld) {
    duct::render_runtime::PipelineRegistry registry;
    auto provider = std::make_unique<RecordingProvider>();
    provider->failCreate = false;
    ASSERT_TRUE(registry.Register(std::move(provider)).IsOk());

    SceneRuntimeHarness harness;
    ASSERT_TRUE(harness.CreateRuntimeFromRegistry(registry, RecordingProvider::Id(), false));
    auto entity = harness.sceneWorld.CreateEntity();
    ASSERT_TRUE(entity.IsOk()) << entity.GetError().Message();
    harness.world.GetComponent<duct::scene::Transform>(entity.Unwrap()).Unwrap().get().position =
        duct::math::float3{4.0F, 0.0F, 0.0F};
    const auto before = harness.world.GetComponent<duct::scene::LocalToWorld>(entity.Unwrap())
                            .Unwrap()
                            .get()
                            .matrix;
    const auto entityCount = harness.world.GetEntityCount();

    duct::render::FrameContext frameContext;
    auto snapshotResult = duct::render::CreateFrameSnapshot(
        duct::render::FrameKind::Scene, duct::render::FrameSerial{1}, MakeOutputSet(), 0.0, 0.0);
    ASSERT_TRUE(snapshotResult.IsOk()) << snapshotResult.GetError().Message();
    auto extract =
        harness.runtime->Extract(snapshotResult.Unwrap(), frameContext, {MakeEcsViewRequest()});
    ASSERT_TRUE(extract.IsErr());
    EXPECT_EQ(extract.GetError().Code(), duct::ErrorCode::InvalidState);
    EXPECT_EQ(harness.runtime->InputState(), duct::render_runtime::FrameInputState::NoActiveInputs);
    EXPECT_EQ(harness.world.GetEntityCount(), entityCount);
    EXPECT_TRUE(duct::math::NearlyEqual(
        harness.world.GetComponent<duct::scene::LocalToWorld>(entity.Unwrap())
            .Unwrap()
            .get()
            .matrix,
        before));
    EXPECT_TRUE(harness.runtime
                    ->ReadPublishedFrame(duct::render::FrameSerial{1},
                                         duct::render::OutputId{"test.swapchain"})
                    .IsErr());
    harness.Shutdown();
}

TEST(RenderRuntimeInstance, RecordingProviderBuildBeforePreparedFails) {
    duct::render_runtime::PipelineRegistry registry;
    auto provider = std::make_unique<RecordingProvider>();
    auto* recording = provider.get();
    provider->failCreate = false;
    ASSERT_TRUE(registry.Register(std::move(provider)).IsOk());

    SceneRuntimeHarness harness;
    ASSERT_TRUE(harness.CreateRuntimeFromRegistry(registry, RecordingProvider::Id(), false));
    auto begun = harness.BeginSceneFrame();
    ASSERT_TRUE(begun.IsOk()) << begun.GetError().Message();
    auto [token, snapshot] = std::move(begun).Unwrap();
    ASSERT_TRUE(harness.runtime->BeginFrame(snapshot, token).IsOk());

    duct::frame_graph::Graph graph;
    duct::render::FrameContext frameContext;
    auto built = harness.runtime->BuildFrameGraph(
        snapshot, frameContext, duct::render_runtime::FrameGraphContext{.frameGraph = graph});
    ASSERT_TRUE(built.IsErr());
    EXPECT_EQ(built.GetError().Code(), duct::ErrorCode::InvalidState);
    EXPECT_EQ(harness.runtime->InputState(), duct::render_runtime::FrameInputState::AwaitingInputs);
    ASSERT_NE(recording->lastState, nullptr);
    EXPECT_EQ(recording->lastState->buildCount, 0);
    ASSERT_TRUE(harness.runtime->EndFrame(snapshot.serial, false).IsOk());
    ASSERT_TRUE(
        harness.lifecycle->Abort(token, duct::render::FrameAbortReason::ValidationFailed).IsOk());
    ASSERT_TRUE(harness.lifecycle->RetireFrame(snapshot.serial).IsOk());
    harness.Shutdown();
}

TEST(RenderRuntimeInstance, RecordingProviderBeginExtractBuildPublishesOutputIdentity) {
    duct::render_runtime::PipelineRegistry registry;
    auto provider = std::make_unique<RecordingProvider>();
    auto* recording = provider.get();
    provider->failCreate = false;
    ASSERT_TRUE(registry.Register(std::move(provider)).IsOk());

    SceneRuntimeHarness harness;
    ASSERT_TRUE(harness.CreateRuntimeFromRegistry(registry, RecordingProvider::Id(), false));
    auto begun = harness.BeginSceneFrame();
    ASSERT_TRUE(begun.IsOk()) << begun.GetError().Message();
    auto [token, snapshot] = std::move(begun).Unwrap();
    ASSERT_TRUE(harness.runtime->BeginFrame(snapshot, token).IsOk());
    duct::render::FrameContext frameContext;
    auto request = MakeEcsViewRequest();
    ASSERT_TRUE(harness.runtime->Extract(snapshot, frameContext, {request}).IsOk());
    EXPECT_EQ(harness.runtime->InputState(), duct::render_runtime::FrameInputState::Prepared);

    duct::frame_graph::Graph graph;
    ASSERT_TRUE(harness.runtime
                    ->BuildFrameGraph(snapshot, frameContext,
                                      duct::render_runtime::FrameGraphContext{.frameGraph = graph})
                    .IsOk());
    auto display =
        harness.runtime->GetPublishedDisplayColor(duct::render::OutputId{"test.swapchain"});
    ASSERT_TRUE(display.has_value());
    EXPECT_EQ(display->texture.identity.frameSerial.value, snapshot.serial.value);
    EXPECT_EQ(display->texture.identity.outputId.value, request.outputId.value);
    ASSERT_NE(recording->lastState, nullptr);
    EXPECT_EQ(recording->lastState->beginCount, 1);
    EXPECT_EQ(recording->lastState->extractCount, 1);
    EXPECT_EQ(recording->lastState->buildCount, 1);
    ASSERT_TRUE(harness.runtime->EndFrame(snapshot.serial, false).IsOk());
    ASSERT_TRUE(
        harness.lifecycle->Abort(token, duct::render::FrameAbortReason::ValidationFailed).IsOk());
    ASSERT_TRUE(harness.lifecycle->RetireFrame(snapshot.serial).IsOk());
    harness.Shutdown();
}

TEST(RenderRuntimeInstance, RecordingProviderExtractErrorPropagatesWithoutPreparedFrame) {
    duct::render_runtime::PipelineRegistry registry;
    auto provider = std::make_unique<RecordingProvider>();
    provider->failCreate = false;
    provider->failExtract = true;
    ASSERT_TRUE(registry.Register(std::move(provider)).IsOk());

    SceneRuntimeHarness harness;
    ASSERT_TRUE(harness.CreateRuntimeFromRegistry(registry, RecordingProvider::Id(), false));
    auto begun = harness.BeginSceneFrame();
    ASSERT_TRUE(begun.IsOk()) << begun.GetError().Message();
    auto [token, snapshot] = std::move(begun).Unwrap();
    ASSERT_TRUE(harness.runtime->BeginFrame(snapshot, token).IsOk());
    duct::render::FrameContext frameContext;
    auto extract = harness.runtime->Extract(snapshot, frameContext, {MakeEcsViewRequest()});
    ASSERT_TRUE(extract.IsErr());
    EXPECT_NE(std::string(extract.GetError().Message()).find("recording pipeline extract failed"),
              std::string::npos);
    EXPECT_EQ(harness.runtime->InputState(), duct::render_runtime::FrameInputState::Failed);
    EXPECT_TRUE(harness.runtime
                    ->ReadPublishedFrame(snapshot.serial, duct::render::OutputId{"test.swapchain"})
                    .IsErr());
    EXPECT_FALSE(harness.runtime->GetPublishedDisplayColor(duct::render::OutputId{"test.swapchain"})
                     .has_value());
    ASSERT_TRUE(harness.runtime->EndFrame(snapshot.serial, false).IsOk());
    ASSERT_TRUE(
        harness.lifecycle->Abort(token, duct::render::FrameAbortReason::ValidationFailed).IsOk());
    ASSERT_TRUE(harness.lifecycle->RetireFrame(snapshot.serial).IsOk());
    harness.Shutdown();
}

TEST(RenderRuntimeInstance, RecordingProviderBuildErrorPropagatesAndClearsInputs) {
    duct::render_runtime::PipelineRegistry registry;
    auto provider = std::make_unique<RecordingProvider>();
    provider->failCreate = false;
    provider->failBuild = true;
    ASSERT_TRUE(registry.Register(std::move(provider)).IsOk());

    SceneRuntimeHarness harness;
    ASSERT_TRUE(harness.CreateRuntimeFromRegistry(registry, RecordingProvider::Id(), false));
    auto begun = harness.BeginSceneFrame();
    ASSERT_TRUE(begun.IsOk()) << begun.GetError().Message();
    auto [token, snapshot] = std::move(begun).Unwrap();
    ASSERT_TRUE(harness.runtime->BeginFrame(snapshot, token).IsOk());
    duct::render::FrameContext frameContext;
    ASSERT_TRUE(harness.runtime->Extract(snapshot, frameContext, {MakeEcsViewRequest()}).IsOk());
    duct::frame_graph::Graph graph;
    auto built = harness.runtime->BuildFrameGraph(
        snapshot, frameContext, duct::render_runtime::FrameGraphContext{.frameGraph = graph});
    ASSERT_TRUE(built.IsErr());
    EXPECT_NE(std::string(built.GetError().Message()).find("recording pipeline build failed"),
              std::string::npos);
    EXPECT_EQ(harness.runtime->InputState(), duct::render_runtime::FrameInputState::NoActiveInputs);
    EXPECT_FALSE(harness.runtime->GetPublishedDisplayColor(duct::render::OutputId{"test.swapchain"})
                     .has_value());
    EXPECT_TRUE(harness.runtime->EndFrame({.value = snapshot.serial.value + 1}, false).IsErr());
    ASSERT_TRUE(harness.runtime->EndFrame(snapshot.serial, false).IsOk());
    EXPECT_TRUE(harness.runtime->EndFrame(snapshot.serial, false).IsErr());
    ASSERT_TRUE(
        harness.lifecycle->Abort(token, duct::render::FrameAbortReason::ValidationFailed).IsOk());
    ASSERT_TRUE(harness.lifecycle->RetireFrame(snapshot.serial).IsOk());
    harness.Shutdown();
}

TEST(RenderRuntimeInstance, PipelineCreateFailureDestroysSourceWithoutReturningInstance) {
    duct::tests::rendering::MockDevice device;
    device.SetPrimaryPresentationTarget(1280, 720, duct::rhi::Format::B8G8R8A8_UNorm);
    duct::io::VFS vfs;
    duct::resource::Registry resources(vfs);
    duct::resource::AssetRegistry assets;
    duct::ecs::World world;
    duct::scene::World sceneWorld(world);
    duct::scene::ComputeWorldTransforms transforms(world);
    duct::camera::CameraSystem cameraSystem(world);
    duct::jobs::JobSystem jobs;
    ASSERT_TRUE(jobs.Initialize(duct::jobs::JobSystemDesc{}).IsOk());
    auto runtimeResult =
        duct::gpu_runtime::Runtime::Create(duct::gpu_runtime::CreateDesc{.device = &device});
    ASSERT_TRUE(runtimeResult.IsOk()) << runtimeResult.GetError().Message();
    auto gpuRuntime = std::move(runtimeResult).Unwrap();
    auto shaderLibrary = duct::shader::Library::LoadFromPackageRoot(DUCT_SHADER_PACKAGE_ROOT);
    ASSERT_TRUE(shaderLibrary.IsOk()) << std::string(shaderLibrary.GetError().Message());
    auto library = std::move(shaderLibrary).Unwrap();

    duct::render_runtime::PipelineRegistry registry;
    auto provider = std::make_unique<RecordingProvider>();
    auto* recording = provider.get();
    ASSERT_TRUE(registry.Register(std::move(provider)).IsOk());

    duct::render_runtime::CreateDesc desc{.shaderLibrary = library};
    desc.pipelineId = RecordingProvider::Id();
    desc.pipelineRegistry = &registry;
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

    auto created = duct::render_runtime::Instance::Create(std::move(desc));
    ASSERT_TRUE(created.IsErr());
    EXPECT_EQ(recording->createCount, 1);
    EXPECT_TRUE(jobs.Shutdown().IsOk());
}

TEST(RenderRuntimeInstance, ShutdownClearsPublishedFrameAndRejectsExtract) {
    SceneRuntimeHarness harness;
    ASSERT_TRUE(harness.CreateRuntime(false));
    auto begun = harness.BeginSceneFrame();
    ASSERT_TRUE(begun.IsOk()) << begun.GetError().Message();
    auto [token, snapshot] = std::move(begun).Unwrap();
    ASSERT_TRUE(harness.runtime->BeginFrame(snapshot, token).IsOk());
    duct::render::FrameContext frameContext;
    ASSERT_TRUE(harness.runtime->Extract(snapshot, frameContext, {MakeEcsViewRequest()}).IsOk());
    ASSERT_TRUE(harness.runtime
                    ->ReadPublishedFrame(snapshot.serial, duct::render::OutputId{"test.swapchain"})
                    .IsOk());
    harness.runtime->Shutdown();
    EXPECT_TRUE(harness.runtime
                    ->ReadPublishedFrame(snapshot.serial, duct::render::OutputId{"test.swapchain"})
                    .IsErr());
    EXPECT_TRUE(harness.runtime->Extract(snapshot, frameContext, {MakeEcsViewRequest()}).IsErr());
    EXPECT_EQ(harness.runtime->InputState(), duct::render_runtime::FrameInputState::NoActiveInputs);
    harness.Shutdown();
}

TEST(RenderRuntimeInstance, CleanupErrorClosesTransactionOnceAndRetainsRelatedFailure) {
    duct::render_runtime::PipelineRegistry registry;
    auto provider = std::make_unique<RecordingProvider>();
    provider->failCreate = false;
    auto* recording = provider.get();
    ASSERT_TRUE(registry.Register(std::move(provider)).IsOk());

    SceneRuntimeHarness harness;
    ASSERT_TRUE(harness.CreateRuntimeFromRegistry(registry, RecordingProvider::Id(), false));
    auto begun = harness.BeginSceneFrame();
    ASSERT_TRUE(begun.IsOk()) << begun.GetError().Message();
    auto [token, snapshot] = std::move(begun).Unwrap();
    ASSERT_TRUE(harness.runtime->BeginFrame(snapshot, token).IsOk());
    duct::render::FrameContext frameContext;
    ASSERT_TRUE(harness.runtime->Extract(snapshot, frameContext, {MakeEcsViewRequest()}).IsOk());
    duct::frame_graph::Graph graph;
    recording->lastState->failEnd = true;
    auto ended = harness.runtime->EndFrame(snapshot.serial, false);
    ASSERT_TRUE(ended.IsErr());
    EXPECT_EQ(ended.GetError().Code(), duct::ErrorCode::BackendFailure);
    ASSERT_EQ(ended.GetError().RelatedErrors().size(), 1U);
    EXPECT_EQ(ended.GetError().RelatedErrors().front().Message(), "release failed");
    EXPECT_EQ(recording->lastState->endCount, 1);
    EXPECT_TRUE(harness.runtime
                    ->ReadPublishedFrame(snapshot.serial, duct::render::OutputId{"test.swapchain"})
                    .IsErr());
    EXPECT_TRUE(harness.runtime->EndFrame(snapshot.serial, false).IsErr());
    EXPECT_EQ(recording->lastState->endCount, 1);
    ASSERT_TRUE(
        harness.lifecycle->Abort(token, duct::render::FrameAbortReason::ValidationFailed).IsOk());
    ASSERT_TRUE(harness.lifecycle->RetireFrame(snapshot.serial).IsOk());
    harness.Shutdown();
}

} // namespace duct::tests::rendering::runtime_fixture
