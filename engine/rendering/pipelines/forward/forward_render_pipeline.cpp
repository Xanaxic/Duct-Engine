#include "engine/rendering/pipelines/forward/forward_render_pipeline_internal.h"
#include "engine/resource/resource_types/irradiance_volume_resource.h"
#include "engine/resource/resource_types/reflection_probe_resource.h"

#include "engine/core/error/assert.h"
#include "engine/core/error/error_code.h"
#include "engine/core/error/result_macros.h"
#include "engine/core/identity/typed_guid.h"
#include "engine/core/log/log.h"
#include "engine/rendering/frame_graph/frame_graph.h"
#include "engine/rendering/frame_graph/frame_graph_physicalization_planner.h"
#include "engine/rendering/pipelines/forward/forward_frame_uniforms.h"
#include "engine/rendering/pipelines/forward/forward_shader_layout.h"
#include "engine/rendering/render_core/render_frame_lifecycle.h"
#include "engine/rendering/render_residency/render_residency_manager.h"
#include "engine/rendering/render_transient_runtime/frame_graph_physicalize.h"
#include "engine/rendering/rhi/rhi_command_list.h"
#include "engine/rendering/rhi/rhi_device.h"
#include "engine/rendering/rhi/rhi_rendering.h"
#include "engine/rendering/rhi/rhi_timestamp.h"
#include "engine/rendering/scene_renderer/render_item.h"
#include "engine/rendering/scene_renderer/render_scene_source.h"
#include "engine/rendering/shader_system/shader_types.h"
#include "engine/scene/components/environment.h"

#include <algorithm>
#include <bit>
#include <cmath>
#include <memory>
#include <span>
#include <string>
#include <unordered_set>
#include <utility>

namespace duct::render_pipeline_forward {

namespace {
auto AllowsTaa(const PipelineViewSettings& view, const scene_renderer::RenderSceneFrame& frame)
    -> bool {
    return view.enableDepthNormalPrepass && !view.captureIrradiance &&
           !view.captureReflectionRadiance &&
           std::holds_alternative<ViewLitShading>(view.shading) &&
           view.indirectLightingView == render::IndirectLightingView::Normal &&
           frame.view.extent.width >= 2 && frame.view.extent.height >= 2 &&
           frame.view.camera.hasActiveCamera;
}

constexpr auto Halton(std::uint32_t index, std::uint32_t base) noexcept -> float {
    const float reciprocal = 1.0F / static_cast<float>(base);
    float place = reciprocal;
    float value = 0.0F;
    while (index != 0) {
        value += static_cast<float>(index % base) * place;
        index /= base;
        place *= reciprocal;
    }
    return value;
}

auto CpuIrradianceVolumes(const scene_renderer::RenderIrradianceVolume* source,
                          const resource::Registry& resources)
    -> Result<std::vector<render_residency::IrradianceVolumeInput>> {
    std::vector<render_residency::IrradianceVolumeInput> result;
    const auto append = [&](const scene_renderer::RenderIrradianceVolume& input) -> Result<void> {
        const auto* handle =
            std::get_if<resource::Handle<resource::IrradianceVolumeResource>>(&input);
        if (!handle)
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "An authored irradiance set must contain resource versions",
                                     ErrorSubsystem::Rendering);
        DUCT_TRY_ASSIGN(auto resource, resources.Get(*handle));
        result.push_back({*handle, resource.get()});
        return Result<void>::Ok();
    };
    if (source) {
        if (const auto* set =
                std::get_if<std::shared_ptr<const scene_renderer::IrradianceVolumeSet>>(source)) {
            if (!*set || (*set)->regions.size() > render::kIrradianceVolumeSlots)
                return Result<decltype(result)>::Err(
                    ErrorCode::InvalidData, "Irradiance set exceeds the supported volume count",
                    ErrorSubsystem::Rendering);
            for (const auto& region : (*set)->regions)
                if (region.source)
                    DUCT_TRY(append(*region.source));
        } else if (std::holds_alternative<resource::Handle<resource::IrradianceVolumeResource>>(
                       *source))
            DUCT_TRY(append(*source));
    }
    std::ranges::sort(result, [](const auto& a, const auto& b) {
        const auto& x = a.volume.get().GetDesc();
        const auto& y = b.volume.get().GetDesc();
        return render_assets::IrradianceRegionPrecedes(x.grid, x.volumeId, y.grid, y.volumeId);
    });
    return Result<decltype(result)>::Ok(std::move(result));
}

constexpr std::uint32_t kRequiredPushConstantBytes = 64;
constexpr std::uint32_t kRequiredBindGroups = 3;
constexpr log::Category kLogCategory{"ForwardRenderPipeline"};

// Called exactly once after a successful BeginRendering, including failed draw/setup paths.
[[nodiscard]] auto EndRendering(rhi::CommandList& commandList, Result<void> draw) -> Result<void> {
    auto ended = commandList.EndRendering();
    if (draw.IsErr()) {
        auto error = std::move(draw).TakeError();
        if (ended.IsErr()) {
            error = std::move(error).WithRelated(std::move(ended).TakeError());
        }
        return Result<void>::Err(std::move(error));
    }
    return ended;
}

[[nodiscard]] auto ValidateOverlaySet(const render::OverlaySetDesc& overlaySet,
                                      bool preserveSceneDepth) -> Result<void> {
    std::unordered_set<std::string> ids;
    for (std::size_t overlayIndex = 0; overlayIndex < overlaySet.passes.size(); ++overlayIndex) {
        const auto& overlay = overlaySet.passes[overlayIndex];
        if (overlay.id.empty()) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "ConfigureOverlayPasses overlay pass id must not be empty",
                                     duct::ErrorSubsystem::Rendering);
        }
        if (!ids.insert(overlay.id).second) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "ConfigureOverlayPasses duplicate overlay pass id: " +
                                         overlay.id,
                                     duct::ErrorSubsystem::Rendering);
        }
        if (overlay.readsSceneDepth && !preserveSceneDepth) {
            return Result<void>::Err(
                ErrorCode::InvalidData,
                "ConfigureOverlayPasses overlay pass '" + overlay.id +
                    "' requires preserveSceneDepth=true in ForwardPipelineCreateOptions",
                duct::ErrorSubsystem::Rendering);
        }
        if (!overlay.pass) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "ConfigureOverlayPasses overlay pass '" + overlay.id +
                                         "' is null",
                                     duct::ErrorSubsystem::Rendering);
        }
    }
    return Result<void>::Ok();
}

[[nodiscard]] auto ValidateFeatureProfile(const rhi::FeatureProfile& profile) -> Result<void> {
    switch (profile.backend) {
    case rhi::Backend::Vulkan:
    case rhi::Backend::D3D12:
        break;
    }

    if (profile.maxPushConstantBytes < kRequiredPushConstantBytes) {
        return Result<void>::Err(
            ErrorCode::InvalidData,
            "ForwardRenderPipeline requires at least 64 bytes of push constants",
            duct::ErrorSubsystem::Rendering);
    }
    if (profile.maxBindGroups < kRequiredBindGroups) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "ForwardRenderPipeline requires at least 3 bind groups",
                                 duct::ErrorSubsystem::Rendering);
    }
    if (!profile.supportsCombinedImageSampler) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "ForwardRenderPipeline requires combined image sampler bindings",
                                 duct::ErrorSubsystem::Rendering);
    }
    return Result<void>::Ok();
}

[[nodiscard]] auto ValidateCreateDesc(const PipelineCreateDesc& desc) -> Result<void> {
    if (desc.device.rhiDevice == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "ForwardRenderPipeline requires an RHI device",
                                 duct::ErrorSubsystem::Rendering);
    }
    auto featureProfile = ValidateFeatureProfile(desc.device.rhiDevice->GetFeatureProfile());
    if (featureProfile.IsErr()) {
        return featureProfile;
    }
    if (!desc.device.primaryPresentationTarget.IsValid()) {
        return Result<void>::Err(
            ErrorCode::InvalidData,
            "ForwardPipelineDeviceServices is missing the primary presentation target",
            duct::ErrorSubsystem::Rendering);
    }
    if (desc.device.gpuRuntime == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "ForwardPipelineDeviceServices is missing GpuRuntime",
                                 duct::ErrorSubsystem::Rendering);
    }
    if (desc.device.assetRegistry == nullptr || desc.device.resourceRegistry == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "ForwardPipelineDeviceServices is missing resource services",
                                 duct::ErrorSubsystem::Rendering);
    }
    if (desc.sceneSource == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "ForwardRenderPipeline requires a scene source",
                                 duct::ErrorSubsystem::Rendering);
    }
    return Result<void>::Ok();
}

} // namespace

PipelineAssemblyServices::PipelineAssemblyServices(PipelineCreateDesc desc) noexcept
    : desc_(std::move(desc)) {}

auto PipelineAssemblyServices::PipelineId() const noexcept -> render::PipelineId {
    return kRenderPipelineId;
}

auto PipelineAssemblyServices::Desc() const noexcept -> const PipelineCreateDesc& {
    return desc_;
}

auto PipelineInstance::Create(PipelineCreateDesc desc)
    -> Result<std::unique_ptr<PipelineInstance>> {
    auto validation = ValidateCreateDesc(desc);
    if (validation.IsErr()) {
        return Result<std::unique_ptr<PipelineInstance>>::Err(std::move(validation).TakeError());
    }

    auto instance = std::unique_ptr<PipelineInstance>(new PipelineInstance());
    instance->device_ = desc.device;
    instance->sceneSource_ = desc.sceneSource;
    instance->environmentPolicy_ = desc.options.environmentPolicy;
    instance->preserveSceneDepth_ = desc.options.preserveSceneDepth;

    auto& rhiDevice = *desc.device.rhiDevice;
    auto failError = [&rhiDevice,
                      &instance](Error error) -> Result<std::unique_ptr<PipelineInstance>> {
        rhiDevice.WaitIdle();
        instance->DestroyOwners();
        return Result<std::unique_ptr<PipelineInstance>>::Err(std::move(error));
    };
    auto fail = [&](ErrorCode code,
                    std::string message) -> Result<std::unique_ptr<PipelineInstance>> {
        return failError(Error(code, std::move(message), ErrorSubsystem::Rendering));
    };

    const rhi::Format sceneDepthFormat = rhiDevice.GetPreferredDepthFormat();
    if (sceneDepthFormat == rhi::Format::Undefined) {
        return fail(ErrorCode::InvalidData,
                    "ForwardRenderPipeline requires a depth attachment format, but the device "
                    "supports none of the preferred depth formats");
    }

    const rhi::Backend backend = rhiDevice.GetBackend();
    shader::VariantKey sceneKey{
        .shader = shader::Id{"scene_renderer.forward"},
        .variant = "standard_pbr",
        .entryPoint = shader::EntryPointId{"main"},
    };
    shader::VariantKey skyboxKey{
        .shader = shader::Id{"scene_renderer.skybox"},
        .variant = "default",
        .entryPoint = shader::EntryPointId{"main"},
    };
    shader::VariantKey tonemapKey{
        .shader = shader::Id{"postprocess.tonemap"},
        .variant = "default",
        .entryPoint = shader::EntryPointId{"main"},
    };

    auto sceneVertPackage =
        desc.shaderLibrary.FindVariantStage(sceneKey, shader::Stage::Vertex, backend);
    if (sceneVertPackage.IsErr()) {
        return failError(std::move(sceneVertPackage).TakeError());
    }
    auto sceneFragPackage =
        desc.shaderLibrary.FindVariantStage(sceneKey, shader::Stage::Fragment, backend);
    if (sceneFragPackage.IsErr()) {
        return failError(std::move(sceneFragPackage).TakeError());
    }
    auto skyboxVertPackage =
        desc.shaderLibrary.FindVariantStage(skyboxKey, shader::Stage::Vertex, backend);
    if (skyboxVertPackage.IsErr()) {
        return failError(std::move(skyboxVertPackage).TakeError());
    }
    auto skyboxFragPackage =
        desc.shaderLibrary.FindVariantStage(skyboxKey, shader::Stage::Fragment, backend);
    if (skyboxFragPackage.IsErr()) {
        return failError(std::move(skyboxFragPackage).TakeError());
    }
    auto tonemapVertPackage =
        desc.shaderLibrary.FindVariantStage(tonemapKey, shader::Stage::Vertex, backend);
    if (tonemapVertPackage.IsErr()) {
        return failError(std::move(tonemapVertPackage).TakeError());
    }
    auto tonemapFragPackage =
        desc.shaderLibrary.FindVariantStage(tonemapKey, shader::Stage::Fragment, backend);
    if (tonemapFragPackage.IsErr()) {
        return failError(std::move(tonemapFragPackage).TakeError());
    }

    const shader::VariantKey irradiancePreviewKey{
        .shader = {"scene_renderer.irradiance_probe_preview"},
        .variant = "default",
        .entryPoint = {"main"}};
    auto irradiancePreviewVertex =
        desc.shaderLibrary.FindVariantStage(irradiancePreviewKey, shader::Stage::Vertex, backend);
    if (irradiancePreviewVertex.IsErr())
        return failError(std::move(irradiancePreviewVertex).TakeError());
    shader::Reflection sceneReflection;
    MergeShaderReflection(sceneReflection, sceneVertPackage.Unwrap().reflection);
    MergeShaderReflection(sceneReflection, sceneFragPackage.Unwrap().reflection);
    MergeShaderReflection(sceneReflection, irradiancePreviewVertex.Unwrap().reflection);
    const shader::PipelineLayoutDescriptor sceneLayout =
        shader::BuildPipelineLayoutDescriptor(sceneReflection);
    const shader::PipelineCacheCompatibilityReport sceneLayoutReport =
        shader::ValidatePipelineLayoutCompatibility(sceneReflection, sceneLayout);
    if (!sceneLayoutReport.compatible) {
        return fail(ErrorCode::InvalidData, "Forward shader reflection/layout mismatch: " +
                                                sceneLayoutReport.diagnostics.front());
    }

    auto materialBindings =
        MaterialBindings::Create(rhiDevice, *desc.device.gpuRuntime, sceneLayout);
    if (materialBindings.IsErr()) {
        return failError(std::move(materialBindings).TakeError());
    }
    instance->materialBindings_ = std::move(materialBindings).Unwrap();

    auto environment = Environment::Create(rhiDevice, *desc.device.gpuRuntime, sceneLayout);
    if (environment.IsErr()) {
        return failError(std::move(environment).TakeError());
    }
    instance->environment_ = std::move(environment).Unwrap();
    instance->localShaderLibrary_ = std::make_unique<shader::Library>(desc.shaderLibrary);

    instance->targetConfig_ = FrameTargetsConfig{
        .device = desc.device.rhiDevice,
        .gpuRuntime = desc.device.gpuRuntime,
        .output = desc.options.output,
        .sceneColorFormat = kSceneColorFormat,
        .sceneDepthFormat = sceneDepthFormat,
        .viewportColorFormat = desc.options.viewportColorFormat,
    };
    auto postChainConfig = instance->postChain_.Configure(postprocess::PostChainConfig{
        .gpuRuntime = desc.device.gpuRuntime,
        .tonemapVertexShader =
            {
                .format = tonemapVertPackage.Unwrap().bytecode.format,
                .bytecode = std::span<const std::byte>{tonemapVertPackage.Unwrap().bytecode.bytes},
                .entryPoint = tonemapVertPackage.Unwrap().entryPoint.value.c_str(),
                .debugName = "tonemap_vert",
            },
        .tonemapFragmentShader =
            {
                .format = tonemapFragPackage.Unwrap().bytecode.format,
                .bytecode = std::span<const std::byte>{tonemapFragPackage.Unwrap().bytecode.bytes},
                .entryPoint = tonemapFragPackage.Unwrap().entryPoint.value.c_str(),
                .debugName = "tonemap_frag",
            },
        .shaders = instance->localShaderLibrary_.get(),
    });
    if (postChainConfig.IsErr()) {
        return failError(std::move(postChainConfig).TakeError());
    }

    // Default geometry also loads prepass and clipped-shadow shaders after Create returns.
    auto geometry = GeometryPass::Create(
        rhiDevice, sceneVertPackage.Unwrap(), sceneFragPackage.Unwrap(),
        instance->materialBindings_->FrameLayout(),
        instance->materialBindings_->WireframeFrameLayout(),
        instance->materialBindings_->MaterialLayout(), instance->environment_->Layout(),
        instance->targetConfig_.sceneColorFormat, instance->targetConfig_.sceneDepthFormat,
        sceneLayout.pushConstants, *instance->localShaderLibrary_);
    if (geometry.IsErr()) {
        return failError(std::move(geometry).TakeError());
    }
    instance->geometry_ = std::move(geometry).Unwrap();

    auto sky = HdriSkyPass::Create(
        rhiDevice, skyboxVertPackage.Unwrap(), skyboxFragPackage.Unwrap(),
        instance->geometry_->PipelineLayout(), instance->targetConfig_.sceneColorFormat,
        instance->targetConfig_.sceneDepthFormat);
    if (sky.IsErr()) {
        return failError(std::move(sky).TakeError());
    }
    instance->sky_ = std::move(sky).Unwrap();
    auto previews = ReflectionProbePreviewPass::Create(
        rhiDevice, *desc.device.gpuRuntime, desc.shaderLibrary,
        instance->materialBindings_->FrameLayout(), instance->targetConfig_.sceneColorFormat,
        instance->targetConfig_.sceneDepthFormat);
    if (previews.IsErr())
        return failError(std::move(previews).TakeError());
    instance->reflectionProbePreviews_ = std::move(previews).Unwrap();
    auto irradiancePreviews = IrradianceProbePreviewPass::Create(
        rhiDevice, desc.shaderLibrary, instance->materialBindings_->FrameLayout(),
        instance->targetConfig_.sceneColorFormat, instance->targetConfig_.sceneDepthFormat);
    if (irradiancePreviews.IsErr())
        return failError(std::move(irradiancePreviews).TakeError());
    instance->irradianceProbePreviews_ = std::move(irradiancePreviews).Unwrap();

    auto objectMaskPass = IndexedObjectMaskPass::Create(IndexedObjectMaskPassCreateDesc{
        .device = &rhiDevice,
        .shaderLibrary = &desc.shaderLibrary,
    });
    if (objectMaskPass.IsErr()) {
        return failError(std::move(objectMaskPass).TakeError());
    }
    instance->objectMaskPass_ = std::move(objectMaskPass).Unwrap();

    auto targetInfoResult =
        rhiDevice.GetPresentationTargetInfo(desc.device.primaryPresentationTarget);
    if (targetInfoResult.IsErr()) {
        return failError(std::move(targetInfoResult).TakeError());
    }
    const auto targetInfo = targetInfoResult.Unwrap();
    auto postPrepare =
        instance->postChain_.Prepare(desc.options.output == ViewportOutput::ViewportTexture
                                         ? instance->targetConfig_.viewportColorFormat
                                         : targetInfo.colorFormat);
    if (postPrepare.IsErr()) {
        return failError(std::move(postPrepare).TakeError());
    }

    instance->residency_ = std::make_unique<render_residency::Manager>(
        rhiDevice, *desc.device.gpuRuntime, instance->materialBindings_->MaterialLayout(),
        instance->environment_->Layout());

    log::Write(log::Level::Info, kLogCategory, "Forward render pipeline created (%ux%u)",
               targetInfo.width, targetInfo.height);
    return Result<std::unique_ptr<PipelineInstance>>::Ok(std::move(instance));
}

PipelineInstance::~PipelineInstance() {
    Shutdown();
}

void PipelineInstance::DestroyOwners() noexcept {
    if (cameraMedium_.IsPrepared() && !device_.rhiDevice->IsDeviceLost()) {
        auto retired = device_.rhiDevice
                           ->IssueCompletedRetirementToken(rhi::GpuQueueClass::Graphics,
                                                           "camera_medium_shutdown")
                           .AndThen([&](auto token) -> Result<void> {
                               for (auto& [id, view] : views_)
                                   DUCT_TRY(cameraMedium_.RetireView(view->medium, token));
                               return cameraMedium_.Destroy(token);
                           });
        if (retired.IsErr())
            Fatal("ForwardRenderPipeline", retired.GetError());
    }
    if (fogPass_.IsPrepared() && !device_.rhiDevice->IsDeviceLost()) {
        auto retired = device_.rhiDevice
                           ->IssueCompletedRetirementToken(rhi::GpuQueueClass::Graphics,
                                                           "volumetric_fog_shutdown")
                           .AndThen([&](auto token) -> Result<void> {
                               for (auto& [id, view] : views_)
                                   DUCT_TRY(fogPass_.RetireView(view->volumetricFog, token));
                               return fogPass_.Destroy(token);
                           });
        if (retired.IsErr())
            Fatal("ForwardRenderPipeline", retired.GetError());
    }
    if (physicalSky_.IsPrepared() && !device_.rhiDevice->IsDeviceLost()) {
        auto result = device_.rhiDevice
                          ->IssueCompletedRetirementToken(rhi::GpuQueueClass::Graphics,
                                                          "physical_sky_shutdown")
                          .AndThen([&](auto token) -> Result<void> {
                              for (auto& [id, view] : views_)
                                  DUCT_TRY(physicalSky_.RetireView(view->physicalSky, token));
                              return physicalSky_.Destroy(token);
                          });
        if (result.IsErr())
            Fatal("ForwardRenderPipeline", result.GetError());
    }
    residency_.reset();
    objectMaskPass_.reset();
    reflectionProbePreviews_.reset();
    irradianceProbePreviews_.reset();
    sky_.reset();
    if (device_.rhiDevice && !device_.rhiDevice->IsDeviceLost()) {
        for (auto& entry : localShadowPlaneSlots_)
            for (auto& slot : entry.second)
                if (auto retired = RetireLocalShadowPlaneSlot(slot); retired.IsErr())
                    Fatal("ForwardRenderPipeline", retired.GetError());
        if (temporal_.HasResources() || gtao_.IsPrepared() || contactShadows_.IsPrepared() ||
            lightShafts_.IsPrepared()) {
            auto retired =
                device_.rhiDevice
                    ->IssueCompletedRetirementToken(rhi::GpuQueueClass::Graphics,
                                                    "forward_screen_space_shutdown")
                    .AndThen([&](auto token) -> Result<void> {
                        for (auto& [id, view] : views_) {
                            DUCT_TRY(
                                TemporalPass::Retire(*device_.gpuRuntime, view->temporal, token));
                            DUCT_TRY(GtaoPass::Retire(*device_.gpuRuntime, view->gtaoSlots, token));
                            DUCT_TRY(ContactShadowPass::Retire(*device_.gpuRuntime,
                                                               view->contactSlots, token));
                            DUCT_TRY(LightShaftPass::Retire(*device_.gpuRuntime,
                                                            view->lightShaftSlots, token));
                        }
                        DUCT_TRY(temporal_.Destroy(*device_.gpuRuntime, token));
                        DUCT_TRY(gtao_.Destroy(*device_.gpuRuntime, token));
                        DUCT_TRY(contactShadows_.Destroy(*device_.gpuRuntime, token));
                        return lightShafts_.Destroy(*device_.gpuRuntime, token);
                    });
            if (retired.IsErr())
                Fatal("ForwardRenderPipeline", retired.GetError());
        }
        for (auto& [id, view] : views_) {
            if (view->lightSlots.empty())
                continue;
            auto token = device_.rhiDevice->IssueCompletedRetirementToken(
                rhi::GpuQueueClass::Graphics, "local_light_shutdown");
            if (token.IsErr())
                Fatal("ForwardRenderPipeline", token.GetError().Message());
            for (auto& slot : view->lightSlots) {
                auto retired =
                    LightClusterProgram::Retire(*device_.gpuRuntime, slot, token.Unwrap());
                if (retired.IsErr())
                    Fatal("ForwardRenderPipeline", retired.GetError().Message());
            }
        }
        lightClusters_.Destroy(*device_.rhiDevice);
    }
    for (auto& geometry : clusteredGeometry_)
        geometry.reset();
    for (auto& geometry : lightmappedGeometry_)
        geometry.reset();
    geometry_.reset();
    localGeometry_.reset();
    if (clipPlaneLayout_.IsValid()) {
        device_.rhiDevice->DestroyBindGroupLayout(clipPlaneLayout_);
        clipPlaneLayout_.Reset();
    }
    localShaderLibrary_.reset();
    environment_.reset();
    materialBindings_.reset();
    postChain_.DestroyResourcesOrFatal();
    for (auto& [id, view] : views_) {
        view->targets.DestroyResourcesOrFatal();
    }
    views_.clear();
    activeViews_.clear();
    localShadowWorlds_.clear();
    localShadowPlaneSlots_.clear();
    localShadowHistory_.clear();
}

auto PipelineInstance::BeginFrame(const render::FrameBeginContext& context) -> Result<void> {
    DUCT_TRY(RetireDetachedShadowPlanes(), "Retiring detached world shadow planes");
    auto begin = frameState_.BeginFrame();
    if (begin.IsOk()) {
        frameDiagnostics_.lightingPreviewUploadFailed = false;
        activeFrameSerial_ = context.snapshot.serial;
        // Owner-thread residency clock tick at the frame boundary. The budget snapshot is a small
        // value type (one GpuRuntime query, no provider wired yet) and ApplyMemoryPressure scans
        // candidates only under Warning/Critical; Normal advances the last-use clock and returns
        // before any eviction, so this stays a cheap per-frame call with no frame-order effect.
        (void)residency_->ReleaseUnloadedResources(*device_.resourceRegistry);
        (void)residency_->ApplyMemoryPressure(device_.gpuRuntime->CaptureMemoryBudgetSnapshot(),
                                              ++residencyFrameIndex_);
    }
    return begin;
}

auto PipelineInstance::EnsureGeometry(bool localReflections, bool clustered, bool lightmapped)
    -> Result<GeometryPass*> {
    auto& geometry = lightmapped ? lightmappedGeometry_[localReflections]
                     : clustered ? clusteredGeometry_[localReflections]
                                 : (localReflections ? localGeometry_ : geometry_);
    if (geometry)
        return Result<GeometryPass*>::Ok(geometry.get());
    const auto backend = device_.rhiDevice->GetBackend();
    const auto variants =
        SelectForwardShaderVariants(localReflections, clustered, lightmapped, false);
    DUCT_TRY_ASSIGN(auto vertex,
                    localShaderLibrary_->FindVariantStage({.shader = {"scene_renderer.forward"},
                                                           .variant = variants.vertex,
                                                           .entryPoint = {"main"}},
                                                          shader::Stage::Vertex, backend));
    DUCT_TRY_ASSIGN(auto fragment,
                    localShaderLibrary_->FindVariantStage({.shader = {"scene_renderer.forward"},
                                                           .variant = variants.fragment,
                                                           .entryPoint = {"main"}},
                                                          shader::Stage::Fragment, backend));
    auto reflection = vertex.reflection;
    MergeShaderReflection(reflection, fragment.reflection);
    const auto layout = shader::BuildPipelineLayoutDescriptor(reflection);
    auto frameLayout = materialBindings_->FrameLayout();
    if (clustered || lightmapped) {
        DUCT_TRY_ASSIGN(frameLayout,
                        materialBindings_->EnsureClusteredFrameLayout(layout, lightmapped));
    }
    if (localReflections)
        DUCT_TRY(environment_->EnsureLocalLayout(layout));
    DUCT_TRY_ASSIGN(
        geometry,
        GeometryPass::Create(
            *device_.rhiDevice, vertex, fragment, frameLayout,
            materialBindings_->WireframeFrameLayout(), materialBindings_->MaterialLayout(),
            localReflections ? environment_->LocalLayout() : environment_->Layout(),
            targetConfig_.sceneColorFormat, targetConfig_.sceneDepthFormat, layout.pushConstants,
            *localShaderLibrary_, localReflections, clustered, lightmapped));
    return Result<GeometryPass*>::Ok(geometry.get());
}

struct PipelineInstance::PreparedViewLighting {
    const scene_renderer::RenderSceneFrame* frame = nullptr;
    const scene_renderer::RenderIrradianceVolume* volume = nullptr;
    std::vector<render_residency::IrradianceVolumeInput> cpu;
};

auto PipelineInstance::UploadLightingPreviews(render::FrameSerial serial,
                                              std::span<PreparedViewLighting> lighting)
    -> Result<void> {
    std::optional<render_residency::UploadTransaction> transaction;
    for (std::size_t i = 0; i < lighting.size(); ++i) {
        const auto& settings = frameSettings_->views[i];
        auto& prepared = lighting[i];
        DUCT_TRY_ASSIGN(auto published, sceneSource_->ReadFrame(serial, settings.outputId));
        prepared.frame = &published.get();
        const auto& scene = prepared.frame->scene;
        prepared.volume = settings.captureReflectionRadiance && settings.irradianceVolume
                              ? settings.irradianceVolume.get()
                              : (scene.irradianceVolume ? &*scene.irradianceVolume : nullptr);
        DUCT_TRY_ASSIGN(prepared.cpu,
                        CpuIrradianceVolumes(prepared.volume, *device_.resourceRegistry));
        const auto& cpu = prepared.cpu;
        const bool uploadReflections = scene.reflectionPreview && !scene.reflectionProbes.empty();
        if (!uploadReflections && cpu.empty())
            continue;
        if (!transaction) {
            DUCT_TRY_ASSIGN(auto opened, residency_->BeginUploadTransaction());
            transaction.emplace(std::move(opened));
        }
        auto queued = [&]() -> Result<void> {
            if (!cpu.empty()) {
                DUCT_TRY_ASSIGN(auto resident,
                                residency_->GetOrUploadIrradianceVolumes(cpu, &*transaction));
                (void)resident;
            }
            if (uploadReflections)
                for (const auto& probe : scene.reflectionProbes) {
                    if (probe.status != scene_renderer::ReflectionProbeStatus::Ready)
                        continue;
                    DUCT_TRY_ASSIGN(auto source, device_.resourceRegistry->Get(probe.resource));
                    DUCT_TRY_ASSIGN(auto resident,
                                    residency_->GetOrUploadReflectionProbe(
                                        probe.resource, source.get(), &*transaction));
                    (void)resident;
                }
            return Result<void>::Ok();
        }();
        if (queued.IsErr()) {
            auto error = std::move(queued).TakeError();
            auto aborted = residency_->AbortUploadTransaction(*transaction);
            if (aborted.IsErr())
                return Result<void>::Err(
                    std::move(error).WithRelated(std::move(aborted).TakeError()));
            frameDiagnostics_.lightingPreviewUploadFailed = error.Code() != ErrorCode::DeviceLost &&
                                                            !device_.rhiDevice->IsDeviceLost() &&
                                                            error.RelatedErrors().empty();
            return Result<void>::Err(std::move(error));
        }
    }
    if (!transaction)
        return Result<void>::Ok();
    // Complete snapshots are atomic independently of unrelated scene/material uploads.
    auto submitted = residency_->SubmitUploadTransaction(*transaction);
    if (submitted.IsErr()) {
        auto error = std::move(submitted).TakeError();
        frameDiagnostics_.lightingPreviewUploadFailed = error.Code() != ErrorCode::DeviceLost &&
                                                        !device_.rhiDevice->IsDeviceLost() &&
                                                        error.RelatedErrors().empty();
        return Result<void>::Err(std::move(error));
    }
    return Result<void>::Ok();
}

auto PipelineInstance::PlanFrameLocalShadows(std::span<const PreparedViewLighting> prepared)
    -> Result<void> {
    struct WorldViews {
        std::span<const scene_renderer::RenderLocalLight> lights;
        std::vector<LocalShadowView> views;
    };
    std::map<render::WorldId, WorldViews> worlds;
    DUCT_ASSERT(localShadowWorlds_.empty(), "Retire previous local shadow resources first");
    std::erase_if(captureShadowPlans_,
                  [](const auto& entry) { return entry.second.capture.expired(); });
    for (std::size_t i = 0; i < prepared.size(); ++i) {
        const auto& frame = *prepared[i].frame;
        const auto& settings = frameSettings_->views[i];
        const bool reflectionOnly =
            settings.captureReflectionRadiance && !settings.captureIrradiance;
        if (const auto& capture = settings.reflectionShadows; reflectionOnly && capture) {
            const auto id = frame.view.worldId;
            if (localShadowWorlds_.contains(id))
                continue;
            auto saved = captureShadowPlans_.find(id);
            if (saved == captureShadowPlans_.end() || saved->second.capture.lock() != capture ||
                saved->second.probeIndex != capture->probeIndex ||
                saved->second.inputRevision != capture->inputRevision) {
                std::array<LocalShadowView, 6> views;
                for (std::size_t face = 0; face < views.size(); ++face) {
                    views[face] = {
                        .camera = {.hasActiveCamera = true,
                                   .projectionMatrix = capture->projection,
                                   .viewProjectionMatrix = capture->viewProjections[face],
                                   .cameraPosition = capture->position},
                        .extent = capture->extent};
                }
                const auto& lights = frame.scene.lighting.localLights;
                DUCT_TRY_ASSIGN(
                    auto plan,
                    PlanLocalShadows(lights ? std::span{*lights}
                                            : std::span<const scene_renderer::RenderLocalLight>{},
                                     views, {}));
                if (capture->strictBudget && !plan.rejected.empty()) {
                    frameDiagnostics_.reflectionShadowBudgetExceeded = true;
                    return Result<void>::Err(
                        ErrorCode::PoolExhausted,
                        "Reflection probe " + std::to_string(capture->probeIndex + 1) +
                            " exceeds the local shadow atlas budget (" +
                            std::to_string(plan.rejected.size()) + " lights rejected)",
                        ErrorSubsystem::Rendering);
                }
                saved = captureShadowPlans_
                            .insert_or_assign(id, CaptureShadowPlan{capture, capture->probeIndex,
                                                                    capture->inputRevision,
                                                                    std::move(plan)})
                            .first;
            }
            auto shadowFrame = std::make_shared<LocalShadowWorldFrame>();
            shadowFrame->capture = capture;
            shadowFrame->plan = saved->second.plan;
            localShadowWorlds_.emplace(id, std::move(shadowFrame));
            continue;
        }
        if (settings.captureIrradiance || settings.captureReflectionRadiance ||
            !frame.scene.lighting.hasLocalShadowLights)
            continue;
        auto& world = worlds[frame.view.worldId];
        if (frame.scene.lighting.localLights)
            world.lights = *frame.scene.lighting.localLights;
        world.views.push_back({frame.view.camera, frame.view.extent});
    }

    for (const auto& [id, world] : worlds) {
        const auto history = localShadowHistory_.find(id);
        auto frame = std::make_shared<LocalShadowWorldFrame>();
        DUCT_TRY_ASSIGN(
            frame->plan,
            PlanLocalShadows(world.lights, world.views,
                             history == localShadowHistory_.end()
                                 ? std::span<const LocalShadowGrant>{}
                                 : std::span<const LocalShadowGrant>{history->second.grants}),
            "Planning local shadow atlas for world " + std::to_string(id.value));
        localShadowWorlds_.emplace(id, std::move(frame));
    }
    return Result<void>::Ok();
}

void PipelineInstance::CommitLocalShadowHistory() {
    std::erase_if(localShadowHistory_,
                  [&](const auto& entry) { return !localShadowWorlds_.contains(entry.first); });
    for (const auto& [id, world] : localShadowWorlds_) {
        if (world->capture)
            continue;
        auto& history = localShadowHistory_[id];
        const auto& rejected = world->plan.rejected;
        const auto byKey = [](const auto& lhs, const auto& rhs) { return lhs.key == rhs.key; };
        if (!std::ranges::equal(history.rejected, rejected, byKey)) {
            std::string details;
            for (const auto& rejection : rejected) {
                const char* reason = "atlas full";
                if (rejection.reason == LocalShadowRejection::LightBudget)
                    reason = "light budget";
                else if (rejection.reason == LocalShadowRejection::FaceBudget)
                    reason = "face budget";
                details += " " + core::FormatGuid(rejection.key.id) + "/" +
                           std::to_string(static_cast<unsigned>(rejection.key.kind)) + " (" +
                           reason + ")";
            }
            if (!details.empty()) {
                DUCT_LOG_WARN(kLogCategory, "World %llu rejected local shadows:%s",
                              static_cast<unsigned long long>(id.value), details.c_str());
            }
        }
        history.grants = world->plan.grants;
        history.rejected = rejected;
    }
}

auto PipelineInstance::PrepareGpuFrame(render::FrameSerial serial) -> Result<void> {
    frameDiagnostics_ = {};
    activeViews_.clear();
    objectMaskPass_->ClearPublishedBindings();
    if (!frameSettings_ || frameSettings_->serial != serial || frameSettings_->views.empty()) {
        return Result<void>::Err(ErrorCode::InvalidState,
                                 "Forward requires this-frame view settings",
                                 duct::ErrorSubsystem::Rendering);
    }
    DUCT_TRY_ASSIGN(auto targetInfo, device_.rhiDevice->GetPresentationTargetInfo(
                                         device_.primaryPresentationTarget));
    // Capture batches replace their view IDs. Retire the completed batch before allocating
    // its replacement, not after both batches have consumed the descriptor budget.
    DUCT_TRY(RetireUnusedViews(false));
    if (physicalSky_.IsPrepared()) {
        for (auto& [id, view] : views_) {
            if (view->physicalSky.owned.lut.IsValid() &&
                !sceneSource_->HasWorld(view->physicalSky.world))
                DUCT_TRY(physicalSky_.RetireView(
                    view->physicalSky, view->lastSubmission.value_or(rhi::GpuRetirementToken{})));
        }
        DUCT_TRY(physicalSky_.RetireWorlds(*sceneSource_));
    }
    std::vector<PreparedViewLighting> preparedViews(frameSettings_->views.size());
    DUCT_TRY(UploadLightingPreviews(serial, preparedViews));
    DUCT_TRY(PlanFrameLocalShadows(preparedViews));
    const auto& aa = frameSettings_->temporalAntiAliasing;
    const bool projectTaa = aa.antiAliasing == config::AntiAliasingMode::TAA;
    const auto taaForView = [&](std::size_t index) {
        return projectTaa && AllowsTaa(frameSettings_->views[index], *preparedViews[index].frame);
    };
    bool anyTaa = false;
    for (std::size_t i = 0; i < preparedViews.size() && !anyTaa; ++i)
        anyTaa = taaForView(i);
    DUCT_TRY(residency_->SetMaterialTextureMipLodBias(anyTaa ? aa.textureMipBias : 0.F));
    DUCT_TRY_ASSIGN(auto upload, residency_->BeginUploadTransaction());
    rhi::TextureHandle whiteTexture;
    for (std::size_t viewIndex = 0; viewIndex < preparedViews.size(); ++viewIndex) {
        auto& settings = frameSettings_->views[viewIndex];
        const auto& prepared = preparedViews[viewIndex];
        const auto& frame = *prepared.frame;
        const bool reflectionOnly =
            settings.captureReflectionRadiance && !settings.captureIrradiance;
        auto& owner = views_[settings.outputId.value];
        if (!owner) {
            owner = std::make_shared<ViewState>();
            DUCT_TRY(owner->targets.Configure(targetConfig_));
        }
        auto& view = *owner;
        view.settings = settings;
        view.taa = taaForView(viewIndex);
        const auto localWorld = localShadowWorlds_.find(frame.view.worldId);
        view.preparingLocalShadows = reflectionOnly && localWorld != localShadowWorlds_.end() &&
                                     localWorld->second->capture &&
                                     !localWorld->second->capture->prepared &&
                                     !localWorld->second->plan.grants.empty();
        view.settings.enableDepthNormalPrepass &=
            !settings.captureIrradiance && !settings.captureReflectionRadiance &&
            std::holds_alternative<ViewLitShading>(settings.shading);
        view.allowsScreenSpaceAo = view.settings.enableDepthNormalPrepass;
        view.medium.frame = {};
        view.medium.zero.Reset();
        view.aerialParameters.reset();
        const auto& authored = frame.scene.environment.scene;
        const auto& medium = authored.physicalSky;
        const bool mediumAllowed =
            authored.hasEnvironment && frame.view.camera.hasActiveCamera &&
            !settings.captureIrradiance && !settings.captureReflectionRadiance &&
            std::holds_alternative<ViewLitShading>(settings.shading) &&
            settings.indirectLightingView == render::IndirectLightingView::Normal;
        const bool aerial = mediumAllowed && medium.skyMode == scene::SkyMode::Physical &&
                            medium.skyAerialPerspective;
        const bool fog = mediumAllowed && medium.fogEnabled;
        if (mediumAllowed) {
            const auto issue = scene::ValidateFogFields(medium);
            if (issue != scene::FogFieldIssue::None)
                return Result<void>::Err(ErrorCode::InvalidData, scene::FogIssueMessage(issue),
                                         ErrorSubsystem::Rendering);
        }
        view.fogGrid = fog && medium.fogVolumetric
                           ? BuildFroxelGrid(frame.view.extent, frame.view.camera.projectionMatrix,
                                             medium.fogVolumetricDistance)
                           : std::nullopt;
        if (fog || aerial)
            view.settings.enableDepthNormalPrepass = true;
        const auto aoIssue = frame.scene.environment.scene.ambientOcclusionIssue;
        if (view.allowsScreenSpaceAo && aoIssue != scene::AmbientOcclusionFieldIssue::None) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     scene::AmbientOcclusionIssueMessage(aoIssue),
                                     ErrorSubsystem::Rendering);
        }
        view.bloom = {};
        const auto& authoredBloom = frame.scene.environment.scene.bloom;
        const bool bloomAllowed =
            !settings.captureIrradiance && !settings.captureReflectionRadiance &&
            std::holds_alternative<ViewLitShading>(settings.shading) &&
            settings.indirectLightingView == render::IndirectLightingView::Normal &&
            frame.view.extent.width >= 2 && frame.view.extent.height >= 2;
        if (bloomAllowed && authoredBloom.enabled) {
            const auto issue = frame.scene.environment.scene.bloomIssue;
            if (issue != scene::BloomFieldIssue::None)
                return Result<void>::Err(ErrorCode::InvalidData, scene::BloomIssueMessage(issue),
                                         ErrorSubsystem::Rendering);
            view.bloom = {.enabled = true,
                          .intensity = authoredBloom.intensity,
                          .threshold = authoredBloom.threshold,
                          .softKnee = authoredBloom.softKnee,
                          .filterRadius = authoredBloom.filterRadius};
        }
        view.camera = frame.view.camera;
        view.environment = {};
        const bool showPreviews =
            !settings.captureReflectionRadiance &&
            std::holds_alternative<ViewLitShading>(settings.shading) &&
            settings.indirectLightingView != render::IndirectLightingView::AOOnly;
        DUCT_TRY_ASSIGN(
            view.reflectionProbePreviews,
            reflectionProbePreviews_->Prepare(
                showPreviews
                    ? std::span<const core::SceneEntityId>{settings.reflectionProbePreviews}
                    : std::span<const core::SceneEntityId>{},
                frame, *device_.resourceRegistry, *residency_, upload));
        const auto& probes = frame.view.reflectionProbes;
        const bool localReflections = !settings.captureReflectionRadiance && probes.count > 0 &&
                                      std::holds_alternative<ViewLitShading>(settings.shading);
        view.irradianceProbePreviewCount = 0;
        view.irradianceUniforms = {};
        view.frameBindGroup.Reset();
        const auto* volume = prepared.volume;
        const bool shaded = std::holds_alternative<ViewLitShading>(settings.shading);
        if (shaded && !whiteTexture.IsValid()) {
            DUCT_TRY_ASSIGN(const auto white, GetStandardPBRWhiteTexture(*residency_, &upload));
            whiteTexture = white.get().texture;
        }
        view.gtaoFallback = shaded ? whiteTexture : rhi::TextureHandle{};
        view.irradianceEnergy = {};
        view.irradianceGeometry = {};
        view.irradianceData = {};
        view.gpuIrradiance.reset();
        view.sceneViewNormalFallback.Reset();
        rhi::TextureHandle inertEnergy;
        if (shaded && (!volume || !view.settings.enableDepthNormalPrepass)) {
            DUCT_TRY_ASSIGN(auto energy, residency_->GetIrradianceFallbackTexture(false, &upload));
            inertEnergy = energy.get().texture;
            if (!view.settings.enableDepthNormalPrepass)
                view.sceneViewNormalFallback = inertEnergy;
        }
        if (shaded && volume) {
            const render_assets::IrradianceSetLayout* layout = nullptr;
            if (const auto* gpu =
                    std::get_if<std::shared_ptr<const scene_renderer::GpuIrradianceVolume>>(
                        volume)) {
                if (!*gpu || (*gpu)->layout.regions.empty() ||
                    (*gpu)->layout.regions.size() > render::kIrradianceVolumeSlots ||
                    std::ranges::any_of((*gpu)->images, [](const auto& image) {
                        return !image.texture.IsValid() || !image.sampler.IsValid();
                    }))
                    return Result<void>::Err(
                        ErrorCode::InvalidData,
                        "Irradiance view must select one complete resource or GPU source",
                        ErrorSubsystem::Rendering);
                const auto& source = **gpu;
                view.gpuIrradiance = *gpu;
                view.irradianceEnergy = source.images[0];
                view.irradianceGeometry = source.images[1];
                view.irradianceData = source.images[2];
                view.irradianceUniforms = BuildIrradianceSetUniforms(source);
                layout = &source.layout;
            } else {
                DUCT_TRY_ASSIGN(auto resident,
                                residency_->GetOrUploadIrradianceVolumes(prepared.cpu, &upload));
                const auto& record = resident.get();
                view.irradianceEnergy = {.texture = record.irradiance.texture,
                                         .sampler = record.irradiance.sampler};
                view.irradianceGeometry = {.texture = record.geometry.texture,
                                           .sampler = record.geometry.sampler};
                view.irradianceData = {.texture = record.probeData.texture,
                                       .sampler = record.probeData.sampler};
                scene_renderer::GpuIrradianceVolume atlas;
                atlas.layout = record.layout;
                view.irradianceUniforms = BuildIrradianceSetUniforms(atlas);
                layout = &record.layout;
            }
            if (showPreviews && !settings.captureIrradiance) {
                for (std::size_t i = 0; i < layout->regions.size(); ++i) {
                    if (layout->regions[i].volumeId != settings.irradianceProbePreview)
                        continue;
                    view.irradianceUniforms.countPreview[1] = static_cast<std::uint32_t>(i);
                    const auto& counts = view.irradianceUniforms.regions[i].volume.countsColumns;
                    view.irradianceProbePreviewCount = counts[0] * counts[1] * counts[2];
                }
            }

        } else if (shaded) {
            DUCT_TRY_ASSIGN(auto distance, residency_->GetIrradianceFallbackTexture(true, &upload));
            view.irradianceEnergy = {.texture = inertEnergy};
            view.irradianceGeometry = {.texture = distance.get().texture};
            view.irradianceData = view.irradianceEnergy;
        }
        view.lightInput = {};
        view.activeLights = nullptr;
        view.lightmap = {};
        if (shaded && !settings.captureIrradiance && !view.preparingLocalShadows &&
            !frame.scene.lightmapAtlas.IsNull()) {
            DUCT_TRY_ASSIGN(auto atlas, device_.resourceRegistry->Get<resource::TextureResource>(
                                            frame.scene.lightmapAtlas));
            if (atlas.get().GetFormat() != resource::TextureFormat::R16G16B16A16_SFloat) {
                return Result<void>::Err(ErrorCode::InvalidData,
                                         "Lightmap atlas requires linear RGBA16F irradiance",
                                         ErrorSubsystem::Rendering);
            }
            DUCT_TRY_ASSIGN(auto resident, residency_->GetOrUploadTexture(
                                               frame.scene.lightmapAtlas, atlas.get(),
                                               {resource::MaterialColorSpace::Linear}, &upload));
            view.lightmap = {.texture = resident.get().texture};
        }
        if (shaded &&
            (settings.indirectLightingView == render::IndirectLightingView::Normal ||
             settings.indirectLightingView == render::IndirectLightingView::IndirectOff) &&
            !settings.captureIrradiance && !view.preparingLocalShadows &&
            frame.scene.lighting.localLights) {
            DUCT_TRY_ASSIGN(view.lightInput,
                            BuildLightClusterInput(*frame.scene.lighting.localLights, view.camera,
                                                   frame.view.extent));
        }
        const bool clustered = !view.lightInput.prefix.empty();
        view.localShadowMetadata.reset();
        view.localShadowWorld = nullptr;
        view.localShadowsEnabled = false;
        LocalShadowWorldFrame* local = nullptr;
        if (!settings.captureIrradiance && view.camera.hasActiveCamera &&
            localWorld != localShadowWorlds_.end() &&
            static_cast<bool>(localWorld->second->capture) == reflectionOnly &&
            !localWorld->second->plan.grants.empty()) {
            auto& world = *localWorld->second;
            view.localShadowWorld = &world;
            if (clustered && shaded) {
                view.localShadowMetadata = std::make_unique<LocalShadowMetadata>(
                    BuildLocalShadowMetadata(world.plan, view.lightInput));
                view.localShadowsEnabled = view.localShadowMetadata->header[0] > 0;
            }
            if (!world.casterView && (!world.capture || view.preparingLocalShadows)) {
                world.casterView = &view;
                local = &world;
            }
        }
        DUCT_TRY_ASSIGN(
            view.geometry,
            EnsureGeometry(localReflections, clustered, view.lightmap.texture.IsValid()),
            "Forward geometry for " + settings.outputId.value);
        if (probes.count > 0) {
            frameDiagnostics_.reflectionProbes.push_back(
                {settings.outputId, probes.candidateCount, probes.count,
                 static_cast<std::uint32_t>(render::kReflectionProbeSlots),
                 frame.scene.environment.Source() == scene_renderer::RenderEnvironmentSource::None
                     ? render::IndirectLightingSource::LocalReflection
                     : render::IndirectLightingSource::GlobalAndLocalReflection});
        }
        if (probes.Overflowed() && probes.candidateCount != view.lastReflectionCandidateCount) {
            DUCT_LOG_WARN(kLogCategory,
                          "View %s has %u reflection candidates; selecting %u (limit %u)",
                          settings.outputId.value.c_str(), probes.candidateCount, probes.count,
                          render::kReflectionProbeSlots);
        }
        view.lastReflectionCandidateCount = probes.candidateCount;
        view.shadowBindGroup.Reset();
        view.csmEnabled = view.camera.hasActiveCamera && frame.scene.lighting.hasDirectionalLight &&
                          frame.scene.lighting.castsShadow && !view.preparingLocalShadows &&
                          std::holds_alternative<ViewLitShading>(settings.shading);
        if (view.csmEnabled) {
            DUCT_TRY_ASSIGN(view.csmEnabled,
                            view.shadows.Update(view.camera,
                                                frame.scene.lighting.directionTowardLight,
                                                frame.scene.lighting.shadowDistance,
                                                frame.visibility.items.GetShadowCasterBounds()));
        }
        view.shadowsEnabled = view.csmEnabled || view.localShadowsEnabled;
        view.shadowUniforms.flags = {view.csmEnabled ? 1U : 0U, view.localShadowsEnabled ? 1U : 0U,
                                     (reflectionOnly || settings.captureIrradiance) ? 1U : 0U, 0U};
        constexpr auto mapSize = static_cast<float>(kShadowMapSize);
        const auto diameter = frame.scene.lighting.angularDiameter;
        view.shadowUniforms.pcssParams = {diameter > 0.0F ? std::tan(0.5F * diameter) : 0.0F,
                                          1.0F / mapSize, mapSize, 0.0F};
        if (view.shadowsEnabled) {
            if (!view.geometry->HasShadowPipelines()) {
                const auto layout =
                    shader::BuildPipelineLayoutDescriptor(view.geometry->ShadowReflection());
                if (localReflections)
                    DUCT_TRY(environment_->EnsureLocalLayout(layout));
                if (!materialBindings_->ShadowLayout().IsValid())
                    DUCT_TRY(materialBindings_->EnsureShadowLayout(layout));
            }
            DUCT_TRY(view.geometry->EnsureShadows(materialBindings_->ShadowLayout()));
        }
        if (view.csmEnabled) {
            const auto& lighting = frame.scene.lighting;
            float splits[kShadowCascadeCount]{};
            float texels[kShadowCascadeCount]{};
            float ranges[kShadowCascadeCount]{};
            for (std::size_t i = 0; i < kShadowCascadeCount; ++i) {
                view.shadowUniforms.shadowMatrix[i] = view.shadows.Cascades()[i].shadowMatrix;
                splits[i] = view.shadows.Cascades()[i].splitDepth;
                texels[i] = view.shadows.Cascades()[i].texelWorld;
                ranges[i] = view.shadows.Cascades()[i].depthRange;
            }
            view.shadowUniforms.splitDepth = {splits[0], splits[1], splits[2], splits[3]};
            view.shadowUniforms.texelWorld = {texels[0], texels[1], texels[2], texels[3]};
            view.shadowUniforms.depthRange = {ranges[0], ranges[1], ranges[2], ranges[3]};
            const auto forward = view.shadows.ViewForward();
            view.shadowUniforms.viewForwardNear = {forward.x, forward.y, forward.z,
                                                   view.shadows.NearDepth()};
            view.shadowUniforms.offsetsBlend = {
                lighting.shadowDepthBias, lighting.shadowNormalOffset, kShadowBlendFraction, 0.1F};
        }
        view.targets.SetSceneColorClearValue(settings.clearColor);
        DUCT_TRY(view.targets.UpdateRenderTargets(frame.view.extent.width, frame.view.extent.height,
                                                  targetInfo.width, targetInfo.height,
                                                  targetInfo.colorFormat));
        DUCT_TRY(view.targets.EnsurePersistentTargets());
        DUCT_TRY(postChain_.Prepare(view.targets.DisplayOutputFormat()));
        const auto items = view.camera.hasActiveCamera && !view.preparingLocalShadows
                               ? frame.visibility.items.GetItems()
                               : std::span<const scene_renderer::RenderItem>{};
        if (local) {
            DUCT_TRY(view.geometry->EnsureShadowDepth());
            if (std::ranges::any_of(local->plan.grants, [](const LocalShadowGrant& grant) {
                    return grant.key.kind == scene_renderer::LocalLightKind::Rectangle;
                })) {
                if (!clipPlaneLayout_.IsValid()) {
                    const rhi::BindGroupLayoutEntry binding{.binding = 0,
                                                            .type = rhi::BindingType::UniformBuffer,
                                                            .stages = rhi::ShaderStageMask::Vertex};
                    DUCT_TRY_ASSIGN(clipPlaneLayout_,
                                    device_.rhiDevice->CreateBindGroupLayout(
                                        {.bindings = std::span{&binding, 1},
                                         .debugName = "local_shadow_clip_plane"}));
                }
                DUCT_TRY(view.geometry->EnsureClippedShadowDepth(clipPlaneLayout_));
            }
        }
        const bool prepareCasters = view.csmEnabled || local;
        CullShadowCasters(view.draws,
                          prepareCasters ? frame.visibility.items.GetShadowCasterBounds()
                                         : std::span<const math::AABB>{},
                          view.csmEnabled ? std::span<const CascadeData>{view.shadows.Cascades()}
                                          : std::span<const CascadeData>{},
                          local ? &local->plan : nullptr);
        if (local) {
            auto& stats = local->plan.stats;
            for (const auto& face : view.draws.localShadowFaceCasters) {
                stats.drawnFaces += !face.empty() ? 1U : 0U;
                stats.drawCalls += static_cast<std::uint32_t>(face.size());
            }
        }
        auto geometry = view.geometry->Prepare(
            view.draws, items, view.camera.viewMatrix, *device_.assetRegistry,
            *device_.resourceRegistry, *residency_, frameDiagnostics_, &upload,
            prepareCasters ? frame.visibility.items.GetShadowCasterItems()
                           : std::span<const scene_renderer::RenderItem>{},
            view.shadowsEnabled, settings.indirectLightingView, &probes, settings.captureIrradiance,
            view.settings.enableDepthNormalPrepass, view.taa, view.fogGrid.has_value());
        if (geometry.IsErr()) {
            ++frameDiagnostics_.hardGpuErrorCount;
            return duct::PropagateError(std::move(geometry).TakeError(),
                                        "Forward geometry prepare failed");
        }
        auto admission = Environment::ValidateAdmission(frame.scene.environment, environmentPolicy_,
                                                        frameDiagnostics_);
        if (admission.IsErr()) {
            ++frameDiagnostics_.hardGpuErrorCount;
            return admission;
        }
        auto lighting = frame.scene.lighting;
        view.skyThisFrame = {};
        if (std::holds_alternative<ViewLitShading>(settings.shading)) {
            render_residency::EnvironmentRecord* physical = nullptr;
            if (frame.scene.environment.Source() ==
                scene_renderer::RenderEnvironmentSource::PhysicalParameters) {
                const auto& sky = frame.scene.environment.scene.physicalSky;
                const auto sun = scene_renderer::ResolvePhysicalSun(sky, lighting);
                if (aerial) {
                    DUCT_TRY_ASSIGN(view.aerialParameters,
                                    BuildAerialParameters(view.camera, sky, sun));
                }
                scene_renderer::ApplyAtmosphericSun(lighting, sun);
                DUCT_TRY(physicalSky_.Ensure(
                    *device_.gpuRuntime, *localShaderLibrary_, materialBindings_->FrameLayout(),
                    targetConfig_.sceneColorFormat, targetConfig_.sceneDepthFormat));
                const bool capture =
                    settings.captureReflectionRadiance || settings.captureIrradiance;
                DUCT_TRY_ASSIGN(
                    physical,
                    physicalSky_.Prepare(frame.view.worldId, view.physicalSky,
                                         view.camera.cameraPosition.y, sky, sun, capture,
                                         !capture && settings.indirectLightingView !=
                                                         render::IndirectLightingView::AOOnly));
                view.skyThisFrame = {sun.direction, true,
                                     sky.skyShowSunDisk && sun.diameter > 0.0F};
            }
            auto environment = environment_->Prepare(
                frame.scene.environment, *device_.assetRegistry, *device_.resourceRegistry,
                *residency_, &upload, probes, physical);
            if (environment.IsErr()) {
                ++frameDiagnostics_.hardGpuErrorCount;
                return Result<void>::Err(std::move(environment).TakeError());
            }
            view.environment = std::move(environment).Unwrap();
        }
        DUCT_TRY_ASSIGN(auto uniforms, BuildFrameUniforms(view.camera, lighting,
                                                          view.environment.useImageBasedLighting,
                                                          settings.indirectLightingView));
        uniforms.environmentFlags[2] = settings.captureIrradiance ? 1U : 0U;
        uniforms.environmentFlags[3] =
            view.settings.enableDepthNormalPrepass ? kHasPrepassCoverage : 0U;
        if (clustered) {
            uniforms.lightGrid = view.lightInput.uniforms.grid;
            uniforms.lightExtent = view.lightInput.uniforms.extent;
            uniforms.lightDepth = view.lightInput.uniforms.depth;
            const auto& viewMatrix = view.camera.viewMatrix;
            uniforms.lightViewDepth = {-viewMatrix.m[0][2], -viewMatrix.m[1][2],
                                       -viewMatrix.m[2][2], -viewMatrix.m[3][2]};
        }
        if (fog || aerial) {
            DUCT_TRY(cameraMedium_.Ensure(*device_.gpuRuntime, *localShaderLibrary_, aerial,
                                          view.fogGrid.has_value()));
            uniforms.mediumFlags = {fog, aerial, view.camera.projectionMatrix.m[2][3] == 0.0F, 0U};
            if (fog) {
                uniforms.fogDensityHeightFalloffStart = {medium.fogDensity, medium.fogHeight,
                                                         medium.fogHeightFalloff,
                                                         medium.fogStartDistance};
                const auto color = medium.fogColor;
                uniforms.fogColorMaxOpacity = {color.x, color.y, color.z, medium.fogMaxOpacity};
                if (lighting.hasDirectionalLight) {
                    const auto rgb = lighting.color *
                                     (lighting.intensity * medium.fogSunInscattering / math::kPi);
                    uniforms.fogSunRgbStrength = {rgb.x, rgb.y, rgb.z, 0.0F};
                }
            }
            if (aerial) {
                constexpr float kAerialDistanceScaleMetres = 100.0F;
                const auto distance = view.aerialParameters->farOriginDistance.w;
                uniforms.apDistanceMap = {
                    kAerialDistanceScaleMetres, distance,
                    1.0F / std::log(1.0F + distance / kAerialDistanceScaleMetres), 0.0F};
            } else {
                DUCT_TRY_ASSIGN(auto zero,
                                residency_->GetIrradianceFallbackTexture(false, &upload));
                view.medium.zero = zero.get().texture;
            }
        }
        if (view.fogGrid) {
            DUCT_TRY(fogPass_.Ensure(*device_.gpuRuntime, *localShaderLibrary_));
            const auto& grid = *view.fogGrid;
            const auto eye = view.camera.cameraPosition;
            const auto lightDirection = lighting.directionTowardLight;
            const auto lightRgb =
                lighting.hasDirectionalLight ? lighting.color * lighting.intensity : math::float3{};
            const auto ambient = view.environment.globalIrradiance;
            auto& u = view.volumetricFog.uniforms;
            u.inverseViewProjection = uniforms.inverseViewProjection;
            u.eyeNear = {eye.x, eye.y, eye.z, grid.depthScale};
            u.distanceAnisotropyExtinction = {grid.distance, grid.distance,
                                              medium.fogVolumetricAnisotropy,
                                              medium.fogVolumetricExtinctionScale};
            u.sunDirectionScattering = {lightDirection.x, lightDirection.y, lightDirection.z,
                                        lighting.hasDirectionalLight ? lighting.volumetricScattering
                                                                     : 0.0F};
            u.sunIrradianceInscattering = {lightRgb.x, lightRgb.y, lightRgb.z,
                                           medium.fogSunInscattering / math::kPi};
            u.ambientScale = {view.environment.hasGlobalIrradiance ? 1.0F / (6.0F * math::kPi)
                                                                   : 0.0F,
                              medium.fogStartDistance, 0.0F, 0.0F};
            // Hash the packed world-space emitter values, not cluster indices or camera bounds.
            std::uint64_t lights = 14695981039346656037ULL;
            for (const auto& record : view.lightInput.prefix)
                for (const auto word : record)
                    lights = (lights ^ word) * 1099511628211ULL;
            view.fogSample = {.viewProjection = view.camera.viewProjectionMatrix,
                              .projection = view.camera.projectionMatrix,
                              .eyeNear = u.eyeNear,
                              .sunDirectionScattering = u.sunDirectionScattering,
                              .sunIrradianceInscattering = u.sunIrradianceInscattering,
                              .medium = uniforms.fogDensityHeightFalloffStart,
                              .tint = uniforms.fogColorMaxOpacity,
                              .irradiance = {ambient.texture, view.irradianceEnergy.texture,
                                             view.irradianceGeometry.texture,
                                             view.irradianceData.texture},
                              .anisotropy = medium.fogVolumetricAnisotropy,
                              .extinction = medium.fogVolumetricExtinctionScale,
                              .world = frame.view.worldId,
                              .localLights = lights,
                              .directionalShadows = view.csmEnabled};
            uniforms.mediumFlags[3] = 1U;
            uniforms.apDistanceMap.w = medium.fogVolumetricExtinctionScale;
        }
        view.frameUniforms = uniforms;
        frameDiagnostics_.extraction = frame.scene.extraction;
        frameDiagnostics_.preparedGeometryCount += view.draws.geometry.size();
        frameDiagnostics_.objectMask.requestedEntityCount +=
            settings.objectMask.selectedSceneEntityIds.size();
        activeViews_.push_back(&view);
    }
    for (const auto& [id, world] : localShadowWorlds_)
        if (world->plan.stats.requested > 0)
            frameDiagnostics_.localShadows.push_back({id, world->plan.stats});
    auto submitted = residency_->SubmitUploadTransaction(upload);
    const auto& metrics = residency_->Metrics();
    frameDiagnostics_.materialEntryCount = metrics.current.materialCount;
    frameDiagnostics_.materialBindGroupCount = metrics.current.materialCount;
    frameDiagnostics_.materialResidentBytes =
        static_cast<std::size_t>(metrics.current.materialBytes);
    if (submitted.IsErr()) {
        ++frameDiagnostics_.hardGpuErrorCount;
        return duct::PropagateError(std::move(submitted).TakeError(),
                                    "Forward upload transaction submit failed");
    }
    return Result<void>::Ok();
}

auto PipelineInstance::Extract(const render::ExtractContext& context) -> Result<void> {
    auto beginExtract = frameState_.BeginExtract();
    if (beginExtract.IsErr()) {
        return beginExtract;
    }
    auto prepare = PrepareGpuFrame(context.snapshot.serial);
    if (prepare.IsErr()) {
        if (frameSettings_.has_value()) {
            for (auto& view : frameSettings_->views) {
                view.objectMask = {};
            }
        }
        if (objectMaskPass_) {
            objectMaskPass_->ClearPublishedBindings();
        }
        frameDiagnostics_.objectMask = {};
        frameDiagnostics_.preparedGeometryCount = 0;
        return duct::PropagateError(std::move(prepare).TakeError(),
                                    "ForwardRenderPipeline extraction failed");
    }
    return frameState_.CompleteExtract();
}

auto PipelineInstance::AssembleFrameGraph(FrameGraphContext& context, ViewState& view,
                                          const scene_renderer::RenderSceneFrame& frame)
    -> Result<void> {
    if (!context.frameResource.has_value()) {
        return Result<void>::Err(
            ErrorCode::InvalidState,
            "Forward frame graph build requires an active RHI frame-resource context",
            duct::ErrorSubsystem::Rendering);
    }
    const rhi::AcquiredPresentationTarget* primaryTarget = nullptr;
    for (const auto& acquired : context.acquiredPresentationTargets) {
        if (acquired.target != context.primaryPresentationTarget) {
            continue;
        }
        if (primaryTarget != nullptr) {
            return Result<void>::Err(
                ErrorCode::InvalidState,
                "Forward frame graph build received duplicate primary target acquisitions",
                duct::ErrorSubsystem::Rendering);
        }
        primaryTarget = &acquired;
    }
    // Viewport textures were prepared from their own extent and format. They remain renderable
    // when only a floating window acquires an image; only direct presentation needs the primary.
    if (targetConfig_.output == ViewportOutput::Swapchain) {
        if (primaryTarget == nullptr) {
            return Result<void>::Err(
                ErrorCode::InvalidState,
                "Forward frame graph build requires the explicitly acquired primary target",
                duct::ErrorSubsystem::Rendering);
        }
        DUCT_TRY(view.targets.UpdateRenderTargets(
            view.targets.OffscreenWidth(), view.targets.OffscreenHeight(),
            primaryTarget->info.width, primaryTarget->info.height,
            primaryTarget->info.colorFormat));
        DUCT_TRY(view.targets.EnsurePersistentTargets());
        DUCT_TRY(postChain_.Prepare(view.targets.DisplayOutputFormat()));
    }

    auto& builder = context.frameGraph.GetBuilder();
    const auto frameResource = *context.frameResource;
    auto lightTable = frame_graph::kInvalidResourceHandle;
    if (!view.lightInput.prefix.empty()) {
        if (view.lightSlots.size() < frameResource.framesInFlight)
            view.lightSlots.resize(frameResource.framesInFlight);
        view.activeLights = &view.lightSlots[frameResource.frameSlot];
        const auto token = view.lastSubmission.value_or(
            rhi::GpuRetirementToken{.progress = device_.rhiDevice->GetLastSubmittedGpuProgress()});
        DUCT_TRY(lightClusters_.Ensure(*device_.rhiDevice, *localShaderLibrary_));
        DUCT_TRY_ASSIGN(lightTable,
                        lightClusters_.Append(builder, *device_.gpuRuntime, view.lightInput,
                                              frameResource, *view.activeLights, token,
                                              view.settings.outputId.value));
    }
    const auto readLightTable = [&]() -> Result<void> {
        if (lightTable == frame_graph::kInvalidResourceHandle)
            return Result<void>::Ok();
        return builder.Read(lightTable, rhi::ResourceState::ShaderRead,
                            frame_graph::FrameAccessStage::FragmentShader,
                            frame_graph::FrameQueueIntent::Graphics);
    };
    std::array<frame_graph::ResourceHandle, 3> irradianceAtlases;
    irradianceAtlases.fill(frame_graph::kInvalidResourceHandle);
    if (view.gpuIrradiance || (view.fogGrid && view.irradianceUniforms.countPreview[0] != 0)) {
        const std::array textures{view.irradianceEnergy.texture, view.irradianceGeometry.texture,
                                  view.irradianceData.texture};
        const auto readers = view.gpuIrradiance
                                 ? view.gpuIrradiance->shaderReadStages
                                 : rhi::ShaderStageMask::Vertex | rhi::ShaderStageMask::Fragment |
                                       rhi::ShaderStageMask::Compute;
        for (std::size_t i = 0; i < irradianceAtlases.size(); ++i) {
            const auto texture = textures[i];
            DUCT_TRY_ASSIGN(auto info, device_.rhiDevice->GetTextureInfo(texture));
            irradianceAtlases[i] = builder.ImportTexture(
                "Forward irradiance atlas", texture,
                {.width = info.width,
                 .height = info.height,
                 .usage = info.usage,
                 .format = info.format,
                 .initialState = rhi::ResourceState::ShaderRead,
                 .importedOwnership = frame_graph::ImportedResourceOwnership::ExternalOwner,
                 .lifetime = frame_graph::FrameResourceLifetime::ImportedPersistent,
                 .outputKind = frame_graph::FrameOutputKind::Offscreen,
                 .outputPolicy = frame_graph::FrameOutputPolicy::SameFrame,
                 .initialShaderReadStages = readers,
                 .finalShaderReadStages = readers});
        }
    }
    const auto readIrradiance = [&](frame_graph::FrameAccessStage stage) -> Result<void> {
        for (std::size_t i = 0; i < irradianceAtlases.size(); ++i) {
            if (irradianceAtlases[i] == frame_graph::kInvalidResourceHandle ||
                (stage == frame_graph::FrameAccessStage::VertexShader && i == 1))
                continue;
            DUCT_TRY(builder.Read(irradianceAtlases[i], rhi::ResourceState::ShaderRead, stage,
                                  frame_graph::FrameQueueIntent::Graphics));
        }
        return Result<void>::Ok();
    };
    const render::GraphBindingIdentity graphIdentity{
        .frameSerial = frameSettings_.has_value() ? frameSettings_->serial : render::FrameSerial{},
        .outputId = view.settings.outputId,
    };
    auto declarationResult = view.targets.DeclareSceneTargets(
        builder, graphIdentity, view.settings.enableDepthNormalPrepass);
    if (declarationResult.IsErr()) {
        return declarationResult;
    }
    const auto publishedSceneColor = view.targets.PublishedSceneColor();
    const auto publishedSceneDepth = view.targets.PublishedSceneDepth();
    if (!publishedSceneColor.has_value() || !publishedSceneDepth.has_value()) {
        return Result<void>::Err(ErrorCode::InvalidState,
                                 "Forward scene targets were not published after declaration",
                                 duct::ErrorSubsystem::Rendering);
    }
    const auto sceneColorResource = publishedSceneColor->texture.resource;
    const auto sceneDepthResource = publishedSceneDepth->texture.resource;
    const auto sceneColorFormat = publishedSceneColor->texture.format;
    const auto sceneDepthFormat = publishedSceneDepth->texture.format;
    const auto renderWidth = publishedSceneColor->texture.extent.width;
    const auto renderHeight = publishedSceneColor->texture.extent.height;
    const auto extent = publishedSceneColor->texture.extent;
    auto historyContext = frame.view.exposureContext;
    if (const auto& previous = view.submittedSky) {
        const auto& current = view.skyThisFrame;
        // Adjacent small sun rotations retain temporal history; cuts do not drag the disk.
        constexpr float kSunCutCosine = 0.996194698F; // 5 degrees
        historyContext.cameraCut |=
            previous->physical != current.physical ||
            (current.physical &&
             (previous->disk != current.disk ||
              math::Dot(previous->direction, current.direction) < kSunCutCosine));
    }
    PhysicalSkyReads skyReads;
    if (view.skyThisFrame.physical) {
        DUCT_TRY_ASSIGN(
            skyReads, physicalSky_.Append(builder, view.physicalSky, view.settings.outputId.value));
    }
    const bool taa = view.taa;
    auto renderProjection = view.camera.projectionMatrix;
    math::float2 jitterUv{};
    // A cut survives even when this frame does not schedule a resolve and is later aborted.
    const auto taaIndex =
        taa || historyContext.cameraCut
            ? postChain_.TaaFrameIndex(view.settings.outputId, extent, historyContext)
            : 0U;
    if (taa) {
        view.shadowUniforms.flags[3] = taaIndex;
        const auto tap = taaIndex % 8 + 1;
        jitterUv = {(Halton(tap, 2) - 0.5F) / static_cast<float>(renderWidth),
                    (Halton(tap, 3) - 0.5F) / static_cast<float>(renderHeight)};
        auto shift = math::float4x4::Identity();
        shift.m[3][0] = 2.0F * jitterUv.x;
        shift.m[3][1] = 2.0F * jitterUv.y;
        renderProjection = shift * view.camera.projectionMatrix;
        view.frameUniforms.viewProjection = renderProjection * view.camera.viewMatrix;
        DUCT_TRY_ASSIGN(view.frameUniforms.inverseViewProjection,
                        view.frameUniforms.viewProjection.TryInverse());
    } else {
        postChain_.ObserveTaaOff(view.settings.outputId);
    }
    const bool cameraMedium =
        (view.frameUniforms.mediumFlags[0] | view.frameUniforms.mediumFlags[1]) != 0;
    if (cameraMedium) {
        view.frameUniforms.viewportOriginInvExtent = {0.0F, 0.0F,
                                                      1.0F / static_cast<float>(renderWidth),
                                                      1.0F / static_cast<float>(renderHeight)};
        view.frameUniforms.jitterUvAndProjection = {jitterUv.x, jitterUv.y,
                                                    view.fogGrid ? view.fogGrid->depthScale : 0.0F,
                                                    view.fogGrid ? view.fogGrid->distance : 0.0F};
        if (view.aerialParameters)
            DUCT_TRY(cameraMedium_.AppendAerial(builder, view.medium, frameResource,
                                                view.settings.outputId, *view.aerialParameters,
                                                skyReads, view.fogGrid.has_value()));
    }
    const bool hasTransparentPass = std::holds_alternative<ViewLitShading>(view.settings.shading) &&
                                    !view.draws.transparent.empty();
    const bool hasProbePreviews =
        !view.reflectionProbePreviews.empty() || view.irradianceProbePreviewCount != 0;
    const bool hasFollowingScenePass = hasTransparentPass || hasProbePreviews;
    const bool hasOverlayPasses =
        !view.settings.captureReflectionRadiance && !overlayPasses_.empty();
    const bool sceneDepthMustStore = hasFollowingScenePass || preserveSceneDepth_ || cameraMedium;

    constexpr std::array kShadowMapNames{"shadow_map_cascade_0", "shadow_map_cascade_1",
                                         "shadow_map_cascade_2", "shadow_map_cascade_3"};
    if (view.csmEnabled) {
        for (std::uint32_t cascade = 0; cascade < kShadowCascadeCount; ++cascade) {
            const std::string suffix = std::to_string(cascade);
            DUCT_TRY_ASSIGN(
                view.shadowMaps[cascade],
                builder.CreateTexture(
                    {.width = kShadowMapSize,
                     .height = kShadowMapSize,
                     .usage =
                         rhi::TextureUsage::DepthStencilAttachment | rhi::TextureUsage::Sampled,
                     .format = rhi::Format::D32_SFloat,
                     .optimizedClearValue = rhi::TextureOptimizedClearValue{.depth = 1.0F},
                     .debugName = kShadowMapNames[cascade]}));
            const auto resource = view.shadowMaps[cascade];
            DUCT_TRY(builder.BeginPass(
                "shadow_depth_" + suffix + "/" + view.settings.outputId.value,
                frame_graph::PassType::Graphics,
                [this, &view, resource, cascade](frame_graph::ExecuteContext& ctx) -> Result<void> {
                    DUCT_TRY_ASSIGN(
                        auto texture,
                        ctx.ResolveTexture(resource, frame_graph::FrameAccessIntent::Write));
                    rhi::RenderingInfo info;
                    info.hasColor = false;
                    info.hasDepth = true;
                    info.renderWidth = info.renderHeight = kShadowMapSize;
                    info.transitionPolicy = rhi::RenderingTransitionPolicy::External;
                    info.depthAttachment.target.kind = rhi::RenderingAttachmentTargetKind::Texture;
                    info.depthAttachment.target.texture = texture;
                    info.depthAttachment.format = rhi::Format::D32_SFloat;
                    info.depthAttachment.loadOp = rhi::LoadOp::Clear;
                    info.depthAttachment.storeOp = rhi::StoreOp::Store;
                    info.depthAttachment.clearDepth = 1.0F;
                    info.depthAttachment.finalState = rhi::ResourceState::DepthWrite;
                    DUCT_TRY(ctx.commandList.BeginRendering(info));
                    auto draw = [&]() -> Result<void> {
                        DUCT_TRY(ctx.commandList.SetViewport(
                            {0, 0, static_cast<float>(kShadowMapSize),
                             static_cast<float>(kShadowMapSize), 0, 1}));
                        DUCT_TRY(
                            ctx.commandList.SetScissor({0, 0, kShadowMapSize, kShadowMapSize}));
                        return view.geometry->RecordShadow(
                            ctx.commandList, view.draws,
                            view.shadows.Cascades()[cascade].shadowMatrix, cascade);
                    }();
                    return EndRendering(ctx.commandList, std::move(draw));
                },
                {.owner = profiler::Owner::Scene, .displayName = "Shadow depth " + suffix}));
            DUCT_TRY(builder.SetDepthAttachment(resource, rhi::LoadOp::Clear, rhi::StoreOp::Store));
        }
    }

    view.shadowMetadataBuffer = frame_graph::kInvalidResourceHandle;
    if (view.localShadowsEnabled) {
        DUCT_TRY_ASSIGN(view.shadowMetadataBuffer, materialBindings_->AppendShadowMetadata(
                                                       builder, view.settings.outputId,
                                                       frameResource, *view.localShadowMetadata));
    }
    if (view.fogGrid) {
        namespace fg = frame_graph;
        constexpr auto readers = rhi::ShaderStageMask::Compute | rhi::ShaderStageMask::Fragment;
        auto& inputs = view.volumetricFog.inputs;
        inputs.cascades.fill(shadowFallbacks_.depth);
        if (view.csmEnabled)
            inputs.cascades = view.shadowMaps;
        inputs.atlas =
            view.localShadowsEnabled ? view.localShadowWorld->atlas : shadowFallbacks_.depth;
        inputs.shadowMetadata =
            view.localShadowsEnabled ? view.shadowMetadataBuffer : shadowFallbacks_.metadata;
        inputs.lightTable =
            lightTable != fg::kInvalidResourceHandle ? lightTable : shadowFallbacks_.metadata;
        inputs.ambient = view.environment.globalIrradiance;
        inputs.irradianceAtlases = irradianceAtlases;
        inputs.probeAtlases = {view.irradianceEnergy, view.irradianceGeometry, view.irradianceData};
        if (view.skyThisFrame.physical) {
            inputs.irradiance = skyReads.cubes[1];
        } else {
            DUCT_TRY_ASSIGN(const auto cube,
                            device_.rhiDevice->GetTextureInfo(inputs.ambient.texture));
            inputs.irradiance = builder.ImportTexture(
                "Fog environment irradiance", inputs.ambient.texture,
                {.width = cube.width,
                 .height = cube.height,
                 .mipLevels = cube.mipLevels,
                 .arrayLayers = cube.arrayLayers,
                 .dimension = cube.dimension,
                 .usage = cube.usage,
                 .format = cube.format,
                 .initialState = rhi::ResourceState::ShaderRead,
                 .importedOwnership = fg::ImportedResourceOwnership::ExternalOwner,
                 .lifetime = fg::FrameResourceLifetime::ImportedPersistent,
                 .outputKind = fg::FrameOutputKind::Offscreen,
                 .outputPolicy = fg::FrameOutputPolicy::SameFrame,
                 .initialShaderReadStages = readers,
                 .finalShaderReadStages = readers});
        }
        view.fogSample.serial = frameResource.frameSerial;
        auto token = view.lastSubmission.value_or(
            rhi::GpuRetirementToken{.progress = device_.rhiDevice->GetLastSubmittedGpuProgress()});
        if (view.volumetricFog.allocated && *view.volumetricFog.allocated != *view.fogGrid &&
            !token.IsValid()) {
            DUCT_TRY_ASSIGN(token, device_.rhiDevice->IssueCompletedRetirementToken(
                                       rhi::GpuQueueClass::Graphics, "froxel_resize"));
        }
        DUCT_TRY_ASSIGN(view.medium.frame.froxel,
                        fogPass_.Append(builder, view.volumetricFog, *view.fogGrid, view.fogSample,
                                        historyContext.cameraCut, view.settings.outputId,
                                        frameResource, token));
    }
    const auto readShadows = [&]() -> Result<void> {
        if (!view.shadowsEnabled)
            return Result<void>::Ok();
        const auto read = [&](frame_graph::ResourceHandle resource) {
            return builder.Read(resource, rhi::ResourceState::ShaderRead,
                                frame_graph::FrameAccessStage::FragmentShader,
                                frame_graph::FrameQueueIntent::Graphics);
        };
        if (view.csmEnabled) {
            for (auto resource : view.shadowMaps)
                DUCT_TRY(read(resource));
        }
        if (!view.csmEnabled || !view.localShadowsEnabled)
            DUCT_TRY(read(shadowFallbacks_.depth));
        if (view.localShadowsEnabled) {
            DUCT_TRY(read(view.localShadowWorld->atlas));
            return read(view.shadowMetadataBuffer);
        }
        return read(shadowFallbacks_.metadata);
    };

    const auto sceneViewNormal = view.targets.PublishedSceneViewNormal();
    if (sceneViewNormal) {
        const auto normal = sceneViewNormal->resource;
        DUCT_TRY(builder.BeginPass(
            "scene_depth_normal/" + view.settings.outputId.value, frame_graph::PassType::Graphics,
            [&view, normal, sceneDepthResource, sceneDepthFormat, renderWidth,
             renderHeight](frame_graph::ExecuteContext& ctx) -> Result<void> {
                DUCT_TRY_ASSIGN(auto color,
                                ctx.ResolveTexture(normal, frame_graph::FrameAccessIntent::Write));
                DUCT_TRY_ASSIGN(
                    auto depth,
                    ctx.ResolveTexture(sceneDepthResource, frame_graph::FrameAccessIntent::Write));
                rhi::RenderingInfo info;
                info.renderWidth = renderWidth;
                info.renderHeight = renderHeight;
                info.transitionPolicy = rhi::RenderingTransitionPolicy::External;
                info.colorAttachment.target.kind = rhi::RenderingAttachmentTargetKind::Texture;
                info.colorAttachment.target.texture = color;
                info.colorAttachment.format = kSceneViewNormalFormat;
                info.colorAttachment.clearColor = kSceneViewNormalClear;
                info.colorAttachment.finalState = rhi::ResourceState::ColorAttachment;
                info.hasDepth = true;
                info.depthAttachment.target.kind = rhi::RenderingAttachmentTargetKind::Texture;
                info.depthAttachment.target.texture = depth;
                info.depthAttachment.format = sceneDepthFormat;
                info.depthAttachment.loadOp = rhi::LoadOp::Clear;
                info.depthAttachment.storeOp = rhi::StoreOp::Store;
                info.depthAttachment.clearDepth = 1.0F;
                info.depthAttachment.finalState = rhi::ResourceState::DepthWrite;
                DUCT_TRY(ctx.commandList.BeginRendering(info));
                auto draw = [&]() -> Result<void> {
                    DUCT_TRY(ctx.commandList.SetViewport({0, 0, static_cast<float>(renderWidth),
                                                          static_cast<float>(renderHeight), 0, 1}));
                    DUCT_TRY(ctx.commandList.SetScissor({0, 0, renderWidth, renderHeight}));
                    return view.geometry->RecordDepthNormal(
                        ctx.commandList, view.draws, view.geometryFrameBindGroup,
                        view.camera.viewMatrix, view.shadowsEnabled);
                }();
                return EndRendering(ctx.commandList, std::move(draw));
            },
            {.displayName = "Scene depth and view normals"}));
        DUCT_TRY(builder.SetColorAttachment(normal, rhi::LoadOp::Clear, rhi::StoreOp::Store));
        DUCT_TRY(builder.SetDepthAttachment(sceneDepthResource, rhi::LoadOp::Clear,
                                            rhi::StoreOp::Store));
    }
    const auto& ao = frame.scene.environment.scene.ambientOcclusion;
    const bool activeAo = view.allowsScreenSpaceAo && sceneViewNormal && ao.enabled &&
                          ao.intensity > 0.0F && renderWidth && renderHeight;
    const bool enableMotion = sceneViewNormal && renderWidth && renderHeight &&
                              (taa || activeAo || view.settings.requestSceneMotionReadback);
    auto& gpu = *device_.gpuRuntime;
    const auto& shaders = *localShaderLibrary_;
    DUCT_TRY(temporal_.PrepareMotion(gpu, shaders, view.temporal,
                                     {.key = historyContext.key,
                                      .extent = {renderWidth, renderHeight},
                                      .unjitteredViewProjection = view.camera.viewProjectionMatrix,
                                      .view = view.camera.viewMatrix,
                                      .cameraPosition = view.camera.cameraPosition,
                                      .jitterUv = jitterUv,
                                      .valid = enableMotion},
                                     view.frameUniforms.viewProjection,
                                     view.frameUniforms.inverseViewProjection,
                                     historyContext.cameraCut, view.draws));
    DUCT_TRY(temporal_.AppendMotion(
        gpu, shaders, builder, view.temporal, frameResource, sceneDepthResource, sceneDepthFormat,
        materialBindings_->MaterialLayout(), view.lightmap.texture.IsValid(),
        view.settings.outputId.value, view.lastSubmission));
    if (activeAo) {
        if (view.temporal.frame.aoHistory)
            view.temporal.pending.index = view.temporal.committed.index;
        DUCT_TRY_ASSIGN(const auto parameters,
                        BuildGtaoParameters(renderProjection, {renderWidth, renderHeight}, ao,
                                            view.settings.outputId.value,
                                            view.temporal.pending.index));
        DUCT_TRY(gtao_.Ensure(gpu, shaders));
        DUCT_TRY(gtao_.Append(builder, parameters, sceneDepthResource, sceneViewNormal->resource,
                              view.settings.outputId.value, view.gtaoFrame));
        DUCT_TRY(temporal_.AppendAo(gpu, shaders, builder, view.temporal, view.gtaoFrame,
                                    view.settings.outputId.value, view.lastSubmission));
        view.frameUniforms.environmentFlags[3] |= kHasScreenSpaceAO;
        view.screenVisibility = view.temporal.frame.ao;
    } else if (!view.gtaoSlots.empty()) {
        auto token = view.lastSubmission;
        if (!token) {
            DUCT_TRY_ASSIGN(token, device_.rhiDevice->IssueCompletedRetirementToken(
                                       rhi::GpuQueueClass::Graphics, "gtao_disable"));
        }
        DUCT_TRY(GtaoPass::Retire(*device_.gpuRuntime, view.gtaoSlots, *token));
        view.gtaoSlots.clear();
    }
    const auto& sun = frame.scene.lighting;
    const float fadeDistance = std::min(30.0F, sun.shadowDistance);
    const auto indirect = view.settings.indirectLightingView;
    const auto& solar = view.frameUniforms.lightDirectionIntensity;
    const auto& solarColor = view.frameUniforms.lightColorAmbient;
    const bool contact = sceneViewNormal && view.csmEnabled && sun.contactShadowLength > 0.0F &&
                         fadeDistance > 0.0F && solar.w > 0.0F &&
                         (solarColor.x > 0.0F || solarColor.y > 0.0F || solarColor.z > 0.0F) &&
                         renderWidth && renderHeight &&
                         (indirect == render::IndirectLightingView::Normal ||
                          indirect == render::IndirectLightingView::IndirectOff);
    if (contact) {
        const auto light = view.camera.viewMatrix * math::float4{solar.x, solar.y, solar.z, 0.0F};
        view.contactFrame.depth = sceneDepthResource;
        view.contactFrame.normal = sceneViewNormal->resource;
        view.contactFrame.ao = view.screenVisibility;
        DUCT_TRY(contactShadows_.Ensure(gpu, shaders));
        DUCT_TRY(contactShadows_.Append(
            builder, view.contactFrame, renderProjection, {renderWidth, renderHeight},
            math::Normalize(math::float3{light.x, light.y, light.z}), sun.contactShadowLength,
            fadeDistance, taa ? taaIndex : 0U, view.settings.outputId.value));
        view.screenVisibility = view.contactFrame.output;
        view.frameUniforms.environmentFlags[3] |= kHasContactShadows;
    } else if (!view.contactSlots.empty()) {
        auto token = view.lastSubmission;
        if (!token) {
            DUCT_TRY_ASSIGN(token, device_.rhiDevice->IssueCompletedRetirementToken(
                                       rhi::GpuQueueClass::Graphics, "contact_shadows_disable"));
        }
        DUCT_TRY(ContactShadowPass::Retire(gpu, view.contactSlots, *token));
        view.contactSlots.clear();
    }
    const auto readScreenVisibility = [&]() -> Result<void> {
        if (view.screenVisibility == frame_graph::kInvalidResourceHandle)
            return Result<void>::Ok();
        return builder.Read(view.screenVisibility, rhi::ResourceState::ShaderRead,
                            frame_graph::FrameAccessStage::FragmentShader,
                            frame_graph::FrameQueueIntent::Graphics);
    };
    const bool depthPrepassed = sceneViewNormal.has_value();
    auto scenePassResult = builder.BeginPass(
        "scene_color/" + view.settings.outputId.value, frame_graph::PassType::Graphics,
        [this, &view, hasFollowingScenePass, sceneDepthMustStore, depthPrepassed,
         sceneColorResource, sceneDepthResource, sceneColorFormat, sceneDepthFormat, renderWidth,
         renderHeight](frame_graph::ExecuteContext& ctx) -> Result<void> {
            auto sceneColor =
                ctx.ResolveTexture(sceneColorResource, frame_graph::FrameAccessIntent::Write);
            if (sceneColor.IsErr()) {
                return duct::PropagateError(std::move(sceneColor).TakeError(),
                                            "Forward SceneColor resolve failed");
            }
            auto sceneDepth = ctx.ResolveTexture(
                sceneDepthResource, depthPrepassed ? frame_graph::FrameAccessIntent::Read
                                                   : frame_graph::FrameAccessIntent::Write);
            if (sceneDepth.IsErr()) {
                return duct::PropagateError(std::move(sceneDepth).TakeError(),
                                            "Forward SceneDepth resolve failed");
            }

            rhi::RenderingInfo renderingInfo;
            renderingInfo.colorAttachment.target.kind = rhi::RenderingAttachmentTargetKind::Texture;
            renderingInfo.colorAttachment.target.texture = sceneColor.Unwrap();
            renderingInfo.colorAttachment.format = sceneColorFormat;
            renderingInfo.colorAttachment.clearColor = view.settings.clearColor;
            if (hasFollowingScenePass) {
                renderingInfo.colorAttachment.finalState = rhi::ResourceState::ColorAttachment;
            } else {
                auto sceneColorFinalState = ctx.ResolveAttachmentFinalState(sceneColorResource);
                if (sceneColorFinalState.IsErr()) {
                    return duct::PropagateError(std::move(sceneColorFinalState).TakeError(),
                                                "Forward SceneColor final state resolve failed");
                }
                renderingInfo.colorAttachment.finalState = sceneColorFinalState.Unwrap();
            }
            renderingInfo.renderWidth = renderWidth;
            renderingInfo.renderHeight = renderHeight;
            renderingInfo.hasDepth = true;
            renderingInfo.depthAttachment.target.kind = rhi::RenderingAttachmentTargetKind::Texture;
            renderingInfo.depthAttachment.target.texture = sceneDepth.Unwrap();
            renderingInfo.depthAttachment.format = sceneDepthFormat;
            renderingInfo.depthAttachment.clearDepth = 1.0F;
            renderingInfo.depthAttachment.loadOp =
                depthPrepassed ? rhi::LoadOp::Load : rhi::LoadOp::Clear;
            renderingInfo.depthAttachment.storeOp =
                depthPrepassed
                    ? rhi::StoreOp::None
                    : (sceneDepthMustStore ? rhi::StoreOp::Store : rhi::StoreOp::DontCare);
            renderingInfo.depthAttachment.finalState =
                depthPrepassed ? rhi::ResourceState::DepthRead : rhi::ResourceState::DepthWrite;
            renderingInfo.transitionPolicy = rhi::RenderingTransitionPolicy::External;

            auto renderBegin = ctx.commandList.BeginRendering(renderingInfo);
            if (renderBegin.IsErr()) {
                return renderBegin;
            }

            rhi::Viewport viewport{
                0.0F, 0.0F, static_cast<float>(renderWidth), static_cast<float>(renderHeight),
                0.0F, 1.0F};
            auto vpSet = ctx.commandList.SetViewport(viewport);
            if (vpSet.IsErr()) {
                return EndRendering(ctx.commandList, vpSet);
            }
            rhi::ScissorRect scissor{0, 0, renderWidth, renderHeight};
            auto scSet = ctx.commandList.SetScissor(scissor);
            if (scSet.IsErr()) {
                return EndRendering(ctx.commandList, scSet);
            }

            if (const auto* wireframe = std::get_if<ViewWireframeShading>(&view.settings.shading)) {
                auto geometryDraw = view.geometry->RecordWireframe(
                    ctx.commandList, view.draws, view.frameBindGroup, wireframe->color);
                if (geometryDraw.IsErr()) {
                    return EndRendering(ctx.commandList, geometryDraw);
                }
                return EndRendering(ctx.commandList, Result<void>::Ok());
            }

            const auto& preparedEnvironment = view.environment;
            if (!preparedEnvironment.bindGroup.IsValid()) {
                return EndRendering(
                    ctx.commandList,
                    Result<void>::Err(
                        ErrorCode::InvalidData,
                        "Forward environment bind group was not resolved before rendering",
                        duct::ErrorSubsystem::Rendering));
            }

            if (preparedEnvironment.drawSkybox) {
                auto skyDraw = view.skyThisFrame.physical
                                   ? physicalSky_.Record(ctx.commandList, view.physicalSky,
                                                         view.auxiliaryFrameBindGroup)
                                   : sky_->Record(ctx.commandList, view.auxiliaryFrameBindGroup,
                                                  preparedEnvironment.bindGroup);
                if (skyDraw.IsErr()) {
                    return EndRendering(ctx.commandList, skyDraw);
                }
            }

            auto geometryDraw = view.geometry->RecordOpaqueAndAlphaTest(
                ctx.commandList, view.draws, view.frameBindGroup, preparedEnvironment.bindGroup,
                view.shadowBindGroup);
            if (geometryDraw.IsErr()) {
                return EndRendering(ctx.commandList, geometryDraw);
            }
            return EndRendering(ctx.commandList, Result<void>::Ok());
        },
        {.displayName = "Scene color"});
    if (scenePassResult.IsErr()) {
        return scenePassResult;
    }
    DUCT_TRY(readIrradiance(frame_graph::FrameAccessStage::FragmentShader));
    DUCT_TRY(readLightTable());
    DUCT_TRY(readShadows());
    DUCT_TRY(skyReads.Declare(builder, view.environment.drawSkybox));
    auto sceneColorAttachment =
        builder.SetColorAttachment(sceneColorResource, rhi::LoadOp::Clear, rhi::StoreOp::Store);
    if (sceneColorAttachment.IsErr()) {
        return sceneColorAttachment;
    }
    DUCT_TRY(readScreenVisibility());
    if (sceneViewNormal) {
        DUCT_TRY(builder.Read(sceneViewNormal->resource, rhi::ResourceState::ShaderRead,
                              frame_graph::FrameAccessStage::FragmentShader,
                              frame_graph::FrameQueueIntent::Graphics));
        DUCT_TRY(builder.SetDepthReadAttachment(sceneDepthResource, rhi::LoadOp::Load,
                                                rhi::StoreOp::None));
    } else {
        DUCT_TRY(builder.SetDepthAttachment(sceneDepthResource, rhi::LoadOp::Clear,
                                            sceneDepthMustStore ? rhi::StoreOp::Store
                                                                : rhi::StoreOp::DontCare));
    }

    auto effectiveSceneColor = *publishedSceneColor;
    if (cameraMedium) {
        view.medium.frame.color = sceneColorResource;
        view.medium.frame.depth = sceneDepthResource;
        view.medium.frame.normal = sceneViewNormal->resource;
        DUCT_TRY(cameraMedium_.AppendComposite(builder, view.medium, frameResource,
                                               view.settings.outputId, extent));
        effectiveSceneColor.texture.resource = view.medium.frame.composed;
    }
    std::optional<LightShaftSun> shaftSun;
    math::float3 viewDirection{};
    const auto energy = math::float3{solarColor.x, solarColor.y, solarColor.z} * solar.w;
    if (sceneViewNormal && indirect == render::IndirectLightingView::Normal &&
        view.camera.hasActiveCamera && view.environment.drawSkybox && sun.hasDirectionalLight &&
        sun.lightShaftIntensity > 0.0F && (energy.x > 0.0F || energy.y > 0.0F || energy.z > 0.0F)) {
        // A published normal prepass already excludes debug shading and both probe captures.
        const auto light = view.camera.viewMatrix * math::float4{solar.x, solar.y, solar.z, 0.0F};
        viewDirection = {light.x, light.y, light.z};
        shaftSun = ProjectLightShaftSun(renderProjection, viewDirection);
    }
    if (shaftSun) {
        auto& shafts = view.lightShaftFrame;
        shafts.input = effectiveSceneColor.texture.resource;
        shafts.depth = sceneDepthResource;
        shafts.normal = sceneViewNormal->resource;
        DUCT_TRY(lightShafts_.Ensure(gpu, shaders));
        DUCT_TRY(lightShafts_.Append(builder, shafts, renderProjection, extent, *shaftSun,
                                     viewDirection, energy, sun.lightShaftIntensity,
                                     view.settings.outputId.value));
        effectiveSceneColor.texture.resource = shafts.output;
    } else if (!view.lightShaftSlots.empty()) {
        auto token = view.lastSubmission;
        if (!token) {
            DUCT_TRY_ASSIGN(token, device_.rhiDevice->IssueCompletedRetirementToken(
                                       rhi::GpuQueueClass::Graphics, "light_shafts_disable"));
        }
        DUCT_TRY(LightShaftPass::Retire(gpu, view.lightShaftSlots, *token));
        view.lightShaftSlots.clear();
    }
    const auto composedResource = effectiveSceneColor.texture.resource;

    const auto appendProbePreviews = [&](std::string_view name, std::string_view label, auto record,
                                         bool irradiance = false) -> Result<void> {
        DUCT_TRY(builder.BeginPass(
            std::string(name) + "/" + view.settings.outputId.value, frame_graph::PassType::Graphics,
            [record, composedResource, sceneDepthResource, sceneColorFormat, sceneDepthFormat,
             renderWidth, renderHeight](frame_graph::ExecuteContext& ctx) -> Result<void> {
                DUCT_TRY_ASSIGN(
                    auto color,
                    ctx.ResolveTexture(composedResource, frame_graph::FrameAccessIntent::Write));
                DUCT_TRY_ASSIGN(
                    auto depth,
                    ctx.ResolveTexture(sceneDepthResource, frame_graph::FrameAccessIntent::Write));
                DUCT_TRY_ASSIGN(auto colorFinal, ctx.ResolveAttachmentFinalState(composedResource));
                rhi::RenderingInfo info;
                info.colorAttachment.target.kind = rhi::RenderingAttachmentTargetKind::Texture;
                info.colorAttachment.target.texture = color;
                info.colorAttachment.format = sceneColorFormat;
                info.colorAttachment.loadOp = rhi::LoadOp::Load;
                info.colorAttachment.storeOp = rhi::StoreOp::Store;
                info.colorAttachment.finalState = colorFinal;
                info.renderWidth = renderWidth;
                info.renderHeight = renderHeight;
                info.hasDepth = true;
                info.depthAttachment.target.kind = rhi::RenderingAttachmentTargetKind::Texture;
                info.depthAttachment.target.texture = depth;
                info.depthAttachment.format = sceneDepthFormat;
                info.depthAttachment.loadOp = rhi::LoadOp::Load;
                info.depthAttachment.storeOp = rhi::StoreOp::Store;
                info.depthAttachment.finalState = rhi::ResourceState::DepthWrite;
                info.transitionPolicy = rhi::RenderingTransitionPolicy::External;
                DUCT_TRY(ctx.commandList.BeginRendering(info));
                auto draw = [&]() -> Result<void> {
                    DUCT_TRY(ctx.commandList.SetViewport({0, 0, static_cast<float>(renderWidth),
                                                          static_cast<float>(renderHeight), 0, 1}));
                    DUCT_TRY(ctx.commandList.SetScissor({0, 0, renderWidth, renderHeight}));
                    return record(ctx.commandList);
                }();
                return EndRendering(ctx.commandList, std::move(draw));
            },
            {.displayName = std::string(label)}));
        if (irradiance)
            DUCT_TRY(readIrradiance(frame_graph::FrameAccessStage::VertexShader));
        DUCT_TRY(
            builder.SetColorAttachment(composedResource, rhi::LoadOp::Load, rhi::StoreOp::Store));
        DUCT_TRY(
            builder.SetDepthAttachment(sceneDepthResource, rhi::LoadOp::Load, rhi::StoreOp::Store));
        return Result<void>::Ok();
    };
    if (!view.reflectionProbePreviews.empty())
        DUCT_TRY(appendProbePreviews("reflection_probe_previews", "Reflection probe previews",
                                     [this, &view](rhi::CommandList& commands) {
                                         return reflectionProbePreviews_->Record(
                                             commands, view.auxiliaryFrameBindGroup,
                                             view.reflectionProbePreviews);
                                     }));
    if (view.irradianceProbePreviewCount != 0)
        DUCT_TRY(appendProbePreviews(
            "irradiance_probe_previews", "Irradiance probe previews",
            [this, &view](rhi::CommandList& commands) {
                return irradianceProbePreviews_->Record(commands, view.auxiliaryFrameBindGroup,
                                                        view.irradianceProbePreviewCount);
            },
            true));

    if (hasTransparentPass) {
        auto transparentPassResult = builder.BeginPass(
            "scene_transparent/" + view.settings.outputId.value, frame_graph::PassType::Graphics,
            [this, &view, composedResource, sceneDepthResource, sceneColorFormat, sceneDepthFormat,
             renderWidth, renderHeight](frame_graph::ExecuteContext& ctx) -> Result<void> {
                auto sceneColor =
                    ctx.ResolveTexture(composedResource, frame_graph::FrameAccessIntent::Write);
                if (sceneColor.IsErr()) {
                    return duct::PropagateError(std::move(sceneColor).TakeError(),
                                                "Forward transparent SceneColor resolve failed");
                }
                auto sceneDepth =
                    ctx.ResolveTexture(sceneDepthResource, frame_graph::FrameAccessIntent::Read);
                if (sceneDepth.IsErr()) {
                    return duct::PropagateError(std::move(sceneDepth).TakeError(),
                                                "Forward transparent SceneDepth resolve failed");
                }

                rhi::RenderingInfo renderingInfo;
                renderingInfo.colorAttachment.target.kind =
                    rhi::RenderingAttachmentTargetKind::Texture;
                renderingInfo.colorAttachment.target.texture = sceneColor.Unwrap();
                renderingInfo.colorAttachment.format = sceneColorFormat;
                renderingInfo.colorAttachment.loadOp = rhi::LoadOp::Load;
                renderingInfo.colorAttachment.storeOp = rhi::StoreOp::Store;
                auto sceneColorFinalState = ctx.ResolveAttachmentFinalState(composedResource);
                if (sceneColorFinalState.IsErr()) {
                    return duct::PropagateError(
                        std::move(sceneColorFinalState).TakeError(),
                        "Forward transparent SceneColor final state resolve failed");
                }
                renderingInfo.colorAttachment.finalState = sceneColorFinalState.Unwrap();
                renderingInfo.renderWidth = renderWidth;
                renderingInfo.renderHeight = renderHeight;
                renderingInfo.hasDepth = true;
                renderingInfo.depthAttachment.target.kind =
                    rhi::RenderingAttachmentTargetKind::Texture;
                renderingInfo.depthAttachment.target.texture = sceneDepth.Unwrap();
                renderingInfo.depthAttachment.format = sceneDepthFormat;
                renderingInfo.depthAttachment.loadOp = rhi::LoadOp::Load;
                renderingInfo.depthAttachment.storeOp = rhi::StoreOp::None;
                renderingInfo.depthAttachment.finalState = rhi::ResourceState::DepthRead;
                renderingInfo.transitionPolicy = rhi::RenderingTransitionPolicy::External;

                auto renderBegin = ctx.commandList.BeginRendering(renderingInfo);
                if (renderBegin.IsErr()) {
                    return renderBegin;
                }

                rhi::Viewport viewport{
                    0.0F, 0.0F, static_cast<float>(renderWidth), static_cast<float>(renderHeight),
                    0.0F, 1.0F};
                auto vpSet = ctx.commandList.SetViewport(viewport);
                if (vpSet.IsErr()) {
                    return EndRendering(ctx.commandList, vpSet);
                }
                rhi::ScissorRect scissor{0, 0, renderWidth, renderHeight};
                auto scSet = ctx.commandList.SetScissor(scissor);
                if (scSet.IsErr()) {
                    return EndRendering(ctx.commandList, scSet);
                }

                const auto& preparedEnvironment = view.environment;
                if (!preparedEnvironment.bindGroup.IsValid()) {
                    return EndRendering(
                        ctx.commandList,
                        Result<void>::Err(
                            ErrorCode::InvalidData,
                            "Forward environment bind group was not resolved before transparent "
                            "rendering",
                            duct::ErrorSubsystem::Rendering));
                }

                auto transparentDraw = view.geometry->RecordTransparent(
                    ctx.commandList, view.draws,
                    view.transparentFrameBindGroup.IsValid() ? view.transparentFrameBindGroup
                                                             : view.frameBindGroup,
                    preparedEnvironment.bindGroup, view.shadowBindGroup);
                if (transparentDraw.IsErr()) {
                    return EndRendering(ctx.commandList, transparentDraw);
                }
                return EndRendering(ctx.commandList, Result<void>::Ok());
            },
            {.displayName = "Transparent"});
        if (transparentPassResult.IsErr()) {
            return transparentPassResult;
        }
        DUCT_TRY(readIrradiance(frame_graph::FrameAccessStage::FragmentShader));
        DUCT_TRY(readLightTable());
        DUCT_TRY(skyReads.Declare(builder, false));
        DUCT_TRY(readShadows());
        auto transparentColorAttachment =
            builder.SetColorAttachment(composedResource, rhi::LoadOp::Load, rhi::StoreOp::Store);
        if (transparentColorAttachment.IsErr()) {
            return transparentColorAttachment;
        }
        auto transparentDepthAttachment = builder.SetDepthReadAttachment(
            sceneDepthResource, rhi::LoadOp::Load, rhi::StoreOp::None);
        if (transparentDepthAttachment.IsErr()) {
            return transparentDepthAttachment;
        }
        DUCT_TRY(
            view.medium.frame.ReadAerial(builder, frame_graph::FrameAccessStage::FragmentShader));
        if (!view.medium.frame.Active())
            DUCT_TRY(readScreenVisibility());
    }

    if (taa) {
        DUCT_TRY_ASSIGN(effectiveSceneColor,
                        postChain_.AppendTaa(context.frameGraph, effectiveSceneColor,
                                             *publishedSceneDepth, view.temporal.frame.motion,
                                             frameResource, historyContext,
                                             frameSettings_->temporalAntiAliasing.taaSharpness));
    }
    view.postColor = effectiveSceneColor.texture.resource;

    std::optional<render::ObjectMaskBindings> producedObjectMask;
    if (objectMaskPass_ == nullptr) {
        return Result<void>::Err(ErrorCode::NotInitialized,
                                 "Forward object mask pass is not initialized",
                                 duct::ErrorSubsystem::Rendering);
    }
    if (!frameSettings_.has_value()) {
        return Result<void>::Err(ErrorCode::InvalidState,
                                 "Forward frame graph build requires this-frame settings",
                                 duct::ErrorSubsystem::Rendering);
    }
    auto maskBuild = objectMaskPass_->Build(IndexedObjectMaskBuildDesc{
        .frameGraph = &context.frameGraph,
        .identity = graphIdentity,
        .extent = {.width = renderWidth, .height = renderHeight},
        .viewProjection = view.camera.viewProjectionMatrix,
        .preparedGeometry = view.draws.geometry,
        .request = view.settings.objectMask,
    });
    if (maskBuild.IsErr()) {
        frameDiagnostics_.objectMask = {};
        return duct::PropagateError(std::move(maskBuild).TakeError(),
                                    "Forward indexed object mask failed");
    }
    producedObjectMask = std::move(maskBuild).Unwrap();
    const auto maskDiagnostics = objectMaskPass_->FrameDiagnostics();
    frameDiagnostics_.objectMask.requestedEntityCount += maskDiagnostics.requestedEntityCount;
    frameDiagnostics_.objectMask.selectedOpaqueStaticMeshCount +=
        maskDiagnostics.selectedOpaqueStaticMeshCount;
    if (!producedObjectMask->valid) {
        producedObjectMask.reset();
    }

    const bool displayTransform =
        view.settings.indirectLightingView != render::IndirectLightingView::AOOnly;
    float exposure = 1.0F;
    auto exposureBuffer = frame_graph::kInvalidResourceHandle;
    if (displayTransform && !view.settings.captureIrradiance &&
        !view.settings.captureReflectionRadiance) {
        const auto& authored = frame.scene.environment.scene.exposure;
        if (authored.exposureMode == scene::ExposureMode::Manual) {
            postChain_.ObserveManual(view.settings.outputId);
            exposure = scene::ComputeExposureMultiplier(authored.manualEV, authored.compensationEV);
        } else if (view.camera.hasActiveCamera) {
            const bool frozen = !view.settings.reflectionProbePreviews.empty() ||
                                !view.settings.irradianceProbePreview.IsNull();
            DUCT_TRY_ASSIGN(
                exposureBuffer,
                postChain_.AppendExposure(
                    context.frameGraph, effectiveSceneColor, frameResource,
                    frame.view.exposureContext, frozen,
                    {.minEV = authored.minEV,
                     .maxEV = authored.maxEV,
                     .compensationEV = authored.compensationEV,
                     .dt = frameSettings_->deltaSeconds,
                     .speedUp = authored.speedUp,
                     .speedDown = authored.speedDown,
                     .lowBP = scene::ExposurePercentToBasisPoints(authored.lowPercent),
                     .highBP = scene::ExposurePercentToBasisPoints(authored.highPercent)}));
        }
    }

    auto displayColorResult =
        view.targets.ImportDisplayOutput(builder, graphIdentity, frameResource, primaryTarget);
    if (displayColorResult.IsErr()) {
        view.targets.ClearPublishedGraphBindings();
        return Result<void>::Err(std::move(displayColorResult).TakeError());
    }
    const auto displayColor = displayColorResult.Unwrap();
    auto tonemapResult =
        postChain_.Build(context.frameGraph, effectiveSceneColor, displayColor, displayTransform,
                         exposure, frameResource.frameSlot, exposureBuffer, view.bloom);
    if (tonemapResult.IsErr()) {
        view.targets.ClearPublishedGraphBindings();
        return Result<void>::Err(std::move(tonemapResult).TakeError());
    }
    view.targets.NotePendingDisplayContent();
    if (hasOverlayPasses) {
        render::OverlayFrameContext overlayContext{
            .frameGraph = context.frameGraph,
            .expectedIdentity = graphIdentity,
            .sceneDepth = publishedSceneDepth,
            .displayColor = displayColor,
            .objectMask = producedObjectMask,
            .frameSlot = frameResource.frameSlot,
            .framesInFlight = frameResource.framesInFlight,
            .viewIndex = static_cast<std::uint32_t>(
                std::find(activeViews_.begin(), activeViews_.end(), &view) - activeViews_.begin()),
            .viewCount = static_cast<std::uint32_t>(activeViews_.size()),
            .viewMatrix = view.camera.viewMatrix,
            .projectionMatrix = view.camera.projectionMatrix,
            .viewProjectionMatrix = view.camera.viewProjectionMatrix,
            .cameraPosition = view.camera.cameraPosition,
            .sceneDepthJitterUv = jitterUv,
        };
        for (const auto& overlay : overlayPasses_) {
            DUCT_TRY(context.frameGraph.RetainExecutionOwner(overlay.pass));
            DUCT_TRY(overlay.pass->Build(overlayContext),
                     "Forward overlay pass '" + overlay.id + "' failed");
        }
    }
    return Result<void>::Ok();
}

auto PipelineInstance::AppendLocalShadowAtlas(frame_graph::Graph& graph, render::WorldId id,
                                              const std::shared_ptr<LocalShadowWorldFrame>& world)
    -> Result<void> {
    auto& builder = graph.GetBuilder();
    constexpr auto usage = rhi::TextureUsage::DepthStencilAttachment | rhi::TextureUsage::Sampled |
                           rhi::TextureUsage::TransferSrc;
    constexpr auto clear = rhi::TextureOptimizedClearValue{.depth = 1.0F};
    frame_graph::TextureDesc desc{.width = kLocalShadowAtlasSize,
                                  .height = kLocalShadowAtlasSize,
                                  .usage = usage,
                                  .format = rhi::Format::D32_SFloat,
                                  .optimizedClearValue = clear,
                                  .debugName = "local_shadow_atlas"};
    const auto& capture = world->capture;
    auto load = rhi::LoadOp::Clear;
    std::uint32_t skip = 0, count = world->plan.stats.drawnFaces;
    if (capture) {
        if (!capture->atlas.IsValid()) {
            DUCT_ASSERT(world->casterView, "Prepare the capture atlas before sampling it");
            DUCT_TRY_ASSIGN(capture->atlas, device_.gpuRuntime->CreateTexture(
                                                {.width = kLocalShadowAtlasSize,
                                                 .height = kLocalShadowAtlasSize,
                                                 .format = rhi::Format::D32_SFloat,
                                                 .usage = usage,
                                                 .optimizedClearValue = clear,
                                                 .debugName = "reflection_local_shadow_atlas"}));
            const auto& limits = device_.rhiDevice->GetFeatureProfile().limits;
            if (limits.timestampQueries && limits.timestampValidBits &&
                limits.timestampPeriodNs > 0) {
                DUCT_TRY_ASSIGN(capture->timer,
                                device_.rhiDevice->CreateTimestampQueryPool(
                                    {.count = 2, .debugName = "reflection_local_shadow_prep"}));
            }
        }
        // A capture export ends in ShaderRead. This also gives consecutive Load/Store batches
        // an explicit read-to-depth transition, rather than relying on a same-layout barrier.
        desc.initialState =
            capture->atlasInitialized ? rhi::ResourceState::ShaderRead : rhi::ResourceState::Common;
        desc.importedOwnership = frame_graph::ImportedResourceOwnership::ExternalOwner;
        desc.lifetime = frame_graph::FrameResourceLifetime::ImportedPersistent;
        desc.outputKind = frame_graph::FrameOutputKind::Capture;
        desc.outputPolicy = frame_graph::FrameOutputPolicy::SameFrame;
        desc.finalShaderReadStages = rhi::ShaderStageMask::Fragment;
        world->atlas = builder.ImportTexture("reflection_local_shadow_atlas", capture->atlas, desc);
        if (!world->casterView)
            return Result<void>::Ok();
        skip = capture->submittedFaces;
        DUCT_ASSERT(skip <= count, "Frozen capture caster set changed during preparation");
        count = std::min(count - skip, capture->batchLimit);
        load = skip == 0 ? rhi::LoadOp::Clear : rhi::LoadOp::Load;
    } else {
        DUCT_TRY_ASSIGN(world->atlas, builder.CreateTexture(desc));
    }
    const auto atlas = world->atlas;
    const auto timer = capture ? capture->timer : rhi::TimestampQueryPoolHandle{};
    DUCT_TRY(builder.BeginPass(
        (capture ? "reflection_shadow_prep/" : "local_shadow_atlas/") + std::to_string(id.value),
        frame_graph::PassType::Graphics,
        [world, atlas, load, skip, count, timer](frame_graph::ExecuteContext& ctx) -> Result<void> {
            DUCT_TRY_ASSIGN(auto texture,
                            ctx.ResolveTexture(atlas, frame_graph::FrameAccessIntent::Write));
            if (timer.IsValid()) {
                DUCT_TRY(ctx.commandList.ResetTimestamps(timer, 0, 2));
                DUCT_TRY(ctx.commandList.WriteTimestamp(timer, 0));
            }
            rhi::RenderingInfo info;
            info.hasColor = false;
            info.hasDepth = true;
            info.renderWidth = info.renderHeight = kLocalShadowAtlasSize;
            info.transitionPolicy = rhi::RenderingTransitionPolicy::External;
            auto& depth = info.depthAttachment;
            depth.target.kind = rhi::RenderingAttachmentTargetKind::Texture;
            depth.target.texture = texture;
            depth.format = rhi::Format::D32_SFloat;
            depth.loadOp = load;
            depth.storeOp = rhi::StoreOp::Store;
            depth.clearDepth = 1.0F;
            depth.finalState = rhi::ResourceState::DepthWrite;
            DUCT_TRY(ctx.commandList.BeginRendering(info));
            const auto& view = *world->casterView;
            auto draw = [&]() -> Result<void> {
                std::uint32_t nonempty = 0;
                for (std::size_t j = 0; j < world->plan.grants.size(); ++j) {
                    const auto& grant = world->plan.grants[j];
                    for (std::uint32_t i = grant.firstFace; i < grant.firstFace + grant.faceCount;
                         ++i) {
                        const auto& casters = view.draws.localShadowFaceCasters[i];
                        if (casters.empty())
                            continue;
                        const auto faceIndex = nonempty++;
                        if (faceIndex < skip)
                            continue;
                        if (faceIndex >= skip + count)
                            return Result<void>::Ok();
                        const auto& face = world->plan.faces[i];
                        const auto x = face.tile[0];
                        const auto y = face.tile[1];
                        const auto size = face.tile[2];
                        DUCT_TRY(ctx.commandList.SetViewport(
                            {static_cast<float>(x), static_cast<float>(y), static_cast<float>(size),
                             static_cast<float>(size), 0, 1}));
                        DUCT_TRY(
                            ctx.commandList.SetScissor({static_cast<std::int32_t>(x),
                                                        static_cast<std::int32_t>(y), size, size}));
                        DUCT_TRY(view.geometry->RecordShadowFace(ctx.commandList, view.draws,
                                                                 face.logicalWorldToClip, casters,
                                                                 world->planes[j]));
                    }
                }
                return Result<void>::Ok();
            }();
            DUCT_TRY(EndRendering(ctx.commandList, std::move(draw)));
            if (timer.IsValid()) {
                DUCT_TRY(ctx.commandList.WriteTimestamp(timer, 1));
                DUCT_TRY(ctx.commandList.ResolveTimestamps(timer, 0, 2));
            }
            return Result<void>::Ok();
        },
        {.hasSideEffects = true,
         .owner = profiler::Owner::Scene,
         .displayName = "Local shadow atlas"}));
    DUCT_TRY(builder.SetDepthAttachment(atlas, load, rhi::StoreOp::Store));
    if (capture)
        capture->recording =
            render::ReflectionShadowCapture::Batch{count, world->plan.stats.drawnFaces};
    return Result<void>::Ok();
}

auto PipelineInstance::BuildGraph(const render::GraphBuildContext& context) -> Result<void> {
    auto beginBuild = frameState_.BeginBuildGraph();
    if (beginBuild.IsErr()) {
        return beginBuild;
    }

    FrameGraphContext graphContext{
        .primaryPresentationTarget = device_.primaryPresentationTarget,
        .frameGraph = context.frameGraph,
        .frameResource = frameResource_,
        .acquiredPresentationTargets = context.acquiredPresentationTargets,
        .unavailablePresentationTargets = context.unavailablePresentationTargets,
        .failedPresentationTargets = context.failedPresentationTargets,
    };
    auto build = Result<void>::Ok();
    frameDiagnostics_.objectMask = {};
    for (const auto& [id, world] : localShadowWorlds_)
        if (world->casterView || (world->capture && !world->plan.grants.empty()))
            DUCT_TRY(AppendLocalShadowAtlas(context.frameGraph, id, world));
    shadowFallbacks_ = {};
    if (std::ranges::any_of(activeViews_, [](const auto* view) {
            return view->fogGrid.has_value() ||
                   (view->shadowsEnabled && (!view->csmEnabled || !view->localShadowsEnabled));
        })) {
        DUCT_TRY_ASSIGN(shadowFallbacks_,
                        materialBindings_->AppendShadowFallbacks(context.frameGraph.GetBuilder()));
    }
    for (auto* view : activeViews_) {
        auto ownerScope = context.frameGraph.GetBuilder().WithDefaultOwner(view->settings.owner);
        auto nameScope =
            context.frameGraph.GetBuilder().WithDisplayNamePrefix(view->settings.displayNamePrefix);
        auto retained =
            context.frameGraph.RetainExecutionOwner(views_.at(view->settings.outputId.value));
        if (retained.IsErr()) {
            build = std::move(retained);
            break;
        }
        if (view->preparingLocalShadows)
            continue;
        DUCT_TRY_ASSIGN(auto published,
                        sceneSource_->ReadFrame(context.snapshot.serial, view->settings.outputId));
        const auto& frame = published.get();
        build = AssembleFrameGraph(graphContext, *view, frame);
        if (build.IsErr()) {
            break;
        }
        const auto& extraction = frame.scene.extraction;
        render::OutputContent content;
        content.skippedObjectCount = extraction.skippedNullMeshCount +
                                     extraction.skippedMissingMeshCount +
                                     extraction.skippedInvalidResourceCount;
        if (view->camera.hasActiveCamera) {
            std::unordered_set<ecs::EntityHandle, ecs::EntityHandle::Hash> objects;
            for (const auto& item : frame.visibility.items.GetItems()) {
                objects.insert(item.sourceRuntimeEntity);
            }
            content.drawnObjectCount = objects.size();
        }
        // PrepareGpuFrame submits and consumes the shared upload transaction before graph build.
        // No pending-upload draw is replaced or skipped; only extraction skips remain incomplete.
        if (content.skippedObjectCount == 0 && content.drawnObjectCount != 0) {
            content.completeness = render::OutputCompleteness::Complete;
        }
        view->content = std::move(content);
    }
    if (build.IsErr()) {
        if (frameSettings_.has_value()) {
            for (auto& view : frameSettings_->views) {
                view.objectMask = {};
            }
        }
        if (objectMaskPass_) {
            objectMaskPass_->ClearPublishedBindings();
        }
        frameDiagnostics_.objectMask = {};
        return duct::PropagateError(std::move(build).TakeError(),
                                    "ForwardRenderPipeline graph build failed");
    }
    return frameState_.CompleteBuildGraph();
}

auto PipelineInstance::EndFrame(const render::FrameEndContext& context) -> Result<void> {
    if (!activeFrameSerial_ || *activeFrameSerial_ != context.serial) {
        return Result<void>::Err(ErrorCode::InvalidState,
                                 "Forward EndFrame: serial does not identify the active frame",
                                 duct::ErrorSubsystem::Rendering);
    }
    auto endFrame = frameState_.EndFrame(context.submitted);
    if (endFrame.IsErr()) {
        return endFrame;
    }
    activeFrameSerial_.reset();
    const auto temporalToken =
        context.submitted
            ? rhi::GpuRetirementToken{.progress = device_.rhiDevice->GetLastSubmittedGpuProgress()}
            : rhi::GpuRetirementToken{};
    postChain_.EndFrame(context.submitted, temporalToken);
    physicalSky_.EndFrame(context.submitted);
    for (auto& [id, view] : views_) {
        view->targets.EndFrame(context.submitted);
        physicalSky_.EndView(view->physicalSky, context.submitted);
        view->medium.EndFrame(context.submitted);
        view->volumetricFog.EndFrame(context.submitted);
        if (context.submitted)
            view->submittedSky = view->skyThisFrame;
        DUCT_TRY(TemporalPass::Finish(*device_.gpuRuntime, view->temporal,
                                      context.submitted ? context.serial : render::FrameSerial{},
                                      temporalToken));
        if (!context.submitted && view->activeLights && view->activeLights->allocatedFrame != 0 &&
            !device_.rhiDevice->IsDeviceLost()) {
            // This slot was allocated for an unsubmitted frame; it has no commands on the GPU.
            const rhi::GpuRetirementToken token{
                .progress = device_.rhiDevice->GetLastSubmittedGpuProgress()};
            if (token.IsValid())
                DUCT_TRY(
                    LightClusterProgram::Retire(*device_.gpuRuntime, *view->activeLights, token));
        }
    }
    auto retire = RetireUnusedViews(context.submitted);
    ClearFramePublication();
    auto release = ReleaseQueuedTransientResources();
    if (retire.IsErr()) {
        auto error = std::move(retire).TakeError();
        if (release.IsErr()) {
            error = std::move(error).WithRelated(std::move(release).TakeError());
        }
        return Result<void>::Err(std::move(error));
    }
    return release;
}

void PipelineInstance::SetFrameResourceContext(
    std::optional<rhi::FrameResourceContext> context) noexcept {
    frameResource_ = context;
}

void PipelineInstance::OnFramebufferResized(std::uint32_t width, std::uint32_t height) {
    if (frameState_.State() == PipelineFrameState::ShutDown) {
        return;
    }
    for (auto& [id, view] : views_) {
        const auto offscreenWidth = targetConfig_.output == ViewportOutput::Swapchain
                                        ? width
                                        : view->targets.OffscreenWidth();
        const auto offscreenHeight = targetConfig_.output == ViewportOutput::Swapchain
                                         ? height
                                         : view->targets.OffscreenHeight();
        view->targets.SetExtentsForResize(offscreenWidth, offscreenHeight, width, height);
    }
}

void PipelineInstance::Shutdown() {
    if (frameState_.State() == PipelineFrameState::ShutDown) {
        return;
    }
    const bool deviceLost = device_.rhiDevice != nullptr && device_.rhiDevice->IsDeviceLost();
    if (device_.rhiDevice != nullptr && !deviceLost) {
        device_.rhiDevice->WaitIdle();
    }
    if (transientPool_.has_value()) {
        if (ledgerSink_.has_value() && device_.rhiDevice != nullptr && !deviceLost) {
            auto token = device_.rhiDevice->IssueCompletedRetirementToken(
                rhi::GpuQueueClass::Graphics, "forward_transient_pool_shutdown");
            if (token.IsOk()) {
                transientPool_->Destroy(*device_.rhiDevice, *ledgerSink_, token.Unwrap());
            } else {
                DUCT_LOG_ERROR(kLogCategory,
                               "Forward transient pool shutdown token creation failed "
                               "(owner=%s, slots=%u, queued releases=%s): %s",
                               "ForwardRenderPipeline.transientPool", transientPool_->SlotCount(),
                               transientPool_->HasQueuedResources() ? "yes" : "no",
                               std::string(token.GetError().Message()).c_str());
                if (frameLifecycle_ != nullptr) {
                    auto unsubscribed = transientPool_->UnsubscribeFrom(*frameLifecycle_);
                    if (unsubscribed.IsErr()) {
                        DUCT_LOG_ERROR(
                            kLogCategory,
                            "Forward transient pool shutdown unsubscribe failed (owner=%s, "
                            "slots=%u): %s",
                            "ForwardRenderPipeline.transientPool", transientPool_->SlotCount(),
                            std::string(unsubscribed.GetError().Message()).c_str());
                    }
                }
            }
        } else {
            if (deviceLost) {
                DUCT_LOG_ERROR(kLogCategory,
                               "device lost: abandoning the transient pool without completed "
                               "retirement proof; unsubscribing and dropping the generation");
            }
            if (frameLifecycle_ != nullptr) {
                auto unsubscribed = transientPool_->UnsubscribeFrom(*frameLifecycle_);
                if (unsubscribed.IsErr()) {
                    DUCT_LOG_ERROR(
                        kLogCategory,
                        "Forward transient pool abandonment unsubscribe failed (owner=%s, "
                        "slots=%u): %s",
                        "ForwardRenderPipeline.transientPool", transientPool_->SlotCount(),
                        std::string(unsubscribed.GetError().Message()).c_str());
                }
            }
        }
        transientPool_.reset();
        ledgerSink_.reset();
        frameLifecycle_ = nullptr;
    }
    overlayPasses_.clear();
    activeFrameSerial_.reset();
    DestroyOwners();
    frameState_.Shutdown();
    log::Write(log::Level::Info, kLogCategory, "Forward render pipeline destroyed");
}

auto PipelineInstance::GetPersistentOutput(const render::OutputId& outputId) const noexcept
    -> std::optional<render::OutputTexture> {
    const auto it = views_.find(outputId.value);
    return it != views_.end() ? it->second->targets.PersistentOutput() : std::nullopt;
}

auto PipelineInstance::GetPublishedSceneColor(const render::OutputId& outputId) const noexcept
    -> std::optional<render::ColorGraphBinding> {
    const auto it = views_.find(outputId.value);
    if (it == views_.end())
        return std::nullopt;
    const auto& view = *it->second;
    auto color = view.targets.PublishedSceneColor();
    if (color && view.medium.frame.Active())
        color->texture.resource = view.medium.frame.composed;
    return color;
}

auto PipelineInstance::GetPublishedSceneDepth(const render::OutputId& outputId) const noexcept
    -> std::optional<render::DepthGraphBinding> {
    const auto it = views_.find(outputId.value);
    return it != views_.end() ? it->second->targets.PublishedSceneDepth() : std::nullopt;
}

auto PipelineInstance::GetPublishedSceneViewNormal(const render::OutputId& outputId) const noexcept
    -> std::optional<render::GraphTextureBinding> {
    const auto it = views_.find(outputId.value);
    return it != views_.end() ? it->second->targets.PublishedSceneViewNormal() : std::nullopt;
}

auto PipelineInstance::GetPublishedDisplayColor(const render::OutputId& outputId) const noexcept
    -> std::optional<render::ColorGraphBinding> {
    const auto it = views_.find(outputId.value);
    return it != views_.end() ? it->second->targets.PublishedDisplayColor() : std::nullopt;
}

auto PipelineInstance::AcquireRayBuildMesh(resource::Handle<resource::MeshResource> handle)
    -> Result<render::RayBuildMeshLease> {
    DUCT_TRY_ASSIGN(const auto mesh, device_.resourceRegistry->Get(handle));
    return residency_->AcquireRayBuildMesh(handle, mesh.get());
}

auto PipelineInstance::GetFrameDiagnostics() const noexcept -> PipelineFrameDiagnostics {
    auto diagnostics = frameDiagnostics_;
    if (residency_ != nullptr) {
        // Owner-thread read of the residency manager's cached counters. The
        // caller receives a value copy and no reference to residency state.
        diagnostics.residency = residency_->Metrics();
    }
    return diagnostics;
}

auto PipelineInstance::GetOutputContent(const render::OutputId& outputId) const
    -> std::optional<render::OutputContent> {
    if (frameState_.State() != PipelineFrameState::GraphBuilt) {
        return std::nullopt;
    }
    const auto found = views_.find(outputId.value);
    return found != views_.end() ? found->second->content : std::nullopt;
}

void PipelineInstance::InvalidateFrameInputs() noexcept {
    ClearFramePublication();
    frameDiagnostics_.preparedGeometryCount = 0;
    frameDiagnostics_.objectMask = {};
}

auto PipelineInstance::RetireUnusedViews(bool submitted) -> Result<void> {
    if (!frameSettings_) {
        return Result<void>::Ok();
    }
    for (auto it = views_.begin(); it != views_.end();) {
        auto& view = *it->second;
        const bool active =
            std::any_of(frameSettings_->views.begin(), frameSettings_->views.end(),
                        [&](const auto& settings) { return settings.outputId.value == it->first; });
        if (!active && !submitted && view.temporal.committed.valid) {
            // An aborted view list cannot drop the last submitted temporal state.
            ++it;
            continue;
        }
        const bool retireLights =
            !view.lightSlots.empty() && (!active || view.lightInput.prefix.empty());
        if (active && !view.targets.HasReplacedTextures() && !retireLights) {
            ++it;
            continue;
        }
        auto token = view.lastSubmission;
        if (!token && retireLights) {
            const auto progress = device_.rhiDevice->GetLastSubmittedGpuProgress();
            if (progress.IsValid())
                token = rhi::GpuRetirementToken{.progress = progress};
        }
        if (!token) {
            DUCT_TRY_ASSIGN(auto completed,
                            device_.rhiDevice->IssueCompletedRetirementToken(
                                rhi::GpuQueueClass::Graphics, "forward_view_retire"));
            token = completed;
        }
        DUCT_TRY(view.targets.RetireReplacedTextures(*token));
        if (retireLights) {
            for (auto& slot : view.lightSlots)
                DUCT_TRY(LightClusterProgram::Retire(*device_.gpuRuntime, slot, *token));
            view.lightSlots.clear();
            view.activeLights = nullptr;
        }
        if (!active) {
            DUCT_TRY(view.targets.RetireResources(*token));
            DUCT_TRY(TemporalPass::Retire(*device_.gpuRuntime, view.temporal, *token));
            DUCT_TRY(GtaoPass::Retire(*device_.gpuRuntime, view.gtaoSlots, *token));
            DUCT_TRY(ContactShadowPass::Retire(*device_.gpuRuntime, view.contactSlots, *token));
            DUCT_TRY(LightShaftPass::Retire(*device_.gpuRuntime, view.lightShaftSlots, *token));
            DUCT_TRY(materialBindings_->RetireView(view.settings.outputId, *token));
            DUCT_TRY(environment_->RetireView(view.settings.outputId, *token));
            DUCT_TRY(cameraMedium_.RetireView(view.medium, *token));
            DUCT_TRY(fogPass_.RetireView(view.volumetricFog, *token));
            DUCT_TRY(physicalSky_.RetireView(view.physicalSky, *token));
            DUCT_TRY(reflectionProbePreviews_->RetireView(view.settings.outputId, *token));
            DUCT_TRY(postChain_.RetireView(view.settings.outputId, *token));
            it = views_.erase(it);
        } else {
            ++it;
        }
    }
    device_.gpuRuntime->CollectRetired();
    return Result<void>::Ok();
}

void PipelineInstance::ClearFramePublication() noexcept {
    for (auto& [id, view] : views_) {
        view->targets.ClearPublishedGraphBindings();
        view->gtaoFrame = {};
        view->contactFrame = {};
        view->lightShaftFrame = {};
        view->screenVisibility = frame_graph::kInvalidResourceHandle;
        view->draws.opaque.clear();
        view->draws.alphaTest.clear();
        view->draws.transparent.clear();
        view->draws.geometry.clear();
        view->settings.reflectionShadows.reset();
        view->environment = {};
        view->content.reset();
    }
    frameSettings_.reset();
    activeViews_.clear();
    localShadowWorlds_.clear();
    if (objectMaskPass_) {
        objectMaskPass_->ClearPublishedBindings();
    }
}

auto PipelineInstance::SetFrameSettings(PipelineFrameSettings settings) -> Result<void> {
    if (frameState_.State() == PipelineFrameState::ShutDown) {
        return Result<void>::Err(ErrorCode::InvalidState,
                                 "ForwardRenderPipelineInstance is shut down",
                                 duct::ErrorSubsystem::Rendering);
    }
    DUCT_TRY(config::ValidateTemporalAntiAliasing(settings.temporalAntiAliasing));
    frameSettings_ = std::move(settings);
    return Result<void>::Ok();
}

auto PipelineInstance::ConfigureOverlayPasses(render::OverlaySetDesc overlaySet) -> Result<void> {
    if (frameState_.State() == PipelineFrameState::ShutDown) {
        return Result<void>::Err(ErrorCode::InvalidState,
                                 "ForwardRenderPipelineInstance is shut down",
                                 duct::ErrorSubsystem::Rendering);
    }
    if (frameState_.State() != PipelineFrameState::Ready) {
        return Result<void>::Err(ErrorCode::InvalidState,
                                 "ConfigureOverlayPasses requires no active frame",
                                 duct::ErrorSubsystem::Rendering);
    }
    if (!overlaySet.passes.empty() && targetConfig_.output != ViewportOutput::ViewportTexture) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "Forward overlays require ViewportTexture output",
                                 ErrorSubsystem::Rendering);
    }
    auto valid = ValidateOverlaySet(overlaySet, preserveSceneDepth_);
    if (valid.IsErr()) {
        return valid;
    }
    if (frameLifecycle_ != nullptr) {
        auto drain = frameLifecycle_->DrainInFlightFrames();
        if (drain.IsErr()) {
            return duct::PropagateError(std::move(drain).TakeError(),
                                        "ConfigureOverlayPasses: prior submissions must retire");
        }
    }
    if (frameLifecycle_ == nullptr && !overlayPasses_.empty() && device_.rhiDevice != nullptr &&
        device_.rhiDevice->GetCompletedGpuProgress() <
            device_.rhiDevice->GetLastSubmittedGpuProgress()) {
        return Result<void>::Err(
            ErrorCode::InvalidState,
            "ConfigureOverlayPasses: pending GPU work requires a bound lifecycle",
            duct::ErrorSubsystem::Rendering);
    }
    overlayPasses_ = std::move(overlaySet.passes);
    return Result<void>::Ok();
}

auto PipelineInstance::ClearOverlayPasses() -> Result<void> {
    return ConfigureOverlayPasses({});
}

auto PipelineInstance::PrepareLocalShadowPlanes(rhi::FrameResourceContext frame) -> Result<void> {
    auto& device = *device_.rhiDevice;
    auto& gpu = *device_.gpuRuntime;
    const auto stride = AlignUniformBindingRange(device, sizeof(math::float4));
    DUCT_ASSERT(frame.frameSlot < frame.framesInFlight, "Invalid acquired shadow plane frame slot");
    const auto isRectangle = [](const LocalShadowGrant& grant) {
        return grant.key.kind == scene_renderer::LocalLightKind::Rectangle;
    };
    for (auto& [id, world] : localShadowWorlds_) {
        if (!world->casterView)
            continue;
        const auto& grants = world->plan.grants;
        const auto rectangleCount =
            static_cast<std::size_t>(std::ranges::count_if(grants, isRectangle));
        if (rectangleCount == 0)
            continue;
        auto& slots = localShadowPlaneSlots_[id];
        if (slots.size() < frame.framesInFlight)
            slots.resize(frame.framesInFlight);
        auto& slot = slots[frame.frameSlot];
        if (slot.groups.size() < rectangleCount) {
            // Each descriptor always addresses the same element in this slot's uniform buffer.
            // Grow the pair together so a failed allocation leaves the previous slot usable.
            LocalShadowPlaneSlot replacement;
            auto grow = [&]() -> Result<void> {
                const auto capacity = std::bit_ceil(rectangleCount);
                DUCT_ASSERT(capacity <= kMaxLocalShadowLights, "Shadow plane capacity exceeded");
                DUCT_TRY_ASSIGN(replacement.buffer,
                                gpu.CreateBuffer({.size = stride * capacity,
                                                  .usage = rhi::BufferUsage::Uniform,
                                                  .memoryUsage = rhi::MemoryUsage::CpuToGpu,
                                                  .debugName = "local_shadow_planes"}));
                replacement.groups.resize(capacity);
                for (std::size_t i = 0; i < capacity; ++i) {
                    auto& group = replacement.groups[i];
                    DUCT_TRY_ASSIGN(group, gpu.AllocateBindGroup(
                                               {.layout = clipPlaneLayout_,
                                                .kind = gpu_runtime::DescriptorKind::UniformBuffer,
                                                .debugName = "local_shadow_clip_plane"}));
                    const rhi::BindGroupWrite write{.bindGroup = group,
                                                    .binding = 0,
                                                    .type = rhi::BindingType::UniformBuffer,
                                                    .buffer = {.buffer = replacement.buffer,
                                                               .offset = stride * i,
                                                               .range = stride}};
                    DUCT_TRY(gpu.UpdateBindGroup(std::span{&write, 1}));
                }
                return RetireLocalShadowPlaneSlot(slot);
            }();
            if (grow.IsErr()) {
                auto error = std::move(grow).TakeError();
                auto cleanup = RetireLocalShadowPlaneSlot(replacement);
                if (cleanup.IsErr())
                    error = std::move(error).WithRelated(std::move(cleanup).TakeError());
                return Result<void>::Err(std::move(error));
            }
            slot = std::move(replacement);
        }
        // Frame acquisition has retired this slot. Only the plane values change in steady state.
        std::size_t plane = 0;
        for (std::size_t i = 0; i < grants.size(); ++i) {
            if (!isRectangle(grants[i]))
                continue;
            DUCT_TRY(device.WriteBuffer(slot.buffer, stride * plane,
                                        std::as_bytes(std::span{&grants[i].emitterPlane, 1})));
            world->planes[i] = slot.groups[plane++];
        }
        world->planeSlot = &slot;
    }
    return Result<void>::Ok();
}

auto PipelineInstance::RetireLocalShadowPlaneSlot(LocalShadowPlaneSlot& slot) -> Result<void> {
    if (!slot.buffer.IsValid())
        return Result<void>::Ok();
    auto token = slot.lastUse;
    if (!token) {
        DUCT_TRY_ASSIGN(token, device_.rhiDevice->IssueCompletedRetirementToken(
                                   rhi::GpuQueueClass::Graphics, "unused_local_shadow_planes"));
    }
    auto& gpu = *device_.gpuRuntime;
    for (auto& group : slot.groups) {
        if (group.IsValid()) {
            DUCT_TRY(gpu.RetireBindGroup(group, *token));
            group.Reset();
        }
    }
    DUCT_TRY(gpu.RetireBuffer(slot.buffer, *token));
    slot = {};
    return Result<void>::Ok();
}

auto PipelineInstance::RetireDetachedShadowPlanes() -> Result<void> {
    for (auto it = localShadowPlaneSlots_.begin(); it != localShadowPlaneSlots_.end();) {
        if (sceneSource_->HasWorld(it->first)) {
            ++it;
            continue;
        }
        for (auto& slot : it->second)
            DUCT_TRY(RetireLocalShadowPlaneSlot(slot));
        it = localShadowPlaneSlots_.erase(it);
    }
    return Result<void>::Ok();
}

auto PipelineInstance::PreparePhysicalizedFrame(const frame_graph::Physicalization& physicalization,
                                                rhi::FrameResourceContext frameResource)
    -> Result<void> {
    DUCT_TRY(PrepareLocalShadowPlanes(frameResource));
    for (auto* view : activeViews_) {
        if (view->preparingLocalShadows)
            continue;
        const auto physicalSceneColor = physicalization.textureHandles.find(view->postColor);
        if (physicalSceneColor == physicalization.textureHandles.end() ||
            !physicalSceneColor->second.IsValid()) {
            return Result<void>::Err(
                ErrorCode::InvalidState,
                "Forward physicalized frame did not produce a valid SceneColor texture",
                duct::ErrorSubsystem::Rendering);
        }
        DUCT_TRY(postChain_.BindPhysicalized(view->settings.outputId, physicalSceneColor->second,
                                             physicalization));
        const auto normal = view->targets.PublishedSceneViewNormal();
        auto sceneViewNormal = view->sceneViewNormalFallback;
        if (normal) {
            const auto found = physicalization.textureHandles.find(normal->resource);
            if (found == physicalization.textureHandles.end() || !found->second.IsValid()) {
                return Result<void>::Err(ErrorCode::InvalidState,
                                         "Physicalization omitted SceneViewNormal",
                                         ErrorSubsystem::Rendering);
            }
            sceneViewNormal = found->second;
        }
        auto screenVisibility = view->gtaoFallback;
        if (view->gtaoFrame.IsActive()) {
            if (view->gtaoSlots.size() < frameResource.framesInFlight)
                view->gtaoSlots.resize(frameResource.framesInFlight);
            DUCT_TRY(gtao_.BindFrame(*device_.gpuRuntime, physicalization, view->gtaoFrame,
                                     view->gtaoSlots[frameResource.frameSlot]));
        }
        if (view->contactFrame.IsActive()) {
            if (view->contactSlots.size() < frameResource.framesInFlight)
                view->contactSlots.resize(frameResource.framesInFlight);
            DUCT_TRY(contactShadows_.BindFrame(*device_.gpuRuntime, physicalization,
                                               view->contactFrame,
                                               view->contactSlots[frameResource.frameSlot]));
        }
        if (view->lightShaftFrame.IsActive()) {
            if (view->lightShaftSlots.size() < frameResource.framesInFlight)
                view->lightShaftSlots.resize(frameResource.framesInFlight);
            DUCT_TRY(lightShafts_.BindFrame(*device_.gpuRuntime, physicalization,
                                            view->lightShaftFrame,
                                            view->lightShaftSlots[frameResource.frameSlot]));
        }
        if (view->screenVisibility != frame_graph::kInvalidResourceHandle) {
            const auto result = physicalization.textureHandles.find(view->screenVisibility);
            if (result == physicalization.textureHandles.end() || !result->second.IsValid()) {
                return Result<void>::Err(
                    ErrorCode::InvalidState,
                    "Physicalization omitted the screen-space visibility output",
                    ErrorSubsystem::Rendering);
            }
            screenVisibility = result->second;
        }
        view->geometryFrameBindGroup.Reset();
        view->auxiliaryFrameBindGroup.Reset();
        view->transparentFrameBindGroup.Reset();
        const bool cameraMedium = view->medium.frame.Active();
        rhi::BufferBinding mediumUniforms, fogIrradianceUniforms;
        auto aerial = cameraMedium ? cameraMedium_.AerialBindings(view->medium)
                                   : std::array<rhi::CombinedImageSamplerBinding, 2>{};
        if (view->medium.frame.Volumetric())
            aerial[1] = fogPass_.Sampled(view->volumetricFog);
        const bool needsAuxiliaryFrame = view->environment.drawSkybox ||
                                         !view->reflectionProbePreviews.empty() ||
                                         view->irradianceProbePreviewCount != 0;
        rhi::BufferBinding localLights;
        if (const auto* slot = view->activeLights)
            localLights = {.buffer = slot->storage, .range = slot->storageBytes, .stride = 4};
        DUCT_TRY_ASSIGN(
            view->frameBindGroup,
            materialBindings_->BindFrame(
                view->settings.outputId, frameResource, view->frameUniforms,
                view->irradianceUniforms, view->irradianceEnergy, view->irradianceGeometry,
                view->irradianceData, localLights, view->lightmap,
                needsAuxiliaryFrame ? &view->auxiliaryFrameBindGroup : nullptr, sceneViewNormal,
                normal ? &view->geometryFrameBindGroup : nullptr, screenVisibility,
                cameraMedium ? &mediumUniforms : nullptr,
                cameraMedium && !view->draws.transparent.empty() ? &view->transparentFrameBindGroup
                                                                 : nullptr,
                aerial, view->medium.frame.Volumetric() ? &fogIrradianceUniforms : nullptr));
        if (cameraMedium)
            DUCT_TRY(cameraMedium_.BindComposite(physicalization, view->medium, frameResource,
                                                 mediumUniforms, aerial));
        if (view->medium.frame.Volumetric())
            DUCT_TRY(fogPass_.Bind(physicalization, view->volumetricFog, frameResource,
                                   mediumUniforms, fogIrradianceUniforms, view->shadowUniforms));
        DUCT_TRY(reflectionProbePreviews_->BindDraws(view->settings.outputId, frameResource,
                                                     view->reflectionProbePreviews,
                                                     view->lastSubmission));
        if (view->environment.local) {
            DUCT_TRY(environment_->BindLocalDraws(view->settings.outputId, frameResource,
                                                  *view->environment.local, view->draws));
        }
        if (view->shadowsEnabled) {
            const auto& textures = physicalization.textureHandles;
            const auto& buffers = physicalization.bufferHandles;
            const auto shadowTexture =
                [&](frame_graph::ResourceHandle resource) -> Result<rhi::TextureHandle> {
                const auto found = textures.find(resource);
                if (found == textures.end())
                    return Result<rhi::TextureHandle>::Err(
                        ErrorCode::InvalidState, "Physicalization omitted a shadow texture",
                        ErrorSubsystem::Rendering);
                return Result<rhi::TextureHandle>::Ok(found->second);
            };
            std::array<rhi::TextureHandle, kShadowCascadeCount> maps{};
            if (view->csmEnabled) {
                for (std::size_t i = 0; i < maps.size(); ++i) {
                    DUCT_TRY_ASSIGN(maps[i], shadowTexture(view->shadowMaps[i]));
                }
            }
            rhi::TextureHandle atlas;
            rhi::BufferHandle metadata;
            if (view->localShadowsEnabled) {
                const auto& world = *view->localShadowWorld;
                if (world.capture) {
                    // The graph declares synchronization; the capture owns this imported image.
                    atlas = world.capture->atlas;
                } else {
                    DUCT_TRY_ASSIGN(atlas, shadowTexture(world.atlas));
                }
                const auto found = buffers.find(view->shadowMetadataBuffer);
                if (found == buffers.end())
                    return Result<void>::Err(ErrorCode::InvalidState,
                                             "Physicalization omitted local shadow metadata",
                                             ErrorSubsystem::Rendering);
                metadata = found->second;
            }
            DUCT_TRY_ASSIGN(view->shadowBindGroup,
                            materialBindings_->UploadShadowUniforms(
                                view->settings.outputId, frameResource, view->shadowUniforms, maps,
                                atlas, metadata));
        }
    }
    return Result<void>::Ok();
}

auto PipelineInstance::BindFrameLifecycle(render::FrameLifecycle& lifecycle) -> Result<void> {
    if (frameState_.State() != PipelineFrameState::Ready) {
        return Result<void>::Err(ErrorCode::InvalidState,
                                 "Forward lifecycle binding requires an idle pipeline",
                                 duct::ErrorSubsystem::Rendering);
    }
    if (lifecycle.CpuSubmitLead() != 1) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "Forward shared frame resources require cpuSubmitLead=1",
                                 duct::ErrorSubsystem::Rendering);
    }
    if (frameLifecycle_ == &lifecycle) {
        return Result<void>::Ok();
    }
    if (frameLifecycle_ != nullptr) {
        return Result<void>::Err(
            ErrorCode::InvalidData,
            "ForwardRenderPipeline transient pool is already bound to a lifecycle",
            duct::ErrorSubsystem::Rendering);
    }
    if (!transientPool_.has_value()) {
        transientPool_.emplace();
    }
    auto subscribe = transientPool_->SubscribeTo(lifecycle);
    if (subscribe.IsErr()) {
        return duct::PropagateError(std::move(subscribe).TakeError(),
                                    "ForwardRenderPipeline transient pool lifecycle subscription "
                                    "failed");
    }
    frameLifecycle_ = &lifecycle;
    return Result<void>::Ok();
}

auto PipelineInstance::EnsureTransientRuntime(rhi::FrameResourceContext frameResource)
    -> Result<void> {
    if (device_.gpuRuntime == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "ForwardRenderPipeline physicalization requires GpuRuntime",
                                 duct::ErrorSubsystem::Rendering);
    }
    if (!ledgerSink_.has_value()) {
        ledgerSink_.emplace(*device_.gpuRuntime);
    }
    if (!transientPool_.has_value()) {
        transientPool_.emplace();
    }
    if (transientPool_->SlotCount() == 0) {
        auto init = transientPool_->Initialize(frameResource.framesInFlight, {});
        if (init.IsErr()) {
            return duct::PropagateError(std::move(init).TakeError(),
                                        "ForwardRenderPipeline transient pool init failed");
        }
    } else if (transientPool_->SlotCount() != frameResource.framesInFlight) {
        return Result<void>::Err(
            ErrorCode::InvalidData,
            "ForwardRenderPipeline frame resource framesInFlight changed after transient pool "
            "initialization",
            duct::ErrorSubsystem::Rendering);
    }
    return Result<void>::Ok();
}

auto PipelineInstance::ReleaseQueuedTransientResources() -> Result<void> {
    if (!transientPool_.has_value() || !transientPool_->HasQueuedResources()) {
        return Result<void>::Ok();
    }
    if (device_.rhiDevice == nullptr || !ledgerSink_.has_value() ||
        !queuedReleaseToken_.has_value()) {
        return Result<void>::Err(
            ErrorCode::NotInitialized,
            "Forward queued transient release requires the RHI device, ledger sink, and its "
            "creation-time rollback token",
            duct::ErrorSubsystem::Rendering);
    }
    auto released = transientPool_->ReleaseQueuedResources(*device_.rhiDevice, *ledgerSink_,
                                                           *queuedReleaseToken_);
    if (released.IsErr()) {
        return duct::PropagateError(std::move(released).TakeError(),
                                    "Forward queued transient resource release");
    }
    queuedReleaseToken_.reset();
    return Result<void>::Ok();
}

auto PipelineInstance::PhysicalizeFrameGraph(frame_graph::Graph& graph,
                                             rhi::FrameResourceContext frameResource,
                                             rhi::GpuRetirementToken rollbackToken)
    -> Result<frame_graph::Physicalization> {
    if (frameState_.State() == PipelineFrameState::ShutDown) {
        return Result<frame_graph::Physicalization>::Err(
            ErrorCode::NotInitialized, "Forward physicalization: pipeline is shut down",
            duct::ErrorSubsystem::Rendering);
    }
    for (const auto* view : activeViews_) {
        if (const auto color = view->targets.PublishedSceneColor(); color.has_value()) {
            auto origin = render::ValidateGraphTextureBinding(graph.GetBuilder(), color->texture,
                                                              "SceneColor");
            if (origin.IsErr()) {
                return duct::PropagateError(
                    std::move(origin).TakeError(),
                    "Forward physicalization requires the published SceneColor graph");
            }
        }
    }
    auto planResult = graph.GetCompilePlan();
    if (planResult.IsErr()) {
        return duct::PropagateError(
            std::move(planResult).TakeError(),
            "ForwardRenderPipeline physicalization requires a compiled frame graph");
    }
    const auto& compilePlan = planResult.Unwrap().get();
    frame_graph::TransientBudgetInput budget{
        .transientBudgetBytes = 0,
        .enableAliasing = true,
        .debugNamePrefix = "forward_transient",
    };
    auto physicalizationPlan =
        frame_graph::BuildPhysicalizationPlan(compilePlan, *device_.rhiDevice, budget);
    if (physicalizationPlan.IsErr()) {
        return duct::PropagateError(std::move(physicalizationPlan).TakeError(),
                                    "ForwardRenderPipeline BuildPhysicalizationPlan failed");
    }
    const auto& plan = physicalizationPlan.Unwrap();
    if (plan.aliasGroups.empty() && plan.allocations.empty()) {
        return Result<frame_graph::Physicalization>::Ok({});
    }

    DUCT_TRY(EnsureTransientRuntime(frameResource));

    render_transient_runtime::PhysicalizePolicy policy{
        .enablePhysicalAliasing = true,
        .replaceIncompatibleCachedSlot = true,
        .deferRhiResourceRelease = true,
        .debugNamePrefix = "forward_transient",
    };
    if (!rollbackToken.IsValid()) {
        return Result<frame_graph::Physicalization>::Err(
            ErrorCode::InvalidData,
            "ForwardRenderPipeline physicalization requires a valid rollback token",
            duct::ErrorSubsystem::Rendering);
    }
    auto result = render_transient_runtime::Physicalize(
        compilePlan, plan, *transientPool_, *device_.rhiDevice, *ledgerSink_,
        render::FrameSlot{.value = frameResource.frameSlot}, rollbackToken, policy);
    if (result.IsErr()) {
        if (transientPool_->HasQueuedResources()) {
            queuedReleaseToken_ = rollbackToken;
        }
        return duct::PropagateError(std::move(result).TakeError(),
                                    "ForwardRenderPipeline Physicalize failed\n" +
                                        frame_graph::BuildDebugDump(compilePlan, {}, &plan).text);
    }
    if (transientPool_->HasQueuedResources()) {
        queuedReleaseToken_ = rollbackToken;
    }
    auto physicalization = std::move(result).Unwrap().physicalization;
    auto prepare = PreparePhysicalizedFrame(physicalization, frameResource);
    if (prepare.IsErr()) {
        auto error = std::move(prepare).TakeError().WithContext(
            "ForwardRenderPipeline physicalized frame preparation failed");
        auto abort = transientPool_->QueueAbortSlotResourcesForRelease(
            render::FrameSlot{.value = frameResource.frameSlot}, *ledgerSink_, rollbackToken);
        if (transientPool_->HasQueuedResources()) {
            queuedReleaseToken_ = rollbackToken;
        }
        if (abort.IsErr()) {
            error = std::move(error).WithRelated(std::move(abort).TakeError().WithContext(
                "ForwardRenderPipeline physicalized frame deferred rollback failed"));
        }
        return Result<frame_graph::Physicalization>::Err(std::move(error));
    }
    return Result<frame_graph::Physicalization>::Ok(std::move(physicalization));
}

auto PipelineInstance::SubmitPhysicalizedFrame(rhi::FrameResourceContext frameResource,
                                               rhi::GpuRetirementToken token) -> Result<void> {
    if (frameState_.State() == PipelineFrameState::ShutDown) {
        return Result<void>::Err(ErrorCode::NotInitialized,
                                 "Forward SubmitPhysicalizedFrame: pipeline is shut down",
                                 duct::ErrorSubsystem::Rendering);
    }
    if (!token.IsValid()) {
        return Result<void>::Err(
            ErrorCode::InvalidData,
            "ForwardRenderPipeline SubmitPhysicalizedFrame requires a valid GPU retirement token",
            duct::ErrorSubsystem::Rendering);
    }
    for (auto& entry : localShadowWorlds_)
        if (auto* slot = entry.second->planeSlot)
            slot->lastUse = token;
    if (shadowFallbacks_.depth != frame_graph::kInvalidResourceHandle)
        materialBindings_->ConfirmShadowFallbacks();
    CommitLocalShadowHistory();
    for (auto* view : activeViews_) {
        view->lastSubmission = token;
        if (view->activeLights)
            view->activeLights->allocatedFrame = 0;
    }
    if (!transientPool_.has_value() || transientPool_->SlotCount() == 0) {
        return Result<void>::Ok();
    }
    if (!ledgerSink_.has_value()) {
        return Result<void>::Err(
            ErrorCode::NotInitialized,
            "ForwardRenderPipeline SubmitPhysicalizedFrame requires an initialized ledger sink",
            duct::ErrorSubsystem::Rendering);
    }
    return transientPool_->Submit(render::FrameSlot{.value = frameResource.frameSlot}, *ledgerSink_,
                                  token);
}

auto PipelineInstance::AbortPhysicalizedFrame(rhi::FrameResourceContext frameResource,
                                              rhi::GpuRetirementToken token) -> Result<void> {
    if (frameState_.State() == PipelineFrameState::ShutDown) {
        return Result<void>::Err(ErrorCode::NotInitialized,
                                 "Forward AbortPhysicalizedFrame: pipeline is shut down",
                                 duct::ErrorSubsystem::Rendering);
    }
    if (!token.IsValid()) {
        return Result<void>::Err(
            ErrorCode::InvalidData,
            "ForwardRenderPipeline AbortPhysicalizedFrame requires a valid GPU retirement token",
            duct::ErrorSubsystem::Rendering);
    }
    if (!transientPool_.has_value() || transientPool_->SlotCount() == 0) {
        return Result<void>::Ok();
    }
    if (!ledgerSink_.has_value()) {
        return Result<void>::Err(
            ErrorCode::NotInitialized,
            "ForwardRenderPipeline AbortPhysicalizedFrame requires an initialized ledger sink",
            duct::ErrorSubsystem::Rendering);
    }
    for (auto* view : activeViews_) {
        view->targets.EndFrame(false);
    }
    return transientPool_->AbortSlotResources(render::FrameSlot{.value = frameResource.frameSlot},
                                              *device_.rhiDevice, *ledgerSink_, token);
}

auto Pipeline::PipelineId() const noexcept -> render::PipelineId {
    return kRenderPipelineId;
}

auto Pipeline::CreateInstance(const render::PipelineCreateContext& context)
    -> Result<std::unique_ptr<render::PipelineInstance>> {
    if (context.pipelineId != kRenderPipelineId) {
        return Result<std::unique_ptr<render::PipelineInstance>>::Err(
            ErrorCode::InvalidData,
            "ForwardRenderPipeline CreateInstance received a mismatched pipeline id",
            duct::ErrorSubsystem::Rendering);
    }
    if (context.assemblyServices == nullptr) {
        return Result<std::unique_ptr<render::PipelineInstance>>::Err(
            ErrorCode::InvalidData,
            "ForwardRenderPipeline requires ForwardRenderPipelineAssemblyServices",
            duct::ErrorSubsystem::Rendering);
    }
    if (context.assemblyServices->PipelineId() != kRenderPipelineId) {
        return Result<std::unique_ptr<render::PipelineInstance>>::Err(
            ErrorCode::InvalidData,
            "ForwardRenderPipeline assembly services target a different pipeline",
            duct::ErrorSubsystem::Rendering);
    }
    const auto* services = dynamic_cast<const PipelineAssemblyServices*>(context.assemblyServices);
    if (services == nullptr) {
        return Result<std::unique_ptr<render::PipelineInstance>>::Err(
            ErrorCode::InvalidData,
            "ForwardRenderPipeline requires typed forward assembly services",
            duct::ErrorSubsystem::Rendering);
    }

    auto instance = PipelineInstance::Create(services->Desc());
    if (instance.IsErr()) {
        return Result<std::unique_ptr<render::PipelineInstance>>::Err(
            std::move(instance).TakeError());
    }
    std::unique_ptr<render::PipelineInstance> base = std::move(instance).Unwrap();
    return Result<std::unique_ptr<render::PipelineInstance>>::Ok(std::move(base));
}

} // namespace duct::render_pipeline_forward
