#pragma once

#include "engine/rendering/render_residency/material_texture_streaming.h"

#include "engine/resource/material_texture_source.h"

#include "engine/rendering/render_core/material_color_metrics.h"
#include "engine/rendering/render_core/render_pipeline.h"
#include "engine/rendering/render_core/residency_metrics.h"

#include "engine/core/error/result.h"
#include "engine/core/identity/asset_id.h"
#include "engine/core/math/geometry.h"
#include "engine/core/math/vec3.h"
#include "engine/core/math/vec4.h"
#include "engine/rendering/gpu_runtime/gpu_runtime.h"
#include "engine/rendering/gpu_upload/mesh_upload.h"
#include "engine/rendering/render_assets/environment/irradiance_volume_layout.h"
#include "engine/rendering/render_residency/lightmap_atlas_residency.h"
#include "engine/rendering/render_residency/render_residency_state.h"
#include "engine/rendering/rhi/rhi_gpu_diagnostics.h"
#include "engine/rendering/rhi/rhi_handles.h"
#include "engine/resource/resource_handle.h"
#include "engine/resource/resource_registry.h"
#include "engine/resource/resource_types/material_resource.h"
#include "engine/resource/resource_types/texture_resource.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace duct::gpu_runtime {
class Runtime;
} // namespace duct::gpu_runtime

namespace duct::resource {
class AssetRegistry;
class EnvironmentResource;
class LightmapResource;
class ReflectionProbeResource;
class IrradianceVolumeResource;
class MaterialResource;
class MeshResource;
class TextureResource;
} // namespace duct::resource

namespace duct::rhi {
class Device;
} // namespace duct::rhi

namespace duct::render_residency {

class Manager;

enum class UploadTransactionState : std::uint8_t {
    Invalid,
    Open,
    Sealed,
    Submitted,
    Aborted,
    Failed,
};

struct FrameQueueUpload {
    rhi::BufferHandle buffer;
    rhi::TextureHandle image;
    rhi::QueuePoint priorCopy;
    rhi::ResourceState acquireState = rhi::ResourceState::Undefined;
    bool acquirePending = false;
};

class UploadTransaction {
  public:
    ~UploadTransaction();

    UploadTransaction(UploadTransaction&&) noexcept;
    auto operator=(UploadTransaction&&) noexcept -> UploadTransaction&;
    UploadTransaction(const UploadTransaction&) = delete;
    auto operator=(const UploadTransaction&) -> UploadTransaction& = delete;

    [[nodiscard]] auto GetState() const noexcept -> UploadTransactionState;
    [[nodiscard]] auto FramePlan() const noexcept -> const gpu_runtime::FrameUploadPlan&;
    [[nodiscard]] auto CopyPlan() const noexcept -> const gpu_runtime::FrameUploadPlan&;
    [[nodiscard]] auto CopyTargets() const noexcept -> std::span<const FrameQueueUpload>;
    [[nodiscard]] auto MipCopies() const noexcept -> std::span<const MaterialMipCopy>;

  private:
    friend class Manager;
    struct Impl;

    explicit UploadTransaction(std::unique_ptr<Impl> impl) noexcept;

    std::unique_ptr<Impl> impl_;
};

struct TextureHandle {
    std::uint32_t index = 0;
    std::uint32_t generation = 0;

    [[nodiscard]] bool IsValid() const noexcept { return index != 0 && generation != 0; }
    bool operator==(const TextureHandle&) const = default;
};

struct TextureSubresourceReadiness {
    bool requested = false;
    bool resident = false;
    bool failed = false;
};

struct TexturePolicy {
    resource::MaterialColorSpace colorSpace = resource::MaterialColorSpace::SRGB;
    bool packEnvironmentLut = false;
    bool operator==(const TexturePolicy&) const = default;
};

struct TextureCompressionMetadata {
    rhi::TextureCompressionProfile profile = rhi::TextureCompressionProfile::Uncompressed;
    rhi::TextureBlockLayout blockLayout{};
};

struct TextureStreamingMipRange {
    std::uint32_t residentBaseMip = 0;
    std::uint32_t residentMipCount = 0;
    std::uint32_t requestedBaseMip = 0;
    std::uint32_t requestedMipCount = 0;
    bool capacityLimited = false;
};

struct VirtualTextureHandle {
    std::uint32_t index = 0;
    std::uint32_t generation = 0;

    [[nodiscard]] auto IsValid() const noexcept -> bool { return index != 0 && generation != 0; }
    bool operator==(const VirtualTextureHandle&) const = default;
};

struct TiledTextureHandle {
    std::uint32_t index = 0;
    std::uint32_t generation = 0;

    [[nodiscard]] auto IsValid() const noexcept -> bool { return index != 0 && generation != 0; }
    bool operator==(const TiledTextureHandle&) const = default;
};

struct SparseTiledTextureBindingRecord {
    gpu_runtime::AllocationStrategy strategy = gpu_runtime::AllocationStrategy::SparseTiledBinding;
    std::uint32_t pageWidth = 0;
    std::uint32_t pageHeight = 0;
    std::uint32_t pageDepth = 1;
    std::uint32_t residentPageCount = 0;
};

struct AccelerationStructureHandle {
    std::uint32_t index = 0;
    std::uint32_t generation = 0;

    [[nodiscard]] auto IsValid() const noexcept -> bool { return index != 0 && generation != 0; }
    bool operator==(const AccelerationStructureHandle&) const = default;
};

enum class AccelerationStructureKind : std::uint8_t {
    BottomLevel,
    TopLevel,
};

enum class AccelerationStructureCompactionState : std::uint8_t {
    NotRequested,
    ReadbackPending,
    MetadataReady,
    Compacted,
    Failed,
};

struct AccelerationStructureScratch {
    rhi::GpuMemoryDomain domain = rhi::GpuMemoryDomain::AccelerationStructureScratch;
    rhi::BufferHandle buffer{};
    gpu_runtime::AllocationHandle allocation{};
    std::uint64_t sizeBytes = 0;
};

struct AccelerationStructureCompactionMetadata {
    AccelerationStructureCompactionState state = AccelerationStructureCompactionState::NotRequested;
    rhi::BufferHandle readbackBuffer{};
    gpu_runtime::ReadbackTicket readbackTicket{};
    std::uint64_t uncompactedSizeBytes = 0;
    std::uint64_t compactedSizeBytes = 0;
};

struct AccelerationStructureRecord {
    AccelerationStructureHandle handle{};
    AccelerationStructureKind kind = AccelerationStructureKind::BottomLevel;
    State state = State::Missing;
    rhi::GpuMemoryDomain memoryDomain = rhi::GpuMemoryDomain::AccelerationStructure;
    rhi::BufferHandle buffer{};
    gpu_runtime::AllocationHandle allocation{};
    AccelerationStructureScratch scratch{};
    AccelerationStructureCompactionMetadata compaction{};
    rhi::GpuVirtualAddress gpuVirtualAddress{};
    std::uint64_t residentByteSize = 0;
    std::string debugName{};
};

struct MeshRecord {
    State state = State::Missing;
    std::uint64_t lastUseFrame = 0;
    resource::Handle<resource::MeshResource> resourceHandle{};
    rhi::BufferHandle vertexBuffer{};
    rhi::BufferHandle indexBuffer{};
    std::uint32_t vertexCount = 0;
    std::uint32_t indexCount = 0;
    std::size_t residentByteSize = 0;
    std::vector<gpu_upload::SubMeshRange> subMeshes{};
    math::AABB bounds{};
    render::RayBuildMeshLease rayBuildMesh;
    core::AssetId frameAsset{};
};

struct MaterialMipObservation {
    MaterialMipDemand demand;
    std::uint64_t frame = 0;
};

struct TextureRecord {
    TextureHandle handle{};
    core::AssetId frameAsset{};
    State state = State::Missing;
    std::uint64_t lastUseFrame = 0;
    resource::Handle<resource::TextureResource> resourceHandle{};
    resource::Handle<resource::MaterialTextureSource> fileSource{};
    std::optional<resource::TextureFileLayout> sourceLayout;
    std::string explicitPolicyKey{};
    resource::MaterialColorSpace colorSpace = resource::MaterialColorSpace::SRGB;
    rhi::TextureHandle texture{};
    rhi::Format format = rhi::Format::Undefined;
    std::uint32_t width = 0;
    std::uint32_t height = 0;
    std::uint32_t mipLevels = 0;
    std::uint32_t arrayLayers = 0;
    std::size_t residentByteSize = 0;
    TextureCompressionMetadata compression{};
    TextureStreamingMipRange streamingMipRange{};
    // Borrowed from the node owned by Manager::materialMipStreams_.
    MaterialMipObservation* materialMipObservation = nullptr;
    VirtualTextureHandle virtualTexture{};
    TiledTextureHandle tiledTexture{};
    SparseTiledTextureBindingRecord sparseBinding{};
    std::vector<TextureSubresourceReadiness> mipReadiness{};
    std::vector<TextureSubresourceReadiness> layerReadiness{};
};

#if defined(_MSC_VER)
#pragma warning(push)
#pragma warning(disable : 4324) // material records carry aligned math values by design
#endif

struct MaterialRecord {
    State state = State::Missing;
    std::uint64_t lastUseFrame = 0;
    resource::Handle<resource::MaterialResource> resourceHandle{};
    TextureHandle albedoTexture{};
    TextureHandle normalTexture{};
    TextureHandle metallicRoughnessTexture{};
    TextureHandle emissiveTexture{};
    TextureHandle occlusionTexture{};
    math::float4 baseColorFactor{1.0f, 1.0f, 1.0f, 1.0f};
    math::float3 emissiveFactor{0.0f, 0.0f, 0.0f};
    float normalScale = 1.0f;
    float metallicFactor = 0.0f;
    float roughnessFactor = 0.5f;
    resource::MaterialAlphaMode alphaMode = resource::MaterialAlphaMode::Opaque;
    float alphaCutoff = 0.5f;
    bool doubleSided = false;
    std::size_t residentByteSize = 0;
    gpu_runtime::MaterialRowHandle indexedRow{};
    std::array<rhi::TextureHandle, 5> indexedImages{};
    std::array<gpu_runtime::BindlessSlotHandle, 5> indexedSamplers{};
};

#if defined(_MSC_VER)
#pragma warning(pop)
#endif

struct EnvironmentTexture {
    rhi::TextureHandle texture{};
    rhi::SamplerHandle sampler{};
    std::vector<TextureSubresourceReadiness> mipReadiness{};
    std::vector<TextureSubresourceReadiness> layerReadiness{};
};

struct ReflectionProbeRecord {
    State state = State::Missing;
    std::uint64_t lastUseFrame = 0;
    resource::Handle<resource::ReflectionProbeResource> resourceHandle{};
    EnvironmentTexture cubemap{};
    std::size_t residentByteSize = 0;
};

struct IrradianceVolumeInput {
    resource::Handle<resource::IrradianceVolumeResource> handle;
    std::reference_wrapper<const resource::IrradianceVolumeResource> volume;
};
struct IrradianceVolumeRecord {
    State state = State::Missing;
    std::uint64_t lastUseFrame = 0;
    std::vector<resource::Handle<resource::IrradianceVolumeResource>> resourceHandles;
    render_assets::IrradianceSetLayout layout;
    EnvironmentTexture irradiance{}, geometry{}, probeData{};
    std::size_t residentByteSize = 0;
};

struct EnvironmentRecord {
    State state = State::Missing;
    std::uint64_t lastUseFrame = 0;
    resource::Handle<resource::EnvironmentResource> resourceHandle{};
    bool inert = false;
    EnvironmentTexture envCubemap{};
    EnvironmentTexture irradianceCubemap{};
    EnvironmentTexture prefilterCubemap{};
    EnvironmentTexture brdfLut{};
    rhi::TextureHandle ownedBrdfLut{};
    rhi::SamplerHandle ownedBrdfLutSampler{};
    rhi::BufferHandle paramsUBO{};
    rhi::BindGroupHandle bindGroup{};
    float maxPrefilterLod = 0.0F;
    std::size_t residentByteSize = 0;
};

enum class EnvironmentPolicy : std::uint8_t {
    RequireActiveEnvironment = 0,
    AllowNoEnvironment,
};

// A residency record must be unused for at least this many frames before memory pressure may
// evict it. ApplyMemoryPressure advances the manager's frame index from the owner thread; a coarse
// application cadence (for example the 1 Hz memory sample) therefore cannot evict a record that
// was requested moments ago.
inline constexpr std::uint64_t kMinimumEvictionAgeFrames = 300;

struct EvictionOutcome {
    std::uint32_t evictionsPerformed = 0;
    std::uint64_t evictedBytes = 0;
};

enum class DestroyKind : std::uint8_t {
    Environment = 0,
    Material,
    Mesh,
    Texture,
};

class Manager {
  public:
    Manager(rhi::Device& device, gpu_runtime::Runtime& gpuRuntime,
            rhi::BindGroupLayoutHandle environmentBindGroupLayout,
            resource::MaterialTextureReader* materialTextureReader = nullptr);
    ~Manager();

    Manager(const Manager&) = delete;
    auto operator=(const Manager&) -> Manager& = delete;
    Manager(Manager&&) = delete;
    auto operator=(Manager&&) -> Manager& = delete;

    [[nodiscard]] static auto CreateEnvironmentBindGroupLayout(rhi::Device& device)
        -> Result<rhi::BindGroupLayoutHandle>;
    [[nodiscard]] auto
    BeginUploadTransaction(std::optional<std::uint64_t> frameBudget = std::nullopt,
                           bool allowOversizeRow = true, bool queueBatches = false)
        -> Result<UploadTransaction>;
    [[nodiscard]] auto SubmitUploadTransaction(UploadTransaction& transaction)
        -> Result<gpu_runtime::UploadBatchCompletion>;
    [[nodiscard]] auto AbortUploadTransaction(UploadTransaction& transaction) -> Result<void>;
    [[nodiscard]] auto MeasureUploadTransaction(const UploadTransaction& transaction) const
        -> Result<std::uint64_t>;
    [[nodiscard]] auto PrepareFrameUploadTransaction(UploadTransaction& transaction,
                                                     bool firstSceneActivation)
        -> Result<gpu_runtime::FrameUploadPreparation>;
    [[nodiscard]] auto SealFrameUploadTransaction(UploadTransaction& transaction,
                                                  gpu_runtime::FrameUploadPreparation& preparation)
        -> Result<void>;
    [[nodiscard]] auto SubmitCopyUploads(UploadTransaction& transaction, rhi::QueuePoint point)
        -> Result<void>;
    [[nodiscard]] auto SubmitFrameUploadTransaction(UploadTransaction& transaction,
                                                    rhi::GpuRetirementToken token) -> Result<void>;
    void OfferMaterialMip(const TextureRecord& record, TextureDemandClass priority, double mip,
                          double coverage);
    void ResetMaterialMipObservation() noexcept;
    [[nodiscard]] auto ApplyMemoryPressure(const gpu_runtime::LocalVramBudget& budget,
                                           std::uint64_t frameIndex) -> Result<EvictionOutcome>;
    [[nodiscard]] auto AdvanceMaterialMips(UploadTransaction& transaction,
                                           const resource::Registry& resources,
                                           const resource::AssetRegistry& assets) -> Result<void>;
    [[nodiscard]] auto PublishMaterialMips(const resource::Registry& resources,
                                           const resource::AssetRegistry& assets) -> Result<void>;

    [[nodiscard]] auto GetOrUploadMesh(resource::Handle<resource::MeshResource> handle,
                                       const resource::MeshResource& mesh,
                                       UploadTransaction* transaction = nullptr)
        -> Result<std::reference_wrapper<const MeshRecord>>;
    [[nodiscard]] auto AcquireRayBuildMesh(resource::Handle<resource::MeshResource> handle,
                                           const resource::MeshResource& mesh)
        -> Result<render::RayBuildMeshLease>;
    [[nodiscard]] auto GetOrUploadTexture(resource::Handle<resource::TextureResource> handle,
                                          const resource::TextureResource& texture,
                                          TexturePolicy policy,
                                          UploadTransaction* transaction = nullptr)
        -> Result<std::reference_wrapper<const TextureRecord>>;
    // While a replacement is incomplete, return the last complete generation, or nullptr.
    [[nodiscard]] auto
    PrepareFrameMesh(core::AssetId asset, resource::Handle<resource::MeshResource> handle,
                     const resource::MeshResource& mesh, UploadTransaction& transaction)
        -> Result<const MeshRecord*>;
    [[nodiscard]] auto PrepareFrameTexture(core::AssetId asset,
                                           resource::Handle<resource::TextureResource> handle,
                                           const resource::TextureResource& texture,
                                           TexturePolicy policy, UploadTransaction& transaction)
        -> Result<const TextureRecord*>;
    [[nodiscard]] auto PrepareFrameTexture(resource::Handle<resource::MaterialTextureSource> handle,
                                           const resource::MaterialTextureSource& source,
                                           TexturePolicy policy, UploadTransaction& transaction)
        -> Result<const TextureRecord*>;
    [[nodiscard]] auto CreateExplicitTextureEntry(const resource::TextureResource& texture,
                                                  std::string_view policyKey, TexturePolicy policy,
                                                  UploadTransaction* transaction = nullptr)
        -> Result<std::reference_wrapper<const TextureRecord>>;
    [[nodiscard]] auto
    GetOrUploadMaterial(resource::Handle<resource::MaterialResource> handle,
                        const resource::MaterialResource& material,
                        const TextureRecord& albedoTexture, const TextureRecord& normalTexture,
                        const TextureRecord& metallicRoughnessTexture,
                        const TextureRecord& emissiveTexture, const TextureRecord& occlusionTexture,
                        UploadTransaction* transaction = nullptr)
        -> Result<std::reference_wrapper<const MaterialRecord>>;
    // Updates the biased sampler bank without changing resident material rows.
    [[nodiscard]] auto SetMaterialTextureMipLodBias(float bias) -> Result<void>;
    [[nodiscard]] auto CreateExplicitMaterialEntry(
        std::string_view policyKey, const resource::MaterialResource& material,
        const TextureRecord& albedoTexture, const TextureRecord& normalTexture,
        const TextureRecord& metallicRoughnessTexture, const TextureRecord& emissiveTexture,
        const TextureRecord& occlusionTexture, UploadTransaction* transaction = nullptr)
        -> Result<std::reference_wrapper<const MaterialRecord>>;
    [[nodiscard]] auto
    GetOrUploadEnvironment(resource::Handle<resource::EnvironmentResource> handle,
                           const resource::EnvironmentResource& environment,
                           const TextureRecord& brdfLut, UploadTransaction* transaction = nullptr)
        -> Result<std::reference_wrapper<const EnvironmentRecord>>;
    [[nodiscard]] auto
    GetOrUploadReflectionProbe(resource::Handle<resource::ReflectionProbeResource> handle,
                               const resource::ReflectionProbeResource& probe,
                               UploadTransaction* transaction = nullptr)
        -> Result<std::reference_wrapper<const ReflectionProbeRecord>>;
    [[nodiscard]] auto
    GetOrUploadIrradianceVolume(resource::Handle<resource::IrradianceVolumeResource> handle,
                                const resource::IrradianceVolumeResource& volume,
                                UploadTransaction* transaction = nullptr)
        -> Result<std::reference_wrapper<const IrradianceVolumeRecord>>;
    [[nodiscard]] auto GetOrUploadIrradianceVolumes(std::span<const IrradianceVolumeInput> volumes,
                                                    UploadTransaction* transaction = nullptr)
        -> Result<std::reference_wrapper<const IrradianceVolumeRecord>>;
    [[nodiscard]] auto GetLightmapFallback(UploadTransaction* transaction = nullptr)
        -> Result<std::reference_wrapper<const LightmapAtlasRecord>>;
    using LightmapHandle = resource::Handle<resource::LightmapResource>;
    // Returns a bindable record only when the atlas is resident or will be complete
    // upon submission of the supplied transaction.
    [[nodiscard]] auto
    AdvanceLightmapUpload(LightmapHandle handle, const resource::LightmapResource& lightmap,
                          UploadTransaction* transaction = nullptr,
                          std::uint64_t budgetBytes = kLightmapUploadFrameBudgetBytes,
                          std::optional<bool> frameAllowsOversizeRow = std::nullopt)
        -> Result<const LightmapAtlasRecord*>;
    [[nodiscard]] auto GetLightmap(LightmapHandle handle) const -> const LightmapAtlasRecord*;
    [[nodiscard]] auto HasSubmittedUploadImage(rhi::TextureHandle texture) const noexcept -> bool;
    [[nodiscard]] auto RequiresUploadBufferRestore(rhi::BufferHandle buffer) const noexcept -> bool;
    [[nodiscard]] auto GetIrradianceFallbackTexture(bool distance,
                                                    UploadTransaction* transaction = nullptr)
        -> Result<std::reference_wrapper<const TextureRecord>>;
    [[nodiscard]] auto GetInertEnvironment(EnvironmentPolicy policy,
                                           UploadTransaction* transaction = nullptr)
        -> Result<std::reference_wrapper<const EnvironmentRecord>>;

    [[nodiscard]] auto GetMesh(resource::Handle<resource::MeshResource> handle) const
        -> const MeshRecord*;
    [[nodiscard]] auto GetTexture(resource::Handle<resource::TextureResource> handle,
                                  TexturePolicy policy) const -> const TextureRecord*;

    void InvalidateForDeviceLost() noexcept;
    void Shutdown() noexcept;

    [[nodiscard]] auto Metrics() const noexcept -> const render::ResidencyMetrics&;
    [[nodiscard]] auto MaterialBindings() const noexcept -> render::MaterialBindingCounts;
    // Owner-thread, frame-boundary release of records whose CPU resources were unloaded.
    // A currently drawn version with a loaded replacement is kept until the switch.
    [[nodiscard]] auto ReleaseUnloadedResources(const resource::Registry& resources,
                                                const resource::AssetRegistry* assets = nullptr)
        -> std::uint32_t;
    // Owner-thread, frame-boundary eviction pass. Advances the manager's frame index, then evicts
    // at most one (Warning) or four (Critical/OutOfBudget) eligible records; Normal is a no-op
    // (hysteresis). Records requested this frame, records younger than kMinimumEvictionAgeFrames,
    // explicit/fallback textures, the inert environment, shared BRDF LUTs, and textures still
    // referenced by a live material are kept. Cache entries retire at the submitted graphics
    // frontier, without waiting or asking the device for another token.
    [[nodiscard]] auto ApplyMemoryPressure(const rhi::GpuMemoryBudgetSnapshot& snapshot,
                                           std::uint64_t frameIndex) -> Result<EvictionOutcome>;
    [[nodiscard]] auto ApplyMemoryPressure(rhi::GpuMemoryPressureLevel pressure,
                                           std::uint64_t frameIndex) -> Result<EvictionOutcome>;
    [[nodiscard]] auto LastShutdownDestroyOrder() const noexcept -> const std::vector<DestroyKind>&;

  private:
    using MeshKey = resource::Handle<resource::MeshResource>;
    using EnvironmentKey = resource::Handle<resource::EnvironmentResource>;

    struct TextureKey {
        resource::Handle<resource::TextureResource> resource{};
        TexturePolicy policy{};
        resource::Handle<resource::MaterialTextureSource> fileSource{};
        bool operator==(const TextureKey&) const = default;
    };

    struct MeshKeyHash {
        std::size_t operator()(const MeshKey& key) const noexcept {
            return typename MeshKey::Hash{}(key);
        }
    };

    struct TextureKeyHash {
        std::size_t operator()(const TextureKey& key) const noexcept;
    };

    struct EnvironmentKeyHash {
        std::size_t operator()(const EnvironmentKey& key) const noexcept {
            return typename EnvironmentKey::Hash{}(key);
        }
    };

    struct MaterialKey {
        resource::Handle<resource::MaterialResource> material{};
        TextureHandle albedoTexture{};
        TextureHandle normalTexture{};
        TextureHandle metallicRoughnessTexture{};
        TextureHandle emissiveTexture{};
        TextureHandle occlusionTexture{};
        bool operator==(const MaterialKey&) const = default;
    };

    struct MaterialKeyHash {
        std::size_t operator()(const MaterialKey& key) const noexcept;
    };

    struct IndexedSampler {
        rhi::SamplerDesc baseDesc{};
        rhi::SamplerHandle base{}, biased{};
        gpu_runtime::BindlessSlotHandle slot{};
        std::uint32_t references = 0;
    };
    [[nodiscard]] auto
    CreateIndexedMaterialRecord(const resource::MaterialResource& material,
                                const std::array<const TextureRecord*, 5>& textures)
        -> Result<MaterialRecord>;
    [[nodiscard]] auto AcquireIndexedSampler(rhi::SamplerDesc baseDesc)
        -> Result<gpu_runtime::BindlessSlotHandle>;
    [[nodiscard]] auto RefreshIndexedSamplerBias(float bias) -> Result<void>;
    void ReleaseIndexedTexture(TextureHandle handle) noexcept;
    [[nodiscard]] auto UpdateIndexedTexture(TextureHandle handle, rhi::TextureHandle physical)
        -> Result<void>;

    [[nodiscard]] auto CreateTextureRecord(resource::Handle<resource::TextureResource> handle,
                                           const resource::TextureResource& texture,
                                           std::string_view debugName, TexturePolicy policy,
                                           gpu_runtime::UploadBatch* batch)
        -> Result<TextureRecord>;
    [[nodiscard]] auto AllocateTextureRecord(resource::Handle<resource::TextureResource> handle,
                                             const resource::TextureResource& texture,
                                             std::string_view debugName, TexturePolicy policy,
                                             State state) -> Result<TextureRecord>;
    [[nodiscard]] auto AllocateTextureImage(resource::TextureFormat sourceFormat,
                                            std::uint32_t width, std::uint32_t height,
                                            std::uint32_t mipLevels, std::size_t bytes,
                                            bool transferSrc, std::string_view debugName,
                                            TexturePolicy policy, State state)
        -> Result<TextureRecord>;
    [[nodiscard]] auto CreateMeshRecord(MeshKey handle, const resource::MeshResource& mesh,
                                        gpu_runtime::UploadBatch* batch) -> Result<MeshRecord>;
    struct PendingFrameUpload {
        gpu_runtime::UploadBatchCursor cursor;
        const void* transaction = nullptr;
        bool completesInFrame = false;
        bool hasSubmittedImageData = false;
        rhi::TextureHandle image;
        rhi::BufferHandle vertexBuffer;
        rhi::BufferHandle indexBuffer;
        resource::MaterialTextureReader::FileId file = 0;
        std::uint32_t nextMip = 0;
        std::uint32_t nextRow = 0;
        std::uint32_t bandRows = 0;
        rhi::QueuePoint lastCopy;
        bool acquirePending = false;
    };
    void ClosePendingTextureRead(PendingFrameUpload& upload) noexcept;
    struct MaterialMipCandidate {
        rhi::TextureHandle image;
        rhi::GpuRetirementToken submitted;
        gpu_runtime::UploadBatchCursor hostCursor;
        resource::MaterialTextureReader::FileId file = 0;
        std::uint64_t allocationBytes = 0;
        std::uint32_t target = 0;
        std::uint32_t wantedTarget = 0;
        std::uint32_t hostMip = 0, hostRow = 0, bandRows = 0;
        std::uint32_t copyMip = 0, copyRow = 0;
        bool ready = false;
        bool recording = false;
        rhi::QueuePoint lastCopy;
        bool acquirePending = false;
        bool graphicsOwned = false;
    };
    struct MaterialMipStream {
        rhi::TextureHandle tail;
        std::size_t tailBytes = 0;
        std::uint32_t tailBase = 0;
        std::uint32_t pressureFloorBase = 0;
        std::uint64_t activeAllocationBytes = 0;
        MaterialMipHistory history;
        MaterialMipObservation observation;
        std::uint64_t waitingSince = 0;
        std::uint64_t lastWorkFrame = 0;
        std::optional<MaterialMipCandidate> candidate;
        std::optional<std::uint32_t> failedTarget;
        std::uint64_t deniedAllocationRevision = 0;
        bool returnToTail = false;
        bool pressureReturn = false;
    };
    struct RetiringMipImage {
        rhi::TextureHandle handle;
        std::uint64_t bytes;
        bool candidate = false;
        bool relievesPressure = false;
    };
    std::unordered_map<TextureRecord*, MaterialMipStream> materialMipStreams_;
    std::vector<RetiringMipImage> retiringMipImages_;
    gpu_runtime::LocalVramBudget streamingBudget_;
    std::uint8_t normalBudgetRevisions_ = 0;
    std::uint64_t confirmedReliefBytes_ = 0;
    void CollectMaterialMipReleases();
    void CacheMaterialStreamingUsage() noexcept;
    [[nodiscard]] auto PublishMaterialMip(TextureRecord& record, MaterialMipStream& stream,
                                          bool useTail) -> Result<void>;
    [[nodiscard]] auto AdvanceMipCandidate(TextureRecord& record, MaterialMipStream& stream,
                                           UploadTransaction& transaction,
                                           const resource::MaterialTextureSource& source)
        -> Result<void>;
    [[nodiscard]] auto CancelMipCandidate(TextureRecord& record, MaterialMipStream& stream)
        -> Result<void>;
    void DestroyMaterialMipStream(TextureRecord& record) noexcept;
    template <typename PendingMap, typename Key>
    [[nodiscard]] auto AppendPendingFrameUpload(UploadTransaction& transaction, PendingMap& jobs,
                                                Key key,
                                                std::span<const gpu_runtime::UploadSource> source,
                                                auto complete) -> Result<bool>;
    [[nodiscard]] auto CreateEnvironmentRecord(const resource::EnvironmentResource& environment,
                                               const TextureRecord& brdfLut, EnvironmentKey handle,
                                               UploadTransaction* transaction)
        -> Result<EnvironmentRecord>;
    [[nodiscard]] auto CreateInertEnvironmentRecord(UploadTransaction* transaction)
        -> Result<EnvironmentRecord>;

    template <typename Map, typename Key>
    void
    RegisterTransactionEntryActions(UploadTransaction& transaction, Map& map, Key key,
                                    void (Manager::*destroy)(typename Map::mapped_type&) noexcept);

    void DestroyMeshRecord(MeshRecord& record) noexcept;
    void DestroyTextureRecord(TextureRecord& record) noexcept;
    void DestroyMaterialRecord(MaterialRecord& record) noexcept;
    void DestroyEnvironmentRecord(EnvironmentRecord& record) noexcept;
    void DestroyReflectionProbeRecord(ReflectionProbeRecord& record) noexcept;
    void DestroyIrradianceVolumeRecord(IrradianceVolumeRecord& record) noexcept;
    auto RetireMeshRecord(const MeshRecord& record, rhi::GpuRetirementToken token) -> Result<void>;
    auto RetireTextureRecord(const TextureRecord& record, rhi::GpuRetirementToken token)
        -> Result<void>;
    auto RetireMaterialRecord(const MaterialRecord& record, rhi::GpuRetirementToken token)
        -> Result<void>;
    auto RetireEnvironmentRecord(const EnvironmentRecord& record, rhi::GpuRetirementToken token)
        -> Result<void>;
    auto RetireReflectionProbeRecord(const ReflectionProbeRecord& record,
                                     rhi::GpuRetirementToken token) -> Result<void>;
    auto RetireIrradianceVolumeRecord(const IrradianceVolumeRecord& record,
                                      rhi::GpuRetirementToken token) -> Result<void>;
    void RecomputeMetrics() noexcept;
    [[nodiscard]] auto NextTextureHandle() noexcept -> TextureHandle;
    [[nodiscard]] auto DeviceAvailable() const noexcept -> bool;
    void AbandonGenerationIfDeviceLost() noexcept;
    [[nodiscard]] auto ValidateUploadTransaction(const UploadTransaction* transaction) const
        -> Result<void>;

    rhi::Device* device_ = nullptr;
    gpu_runtime::Runtime* gpuRuntime_ = nullptr;
    resource::MaterialTextureReader* materialTextureReader_ = nullptr;
    rhi::BindGroupLayoutHandle environmentBindGroupLayout_{};
    std::uint32_t nextTextureHandleIndex_ = 1;
    std::uint64_t frameIndex_ = 0;
    float materialMipLodBias_ = 0.F;
    std::uint64_t observedUnloadedCount_ = 0;
    bool deferredUnloadedCleanup_ = false;
    bool deviceLost_ = false;
    bool shutdown_ = false;
    const void* activeUploadTransactionIdentity_ = nullptr;

    std::unordered_map<MeshKey, MeshRecord, MeshKeyHash> meshes_;
    std::unordered_map<MeshKey, PendingFrameUpload, MeshKeyHash> pendingMeshes_;
    std::unordered_map<core::AssetId, MeshKey, core::AssetIdHash> frameMeshes_;
    std::unordered_map<LightmapHandle, LightmapAtlasRecord, LightmapHandle::Hash> lightmaps_;
    std::optional<LightmapAtlasRecord> lightmapFallback_;
    void AbandonLightmapsForDeviceLost() noexcept;
    void DestroyLightmapRecord(LightmapAtlasRecord& record) noexcept;
    std::unordered_map<TextureKey, TextureRecord, TextureKeyHash> textures_;
    std::unordered_map<TextureKey, PendingFrameUpload, TextureKeyHash> pendingTextures_;
    std::array<std::unordered_map<core::AssetId, TextureKey, core::AssetIdHash>, 2> frameTextures_;
    std::unordered_map<std::string, TextureRecord> explicitTextures_;
    std::unordered_map<MaterialKey, MaterialRecord, MaterialKeyHash> materials_;
    std::unordered_map<std::uint64_t, gpu_runtime::BindlessSlotHandle> indexedTextures_;
    std::vector<IndexedSampler> indexedSamplers_;
    std::unordered_map<std::string, MaterialRecord> explicitMaterials_;
    std::unordered_map<EnvironmentKey, EnvironmentRecord, EnvironmentKeyHash> environments_;
    std::unordered_map<resource::Handle<resource::ReflectionProbeResource>, ReflectionProbeRecord,
                       resource::Handle<resource::ReflectionProbeResource>::Hash>
        reflectionProbes_;
    struct IrradianceKey {
        std::vector<resource::Handle<resource::IrradianceVolumeResource>> sources;
        bool operator==(const IrradianceKey&) const = default;
        struct Hash {
            auto operator()(const IrradianceKey& key) const noexcept -> std::size_t {
                std::size_t result = 0;
                for (const auto handle : key.sources)
                    result ^= resource::Handle<resource::IrradianceVolumeResource>::Hash{}(handle) +
                              0x9e3779b9U + (result << 6) + (result >> 2);
                return result;
            }
        };
    };
    std::unordered_map<IrradianceKey, IrradianceVolumeRecord, IrradianceKey::Hash>
        irradianceVolumes_;
    bool inertEnvironmentCreated_ = false;
    EnvironmentRecord inertEnvironment_{};
    render::ResidencyMetrics metrics_{};
    std::vector<DestroyKind> lastShutdownDestroyOrder_{};
};

} // namespace duct::render_residency
