#pragma once

#include "editor-app/app/product/editor_lighting_bake.h"
#include "editor-app/app/product/editor_lighting_bake_timing.h"
#include "engine/jobs/job_system.h"
#include "engine/rendering/shader_system/shader_types.h"
#include "engine/resource/resource_types/lightmap_resource.h"

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <variant>
#include <vector>

namespace duct::render_runtime {
class LightingBakeGpuProcessor;
class RayBakeGpuScene;
class ReflectionBakeGpuImages;
class ReflectionCubeEncoder;
} // namespace duct::render_runtime

namespace duct::editor {

class IrradianceBakeProcessor;
class LightmapBakeStream;

struct LightingBake::Impl {
    struct Snapshot {
        explicit Snapshot(resource::Registry& registry);
        ResourceLease resources;
        std::vector<resource::ReflectionProbeData> descriptions;
        std::vector<scene_renderer::RenderReflectionProbe> probes;
        std::unordered_set<core::SceneEntityId, core::SceneEntityIdHash> probeIds;
        std::optional<rhi::GpuRetirementToken> lastUse;
        rhi::FrameResourceContext lastFrame{};
        std::uint32_t samples = 0;
        std::vector<resource::IrradianceVolumeData> irradiance;
        std::optional<scene_renderer::RenderIrradianceVolume> volume;
        bool finalIrradiance = false;
        bool finalReflections = false;
        std::string reflectionInputs;
    };
    struct ReflectionWork {
        render_runtime::LightingBakeGpuProcessor* processor = nullptr;
        std::unique_ptr<render_runtime::ReflectionBakeGpuImages> images;
        bool captured = false, exporting = false;
    };
    resource::Registry& resources;
    const resource::AssetRegistry& assets;
    gpu_runtime::Runtime& gpu;
    render_runtime::Instance& renderer;
    jobs::JobSystem& jobs;
    DocumentController* documentResources = nullptr;
    std::unique_ptr<IrradianceBakeProcessor> irradianceWork;
    std::optional<shader::Package> processingShader;
    struct Processor {
        std::uint32_t size, capacity;
        std::unique_ptr<render_runtime::LightingBakeGpuProcessor> owner;
    };
    std::vector<Processor> processors;
    std::optional<rhi::GpuRetirementToken> lastSubmitted;
    bool closeProcessorsRequested = false;
    auto Processing(std::uint32_t size, std::uint32_t capacity)
        -> Result<render_runtime::LightingBakeGpuProcessor*>;
    auto CloseProcessors() -> Result<void>;

    std::shared_ptr<Snapshot> reflectionInput;
    std::vector<resource::IrradianceVolumeData> reflectionIrradiance;
    std::size_t snapshotSequence = 0;
    LightingBakeStatus status;
    std::optional<LightingBakeRequest> request;
    std::uint64_t generation = 0, verifiedEditSequence = 0, serial = 0;
    std::string revision;
    core::AssetId sourceScene{};
    std::vector<std::pair<core::AssetId, std::string>> dependencies;
    std::shared_ptr<FrozenLightingScene> frozen;
    struct CompletedPreview {
        std::shared_ptr<Snapshot> snapshot;
        std::string irradianceInputs;
    };
    std::optional<CompletedPreview> completedPreview;
    std::unique_ptr<render_runtime::HdrCubeCapture> capture;
    std::optional<shader::Package> encoderShader;
    std::unique_ptr<render_runtime::ReflectionCubeEncoder> encoder;
    std::vector<resource::ReflectionProbeData> encoded;
    std::shared_ptr<ReflectionWork> reflectionWork;
    std::shared_ptr<Snapshot> current, uploading;
    std::vector<std::shared_ptr<Snapshot>> retired;
    std::size_t stage = 0;
    bool cancelled = false;
    bool untrackable = false;
    bool autoPreview = false, publishProbes = false, upToDateFeedback = false;
    std::optional<LightingBakeMode> queuedMode;
    bool autoPreviewPending = false;

    void Queue(LightingBakeMode mode) noexcept;
    [[nodiscard]] auto InFlight() const noexcept -> bool;
    [[nodiscard]] auto Active() const noexcept -> bool;
    std::optional<resource::LightmapResourceDesc> pendingLightmapPublication;
    bool publishLightmaps = false;
    std::optional<shader::Package> lightmapShader;
    std::optional<shader::Package> hardwareLightmapShader;
    const shader::Library* shaderLibrary = nullptr;
    RayBakeBackendPreference startupRayPreference = RayBakeBackendPreference::Auto;
    RayBakeBackend lightmapBackend = RayBakeBackend::Software;
    struct LightmapPreparation {
        explicit LightmapPreparation(RayBakeScene input);
        RayBakeScene source;
        std::atomic_bool cancelled = false;
        jobs::JobCounter job;
        std::optional<Result<PackedLightmapScene>> result;
        std::optional<Result<PackedRayBakeScene>> rayResult;
    };
    std::unique_ptr<LightmapPreparation> lightmapPreparation;
    std::optional<PackedLightmapScene> lightmapInput;
    ResourceLease rayPreparationMeshes;
    std::unique_ptr<render_runtime::RayBakeGpuScene> rayBakeGpu;
    math::double3 rayOrigin{};
    bool rayReady = false, rayBuildRecorded = false, rayBuildPending = false;
    std::unique_ptr<LightmapBakeStream> lightmapWork;
    struct PendingLightmapMount {
        std::shared_ptr<const scene::LightmapSet> set;
        std::uint64_t startedNs;
    };
    std::optional<PendingLightmapMount> pendingLightmapMount;
    scene::LightmapBakeSettings lightmapSettings;
    std::uint32_t lightmapFixedPairs = 0;
    struct ProvisionalLightmapMount {
        std::shared_ptr<const scene::LightmapSet> previous;
        const scene::LightmapSet* candidate = nullptr;
    };
    std::optional<ProvisionalLightmapMount> provisionalLightmap;
    auto ReleaseLightmapWork() -> Result<void>;
    auto ClearSessionLightmaps() -> Result<void>;

    LightingBakeInputs inputs, requestInputs;
    std::string completedIrradiance, completedReflections, irradianceIdentity;
    std::vector<resource::IrradianceVolumeData> adoptedIrradiance;
    std::vector<resource::Handle<resource::IrradianceVolumeResource>> authoredIrradiance;
    bool bakeIrradiance = false, bakeReflections = false;
    bool hadLinkedReflections = false;
    enum class Association : std::uint8_t { None, Required };
    struct EncodingPublication {};
    struct Publication {
        ProjectAssets* owner;
        std::variant<EncodingPublication, std::shared_ptr<const AssetOperationReceipt>> stage;
        Association association = Association::None;
    };
    std::optional<Publication> publication;
    auto PublishingLightmap() const noexcept -> bool;
    auto PublicationReceipt() const noexcept -> const AssetOperationReceipt*;
    bool failureReported = false, assetInputsChanged = false;
    bool lightmapAssetsChanged = false;
    bool volumeAssetsChanged = false, reflectionAssetsChanged = false;
    std::unordered_map<core::AssetId, core::ArtifactId, core::AssetIdHash> observedBakeArtifacts;
    std::optional<LightingBakeRequest> observed;
    std::uint64_t observedGeneration = 0;
    core::AssetId observedSourceScene{};
    struct ObservedInputsKey {
        std::uint64_t editSequence;
        std::uint64_t catalogRevision;
        core::AssetId fallback;
        bool drawFallbackSkybox;
        core::AssetId bakedLightmap;
        const scene::LightmapSet* mounted;
        core::ArtifactId mountedArtifact;
        decltype(scene::LightmapSet::atlas) mountedAtlas;
        auto operator==(const ObservedInputsKey&) const -> bool = default;
    };
    std::optional<ObservedInputsKey> observedInputsKey;
    bool observedGestureActive = false;
    bool hasLightmapReceivers = false;
    std::size_t validProbeCount = 0;
    std::vector<core::AssetId> associatedAssets;
    std::vector<asset_database::LightingBakeTarget> targets;
    std::unordered_set<core::SceneEntityId, core::SceneEntityIdHash> publishedProbes;
    std::unordered_set<core::SceneEntityId, core::SceneEntityIdHash> publishedVolumes;
    std::string feedback;
    LightingBakeTiming timing;
    auto LogTimingReports() -> Result<void>;
    auto TimingStage(std::string_view next) -> Result<void>;
    void BeginTiming();
    auto CompleteTiming() -> Result<void>;

    static auto IrradianceIdentity(std::span<const resource::IrradianceVolumeData> data)
        -> std::string;
    void AdoptIrradiance(std::vector<resource::IrradianceVolumeData> data);
    struct InputSnapshot {
        LightingBakeInputs physical;
        std::vector<resource::IrradianceVolumeData> irradiance;
        std::vector<resource::Handle<resource::IrradianceVolumeResource>> authored;
        std::string irradianceIdentity;
    };
    auto ReadInputs(const LightingBakeRequest& next) const -> Result<InputSnapshot>;
    void AdoptInputs(InputSnapshot input);
    auto PublishedArtifact(core::AssetId id) const noexcept -> core::ArtifactId;
    auto PublishedLightmapArtifact() const noexcept -> core::ArtifactId;
    auto RegisteredArtifact(core::AssetId id) const -> core::ArtifactId;
    // Catalog rebinding may attach this operation's artifact before its receipt is processed.
    auto AdoptingLightmap(core::ArtifactId artifact) const noexcept -> bool;
    void SelectReflectionInputs(ReflectionLightmapInput selection);
    auto AdoptMountedLightmap() -> Result<void>;
    auto Current(bool irradianceOnly = false) -> bool;
    auto CheckPublication() const -> Result<bool>;
    void AcceptPublication();
    void Stop(LightingBakePhase phase) noexcept;
    auto DiscardPreview() -> Result<void>;
    auto RegisterSnapshot(std::vector<resource::ReflectionProbeData> descriptions,
                          std::vector<resource::IrradianceVolumeData> irradiance,
                          std::uint32_t samples) -> Result<std::shared_ptr<Snapshot>>;
    auto StartReflectionCapture() -> Result<void>;
    auto ContinueAfterIrradiance() -> Result<void>;
    auto IrradianceMetadata() const -> std::vector<resource::IrradianceVolumeResourceDesc>;
    auto StartIrradianceTier() -> Result<void>;

    auto BeginFinal() -> Result<void>;

    auto PollIrradiance() -> Result<void>;

    auto ValidateAtlases(const FrozenLightingScene& scene) const -> Result<void>;
    auto Start(LightingBakeRequest next) -> Result<void>;
    auto StartFilter() -> Result<void>;
    auto PollRayScene() -> Result<void>;

    auto AppendRayBuild(frame_graph::Graph& graph) -> Result<void>;

    auto PollLightmaps() -> Result<void>;
    auto Poll() -> Result<void>;
};

} // namespace duct::editor
