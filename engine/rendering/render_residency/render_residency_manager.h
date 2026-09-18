#pragma once

#include "engine/core/error/result.h"
#include "engine/core/math/geometry.h"
#include "engine/core/math/vec3.h"
#include "engine/core/math/vec4.h"
#include "engine/rendering/gpu_runtime/gpu_runtime.h"
#include "engine/rendering/gpu_upload/mesh_upload.h"
#include "engine/rendering/render_residency/render_residency_state.h"
#include "engine/rendering/rhi/rhi_gpu_diagnostics.h"
#include "engine/rendering/rhi/rhi_handles.h"
#include "engine/resource/resource_handle.h"
#include "engine/resource/resource_types/material_resource.h"
#include "engine/resource/resource_types/texture_resource.h"

#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace duct::gpu_runtime {
class Runtime;
} // namespace duct::gpu_runtime

namespace duct::resource {
class EnvironmentResource;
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
    Submitted,
    Aborted,
    Failed,
};

class UploadTransaction {
  public:
    ~UploadTransaction();

    UploadTransaction(UploadTransaction&&) noexcept;
    auto operator=(UploadTransaction&&) noexcept -> UploadTransaction&;
    UploadTransaction(const UploadTransaction&) = delete;
    auto operator=(const UploadTransaction&) -> UploadTransaction& = delete;

    [[nodiscard]] auto GetState() const noexcept -> UploadTransactionState;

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
    resource::MaterialTextureSlot slot = resource::MaterialTextureSlot::BaseColor;
    resource::MaterialColorSpace colorSpace = resource::MaterialColorSpace::SRGB;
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
};

struct TextureRecord {
    TextureHandle handle{};
    State state = State::Missing;
    std::uint64_t lastUseFrame = 0;
    resource::Handle<resource::TextureResource> resourceHandle{};
    std::string explicitPolicyKey{};
    resource::MaterialTextureSlot slot = resource::MaterialTextureSlot::BaseColor;
    resource::MaterialColorSpace colorSpace = resource::MaterialColorSpace::SRGB;
    rhi::TextureHandle texture{};
    rhi::SamplerHandle sampler{};
    std::uint32_t width = 0;
    std::uint32_t height = 0;
    std::uint32_t mipLevels = 0;
    std::uint32_t arrayLayers = 0;
    std::size_t residentByteSize = 0;
    TextureCompressionMetadata compression{};
    TextureStreamingMipRange streamingMipRange{};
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
    rhi::BufferHandle materialUBO{};
    rhi::BindGroupHandle bindGroup{};
    math::float4 baseColorFactor{1.0f, 1.0f, 1.0f, 1.0f};
    math::float3 emissiveFactor{0.0f, 0.0f, 0.0f};
    float normalScale = 1.0f;
    float metallicFactor = 0.0f;
    float roughnessFactor = 0.5f;
    resource::MaterialAlphaMode alphaMode = resource::MaterialAlphaMode::Opaque;
    float alphaCutoff = 0.5f;
    std::size_t residentByteSize = 0;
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

struct Metrics {
    std::uint32_t residentMeshCount = 0;
    std::uint32_t residentTextureCount = 0;
    std::uint32_t residentMaterialCount = 0;
    std::uint32_t residentEnvironmentCount = 0;
    std::uint64_t residentMeshBytes = 0;
    std::uint64_t residentTextureBytes = 0;
    std::uint64_t residentMaterialBytes = 0;
    std::uint64_t residentEnvironmentBytes = 0;
    std::uint64_t residentBytes = 0;
    std::uint64_t uploadBytes = 0;
    std::uint32_t failedRequests = 0;
    std::uint32_t evictionRequests = 0;
    std::uint64_t evictionsPerformed = 0;
    std::uint64_t evictedBytes = 0;
    std::uint32_t deviceLostInvalidationCount = 0;
    // Highest frame index applied through ApplyMemoryPressure. Normal ticks advance it without
    // evicting, so it is the last-use clock a later pressure pass judges against.
    std::uint64_t appliedFrameIndex = 0;
};

struct EvictionCandidate {
    std::string owner{};
    std::string handleKind{};
    std::string debugName{};
    std::uint64_t residentBytes = 0;
    State state = State::Missing;
};

struct PressureSignal {
    rhi::GpuMemoryPressureLevel pressureLevel = rhi::GpuMemoryPressureLevel::Normal;
    std::uint64_t budgetSampleSerial = 0;
    bool evictionRequested = false;
    std::vector<EvictionCandidate> candidates{};
    std::vector<rhi::GpuPressureDiagnostic> diagnostics{};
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
            rhi::BindGroupLayoutHandle materialBindGroupLayout,
            rhi::BindGroupLayoutHandle environmentBindGroupLayout);
    ~Manager();

    Manager(const Manager&) = delete;
    auto operator=(const Manager&) -> Manager& = delete;
    Manager(Manager&&) = delete;
    auto operator=(Manager&&) -> Manager& = delete;

    [[nodiscard]] static auto CreateEnvironmentBindGroupLayout(rhi::Device& device)
        -> Result<rhi::BindGroupLayoutHandle>;
    [[nodiscard]] auto BeginUploadTransaction() -> Result<UploadTransaction>;
    [[nodiscard]] auto SubmitUploadTransaction(UploadTransaction& transaction)
        -> Result<gpu_runtime::UploadBatchCompletion>;
    [[nodiscard]] auto AbortUploadTransaction(UploadTransaction& transaction) -> Result<void>;

    [[nodiscard]] auto GetOrUploadMesh(resource::Handle<resource::MeshResource> handle,
                                       const resource::MeshResource& mesh,
                                       UploadTransaction* transaction = nullptr)
        -> Result<std::reference_wrapper<const MeshRecord>>;
    [[nodiscard]] auto GetOrUploadTexture(resource::Handle<resource::TextureResource> handle,
                                          const resource::TextureResource& texture,
                                          TexturePolicy policy,
                                          UploadTransaction* transaction = nullptr)
        -> Result<std::reference_wrapper<const TextureRecord>>;
    [[nodiscard]] auto CreateExplicitTextureEntry(const resource::TextureResource& texture,
                                                  std::string_view policyKey,
                                                  resource::MaterialTextureSlot slot,
                                                  UploadTransaction* transaction = nullptr)
        -> Result<std::reference_wrapper<const TextureRecord>>;
    [[nodiscard]] auto GetOrUploadMaterial(resource::Handle<resource::MaterialResource> handle,
                                           const resource::MaterialResource& material,
                                           const TextureRecord& albedoTexture,
                                           const TextureRecord& normalTexture,
                                           const TextureRecord& metallicRoughnessTexture,
                                           const TextureRecord& emissiveTexture,
                                           UploadTransaction* transaction = nullptr)
        -> Result<std::reference_wrapper<const MaterialRecord>>;
    [[nodiscard]] auto CreateExplicitMaterialEntry(std::string_view policyKey,
                                                   const resource::MaterialResource& material,
                                                   const TextureRecord& albedoTexture,
                                                   const TextureRecord& normalTexture,
                                                   const TextureRecord& metallicRoughnessTexture,
                                                   const TextureRecord& emissiveTexture,
                                                   UploadTransaction* transaction = nullptr)
        -> Result<std::reference_wrapper<const MaterialRecord>>;
    [[nodiscard]] auto
    GetOrUploadEnvironment(resource::Handle<resource::EnvironmentResource> handle,
                           const resource::EnvironmentResource& environment,
                           const TextureRecord& brdfLut, UploadTransaction* transaction = nullptr)
        -> Result<std::reference_wrapper<const EnvironmentRecord>>;
    [[nodiscard]] auto GetInertEnvironment(EnvironmentPolicy policy,
                                           UploadTransaction* transaction = nullptr)
        -> Result<std::reference_wrapper<const EnvironmentRecord>>;

    [[nodiscard]] auto GetMesh(resource::Handle<resource::MeshResource> handle) const
        -> const MeshRecord*;
    [[nodiscard]] auto GetTexture(resource::Handle<resource::TextureResource> handle,
                                  TexturePolicy policy) const -> const TextureRecord*;

    void InvalidateForDeviceLost() noexcept;
    void Shutdown() noexcept;

    [[nodiscard]] auto Metrics() const noexcept -> const ::duct::render_residency::Metrics&;
    [[nodiscard]] auto CapturePressureSignal(const rhi::GpuMemoryBudgetSnapshot& budget)
        -> PressureSignal;
    // Owner-thread, frame-boundary eviction pass. Advances the manager's frame index, then evicts
    // at most one (Warning) or four (Critical/OutOfBudget) eligible records; Normal is a no-op
    // (hysteresis). Records requested this frame, records younger than kMinimumEvictionAgeFrames,
    // explicit/fallback textures, the inert environment, shared BRDF LUTs, and textures still
    // referenced by a live material are kept. Destruction uses the existing completed-token
    // retirement path; a device-lost tick skips eviction entirely (M2c abandon contract).
    [[nodiscard]] auto ApplyMemoryPressure(const rhi::GpuMemoryBudgetSnapshot& snapshot,
                                           std::uint64_t frameIndex) -> EvictionOutcome;
    [[nodiscard]] auto LastShutdownDestroyOrder() const noexcept -> const std::vector<DestroyKind>&;

  private:
    using MeshKey = resource::Handle<resource::MeshResource>;
    using EnvironmentKey = resource::Handle<resource::EnvironmentResource>;

    struct TextureKey {
        resource::Handle<resource::TextureResource> resource{};
        TexturePolicy policy{};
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
        bool operator==(const MaterialKey&) const = default;
    };

    struct MaterialKeyHash {
        std::size_t operator()(const MaterialKey& key) const noexcept;
    };

    [[nodiscard]] auto CreateTextureRecord(resource::Handle<resource::TextureResource> handle,
                                           const resource::TextureResource& texture,
                                           std::string_view debugName, TexturePolicy policy,
                                           UploadTransaction* transaction) -> Result<TextureRecord>;
    [[nodiscard]] auto CreateMaterialRecord(const resource::MaterialResource& material,
                                            const TextureRecord& albedoTexture,
                                            const TextureRecord& normalTexture,
                                            const TextureRecord& metallicRoughnessTexture,
                                            const TextureRecord& emissiveTexture)
        -> Result<MaterialRecord>;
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
    void RecomputeMetrics() noexcept;
    [[nodiscard]] auto NextTextureHandle() noexcept -> TextureHandle;
    [[nodiscard]] auto DeviceAvailable() const noexcept -> bool;
    void AbandonGenerationIfDeviceLost() noexcept;
    [[nodiscard]] auto ValidateUploadTransaction(const UploadTransaction* transaction) const
        -> Result<void>;

    rhi::Device* device_ = nullptr;
    gpu_runtime::Runtime* gpuRuntime_ = nullptr;
    rhi::BindGroupLayoutHandle materialBindGroupLayout_{};
    rhi::BindGroupLayoutHandle environmentBindGroupLayout_{};
    std::uint32_t nextTextureHandleIndex_ = 1;
    std::uint64_t frameIndex_ = 0;
    bool deviceLost_ = false;
    bool shutdown_ = false;
    const void* activeUploadTransactionIdentity_ = nullptr;

    std::unordered_map<MeshKey, MeshRecord, MeshKeyHash> meshes_;
    std::unordered_map<TextureKey, TextureRecord, TextureKeyHash> textures_;
    std::unordered_map<std::string, TextureRecord> explicitTextures_;
    std::unordered_map<MaterialKey, MaterialRecord, MaterialKeyHash> materials_;
    std::unordered_map<std::string, MaterialRecord> explicitMaterials_;
    std::unordered_map<EnvironmentKey, EnvironmentRecord, EnvironmentKeyHash> environments_;
    bool inertEnvironmentCreated_ = false;
    EnvironmentRecord inertEnvironment_{};
    ::duct::render_residency::Metrics metrics_{};
    std::vector<DestroyKind> lastShutdownDestroyOrder_{};
};

} // namespace duct::render_residency
