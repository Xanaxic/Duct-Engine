#include "engine/rendering/pipelines/forward_runtime_provider/forward_runtime_provider.h"

#include "engine/core/error/error_code.h"
#include "engine/rendering/pipelines/forward/forward_render_pipeline_internal.h"

#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace duct::render_pipeline_forward_runtime {

namespace {

[[nodiscard]] auto ToForwardDevice(const render_runtime::PipelineDeviceServices& device)
    -> render_pipeline_forward::DeviceServices {
    return render_pipeline_forward::DeviceServices{
        .rhiDevice = device.rhiDevice,
        .gpuRuntime = device.gpuRuntime,
        .assetRegistry = device.assetRegistry,
        .resourceRegistry = device.resourceRegistry,
        .primaryPresentationTarget = device.primaryPresentationTarget,
        .materialTextureReader = device.materialTextureReader,
    };
}

[[nodiscard]] auto ToForwardOptions(const render_runtime::CreateOptions& options)
    -> render_pipeline_forward::PipelineCreateOptions {
    return render_pipeline_forward::PipelineCreateOptions{
        .output = options.output == render_runtime::ViewportOutput::ViewportTexture
                      ? render_pipeline_forward::ViewportOutput::ViewportTexture
                      : render_pipeline_forward::ViewportOutput::Swapchain,
        .preserveSceneDepth = options.preserveSceneDepth,
        .environmentPolicy =
            options.environmentPolicy == render_runtime::EnvironmentPolicy::AllowNoEnvironment
                ? render_pipeline_forward::EnvironmentPolicy::AllowNoEnvironment
                : render_pipeline_forward::EnvironmentPolicy::RequireActiveEnvironment,
        .viewportColorFormat = options.viewportColorFormat,
    };
}

[[nodiscard]] auto
ToRuntimeDiagnostics(const render_pipeline_forward::PipelineFrameDiagnostics& diagnostics) noexcept
    -> render_runtime::FrameDiagnostics {
    return render_runtime::FrameDiagnostics{
        .reflectionProbes = diagnostics.reflectionProbes,
        .lightingPreviewUploadFailed = diagnostics.lightingPreviewUploadFailed,
        .reflectionShadowBudgetExceeded = diagnostics.reflectionShadowBudgetExceeded,
        .allowedNoEnvironmentUseCount = diagnostics.allowedNoEnvironmentUseCount,
        .preparedGeometryCount = diagnostics.preparedGeometryCount,
        .objectMask = diagnostics.objectMask,
        .residency = diagnostics.residency,
        .transientMemory = diagnostics.transientMemory,
        .materialBindings = diagnostics.materialBindings,
        .submittedColorMaterials = diagnostics.submittedColorMaterials,
        .canceledColorMaterials = diagnostics.canceledColorMaterials,
    };
}

class ForwardRuntimeControlAdapter final : public render_runtime::PipelineControls {
  public:
    explicit ForwardRuntimeControlAdapter(
        render_pipeline_forward::RuntimeControls& controls) noexcept
        : controls_(&controls) {}

    void
    SetFrameResourceContext(std::optional<rhi::FrameResourceContext> context) noexcept override {
        controls_->SetFrameResourceContext(context);
    }

    void OnFramebufferResized(std::uint32_t width, std::uint32_t height) override {
        controls_->OnFramebufferResized(width, height);
    }

    void Shutdown() override { controls_->Shutdown(); }

    void InvalidateFrameInputs() noexcept override { controls_->InvalidateFrameInputs(); }

    [[nodiscard]] auto GetPersistentOutput(const render::OutputId& outputId) const noexcept
        -> std::optional<render::OutputTexture> override {
        return controls_->GetPersistentOutput(outputId);
    }

    [[nodiscard]] auto GetPublishedSceneColor(const render::OutputId& outputId) const noexcept
        -> std::optional<render::ColorGraphBinding> override {
        return controls_->GetPublishedSceneColor(outputId);
    }

    [[nodiscard]] auto GetPublishedSceneDepth(const render::OutputId& outputId) const noexcept
        -> std::optional<render::DepthGraphBinding> override {
        return controls_->GetPublishedSceneDepth(outputId);
    }

    [[nodiscard]] auto GetPublishedSceneViewNormal(const render::OutputId& outputId) const noexcept
        -> std::optional<render::GraphTextureBinding> override {
        return controls_->GetPublishedSceneViewNormal(outputId);
    }

    [[nodiscard]] auto GetPublishedDisplayColor(const render::OutputId& outputId) const noexcept
        -> std::optional<render::ColorGraphBinding> override {
        return controls_->GetPublishedDisplayColor(outputId);
    }

    [[nodiscard]] auto AcquireRayBuildMesh(resource::Handle<resource::MeshResource> handle)
        -> Result<render::RayBuildMeshLease> override {
        return controls_->AcquireRayBuildMesh(handle);
    }

    [[nodiscard]] auto GetMaterialStreamingMetrics() const noexcept
        -> render::MaterialStreamingMetrics override {
        return controls_->GetMaterialStreamingMetrics();
    }

    [[nodiscard]] auto GetFrameDiagnostics() const noexcept
        -> render_runtime::FrameDiagnostics override {
        return ToRuntimeDiagnostics(controls_->GetFrameDiagnostics());
    }

    [[nodiscard]] auto PrepareLightmap(resource::Handle<resource::LightmapResource> handle)
        -> Result<bool> override {
        return controls_->PrepareLightmap(handle);
    }

    [[nodiscard]] auto GetOutputContent(const render::OutputId& outputId) const
        -> std::optional<render::OutputContent> override {
        return controls_->GetOutputContent(outputId);
    }

    [[nodiscard]] auto SetFrameSettings(render_runtime::PipelineFrameSettings settings)
        -> Result<void> override {
        render_pipeline_forward::PipelineFrameSettings forward{
            .serial = settings.serial,
            .deltaSeconds = settings.deltaSeconds,
            .temporalAntiAliasing = settings.temporalAntiAliasing,
            .queueBatches = settings.queueBatches};
        for (auto& view : settings.views) {
            render_pipeline_forward::ViewShading shading;
            if (const auto* wireframe =
                    std::get_if<render_runtime::ViewWireframeShading>(&view.shading)) {
                shading = render_pipeline_forward::ViewWireframeShading{wireframe->color};
            }
            forward.views.push_back(render_pipeline_forward::PipelineViewSettings{
                .outputId = std::move(view.outputId),
                .clearColor = view.clearColor,
                .shading = shading,
                .indirectLightingView = view.indirectLightingView,
                .objectMask = std::move(view.objectMask),
                .owner = view.owner,
                .displayNamePrefix = view.displayNamePrefix,
                .captureReflectionRadiance = view.captureReflectionRadiance,
                .materialTextureRole = view.materialTextureRole,
                .reflectionShadows = std::move(view.reflectionShadows),
                .enableDepthNormalPrepass = view.enableDepthNormalPrepass,
                .requestSceneDepthReadback = view.requestSceneDepthReadback,
                .requestSceneMotionReadback = view.requestSceneMotionReadback,
                .irradianceVolume = view.irradianceVolume,
                .reflectionProbePreviews = std::move(view.reflectionProbePreviews),
                .irradianceProbePreview = view.irradianceProbePreview,
            });
        }
        return controls_->SetFrameSettings(std::move(forward));
    }

    [[nodiscard]] auto ConfigureOverlayPasses(render::OverlaySetDesc overlaySet)
        -> Result<void> override {
        return controls_->ConfigureOverlayPasses(std::move(overlaySet));
    }

    auto ClearOverlayPasses() -> Result<void> override { return controls_->ClearOverlayPasses(); }

    [[nodiscard]] auto BindFrameLifecycle(render::FrameLifecycle& lifecycle)
        -> Result<void> override {
        return controls_->BindFrameLifecycle(lifecycle);
    }

    [[nodiscard]] auto PhysicalizeFrameGraph(frame_graph::Graph& graph,
                                             rhi::FrameResourceContext frameResource,
                                             rhi::GpuRetirementToken rollbackToken)
        -> Result<frame_graph::Physicalization> override {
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
    render_pipeline_forward::RuntimeControls* controls_ = nullptr;
};

class ForwardRuntimeProvider final : public render_runtime::PipelineProvider {
  public:
    ForwardRuntimeProvider()
        : descriptor_(render::RegistryDescriptor{
              .entryId = render::RegistryEntryId{render_pipeline_forward::kRenderPipelineId.value},
              .extensionDomain = "render.pipeline",
              .declaringModuleId = "duct_render_pipeline_forward",
              .declaringPluginId = "duct.builtin.forward",
              .lifecycle = render::RegistryLifecycleCompatibility::RuntimeAndEditor,
              .capabilityRequirements = {},
          }) {}

    [[nodiscard]] auto PipelineId() const noexcept -> render::PipelineId override {
        return render_pipeline_forward::kRenderPipelineId;
    }

    [[nodiscard]] auto Descriptor() const noexcept -> const render::RegistryDescriptor& override {
        return descriptor_;
    }

    [[nodiscard]] auto Create(const render_runtime::PipelineCreateRequest& request) const
        -> Result<render_runtime::PipelineCreation> override {
        if (request.pipelineId != render_pipeline_forward::kRenderPipelineId) {
            return Result<render_runtime::PipelineCreation>::Err(
                ErrorCode::InvalidData,
                "ForwardRenderRuntimeProvider requires pipeline id '" +
                    render_pipeline_forward::kRenderPipelineId.value + "'",
                duct::ErrorSubsystem::Rendering);
        }

        render_pipeline_forward::Pipeline pipeline;
        render_pipeline_forward::PipelineAssemblyServices assemblyServices{
            render_pipeline_forward::PipelineCreateDesc{
                .device = ToForwardDevice(request.device),
                .shaderLibrary = request.shaderLibrary,
                .options = ToForwardOptions(request.options),
                .sceneSource = &request.sceneSource,
                .initialAntiAliasing = request.initialAntiAliasing,
            }};
        auto instance = pipeline.CreateInstance(render::PipelineCreateContext{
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
            dynamic_cast<render_pipeline_forward::RuntimeControls*>(baseInstance.get());
        if (controls == nullptr) {
            return Result<render_runtime::PipelineCreation>::Err(
                ErrorCode::InvalidData,
                "ForwardRenderRuntimeProvider pipeline did not expose ForwardRuntimeControls",
                duct::ErrorSubsystem::Rendering);
        }
        return Result<render_runtime::PipelineCreation>::Ok(render_runtime::PipelineCreation{
            .instance = std::move(baseInstance),
            .controls = std::make_unique<ForwardRuntimeControlAdapter>(*controls),
        });
    }

  private:
    render::RegistryDescriptor descriptor_;
};

} // namespace

auto CreateForwardRuntimeProvider() -> std::unique_ptr<render_runtime::PipelineProvider> {
    return std::make_unique<ForwardRuntimeProvider>();
}

} // namespace duct::render_pipeline_forward_runtime
