#pragma once

#include "engine/core/log/log.h"
#include "engine/rendering/frame_graph/frame_graph_physicalization_planner.h"
#include "engine/rendering/pipelines/forward/cascaded_shadow_manager.h"
#include "engine/rendering/pipelines/forward/environment/camera_medium_pass.h"
#include "engine/rendering/pipelines/forward/environment/hdri_sky_pass.h"
#include "engine/rendering/pipelines/forward/environment/ocean_pass.h"
#include "engine/rendering/pipelines/forward/environment/physical_sky_pass.h"
#include "engine/rendering/pipelines/forward/forward_environment.h"
#include "engine/rendering/pipelines/forward/forward_frame_target_manager.h"
#include "engine/rendering/pipelines/forward/forward_geometry_pass.h"
#include "engine/rendering/pipelines/forward/forward_gtao_pass.h"
#include "engine/rendering/pipelines/forward/forward_light_clusters.h"
#include "engine/rendering/pipelines/forward/forward_material_bindings.h"
#include "engine/rendering/pipelines/forward/forward_pipeline_frame_state.h"
#include "engine/rendering/pipelines/forward/forward_render_pipeline.h"
#include "engine/rendering/pipelines/forward/forward_runtime_controls.h"
#include "engine/rendering/pipelines/forward/forward_temporal_pass.h"
#include "engine/rendering/pipelines/forward/indexed_object_mask_pass.h"
#include "engine/rendering/pipelines/forward/light_shaft_pass.h"
#include "engine/rendering/pipelines/forward/lighting/forward_contact_shadow_pass.h"
#include "engine/rendering/pipelines/forward/lighting/irradiance_probe_preview_pass.h"
#include "engine/rendering/pipelines/forward/reflection_probe_preview_pass.h"
#include "engine/rendering/pipelines/forward/volumetric_fog_pass.h"
#include "engine/rendering/postprocess/post_chain.h"
#include "engine/rendering/render_residency/render_residency_manager.h"
#include "engine/rendering/render_transient_runtime/gpu_runtime_ledger_sink.h"
#include "engine/rendering/render_transient_runtime/transient_resource_pool.h"
#include "engine/rendering/scene_renderer/render_camera.h"
#include "engine/rendering/shader_system/shader_library.h"

#include <cstdint>
#include <map>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

namespace duct::frame_graph {
class Graph;
} // namespace duct::frame_graph

namespace duct::render_residency {
class Manager;
struct IrradianceVolumeRecord;
} // namespace duct::render_residency

namespace duct::scene_renderer {
class RenderSceneSource;
} // namespace duct::scene_renderer

namespace duct::render_pipeline_forward {

namespace detail {

inline constexpr log::Category kLogCategory{"ForwardRenderPipeline"};

} // namespace detail

struct FrameGraphContext {
    rhi::PresentationTargetHandle primaryPresentationTarget{};
    frame_graph::Graph& frameGraph;
    std::optional<rhi::FrameResourceContext> frameResource;
    std::span<const rhi::AcquiredPresentationTarget> acquiredPresentationTargets{};
    std::span<const rhi::UnavailablePresentationTarget> unavailablePresentationTargets{};
    std::span<const rhi::FailedPresentationTargetAcquire> failedPresentationTargets{};
};

struct PipelineCreateDesc {
    DeviceServices device;
    const shader::Library& shaderLibrary;
    PipelineCreateOptions options;
    const scene_renderer::RenderSceneSource* sceneSource = nullptr;
    config::AntiAliasingMode initialAntiAliasing = config::AntiAliasingMode::Off;
};

class PipelineAssemblyServices final : public render::PipelineAssemblyServices {
  public:
    explicit PipelineAssemblyServices(PipelineCreateDesc desc) noexcept;

    [[nodiscard]] auto PipelineId() const noexcept -> render::PipelineId override;
    [[nodiscard]] auto Desc() const noexcept -> const PipelineCreateDesc&;

  private:
    PipelineCreateDesc desc_;
};

class PipelineInstance final : public render::PipelineInstance, public RuntimeControls {
  public:
    static auto Create(PipelineCreateDesc desc) -> Result<std::unique_ptr<PipelineInstance>>;

    ~PipelineInstance() override;

    PipelineInstance(const PipelineInstance&) = delete;
    auto operator=(const PipelineInstance&) -> PipelineInstance& = delete;

    [[nodiscard]] auto BeginFrame(const render::FrameBeginContext& context)
        -> Result<void> override;
    [[nodiscard]] auto Extract(const render::ExtractContext& context) -> Result<void> override;
    [[nodiscard]] auto BuildGraph(const render::GraphBuildContext& context)
        -> Result<void> override;
    [[nodiscard]] auto EndFrame(const render::FrameEndContext& context) -> Result<void> override;

    void
    SetFrameResourceContext(std::optional<rhi::FrameResourceContext> context) noexcept override;
    void OnFramebufferResized(std::uint32_t width, std::uint32_t height) override;
    void Shutdown() override;
    void InvalidateFrameInputs() noexcept override;

    [[nodiscard]] auto GetPersistentOutput(const render::OutputId& outputId) const noexcept
        -> std::optional<render::OutputTexture> override;
    [[nodiscard]] auto GetPublishedSceneColor(const render::OutputId& outputId) const noexcept
        -> std::optional<render::ColorGraphBinding> override;
    [[nodiscard]] auto GetPublishedSceneDepth(const render::OutputId& outputId) const noexcept
        -> std::optional<render::DepthGraphBinding> override;
    [[nodiscard]] auto GetPublishedSceneViewNormal(const render::OutputId& outputId) const noexcept
        -> std::optional<render::GraphTextureBinding> override;
    [[nodiscard]] auto GetPublishedDisplayColor(const render::OutputId& outputId) const noexcept
        -> std::optional<render::ColorGraphBinding> override;
    [[nodiscard]] auto AcquireRayBuildMesh(resource::Handle<resource::MeshResource> handle)
        -> Result<render::RayBuildMeshLease> override;
    [[nodiscard]] auto PrepareLightmap(resource::Handle<resource::LightmapResource> handle)
        -> Result<bool> override;
    [[nodiscard]] auto GetMaterialStreamingMetrics() const noexcept
        -> render::MaterialStreamingMetrics override;
    [[nodiscard]] auto GetFrameDiagnostics() const noexcept -> PipelineFrameDiagnostics override;
    [[nodiscard]] auto GetOutputContent(const render::OutputId& outputId) const
        -> std::optional<render::OutputContent> override;

    [[nodiscard]] auto SetFrameSettings(PipelineFrameSettings settings) -> Result<void> override;
    [[nodiscard]] auto ConfigureOverlayPasses(render::OverlaySetDesc overlaySet)
        -> Result<void> override;
    auto ClearOverlayPasses() -> Result<void> override;
    [[nodiscard]] auto BindFrameLifecycle(render::FrameLifecycle& lifecycle)
        -> Result<void> override;
    [[nodiscard]] auto PhysicalizeFrameGraph(frame_graph::Graph& graph,
                                             rhi::FrameResourceContext frameResource,
                                             rhi::GpuRetirementToken rollbackToken)
        -> Result<frame_graph::Physicalization> override;
    [[nodiscard]] auto SubmitPhysicalizedFrame(rhi::FrameResourceContext frameResource,
                                               rhi::GpuRetirementToken token)
        -> Result<void> override;
    [[nodiscard]] auto AbortPhysicalizedFrame(rhi::FrameResourceContext frameResource,
                                              rhi::GpuRetirementToken token)
        -> Result<void> override;

  private:
    PipelineInstance() noexcept = default;

    [[nodiscard]] auto EnsureTransientRuntime(rhi::FrameResourceContext frameResource)
        -> Result<void>;
    [[nodiscard]] auto ReleaseQueuedTransientResources() -> Result<void>;
    [[nodiscard]] auto PrepareGpuFrame(render::FrameSerial serial) -> Result<void>;
    [[nodiscard]] auto AppendFrameUploads(frame_graph::Builder& builder) -> Result<void>;
    [[nodiscard]] auto HasFrameUploads() const noexcept -> bool {
        return !uploadedBuffers_.empty() || !uploadedTextures_.empty();
    }
    [[nodiscard]] auto CancelPreparedUploads() -> Result<void>;
    struct ViewState;
    [[nodiscard]] auto FindFrameUpload(rhi::TextureHandle texture) const noexcept
        -> frame_graph::ResourceHandle;
    [[nodiscard]] auto ReadFrameUpload(frame_graph::Builder& builder, rhi::BufferHandle buffer,
                                       rhi::ResourceState state,
                                       frame_graph::FrameAccessStage stage) -> Result<void>;
    [[nodiscard]] auto ReadFrameUpload(frame_graph::Builder& builder, rhi::TextureHandle texture,
                                       frame_graph::FrameAccessStage stage) -> Result<void>;
    [[nodiscard]] auto ReadDrawUploads(frame_graph::Builder& builder, const DrawCommand& draw,
                                       bool maskOnly) -> Result<void>;
    [[nodiscard]] auto ReadShadedUploads(frame_graph::Builder& builder, const ViewState& view)
        -> Result<void>;
    struct PreparedViewLighting;
    [[nodiscard]] auto UploadLightingPreviews(render::FrameSerial serial,
                                              std::span<PreparedViewLighting> lighting,
                                              render_residency::UploadTransaction* activation)
        -> Result<void>;
    [[nodiscard]] auto EnsureGeometry(bool localReflections, bool clustered, bool lightmapped)
        -> Result<GeometryPass*>;
    struct LocalShadowWorldFrame;
    struct ViewState {
        FrameTargets targets;
        GeometryDraws draws;
        using SceneIdentity = std::pair<render::WorldId, std::uint64_t>;
        SceneIdentity scene{};
        std::optional<SceneIdentity> activatedScene;
        std::optional<render::ExposureHistoryKey> textureCamera;
        bool sceneLoading = false;
        GeometryPass* geometry = nullptr;
        GeometryPass* casterGeometry =
            nullptr; // Owns the layouts used to prepare the shadow draws.
        std::uint32_t lastReflectionCandidateCount = 0;
        CascadedShadowManager shadows;
        ShadowUniforms shadowUniforms;
        std::array<frame_graph::ResourceHandle, kShadowCascadeCount> shadowMaps{};
        rhi::BindGroupHandle shadowBindGroup{};
        rhi::BindGroupHandle frameBindGroup{};
        rhi::BindGroupHandle geometryFrameBindGroup{};
        rhi::BindGroupHandle auxiliaryFrameBindGroup{};
        rhi::TextureHandle sceneViewNormalFallback{};
        rhi::TextureHandle gtaoFallback{};
        GtaoFrame gtaoFrame;
        ContactShadowFrame contactFrame;
        LightShaftFrame lightShaftFrame;
        std::vector<LightShaftGroups> lightShaftSlots;
        frame_graph::ResourceHandle screenVisibility = frame_graph::kInvalidResourceHandle;
        std::vector<rhi::BindGroupHandle> contactSlots;
        TemporalView temporal;
        frame_graph::ResourceHandle postColor = frame_graph::kInvalidResourceHandle;
        postprocess::BloomSettings bloom;
        bool taa = false;
        std::vector<GtaoBindGroups> gtaoSlots;
        FrameUniforms frameUniforms{};
        LightClusterInput lightInput;
        std::unique_ptr<LocalShadowMetadata> localShadowMetadata;
        LocalShadowWorldFrame* localShadowWorld = nullptr;
        frame_graph::ResourceHandle shadowMetadataBuffer = frame_graph::kInvalidResourceHandle;
        std::vector<LightClusterSlot> lightSlots;
        LightClusterSlot* activeLights = nullptr;
        rhi::CombinedImageSamplerBinding irradianceEnergy{}, irradianceGeometry{}, irradianceData{};
        std::shared_ptr<const scene_renderer::GpuIrradianceVolume> gpuIrradiance;
        IrradianceSetUniforms irradianceUniforms{};
        bool csmEnabled = false;
        bool localShadowsEnabled = false;
        bool preparingLocalShadows = false;
        bool shadowsEnabled = false;
        PreparedEnvironment environment;
        PhysicalSkyView physicalSky;
        // Lit camera views draw the world's ocean. With cascades and caustics they also map
        // sunlight refracted below the still water.
        bool oceanEligible = false;
        std::optional<RefractedShadow> refractedShadow;
        frame_graph::ResourceHandle refractedShadowMap = frame_graph::kInvalidResourceHandle;
        OceanReceiverFrame oceanReceivers{};
        bool drawsOcean = false;
        MediumView medium;
        VolumetricFogView volumetricFog;
        std::optional<FroxelGrid> fogGrid;
        FroxelHistory fogSample;
        std::optional<AerialParameters> aerialParameters;
        bool allowsScreenSpaceAo = false;
        rhi::BindGroupHandle transparentFrameBindGroup{};
        rhi::BindGroupHandle oceanFrameBindGroup{};
        struct SkyHistory {
            math::float3 direction{};
            bool physical = false;
            bool disk = false;
        };
        std::optional<SkyHistory> submittedSky;
        SkyHistory skyThisFrame;
        std::vector<ReflectionProbePreviewDraw> reflectionProbePreviews;
        std::uint32_t irradianceProbePreviewCount = 0;
        scene_renderer::RenderViewData camera;
        PipelineViewSettings settings;
        std::optional<rhi::GpuRetirementToken> lastSubmission;
        std::optional<render::OutputContent> content;
    };
    struct LocalShadowPlaneSlot {
        rhi::BufferHandle buffer{};
        std::vector<rhi::BindGroupHandle> groups;
        std::optional<rhi::GpuRetirementToken> lastUse;
    };
    struct LocalShadowWorldFrame {
        LocalShadowPlan plan;
        std::shared_ptr<render::ReflectionShadowCapture> capture;
        frame_graph::ResourceHandle atlas = frame_graph::kInvalidResourceHandle;
        ViewState* casterView = nullptr;
        LocalShadowPlaneSlot* planeSlot = nullptr;
        std::array<rhi::BindGroupHandle, kMaxLocalShadowLights> planes{};
    };
    struct LocalShadowHistory {
        std::vector<LocalShadowGrant> grants;
        std::vector<RejectedLocalShadow> rejected;
    };
    [[nodiscard]] auto PlanFrameLocalShadows(std::span<const PreparedViewLighting> prepared)
        -> Result<void>;
    [[nodiscard]] auto AppendLocalShadowAtlas(frame_graph::Graph& graph, render::WorldId id,
                                              const std::shared_ptr<LocalShadowWorldFrame>& world)
        -> Result<void>;
    [[nodiscard]] auto PrepareLocalShadowPlanes(rhi::FrameResourceContext frame) -> Result<void>;
    [[nodiscard]] auto RetireLocalShadowPlaneSlot(LocalShadowPlaneSlot& slot) -> Result<void>;
    [[nodiscard]] auto RetireDetachedShadowPlanes() -> Result<void>;
    void CommitLocalShadowHistory();

    [[nodiscard]] auto AssembleFrameGraph(FrameGraphContext& context, ViewState& view,
                                          const scene_renderer::RenderSceneFrame& frame,
                                          bool hasDirtyMaterialRows) -> Result<void>;
    [[nodiscard]] auto PreparePhysicalizedFrame(const frame_graph::Physicalization& physicalization,
                                                rhi::FrameResourceContext frameResource,
                                                bool readsIndexedMaterials) -> Result<void>;
    [[nodiscard]] auto PrepareFrameIndexedMaterials(rhi::FrameResourceContext frameResource)
        -> Result<void>;
    [[nodiscard]] auto RetireUnusedViews(bool submitted) -> Result<void>;
    void ClearFramePublication() noexcept;
    void DestroyOwners() noexcept;

    DeviceServices device_{};
    const scene_renderer::RenderSceneSource* sceneSource_ = nullptr;
    EnvironmentPolicy environmentPolicy_ = EnvironmentPolicy::RequireActiveEnvironment;
    bool preserveSceneDepth_ = false;
    std::unique_ptr<MaterialBindings> materialBindings_;
    std::unique_ptr<Environment> environment_;
    std::unique_ptr<GeometryPass> geometry_;
    std::unique_ptr<GeometryPass> localGeometry_;
    std::array<std::unique_ptr<GeometryPass>, 2> clusteredGeometry_;
    std::array<std::unique_ptr<GeometryPass>, 2> lightmappedGeometry_;
    LightClusterProgram lightClusters_;
    GtaoPass gtao_;
    ContactShadowPass contactShadows_;
    LightShaftPass lightShafts_;
    TemporalPass temporal_;
    // Lit variants are loaded lazily after the creation-time Library may have gone away.
    std::unique_ptr<shader::Library> localShaderLibrary_;
    std::unique_ptr<HdriSkyPass> sky_;
    PhysicalSkyPass physicalSky_;
    OceanPass oceanPass_;
    CameraMediumPass cameraMedium_;
    VolumetricFogPass fogPass_;
    std::unique_ptr<ReflectionProbePreviewPass> reflectionProbePreviews_;
    std::unique_ptr<IrradianceProbePreviewPass> irradianceProbePreviews_;
    std::unique_ptr<IndexedObjectMaskPass> objectMaskPass_;
    FrameTargetsConfig targetConfig_{};
    std::unordered_map<std::string, std::shared_ptr<ViewState>> views_;
    std::vector<ViewState*> activeViews_;
    std::map<render::WorldId, std::shared_ptr<LocalShadowWorldFrame>> localShadowWorlds_;
    rhi::BindGroupLayoutHandle clipPlaneLayout_{};
    std::map<render::WorldId, std::vector<LocalShadowPlaneSlot>> localShadowPlaneSlots_;
    struct CaptureShadowPlan {
        std::weak_ptr<render::ReflectionShadowCapture> capture;
        std::size_t probeIndex;
        std::string inputRevision;
        LocalShadowPlan plan;
    };
    std::map<render::WorldId, CaptureShadowPlan> captureShadowPlans_;
    std::map<render::WorldId, LocalShadowHistory> localShadowHistory_;
    MaterialBindings::ShadowFallbacks shadowFallbacks_;
    postprocess::PostChain postChain_{};
    std::unique_ptr<render_residency::Manager> residency_;
    std::optional<render_residency::UploadTransaction> previewUploads_;
    std::optional<render_residency::UploadTransaction> sceneUploads_;
    render_residency::Manager::LightmapHandle requestedLightmap_;
    std::uint64_t previewUploadFootprint_ = 0;
    std::vector<std::pair<rhi::BufferHandle, frame_graph::ResourceHandle>> uploadedBuffers_;
    std::vector<std::pair<rhi::TextureHandle, frame_graph::ResourceHandle>> uploadedTextures_;
    bool firstSceneActivation_ = true;
    bool physicalizedTransientSlot_ = false;
    std::uint64_t residencyFrameIndex_ = 0;
    gpu_runtime::LocalVramBudget frameLocalBudget_{};
    std::vector<render::OverlayPassDesc> overlayPasses_{};
    std::optional<PipelineFrameSettings> frameSettings_{};
    PipelineFrameDiagnostics frameDiagnostics_{};
    std::optional<rhi::FrameResourceContext> frameResource_;
    rhi::BindGroupLayoutHandle indexedMaterialLayout_;
    frame_graph::ResourceHandle indexedMaterialRecords_ = frame_graph::kInvalidResourceHandle;
    std::optional<gpu_runtime::IndexedVersionLease> indexedMaterialLease_;
    PipelineFrameStateMachine frameState_;
    std::optional<render::FrameSerial> activeFrameSerial_;
    frame_graph::PhysicalizationLayoutCache physicalizationLayout_;
    std::optional<render_transient_runtime::TransientResourcePool> transientPool_;
    std::optional<render_transient_runtime::GpuRuntimeLedgerSink> ledgerSink_;
    std::optional<rhi::GpuRetirementToken> queuedReleaseToken_;
    render::FrameLifecycle* frameLifecycle_ = nullptr;
};

} // namespace duct::render_pipeline_forward
