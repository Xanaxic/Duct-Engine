#include "engine/rendering/pipelines/forward_runtime_provider/forward_runtime_provider.h"

#include "engine/core/error/error_code.h"
#include "engine/rendering/pipelines/forward/forward_render_pipeline_internal.h"

#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace duct::render_pipeline_forward_runtime {

namespace {

[[nodiscard]] auto ToForwardRuntimeContext(const render_runtime::RenderRuntimeContext& context)
    -> render_pipeline_forward::ForwardSceneRuntimeContext {
    return render_pipeline_forward::ForwardSceneRuntimeContext{
        .window = context.window,
        .rhiDevice = context.rhiDevice,
        .primaryPresentationTarget = context.primaryPresentationTarget,
        .gpuRuntime = context.gpuRuntime,
        .vfs = context.vfs,
        .assetRegistry = context.assetRegistry,
        .resourceRegistry = context.resourceRegistry,
        .world = context.world,
        .sceneWorld = context.sceneWorld,
        .computeWorldTransforms = context.computeWorldTransforms,
        .cameraSystem = context.cameraSystem,
        .jobSystem = context.jobSystem,
    };
}

[[nodiscard]] auto ToForwardOptions(const render_runtime::RenderRuntimeCreateOptions& options)
    -> render_pipeline_forward::ForwardPipelineCreateOptions {
    return render_pipeline_forward::ForwardPipelineCreateOptions{
        .output = options.output == render_runtime::RuntimeViewportOutput::ViewportTexture
                      ? render_pipeline_forward::ForwardViewportOutput::ViewportTexture
                      : render_pipeline_forward::ForwardViewportOutput::Swapchain,
        .bootstrapSampleScene = options.bootstrapSampleScene,
        .preserveSceneDepth = options.preserveSceneDepth,
        .cameraSource =
            options.cameraSource == render_runtime::RuntimeCameraSource::ExternalSceneCameraView
                ? render_pipeline_forward::ForwardCameraSource::ExternalSceneCameraView
                : render_pipeline_forward::ForwardCameraSource::EcsWorldCamera,
        .environmentPolicy =
            options.environmentPolicy ==
                    render_runtime::RuntimeEnvironmentPolicy::AllowNoEnvironment
                ? render_pipeline_forward::ForwardEnvironmentPolicy::AllowNoEnvironment
                : render_pipeline_forward::ForwardEnvironmentPolicy::RequireActiveEnvironment,
    };
}

[[nodiscard]] auto ToRuntimeDiagnostics(
    const render_pipeline_forward::ForwardPipelineFrameDiagnostics& diagnostics) noexcept
    -> render_runtime::RenderRuntimeFrameDiagnostics {
    return render_runtime::RenderRuntimeFrameDiagnostics{
        .allowedNoEnvironmentUseCount = diagnostics.allowedNoEnvironmentUseCount,
    };
}

[[nodiscard]] auto ToForwardEnvironmentOverride(
    const render_runtime::RenderRuntimeEnvironmentOverride& environmentOverride) noexcept
    -> render_pipeline_forward::ForwardEnvironmentOverride {
    return render_pipeline_forward::ForwardEnvironmentOverride{
        .environmentAssetId = environmentOverride.environmentAssetId,
        .drawSkybox = environmentOverride.drawSkybox,
    };
}

class ForwardRuntimeControlAdapter final : public render_runtime::RenderRuntimePipelineControls {
  public:
    explicit ForwardRuntimeControlAdapter(
        render_pipeline_forward::ForwardRuntimeControls& controls) noexcept
        : controls_(&controls) {}

    void
    SetFrameResourceContext(std::optional<rhi::FrameResourceContext> context) noexcept override {
        controls_->SetFrameResourceContext(context);
    }

    void OnFramebufferResized(std::uint32_t width, std::uint32_t height) override {
        controls_->OnFramebufferResized(width, height);
    }

    void Shutdown() override { controls_->Shutdown(); }

    [[nodiscard]] auto GetViewportColor() const noexcept -> rhi::TextureHandle override {
        return controls_->GetViewportColor();
    }

    [[nodiscard]] auto GetViewportColorWidth() const noexcept -> std::uint32_t override {
        return controls_->GetViewportColorWidth();
    }

    [[nodiscard]] auto GetViewportColorHeight() const noexcept -> std::uint32_t override {
        return controls_->GetViewportColorHeight();
    }

    [[nodiscard]] auto GetViewportColorFormat() const noexcept -> rhi::Format override {
        return controls_->GetViewportColorFormat();
    }

    [[nodiscard]] auto GetViewportColorFrameGraphResource() const noexcept
        -> frame_graph::ResourceHandle override {
        return controls_->GetViewportColorFrameGraphResource();
    }

    [[nodiscard]] auto GetSceneColorFrameGraphResource() const noexcept
        -> frame_graph::ResourceHandle override {
        return controls_->GetSceneColorFrameGraphResource();
    }

    [[nodiscard]] auto GetSceneDepthFrameGraphResource() const noexcept
        -> frame_graph::ResourceHandle override {
        return controls_->GetSceneDepthFrameGraphResource();
    }

    [[nodiscard]] auto GetOverlayMeshDraws() const noexcept
        -> std::span<const render::RenderOverlayMeshDraw> override {
        return controls_->GetOverlayMeshDraws();
    }

    [[nodiscard]] auto GetFrameDiagnostics() const noexcept
        -> render_runtime::RenderRuntimeFrameDiagnostics override {
        return ToRuntimeDiagnostics(controls_->GetFrameDiagnostics());
    }

    [[nodiscard]] auto SetViewportRenderSize(std::uint32_t width, std::uint32_t height)
        -> Result<void> override {
        return controls_->SetViewportRenderSize(width, height);
    }

    [[nodiscard]] auto SetExternalCameraView(const scene::SceneCameraView& view)
        -> Result<void> override {
        return controls_->SetExternalCameraView(view);
    }

    [[nodiscard]] auto SetEnvironmentOverride(
        std::optional<render_runtime::RenderRuntimeEnvironmentOverride> environmentOverride)
        -> Result<void> override {
        if (!environmentOverride.has_value()) {
            return controls_->SetEnvironmentOverride(std::nullopt);
        }
        return controls_->SetEnvironmentOverride(
            ToForwardEnvironmentOverride(*environmentOverride));
    }

    [[nodiscard]] auto SetClearColor(rhi::ClearColor clearColor) -> Result<void> override {
        return controls_->SetClearColor(clearColor);
    }

    [[nodiscard]] auto ConfigureOverlayPasses(render::RenderOverlaySetDesc overlaySet)
        -> Result<void> override {
        return controls_->ConfigureOverlayPasses(std::move(overlaySet));
    }

    void ClearViewportRenderSize() noexcept override { controls_->ClearViewportRenderSize(); }

    void ClearOverlayPasses() noexcept override { controls_->ClearOverlayPasses(); }

    [[nodiscard]] auto BindFrameLifecycle(render::RenderFrameLifecycle& lifecycle)
        -> Result<void> override {
        return controls_->BindFrameLifecycle(lifecycle);
    }

    [[nodiscard]] auto PhysicalizeFrameGraph(frame_graph::FrameGraph& graph,
                                             rhi::FrameResourceContext frameResource,
                                             rhi::GpuRetirementToken rollbackToken)
        -> Result<frame_graph::FrameGraphPhysicalization> override {
        return controls_->PhysicalizeFrameGraph(graph, frameResource, rollbackToken);
    }

    [[nodiscard]] auto SubmitPhysicalizedFrame(rhi::FrameResourceContext frameResource,
                                               rhi::GpuRetirementToken token)
        -> Result<void> override {
        return controls_->SubmitPhysicalizedFrame(frameResource, token);
    }

    [[nodiscard]] auto AbortPhysicalizedFrame(rhi::FrameResourceContext frameResource,
                                              rhi::GpuRetirementToken token)
        -> Result<void> override {
        return controls_->AbortPhysicalizedFrame(frameResource, token);
    }

  private:
    render_pipeline_forward::ForwardRuntimeControls* controls_ = nullptr;
};

class ForwardRenderRuntimeProvider final : public render_runtime::RenderRuntimePipelineProvider {
  public:
    ForwardRenderRuntimeProvider()
        : descriptor_(render::RenderRegistryDescriptor{
              .entryId =
                  render::RenderRegistryEntryId{
                      render_pipeline_forward::kForwardRenderPipelineId.value},
              .extensionDomain = "render.pipeline",
              .declaringModuleId = "duct_render_pipeline_forward",
              .declaringPluginId = "duct.builtin.forward",
              .lifecycle = render::RenderRegistryLifecycleCompatibility::RuntimeAndEditor,
              .capabilityRequirements = {},
          }) {}

    [[nodiscard]] auto PipelineId() const noexcept -> render::RenderPipelineId override {
        return render_pipeline_forward::kForwardRenderPipelineId;
    }

    [[nodiscard]] auto Descriptor() const noexcept
        -> const render::RenderRegistryDescriptor& override {
        return descriptor_;
    }

    [[nodiscard]] auto
    Create(const render_runtime::RenderRuntimePipelineCreateRequest& request) const
        -> Result<render_runtime::RenderRuntimePipelineCreation> override {
        if (request.pipelineId != render_pipeline_forward::kForwardRenderPipelineId) {
            return Result<render_runtime::RenderRuntimePipelineCreation>::Err(
                ErrorCode::InvalidData,
                "ForwardRenderRuntimeProvider requires pipeline id '" +
                    render_pipeline_forward::kForwardRenderPipelineId.value + "'",
                duct::ErrorSubsystem::Rendering);
        }

        render_pipeline_forward::ForwardRenderPipeline pipeline;
        render_pipeline_forward::ForwardRenderPipelineAssemblyServices assemblyServices{
            render_pipeline_forward::ForwardRenderPipelineCreateDesc{
                .runtime = ToForwardRuntimeContext(request.context),
                .shaderLibrary = request.shaderLibrary,
                .options = ToForwardOptions(request.options),
            }};
        auto instance = pipeline.CreateInstance(render::RenderPipelineCreateContext{
            .pipelineId = request.pipelineId,
            .capabilities = request.capabilities,
            .assemblyServices = &assemblyServices,
        });
        if (instance.IsErr()) {
            return duct::PropagateError(std::move(instance).TakeError(),
                                        "ForwardRenderRuntimeProvider pipeline creation failed");
        }

        auto baseInstance = std::move(instance).Unwrap();
        auto* controls =
            dynamic_cast<render_pipeline_forward::ForwardRuntimeControls*>(baseInstance.get());
        if (controls == nullptr) {
            return Result<render_runtime::RenderRuntimePipelineCreation>::Err(
                ErrorCode::InvalidData,
                "ForwardRenderRuntimeProvider pipeline did not expose ForwardRuntimeControls",
                duct::ErrorSubsystem::Rendering);
        }
        return Result<render_runtime::RenderRuntimePipelineCreation>::Ok(
            render_runtime::RenderRuntimePipelineCreation{
                .instance = std::move(baseInstance),
                .controls = std::make_unique<ForwardRuntimeControlAdapter>(*controls),
            });
    }

  private:
    render::RenderRegistryDescriptor descriptor_;
};

} // namespace

auto CreateForwardRenderRuntimeProvider()
    -> std::unique_ptr<render_runtime::RenderRuntimePipelineProvider> {
    return std::make_unique<ForwardRenderRuntimeProvider>();
}

} // namespace duct::render_pipeline_forward_runtime
