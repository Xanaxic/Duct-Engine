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
#include "engine/rendering/render_runtime/irradiance_bake_gpu_volume.h"
#include "engine/rendering/render_runtime/reflection_bake_gpu_images.h"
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

namespace {

constexpr duct::render::OwnerThreadToken kTestRenderOwner{1};

static_assert(std::is_same_v<
              decltype(std::declval<const duct::render_runtime::Instance&>().GetFrameDiagnostics()),
              duct::render_runtime::FrameDiagnostics>);

[[nodiscard]] auto MakeOutputSet() -> duct::render::OutputSetDesc {
    duct::render::OutputSetDesc outputSet;
    outputSet.outputs.push_back(duct::render::OutputDesc{
        .outputId = duct::render::OutputId{"test.swapchain"},
        .surfaceId = duct::render::SurfaceId{"test.surface"},
        .kind = duct::render::OutputKind::Swapchain,
        .format = duct::rhi::Format::B8G8R8A8_UNorm,
        .extent = duct::render::Extent2D{.width = 1280, .height = 720},
        .extentPolicy = duct::render::ViewportExtentPolicy::SameFrameLayoutResolved,
    });
    return outputSet;
}

struct RuntimePipelineRegistration {
    duct::render_runtime::PipelineRegistry registry;
};

[[nodiscard]] auto CreateForwardPipelineRegistration()
    -> duct::Result<RuntimePipelineRegistration> {
    RuntimePipelineRegistration registration;
    auto forwardProvider = duct::render_pipeline_forward_runtime::CreateForwardRuntimeProvider();
    auto registerResult = registration.registry.Register(std::move(forwardProvider));
    if (registerResult.IsErr()) {
        return duct::PropagateError(std::move(registerResult).TakeError(),
                                    "forward runtime provider registration failed");
    }
    return duct::Result<RuntimePipelineRegistration>::Ok(std::move(registration));
}

void SelectForwardPipeline(duct::render_runtime::CreateDesc& desc,
                           const RuntimePipelineRegistration& registration) {
    desc.pipelineId = duct::render_pipeline_forward::kRenderPipelineId;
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
        duct::resource::Traits<duct::resource::TextureResource>::GetTypeHash());
    ASSERT_TRUE(registerBrdf.IsOk()) << registerBrdf.GetError().Message();

    auto registerEnvironment = assetRegistry.RegisterAsset(
        duct::scene_renderer::kDefaultEnvironmentAssetId,
        duct::scene_renderer::kDefaultEnvironmentVfsPath,
        duct::resource::Traits<duct::resource::EnvironmentResource>::GetTypeHash());
    ASSERT_TRUE(registerEnvironment.IsOk()) << registerEnvironment.GetError().Message();
}

void MountPreviewSampleAssets(duct::io::VFS& vfs, duct::resource::AssetRegistry& assetRegistry) {
    MountEnvironmentTestResources(vfs, assetRegistry);
    auto registerMesh = assetRegistry.RegisterAsset(
        duct::scene_renderer::kPreviewMeshAssetId, duct::scene_renderer::kPreviewMeshVfsPath,
        duct::resource::Traits<duct::resource::MeshResource>::GetTypeHash());
    ASSERT_TRUE(registerMesh.IsOk()) << registerMesh.GetError().Message();
    auto registerTexture = assetRegistry.RegisterAsset(
        duct::scene_renderer::kPreviewTextureAssetId, duct::scene_renderer::kPreviewTextureVfsPath,
        duct::resource::Traits<duct::resource::TextureResource>::GetTypeHash());
    ASSERT_TRUE(registerTexture.IsOk()) << registerTexture.GetError().Message();
    auto registerMaterial = assetRegistry.RegisterAsset(
        duct::scene_renderer::kPreviewMaterialAssetId,
        duct::scene_renderer::kPreviewMaterialVfsPath,
        duct::resource::Traits<duct::resource::MaterialResource>::GetTypeHash());
    ASSERT_TRUE(registerMaterial.IsOk()) << registerMaterial.GetError().Message();
}

[[nodiscard]] auto MakeActiveCameraView() -> duct::scene::CameraView {
    duct::scene::CameraView view;
    view.hasActiveCamera = true;
    view.viewMatrix = duct::math::float4x4::Identity();
    view.projectionMatrix = duct::math::float4x4::Identity();
    view.viewProjectionMatrix = duct::math::float4x4::Identity();
    return view;
}

[[nodiscard]] auto MakeEcsViewRequest(std::uint32_t width = 1280, std::uint32_t height = 720)
    -> duct::render_runtime::ViewRequest {
    return duct::render_runtime::ViewRequest{
        .outputId = duct::render::OutputId{"test.swapchain"},
        .frameKind = duct::render::FrameKind::Scene,
        .camera = duct::render_runtime::ViewEcsCamera{},
        .extent = duct::render::Extent2D{.width = width, .height = height},
        .clearColor = duct::rhi::ClearColor{0.0F, 0.0F, 0.0F, 1.0F},
        .environmentFallback = std::nullopt,
        .objectMask = {},
    };
}

[[nodiscard]] auto MakeExternalViewRequest(duct::scene::CameraView view = MakeActiveCameraView(),
                                           std::uint32_t width = 1280, std::uint32_t height = 720)
    -> duct::render_runtime::ViewRequest {
    auto request = MakeEcsViewRequest(width, height);
    request.camera = duct::render_runtime::ViewExternalCamera{.view = std::move(view)};
    return request;
}

[[nodiscard]] auto MakePreviewEnvironmentFallback() -> duct::render_runtime::EnvironmentOverride {
    return duct::render_runtime::EnvironmentOverride{
        .environmentAssetId = duct::scene_renderer::kDefaultEnvironmentAssetId,
        .drawSkybox = false,
    };
}

[[nodiscard]] auto MakePreviewClearColor() -> duct::rhi::ClearColor {
    return duct::rhi::ClearColor{0.045F, 0.048F, 0.052F, 1.0F};
}

[[nodiscard]] auto FindPassIndexByName(const duct::frame_graph::CompilePlan& plan,
                                       std::string_view name) -> std::uint32_t {
    for (const auto passIndex : plan.execution.passes) {
        if (passIndex < plan.passes.size() && plan.passes[passIndex].name == name) {
            return passIndex;
        }
    }
    return duct::frame_graph::kInvalidPassIndex;
}

[[nodiscard]] auto CountPassesByName(const duct::frame_graph::CompilePlan& plan,
                                     std::string_view name) -> std::size_t {
    std::size_t count = 0;
    for (const auto& pass : plan.passes) {
        if (pass.name == name) {
            ++count;
        }
    }
    return count;
}

class RecordingOverlayPass final : public duct::render::OverlayPass {
  public:
    explicit RecordingOverlayPass(std::string debugName = "test_overlay")
        : debugName_(std::move(debugName)) {}

    [[nodiscard]] auto Build(duct::render::OverlayFrameContext& context,
                             duct::render::OverlayPhase phase) -> duct::Result<void> override {
        ++callCount;
        if (phase == duct::render::OverlayPhase::ViewportColorAfterTonemap) {
            if (!context.displayColor.has_value() || !context.sceneDepth.has_value()) {
                return duct::Result<void>::Err(duct::ErrorCode::InvalidData,
                                               "RecordingOverlayPass missing display color",
                                               duct::ErrorSubsystem::Rendering);
            }
            seenSceneColor = context.sceneColor.has_value()
                                 ? context.sceneColor->texture.resource
                                 : duct::frame_graph::kInvalidResourceHandle;
            seenSceneDepth = context.sceneDepth->texture.resource;
            seenWidth = context.displayColor->texture.extent.width;
            seenHeight = context.displayColor->texture.extent.height;
            seenSceneColorFormat = context.sceneColor.has_value()
                                       ? context.sceneColor->texture.format
                                       : duct::rhi::Format::Undefined;
            seenSceneDepthFormat = context.sceneDepth->texture.format;

            auto& builder = context.frameGraph.GetBuilder();
            const std::string passName = debugName_ + "_post";
            auto pass =
                builder.BeginPass(passName, duct::frame_graph::PassType::Graphics,
                                  [](duct::frame_graph::ExecuteContext&) -> duct::Result<void> {
                                      return duct::Result<void>::Ok();
                                  });
            if (pass.IsErr()) {
                return pass;
            }
            auto depthRead = builder.Read(context.sceneDepth->texture.resource,
                                          duct::rhi::ResourceState::ShaderRead,
                                          duct::frame_graph::FrameAccessStage::FragmentShader,
                                          duct::frame_graph::FrameQueueIntent::Graphics);
            if (depthRead.IsErr()) {
                return depthRead;
            }
            return builder.SetColorAttachment(context.displayColor->texture.resource,
                                              duct::rhi::LoadOp::Load, duct::rhi::StoreOp::Store);
        }
        if (!context.sceneColor.has_value() || !context.sceneDepth.has_value()) {
            return duct::Result<void>::Err(duct::ErrorCode::InvalidData,
                                           "RecordingOverlayPass missing scene color",
                                           duct::ErrorSubsystem::Rendering);
        }
        seenSceneColor = context.sceneColor->texture.resource;
        seenSceneDepth = context.sceneDepth->texture.resource;
        seenWidth = context.sceneColor->texture.extent.width;
        seenHeight = context.sceneColor->texture.extent.height;
        seenSceneColorFormat = context.sceneColor->texture.format;
        seenSceneDepthFormat = context.sceneDepth->texture.format;

        auto& builder = context.frameGraph.GetBuilder();
        auto pass = builder.BeginPass(debugName_, duct::frame_graph::PassType::Graphics,
                                      [](duct::frame_graph::ExecuteContext&) -> duct::Result<void> {
                                          return duct::Result<void>::Ok();
                                      });
        if (pass.IsErr()) {
            return pass;
        }
        auto color = builder.SetColorAttachment(context.sceneColor->texture.resource,
                                                duct::rhi::LoadOp::Load, duct::rhi::StoreOp::Store);
        if (color.IsErr()) {
            return color;
        }
        return builder.SetDepthReadAttachment(context.sceneDepth->texture.resource,
                                              duct::rhi::LoadOp::Load, duct::rhi::StoreOp::None);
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

[[nodiscard]] auto MakeOverlaySet(std::shared_ptr<duct::render::OverlayPass> pass,
                                  std::string id = "duct.test.overlay")
    -> duct::render::OverlaySetDesc {
    return duct::render::OverlaySetDesc{
        .passes =
            {
                duct::render::OverlayPassDesc{
                    .id = std::move(id),
                    .phases = {duct::render::OverlayPhase::SceneColorBeforeTonemap},
                    .readsSceneDepth = true,
                    .writesSceneColor = true,
                    .pass = std::move(pass),
                },
            },
    };
}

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

TEST(RenderRuntimeInstance, RequireActiveEnvironmentRejectsMissingEnvironmentOnExtract) {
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

    auto lifecycle = duct::render::FrameLifecycle::Create(duct::render::FrameLifecycleDesc{
        .framesInFlight =
            duct::render::FramesInFlightConfig{.maxFramesInFlight = 2, .cpuSubmitLead = 1},
        .backPressurePolicy = duct::render::FrameBackPressurePolicy::RejectWhenUnsafe,
        .ownerThreadPolicy = duct::render::OwnerThreadAccessPolicy::SingleOwnerThread,
        .ownerToken = kTestRenderOwner,
    });
    ASSERT_TRUE(lifecycle.IsOk()) << std::string(lifecycle.GetError().Message());
    auto frameLifecycle = std::move(lifecycle).Unwrap();
    ASSERT_TRUE(runtime->BindFrameLifecycle(frameLifecycle).IsOk());
    auto outputSet = MakeOutputSet();
    const std::vector<duct::render_runtime::ViewShading> modes{
        duct::render_runtime::ViewLitShading{},
        duct::render_runtime::ViewWireframeShading{{0, 1, 0, 1}}};
    for (const auto& shading : modes) {
        SCOPED_TRACE(shading.index());
        auto token = frameLifecycle.BeginFrame(duct::render::FrameBeginDesc{
            .kind = duct::render::FrameKind::Scene,
            .ownerToken = kTestRenderOwner,
            .outputSet = outputSet,
        });
        ASSERT_TRUE(token.IsOk()) << std::string(token.GetError().Message());
        auto frameToken = std::move(token).Unwrap();
        auto serial = frameToken.GetFrameSerial();
        ASSERT_TRUE(serial.IsOk()) << std::string(serial.GetError().Message());
        auto snapshotResult = duct::render::CreateFrameSnapshot(
            duct::render::FrameKind::Scene, serial.Unwrap(), outputSet, 0.0, 0.0);
        ASSERT_TRUE(snapshotResult.IsOk()) << std::string(snapshotResult.GetError().Message());
        const auto& snapshot = snapshotResult.Unwrap();
        duct::render::FrameContext frameContext;

        ASSERT_TRUE(runtime->BeginFrame(snapshot, frameToken).IsOk());
        auto request = MakeEcsViewRequest();
        request.shading = shading;
        auto extract = runtime->Extract(snapshot, frameContext, {request});

        ASSERT_TRUE(extract.IsErr());
        EXPECT_EQ(extract.GetError().Code(), duct::ErrorCode::InvalidData);
        EXPECT_NE(std::string(extract.GetError().Message())
                      .find("requires an active EnvironmentComponent"),
                  std::string::npos);
        EXPECT_TRUE(runtime->EndFrame(serial.Unwrap(), false).IsOk());
        ASSERT_TRUE(
            frameLifecycle.Abort(frameToken, duct::render::FrameAbortReason::ValidationFailed)
                .IsOk());
        ASSERT_TRUE(frameLifecycle.RetireFrame(serial.Unwrap()).IsOk());
        ASSERT_TRUE(frameLifecycle.CancelUnsubmittedFrame(serial.Unwrap()).IsOk());
    }
    runtime->Shutdown();
    EXPECT_TRUE(jobs.Shutdown().IsOk());
}

TEST(RenderRuntimeInstance, AllowNoEnvironmentRecordsPolicyDiagnostic) {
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
    desc.options.environmentPolicy = duct::render_runtime::EnvironmentPolicy::AllowNoEnvironment;
    auto instance = duct::render_runtime::Instance::Create(std::move(desc));
    ASSERT_TRUE(instance.IsOk()) << std::string(instance.GetError().Message());
    auto runtime = std::move(instance).Unwrap();

    auto lifecycle = duct::render::FrameLifecycle::Create(duct::render::FrameLifecycleDesc{
        .framesInFlight =
            duct::render::FramesInFlightConfig{.maxFramesInFlight = 2, .cpuSubmitLead = 1},
        .backPressurePolicy = duct::render::FrameBackPressurePolicy::RejectWhenUnsafe,
        .ownerThreadPolicy = duct::render::OwnerThreadAccessPolicy::SingleOwnerThread,
        .ownerToken = kTestRenderOwner,
    });
    ASSERT_TRUE(lifecycle.IsOk()) << std::string(lifecycle.GetError().Message());
    auto frameLifecycle = std::move(lifecycle).Unwrap();
    auto outputSet = MakeOutputSet();
    auto token = frameLifecycle.BeginFrame(duct::render::FrameBeginDesc{
        .kind = duct::render::FrameKind::Scene,
        .ownerToken = kTestRenderOwner,
        .outputSet = outputSet,
    });
    ASSERT_TRUE(token.IsOk()) << std::string(token.GetError().Message());
    auto frameToken = std::move(token).Unwrap();
    auto serial = frameToken.GetFrameSerial();
    ASSERT_TRUE(serial.IsOk()) << std::string(serial.GetError().Message());
    auto snapshotResult = duct::render::CreateFrameSnapshot(duct::render::FrameKind::Scene,
                                                            serial.Unwrap(), outputSet, 0.0, 0.0);
    ASSERT_TRUE(snapshotResult.IsOk()) << std::string(snapshotResult.GetError().Message());
    const auto& snapshot = snapshotResult.Unwrap();
    duct::render::FrameContext frameContext;

    ASSERT_TRUE(runtime->BindFrameLifecycle(frameLifecycle).IsOk());
    ASSERT_TRUE(runtime->BeginFrame(snapshot, frameToken).IsOk());
    auto extract = runtime->Extract(snapshot, frameContext, {MakeEcsViewRequest()});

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
    duct::resource::Registry resources(vfs);
    duct::resource::AssetRegistry assets;
    MountEnvironmentTestResources(vfs, assets);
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
    desc.options.environmentPolicy = duct::render_runtime::EnvironmentPolicy::AllowNoEnvironment;
    auto instance = duct::render_runtime::Instance::Create(std::move(desc));
    ASSERT_TRUE(instance.IsOk()) << std::string(instance.GetError().Message());
    auto runtime = std::move(instance).Unwrap();

    auto lifecycle = duct::render::FrameLifecycle::Create(duct::render::FrameLifecycleDesc{
        .framesInFlight =
            duct::render::FramesInFlightConfig{.maxFramesInFlight = 2, .cpuSubmitLead = 1},
        .backPressurePolicy = duct::render::FrameBackPressurePolicy::RejectWhenUnsafe,
        .ownerThreadPolicy = duct::render::OwnerThreadAccessPolicy::SingleOwnerThread,
        .ownerToken = kTestRenderOwner,
    });
    ASSERT_TRUE(lifecycle.IsOk()) << std::string(lifecycle.GetError().Message());
    auto frameLifecycle = std::move(lifecycle).Unwrap();
    auto outputSet = MakeOutputSet();
    auto token = frameLifecycle.BeginFrame(duct::render::FrameBeginDesc{
        .kind = duct::render::FrameKind::Scene,
        .ownerToken = kTestRenderOwner,
        .outputSet = outputSet,
    });
    ASSERT_TRUE(token.IsOk()) << std::string(token.GetError().Message());
    auto frameToken = std::move(token).Unwrap();
    auto serial = frameToken.GetFrameSerial();
    ASSERT_TRUE(serial.IsOk()) << std::string(serial.GetError().Message());
    auto snapshotResult = duct::render::CreateFrameSnapshot(duct::render::FrameKind::Scene,
                                                            serial.Unwrap(), outputSet, 0.0, 0.0);
    ASSERT_TRUE(snapshotResult.IsOk()) << std::string(snapshotResult.GetError().Message());
    const auto& snapshot = snapshotResult.Unwrap();
    duct::render::FrameContext frameContext;

    ASSERT_TRUE(runtime->BindFrameLifecycle(frameLifecycle).IsOk());
    ASSERT_TRUE(runtime->BeginFrame(snapshot, frameToken).IsOk());
    auto previewRequest = MakeEcsViewRequest();
    previewRequest.clearColor = duct::rhi::ClearColor{0.2F, 0.2F, 0.2F, 1.0F};
    previewRequest.environmentFallback = MakePreviewEnvironmentFallback();
    auto extract = runtime->Extract(snapshot, frameContext, {previewRequest});
    EXPECT_TRUE(runtime->EndFrame(serial.Unwrap(), false).IsOk());
    runtime->Shutdown();
    EXPECT_TRUE(jobs.Shutdown().IsOk());
}

TEST(RenderRuntimeInstance, OverlayPassRequiresPreservedSceneDepthAndRunsBeforeTonemap) {
    duct::tests::rendering::MockDevice device;
    device.SetTextureCompressionSupport(true);
    device.SetPrimaryPresentationTarget(1280, 720, duct::rhi::Format::B8G8R8A8_UNorm);
    duct::io::VFS vfs;
    duct::resource::Registry resources(vfs);
    duct::resource::AssetRegistry assets;
    MountEnvironmentTestResources(vfs, assets);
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
    desc.options.output = duct::render_runtime::ViewportOutput::ViewportTexture;
    desc.options.environmentPolicy = duct::render_runtime::EnvironmentPolicy::AllowNoEnvironment;

    auto instanceWithoutDepth = duct::render_runtime::Instance::Create(desc);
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
    auto instance = duct::render_runtime::Instance::Create(std::move(desc));
    ASSERT_TRUE(instance.IsOk()) << std::string(instance.GetError().Message());
    auto runtime = std::move(instance).Unwrap();

    duct::render::OverlaySetDesc duplicateOverlaySet;
    duplicateOverlaySet.passes.push_back(duct::render::OverlayPassDesc{
        .id = "duct.test.overlay.duplicate",
        .phases = {duct::render::OverlayPhase::SceneColorBeforeTonemap},
        .readsSceneDepth = true,
        .writesSceneColor = true,
        .pass = overlay,
    });
    duplicateOverlaySet.passes.push_back(duct::render::OverlayPassDesc{
        .id = "duct.test.overlay.duplicate",
        .phases = {duct::render::OverlayPhase::SceneColorBeforeTonemap},
        .readsSceneDepth = true,
        .writesSceneColor = true,
        .pass = overlay,
    });
    auto duplicateOverlay = runtime->ConfigureOverlayPasses(std::move(duplicateOverlaySet));
    ASSERT_TRUE(duplicateOverlay.IsErr());
    EXPECT_EQ(duplicateOverlay.GetError().Code(), duct::ErrorCode::InvalidData);

    auto nullOverlay = runtime->ConfigureOverlayPasses(duct::render::OverlaySetDesc{
        .passes =
            {
                duct::render::OverlayPassDesc{
                    .id = "duct.test.overlay.null",
                    .phases = {duct::render::OverlayPhase::SceneColorBeforeTonemap},
                    .readsSceneDepth = true,
                    .writesSceneColor = true,
                    .pass = {},
                },
            },
    });
    ASSERT_TRUE(nullOverlay.IsErr());
    EXPECT_EQ(nullOverlay.GetError().Code(), duct::ErrorCode::InvalidData);

    std::vector<duct::render::OverlayPassDesc> invalidPhaseContracts;
    invalidPhaseContracts.push_back({
        .id = "duct.test.overlay.empty_phases",
        .phases = {},
        .readsSceneDepth = false,
        .writesSceneColor = false,
        .pass = overlay,
    });
    invalidPhaseContracts.push_back({
        .id = "duct.test.overlay.duplicate_phase",
        .phases = {duct::render::OverlayPhase::SceneColorBeforeTonemap,
                   duct::render::OverlayPhase::SceneColorBeforeTonemap},
        .readsSceneDepth = false,
        .writesSceneColor = true,
        .pass = overlay,
    });
    invalidPhaseContracts.push_back({
        .id = "duct.test.overlay.scene_write_without_pre",
        .phases = {duct::render::OverlayPhase::ViewportColorAfterTonemap},
        .readsSceneDepth = false,
        .writesSceneColor = true,
        .readsViewportColor = true,
        .writesViewportColor = true,
        .pass = overlay,
    });
    invalidPhaseContracts.push_back({
        .id = "duct.test.overlay.viewport_access_without_post",
        .phases = {duct::render::OverlayPhase::SceneColorBeforeTonemap},
        .readsSceneDepth = false,
        .writesSceneColor = true,
        .readsViewportColor = true,
        .pass = overlay,
    });
    invalidPhaseContracts.push_back({
        .id = "duct.test.overlay.post_without_viewport_access",
        .phases = {duct::render::OverlayPhase::ViewportColorAfterTonemap},
        .readsSceneDepth = false,
        .writesSceneColor = false,
        .pass = overlay,
    });
    for (auto& invalidContract : invalidPhaseContracts) {
        SCOPED_TRACE(invalidContract.id);
        auto rejected = runtime->ConfigureOverlayPasses(duct::render::OverlaySetDesc{
            .passes = {std::move(invalidContract)},
        });
        ASSERT_TRUE(rejected.IsErr());
        EXPECT_EQ(rejected.GetError().Code(), duct::ErrorCode::InvalidData);
    }

    auto acceptedOverlay =
        runtime->ConfigureOverlayPasses(MakeOverlaySet(overlay, "duct.test.overlay.accepted"));
    ASSERT_TRUE(acceptedOverlay.IsOk()) << acceptedOverlay.GetError().Message();

    auto lifecycle = duct::render::FrameLifecycle::Create(duct::render::FrameLifecycleDesc{
        .framesInFlight =
            duct::render::FramesInFlightConfig{.maxFramesInFlight = 2, .cpuSubmitLead = 1},
        .backPressurePolicy = duct::render::FrameBackPressurePolicy::RejectWhenUnsafe,
        .ownerThreadPolicy = duct::render::OwnerThreadAccessPolicy::SingleOwnerThread,
        .ownerToken = kTestRenderOwner,
    });
    ASSERT_TRUE(lifecycle.IsOk()) << std::string(lifecycle.GetError().Message());
    auto frameLifecycle = std::move(lifecycle).Unwrap();
    auto outputSet = MakeOutputSet();
    auto token = frameLifecycle.BeginFrame(duct::render::FrameBeginDesc{
        .kind = duct::render::FrameKind::Scene,
        .ownerToken = kTestRenderOwner,
        .outputSet = outputSet,
    });
    ASSERT_TRUE(token.IsOk()) << std::string(token.GetError().Message());
    auto frameToken = std::move(token).Unwrap();
    auto serial = frameToken.GetFrameSerial();
    ASSERT_TRUE(serial.IsOk()) << std::string(serial.GetError().Message());
    auto snapshotResult = duct::render::CreateFrameSnapshot(duct::render::FrameKind::Scene,
                                                            serial.Unwrap(), outputSet, 0.0, 0.0);
    ASSERT_TRUE(snapshotResult.IsOk()) << std::string(snapshotResult.GetError().Message());
    const auto& snapshot = snapshotResult.Unwrap();
    duct::render::FrameContext frameContext;

    ASSERT_TRUE(runtime->BindFrameLifecycle(frameLifecycle).IsOk());
    ASSERT_TRUE(runtime->BeginFrame(snapshot, frameToken).IsOk());
    EXPECT_TRUE(runtime->ClearOverlayPasses().IsErr());
    EXPECT_TRUE(runtime->ConfigureOverlayPasses({}).IsErr());
    auto overlayRequest = MakeExternalViewRequest();
    overlayRequest.environmentFallback = MakePreviewEnvironmentFallback();
    ASSERT_TRUE(runtime->Extract(snapshot, frameContext, {overlayRequest}).IsOk());
    EXPECT_TRUE(runtime->ClearOverlayPasses().IsErr());
    EXPECT_TRUE(runtime->ConfigureOverlayPasses({}).IsErr());
    const auto persistentAfterExtract =
        runtime->GetPersistentOutput(duct::render::OutputId{"test.swapchain"});
    ASSERT_TRUE(persistentAfterExtract.has_value());
    ASSERT_TRUE(duct::render::IsValid(*persistentAfterExtract));
    EXPECT_EQ(persistentAfterExtract->format, duct::rhi::Format::R8G8B8A8_UNorm);
    EXPECT_EQ(persistentAfterExtract->extent.width, 1280U);
    EXPECT_EQ(persistentAfterExtract->extent.height, 720U);
    duct::frame_graph::Graph graph;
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
                                          duct::render_runtime::FrameGraphContext{
                                              .frameGraph = graph,
                                              .frameResource = frameResource,
                                              .acquiredPresentationTargets = acquiredPrimary,
                                          });
    ASSERT_TRUE(build.IsOk()) << build.GetError().Message();
    EXPECT_TRUE(runtime->ClearOverlayPasses().IsErr());
    EXPECT_TRUE(runtime->ConfigureOverlayPasses({}).IsErr());
    ASSERT_TRUE(graph.Compile().IsOk());
    auto planResult = graph.GetCompilePlan();
    ASSERT_TRUE(planResult.IsOk()) << planResult.GetError().Message();
    const auto& plan = planResult.Unwrap().get();

    const auto scenePass = FindPassIndexByName(plan, "scene_color/test.swapchain");
    const auto overlayPass = FindPassIndexByName(plan, "test_overlay");
    const auto tonemapPass = FindPassIndexByName(plan, "tonemap/test.swapchain");
    ASSERT_NE(scenePass, duct::frame_graph::kInvalidPassIndex);
    ASSERT_NE(overlayPass, duct::frame_graph::kInvalidPassIndex);
    ASSERT_NE(tonemapPass, duct::frame_graph::kInvalidPassIndex);
    EXPECT_LT(scenePass, overlayPass);
    EXPECT_LT(overlayPass, tonemapPass);
    EXPECT_EQ(CountPassesByName(plan, "tonemap/test.swapchain"), 1U);
    EXPECT_EQ(CountPassesByName(plan, "indexed_object_mask"), 0U);
    EXPECT_EQ(CountPassesByName(plan, "editor_selection_outline"), 0U);

    const auto publishedSceneColor =
        runtime->GetPublishedSceneColor(duct::render::OutputId{"test.swapchain"});
    const auto publishedSceneDepth =
        runtime->GetPublishedSceneDepth(duct::render::OutputId{"test.swapchain"});
    ASSERT_TRUE(publishedSceneColor.has_value());
    ASSERT_TRUE(publishedSceneDepth.has_value());
    ASSERT_EQ(overlay->callCount, 1);
    EXPECT_EQ(overlay->seenSceneColor, publishedSceneColor->texture.resource);
    EXPECT_EQ(overlay->seenSceneDepth, publishedSceneDepth->texture.resource);
    EXPECT_NE(overlay->seenSceneColor, duct::frame_graph::kInvalidResourceHandle);
    EXPECT_NE(overlay->seenSceneDepth, duct::frame_graph::kInvalidResourceHandle);
    EXPECT_EQ(overlay->seenWidth, 1280U);
    EXPECT_EQ(overlay->seenHeight, 720U);
    EXPECT_EQ(overlay->seenSceneColorFormat, duct::rhi::Format::R16G16B16A16_SFloat);
    EXPECT_TRUE(duct::rhi::IsDepthFormat(overlay->seenSceneDepthFormat));
    EXPECT_EQ(publishedSceneColor->colorDomain, duct::render::ColorDomain::SceneLinearHdr);

    const auto sceneDepthUses = duct::frame_graph::GetDepthAttachments(plan.passes[scenePass]);
    ASSERT_EQ(sceneDepthUses.size(), 1U);
    EXPECT_EQ(sceneDepthUses[0].storeOp, duct::rhi::StoreOp::Store);

    const auto overlayDepthUses = duct::frame_graph::GetDepthAttachments(plan.passes[overlayPass]);
    ASSERT_EQ(overlayDepthUses.size(), 1U);
    EXPECT_EQ(overlayDepthUses[0].kind, duct::frame_graph::UseKind::DepthReadAttachment);
    EXPECT_EQ(overlayDepthUses[0].state, duct::rhi::ResourceState::DepthRead);

    duct::frame_graph::Graph foreignGraph;
    ASSERT_TRUE(foreignGraph.Compile().IsOk());
    auto foreignPhysicalization = runtime->PhysicalizeFrameGraph(foreignGraph, frameResource, {});
    ASSERT_TRUE(foreignPhysicalization.IsErr());
    EXPECT_NE(std::string(foreignPhysicalization.GetError().Message()).find("scope"),
              std::string::npos);
    EXPECT_EQ(
        runtime->GetPublishedSceneColor(duct::render::OutputId{"test.swapchain"})->texture.scope,
        graph.GetBuilder().GetScope());
    graph.Reset();
    ASSERT_TRUE(graph.Compile().IsOk());
    EXPECT_TRUE(runtime->PhysicalizeFrameGraph(graph, frameResource, {}).IsErr());
    EXPECT_TRUE(runtime->GetPersistentOutput(duct::render::OutputId{"test.swapchain"}).has_value());
    EXPECT_EQ(runtime->GetPersistentOutput(duct::render::OutputId{"test.swapchain"})->texture,
              persistentAfterExtract->texture);

    EXPECT_TRUE(runtime->EndFrame(serial.Unwrap(), false).IsOk());
    EXPECT_FALSE(
        runtime->GetPublishedSceneColor(duct::render::OutputId{"test.swapchain"}).has_value());
    EXPECT_FALSE(
        runtime->GetPublishedSceneDepth(duct::render::OutputId{"test.swapchain"}).has_value());
    EXPECT_FALSE(
        runtime->GetPublishedDisplayColor(duct::render::OutputId{"test.swapchain"}).has_value());
    ASSERT_TRUE(runtime->GetPersistentOutput(duct::render::OutputId{"test.swapchain"}).has_value());
    EXPECT_EQ(runtime->GetPersistentOutput(duct::render::OutputId{"test.swapchain"})->texture,
              persistentAfterExtract->texture);
    ASSERT_TRUE(
        frameLifecycle.Abort(frameToken, duct::render::FrameAbortReason::ValidationFailed).IsOk());
    ASSERT_TRUE(frameLifecycle.RetireFrame(serial.Unwrap()).IsOk());
    ASSERT_TRUE(frameLifecycle.CancelUnsubmittedFrame(serial.Unwrap()).IsOk());

    auto buildFrameAndCheckPlan = [&](auto&& checkPlan) {
        auto nextToken = frameLifecycle.BeginFrame(duct::render::FrameBeginDesc{
            .kind = duct::render::FrameKind::Scene,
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
        auto nextSnapshotResult = duct::render::CreateFrameSnapshot(
            duct::render::FrameKind::Scene, nextSerialValue, outputSet, 0.0, 0.0);
        ASSERT_TRUE(nextSnapshotResult.IsOk())
            << std::string(nextSnapshotResult.GetError().Message());
        const auto& nextSnapshot = nextSnapshotResult.Unwrap();
        duct::render::FrameContext nextFrameContext;

        auto begin = runtime->BeginFrame(nextSnapshot, nextFrameToken);
        ASSERT_TRUE(begin.IsOk()) << begin.GetError().Message();
        auto nextRequest = MakeExternalViewRequest();
        nextRequest.environmentFallback = MakePreviewEnvironmentFallback();
        auto extract = runtime->Extract(nextSnapshot, nextFrameContext, {nextRequest});
        ASSERT_TRUE(extract.IsOk()) << extract.GetError().Message();
        duct::frame_graph::Graph nextGraph;
        duct::rhi::FrameResourceContext nextFrameResource{
            .frameSlot = nextSlot.Unwrap().value,
            .framesInFlight = 2,
            .frameSerial = nextSerialValue.value,
        };
        auto nextBuild =
            runtime->BuildFrameGraph(nextSnapshot, nextFrameContext,
                                     duct::render_runtime::FrameGraphContext{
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
            frameLifecycle.Abort(nextFrameToken, duct::render::FrameAbortReason::ValidationFailed)
                .IsOk());
        ASSERT_TRUE(frameLifecycle.RetireFrame(nextSerialValue).IsOk());
        ASSERT_TRUE(frameLifecycle.CancelUnsubmittedFrame(nextSerialValue).IsOk());
    };

    ASSERT_TRUE(runtime->ClearOverlayPasses().IsOk());
    buildFrameAndCheckPlan([&](const duct::frame_graph::CompilePlan& clearedPlan) {
        EXPECT_EQ(FindPassIndexByName(clearedPlan, "test_overlay"),
                  duct::frame_graph::kInvalidPassIndex);
        EXPECT_EQ(overlay->callCount, 1);
    });

    auto replacementOverlay = std::make_shared<RecordingOverlayPass>("test_overlay_reconfigured");
    auto replacementInstall = runtime->ConfigureOverlayPasses(
        MakeOverlaySet(replacementOverlay, "duct.test.overlay.reconfigured"));
    ASSERT_TRUE(replacementInstall.IsOk()) << replacementInstall.GetError().Message();
    buildFrameAndCheckPlan([&](const duct::frame_graph::CompilePlan& reconfiguredPlan) {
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
                    .phases = {duct::render::OverlayPhase::SceneColorBeforeTonemap,
                               duct::render::OverlayPhase::ViewportColorAfterTonemap},
                    .readsSceneDepth = true,
                    .writesSceneColor = true,
                    .readsViewportColor = true,
                    .writesViewportColor = true,
                    .pass = phasedOverlay,
                },
            },
    });
    ASSERT_TRUE(phasedInstall.IsOk()) << phasedInstall.GetError().Message();
    buildFrameAndCheckPlan([&](const duct::frame_graph::CompilePlan& phasedPlan) {
        const auto pre = FindPassIndexByName(phasedPlan, "test_overlay_phased");
        const auto tonemap = FindPassIndexByName(phasedPlan, "tonemap/test.swapchain");
        const auto post = FindPassIndexByName(phasedPlan, "test_overlay_phased_post");
        ASSERT_NE(pre, duct::frame_graph::kInvalidPassIndex);
        ASSERT_NE(tonemap, duct::frame_graph::kInvalidPassIndex);
        ASSERT_NE(post, duct::frame_graph::kInvalidPassIndex);
        EXPECT_LT(pre, tonemap);
        EXPECT_LT(tonemap, post);
        EXPECT_EQ(CountPassesByName(phasedPlan, "tonemap/test.swapchain"), 1U);
        EXPECT_EQ(phasedOverlay->callCount, 2);
    });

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

struct SceneRuntimeHarness {
    duct::tests::rendering::MockDevice device;
    duct::io::VFS vfs;
    duct::resource::Registry resources;
    duct::resource::AssetRegistry assets;
    duct::ecs::World world;
    duct::scene::World sceneWorld;
    duct::scene::ComputeWorldTransforms transforms;
    duct::camera::CameraSystem cameraSystem;
    duct::jobs::JobSystem jobs;
    std::optional<duct::gpu_runtime::Runtime> gpuRuntime;
    std::optional<duct::shader::Library> library;
    RuntimePipelineRegistration pipelines;
    std::unique_ptr<duct::render_runtime::Instance> runtime;
    std::optional<duct::render::FrameLifecycle> lifecycle;

    SceneRuntimeHarness()
        : resources(vfs), sceneWorld(world), transforms(world), cameraSystem(world) {
        // The mounted engine environment contains BC6H env/prefilter segments.
        device.SetTextureCompressionSupport(true);
    }

    [[nodiscard]] auto CreateRuntime(bool mountEnvironment,
                                     duct::render::IFrameRetirementWaiter* waiter = nullptr,
                                     duct::render_runtime::ViewportOutput output =
                                         duct::render_runtime::ViewportOutput::Swapchain) -> bool {
        device.SetPrimaryPresentationTarget(1280, 720, duct::rhi::Format::B8G8R8A8_UNorm);
        if (mountEnvironment) {
            MountEnvironmentTestResources(vfs, assets);
        }
        if (!jobs.Initialize(duct::jobs::JobSystemDesc{}).IsOk()) {
            ADD_FAILURE() << "JobSystem initialize failed";
            return false;
        }
        auto runtimeResult =
            duct::gpu_runtime::Runtime::Create(duct::gpu_runtime::CreateDesc{.device = &device});
        if (!runtimeResult.IsOk()) {
            ADD_FAILURE() << runtimeResult.GetError().Message();
            return false;
        }
        gpuRuntime = std::move(runtimeResult).Unwrap();
        auto shaderLibrary = duct::shader::Library::LoadFromPackageRoot(DUCT_SHADER_PACKAGE_ROOT);
        if (!shaderLibrary.IsOk()) {
            ADD_FAILURE() << std::string(shaderLibrary.GetError().Message());
            return false;
        }
        library = std::move(shaderLibrary).Unwrap();
        auto pipelineRegistration = CreateForwardPipelineRegistration();
        if (!pipelineRegistration.IsOk()) {
            ADD_FAILURE() << std::string(pipelineRegistration.GetError().Message());
            return false;
        }
        pipelines = std::move(pipelineRegistration).Unwrap();
        duct::render_runtime::CreateDesc desc{.shaderLibrary = *library};
        SelectForwardPipeline(desc, pipelines);
        desc.context.rhiDevice = &device;
        desc.context.primaryPresentationTarget = device.PrimaryPresentationTarget();
        desc.context.gpuRuntime = &*gpuRuntime;
        desc.context.vfs = &vfs;
        desc.context.assetRegistry = &assets;
        desc.context.resourceRegistry = &resources;
        desc.context.world = &world;
        desc.context.sceneWorld = &sceneWorld;
        desc.context.computeWorldTransforms = &transforms;
        desc.context.cameraSystem = &cameraSystem;
        desc.context.jobSystem = &jobs;
        desc.options.output = output;
        desc.options.environmentPolicy =
            duct::render_runtime::EnvironmentPolicy::AllowNoEnvironment;
        auto instance = duct::render_runtime::Instance::Create(std::move(desc));
        if (!instance.IsOk()) {
            ADD_FAILURE() << std::string(instance.GetError().Message());
            return false;
        }
        runtime = std::move(instance).Unwrap();
        auto createdLifecycle =
            duct::render::FrameLifecycle::Create(duct::render::FrameLifecycleDesc{
                .framesInFlight =
                    duct::render::FramesInFlightConfig{.maxFramesInFlight = 2, .cpuSubmitLead = 1},
                .backPressurePolicy = duct::render::FrameBackPressurePolicy::RejectWhenUnsafe,
                .ownerThreadPolicy = duct::render::OwnerThreadAccessPolicy::SingleOwnerThread,
                .ownerToken = kTestRenderOwner,
                .retirementWaiter = waiter,
            });
        if (!createdLifecycle.IsOk()) {
            ADD_FAILURE() << std::string(createdLifecycle.GetError().Message());
            return false;
        }
        lifecycle = std::move(createdLifecycle).Unwrap();
        auto bind = runtime->BindFrameLifecycle(*lifecycle);
        if (!bind.IsOk()) {
            ADD_FAILURE() << bind.GetError().Message();
            return false;
        }
        return true;
    }

    [[nodiscard]] auto CreateRuntimeFromRegistry(duct::render_runtime::PipelineRegistry& registry,
                                                 duct::render::PipelineId pipelineId,
                                                 bool mountEnvironment,
                                                 duct::render::CapabilityReport capabilities = {})
        -> bool {
        device.SetPrimaryPresentationTarget(1280, 720, duct::rhi::Format::B8G8R8A8_UNorm);
        if (mountEnvironment) {
            MountEnvironmentTestResources(vfs, assets);
        }
        if (!jobs.Initialize(duct::jobs::JobSystemDesc{}).IsOk()) {
            ADD_FAILURE() << "JobSystem initialize failed";
            return false;
        }
        auto runtimeResult =
            duct::gpu_runtime::Runtime::Create(duct::gpu_runtime::CreateDesc{.device = &device});
        if (!runtimeResult.IsOk()) {
            ADD_FAILURE() << runtimeResult.GetError().Message();
            return false;
        }
        gpuRuntime = std::move(runtimeResult).Unwrap();
        auto shaderLibrary = duct::shader::Library::LoadFromPackageRoot(DUCT_SHADER_PACKAGE_ROOT);
        if (!shaderLibrary.IsOk()) {
            ADD_FAILURE() << std::string(shaderLibrary.GetError().Message());
            return false;
        }
        library = std::move(shaderLibrary).Unwrap();
        duct::render_runtime::CreateDesc desc{.shaderLibrary = *library};
        desc.pipelineId = std::move(pipelineId);
        desc.pipelineRegistry = &registry;
        desc.capabilities = std::move(capabilities);
        desc.context.rhiDevice = &device;
        desc.context.primaryPresentationTarget = device.PrimaryPresentationTarget();
        desc.context.gpuRuntime = &*gpuRuntime;
        desc.context.vfs = &vfs;
        desc.context.assetRegistry = &assets;
        desc.context.resourceRegistry = &resources;
        desc.context.world = &world;
        desc.context.sceneWorld = &sceneWorld;
        desc.context.computeWorldTransforms = &transforms;
        desc.context.cameraSystem = &cameraSystem;
        desc.context.jobSystem = &jobs;
        desc.options.environmentPolicy =
            duct::render_runtime::EnvironmentPolicy::AllowNoEnvironment;
        auto instance = duct::render_runtime::Instance::Create(std::move(desc));
        if (!instance.IsOk()) {
            ADD_FAILURE() << std::string(instance.GetError().Message());
            return false;
        }
        runtime = std::move(instance).Unwrap();
        auto createdLifecycle =
            duct::render::FrameLifecycle::Create(duct::render::FrameLifecycleDesc{
                .framesInFlight =
                    duct::render::FramesInFlightConfig{.maxFramesInFlight = 2, .cpuSubmitLead = 1},
                .backPressurePolicy = duct::render::FrameBackPressurePolicy::RejectWhenUnsafe,
                .ownerThreadPolicy = duct::render::OwnerThreadAccessPolicy::SingleOwnerThread,
                .ownerToken = kTestRenderOwner,
            });
        if (!createdLifecycle.IsOk()) {
            ADD_FAILURE() << std::string(createdLifecycle.GetError().Message());
            return false;
        }
        lifecycle = std::move(createdLifecycle).Unwrap();
        auto bind = runtime->BindFrameLifecycle(*lifecycle);
        if (!bind.IsOk()) {
            ADD_FAILURE() << bind.GetError().Message();
            return false;
        }
        return true;
    }

    [[nodiscard]] auto BeginSceneFrame(duct::render::OutputSetDesc outputSet = MakeOutputSet())
        -> duct::Result<std::pair<duct::render::FrameToken, duct::render::FrameSnapshot>> {
        auto token = lifecycle->BeginFrame(duct::render::FrameBeginDesc{
            .kind = duct::render::FrameKind::Scene,
            .ownerToken = kTestRenderOwner,
            .outputSet = outputSet,
        });
        if (token.IsErr()) {
            return duct::Result<std::pair<duct::render::FrameToken, duct::render::FrameSnapshot>>::
                Err(std::move(token).TakeError());
        }
        auto frameToken = std::move(token).Unwrap();
        auto serial = frameToken.GetFrameSerial();
        if (serial.IsErr()) {
            return duct::Result<std::pair<duct::render::FrameToken, duct::render::FrameSnapshot>>::
                Err(std::move(serial).TakeError());
        }
        auto snapshotResult = duct::render::CreateFrameSnapshot(
            duct::render::FrameKind::Scene, serial.Unwrap(), outputSet, 0.0, 0.0);
        if (snapshotResult.IsErr()) {
            return duct::Result<std::pair<duct::render::FrameToken, duct::render::FrameSnapshot>>::
                Err(std::move(snapshotResult).TakeError());
        }
        return duct::Result<std::pair<duct::render::FrameToken, duct::render::FrameSnapshot>>::Ok(
            std::make_pair(std::move(frameToken), std::move(snapshotResult).Unwrap()));
    }

    void Shutdown() {
        if (runtime) {
            runtime->Shutdown();
        }
        EXPECT_TRUE(jobs.Shutdown().IsOk());
    }
};

TEST(RenderRuntimeInstance, DefaultViewShadingIsLit) {
    EXPECT_TRUE(std::holds_alternative<duct::render_runtime::ViewLitShading>(
        duct::render_runtime::ViewRequest{}.shading));
}

TEST(RenderRuntimeInstance, WireframeDoesNotPrepareEnvironmentGpuResources) {
    for (const bool fallback : {false, true}) {
        SCOPED_TRACE(fallback);
        SceneRuntimeHarness harness;
        ASSERT_TRUE(harness.CreateRuntime(fallback));
        auto begun = harness.BeginSceneFrame();
        ASSERT_TRUE(begun.IsOk());
        auto [token, snapshot] = std::move(begun).Unwrap();
        ASSERT_TRUE(harness.runtime->BeginFrame(snapshot, token).IsOk());
        auto request = MakeExternalViewRequest();
        request.shading = duct::render_runtime::ViewWireframeShading{{0, 1, 0, 1}};
        if (fallback) {
            request.environmentFallback = MakePreviewEnvironmentFallback();
        }
        const auto uploadsBefore = harness.gpuRuntime->CaptureUploadSubmissionDiagnostics();
        duct::render::FrameContext context;
        auto extracted = harness.runtime->Extract(snapshot, context, {request});
        ASSERT_TRUE(extracted.IsOk()) << extracted.GetError().Message();
        const auto diagnostics = harness.runtime->GetFrameDiagnostics();
        EXPECT_EQ(diagnostics.allowedNoEnvironmentUseCount, fallback ? 0U : 1U);
        EXPECT_EQ(diagnostics.residency.current.environmentCount, 0U);
        EXPECT_EQ(diagnostics.residency.current.textureCount, 0U);
        const auto uploadsAfter = harness.gpuRuntime->CaptureUploadSubmissionDiagnostics();
        EXPECT_EQ(uploadsAfter.stagingCopyOperationCount, uploadsBefore.stagingCopyOperationCount);
        EXPECT_EQ(uploadsAfter.stagingCopyBytes, uploadsBefore.stagingCopyBytes);
        EXPECT_EQ(uploadsAfter.blockingSubmissionCount, uploadsBefore.blockingSubmissionCount);
        if (fallback) {
            EXPECT_TRUE(harness.resources
                            .FindLoaded<duct::resource::TextureResource>(
                                duct::scene_renderer::kBrdfLutVfsPath)
                            .IsErr());
        }
        ASSERT_TRUE(harness.runtime->EndFrame(snapshot.serial, false).IsOk());
        ASSERT_TRUE(
            harness.lifecycle->Abort(token, duct::render::FrameAbortReason::ValidationFailed)
                .IsOk());
        ASSERT_TRUE(harness.lifecycle->RetireFrame(snapshot.serial).IsOk());
        ASSERT_TRUE(harness.lifecycle->CancelUnsubmittedFrame(snapshot.serial).IsOk());
        harness.Shutdown();
    }
}

TEST(RenderRuntimeInstance, RejectsNonFiniteWireframeColorBeforeCapture) {
    SceneRuntimeHarness harness;
    ASSERT_TRUE(harness.CreateRuntime(false));
    auto begun = harness.BeginSceneFrame();
    ASSERT_TRUE(begun.IsOk());
    auto [token, snapshot] = std::move(begun).Unwrap();
    ASSERT_TRUE(harness.runtime->BeginFrame(snapshot, token).IsOk());
    duct::render::FrameContext context;
    for (float value :
         {std::numeric_limits<float>::quiet_NaN(), std::numeric_limits<float>::infinity()}) {
        for (const auto color :
             {duct::math::float4{value, 0, 0, 1}, duct::math::float4{0, value, 0, 1},
              duct::math::float4{0, 0, value, 1}, duct::math::float4{0, 0, 0, value}}) {
            auto request = MakeExternalViewRequest();
            request.shading = duct::render_runtime::ViewWireframeShading{color};
            auto rejected = harness.runtime->Extract(snapshot, context, {request});
            ASSERT_TRUE(rejected.IsErr());
            EXPECT_EQ(rejected.GetError().Code(), duct::ErrorCode::InvalidData);
        }
    }
    ASSERT_TRUE(harness.runtime->EndFrame(snapshot.serial, false).IsOk());
    ASSERT_TRUE(
        harness.lifecycle->Abort(token, duct::render::FrameAbortReason::ValidationFailed).IsOk());
    ASSERT_TRUE(harness.lifecycle->RetireFrame(snapshot.serial).IsOk());
    ASSERT_TRUE(harness.lifecycle->CancelUnsubmittedFrame(snapshot.serial).IsOk());
    harness.Shutdown();
}

TEST(RenderRuntimeInstance, UnsupportedWireframeReturnsErrorThroughRuntimeFrame) {
    SceneRuntimeHarness harness;
    ASSERT_FALSE(harness.device.GetFeatureProfile().supportsWireframeFill);
    ASSERT_TRUE(harness.CreateRuntime(false));
    auto begun = harness.BeginSceneFrame();
    ASSERT_TRUE(begun.IsOk());
    auto [token, snapshot] = std::move(begun).Unwrap();
    ASSERT_TRUE(harness.runtime->BeginFrame(snapshot, token).IsOk());
    auto request = MakeExternalViewRequest();
    request.shading = duct::render_runtime::ViewWireframeShading{{0, 1, 0, 1}};
    duct::render::FrameContext context;
    ASSERT_TRUE(harness.runtime->Extract(snapshot, context, {request}).IsOk());
    duct::frame_graph::Graph graph;
    const duct::rhi::FrameResourceContext frame{.frameSlot = token.GetFrameSlot().Unwrap().value,
                                                .framesInFlight = 2,
                                                .frameSerial = snapshot.serial.value};
    const duct::rhi::AcquiredPresentationTarget acquired[]{
        {.target = harness.device.PrimaryPresentationTarget(),
         .info =
             harness.device.GetPresentationTargetInfo(harness.device.PrimaryPresentationTarget())
                 .Unwrap()}};
    ASSERT_TRUE(harness.runtime
                    ->BuildFrameGraph(snapshot, context,
                                      {.frameGraph = graph,
                                       .frameResource = frame,
                                       .acquiredPresentationTargets = acquired})
                    .IsOk());
    ASSERT_TRUE(graph.Compile().IsOk());
    auto retirement = harness.device.IssueCompletedRetirementToken(
        duct::rhi::GpuQueueClass::Graphics, "unsupported_wireframe_frame");
    ASSERT_TRUE(retirement.IsOk());
    auto physical = harness.runtime->PhysicalizeFrameGraph(graph, frame, retirement.Unwrap());
    ASSERT_TRUE(physical.IsOk()) << physical.GetError().Message();
    duct::tests::rendering::MockCommandList commands;
    auto rejected = graph.Execute(harness.device, commands, physical.Unwrap());
    ASSERT_TRUE(rejected.IsErr());
    EXPECT_EQ(rejected.GetError().Code(), duct::ErrorCode::InvalidData);
    EXPECT_NE(rejected.GetError().Message().find("wireframe fill is not supported"),
              std::string_view::npos);
    ASSERT_TRUE(harness.runtime->AbortPhysicalizedFrame(frame, retirement.Unwrap()).IsOk());
    ASSERT_TRUE(harness.runtime->EndFrame(snapshot.serial, false).IsOk());
    ASSERT_TRUE(
        harness.lifecycle->Abort(token, duct::render::FrameAbortReason::ValidationFailed).IsOk());
    ASSERT_TRUE(harness.lifecycle->RetireFrame(snapshot.serial).IsOk());
    ASSERT_TRUE(harness.lifecycle->CancelUnsubmittedFrame(snapshot.serial).IsOk());
    graph.Reset();
    harness.Shutdown();
}

TEST(RenderRuntimeInstance, HiddenSceneIdsClassifyCandidatesWithoutChangingAuthoringVisibility) {
    SceneRuntimeHarness harness;
    ASSERT_TRUE(harness.CreateRuntime(false));
    const auto created = harness.sceneWorld.CreateEntity();
    ASSERT_TRUE(created.IsOk());
    const auto entity = created.Unwrap();
    const auto id = *harness.sceneWorld.GetSceneId(entity);
    ASSERT_TRUE(harness.world.AddComponent<duct::scene::MeshRenderer>(entity).IsOk());
    auto begun = harness.BeginSceneFrame();
    ASSERT_TRUE(begun.IsOk());
    auto [token, snapshot] = std::move(begun).Unwrap();
    ASSERT_TRUE(harness.runtime->BeginFrame(snapshot, token).IsOk());
    auto request = MakeExternalViewRequest();
    request.hiddenSceneEntityIds = {id};
    duct::render::FrameContext context;
    ASSERT_TRUE(harness.runtime->Extract(snapshot, context, {request}).IsOk());
    const auto published = harness.runtime->ReadPublishedFrame(
        snapshot.serial, duct::render::OutputId{"test.swapchain"});
    ASSERT_TRUE(published.IsOk());
    const auto& frame = published.Unwrap().get();
    ASSERT_EQ(frame.scene.candidates.size(), 1U);
    EXPECT_EQ(frame.scene.candidates.front().sourceSceneEntity, id);
    EXPECT_FALSE(frame.scene.candidates.front().authoringVisible);
    const auto entries = frame.visibility.items.GetVisibilitySet().GetEntries();
    ASSERT_EQ(entries.size(), 1U);
    EXPECT_EQ(entries.front().sourceSceneEntity, id);
    EXPECT_EQ(entries.front().classification,
              duct::scene_renderer::VisibilityClassification::HiddenByAuthoring);
    EXPECT_EQ(entries.front().reason, duct::scene_renderer::VisibilityReason::HiddenByAuthoring);
    EXPECT_TRUE(frame.visibility.items.GetItems().empty());
    EXPECT_TRUE(
        harness.world.GetComponent<duct::scene::MeshRenderer>(entity).Unwrap().get().visible);
    harness.runtime->InvalidateFrameInputs();
    harness.Shutdown();
}

TEST(RenderRuntimeInstance, ExtractBeforeBeginFrameDoesNotUpdateWorldOrPublish) {
    SceneRuntimeHarness harness;
    ASSERT_TRUE(harness.CreateRuntime(false));
    auto entity = harness.sceneWorld.CreateEntity();
    ASSERT_TRUE(entity.IsOk()) << entity.GetError().Message();
    harness.world.GetComponent<duct::scene::Transform>(entity.Unwrap()).Unwrap().get().position =
        duct::math::float3{4.0F, 0.0F, 0.0F};
    const auto before = harness.world.GetComponent<duct::scene::LocalToWorld>(entity.Unwrap())
                            .Unwrap()
                            .get()
                            .matrix;

    duct::render::FrameContext frameContext;
    duct::render::OutputSetDesc outputSet = MakeOutputSet();
    auto snapshotResult = duct::render::CreateFrameSnapshot(
        duct::render::FrameKind::Scene, duct::render::FrameSerial{1}, outputSet, 0.0, 0.0);
    ASSERT_TRUE(snapshotResult.IsOk()) << snapshotResult.GetError().Message();
    auto extract =
        harness.runtime->Extract(snapshotResult.Unwrap(), frameContext, {MakeEcsViewRequest()});
    ASSERT_TRUE(extract.IsErr());
    EXPECT_EQ(extract.GetError().Code(), duct::ErrorCode::InvalidState);
    EXPECT_EQ(harness.runtime->InputState(), duct::render_runtime::FrameInputState::NoActiveInputs);
    EXPECT_TRUE(duct::math::NearlyEqual(
        harness.world.GetComponent<duct::scene::LocalToWorld>(entity.Unwrap())
            .Unwrap()
            .get()
            .matrix,
        before));
    auto published = harness.runtime->ReadPublishedFrame(duct::render::FrameSerial{1},
                                                         duct::render::OutputId{"test.swapchain"});
    EXPECT_TRUE(published.IsErr());
    harness.Shutdown();
}

TEST(RenderRuntimeInstance, ExpiredTokenAndDuplicateExtractDoNotRepublish) {
    SceneRuntimeHarness harness;
    ASSERT_TRUE(harness.CreateRuntime(false));
    auto entity = harness.sceneWorld.CreateEntity();
    ASSERT_TRUE(entity.IsOk()) << entity.GetError().Message();
    harness.world.GetComponent<duct::scene::Transform>(entity.Unwrap()).Unwrap().get().position =
        duct::math::float3{2.0F, 0.0F, 0.0F};

    auto begun = harness.BeginSceneFrame();
    ASSERT_TRUE(begun.IsOk()) << begun.GetError().Message();
    auto [token, snapshot] = std::move(begun).Unwrap();
    ASSERT_TRUE(harness.runtime->BeginFrame(snapshot, token).IsOk());
    ASSERT_TRUE(
        harness.lifecycle->Abort(token, duct::render::FrameAbortReason::ValidationFailed).IsOk());
    duct::render::FrameContext frameContext;
    auto expired = harness.runtime->Extract(snapshot, frameContext, {MakeEcsViewRequest()});
    ASSERT_TRUE(expired.IsErr());
    const auto afterExpired = harness.world.GetComponent<duct::scene::LocalToWorld>(entity.Unwrap())
                                  .Unwrap()
                                  .get()
                                  .matrix;
    EXPECT_TRUE(duct::math::NearlyEqual(afterExpired, duct::math::float4x4::Identity()));
    EXPECT_TRUE(harness.runtime
                    ->ReadPublishedFrame(snapshot.serial, duct::render::OutputId{"test.swapchain"})
                    .IsErr());
    EXPECT_EQ(harness.runtime->InputState(), duct::render_runtime::FrameInputState::AwaitingInputs);

    ASSERT_TRUE(harness.runtime->EndFrame(snapshot.serial, false).IsOk());
    ASSERT_TRUE(harness.lifecycle->RetireFrame(snapshot.serial).IsOk());
    ASSERT_TRUE(harness.lifecycle->CancelUnsubmittedFrame(snapshot.serial).IsOk());

    auto second = harness.BeginSceneFrame();
    ASSERT_TRUE(second.IsOk()) << second.GetError().Message();
    auto [secondToken, secondSnapshot] = std::move(second).Unwrap();
    ASSERT_TRUE(harness.runtime->BeginFrame(secondSnapshot, secondToken).IsOk());
    auto firstExtract =
        harness.runtime->Extract(secondSnapshot, frameContext, {MakeEcsViewRequest()});
    ASSERT_TRUE(firstExtract.IsOk()) << firstExtract.GetError().Message();
    harness.world.GetComponent<duct::scene::Transform>(entity.Unwrap()).Unwrap().get().position =
        duct::math::float3{9.0F, 0.0F, 0.0F};
    auto duplicate = harness.runtime->Extract(secondSnapshot, frameContext, {MakeEcsViewRequest()});
    ASSERT_TRUE(duplicate.IsErr());
    EXPECT_EQ(duplicate.GetError().Code(), duct::ErrorCode::InvalidState);
    auto published = harness.runtime->ReadPublishedFrame(secondSnapshot.serial,
                                                         duct::render::OutputId{"test.swapchain"});
    ASSERT_TRUE(published.IsOk()) << published.GetError().Message();
    EXPECT_TRUE(harness.runtime->EndFrame(secondSnapshot.serial, false).IsOk());
    ASSERT_TRUE(
        harness.lifecycle->Abort(secondToken, duct::render::FrameAbortReason::ValidationFailed)
            .IsOk());
    ASSERT_TRUE(harness.lifecycle->RetireFrame(secondSnapshot.serial).IsOk());
    harness.Shutdown();
}

TEST(RenderRuntimeInstance, DeviceLossInvalidateClearsPublishedFrameWithoutEndFrame) {
    SceneRuntimeHarness harness;
    ASSERT_TRUE(harness.CreateRuntime(true));
    auto begun = harness.BeginSceneFrame();
    ASSERT_TRUE(begun.IsOk()) << begun.GetError().Message();
    auto [token, snapshot] = std::move(begun).Unwrap();
    ASSERT_TRUE(harness.runtime->BeginFrame(snapshot, token).IsOk());
    duct::render::FrameContext frameContext;
    auto request = MakeExternalViewRequest();
    request.environmentFallback = MakePreviewEnvironmentFallback();
    ASSERT_TRUE(harness.runtime->Extract(snapshot, frameContext, {request}).IsOk());
    ASSERT_TRUE(harness.runtime
                    ->ReadPublishedFrame(snapshot.serial, duct::render::OutputId{"test.swapchain"})
                    .IsOk());

    duct::frame_graph::Graph graph;
    auto primary =
        harness.device.GetPresentationTargetInfo(harness.device.PrimaryPresentationTarget());
    ASSERT_TRUE(primary.IsOk()) << primary.GetError().Message();
    const duct::rhi::AcquiredPresentationTarget acquired[]{
        {.target = harness.device.PrimaryPresentationTarget(), .info = primary.Unwrap()},
    };
    auto built = harness.runtime->BuildFrameGraph(
        snapshot, frameContext,
        duct::render_runtime::FrameGraphContext{
            .frameGraph = graph,
            .frameResource = duct::rhi::FrameResourceContext{.frameSlot = 0,
                                                             .framesInFlight = 2,
                                                             .frameSerial = snapshot.serial.value},
            .acquiredPresentationTargets = acquired,
        });
    ASSERT_TRUE(built.IsOk()) << built.GetError().Message();
    ASSERT_TRUE(harness.runtime->GetPublishedDisplayColor(duct::render::OutputId{"test.swapchain"})
                    .has_value());

    harness.runtime->InvalidateFrameInputs();
    EXPECT_EQ(harness.runtime->InputState(), duct::render_runtime::FrameInputState::NoActiveInputs);
    EXPECT_TRUE(harness.runtime
                    ->ReadPublishedFrame(snapshot.serial, duct::render::OutputId{"test.swapchain"})
                    .IsErr());
    EXPECT_EQ(harness.runtime->GetFrameDiagnostics().preparedGeometryCount, 0U);
    EXPECT_EQ(harness.runtime->GetFrameDiagnostics().objectMask.requestedEntityCount, 0U);
    EXPECT_FALSE(harness.runtime->GetPublishedSceneColor(duct::render::OutputId{"test.swapchain"})
                     .has_value());
    EXPECT_FALSE(harness.runtime->GetPublishedSceneDepth(duct::render::OutputId{"test.swapchain"})
                     .has_value());
    EXPECT_FALSE(harness.runtime->GetPublishedDisplayColor(duct::render::OutputId{"test.swapchain"})
                     .has_value());

    ASSERT_TRUE(harness.lifecycle->Abort(token, duct::render::FrameAbortReason::DeviceLost).IsOk());
    ASSERT_TRUE(harness.lifecycle->RetireFrame(snapshot.serial).IsOk());
    harness.Shutdown();
}

TEST(RenderRuntimeInstance, SameExtentIsCapturedOnConsecutiveFrames) {
    SceneRuntimeHarness harness;
    ASSERT_TRUE(harness.CreateRuntime(true));
    duct::render::FrameContext frameContext;
    std::vector<duct::render::FrameSerial> serials;
    for (int i = 0; i < 2; ++i) {
        auto begun = harness.BeginSceneFrame();
        ASSERT_TRUE(begun.IsOk()) << begun.GetError().Message();
        auto [token, snapshot] = std::move(begun).Unwrap();
        ASSERT_TRUE(harness.runtime->BeginFrame(snapshot, token).IsOk());
        auto request = MakeExternalViewRequest();
        request.environmentFallback = MakePreviewEnvironmentFallback();
        auto extract = harness.runtime->Extract(snapshot, frameContext, {request});
        ASSERT_TRUE(extract.IsOk()) << extract.GetError().Message();
        auto published = harness.runtime->ReadPublishedFrame(
            snapshot.serial, duct::render::OutputId{"test.swapchain"});
        ASSERT_TRUE(published.IsOk()) << published.GetError().Message();
        EXPECT_EQ(published.Unwrap().get().view.extent.width, 1280U);
        EXPECT_EQ(published.Unwrap().get().view.extent.height, 720U);
        serials.push_back(snapshot.serial);
        ASSERT_TRUE(harness.runtime->EndFrame(snapshot.serial, false).IsOk());
        ASSERT_TRUE(
            harness.lifecycle->Abort(token, duct::render::FrameAbortReason::ValidationFailed)
                .IsOk());
        ASSERT_TRUE(harness.lifecycle->RetireFrame(snapshot.serial).IsOk());
        ASSERT_TRUE(harness.lifecycle->CancelUnsubmittedFrame(snapshot.serial).IsOk());
    }
    ASSERT_EQ(serials.size(), 2U);
    EXPECT_NE(serials[0].value, serials[1].value);
    harness.Shutdown();
}

// Golden dump of the default Forward CompilePlan, captured through the existing DebugDump path
// (no new golden infrastructure). The default path here is: external camera view, fallback
// environment, no overlay passes, swapchain output. Update this expectation only after confirming
// an approved algorithm/topology change; never by blind re-recording.
constexpr const char* kDefaultForwardDumpGolden = R"(DebugDump
passes:
  [0] scene_color/test.swapchain live
  [1] tonemap/test.swapchain live
resources:
  [0] SceneColor first=0 last=1
  [1] SceneDepth first=0 last=0
  [2] primary_presentation_target/test.swapchain first=1 last=1
barriers:
  resource=0 before=0 reason=pass access transition
  resource=1 before=0 reason=pass access transition
  resource=0 before=1 reason=pass access transition
  resource=2 before=1 reason=pass access transition
  resource=2 before=4294967295 reason=resource final state policy
alias-plan: conservative-no-reuse (Compile is device-free; physical aliasing is decided by the physicalization planner)
  allocation=0 resource=0 aliases=false
  allocation=1 resource=1 aliases=false
)";

TEST(RenderRuntimeInstance, DefaultForwardCompilePlanDebugDumpMatchesGolden) {
    SceneRuntimeHarness harness;
    ASSERT_TRUE(harness.CreateRuntime(true));
    auto begun = harness.BeginSceneFrame();
    ASSERT_TRUE(begun.IsOk()) << begun.GetError().Message();
    auto [token, snapshot] = std::move(begun).Unwrap();
    ASSERT_TRUE(harness.runtime->BeginFrame(snapshot, token).IsOk());
    duct::render::FrameContext frameContext;
    auto request = MakeExternalViewRequest();
    request.environmentFallback = MakePreviewEnvironmentFallback();
    ASSERT_TRUE(harness.runtime->Extract(snapshot, frameContext, {request}).IsOk());

    duct::frame_graph::Graph graph;
    auto primary =
        harness.device.GetPresentationTargetInfo(harness.device.PrimaryPresentationTarget());
    ASSERT_TRUE(primary.IsOk()) << primary.GetError().Message();
    const duct::rhi::AcquiredPresentationTarget acquired[]{
        {.target = harness.device.PrimaryPresentationTarget(), .info = primary.Unwrap()},
    };
    auto built = harness.runtime->BuildFrameGraph(
        snapshot, frameContext,
        duct::render_runtime::FrameGraphContext{
            .frameGraph = graph,
            .frameResource = duct::rhi::FrameResourceContext{.frameSlot = 0,
                                                             .framesInFlight = 2,
                                                             .frameSerial = snapshot.serial.value},
            .acquiredPresentationTargets = acquired,
        });
    ASSERT_TRUE(built.IsOk()) << built.GetError().Message();
    ASSERT_TRUE(graph.Compile().IsOk());

    auto requirement = graph.RequiresTransientPhysicalization();
    ASSERT_TRUE(requirement.IsOk()) << requirement.GetError().Message();
    EXPECT_TRUE(requirement.Unwrap());

    EXPECT_EQ(graph.GetLastDebugDump().text, kDefaultForwardDumpGolden);

    ASSERT_TRUE(harness.runtime->EndFrame(snapshot.serial, false).IsOk());
    ASSERT_TRUE(
        harness.lifecycle->Abort(token, duct::render::FrameAbortReason::ValidationFailed).IsOk());
    ASSERT_TRUE(harness.lifecycle->RetireFrame(snapshot.serial).IsOk());
    ASSERT_TRUE(harness.lifecycle->CancelUnsubmittedFrame(snapshot.serial).IsOk());
    harness.Shutdown();
}

TEST(RenderRuntimeInstance, FallbackReferenceRemainsStableAndShutdownReleasesOnlyItsLease) {
    SceneRuntimeHarness harness;
    ASSERT_TRUE(harness.CreateRuntime(true));
    auto path = harness.assets.GetPath(duct::scene_renderer::kDefaultEnvironmentAssetId);
    ASSERT_TRUE(path.IsOk());
    auto external = harness.resources.Load<duct::resource::EnvironmentResource>(path.Unwrap());
    ASSERT_TRUE(external.IsOk());
    const auto handle = external.Unwrap();
    const auto externalRefs = harness.resources.Get(handle).Unwrap().get().GetRefCount();
    duct::render::FrameContext frameContext;
    std::vector<duct::render::FrameSerial> serials;
    for (int i = 0; i < 8; ++i) {
        auto begun = harness.BeginSceneFrame();
        ASSERT_TRUE(begun.IsOk()) << begun.GetError().Message();
        auto [token, snapshot] = std::move(begun).Unwrap();
        ASSERT_TRUE(harness.runtime->BeginFrame(snapshot, token).IsOk());
        auto request = MakeExternalViewRequest();
        request.environmentFallback = MakePreviewEnvironmentFallback();
        auto extract = harness.runtime->Extract(snapshot, frameContext, {request});
        ASSERT_TRUE(extract.IsOk()) << extract.GetError().Message();
        auto published = harness.runtime->ReadPublishedFrame(
            snapshot.serial, duct::render::OutputId{"test.swapchain"});
        ASSERT_TRUE(published.IsOk()) << published.GetError().Message();
        EXPECT_EQ(published.Unwrap().get().view.extent.width, 1280U);
        EXPECT_EQ(published.Unwrap().get().view.extent.height, 720U);
        ASSERT_TRUE(harness.resources.Get(handle).IsOk());
        EXPECT_EQ(harness.resources.Get(handle).Unwrap().get().GetRefCount(), externalRefs + 1);
        serials.push_back(snapshot.serial);
        ASSERT_TRUE(harness.runtime->EndFrame(snapshot.serial, false).IsOk());
        ASSERT_TRUE(
            harness.lifecycle->Abort(token, duct::render::FrameAbortReason::ValidationFailed)
                .IsOk());
        ASSERT_TRUE(harness.lifecycle->RetireFrame(snapshot.serial).IsOk());
        ASSERT_TRUE(harness.lifecycle->CancelUnsubmittedFrame(snapshot.serial).IsOk());
    }
    ASSERT_EQ(serials.size(), 8U);
    EXPECT_NE(serials[0].value, serials[1].value);
    harness.Shutdown();
    ASSERT_TRUE(harness.resources.Get(handle).IsOk());
    EXPECT_EQ(harness.resources.Get(handle).Unwrap().get().GetRefCount(), externalRefs);
    EXPECT_TRUE(harness.resources.Unload(handle).IsOk());
}

TEST(RenderRuntimeInstance, EcsAndExternalCameraAspectDoNotStealEachOther) {
    SceneRuntimeHarness ecsHarness;
    ASSERT_TRUE(ecsHarness.CreateRuntime(false));
    auto cameraEntity = ecsHarness.sceneWorld.CreateEntity();
    ASSERT_TRUE(cameraEntity.IsOk()) << cameraEntity.GetError().Message();
    auto& camera =
        ecsHarness.world.AddComponent<duct::camera::CameraComponent>(cameraEntity.Unwrap())
            .Unwrap()
            .get();
    camera.active = true;
    camera.projection = duct::camera::ProjectionType::Perspective;
    camera.fovY = duct::math::kPi / 4.0F;
    camera.nearPlane = 0.1F;
    camera.farPlane = 1000.0F;
    ecsHarness.world.SetSingleton<duct::scene::Viewport>(duct::scene::Viewport{2.0F});

    auto begun = ecsHarness.BeginSceneFrame();
    ASSERT_TRUE(begun.IsOk()) << begun.GetError().Message();
    auto [token, snapshot] = std::move(begun).Unwrap();
    ASSERT_TRUE(ecsHarness.runtime->BeginFrame(snapshot, token).IsOk());
    duct::render::FrameContext frameContext;
    ASSERT_TRUE(ecsHarness.runtime->Extract(snapshot, frameContext, {MakeEcsViewRequest()}).IsOk());
    auto published = ecsHarness.runtime->ReadPublishedFrame(
        snapshot.serial, duct::render::OutputId{"test.swapchain"});
    ASSERT_TRUE(published.IsOk()) << published.GetError().Message();
    const float ecsAspect = 1280.0F / 720.0F;
    EXPECT_NEAR(ecsHarness.world.GetSingleton<duct::scene::Viewport>().Unwrap().get().aspectRatio,
                ecsAspect, 1.0e-5F);
    EXPECT_NEAR(published.Unwrap().get().view.camera.projectionMatrix.m[1][1] /
                    published.Unwrap().get().view.camera.projectionMatrix.m[0][0],
                -ecsAspect, 1.0e-3F);
    ASSERT_TRUE(ecsHarness.runtime->EndFrame(snapshot.serial, false).IsOk());
    ASSERT_TRUE(ecsHarness.lifecycle->Abort(token, duct::render::FrameAbortReason::ValidationFailed)
                    .IsOk());
    ASSERT_TRUE(ecsHarness.lifecycle->RetireFrame(snapshot.serial).IsOk());
    ecsHarness.Shutdown();

    SceneRuntimeHarness externalHarness;
    ASSERT_TRUE(externalHarness.CreateRuntime(true));
    externalHarness.world.SetSingleton<duct::scene::Viewport>(duct::scene::Viewport{3.0F});
    auto externalBegun = externalHarness.BeginSceneFrame();
    ASSERT_TRUE(externalBegun.IsOk()) << externalBegun.GetError().Message();
    auto [externalToken, externalSnapshot] = std::move(externalBegun).Unwrap();
    ASSERT_TRUE(externalHarness.runtime->BeginFrame(externalSnapshot, externalToken).IsOk());
    auto externalView = MakeActiveCameraView();
    externalView.projectionMatrix = duct::math::float4x4::Identity();
    externalView.projectionMatrix.m[0][0] = 1.0F;
    externalView.projectionMatrix.m[1][1] = -0.5F;
    auto request = MakeExternalViewRequest(externalView);
    request.environmentFallback = MakePreviewEnvironmentFallback();
    ASSERT_TRUE(externalHarness.runtime->Extract(externalSnapshot, frameContext, {request}).IsOk());
    EXPECT_NEAR(
        externalHarness.world.GetSingleton<duct::scene::Viewport>().Unwrap().get().aspectRatio,
        3.0F, 1.0e-5F);
    auto externalPublished = externalHarness.runtime->ReadPublishedFrame(
        externalSnapshot.serial, duct::render::OutputId{"test.swapchain"});
    ASSERT_TRUE(externalPublished.IsOk()) << externalPublished.GetError().Message();
    EXPECT_NEAR(externalPublished.Unwrap().get().view.camera.projectionMatrix.m[1][1], -0.5F,
                1.0e-5F);
    ASSERT_TRUE(externalHarness.runtime->EndFrame(externalSnapshot.serial, false).IsOk());
    ASSERT_TRUE(externalHarness.lifecycle
                    ->Abort(externalToken, duct::render::FrameAbortReason::ValidationFailed)
                    .IsOk());
    ASSERT_TRUE(externalHarness.lifecycle->RetireFrame(externalSnapshot.serial).IsOk());
    externalHarness.Shutdown();
}

TEST(RenderRuntimeInstance, SceneEnvironmentWinsAndErrorIsNotMaskedByFallback) {
    SceneRuntimeHarness harness;
    ASSERT_TRUE(harness.CreateRuntime(true));
    auto environmentPath = harness.assets.GetPath(duct::scene_renderer::kDefaultEnvironmentAssetId);
    ASSERT_TRUE(environmentPath.IsOk()) << environmentPath.GetError().Message();
    ASSERT_TRUE(
        harness.resources.Load<duct::resource::EnvironmentResource>(environmentPath.Unwrap())
            .IsOk());
    auto envEntity = harness.sceneWorld.CreateEntity();
    ASSERT_TRUE(envEntity.IsOk()) << envEntity.GetError().Message();
    auto& environment =
        harness.world.AddComponent<duct::scene::EnvironmentComponent>(envEntity.Unwrap())
            .Unwrap()
            .get();
    environment.environment.assetId = duct::scene_renderer::kDefaultEnvironmentAssetId;
    environment.isActive = true;

    auto begun = harness.BeginSceneFrame();
    ASSERT_TRUE(begun.IsOk()) << begun.GetError().Message();
    auto [token, snapshot] = std::move(begun).Unwrap();
    ASSERT_TRUE(harness.runtime->BeginFrame(snapshot, token).IsOk());
    duct::render::FrameContext frameContext;
    auto request = MakeExternalViewRequest();
    request.clearColor = MakePreviewClearColor();
    request.environmentFallback = MakePreviewEnvironmentFallback();
    ASSERT_TRUE(harness.runtime->Extract(snapshot, frameContext, {request}).IsOk());
    auto published = harness.runtime->ReadPublishedFrame(snapshot.serial,
                                                         duct::render::OutputId{"test.swapchain"});
    ASSERT_TRUE(published.IsOk()) << published.GetError().Message();
    EXPECT_FALSE(published.Unwrap().get().scene.environment.usedFallback);
    EXPECT_TRUE(published.Unwrap().get().scene.environment.drawSkybox);
    ASSERT_TRUE(harness.runtime->EndFrame(snapshot.serial, false).IsOk());
    ASSERT_TRUE(
        harness.lifecycle->Abort(token, duct::render::FrameAbortReason::ValidationFailed).IsOk());
    ASSERT_TRUE(harness.lifecycle->RetireFrame(snapshot.serial).IsOk());
    ASSERT_TRUE(harness.lifecycle->CancelUnsubmittedFrame(snapshot.serial).IsOk());

    auto secondEnv = harness.sceneWorld.CreateEntity();
    ASSERT_TRUE(secondEnv.IsOk()) << secondEnv.GetError().Message();
    auto& extra = harness.world.AddComponent<duct::scene::EnvironmentComponent>(secondEnv.Unwrap())
                      .Unwrap()
                      .get();
    extra.environment.assetId = duct::scene_renderer::kDefaultEnvironmentAssetId;
    extra.isActive = true;
    auto errorFrame = harness.BeginSceneFrame();
    ASSERT_TRUE(errorFrame.IsOk()) << errorFrame.GetError().Message();
    auto [errorToken, errorSnapshot] = std::move(errorFrame).Unwrap();
    ASSERT_TRUE(harness.runtime->BeginFrame(errorSnapshot, errorToken).IsOk());
    auto masked = harness.runtime->Extract(errorSnapshot, frameContext, {request});
    ASSERT_TRUE(masked.IsErr());
    EXPECT_TRUE(
        harness.runtime
            ->ReadPublishedFrame(errorSnapshot.serial, duct::render::OutputId{"test.swapchain"})
            .IsErr());
    ASSERT_TRUE(harness.runtime->EndFrame(errorSnapshot.serial, false).IsOk());
    ASSERT_TRUE(
        harness.lifecycle->Abort(errorToken, duct::render::FrameAbortReason::ValidationFailed)
            .IsOk());
    ASSERT_TRUE(harness.lifecycle->RetireFrame(errorSnapshot.serial).IsOk());
    harness.Shutdown();
}

TEST(RenderRuntimeInstance, UnloadedSceneEnvironmentIsNotLoadedByCaptureOrReplacedByFallback) {
    SceneRuntimeHarness harness;
    ASSERT_TRUE(harness.CreateRuntime(true));
    auto entity = harness.sceneWorld.CreateEntity();
    ASSERT_TRUE(entity.IsOk()) << entity.GetError().Message();
    auto environment =
        harness.world.AddComponent<duct::scene::EnvironmentComponent>(entity.Unwrap());
    ASSERT_TRUE(environment.IsOk()) << environment.GetError().Message();
    environment.Unwrap().get().environment.assetId =
        duct::scene_renderer::kDefaultEnvironmentAssetId;
    environment.Unwrap().get().isActive = true;
    auto path = harness.assets.GetPath(duct::scene_renderer::kDefaultEnvironmentAssetId);
    ASSERT_TRUE(path.IsOk()) << path.GetError().Message();
    ASSERT_TRUE(
        harness.resources.FindLoaded<duct::resource::EnvironmentResource>(path.Unwrap()).IsErr());

    auto begun = harness.BeginSceneFrame();
    ASSERT_TRUE(begun.IsOk()) << begun.GetError().Message();
    auto [token, snapshot] = std::move(begun).Unwrap();
    ASSERT_TRUE(harness.runtime->BeginFrame(snapshot, token).IsOk());
    duct::render::FrameContext context;
    auto request = MakeExternalViewRequest();
    request.environmentFallback = MakePreviewEnvironmentFallback();
    EXPECT_TRUE(harness.runtime->Extract(snapshot, context, {request}).IsErr());
    EXPECT_TRUE(harness.runtime
                    ->ReadPublishedFrame(snapshot.serial, duct::render::OutputId{"test.swapchain"})
                    .IsErr());
    EXPECT_TRUE(
        harness.resources.FindLoaded<duct::resource::EnvironmentResource>(path.Unwrap()).IsErr());
    ASSERT_TRUE(harness.runtime->EndFrame(snapshot.serial, false).IsOk());
    ASSERT_TRUE(
        harness.lifecycle->Abort(token, duct::render::FrameAbortReason::ValidationFailed).IsOk());
    ASSERT_TRUE(harness.lifecycle->RetireFrame(snapshot.serial).IsOk());
    harness.Shutdown();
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

TEST(RenderRuntimeInstance, CameraSourceIsChosenByEachFrameRequest) {
    SceneRuntimeHarness harness;
    ASSERT_TRUE(harness.CreateRuntime(true));
    auto begun = harness.BeginSceneFrame();
    ASSERT_TRUE(begun.IsOk()) << begun.GetError().Message();
    auto [token, snapshot] = std::move(begun).Unwrap();
    ASSERT_TRUE(harness.runtime->BeginFrame(snapshot, token).IsOk());
    duct::render::FrameContext frameContext;
    auto request = MakeExternalViewRequest();
    request.environmentFallback = MakePreviewEnvironmentFallback();
    ASSERT_TRUE(harness.runtime->Extract(snapshot, frameContext, {request}).IsOk());
    ASSERT_TRUE(harness.runtime->EndFrame(snapshot.serial, false).IsOk());
    ASSERT_TRUE(
        harness.lifecycle->Abort(token, duct::render::FrameAbortReason::ValidationFailed).IsOk());
    ASSERT_TRUE(harness.lifecycle->RetireFrame(snapshot.serial).IsOk());
    ASSERT_TRUE(harness.lifecycle->CancelUnsubmittedFrame(snapshot.serial).IsOk());

    auto second = harness.BeginSceneFrame();
    ASSERT_TRUE(second.IsOk()) << second.GetError().Message();
    auto [secondToken, secondSnapshot] = std::move(second).Unwrap();
    ASSERT_TRUE(harness.runtime->BeginFrame(secondSnapshot, secondToken).IsOk());
    auto ecsRequest = MakeEcsViewRequest();
    ecsRequest.environmentFallback = MakePreviewEnvironmentFallback();
    ASSERT_TRUE(harness.runtime->Extract(secondSnapshot, frameContext, {ecsRequest}).IsOk());
    auto published = harness.runtime->ReadPublishedFrame(secondSnapshot.serial,
                                                         duct::render::OutputId{"test.swapchain"});
    ASSERT_TRUE(published.IsOk());
    EXPECT_FALSE(published.Unwrap().get().view.camera.hasActiveCamera);
    ASSERT_TRUE(harness.runtime->EndFrame(secondSnapshot.serial, false).IsOk());
    ASSERT_TRUE(
        harness.lifecycle->Abort(secondToken, duct::render::FrameAbortReason::ValidationFailed)
            .IsOk());
    ASSERT_TRUE(harness.lifecycle->RetireFrame(secondSnapshot.serial).IsOk());
    harness.Shutdown();
}

TEST(RenderRuntimeInstance, SequentialViewsDoNotLeakVisibilityAndPublishedMatricesStayFrozen) {
    SceneRuntimeHarness harness;
    ASSERT_TRUE(harness.CreateRuntime(false));
    MountPreviewSampleAssets(harness.vfs, harness.assets);
    auto bootstrap = duct::tests::rendering::BootstrapPreviewSampleScene(
        harness.world, harness.sceneWorld, harness.assets, harness.resources);
    ASSERT_TRUE(bootstrap.IsOk()) << bootstrap.GetError().Message();

    auto begun = harness.BeginSceneFrame();
    ASSERT_TRUE(begun.IsOk()) << begun.GetError().Message();
    auto [token, snapshot] = std::move(begun).Unwrap();
    ASSERT_TRUE(harness.runtime->BeginFrame(snapshot, token).IsOk());
    duct::render::FrameContext frameContext;
    ASSERT_TRUE(harness.runtime->Extract(snapshot, frameContext, {MakeEcsViewRequest()}).IsOk());
    auto firstPublished = harness.runtime->ReadPublishedFrame(
        snapshot.serial, duct::render::OutputId{"test.swapchain"});
    ASSERT_TRUE(firstPublished.IsOk()) << firstPublished.GetError().Message();
    ASSERT_FALSE(firstPublished.Unwrap().get().visibility.items.GetItems().empty());
    const auto frozenMatrix =
        firstPublished.Unwrap().get().visibility.items.GetItems().front().worldFromLocal;
    bool markedDirty = true;
    harness.world.ForEachEntityWith<duct::scene::MeshRenderer, duct::scene::Transform>(
        [&](duct::ecs::EntityHandle entity, const duct::scene::MeshRenderer&,
            duct::scene::Transform& transform) {
            transform.position = duct::math::float3{0.5F, 0.0F, 0.0F};
            if (duct::scene::MarkTransformDirty(harness.world, entity).IsErr()) {
                markedDirty = false;
            }
        });
    ASSERT_TRUE(markedDirty);
    auto stillFrozen = harness.runtime->ReadPublishedFrame(
        snapshot.serial, duct::render::OutputId{"test.swapchain"});
    ASSERT_TRUE(stillFrozen.IsOk()) << stillFrozen.GetError().Message();
    EXPECT_TRUE(duct::math::NearlyEqual(
        stillFrozen.Unwrap().get().visibility.items.GetItems().front().worldFromLocal,
        frozenMatrix));
    ASSERT_TRUE(harness.runtime->EndFrame(snapshot.serial, false).IsOk());
    ASSERT_TRUE(
        harness.lifecycle->Abort(token, duct::render::FrameAbortReason::ValidationFailed).IsOk());
    ASSERT_TRUE(harness.lifecycle->RetireFrame(snapshot.serial).IsOk());
    ASSERT_TRUE(harness.lifecycle->CancelUnsubmittedFrame(snapshot.serial).IsOk());

    auto second = harness.BeginSceneFrame();
    ASSERT_TRUE(second.IsOk()) << second.GetError().Message();
    auto [secondToken, secondSnapshot] = std::move(second).Unwrap();
    ASSERT_TRUE(harness.runtime->BeginFrame(secondSnapshot, secondToken).IsOk());
    ASSERT_TRUE(
        harness.runtime->Extract(secondSnapshot, frameContext, {MakeEcsViewRequest()}).IsOk());
    EXPECT_TRUE(harness.runtime
                    ->ReadPublishedFrame(snapshot.serial, duct::render::OutputId{"test.swapchain"})
                    .IsErr());
    auto secondPublished = harness.runtime->ReadPublishedFrame(
        secondSnapshot.serial, duct::render::OutputId{"test.swapchain"});
    ASSERT_TRUE(secondPublished.IsOk()) << secondPublished.GetError().Message();
    ASSERT_FALSE(secondPublished.Unwrap().get().visibility.items.GetItems().empty());
    EXPECT_FALSE(duct::math::NearlyEqual(
        secondPublished.Unwrap().get().visibility.items.GetItems().front().worldFromLocal,
        frozenMatrix));
    EXPECT_EQ(harness.runtime->InputState(), duct::render_runtime::FrameInputState::Prepared);
    ASSERT_TRUE(harness.runtime->EndFrame(secondSnapshot.serial, false).IsOk());
    ASSERT_TRUE(
        harness.lifecycle->Abort(secondToken, duct::render::FrameAbortReason::ValidationFailed)
            .IsOk());
    ASSERT_TRUE(harness.lifecycle->RetireFrame(secondSnapshot.serial).IsOk());
    harness.Shutdown();
}

TEST(RenderRuntimeInstance, FailedCaptureDoesNotPublishPartialFrame) {
    SceneRuntimeHarness harness;
    ASSERT_TRUE(harness.CreateRuntime(true));
    auto first = harness.sceneWorld.CreateEntity();
    auto second = harness.sceneWorld.CreateEntity();
    ASSERT_TRUE(first.IsOk()) << first.GetError().Message();
    ASSERT_TRUE(second.IsOk()) << second.GetError().Message();
    harness.world.AddComponent<duct::scene::EnvironmentComponent>(first.Unwrap())
        .Unwrap()
        .get()
        .environment.assetId = duct::scene_renderer::kDefaultEnvironmentAssetId;
    harness.world.AddComponent<duct::scene::EnvironmentComponent>(second.Unwrap())
        .Unwrap()
        .get()
        .environment.assetId = duct::scene_renderer::kDefaultEnvironmentAssetId;

    auto begun = harness.BeginSceneFrame();
    ASSERT_TRUE(begun.IsOk()) << begun.GetError().Message();
    auto [token, snapshot] = std::move(begun).Unwrap();
    ASSERT_TRUE(harness.runtime->BeginFrame(snapshot, token).IsOk());
    duct::render::FrameContext frameContext;
    auto request = MakeExternalViewRequest();
    request.environmentFallback = MakePreviewEnvironmentFallback();
    auto extract = harness.runtime->Extract(snapshot, frameContext, {request});
    ASSERT_TRUE(extract.IsErr());
    EXPECT_TRUE(harness.runtime
                    ->ReadPublishedFrame(snapshot.serial, duct::render::OutputId{"test.swapchain"})
                    .IsErr());
    EXPECT_EQ(harness.runtime->InputState(), duct::render_runtime::FrameInputState::Failed);
    ASSERT_TRUE(harness.runtime->EndFrame(snapshot.serial, false).IsOk());
    ASSERT_TRUE(
        harness.lifecycle->Abort(token, duct::render::FrameAbortReason::ValidationFailed).IsOk());
    ASSERT_TRUE(harness.lifecycle->RetireFrame(snapshot.serial).IsOk());
    harness.Shutdown();
}

TEST(RenderRuntimeInstance, NoActiveCameraSkipsGeometryResourceResolution) {
    SceneRuntimeHarness harness;
    ASSERT_TRUE(harness.CreateRuntime(false));
    MountPreviewSampleAssets(harness.vfs, harness.assets);
    auto bootstrap = duct::tests::rendering::BootstrapPreviewSampleScene(
        harness.world, harness.sceneWorld, harness.assets, harness.resources);
    ASSERT_TRUE(bootstrap.IsOk()) << bootstrap.GetError().Message();

    harness.world.ForEachEntityWith<duct::scene::MeshRenderer>(
        [](duct::ecs::EntityHandle, duct::scene::MeshRenderer& mesh) {
            ASSERT_FALSE(mesh.materials.empty());
            ASSERT_FALSE(mesh.materials.front().assetId.IsNull());
            mesh.meshRef = {};
            mesh.meshRef.assetId = mesh.materials.front().assetId;
        });

    auto begun = harness.BeginSceneFrame();
    ASSERT_TRUE(begun.IsOk()) << begun.GetError().Message();
    auto [token, snapshot] = std::move(begun).Unwrap();
    ASSERT_TRUE(harness.runtime->BeginFrame(snapshot, token).IsOk());
    duct::render::FrameContext frameContext;
    duct::scene::CameraView emptyView;
    emptyView.hasActiveCamera = false;
    auto request = MakeExternalViewRequest(emptyView);
    request.environmentFallback = MakePreviewEnvironmentFallback();
    auto extract = harness.runtime->Extract(snapshot, frameContext, {request});
    ASSERT_TRUE(extract.IsOk()) << extract.GetError().Message();
    EXPECT_EQ(harness.runtime->GetFrameDiagnostics().preparedGeometryCount, 0U);
    auto published = harness.runtime->ReadPublishedFrame(snapshot.serial,
                                                         duct::render::OutputId{"test.swapchain"});
    ASSERT_TRUE(published.IsOk()) << published.GetError().Message();
    EXPECT_FALSE(published.Unwrap().get().view.camera.hasActiveCamera);
    EXPECT_EQ(harness.runtime->GetFrameDiagnostics().allowedNoEnvironmentUseCount, 0U);
    ASSERT_TRUE(harness.runtime->EndFrame(snapshot.serial, false).IsOk());
    ASSERT_TRUE(
        harness.lifecycle->Abort(token, duct::render::FrameAbortReason::ValidationFailed).IsOk());
    ASSERT_TRUE(harness.lifecycle->RetireFrame(snapshot.serial).IsOk());
    harness.Shutdown();
}

TEST(RenderRuntimeInstance, FrameDiagnosticsCarryForwardResidencyCounters) {
    SceneRuntimeHarness harness;
    ASSERT_TRUE(harness.CreateRuntime(false));
    MountPreviewSampleAssets(harness.vfs, harness.assets);
    auto bootstrap = duct::tests::rendering::BootstrapPreviewSampleScene(
        harness.world, harness.sceneWorld, harness.assets, harness.resources);
    ASSERT_TRUE(bootstrap.IsOk()) << bootstrap.GetError().Message();

    auto begun = harness.BeginSceneFrame();
    ASSERT_TRUE(begun.IsOk()) << begun.GetError().Message();
    auto [token, snapshot] = std::move(begun).Unwrap();
    ASSERT_TRUE(harness.runtime->BeginFrame(snapshot, token).IsOk());
    duct::render::FrameContext frameContext;
    ASSERT_TRUE(harness.runtime->Extract(snapshot, frameContext, {MakeEcsViewRequest()}).IsOk());

    const auto diagnostics = harness.runtime->GetFrameDiagnostics();
    EXPECT_GE(diagnostics.residency.current.meshCount, 1U);
    EXPECT_GT(diagnostics.residency.current.residentBytes, 0U);

    ASSERT_TRUE(harness.runtime->EndFrame(snapshot.serial, false).IsOk());
    ASSERT_TRUE(
        harness.lifecycle->Abort(token, duct::render::FrameAbortReason::ValidationFailed).IsOk());
    ASSERT_TRUE(harness.lifecycle->RetireFrame(snapshot.serial).IsOk());
    harness.Shutdown();
}

TEST(RenderRuntimeInstance, ProductExtractUpdatesWorldTransformsOnce) {
    SceneRuntimeHarness harness;
    ASSERT_TRUE(harness.CreateRuntime(false));
    auto entity = harness.sceneWorld.CreateEntity();
    ASSERT_TRUE(entity.IsOk()) << entity.GetError().Message();
    harness.world.GetComponent<duct::scene::Transform>(entity.Unwrap()).Unwrap().get().position =
        duct::math::float3{5.0F, 0.0F, 0.0F};

    auto begun = harness.BeginSceneFrame();
    ASSERT_TRUE(begun.IsOk()) << begun.GetError().Message();
    auto [token, snapshot] = std::move(begun).Unwrap();
    ASSERT_TRUE(harness.runtime->BeginFrame(snapshot, token).IsOk());
    duct::render::FrameContext frameContext;
    ASSERT_TRUE(harness.runtime->Extract(snapshot, frameContext, {MakeEcsViewRequest()}).IsOk());
    const auto afterExtract = harness.world.GetComponent<duct::scene::LocalToWorld>(entity.Unwrap())
                                  .Unwrap()
                                  .get()
                                  .matrix;
    EXPECT_NEAR(afterExtract.GetTranslation().x, 5.0F, 1.0e-4F);

    harness.world.GetComponent<duct::scene::Transform>(entity.Unwrap()).Unwrap().get().position =
        duct::math::float3{8.0F, 0.0F, 0.0F};
    EXPECT_NEAR(harness.world.GetComponent<duct::scene::LocalToWorld>(entity.Unwrap())
                    .Unwrap()
                    .get()
                    .matrix.GetTranslation()
                    .x,
                5.0F, 1.0e-4F);
    ASSERT_TRUE(harness.runtime->EndFrame(snapshot.serial, false).IsOk());
    ASSERT_TRUE(
        harness.lifecycle->Abort(token, duct::render::FrameAbortReason::ValidationFailed).IsOk());
    ASSERT_TRUE(harness.lifecycle->RetireFrame(snapshot.serial).IsOk());
    harness.Shutdown();
}

TEST(RenderRuntimeInstance, RejectsMismatchedExtentAndIllegalBeginFramePreservesActiveInputs) {
    SceneRuntimeHarness harness;
    ASSERT_TRUE(harness.CreateRuntime(false));
    auto begun = harness.BeginSceneFrame();
    ASSERT_TRUE(begun.IsOk()) << begun.GetError().Message();
    auto [token, snapshot] = std::move(begun).Unwrap();
    ASSERT_TRUE(harness.runtime->BeginFrame(snapshot, token).IsOk());
    EXPECT_EQ(harness.runtime->InputState(), duct::render_runtime::FrameInputState::AwaitingInputs);
    auto duplicateBegin = harness.runtime->BeginFrame(snapshot, token);
    ASSERT_TRUE(duplicateBegin.IsErr());
    EXPECT_EQ(harness.runtime->InputState(), duct::render_runtime::FrameInputState::AwaitingInputs);

    duct::render::FrameContext frameContext;
    auto mismatched =
        harness.runtime->Extract(snapshot, frameContext, {MakeEcsViewRequest(640, 360)});
    ASSERT_TRUE(mismatched.IsErr());
    EXPECT_NE(std::string(mismatched.GetError().Message()).find("extent"), std::string::npos);
    EXPECT_EQ(harness.runtime->InputState(), duct::render_runtime::FrameInputState::AwaitingInputs);
    ASSERT_TRUE(harness.runtime->Extract(snapshot, frameContext, {MakeEcsViewRequest()}).IsOk());
    ASSERT_TRUE(harness.runtime->EndFrame(snapshot.serial, false).IsOk());
    ASSERT_TRUE(
        harness.lifecycle->Abort(token, duct::render::FrameAbortReason::ValidationFailed).IsOk());
    ASSERT_TRUE(harness.lifecycle->RetireFrame(snapshot.serial).IsOk());
    harness.Shutdown();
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

TEST(RenderRuntimeInstance, ObjectMaskRequestIsCopiedBeforeExtract) {
    SceneRuntimeHarness harness;
    ASSERT_TRUE(harness.CreateRuntime(true));
    auto begun = harness.BeginSceneFrame();
    ASSERT_TRUE(begun.IsOk()) << begun.GetError().Message();
    auto [token, snapshot] = std::move(begun).Unwrap();
    ASSERT_TRUE(harness.runtime->BeginFrame(snapshot, token).IsOk());
    duct::render::FrameContext frameContext;
    auto request = MakeExternalViewRequest();
    request.environmentFallback = MakePreviewEnvironmentFallback();
    request.objectMask.selectedSceneEntityIds = {duct::core::SceneEntityId{10, 20}};
    auto extract = harness.runtime->Extract(snapshot, frameContext, {request});
    request.objectMask.selectedSceneEntityIds.clear();
    ASSERT_TRUE(extract.IsOk()) << extract.GetError().Message();
    EXPECT_EQ(harness.runtime->GetFrameDiagnostics().objectMask.requestedEntityCount, 1U);
    ASSERT_TRUE(harness.runtime->EndFrame(snapshot.serial, false).IsOk());
    ASSERT_TRUE(
        harness.lifecycle->Abort(token, duct::render::FrameAbortReason::ValidationFailed).IsOk());
    ASSERT_TRUE(harness.lifecycle->RetireFrame(snapshot.serial).IsOk());
    harness.Shutdown();
}

TEST(RenderRuntimeInstance, FailedBuildClearsObjectMaskRequest) {
    SceneRuntimeHarness harness;
    ASSERT_TRUE(harness.CreateRuntime(true));
    auto begun = harness.BeginSceneFrame();
    ASSERT_TRUE(begun.IsOk()) << begun.GetError().Message();
    auto [token, snapshot] = std::move(begun).Unwrap();
    ASSERT_TRUE(harness.runtime->BeginFrame(snapshot, token).IsOk());
    duct::render::FrameContext frameContext;
    auto request = MakeExternalViewRequest();
    request.environmentFallback = MakePreviewEnvironmentFallback();
    request.objectMask.selectedSceneEntityIds = {duct::core::SceneEntityId{10, 20}};
    ASSERT_TRUE(harness.runtime->Extract(snapshot, frameContext, {request}).IsOk());
    EXPECT_EQ(harness.runtime->GetFrameDiagnostics().objectMask.requestedEntityCount, 1U);

    duct::frame_graph::Graph graph;
    auto failedBuild = harness.runtime->BuildFrameGraph(snapshot, frameContext,
                                                        duct::render_runtime::FrameGraphContext{
                                                            .frameGraph = graph,
                                                        });
    ASSERT_TRUE(failedBuild.IsErr());
    EXPECT_EQ(harness.runtime->GetFrameDiagnostics().objectMask.requestedEntityCount, 0U);

    ASSERT_TRUE(harness.runtime->EndFrame(snapshot.serial, false).IsOk());
    ASSERT_TRUE(
        harness.lifecycle->Abort(token, duct::render::FrameAbortReason::ValidationFailed).IsOk());
    ASSERT_TRUE(harness.lifecycle->RetireFrame(snapshot.serial).IsOk());
    ASSERT_TRUE(harness.lifecycle->CancelUnsubmittedFrame(snapshot.serial).IsOk());

    auto nextBegun = harness.BeginSceneFrame();
    ASSERT_TRUE(nextBegun.IsOk()) << nextBegun.GetError().Message();
    auto [nextToken, nextSnapshot] = std::move(nextBegun).Unwrap();
    ASSERT_TRUE(harness.runtime->BeginFrame(nextSnapshot, nextToken).IsOk());
    auto emptyRequest = MakeExternalViewRequest();
    emptyRequest.environmentFallback = MakePreviewEnvironmentFallback();
    ASSERT_TRUE(harness.runtime->Extract(nextSnapshot, frameContext, {emptyRequest}).IsOk());
    EXPECT_EQ(harness.runtime->GetFrameDiagnostics().objectMask.requestedEntityCount, 0U);
    ASSERT_TRUE(harness.runtime->EndFrame(nextSnapshot.serial, false).IsOk());
    ASSERT_TRUE(
        harness.lifecycle->Abort(nextToken, duct::render::FrameAbortReason::ValidationFailed)
            .IsOk());
    ASSERT_TRUE(harness.lifecycle->RetireFrame(nextSnapshot.serial).IsOk());
    harness.Shutdown();
}

TEST(RenderRuntimeInstance, ExtractRejectsUnknownOutputIdWithoutConsumingFrame) {
    SceneRuntimeHarness harness;
    ASSERT_TRUE(harness.CreateRuntime(false));
    auto begun = harness.BeginSceneFrame();
    ASSERT_TRUE(begun.IsOk()) << begun.GetError().Message();
    auto [token, snapshot] = std::move(begun).Unwrap();
    ASSERT_TRUE(harness.runtime->BeginFrame(snapshot, token).IsOk());

    duct::render::FrameContext frameContext;
    auto unknownOutput = MakeEcsViewRequest();
    unknownOutput.outputId = duct::render::OutputId{"scene.unknown"};
    auto rejected = harness.runtime->Extract(snapshot, frameContext, {unknownOutput});
    ASSERT_TRUE(rejected.IsErr());
    EXPECT_EQ(rejected.GetError().Code(), duct::ErrorCode::InvalidData);
    EXPECT_NE(std::string(rejected.GetError().Message()).find("not in the active snapshot"),
              std::string::npos);
    EXPECT_EQ(harness.runtime->InputState(), duct::render_runtime::FrameInputState::AwaitingInputs)
        << "a rejected output id must leave the frame available for a corrected request";

    ASSERT_TRUE(harness.runtime->Extract(snapshot, frameContext, {MakeEcsViewRequest()}).IsOk())
        << "the corrected request must still consume the same frame";
    ASSERT_TRUE(harness.runtime->EndFrame(snapshot.serial, false).IsOk());
    ASSERT_TRUE(
        harness.lifecycle->Abort(token, duct::render::FrameAbortReason::ValidationFailed).IsOk());
    ASSERT_TRUE(harness.lifecycle->RetireFrame(snapshot.serial).IsOk());
    harness.Shutdown();
}

TEST(RenderRuntimeInstance, BeginFrameRejectsExpiredTokenAndNextFrameStillBegins) {
    SceneRuntimeHarness harness;
    ASSERT_TRUE(harness.CreateRuntime(false));
    auto begun = harness.BeginSceneFrame();
    ASSERT_TRUE(begun.IsOk()) << begun.GetError().Message();
    auto [token, snapshot] = std::move(begun).Unwrap();
    ASSERT_TRUE(
        harness.lifecycle->Abort(token, duct::render::FrameAbortReason::ValidationFailed).IsOk());

    auto stale = harness.runtime->BeginFrame(snapshot, token);
    ASSERT_TRUE(stale.IsErr());
    EXPECT_EQ(stale.GetError().Code(), duct::ErrorCode::InvalidState);
    EXPECT_EQ(harness.runtime->InputState(), duct::render_runtime::FrameInputState::NoActiveInputs)
        << "a rejected stale token must not occupy the input slot";

    ASSERT_TRUE(harness.lifecycle->RetireFrame(snapshot.serial).IsOk());
    ASSERT_TRUE(harness.lifecycle->CancelUnsubmittedFrame(snapshot.serial).IsOk());

    auto next = harness.BeginSceneFrame();
    ASSERT_TRUE(next.IsOk()) << next.GetError().Message();
    auto [nextToken, nextSnapshot] = std::move(next).Unwrap();
    ASSERT_TRUE(harness.runtime->BeginFrame(nextSnapshot, nextToken).IsOk());
    duct::render::FrameContext frameContext;
    ASSERT_TRUE(
        harness.runtime->Extract(nextSnapshot, frameContext, {MakeEcsViewRequest()}).IsOk());
    ASSERT_TRUE(harness.runtime->EndFrame(nextSnapshot.serial, false).IsOk());
    ASSERT_TRUE(
        harness.lifecycle->Abort(nextToken, duct::render::FrameAbortReason::ValidationFailed)
            .IsOk());
    ASSERT_TRUE(harness.lifecycle->RetireFrame(nextSnapshot.serial).IsOk());
    harness.Shutdown();
}

TEST(RenderRuntimeInstance, EndFrameIsSingleShotAndNextFrameStillBegins) {
    SceneRuntimeHarness harness;
    ASSERT_TRUE(harness.CreateRuntime(false));
    auto begun = harness.BeginSceneFrame();
    ASSERT_TRUE(begun.IsOk()) << begun.GetError().Message();
    auto [token, snapshot] = std::move(begun).Unwrap();
    ASSERT_TRUE(harness.runtime->BeginFrame(snapshot, token).IsOk());
    duct::render::FrameContext frameContext;
    ASSERT_TRUE(harness.runtime->Extract(snapshot, frameContext, {MakeEcsViewRequest()}).IsOk());
    ASSERT_TRUE(harness.runtime->EndFrame(snapshot.serial, false).IsOk());

    auto repeated = harness.runtime->EndFrame(snapshot.serial, false);
    ASSERT_TRUE(repeated.IsErr());
    EXPECT_EQ(repeated.GetError().Code(), duct::ErrorCode::InvalidState);
    EXPECT_EQ(harness.runtime->InputState(), duct::render_runtime::FrameInputState::NoActiveInputs);

    ASSERT_TRUE(
        harness.lifecycle->Abort(token, duct::render::FrameAbortReason::ValidationFailed).IsOk());
    ASSERT_TRUE(harness.lifecycle->RetireFrame(snapshot.serial).IsOk());
    ASSERT_TRUE(harness.lifecycle->CancelUnsubmittedFrame(snapshot.serial).IsOk());

    auto next = harness.BeginSceneFrame();
    ASSERT_TRUE(next.IsOk()) << next.GetError().Message();
    auto [nextToken, nextSnapshot] = std::move(next).Unwrap();
    ASSERT_TRUE(harness.runtime->BeginFrame(nextSnapshot, nextToken).IsOk());
    ASSERT_TRUE(
        harness.runtime->Extract(nextSnapshot, frameContext, {MakeEcsViewRequest()}).IsOk());
    ASSERT_TRUE(harness.runtime->EndFrame(nextSnapshot.serial, false).IsOk());
    ASSERT_TRUE(
        harness.lifecycle->Abort(nextToken, duct::render::FrameAbortReason::ValidationFailed)
            .IsOk());
    ASSERT_TRUE(harness.lifecycle->RetireFrame(nextSnapshot.serial).IsOk());
    harness.Shutdown();
}

} // namespace

class SceneSourceLeaseTest : public testing::Test {
  protected:
    SceneRuntimeHarness harness;
    std::unique_ptr<duct::scene_renderer::RenderSceneSource> source;
    duct::resource::Handle<duct::resource::EnvironmentResource> a;
    duct::resource::Handle<duct::resource::EnvironmentResource> b;
    const duct::core::AssetId assetA{0x3301, 1};
    const duct::core::AssetId assetB{0x3302, 1};

    void SetUp() override {
        ASSERT_TRUE(harness.jobs.Initialize({}).IsOk());
        const auto type =
            duct::resource::Traits<duct::resource::EnvironmentResource>::GetTypeHash();
        ASSERT_TRUE(harness.assets.RegisterAsset(assetA, "/lease/a.env", type).IsOk());
        ASSERT_TRUE(harness.assets.RegisterAsset(assetB, "/lease/b.env", type).IsOk());
        a = harness.resources.RegisterLoaded("/lease/a.env", duct::resource::EnvironmentResource{})
                .Unwrap();
        b = harness.resources.RegisterLoaded("/lease/b.env", duct::resource::EnvironmentResource{})
                .Unwrap();
        auto created = duct::scene_renderer::RenderSceneSource::Create(
            {.mainWorld = {.world = &harness.world,
                           .sceneWorld = &harness.sceneWorld,
                           .computeWorldTransforms = &harness.transforms},
             .jobSystem = &harness.jobs,
             .vfs = &harness.vfs,
             .assetRegistry = &harness.assets,
             .resourceRegistry = &harness.resources});
        ASSERT_TRUE(created.IsOk()) << created.GetError().Message();
        source = std::move(created).Unwrap();
    }
    void TearDown() override {
        source.reset();
        EXPECT_EQ(harness.resources.Get(a).Unwrap().get().GetRefCount(), 1U);
        EXPECT_EQ(harness.resources.Get(b).Unwrap().get().GetRefCount(), 1U);
        EXPECT_TRUE(harness.jobs.Shutdown().IsOk());
    }
    auto Request(std::optional<duct::core::AssetId> asset)
        -> duct::scene_renderer::RenderSceneCaptureRequest {
        duct::scene_renderer::RenderSceneCaptureRequest request;
        request.serial = {.value = 1};
        request.worldId = source->MainWorldId();
        request.outputId = duct::render::OutputId{"lease.viewport"};
        request.extent = {.width = 64, .height = 64};
        request.camera = duct::scene_renderer::ExternalCameraRequest{};
        if (asset) {
            request.environmentFallback = duct::scene_renderer::RenderSceneEnvironmentFallback{
                .environmentAssetId = *asset, .drawSkybox = false};
        }
        return request;
    }
};

TEST_F(SceneSourceLeaseTest, DetachReleasesOnlyItsWorldAndInvalidatesPublishedFrames) {
    duct::ecs::World playWorld;
    duct::scene::World playScene(playWorld);
    duct::scene::ComputeWorldTransforms playTransforms(playWorld);
    auto attached = source->AttachWorld(
        {.world = &playWorld, .sceneWorld = &playScene, .computeWorldTransforms = &playTransforms});
    ASSERT_TRUE(attached.IsOk());
    auto main = Request(assetA);
    auto play = Request(assetB);
    play.worldId = attached.Unwrap();
    play.outputId = {"lease.play"};
    ASSERT_TRUE(source->Capture({main, play}).IsOk());
    EXPECT_EQ(harness.resources.Get(a).Unwrap().get().GetRefCount(), 2U);
    EXPECT_EQ(harness.resources.Get(b).Unwrap().get().GetRefCount(), 2U);
    ASSERT_TRUE(source->DetachWorld(attached.Unwrap()).IsOk());
    EXPECT_EQ(harness.resources.Get(a).Unwrap().get().GetRefCount(), 2U);
    EXPECT_EQ(harness.resources.Get(b).Unwrap().get().GetRefCount(), 1U);
    EXPECT_TRUE(source->ReadFrame(main.serial, main.outputId).IsErr());
    EXPECT_TRUE(source->ReadFrame(play.serial, play.outputId).IsErr());
    EXPECT_TRUE(source->Capture({play}).IsErr());
    auto next = source->AttachWorld(
        {.world = &playWorld, .sceneWorld = &playScene, .computeWorldTransforms = &playTransforms});
    ASSERT_TRUE(next.IsOk());
    EXPECT_NE(next.Unwrap(), attached.Unwrap());
    EXPECT_TRUE(source->Capture({play}).IsErr());
    ASSERT_TRUE(source->DetachWorld(next.Unwrap()).IsOk());
}

TEST_F(SceneSourceLeaseTest, SwitchAndUnsetReleaseOnlyThePreviousFallback) {
    ASSERT_TRUE(source->Capture({Request(assetA)}).IsOk());
    EXPECT_EQ(harness.resources.Get(a).Unwrap().get().GetRefCount(), 2U);
    ASSERT_TRUE(source->Capture({Request(assetB)}).IsOk());
    EXPECT_EQ(harness.resources.Get(a).Unwrap().get().GetRefCount(), 1U);
    EXPECT_EQ(harness.resources.Get(b).Unwrap().get().GetRefCount(), 2U);
    ASSERT_TRUE(source->Capture({Request(assetA)}).IsOk());
    EXPECT_EQ(harness.resources.Get(a).Unwrap().get().GetRefCount(), 2U);
    EXPECT_EQ(harness.resources.Get(b).Unwrap().get().GetRefCount(), 1U);
    ASSERT_TRUE(source->Capture({Request(std::nullopt)}).IsOk());
    EXPECT_EQ(harness.resources.Get(a).Unwrap().get().GetRefCount(), 1U);
}

TEST_F(SceneSourceLeaseTest, FailedReplacementKeepsOwnedLeaseButPublishesNoFrame) {
    ASSERT_TRUE(source->Capture({Request(assetA)}).IsOk());
    auto failed = source->Capture({Request(duct::core::AssetId{0xFFFF, 1})});
    EXPECT_TRUE(failed.IsErr());
    EXPECT_TRUE(source->ReadFrame({.value = 1}, duct::render::OutputId{"lease.viewport"}).IsErr());
    EXPECT_EQ(harness.resources.Get(a).Unwrap().get().GetRefCount(), 2U);
    EXPECT_EQ(harness.resources.Get(b).Unwrap().get().GetRefCount(), 1U);
    ASSERT_TRUE(source->Capture({Request(assetA)}).IsOk());
    EXPECT_EQ(harness.resources.Get(a).Unwrap().get().GetRefCount(), 2U);
}

TEST_F(SceneSourceLeaseTest, SecondCameraUpdateFailureAbortsAllViewPublication) {
    class CameraSystem final : public duct::ecs::System {
      public:
        explicit CameraSystem(duct::ecs::World& world) : System(world) {}
        void OnUpdate() override { ++updates; }
        auto DeclareAccess() const -> duct::ecs::SystemAccess override { return {}; }
        auto LastError() const -> duct::Result<void> override {
            return updates == 2 ? duct::Result<void>::Err(duct::ErrorCode::InvalidData,
                                                          "camera rejected the second extent",
                                                          duct::ErrorSubsystem::Rendering)
                                : duct::Result<void>::Ok();
        }
        int updates = 0;
    } camera(harness.world);
    auto created = duct::scene_renderer::RenderSceneSource::Create(
        {.mainWorld = {.world = &harness.world,
                       .sceneWorld = &harness.sceneWorld,
                       .computeWorldTransforms = &harness.transforms,
                       .cameraSystem = &camera},
         .jobSystem = &harness.jobs,
         .vfs = &harness.vfs,
         .assetRegistry = &harness.assets,
         .resourceRegistry = &harness.resources});
    ASSERT_TRUE(created.IsOk()) << created.GetError().Message();
    source = std::move(created).Unwrap();
    auto first = Request(std::nullopt);
    first.camera = duct::scene_renderer::EcsCameraRequest{};
    auto second = first;
    second.outputId = duct::render::OutputId{"camera.second"};
    second.extent = {128, 32};
    auto capture = source->Capture({first, second});
    ASSERT_TRUE(capture.IsErr());
    EXPECT_EQ(capture.GetError().Code(), duct::ErrorCode::InvalidData);
    EXPECT_NE(capture.GetError().Message().find("camera rejected the second extent"),
              std::string_view::npos);
    EXPECT_EQ(camera.updates, 2);
    EXPECT_TRUE(source->ReadFrame(first.serial, first.outputId).IsErr());
    EXPECT_TRUE(source->ReadFrame(second.serial, second.outputId).IsErr());
    // A later healthy batch can publish both views without retaining the partial first batch.
    ASSERT_TRUE(source->Capture({first, second}).IsOk());
    EXPECT_TRUE(source->ReadFrame(first.serial, first.outputId).IsOk());
    EXPECT_TRUE(source->ReadFrame(second.serial, second.outputId).IsOk());
    source.reset();
}

TEST_F(SceneSourceLeaseTest, SceneEnvironmentBorrowsAndReleasesFallbackOwnership) {
    ASSERT_TRUE(source->Capture({Request(assetA)}).IsOk());
    auto entity = harness.sceneWorld.CreateEntity();
    ASSERT_TRUE(entity.IsOk());
    auto environment =
        harness.world.AddComponent<duct::scene::EnvironmentComponent>(entity.Unwrap());
    ASSERT_TRUE(environment.IsOk());
    environment.Unwrap().get().environment.assetId = assetB;
    environment.Unwrap().get().isActive = true;
    ASSERT_TRUE(source->Capture({Request(assetA)}).IsOk());
    EXPECT_EQ(harness.resources.Get(a).Unwrap().get().GetRefCount(), 1U);
    EXPECT_EQ(harness.resources.Get(b).Unwrap().get().GetRefCount(), 1U);
    EXPECT_FALSE(source->ReadFrame({.value = 1}, duct::render::OutputId{"lease.viewport"})
                     .Unwrap()
                     .get()
                     .scene.environment.usedFallback);
}

TEST(RenderRuntimeInstance, WrongEndSerialPreservesCurrentFrame) {
    SceneRuntimeHarness harness;
    ASSERT_TRUE(harness.CreateRuntime(true));
    duct::render::FrameContext frameContext;
    std::vector<duct::render::FrameSerial> serials;
    for (int i = 0; i < 1; ++i) {
        auto begun = harness.BeginSceneFrame();
        ASSERT_TRUE(begun.IsOk()) << begun.GetError().Message();
        auto [token, snapshot] = std::move(begun).Unwrap();
        ASSERT_TRUE(harness.runtime->BeginFrame(snapshot, token).IsOk());
        auto request = MakeExternalViewRequest();
        request.environmentFallback = MakePreviewEnvironmentFallback();
        auto extract = harness.runtime->Extract(snapshot, frameContext, {request});
        ASSERT_TRUE(extract.IsOk()) << extract.GetError().Message();
        auto published = harness.runtime->ReadPublishedFrame(
            snapshot.serial, duct::render::OutputId{"test.swapchain"});
        ASSERT_TRUE(published.IsOk()) << published.GetError().Message();
        EXPECT_EQ(published.Unwrap().get().view.extent.width, 1280U);
        EXPECT_EQ(published.Unwrap().get().view.extent.height, 720U);
        const auto wrong = harness.runtime->EndFrame({.value = snapshot.serial.value + 1}, false);
        EXPECT_TRUE(wrong.IsErr());
        EXPECT_TRUE(harness.runtime->EndFrame(snapshot.serial, true).IsErr());
        EXPECT_TRUE(
            harness.runtime
                ->ReadPublishedFrame(snapshot.serial, duct::render::OutputId{"test.swapchain"})
                .IsOk());
        EXPECT_EQ(harness.runtime->InputState(), duct::render_runtime::FrameInputState::Prepared);
        serials.push_back(snapshot.serial);
        ASSERT_TRUE(harness.runtime->EndFrame(snapshot.serial, false).IsOk());
        ASSERT_TRUE(
            harness.lifecycle->Abort(token, duct::render::FrameAbortReason::ValidationFailed)
                .IsOk());
        ASSERT_TRUE(harness.lifecycle->RetireFrame(snapshot.serial).IsOk());
        ASSERT_TRUE(harness.lifecycle->CancelUnsubmittedFrame(snapshot.serial).IsOk());
    }
    ASSERT_EQ(serials.size(), 1U);
    harness.Shutdown();
}

TEST(RenderRuntimeInstance, ResultEntrypointsAfterShutdownRejectSafely) {
    SceneRuntimeHarness harness;
    ASSERT_TRUE(harness.CreateRuntime(false));
    harness.runtime->Shutdown();
    EXPECT_EQ(harness.runtime->ConfigureOverlayPasses({}).GetError().Code(),
              duct::ErrorCode::NotInitialized);
    EXPECT_EQ(harness.runtime->ClearOverlayPasses().GetError().Code(),
              duct::ErrorCode::NotInitialized);
    EXPECT_EQ(harness.runtime->EndFrame({.value = 1}, false).GetError().Code(),
              duct::ErrorCode::NotInitialized);
    EXPECT_TRUE(harness.runtime->BindFrameLifecycle(*harness.lifecycle).IsErr());
    harness.runtime->OnFramebufferResized(10, 10);
    harness.Shutdown();
}

TEST(RenderRuntimeInstance, OverlayReplacementRetiresGpuWorkBeforeReleasingOwnership) {
    class Waiter final : public duct::render::IFrameRetirementWaiter {
      public:
        std::weak_ptr<duct::render::OverlayPass> overlay;
        bool allowCompletion = false;
        int calls = 0;
        auto WaitForFrameRetirement(duct::render::FrameSerial) -> duct::Result<void> override {
            ++calls;
            EXPECT_FALSE(overlay.expired());
            if (!allowCompletion) {
                return duct::Result<void>::Err(duct::ErrorCode::InvalidState,
                                               "GPU completion pending",
                                               duct::ErrorSubsystem::Rendering);
            }
            return duct::Result<void>::Ok();
        }
    } waiter;
    SceneRuntimeHarness harness;
    ASSERT_TRUE(harness.CreateRuntime(false, &waiter));
    auto overlay = std::make_shared<RecordingOverlayPass>();
    waiter.overlay = overlay;
    ASSERT_TRUE(harness.runtime
                    ->ConfigureOverlayPasses({.passes = {{.id = "retirement",
                                                          .readsSceneDepth = false,
                                                          .pass = std::move(overlay)}}})
                    .IsOk());
    auto begun = harness.BeginSceneFrame();
    ASSERT_TRUE(begun.IsOk());
    auto [token, snapshot] = std::move(begun).Unwrap();
    ASSERT_TRUE(harness.lifecycle->AcquireOutputs(token).IsOk());
    ASSERT_TRUE(harness.lifecycle->BeginGraphBuild(token).IsOk());
    ASSERT_TRUE(harness.lifecycle->PrepareSubmission(token).IsOk());
    ASSERT_TRUE(harness.lifecycle->ConfirmGpuSubmission(snapshot.serial).IsOk());
    ASSERT_TRUE(harness.lifecycle->Present().IsOk());
    ASSERT_TRUE(harness.lifecycle->RetireFrame(snapshot.serial).IsOk());
    EXPECT_TRUE(harness.runtime->ClearOverlayPasses().IsErr());
    EXPECT_FALSE(waiter.overlay.expired());
    EXPECT_EQ(harness.lifecycle->InFlightCount(), 1U);
    waiter.allowCompletion = true;
    ASSERT_TRUE(harness.runtime->ClearOverlayPasses().IsOk());
    EXPECT_EQ(waiter.calls, 2);
    EXPECT_EQ(harness.lifecycle->InFlightCount(), 0U);
    EXPECT_TRUE(waiter.overlay.expired());
    harness.Shutdown();
}

TEST(RenderRuntimeInstance, RecordedOverlaySurvivesRejectedClearAndExecutesWithUniqueOwnership) {
    class CallbackOverlay final : public duct::render::OverlayPass {
      public:
        CallbackOverlay(int& observed, int& destroyed)
            : observed_(observed), destroyed_(destroyed) {}
        ~CallbackOverlay() override { ++destroyed_; }
        auto Build(duct::render::OverlayFrameContext& context, duct::render::OverlayPhase)
            -> duct::Result<void> override {
            return context.frameGraph.GetBuilder().BeginPass(
                "owned_callback", duct::frame_graph::PassType::Graphics,
                [this](duct::frame_graph::ExecuteContext&) {
                    observed_ += value_;
                    return duct::Result<void>::Ok();
                },
                {.hasSideEffects = true});
        }

      private:
        int& observed_;
        int& destroyed_;
        int value_ = 17;
    };
    int observed = 0;
    int destroyed = 0;
    SceneRuntimeHarness harness;
    ASSERT_TRUE(harness.CreateRuntime(false));
    auto overlay = std::make_shared<CallbackOverlay>(observed, destroyed);
    std::weak_ptr<CallbackOverlay> weak = overlay;
    ASSERT_TRUE(harness.runtime
                    ->ConfigureOverlayPasses({.passes = {{.id = "owned_callback",
                                                          .readsSceneDepth = false,
                                                          .writesSceneColor = false,
                                                          .pass = std::move(overlay)}}})
                    .IsOk());
    auto begun = harness.BeginSceneFrame();
    ASSERT_TRUE(begun.IsOk());
    auto [token, snapshot] = std::move(begun).Unwrap();
    ASSERT_TRUE(harness.runtime->BeginFrame(snapshot, token).IsOk());
    duct::render::FrameContext context;
    ASSERT_TRUE(harness.runtime->Extract(snapshot, context, {MakeExternalViewRequest()}).IsOk());
    duct::frame_graph::Graph graph;
    const duct::rhi::FrameResourceContext frame{
        .frameSlot = token.GetFrameSlot().Unwrap().value,
        .framesInFlight = 2,
        .frameSerial = snapshot.serial.value,
    };
    const duct::rhi::AcquiredPresentationTarget acquired[]{
        {.target = harness.device.PrimaryPresentationTarget(),
         .info =
             harness.device.GetPresentationTargetInfo(harness.device.PrimaryPresentationTarget())
                 .Unwrap()}};
    ASSERT_TRUE(harness.runtime
                    ->BuildFrameGraph(snapshot, context,
                                      {.frameGraph = graph,
                                       .frameResource = frame,
                                       .acquiredPresentationTargets = acquired})
                    .IsOk());
    ASSERT_TRUE(harness.runtime->ClearOverlayPasses().IsErr());
    EXPECT_FALSE(weak.expired());
    EXPECT_EQ(destroyed, 0);
    ASSERT_TRUE(graph.Compile().IsOk());
    auto retirement = harness.device.IssueCompletedRetirementToken(
        duct::rhi::GpuQueueClass::Graphics, "unsubmitted_callback_frame");
    ASSERT_TRUE(retirement.IsOk());
    auto physical = harness.runtime->PhysicalizeFrameGraph(graph, frame, retirement.Unwrap());
    ASSERT_TRUE(physical.IsOk()) << physical.GetError().Message();
    duct::tests::rendering::MockCommandList commands;
    auto executed = graph.Execute(harness.device, commands, physical.Unwrap());
    ASSERT_TRUE(executed.IsOk()) << executed.GetError().Message();
    EXPECT_EQ(observed, 17);
    ASSERT_TRUE(harness.runtime->AbortPhysicalizedFrame(frame, retirement.Unwrap()).IsOk());
    ASSERT_TRUE(harness.runtime->EndFrame(snapshot.serial, false).IsOk());
    ASSERT_TRUE(
        harness.lifecycle->Abort(token, duct::render::FrameAbortReason::ValidationFailed).IsOk());
    ASSERT_TRUE(harness.lifecycle->RetireFrame(snapshot.serial).IsOk());
    ASSERT_TRUE(harness.lifecycle->CancelUnsubmittedFrame(snapshot.serial).IsOk());
    ASSERT_TRUE(harness.runtime->ClearOverlayPasses().IsOk());
    EXPECT_FALSE(weak.expired());
    EXPECT_EQ(destroyed, 0);
    graph.Reset();
    EXPECT_TRUE(weak.expired());
    EXPECT_EQ(destroyed, 1);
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

namespace {

[[nodiscard]] auto MakeViewOutputs(const std::vector<duct::render_runtime::ViewRequest>& views)
    -> duct::render::OutputSetDesc {
    duct::render::OutputSetDesc outputs;
    for (const auto& view : views) {
        outputs.outputs.push_back({.outputId = view.outputId,
                                   .kind = duct::render::OutputKind::ViewportTexture,
                                   .format = duct::rhi::Format::R8G8B8A8_UNorm,
                                   .extent = view.extent});
    }
    return outputs;
}

[[nodiscard]] auto MakeOppositeViews() -> std::vector<duct::render_runtime::ViewRequest> {
    std::vector<duct::render_runtime::ViewRequest> views;
    for (const auto direction : {-1.0F, 1.0F}) {
        const auto extent =
            direction < 0.0F ? duct::render::Extent2D{64, 48} : duct::render::Extent2D{40, 60};
        auto camera = MakeActiveCameraView();
        camera.viewMatrix =
            duct::math::float4x4::TryLookAt({}, {0.0F, 0.0F, direction}, {0.0F, 1.0F, 0.0F})
                .Unwrap();
        camera.projectionMatrix =
            duct::math::float4x4::TryPerspective(duct::math::kPi / 2.0F,
                                                 static_cast<float>(extent.width) / extent.height,
                                                 0.1F, 100.0F)
                .Unwrap();
        camera.viewProjectionMatrix = camera.projectionMatrix * camera.viewMatrix;
        auto request = MakeExternalViewRequest(camera, extent.width, extent.height);
        request.outputId = {direction < 0.0F ? "test.front" : "test.back"};
        views.push_back(request);
    }
    return views;
}

} // namespace

TEST(RenderRuntimeInstance, MultiViewSharesResidencyUploadsAndSeparatesCullingAndGraphOutputs) {
    duct::gpu_runtime::UploadSubmissionDiagnostics singleUploads;
    duct::render::ResidencyMetrics singleResidency;
    for (const bool multiple : {false, true}) {
        SCOPED_TRACE(multiple);
        SceneRuntimeHarness harness;
        ASSERT_TRUE(harness.CreateRuntime(false, nullptr,
                                          duct::render_runtime::ViewportOutput::ViewportTexture));
        MountPreviewSampleAssets(harness.vfs, harness.assets);
        ASSERT_TRUE(
            duct::tests::rendering::LoadPreviewSampleResources(harness.assets, harness.resources)
                .IsOk());
        std::vector<duct::core::SceneEntityId> ids;
        for (const auto position : {-4.0F, 4.0F}) {
            const auto created = harness.sceneWorld.CreateEntity();
            ASSERT_TRUE(created.IsOk());
            const auto entity = created.Unwrap();
            ids.push_back(*harness.sceneWorld.GetSceneId(entity));
            harness.world.GetComponent<duct::scene::Transform>(entity).Unwrap().get().position = {
                0.0F, 0.0F, position};
            auto& renderer =
                harness.world.AddComponent<duct::scene::MeshRenderer>(entity).Unwrap().get();
            renderer.meshRef.assetId = duct::scene_renderer::kPreviewMeshAssetId;
            renderer.materials = {{duct::scene_renderer::kPreviewMaterialAssetId}};
        }
        auto views = MakeOppositeViews();
        views[0].objectMask.selectedSceneEntityIds = {ids[0]};
        views[1].objectMask.selectedSceneEntityIds = {ids[1]};
        views[1].owner = duct::profiler::Owner::Editor;
        views[1].displayNamePrefix = "Thumbnail";
        views[0].indirectLightingView = duct::render::IndirectLightingView::IndirectOff;
        views[1].indirectLightingView = duct::render::IndirectLightingView::AOOnly;
        if (!multiple) {
            views.resize(1);
        }
        auto begun = harness.BeginSceneFrame(MakeViewOutputs(views));
        ASSERT_TRUE(begun.IsOk()) << begun.GetError().Message();
        auto [token, snapshot] = std::move(begun).Unwrap();
        ASSERT_TRUE(harness.runtime->BeginFrame(snapshot, token).IsOk());
        duct::render::FrameContext context;
        auto extracted = harness.runtime->Extract(snapshot, context, views);
        ASSERT_TRUE(extracted.IsOk()) << extracted.GetError().Message();
        const auto uploads = harness.gpuRuntime->CaptureUploadSubmissionDiagnostics();
        const auto residency = harness.runtime->GetFrameDiagnostics().residency;
        EXPECT_EQ(harness.runtime->GetFrameDiagnostics().objectMask.requestedEntityCount,
                  views.size());
        ASSERT_GT(uploads.stagingCopyOperationCount, 0U);
        EXPECT_EQ(uploads.blockingSubmissionCount, 1U);
        if (!multiple) {
            singleUploads = uploads;
            singleResidency = residency;
        } else {
            EXPECT_EQ(uploads.stagingCopyOperationCount, singleUploads.stagingCopyOperationCount);
            EXPECT_EQ(uploads.stagingCopyBytes, singleUploads.stagingCopyBytes);
            EXPECT_EQ(uploads.blockingSubmissionCount, singleUploads.blockingSubmissionCount);
            EXPECT_EQ(residency.current.meshCount, singleResidency.current.meshCount);
            EXPECT_EQ(residency.current.textureCount, singleResidency.current.textureCount);
            EXPECT_EQ(residency.current.materialCount, singleResidency.current.materialCount);
            EXPECT_EQ(residency.current.uploadBytes, singleResidency.current.uploadBytes);
        }
        duct::frame_graph::Graph graph;
        const duct::rhi::FrameResourceContext frame{token.GetFrameSlot().Unwrap().value, 2,
                                                    snapshot.serial.value};
        const duct::rhi::AcquiredPresentationTarget acquired[]{
            {.target = harness.device.PrimaryPresentationTarget(),
             .info = harness.device
                         .GetPresentationTargetInfo(harness.device.PrimaryPresentationTarget())
                         .Unwrap()}};
        auto built = harness.runtime->BuildFrameGraph(
            snapshot, context,
            {.frameGraph = graph, .frameResource = frame, .acquiredPresentationTargets = acquired});
        ASSERT_TRUE(built.IsOk()) << built.GetError().Message();
        ASSERT_TRUE(graph.Compile().IsOk());
        // The provider and Forward's per-view scope must preserve request ownership, while
        // editor-only mask registration overrides even a Scene view's default.
        for (const auto& view : views) {
            for (const auto& declaration : graph.GetBuilder().GetDeclarations()) {
                if (declaration.name == "scene_color/" + view.outputId.value ||
                    declaration.name == "tonemap/" + view.outputId.value) {
                    EXPECT_EQ(declaration.owner, view.owner) << declaration.name;
                    const std::string prefix =
                        view.displayNamePrefix.empty() ? "" : view.displayNamePrefix + " · ";
                    EXPECT_EQ(declaration.options.displayName,
                              prefix + (declaration.name == "scene_color/" + view.outputId.value
                                            ? "Scene color"
                                            : "Tonemap"));
                }
                if (declaration.name == "indexed_object_mask/" + view.outputId.value) {
                    EXPECT_EQ(declaration.owner, duct::profiler::Owner::Editor);
                    EXPECT_EQ(declaration.options.displayName,
                              view.displayNamePrefix.empty()
                                  ? "Object mask"
                                  : view.displayNamePrefix + " · Object mask");
                }
            }
        }
        std::vector<duct::rhi::TextureHandle> textures;
        std::vector<duct::frame_graph::ResourceHandle> colors;
        for (std::size_t index = 0; index < views.size(); ++index) {
            const auto& request = views[index];
            const auto published =
                harness.runtime->ReadPublishedFrame(snapshot.serial, request.outputId);
            ASSERT_TRUE(published.IsOk());
            const auto& items = published.Unwrap().get().visibility.items.GetItems();
            ASSERT_EQ(items.size(), 1U);
            EXPECT_EQ(items.front().sourceSceneEntity, ids[index]);
            const auto output = harness.runtime->GetPersistentOutput(request.outputId);
            ASSERT_TRUE(output.has_value());
            EXPECT_EQ(output->extent.width, request.extent.width);
            EXPECT_EQ(output->extent.height, request.extent.height);
            textures.push_back(output->texture);
            const auto color = harness.runtime->GetPublishedSceneColor(request.outputId);
            ASSERT_TRUE(color.has_value());
            EXPECT_EQ(color->texture.identity.outputId, request.outputId);
            colors.push_back(color->texture.resource);
            EXPECT_EQ(CountPassesByName(graph.GetCompilePlan().Unwrap().get(),
                                        "scene_color/" + request.outputId.value),
                      1U);
            EXPECT_EQ(CountPassesByName(graph.GetCompilePlan().Unwrap().get(),
                                        "tonemap/" + request.outputId.value),
                      1U);
        }
        if (multiple) {
            EXPECT_NE(textures[0], textures[1]);
            EXPECT_NE(colors[0], colors[1]);
        }
        const auto rollback = harness.device
                                  .IssueCompletedRetirementToken(duct::rhi::GpuQueueClass::Graphics,
                                                                 "multiview_unsubmitted")
                                  .Unwrap();
        auto physical = harness.runtime->PhysicalizeFrameGraph(graph, frame, rollback);
        ASSERT_TRUE(physical.IsOk()) << physical.GetError().Message();
        duct::tests::rendering::MockCommandList commands;
        auto executed = graph.Execute(harness.device, commands, physical.Unwrap());
        ASSERT_TRUE(executed.IsOk()) << executed.GetError().Message();
        std::vector<duct::rhi::BindGroupHandle> frameGroups;
        std::vector<duct::rhi::BindGroupHandle> tonemapGroups;
        for (std::size_t index = 0; index < commands.recordedBindGroups.size(); ++index) {
            const auto group = commands.recordedBindGroups[index];
            const auto& writes = harness.device.GetBindGroupWrites(group);
            if (commands.recordedBindGroupSlots[index] == 0 && writes.size() == 5 &&
                writes[0].type == duct::rhi::BindingType::UniformBuffer &&
                writes[1].type == duct::rhi::BindingType::UniformBuffer &&
                writes[2].type == duct::rhi::BindingType::CombinedImageSampler &&
                writes[3].type == duct::rhi::BindingType::CombinedImageSampler &&
                std::find(frameGroups.begin(), frameGroups.end(), group) == frameGroups.end()) {
                frameGroups.push_back(group);
            }
        }
        ASSERT_EQ(frameGroups.size(), views.size());
        for (const auto group : commands.recordedBindGroups) {
            const auto& writes = harness.device.GetBindGroupWrites(group);
            if (writes.size() == 1 &&
                writes[0].type == duct::rhi::BindingType::CombinedImageSampler) {
                tonemapGroups.push_back(group);
            }
        }
        ASSERT_EQ(tonemapGroups.size(), views.size());
        for (std::size_t index = 0; index < views.size(); ++index) {
            EXPECT_EQ(harness.device.GetBindGroupWrites(tonemapGroups[index])[0].image.texture,
                      physical.Unwrap().textureHandles.at(colors[index]));
        }
        if (multiple) {
            EXPECT_NE(tonemapGroups[0], tonemapGroups[1]);
        }
        if (multiple) {
            EXPECT_NE(frameGroups[0], frameGroups[1]);
        }
        for (std::size_t index = 0; index < views.size(); ++index) {
            const auto& writes = harness.device.GetBindGroupWrites(frameGroups[index]);
            duct::render_pipeline_forward::FrameUniforms uniforms;
            const auto& bytes = harness.device.GetMockBuffer(writes[0].buffer.buffer).storage;
            ASSERT_GE(bytes.size(), sizeof(uniforms));
            std::memcpy(&uniforms, bytes.data(), sizeof(uniforms));
            const auto& camera =
                std::get<duct::render_runtime::ViewExternalCamera>(views[index].camera).view;
            EXPECT_TRUE(
                duct::math::NearlyEqual(uniforms.viewProjection, camera.viewProjectionMatrix));
            EXPECT_EQ(uniforms.environmentFlags[1],
                      static_cast<std::uint32_t>(views[index].indirectLightingView));
        }
        ASSERT_TRUE(harness.runtime->AbortPhysicalizedFrame(frame, rollback).IsOk());
        ASSERT_TRUE(harness.runtime->EndFrame(snapshot.serial, false).IsOk());
        ASSERT_TRUE(
            harness.lifecycle->Abort(token, duct::render::FrameAbortReason::ValidationFailed)
                .IsOk());
        ASSERT_TRUE(harness.lifecycle->RetireFrame(snapshot.serial).IsOk());
        ASSERT_TRUE(harness.lifecycle->CancelUnsubmittedFrame(snapshot.serial).IsOk());
        graph.Reset();
        harness.Shutdown();
    }
}

namespace {

[[nodiscard]] auto
SubmitViewsWithPendingGpuProgress(SceneRuntimeHarness& harness,
                                  const std::vector<duct::render_runtime::ViewRequest>& views)
    -> duct::Result<duct::render::FrameSerial> {
    DUCT_TRY_ASSIGN(auto begun, harness.BeginSceneFrame(MakeViewOutputs(views)));
    auto& [token, snapshot] = begun;
    DUCT_TRY(harness.runtime->BeginFrame(snapshot, token));
    duct::render::FrameContext context;
    DUCT_TRY(harness.runtime->Extract(snapshot, context, views));
    duct::frame_graph::Graph graph;
    const duct::rhi::FrameResourceContext frame{token.GetFrameSlot().Unwrap().value, 2,
                                                snapshot.serial.value};
    const duct::rhi::AcquiredPresentationTarget acquired[]{
        {.target = harness.device.PrimaryPresentationTarget(),
         .info =
             harness.device.GetPresentationTargetInfo(harness.device.PrimaryPresentationTarget())
                 .Unwrap()}};
    DUCT_TRY(harness.runtime->BuildFrameGraph(
        snapshot, context,
        {.frameGraph = graph, .frameResource = frame, .acquiredPresentationTargets = acquired}));
    DUCT_TRY(graph.Compile());
    DUCT_TRY_ASSIGN(auto rollback, harness.device.IssueCompletedRetirementToken(
                                       duct::rhi::GpuQueueClass::Graphics, "multiview_rollback"));
    DUCT_TRY_ASSIGN(auto physical, harness.runtime->PhysicalizeFrameGraph(graph, frame, rollback));
    duct::tests::rendering::MockCommandList commands;
    DUCT_TRY(graph.Execute(harness.device, commands, physical));
    DUCT_TRY(harness.lifecycle->AcquireOutputs(token));
    DUCT_TRY(harness.lifecycle->BeginGraphBuild(token));
    DUCT_TRY(harness.lifecycle->PrepareSubmission(token));
    const duct::rhi::GpuRetirementToken submitted{.progress = {100},
                                                  .frameSerial = snapshot.serial.value};
    harness.device.MarkSubmittedGpuProgressForTest(submitted.progress);
    DUCT_TRY(harness.runtime->SubmitPhysicalizedFrame(frame, submitted));
    DUCT_TRY(harness.lifecycle->ConfirmGpuSubmission(snapshot.serial));
    DUCT_TRY(harness.runtime->EndFrame(snapshot.serial, true));
    DUCT_TRY(harness.lifecycle->Present());
    DUCT_TRY(harness.lifecycle->RetireFrame(snapshot.serial));
    graph.Reset();
    // Lifecycle notification releases CPU submit lead. The independently controlled RHI frontier
    // still verifies that persistent outputs retire by GPU progress, not by lifecycle serial.
    DUCT_TRY(harness.lifecycle->MarkGpuFenceRetired(snapshot.serial));
    return duct::Result<duct::render::FrameSerial>::Ok(snapshot.serial);
}

} // namespace

TEST(RenderRuntimeInstance, RemovedViewRetiresAfterGpuFrontierAndPreservesRemainingHandle) {
    SceneRuntimeHarness harness;
    ASSERT_TRUE(harness.CreateRuntime(false, nullptr,
                                      duct::render_runtime::ViewportOutput::ViewportTexture));
    auto views = MakeOppositeViews();
    auto submitted = SubmitViewsWithPendingGpuProgress(harness, views);
    ASSERT_TRUE(submitted.IsOk()) << submitted.GetError().Message();
    const auto kept = harness.runtime->GetPersistentOutput(views[0].outputId)->texture;
    duct::render::FrameContext context;
    const auto removed = harness.runtime->GetPersistentOutput(views[1].outputId)->texture;
    views.resize(1);
    auto next = harness.BeginSceneFrame(MakeViewOutputs(views));
    ASSERT_TRUE(next.IsOk());
    auto [nextToken, nextSnapshot] = std::move(next).Unwrap();
    ASSERT_TRUE(harness.runtime->BeginFrame(nextSnapshot, nextToken).IsOk());
    ASSERT_TRUE(harness.runtime->Extract(nextSnapshot, context, views).IsOk());
    EXPECT_EQ(harness.runtime->GetPersistentOutput(views[0].outputId)->texture, kept);
    const auto idleBefore = harness.device.GetWaitIdleCount();
    ASSERT_TRUE(harness.runtime->EndFrame(nextSnapshot.serial, false).IsOk());
    EXPECT_EQ(harness.device.GetWaitIdleCount(), idleBefore);
    EXPECT_FALSE(harness.runtime->GetPersistentOutput({"test.back"}).has_value());
    EXPECT_FALSE(harness.device.GetTextureDestroyed(removed.index));
    harness.device.MarkCompletedGpuProgressForTest({99});
    harness.gpuRuntime->CollectRetired();
    EXPECT_FALSE(harness.device.GetTextureDestroyed(removed.index));
    harness.device.MarkCompletedGpuProgressForTest({100});
    harness.gpuRuntime->CollectRetired();
    EXPECT_TRUE(harness.device.GetTextureDestroyed(removed.index));
    EXPECT_FALSE(harness.device.GetTextureDestroyed(kept.index));
    ASSERT_TRUE(
        harness.lifecycle->Abort(nextToken, duct::render::FrameAbortReason::ValidationFailed)
            .IsOk());
    ASSERT_TRUE(harness.lifecycle->RetireFrame(nextSnapshot.serial).IsOk());
    ASSERT_TRUE(harness.lifecycle->CancelUnsubmittedFrame(nextSnapshot.serial).IsOk());
    harness.Shutdown();
}

TEST(RenderRuntimeInstance, SecondViewExtractFailurePreservesSubmittedOutput) {
    SceneRuntimeHarness harness;
    ASSERT_TRUE(harness.CreateRuntime(false, nullptr,
                                      duct::render_runtime::ViewportOutput::ViewportTexture));
    auto views = MakeOppositeViews();
    auto submitted = SubmitViewsWithPendingGpuProgress(harness, views);
    ASSERT_TRUE(submitted.IsOk()) << submitted.GetError().Message();
    const auto kept = harness.runtime->GetPersistentOutput(views[0].outputId)->texture;
    duct::render::FrameContext context;
    // A failure in the second capture must not prepare or write either GPU output.
    const auto previousBytes = harness.device.GetTextureStorage(kept);
    const auto uploadsBefore = harness.gpuRuntime->CaptureUploadSubmissionDiagnostics();
    views[1].environmentFallback = duct::render_runtime::EnvironmentOverride{
        .environmentAssetId = duct::core::AssetId{0xFFFF, 1}};
    auto failedFrame = harness.BeginSceneFrame(MakeViewOutputs(views));
    ASSERT_TRUE(failedFrame.IsOk()) << failedFrame.GetError().Message();
    auto [failedToken, failedSnapshot] = std::move(failedFrame).Unwrap();
    ASSERT_TRUE(harness.runtime->BeginFrame(failedSnapshot, failedToken).IsOk());
    auto failed = harness.runtime->Extract(failedSnapshot, context, views);
    ASSERT_TRUE(failed.IsErr());
    EXPECT_EQ(harness.runtime->InputState(), duct::render_runtime::FrameInputState::Failed);
    EXPECT_TRUE(
        harness.runtime->ReadPublishedFrame(failedSnapshot.serial, views[0].outputId).IsErr());
    EXPECT_TRUE(
        harness.runtime->ReadPublishedFrame(failedSnapshot.serial, views[1].outputId).IsErr());
    EXPECT_EQ(harness.runtime->GetPersistentOutput(views[0].outputId)->texture, kept);
    EXPECT_EQ(harness.device.GetTextureStorage(kept), previousBytes);
    EXPECT_EQ(harness.gpuRuntime->CaptureUploadSubmissionDiagnostics().directWriteOperationCount,
              uploadsBefore.directWriteOperationCount);
    duct::frame_graph::Graph graph;
    const duct::rhi::FrameResourceContext frame{failedToken.GetFrameSlot().Unwrap().value, 2,
                                                failedSnapshot.serial.value};
    const duct::rhi::AcquiredPresentationTarget acquired[]{
        {.target = harness.device.PrimaryPresentationTarget(),
         .info =
             harness.device.GetPresentationTargetInfo(harness.device.PrimaryPresentationTarget())
                 .Unwrap()}};
    auto rejectedBuild = harness.runtime->BuildFrameGraph(
        failedSnapshot, context,
        {.frameGraph = graph, .frameResource = frame, .acquiredPresentationTargets = acquired});
    EXPECT_TRUE(rejectedBuild.IsErr());
    ASSERT_TRUE(harness.runtime->EndFrame(failedSnapshot.serial, false).IsOk());
    ASSERT_TRUE(
        harness.lifecycle->Abort(failedToken, duct::render::FrameAbortReason::ValidationFailed)
            .IsOk());
    ASSERT_TRUE(harness.lifecycle->RetireFrame(failedSnapshot.serial).IsOk());
    ASSERT_TRUE(harness.lifecycle->CancelUnsubmittedFrame(failedSnapshot.serial).IsOk());

    graph.Reset();
    harness.device.MarkCompletedGpuProgressForTest({100});
    harness.gpuRuntime->CollectRetired();
    harness.Shutdown();
}

TEST(RenderRuntimeInstance, EmptyAndDuplicateViewsAreRejectedBeforeCapture) {
    SceneRuntimeHarness harness;
    ASSERT_TRUE(harness.CreateRuntime(false));
    auto begun = harness.BeginSceneFrame();
    ASSERT_TRUE(begun.IsOk());
    auto [token, snapshot] = std::move(begun).Unwrap();
    ASSERT_TRUE(harness.runtime->BeginFrame(snapshot, token).IsOk());
    duct::render::FrameContext context;
    auto empty = harness.runtime->Extract(snapshot, context, {});
    ASSERT_TRUE(empty.IsErr());
    EXPECT_EQ(empty.GetError().Code(), duct::ErrorCode::InvalidData);
    const auto view = MakeExternalViewRequest();
    auto duplicate = harness.runtime->Extract(snapshot, context, {view, view});
    ASSERT_TRUE(duplicate.IsErr());
    EXPECT_EQ(duplicate.GetError().Code(), duct::ErrorCode::InvalidData);
    EXPECT_EQ(harness.runtime->InputState(), duct::render_runtime::FrameInputState::AwaitingInputs);
    ASSERT_TRUE(harness.runtime->Extract(snapshot, context, {view}).IsOk());
    ASSERT_TRUE(harness.runtime->EndFrame(snapshot.serial, false).IsOk());
    ASSERT_TRUE(
        harness.lifecycle->Abort(token, duct::render::FrameAbortReason::ValidationFailed).IsOk());
    ASSERT_TRUE(harness.lifecycle->RetireFrame(snapshot.serial).IsOk());
    ASSERT_TRUE(harness.lifecycle->CancelUnsubmittedFrame(snapshot.serial).IsOk());
    harness.Shutdown();
}

TEST(RenderRuntimeInstance, MixedWorldViewsSelectCameraAndDetachInvalidatesFrames) {
    SceneRuntimeHarness harness;
    ASSERT_TRUE(harness.CreateRuntime(false, nullptr,
                                      duct::render_runtime::ViewportOutput::ViewportTexture));
    ASSERT_TRUE(harness.sceneWorld.InitializeSnapshotCodecs().IsOk());
    ASSERT_TRUE(duct::camera::RegisterSceneSnapshot(harness.sceneWorld).IsOk());
    const auto mesh = harness.sceneWorld.CreateEntity().Unwrap();
    const auto meshId = *harness.sceneWorld.GetSceneId(mesh);
    ASSERT_TRUE(harness.world.AddComponent<duct::scene::MeshRenderer>(mesh).IsOk());
    harness.world.GetComponent<duct::scene::Transform>(mesh).Unwrap().get().position = {1, 0, -5};
    const auto camera = harness.sceneWorld.CreateEntity().Unwrap();
    const auto cameraId = *harness.sceneWorld.GetSceneId(camera);
    ASSERT_TRUE(harness.world.AddComponent<duct::camera::CameraComponent>(camera).IsOk());

    duct::ecs::World playWorld;
    duct::scene::World playScene(playWorld);
    duct::scene::ComputeWorldTransforms playTransforms(playWorld);
    duct::camera::CameraSystem playCamera(playWorld);
    ASSERT_TRUE(harness.sceneWorld.CloneTo(playScene).IsOk());
    playWorld.GetComponent<duct::scene::Transform>(*playScene.FindBySceneId(meshId))
        .Unwrap()
        .get()
        .position = {7, 0, -5};
    const auto playCameraEntity = *playScene.FindBySceneId(cameraId);
    playWorld.GetComponent<duct::scene::Transform>(playCameraEntity).Unwrap().get().position = {
        4, 0, 0};
    auto attached = harness.runtime->AttachWorld({.world = &playWorld,
                                                  .sceneWorld = &playScene,
                                                  .computeWorldTransforms = &playTransforms,
                                                  .cameraSystem = &playCamera});
    ASSERT_TRUE(attached.IsOk());
    const auto id = attached.Unwrap();
    auto views = MakeOppositeViews();
    views[0].camera = duct::render_runtime::ViewExternalCamera{MakeActiveCameraView()};
    views[1].world = duct::render_runtime::ViewAttachedWorld{id};
    views[1].camera = duct::render_runtime::ViewEcsCamera{};
    duct::render::FrameContext context;
    for (int frame = 0; frame != 3; ++frame) {
        auto begun = harness.BeginSceneFrame(MakeViewOutputs(views));
        ASSERT_TRUE(begun.IsOk());
        auto [token, snapshot] = std::move(begun).Unwrap();
        ASSERT_TRUE(harness.runtime->BeginFrame(snapshot, token).IsOk());
        auto extracted = harness.runtime->Extract(snapshot, context, views);
        if (frame == 2) {
            ASSERT_TRUE(extracted.IsErr());
            EXPECT_EQ(extracted.GetError().Code(), duct::ErrorCode::InvalidData);
            EXPECT_EQ(harness.runtime->InputState(), duct::render_runtime::FrameInputState::Failed);
        } else {
            ASSERT_TRUE(extracted.IsOk()) << extracted.GetError().Message();
            const auto main =
                harness.runtime->ReadPublishedFrame(snapshot.serial, views[0].outputId);
            const auto play =
                harness.runtime->ReadPublishedFrame(snapshot.serial, views[1].outputId);
            ASSERT_TRUE(main.IsOk());
            ASSERT_TRUE(play.IsOk());
            ASSERT_EQ(main.Unwrap().get().scene.candidates.size(), 1U);
            ASSERT_EQ(play.Unwrap().get().scene.candidates.size(), 1U);
            EXPECT_FLOAT_EQ(
                main.Unwrap().get().scene.candidates[0].worldFromLocal.GetTranslation().x, 1);
            EXPECT_FLOAT_EQ(
                play.Unwrap().get().scene.candidates[0].worldFromLocal.GetTranslation().x, 7);
            EXPECT_EQ(play.Unwrap().get().view.worldId, id);
            EXPECT_EQ(play.Unwrap().get().view.camera.hasActiveCamera, frame == 0);
            if (frame == 0) {
                EXPECT_FLOAT_EQ(play.Unwrap().get().view.camera.cameraPosition.x, 4);
                EXPECT_TRUE(harness.runtime->DetachWorld(id).IsErr());
            } else {
                EXPECT_TRUE(play.Unwrap().get().visibility.items.GetItems().empty());
            }
        }
        ASSERT_TRUE(harness.runtime->EndFrame(snapshot.serial, false).IsOk());
        ASSERT_TRUE(
            harness.lifecycle->Abort(token, duct::render::FrameAbortReason::ValidationFailed)
                .IsOk());
        ASSERT_TRUE(harness.lifecycle->RetireFrame(snapshot.serial).IsOk());
        ASSERT_TRUE(harness.lifecycle->CancelUnsubmittedFrame(snapshot.serial).IsOk());
        if (frame == 0) {
            ASSERT_TRUE(playScene.DestroyEntity(playCameraEntity).IsOk());
        } else if (frame == 1) {
            ASSERT_TRUE(harness.runtime->DetachWorld(id).IsOk());
            EXPECT_TRUE(
                harness.runtime->ReadPublishedFrame(snapshot.serial, views[0].outputId).IsErr());
            EXPECT_TRUE(
                harness.runtime->ReadPublishedFrame(snapshot.serial, views[1].outputId).IsErr());
        }
    }
    harness.Shutdown();
}

TEST(RenderRuntimeInstance, OutputContentDistinguishesMissingMeshEmptySceneAndOptionalTextures) {
    for (const int scenario : {0, 1, 2}) {
        SCOPED_TRACE(scenario); // Loaded mesh, unloaded mesh, no renderable object.
        SceneRuntimeHarness harness;
        ASSERT_TRUE(harness.CreateRuntime(false, nullptr,
                                          duct::render_runtime::ViewportOutput::ViewportTexture));
        MountPreviewSampleAssets(harness.vfs, harness.assets);
        if (scenario == 0) {
            ASSERT_TRUE(
                harness.resources
                    .Load<duct::resource::MeshResource>(duct::scene_renderer::kPreviewMeshVfsPath)
                    .IsOk());
        }
        ASSERT_TRUE(harness.resources
                        .RegisterLoaded(duct::scene_renderer::kPreviewMaterialVfsPath,
                                        duct::resource::MaterialResource{})
                        .IsOk());
        if (scenario != 2) {
            const auto entity = harness.sceneWorld.CreateEntity().Unwrap();
            harness.world.GetComponent<duct::scene::Transform>(entity).Unwrap().get().position = {
                0.0F, 0.0F, -4.0F};
            auto& renderer =
                harness.world.AddComponent<duct::scene::MeshRenderer>(entity).Unwrap().get();
            renderer.meshRef.assetId = duct::scene_renderer::kPreviewMeshAssetId;
            renderer.materials = {{duct::scene_renderer::kPreviewMaterialAssetId}};
        }
        const auto view = MakeOppositeViews().front();
        auto begun = harness.BeginSceneFrame(MakeViewOutputs({view}));
        ASSERT_TRUE(begun.IsOk());
        auto [token, snapshot] = std::move(begun).Unwrap();
        ASSERT_TRUE(harness.runtime->BeginFrame(snapshot, token).IsOk());
        EXPECT_TRUE(harness.runtime->GetOutputContent(view.outputId).IsErr());
        duct::render::FrameContext context;
        auto extracted = harness.runtime->Extract(snapshot, context, {view});
        ASSERT_TRUE(extracted.IsOk()) << extracted.GetError().Message();
        EXPECT_TRUE(harness.runtime->GetOutputContent(view.outputId).IsErr());
        duct::frame_graph::Graph graph;
        const duct::rhi::FrameResourceContext frame{token.GetFrameSlot().Unwrap().value, 2,
                                                    snapshot.serial.value};
        const duct::rhi::AcquiredPresentationTarget acquired[]{
            {.target = harness.device.PrimaryPresentationTarget(),
             .info = harness.device
                         .GetPresentationTargetInfo(harness.device.PrimaryPresentationTarget())
                         .Unwrap()}};
        auto built = harness.runtime->BuildFrameGraph(
            snapshot, context,
            {.frameGraph = graph, .frameResource = frame, .acquiredPresentationTargets = acquired});
        ASSERT_TRUE(built.IsOk()) << built.GetError().Message();
        auto report = harness.runtime->GetOutputContent(view.outputId);
        ASSERT_TRUE(report.IsOk());
        ASSERT_TRUE(report.Unwrap().has_value());
        const auto& content = *report.Unwrap();
        EXPECT_EQ(content.completeness, scenario == 0
                                            ? duct::render::OutputCompleteness::Complete
                                            : duct::render::OutputCompleteness::Incomplete);
        EXPECT_EQ(content.skippedObjectCount, scenario == 1 ? 1U : 0U);
        EXPECT_EQ(content.drawnObjectCount, scenario == 0 ? 1U : 0U);
        EXPECT_FALSE(content.failure.has_value());
        auto absent = harness.runtime->GetOutputContent({"not-requested"});
        ASSERT_TRUE(absent.IsOk());
        EXPECT_FALSE(absent.Unwrap().has_value());
        ASSERT_TRUE(harness.runtime->EndFrame(snapshot.serial, false).IsOk());
        EXPECT_TRUE(harness.runtime->GetOutputContent(view.outputId).IsErr());
        ASSERT_TRUE(
            harness.lifecycle->Abort(token, duct::render::FrameAbortReason::ValidationFailed)
                .IsOk());
        ASSERT_TRUE(harness.lifecycle->RetireFrame(snapshot.serial).IsOk());
        ASSERT_TRUE(harness.lifecycle->CancelUnsubmittedFrame(snapshot.serial).IsOk());
        graph.Reset();
        harness.Shutdown();
    }
}

TEST(RenderRuntimeInstance, OutputContentRetainsExplicitTextureAndUploadFailureCauses) {
    for (const bool failUpload : {false, true}) {
        SCOPED_TRACE(failUpload);
        SceneRuntimeHarness harness;
        ASSERT_TRUE(harness.CreateRuntime(false, nullptr,
                                          duct::render_runtime::ViewportOutput::ViewportTexture));
        MountPreviewSampleAssets(harness.vfs, harness.assets);
        ASSERT_TRUE(
            harness.resources
                .Load<duct::resource::MeshResource>(duct::scene_renderer::kPreviewMeshVfsPath)
                .IsOk());
        duct::resource::MaterialTextureSlots textures;
        if (!failUpload) {
            textures.baseColorMap.texture.assetId = duct::scene_renderer::kPreviewTextureAssetId;
        }
        ASSERT_TRUE(harness.resources
                        .RegisterLoaded(duct::scene_renderer::kPreviewMaterialVfsPath,
                                        duct::resource::MaterialResource{
                                            {1, 1, 1, 1}, 0, 0.5F, 1, {}, textures})
                        .IsOk());
        const auto entity = harness.sceneWorld.CreateEntity().Unwrap();
        harness.world.GetComponent<duct::scene::Transform>(entity).Unwrap().get().position = {0, 0,
                                                                                              -4};
        auto& renderer =
            harness.world.AddComponent<duct::scene::MeshRenderer>(entity).Unwrap().get();
        renderer.meshRef.assetId = duct::scene_renderer::kPreviewMeshAssetId;
        renderer.materials = {{duct::scene_renderer::kPreviewMaterialAssetId}};
        const auto views = MakeOppositeViews();
        auto begun = harness.BeginSceneFrame(MakeViewOutputs(views));
        ASSERT_TRUE(begun.IsOk());
        auto [token, snapshot] = std::move(begun).Unwrap();
        ASSERT_TRUE(harness.runtime->BeginFrame(snapshot, token).IsOk());
        harness.device.SetFailNextCopyBatch(failUpload);
        duct::render::FrameContext context;
        auto extracted = harness.runtime->Extract(snapshot, context, views);
        ASSERT_TRUE(extracted.IsErr());
        duct::frame_graph::Graph graph;
        EXPECT_TRUE(
            harness.runtime->BuildFrameGraph(snapshot, context, {.frameGraph = graph}).IsErr());
        for (const auto& view : views) {
            auto report = harness.runtime->GetOutputContent(view.outputId);
            ASSERT_TRUE(report.IsOk());
            ASSERT_TRUE(report.Unwrap().has_value());
            EXPECT_EQ(report.Unwrap()->completeness, duct::render::OutputCompleteness::Failed);
            ASSERT_TRUE(report.Unwrap()->failure.has_value());
            EXPECT_EQ(duct::FormatError(*report.Unwrap()->failure),
                      duct::FormatError(extracted.GetError()));
        }
        ASSERT_TRUE(harness.runtime->EndFrame(snapshot.serial, false).IsOk());
        ASSERT_TRUE(
            harness.lifecycle->Abort(token, duct::render::FrameAbortReason::ValidationFailed)
                .IsOk());
        ASSERT_TRUE(harness.lifecycle->RetireFrame(snapshot.serial).IsOk());
        ASSERT_TRUE(harness.lifecycle->CancelUnsubmittedFrame(snapshot.serial).IsOk());
        harness.Shutdown();
    }
}

TEST(RenderRuntimeInstance, OutputContentCountsEachWorldAndDoesNotReuseUnrequestedView) {
    SceneRuntimeHarness harness;
    ASSERT_TRUE(harness.CreateRuntime(false, nullptr,
                                      duct::render_runtime::ViewportOutput::ViewportTexture));
    MountPreviewSampleAssets(harness.vfs, harness.assets);
    ASSERT_TRUE(harness.resources
                    .Load<duct::resource::MeshResource>(duct::scene_renderer::kPreviewMeshVfsPath)
                    .IsOk());
    ASSERT_TRUE(harness.resources
                    .RegisterLoaded(duct::scene_renderer::kPreviewMaterialVfsPath,
                                    duct::resource::MaterialResource{})
                    .IsOk());
    ASSERT_TRUE(
        harness.assets
            .RegisterAsset(duct::scene_renderer::kEditorBoxMeshAssetId,
                           duct::scene_renderer::kEditorBoxMeshVfsPath,
                           duct::resource::Traits<duct::resource::MeshResource>::GetTypeHash())
            .IsOk());
    duct::ecs::World previewWorld;
    duct::scene::World previewScene(previewWorld);
    duct::scene::ComputeWorldTransforms previewTransforms(previewWorld);
    for (const bool preview : {false, true}) {
        auto& scene = preview ? previewScene : harness.sceneWorld;
        auto& world = preview ? previewWorld : harness.world;
        const auto entity = scene.CreateEntity().Unwrap();
        world.GetComponent<duct::scene::Transform>(entity).Unwrap().get().position = {0, 0, -4};
        auto& renderer = world.AddComponent<duct::scene::MeshRenderer>(entity).Unwrap().get();
        renderer.meshRef.assetId = preview ? duct::scene_renderer::kEditorBoxMeshAssetId
                                           : duct::scene_renderer::kPreviewMeshAssetId;
        renderer.materials = {{duct::scene_renderer::kPreviewMaterialAssetId}};
    }
    auto attached = harness.runtime->AttachWorld({.world = &previewWorld,
                                                  .sceneWorld = &previewScene,
                                                  .computeWorldTransforms = &previewTransforms});
    ASSERT_TRUE(attached.IsOk());
    auto main = MakeOppositeViews().front();
    auto preview = main;
    preview.outputId = {"test.preview"};
    preview.world = duct::render_runtime::ViewAttachedWorld{attached.Unwrap()};
    const auto outputs = MakeViewOutputs({main, preview});
    for (const bool requestPreview : {true, false}) {
        auto begun = harness.BeginSceneFrame(outputs);
        ASSERT_TRUE(begun.IsOk());
        auto [token, snapshot] = std::move(begun).Unwrap();
        ASSERT_TRUE(harness.runtime->BeginFrame(snapshot, token).IsOk());
        duct::render::FrameContext context;
        std::vector views{main};
        if (requestPreview)
            views.push_back(preview);
        ASSERT_TRUE(harness.runtime->Extract(snapshot, context, views).IsOk());
        duct::frame_graph::Graph graph;
        const duct::rhi::FrameResourceContext frame{token.GetFrameSlot().Unwrap().value, 2,
                                                    snapshot.serial.value};
        const duct::rhi::AcquiredPresentationTarget acquired[]{
            {.target = harness.device.PrimaryPresentationTarget(),
             .info = harness.device
                         .GetPresentationTargetInfo(harness.device.PrimaryPresentationTarget())
                         .Unwrap()}};
        auto built = harness.runtime->BuildFrameGraph(
            snapshot, context,
            {.frameGraph = graph, .frameResource = frame, .acquiredPresentationTargets = acquired});
        ASSERT_TRUE(built.IsOk()) << built.GetError().Message();
        auto mainReport = harness.runtime->GetOutputContent(main.outputId);
        ASSERT_TRUE(mainReport.IsOk());
        ASSERT_TRUE(mainReport.Unwrap().has_value());
        EXPECT_EQ(mainReport.Unwrap()->completeness, duct::render::OutputCompleteness::Complete);
        EXPECT_EQ(mainReport.Unwrap()->skippedObjectCount, 0U);
        EXPECT_EQ(mainReport.Unwrap()->drawnObjectCount, 1U);
        auto previewReport = harness.runtime->GetOutputContent(preview.outputId);
        ASSERT_TRUE(previewReport.IsOk());
        ASSERT_EQ(previewReport.Unwrap().has_value(), requestPreview);
        if (requestPreview) {
            EXPECT_EQ(previewReport.Unwrap()->completeness,
                      duct::render::OutputCompleteness::Incomplete);
            EXPECT_EQ(previewReport.Unwrap()->skippedObjectCount, 1U);
            EXPECT_EQ(previewReport.Unwrap()->drawnObjectCount, 0U);
        }
        ASSERT_TRUE(harness.runtime->EndFrame(snapshot.serial, false).IsOk());
        ASSERT_TRUE(
            harness.lifecycle->Abort(token, duct::render::FrameAbortReason::ValidationFailed)
                .IsOk());
        ASSERT_TRUE(harness.lifecycle->RetireFrame(snapshot.serial).IsOk());
        ASSERT_TRUE(harness.lifecycle->CancelUnsubmittedFrame(snapshot.serial).IsOk());
        graph.Reset();
    }
    ASSERT_TRUE(harness.runtime->DetachWorld(attached.Unwrap()).IsOk());
    harness.Shutdown();
}

TEST(RenderRuntimeInstance, SecondViewBuildFailureAbortsWholeGraph) {
    class FailingOverlay final : public duct::render::OverlayPass {
      public:
        int calls = 0;
        auto Build(duct::render::OverlayFrameContext& context, duct::render::OverlayPhase)
            -> duct::Result<void> override {
            if (++calls == 2) {
                return duct::Result<void>::Err(duct::ErrorCode::InvalidData,
                                               "second view overlay rejected",
                                               duct::ErrorSubsystem::Rendering);
            }
            return context.frameGraph.GetBuilder().BeginPass(
                "overlay/" + context.expectedIdentity.outputId.value,
                duct::frame_graph::PassType::Graphics,
                [](duct::frame_graph::ExecuteContext&) { return duct::Result<void>::Ok(); });
        }
    };
    SceneRuntimeHarness harness;
    ASSERT_TRUE(harness.CreateRuntime(false, nullptr,
                                      duct::render_runtime::ViewportOutput::ViewportTexture));
    auto overlay = std::make_shared<FailingOverlay>();
    ASSERT_TRUE(harness.runtime
                    ->ConfigureOverlayPasses({.passes = {{.id = "second-view-failure",
                                                          .readsSceneDepth = false,
                                                          .writesSceneColor = true,
                                                          .pass = overlay}}})
                    .IsOk());
    const auto views = MakeOppositeViews();
    auto begun = harness.BeginSceneFrame(MakeViewOutputs(views));
    ASSERT_TRUE(begun.IsOk());
    auto [token, snapshot] = std::move(begun).Unwrap();
    ASSERT_TRUE(harness.runtime->BeginFrame(snapshot, token).IsOk());
    duct::render::FrameContext context;
    ASSERT_TRUE(harness.runtime->Extract(snapshot, context, views).IsOk());
    duct::frame_graph::Graph graph;
    const duct::rhi::FrameResourceContext frame{token.GetFrameSlot().Unwrap().value, 2,
                                                snapshot.serial.value};
    const duct::rhi::AcquiredPresentationTarget acquired[]{
        {.target = harness.device.PrimaryPresentationTarget(),
         .info =
             harness.device.GetPresentationTargetInfo(harness.device.PrimaryPresentationTarget())
                 .Unwrap()}};
    const auto submissionsBefore = harness.device.GetSubmitAndPresentCount();
    auto built = harness.runtime->BuildFrameGraph(
        snapshot, context,
        {.frameGraph = graph, .frameResource = frame, .acquiredPresentationTargets = acquired});
    ASSERT_TRUE(built.IsErr());
    EXPECT_EQ(built.GetError().Code(), duct::ErrorCode::InvalidData);
    EXPECT_EQ(overlay->calls, 2);
    EXPECT_EQ(harness.runtime->InputState(), duct::render_runtime::FrameInputState::NoActiveInputs);
    for (const auto& view : views) {
        EXPECT_FALSE(harness.runtime->GetPublishedSceneColor(view.outputId).has_value());
        EXPECT_FALSE(harness.runtime->GetPublishedDisplayColor(view.outputId).has_value());
        EXPECT_TRUE(harness.runtime->ReadPublishedFrame(snapshot.serial, view.outputId).IsErr());
    }
    EXPECT_EQ(harness.device.GetSubmitAndPresentCount(), submissionsBefore);
    ASSERT_TRUE(harness.runtime->EndFrame(snapshot.serial, false).IsOk());
    ASSERT_TRUE(
        harness.lifecycle->Abort(token, duct::render::FrameAbortReason::ValidationFailed).IsOk());
    ASSERT_TRUE(harness.lifecycle->RetireFrame(snapshot.serial).IsOk());
    ASSERT_TRUE(harness.lifecycle->CancelUnsubmittedFrame(snapshot.serial).IsOk());
    graph.Reset();
    harness.Shutdown();
}

namespace {
// Commands are recorded, not shader-emulated. These tests control the RHI completion boundary;
// numerical shader/output correctness remains in the native lighting-bake integration tests.
class LightingGpuCompletion : public ::testing::Test {
  protected:
    duct::tests::rendering::MockDevice device;
    std::optional<duct::gpu_runtime::Runtime> gpu;
    std::optional<duct::shader::Library> library;
    duct::rhi::GpuRetirementToken rollback;
    duct::rhi::TextureHandle captureSource;
    std::size_t expectedFrameWaits = 0;
    duct::rhi::FrameResourceContext frame{.frameSlot = 0, .framesInFlight = 3, .frameSerial = 1};
    void SetUp() override {
        auto created = duct::gpu_runtime::Runtime::Create({.device = &device});
        ASSERT_TRUE(created.IsOk());
        gpu.emplace(std::move(created).Unwrap());
        auto loaded = duct::shader::Library::LoadFromPackageRoot(DUCT_SHADER_PACKAGE_ROOT);
        ASSERT_TRUE(loaded.IsOk());
        library.emplace(std::move(loaded).Unwrap());
        auto image = gpu->CreateTexture({.width = 4,
                                         .height = 4,
                                         .format = duct::rhi::Format::R16G16B16A16_SFloat,
                                         .usage = duct::rhi::TextureUsage::Sampled |
                                                  duct::rhi::TextureUsage::TransferSrc |
                                                  duct::rhi::TextureUsage::TransferDst});
        ASSERT_TRUE(image.IsOk());
        captureSource = image.Unwrap();
        const std::array<std::byte, 128> zero{};
        auto upload = gpu->UploadTexture2D({.dst = captureSource,
                                            .width = 4,
                                            .height = 4,
                                            .format = duct::rhi::Format::R16G16B16A16_SFloat,
                                            .data = zero});
        ASSERT_TRUE(upload.IsOk());
        ASSERT_TRUE(gpu->ConsumeUpload(upload.Unwrap()).IsOk());
        auto proof = device.IssueCompletedRetirementToken(duct::rhi::GpuQueueClass::Graphics,
                                                          "lighting completion rollback");
        ASSERT_TRUE(proof.IsOk());
        rollback = proof.Unwrap();
    }
    void TearDown() override {
        auto proof = device.IssueCompletedRetirementToken(duct::rhi::GpuQueueClass::Graphics,
                                                          "lighting fixture shutdown");
        ASSERT_TRUE(proof.IsOk());
        ASSERT_TRUE(gpu->RetireTexture(captureSource, proof.Unwrap()).IsOk());
        gpu->CollectRetired();
        EXPECT_FALSE(gpu->CaptureLeakReport().HasLeaks());
        EXPECT_FALSE(device.CaptureResourceLeakReport().HasLeaks());
        EXPECT_EQ(gpu->CaptureLedgerSnapshot().readbackQueueInFlightBytes, 0U);
        EXPECT_EQ(device.GetWaitIdleCount(), 0U);
        EXPECT_EQ(device.GetWaitForFrameCompletionCount(), expectedFrameWaits);
    }
    auto Package(const char* id) -> duct::Result<duct::shader::Package> {
        return library->FindVariantStage({.shader = {id}, .entryPoint = {"main"}},
                                         duct::shader::Stage::Compute, duct::rhi::Backend::Vulkan);
    }
    auto Token(std::uint64_t progress) -> duct::rhi::GpuRetirementToken {
        const auto value = duct::rhi::GpuProgressValue{rollback.progress.value + progress};
        if (value.value > device.GetLastSubmittedGpuProgress().value)
            device.MarkSubmittedGpuProgressForTest(value);
        return {.queue = duct::rhi::GpuQueueClass::Graphics,
                .progress = value,
                .frameSerial = frame.frameSerial};
    }
    auto Record(duct::frame_graph::Graph& graph) -> duct::Result<void> {
        auto compiled = graph.Compile();
        if (compiled.IsErr())
            ADD_FAILURE() << duct::FormatError(compiled.GetError());
        DUCT_TRY(std::move(compiled));
        duct::tests::rendering::MockCommandList commands;
        auto executed = graph.Execute(device, commands, {});
        if (executed.IsErr())
            ADD_FAILURE() << duct::FormatError(executed.GetError());
        return executed;
    }
    auto AppendFaces(duct::render_runtime::LightingBakeGpuProcessor& processor,
                     duct::frame_graph::Graph& graph, std::size_t cube, std::uint32_t begin = 0,
                     std::uint32_t end = 6) -> duct::Result<void> {
        using namespace duct;
        const auto source = graph.GetBuilder().ImportTexture(
            "Captured face", captureSource,
            {.width = 4,
             .height = 4,
             .usage = rhi::TextureUsage::Sampled | rhi::TextureUsage::TransferSrc |
                      rhi::TextureUsage::TransferDst,
             .format = rhi::Format::R16G16B16A16_SFloat,
             .initialState = rhi::ResourceState::ShaderRead,
             .importedOwnership = frame_graph::ImportedResourceOwnership::ExternalOwner,
             .lifetime = frame_graph::FrameResourceLifetime::ImportedPersistent,
             .outputKind = frame_graph::FrameOutputKind::Offscreen,
             .outputPolicy = frame_graph::FrameOutputPolicy::SameFrame});
        for (auto face = begin; face < end; ++face)
            DUCT_TRY(processor.AppendFace(graph, frame, cube, face, source));
        return Result<void>::Ok();
    }
    auto ReadbackBuffer(duct::frame_graph::Graph& graph) -> duct::rhi::BufferHandle {
        for (const auto& resource : graph.GetBuilder().GetResourceDeclarations())
            if (resource.buffer.IsValid() &&
                resource.bufferDesc.memoryUsage == duct::rhi::MemoryUsage::GpuToCpu)
                return resource.buffer;
        ADD_FAILURE() << "No readback buffer in the actual owner graph";
        return {};
    }
    auto Seed() -> duct::resource::IrradianceVolumeResourceDesc {
        return duct::tests::MakeUniformIrradianceVolume(
            {1, 2}, duct::resource::MakeIrradianceGrid({{-1, -1, -1}, {1, 1, 1}}, 2).Unwrap());
    }
    auto ReflectionMetadata() -> duct::resource::ReflectionProbeResourceDesc {
        duct::resource::ReflectionProbeResourceDesc desc;
        desc.probeId = {3, 4};
        desc.boxMin = {-1, -1, -1};
        desc.boxMax = {1, 1, 1};
        desc.blendDistance = .25F;
        return desc;
    }
};

TEST_F(LightingGpuCompletion, ThreeUnretiredBatchesKeepTheirOwnStatisticsAndReuseOnlyRetiredSlot) {
    using namespace duct;
    auto package = Package("render_runtime.lighting_bake");
    ASSERT_TRUE(package.IsOk());
    auto created = render_runtime::LightingBakeGpuProcessor::Create(
        *gpu, package.Unwrap(), 4, 1, render_runtime::LightingBakeGpuOperation::Relocation);
    ASSERT_TRUE(created.IsOk()) << FormatError(created.GetError());
    auto processor = std::move(created).Unwrap();
    std::array<rhi::BufferHandle, 4> buffers{};
    std::uint64_t progressBase = 0;
    const auto recordBatch = [&](std::size_t cube) -> Result<void> {
        frame.frameSerial = progressBase + cube + 1;
        frame.frameSlot = static_cast<std::uint32_t>((frame.frameSerial - 1) % 3);
        frame_graph::Graph graph;
        DUCT_TRY(AppendFaces(*processor, graph, cube));
        DUCT_TRY(processor->AppendProcess(
            graph, frame, rollback,
            {.operation = render_runtime::LightingBakeGpuOperation::Relocation,
             .cube = cube,
             .probe = static_cast<std::uint32_t>(10 + cube)}));
        DUCT_TRY(processor->AppendReadback(graph));
        DUCT_TRY(Record(graph));
        buffers[cube] = ReadbackBuffer(graph);
        // Deliberately distinct completed GPU statistics, supplied at the mocked RHI boundary.
        const std::array<float, 8> statistics{
            float(cube) / 8, float(cube + 1), float(cube + 2), 0, 0, 0, 0, 0};
        DUCT_TRY(device.WriteBuffer(buffers[cube], 0, std::as_bytes(std::span{statistics})));
        return processor->FinishFrame(Token(progressBase + cube + 1));
    };
    for (std::size_t cube = 0; cube < 3; ++cube)
        ASSERT_TRUE(recordBatch(cube).IsOk());
    EXPECT_NE(buffers[0], buffers[1]);
    EXPECT_NE(buffers[1], buffers[2]);
    EXPECT_FALSE(processor->ReadyForBatch());
    auto pending = processor->Poll();
    ASSERT_TRUE(pending.IsOk());
    EXPECT_TRUE(pending.Unwrap().empty());
    EXPECT_EQ(device.GetReadBufferCount(), 0U);
    frame_graph::Graph blocked;
    auto fourth =
        processor->AppendProcess(blocked, frame, rollback,
                                 {.operation = render_runtime::LightingBakeGpuOperation::Relocation,
                                  .cube = 3,
                                  .probe = 13});
    ASSERT_TRUE(fourth.IsErr());
    EXPECT_EQ(fourth.GetError().Code(), ErrorCode::InvalidState);
    device.MarkCompletedGpuProgressForTest(Token(1).progress);
    auto first = processor->Poll();
    ASSERT_TRUE(first.IsOk());
    ASSERT_EQ(first.Unwrap().size(), 1U);
    EXPECT_EQ(first.Unwrap()[0].probe, 10U);
    EXPECT_FLOAT_EQ(first.Unwrap()[0].visibility.nearestFront, 1);
    ASSERT_TRUE(recordBatch(3).IsOk());
    EXPECT_EQ(buffers[3], buffers[0]);
    EXPECT_EQ(device.GetReadBufferCount(), 1U);
    device.MarkCompletedGpuProgressForTest(Token(4).progress);
    auto rest = processor->Poll();
    ASSERT_TRUE(rest.IsOk());
    ASSERT_EQ(rest.Unwrap().size(), 3U);
    std::sort(rest.Unwrap().begin(), rest.Unwrap().end(),
              [](const auto& a, const auto& b) { return a.probe < b.probe; });
    for (std::size_t i = 0; i < 3; ++i) {
        EXPECT_EQ(rest.Unwrap()[i].probe, 11U + i);
        EXPECT_FLOAT_EQ(rest.Unwrap()[i].visibility.nearestFront, float(i + 2));
    }
    EXPECT_TRUE(processor->IsComplete());
    progressBase = 4;
    for (std::size_t cube = 0; cube < 3; ++cube)
        ASSERT_TRUE(recordBatch(cube).IsOk());
    processor->Cancel();
    ASSERT_TRUE(processor->Poll().IsOk());
    EXPECT_FALSE(processor->IsComplete());
    EXPECT_EQ(device.GetReadBufferCount(), 4U);
    device.MarkCompletedGpuProgressForTest(Token(7).progress);
    ASSERT_TRUE(processor->Poll().IsOk());
    EXPECT_TRUE(processor->IsComplete());
    EXPECT_EQ(device.GetReadBufferCount(), 4U); // Cancellation consumes without a native read.
    ASSERT_TRUE(processor->Restart().IsOk());

    frame.frameSerial = 8;
    frame.frameSlot = 1;
    frame_graph::Graph partial;
    ASSERT_TRUE(AppendFaces(*processor, partial, 0, 0, 1).IsOk());
    ASSERT_TRUE(Record(partial).IsOk());
    ASSERT_TRUE(processor->FinishFrame(Token(8)).IsOk());
    frame.frameSerial = 9;
    frame.frameSlot = 2;
    frame_graph::Graph aborted;
    ASSERT_TRUE(AppendFaces(*processor, aborted, 0, 1, 2).IsOk());
    ASSERT_TRUE(processor->FinishFrame(std::nullopt).IsOk());
    EXPECT_FALSE(processor->IsComplete()); // The first face's real progress is still retained.
    frame.frameSerial = 10;
    frame.frameSlot = 0;
    frame_graph::Graph retry;
    ASSERT_TRUE(AppendFaces(*processor, retry, 0, 1, 6).IsOk());
    ASSERT_TRUE(
        processor
            ->AppendProcess(retry, frame, rollback,
                            {.operation = render_runtime::LightingBakeGpuOperation::Relocation,
                             .cube = 0,
                             .probe = 77})
            .IsOk());
    ASSERT_TRUE(processor->AppendReadback(retry).IsOk());
    ASSERT_TRUE(Record(retry).IsOk()); // Last face, processing and statistics in one graph.
    ASSERT_TRUE(processor->FinishFrame(Token(9)).IsOk());
    auto waiting = processor->Poll();
    ASSERT_TRUE(waiting.IsOk());
    EXPECT_TRUE(waiting.Unwrap().empty());
    device.MarkCompletedGpuProgressForTest(Token(9).progress);
    auto retried = processor->Poll();
    ASSERT_TRUE(retried.IsOk());
    ASSERT_EQ(retried.Unwrap().size(), 1U);
    EXPECT_EQ(retried.Unwrap()[0].probe, 77U);
    EXPECT_TRUE(processor->IsComplete());
    ASSERT_TRUE(processor->Shutdown().IsOk());
}

TEST_F(LightingGpuCompletion, ProcessorNativeReadFailureAllowsCancelPollRestartAndShutdown) {
    using namespace duct;
    auto package = Package("render_runtime.lighting_bake");
    ASSERT_TRUE(package.IsOk());
    auto created = render_runtime::LightingBakeGpuProcessor::Create(
        *gpu, package.Unwrap(), 4, 1, render_runtime::LightingBakeGpuOperation::Relocation);
    ASSERT_TRUE(created.IsOk());
    auto processor = std::move(created).Unwrap();
    frame_graph::Graph graph;
    ASSERT_TRUE(AppendFaces(*processor, graph, 0).IsOk());
    ASSERT_TRUE(
        processor
            ->AppendProcess(graph, frame, rollback,
                            {.operation = render_runtime::LightingBakeGpuOperation::Relocation,
                             .cube = 0,
                             .probe = 91})
            .IsOk());
    ASSERT_TRUE(processor->AppendReadback(graph).IsOk());
    ASSERT_TRUE(Record(graph).IsOk());
    ASSERT_TRUE(processor->FinishFrame(Token(1)).IsOk());
    device.MarkCompletedGpuProgressForTest(Token(1).progress);
    device.SetFailNextReadBuffer(true);
    auto failed = processor->Poll();
    ASSERT_TRUE(failed.IsErr());
    EXPECT_EQ(failed.GetError().Code(), ErrorCode::BackendFailure);
    EXPECT_EQ(failed.GetError().Message(), "mock: read buffer failure");
    EXPECT_FALSE(device.IsDeviceLost());
    processor->Cancel();
    ASSERT_TRUE(processor->Poll().IsOk());
    EXPECT_TRUE(processor->IsComplete());
    ASSERT_TRUE(processor->Restart().IsOk());
    EXPECT_TRUE(processor->ReadyForBatch());
    ASSERT_TRUE(processor->Shutdown().IsOk());
}

TEST_F(LightingGpuCompletion,
       VolumeReadAndDataValidationFailuresConsumeAndRetireBeforePropagation) {
    using namespace duct;
    std::uint64_t iteration = 0;
    for (bool nativeFailure : {true, false}) {
        frame.frameSerial = ++iteration;
        frame.frameSlot = static_cast<std::uint32_t>(iteration - 1);
        auto created = render_runtime::IrradianceBakeGpuVolume::Create(*gpu, Seed());
        ASSERT_TRUE(created.IsOk());
        auto volume = std::move(created).Unwrap();
        volume->RequestExport();
        frame_graph::Graph graph;
        ASSERT_TRUE(volume->AppendExport(graph, frame, rollback).IsOk());
        const auto buffer = ReadbackBuffer(graph);
        ASSERT_TRUE(Record(graph).IsOk());
        if (!nativeFailure) {
            // The native read succeeds but the exported E atlas contains a NaN half.
            const std::array invalid{std::byte{0}, std::byte{0x7e}};
            ASSERT_TRUE(device.WriteBuffer(buffer, 0, invalid).IsOk());
        }
        ASSERT_TRUE(volume->FinishFrame(frame, Token(iteration)).IsOk());
        device.MarkCompletedGpuProgressForTest(Token(iteration).progress);
        device.SetFailNextReadBuffer(nativeFailure);
        auto failed = volume->Poll();
        ASSERT_TRUE(failed.IsErr());
        EXPECT_EQ(failed.GetError().Code(),
                  nativeFailure ? ErrorCode::BackendFailure : ErrorCode::InvalidData);
        volume->Cancel();
        ASSERT_TRUE(volume->Poll().IsOk());
        ASSERT_TRUE(volume->Shutdown().IsOk());
        gpu->CollectRetired();
        EXPECT_TRUE(device.GetBufferDestroyed(buffer.index));
        EXPECT_TRUE(gpu->CaptureLeakReport().readbackTickets.empty());
    }
}

TEST_F(LightingGpuCompletion, ReflectionImagesAndEncoderCloseNativeReadFailures) {
    using namespace duct;
    const std::array metadata{ReflectionMetadata()};
    auto created = render_runtime::ReflectionBakeGpuImages::Create(*gpu, metadata, 4, 1);
    ASSERT_TRUE(created.IsOk());
    auto images = std::move(created).Unwrap();
    ASSERT_TRUE(images->RequestExport(0).IsOk());
    frame_graph::Graph graph;
    ASSERT_TRUE(images->AppendExport(graph, frame, rollback).IsOk());
    ASSERT_TRUE(Record(graph).IsOk());
    ASSERT_TRUE(images->FinishFrame(frame, Token(1)).IsOk());
    device.MarkCompletedGpuProgressForTest(Token(1).progress);
    device.SetFailNextReadBuffer(true);
    auto failed = images->Poll();
    ASSERT_TRUE(failed.IsErr());
    EXPECT_EQ(failed.GetError().Code(), ErrorCode::BackendFailure);
    images->Cancel();
    ASSERT_TRUE(images->Poll().IsOk());
    ASSERT_TRUE(images->Shutdown().IsOk());
    auto package = Package("render_runtime.reflection_cube_encode");
    ASSERT_TRUE(package.IsOk());
    auto encoding = render_runtime::ReflectionCubeEncoder::Create(*gpu, package.Unwrap());
    ASSERT_TRUE(encoding.IsOk());
    auto encoder = std::move(encoding).Unwrap();
    auto desc = std::make_shared<resource::ReflectionProbeResourceDesc>(ReflectionMetadata());
    desc->size = 4;
    desc->mipLevels = 3;
    desc->pixels.resize(6 * (16 + 4 + 1) * 8);
    const std::array<resource::ReflectionProbeData, 1> sources{desc};
    ASSERT_TRUE(encoder->Start(sources).IsOk());
    frame.frameSerial = 2;
    frame.frameSlot = 1;
    frame_graph::Graph encodingGraph;
    ASSERT_TRUE(encoder->AppendCommands(encodingGraph, frame, rollback).IsOk());
    ASSERT_TRUE(Record(encodingGraph).IsOk());
    ASSERT_TRUE(encoder->FinishFrame(Token(2)).IsOk());
    device.MarkCompletedGpuProgressForTest(Token(2).progress);
    device.SetFailNextReadBuffer(true);
    failed = encoder->Poll();
    ASSERT_TRUE(failed.IsErr());
    EXPECT_EQ(failed.GetError().Code(), ErrorCode::BackendFailure);
    encoder->Cancel();
    ASSERT_TRUE(encoder->Poll().IsOk());
    EXPECT_TRUE(encoder->IsRetired());
    ASSERT_TRUE(encoder->Start(sources).IsOk());
    encoder->Cancel();
    ASSERT_TRUE(encoder->Poll().IsOk());
    ASSERT_TRUE(encoder->Shutdown().IsOk());
}

TEST_F(LightingGpuCompletion, PartialCubeAbortRetainsSubmittedFrameForShutdownWait) {
    using namespace duct;
    auto package = Package("render_runtime.lighting_bake");
    ASSERT_TRUE(package.IsOk());
    auto created = render_runtime::LightingBakeGpuProcessor::Create(
        *gpu, package.Unwrap(), 4, 1, render_runtime::LightingBakeGpuOperation::Relocation);
    ASSERT_TRUE(created.IsOk());
    auto processor = std::move(created).Unwrap();
    frame.frameSerial = 8;
    frame.frameSlot = 1;
    const auto submittedFrame = frame;
    frame_graph::Graph partial;
    ASSERT_TRUE(AppendFaces(*processor, partial, 0, 0, 1).IsOk());
    ASSERT_TRUE(Record(partial).IsOk());
    ASSERT_TRUE(processor->FinishFrame(Token(1)).IsOk());
    frame.frameSerial = 9;
    frame.frameSlot = 2;
    frame_graph::Graph aborted;
    ASSERT_TRUE(AppendFaces(*processor, aborted, 0, 1, 2).IsOk());
    ASSERT_TRUE(processor->FinishFrame(std::nullopt).IsOk());
    processor->Cancel();
    device.SetFailNextWaitForFrameCompletion(true);
    ++expectedFrameWaits;
    auto waited = processor->Shutdown();
    ASSERT_TRUE(waited.IsErr());
    EXPECT_EQ(device.GetLastWaitForFrameCompletionContext().frameSerial,
              submittedFrame.frameSerial);
    EXPECT_EQ(device.GetLastWaitForFrameCompletionContext().frameSlot, submittedFrame.frameSlot);
    // A failed wait keeps resources owned. Recovery uses the original submitted progress.
    device.MarkCompletedGpuProgressForTest(Token(1).progress);
    ASSERT_TRUE(processor->Shutdown().IsOk());
}
} // namespace
