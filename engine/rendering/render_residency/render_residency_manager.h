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
class GpuRuntime;
} // namespace duct::gpu_runtime

namespace duct::resource {
class EnvironmentResource;
class MaterialResource;
class MeshResource;
class TextureResource;
} // namespace duct::resource

namespace duct::rhi {
class RHIDevice;
} // namespace duct::rhi

namespace duct::render_residency {

class RenderResidencyManager;

enum class RenderResidencyUploadTransactionState : std::uint8_t {
    Invalid,
    Open,
    Submitted,
    Aborted,
    Failed,
};

class RenderResidencyUploadTransaction {
  public:
    ~RenderResidencyUploadTransaction();

    RenderResidencyUploadTransaction(RenderResidencyUploadTransaction&&) noexcept;
    auto operator=(RenderResidencyUploadTransaction&&) noexcept
        -> RenderResidencyUploadTransaction&;
    RenderResidencyUploadTransaction(const RenderResidencyUploadTransaction&) = delete;
    auto operator=(const RenderResidencyUploadTransaction&)
        -> RenderResidencyUploadTransaction& = delete;

    [[nodiscard]] auto GetState() const noexcept -> RenderResidencyUploadTransactionState;

  private:
    friend class RenderResidencyManager;
    struct Impl;

    explicit RenderResidencyUploadTransaction(std::unique_ptr<Impl> impl) noexcept;

    std::unique_ptr<Impl> impl_;
};

struct TextureResidencyHandle {
    std::uint32_t index = 0;
    std::uint32_t generation = 0;

    [[nodiscard]] bool IsValid() const noexcept { return index != 0 && generation != 0; }
    bool operator==(const TextureResidencyHandle&) const = default;
};

struct TextureSubresourceReadiness {
    bool requested = false;
    bool resident = false;
    bool failed = false;
};

struct TextureResidencyPolicy {
    resource::MaterialTextureSlot slot = resource::MaterialTextureSlot::BaseColor;
    resource::MaterialColorSpace colorSpace = resource::MaterialColorSpace::SRGB;
    bool operator==(const TextureResidencyPolicy&) const = default;
};

struct TextureCompressionResidencyMetadata {
    rhi::TextureCompressionProfile profile = rhi::TextureCompressionProfile::Uncompressed;
    rhi::TextureBlockLayout blockLayout{};
};

struct TextureStreamingMipRange {
    std::uint32_t residentBaseMip = 0;
    std::uint32_t residentMipCount = 0;
    std::uint32_t requestedBaseMip = 0;
    std::uint32_t requestedMipCount = 0;
};

struct VirtualTextureResidencyHandle {
    std::uint32_t index = 0;
    std::uint32_t generation = 0;

    [[nodiscard]] auto IsValid() const noexcept -> bool { return index != 0 && generation != 0; }
    bool operator==(const VirtualTextureResidencyHandle&) const = default;
};

struct TiledTextureResidencyHandle {
    std::uint32_t index = 0;
    std::uint32_t generation = 0;

    [[nodiscard]] auto IsValid() const noexcept -> bool { return index != 0 && generation != 0; }
    bool operator==(const TiledTextureResidencyHandle&) const = default;
};

struct SparseTiledTextureBindingRecord {
    gpu_runtime::GpuAllocationStrategy strategy =
        gpu_runtime::GpuAllocationStrategy::SparseTiledBinding;
    std::uint32_t pageWidth = 0;
    std::uint32_t pageHeight = 0;
    std::uint32_t pageDepth = 1;
    std::uint32_t residentPageCount = 0;
};

struct AccelerationStructureResidencyHandle {
    std::uint32_t index = 0;
    std::uint32_t generation = 0;

    [[nodiscard]] auto IsValid() const noexcept -> bool { return index != 0 && generation != 0; }
    bool operator==(const AccelerationStructureResidencyHandle&) const = default;
};

enum class AccelerationStructureResidencyKind : std::uint8_t {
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

struct AccelerationStructureScratchResidency {
    rhi::GpuMemoryDomain domain = rhi::GpuMemoryDomain::AccelerationStructureScratch;
    rhi::BufferHandle buffer{};
    gpu_runtime::GpuAllocationHandle allocation{};
    std::uint64_t sizeBytes = 0;
};

struct AccelerationStructureCompactionMetadata {
    AccelerationStructureCompactionState state = AccelerationStructureCompactionState::NotRequested;
    rhi::BufferHandle readbackBuffer{};
    gpu_runtime::GpuReadbackTicket readbackTicket{};
    std::uint64_t uncompactedSizeBytes = 0;
    std::uint64_t compactedSizeBytes = 0;
};

struct AccelerationStructureResidencyRecord {
    AccelerationStructureResidencyHandle handle{};
    AccelerationStructureResidencyKind kind = AccelerationStructureResidencyKind::BottomLevel;
    RenderResidencyState state = RenderResidencyState::Missing;
    rhi::GpuMemoryDomain memoryDomain = rhi::GpuMemoryDomain::AccelerationStructure;
    rhi::BufferHandle buffer{};
    gpu_runtime::GpuAllocationHandle allocation{};
    AccelerationStructureScratchResidency scratch{};
    AccelerationStructureCompactionMetadata compaction{};
    rhi::GpuVirtualAddress gpuVirtualAddress{};
    std::uint64_t residentByteSize = 0;
    std::string debugName{};
};

struct MeshResidencyRecord {
    RenderResidencyState state = RenderResidencyState::Missing;
    resource::ResourceHandle<resource::MeshResource> resourceHandle{};
    rhi::BufferHandle vertexBuffer{};
    rhi::BufferHandle indexBuffer{};
    std::uint32_t vertexCount = 0;
    std::uint32_t indexCount = 0;
    std::size_t residentByteSize = 0;
    std::vector<gpu_upload::GpuSubMeshRange> subMeshes{};
    math::AABB bounds{};
};

struct TextureResidencyRecord {
    TextureResidencyHandle handle{};
    RenderResidencyState state = RenderResidencyState::Missing;
    resource::ResourceHandle<resource::TextureResource> resourceHandle{};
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
    TextureCompressionResidencyMetadata compression{};
    TextureStreamingMipRange streamingMipRange{};
    VirtualTextureResidencyHandle virtualTexture{};
    TiledTextureResidencyHandle tiledTexture{};
    SparseTiledTextureBindingRecord sparseBinding{};
    std::vector<TextureSubresourceReadiness> mipReadiness{};
    std::vector<TextureSubresourceReadiness> layerReadiness{};
};

#if defined(_MSC_VER)
#pragma warning(push)
#pragma warning(disable : 4324) // material records carry aligned math values by design
#endif

struct MaterialResidencyRecord {
    RenderResidencyState state = RenderResidencyState::Missing;
    resource::ResourceHandle<resource::MaterialResource> resourceHandle{};
    TextureResidencyHandle albedoTexture{};
    TextureResidencyHandle normalTexture{};
    TextureResidencyHandle metallicRoughnessTexture{};
    TextureResidencyHandle emissiveTexture{};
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

struct EnvironmentTextureResidency {
    rhi::TextureHandle texture{};
    rhi::SamplerHandle sampler{};
    std::vector<TextureSubresourceReadiness> mipReadiness{};
    std::vector<TextureSubresourceReadiness> layerReadiness{};
};

struct EnvironmentResidencyRecord {
    RenderResidencyState state = RenderResidencyState::Missing;
    resource::ResourceHandle<resource::EnvironmentResource> resourceHandle{};
    bool inert = false;
    EnvironmentTextureResidency envCubemap{};
    EnvironmentTextureResidency irradianceCubemap{};
    EnvironmentTextureResidency prefilterCubemap{};
    EnvironmentTextureResidency brdfLut{};
    rhi::TextureHandle ownedBrdfLut{};
    rhi::SamplerHandle ownedBrdfLutSampler{};
    rhi::BufferHandle paramsUBO{};
    rhi::BindGroupHandle bindGroup{};
    float maxPrefilterLod = 0.0F;
    std::size_t residentByteSize = 0;
};

struct RenderResidencyMetrics {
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
    std::uint32_t deviceLostInvalidationCount = 0;
};

struct RenderResidencyEvictionCandidate {
    std::string owner{};
    std::string handleKind{};
    std::string debugName{};
    std::uint64_t residentBytes = 0;
    RenderResidencyState state = RenderResidencyState::Missing;
};

struct RenderResidencyPressureSignal {
    rhi::GpuMemoryPressureLevel pressureLevel = rhi::GpuMemoryPressureLevel::Normal;
    std::uint64_t budgetSampleSerial = 0;
    bool evictionRequested = false;
    std::vector<RenderResidencyEvictionCandidate> candidates{};
    std::vector<rhi::GpuPressureDiagnostic> diagnostics{};
};

enum class EnvironmentResidencyPolicy : std::uint8_t {
    RequireActiveEnvironment = 0,
    AllowNoEnvironment,
};

enum class RenderResidencyDestroyKind : std::uint8_t {
    Environment = 0,
    Material,
    Mesh,
    Texture,
};

class RenderResidencyManager {
  public:
    RenderResidencyManager(rhi::RHIDevice& device, gpu_runtime::GpuRuntime& gpuRuntime,
                           rhi::BindGroupLayoutHandle materialBindGroupLayout,
                           rhi::BindGroupLayoutHandle environmentBindGroupLayout);
    ~RenderResidencyManager();

    RenderResidencyManager(const RenderResidencyManager&) = delete;
    auto operator=(const RenderResidencyManager&) -> RenderResidencyManager& = delete;
    RenderResidencyManager(RenderResidencyManager&&) = delete;
    auto operator=(RenderResidencyManager&&) -> RenderResidencyManager& = delete;

    [[nodiscard]] static auto CreateEnvironmentBindGroupLayout(rhi::RHIDevice& device)
        -> Result<rhi::BindGroupLayoutHandle>;
    [[nodiscard]] auto BeginUploadTransaction() -> Result<RenderResidencyUploadTransaction>;
    [[nodiscard]] auto SubmitUploadTransaction(RenderResidencyUploadTransaction& transaction)
        -> Result<gpu_runtime::GpuUploadBatchCompletion>;
    [[nodiscard]] auto AbortUploadTransaction(RenderResidencyUploadTransaction& transaction)
        -> Result<void>;

    [[nodiscard]] auto GetOrUploadMesh(resource::ResourceHandle<resource::MeshResource> handle,
                                       const resource::MeshResource& mesh,
                                       RenderResidencyUploadTransaction* transaction = nullptr)
        -> Result<std::reference_wrapper<const MeshResidencyRecord>>;
    [[nodiscard]] auto
    GetOrUploadTexture(resource::ResourceHandle<resource::TextureResource> handle,
                       const resource::TextureResource& texture, TextureResidencyPolicy policy,
                       RenderResidencyUploadTransaction* transaction = nullptr)
        -> Result<std::reference_wrapper<const TextureResidencyRecord>>;
    [[nodiscard]] auto
    CreateExplicitTextureEntry(const resource::TextureResource& texture, std::string_view policyKey,
                               resource::MaterialTextureSlot slot,
                               RenderResidencyUploadTransaction* transaction = nullptr)
        -> Result<std::reference_wrapper<const TextureResidencyRecord>>;
    [[nodiscard]] auto
    GetOrUploadMaterial(resource::ResourceHandle<resource::MaterialResource> handle,
                        const resource::MaterialResource& material,
                        const TextureResidencyRecord& albedoTexture,
                        const TextureResidencyRecord& normalTexture,
                        const TextureResidencyRecord& metallicRoughnessTexture,
                        const TextureResidencyRecord& emissiveTexture,
                        RenderResidencyUploadTransaction* transaction = nullptr)
        -> Result<std::reference_wrapper<const MaterialResidencyRecord>>;
    [[nodiscard]] auto CreateExplicitMaterialEntry(
        std::string_view policyKey, const resource::MaterialResource& material,
        const TextureResidencyRecord& albedoTexture, const TextureResidencyRecord& normalTexture,
        const TextureResidencyRecord& metallicRoughnessTexture,
        const TextureResidencyRecord& emissiveTexture,
        RenderResidencyUploadTransaction* transaction = nullptr)
        -> Result<std::reference_wrapper<const MaterialResidencyRecord>>;
    [[nodiscard]] auto
    GetOrUploadEnvironment(resource::ResourceHandle<resource::EnvironmentResource> handle,
                           const resource::EnvironmentResource& environment,
                           const TextureResidencyRecord& brdfLut,
                           RenderResidencyUploadTransaction* transaction = nullptr)
        -> Result<std::reference_wrapper<const EnvironmentResidencyRecord>>;
    [[nodiscard]] auto GetInertEnvironment(EnvironmentResidencyPolicy policy,
                                           RenderResidencyUploadTransaction* transaction = nullptr)
        -> Result<std::reference_wrapper<const EnvironmentResidencyRecord>>;

    [[nodiscard]] auto GetMesh(resource::ResourceHandle<resource::MeshResource> handle) const
        -> const MeshResidencyRecord*;
    [[nodiscard]] auto GetTexture(resource::ResourceHandle<resource::TextureResource> handle,
                                  TextureResidencyPolicy policy) const
        -> const TextureResidencyRecord*;

    void InvalidateForDeviceLost() noexcept;
    void Shutdown() noexcept;

    [[nodiscard]] auto Metrics() const noexcept -> const RenderResidencyMetrics&;
    [[nodiscard]] auto CapturePressureSignal(const rhi::GpuMemoryBudgetSnapshot& budget)
        -> RenderResidencyPressureSignal;
    [[nodiscard]] auto LastShutdownDestroyOrder() const noexcept
        -> const std::vector<RenderResidencyDestroyKind>&;

  private:
    using MeshKey = resource::ResourceHandle<resource::MeshResource>;
    using EnvironmentKey = resource::ResourceHandle<resource::EnvironmentResource>;

    struct TextureKey {
        resource::ResourceHandle<resource::TextureResource> resource{};
        TextureResidencyPolicy policy{};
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
        resource::ResourceHandle<resource::MaterialResource> material{};
        TextureResidencyHandle albedoTexture{};
        TextureResidencyHandle normalTexture{};
        TextureResidencyHandle metallicRoughnessTexture{};
        TextureResidencyHandle emissiveTexture{};
        bool operator==(const MaterialKey&) const = default;
    };

    struct MaterialKeyHash {
        std::size_t operator()(const MaterialKey& key) const noexcept;
    };

    [[nodiscard]] auto
    CreateTextureRecord(resource::ResourceHandle<resource::TextureResource> handle,
                        const resource::TextureResource& texture, std::string_view debugName,
                        TextureResidencyPolicy policy,
                        RenderResidencyUploadTransaction* transaction)
        -> Result<TextureResidencyRecord>;
    [[nodiscard]] auto CreateMaterialRecord(const resource::MaterialResource& material,
                                            const TextureResidencyRecord& albedoTexture,
                                            const TextureResidencyRecord& normalTexture,
                                            const TextureResidencyRecord& metallicRoughnessTexture,
                                            const TextureResidencyRecord& emissiveTexture)
        -> Result<MaterialResidencyRecord>;
    [[nodiscard]] auto CreateEnvironmentRecord(const resource::EnvironmentResource& environment,
                                               const TextureResidencyRecord& brdfLut,
                                               EnvironmentKey handle,
                                               RenderResidencyUploadTransaction* transaction)
        -> Result<EnvironmentResidencyRecord>;
    [[nodiscard]] auto CreateInertEnvironmentRecord(RenderResidencyUploadTransaction* transaction)
        -> Result<EnvironmentResidencyRecord>;

    void DestroyMeshRecord(MeshResidencyRecord& record) noexcept;
    void DestroyTextureRecord(TextureResidencyRecord& record) noexcept;
    void DestroyMaterialRecord(MaterialResidencyRecord& record) noexcept;
    void DestroyEnvironmentRecord(EnvironmentResidencyRecord& record) noexcept;
    void RecomputeMetrics() noexcept;
    [[nodiscard]] auto NextTextureHandle() noexcept -> TextureResidencyHandle;
    [[nodiscard]] auto DeviceAvailable() const noexcept -> bool;
    [[nodiscard]] auto
    ValidateUploadTransaction(const RenderResidencyUploadTransaction* transaction) const
        -> Result<void>;

    rhi::RHIDevice* device_ = nullptr;
    gpu_runtime::GpuRuntime* gpuRuntime_ = nullptr;
    rhi::BindGroupLayoutHandle materialBindGroupLayout_{};
    rhi::BindGroupLayoutHandle environmentBindGroupLayout_{};
    std::uint32_t nextTextureHandleIndex_ = 1;
    bool deviceLost_ = false;
    bool shutdown_ = false;
    const void* activeUploadTransactionIdentity_ = nullptr;

    std::unordered_map<MeshKey, MeshResidencyRecord, MeshKeyHash> meshes_;
    std::unordered_map<TextureKey, TextureResidencyRecord, TextureKeyHash> textures_;
    std::unordered_map<std::string, TextureResidencyRecord> explicitTextures_;
    std::unordered_map<MaterialKey, MaterialResidencyRecord, MaterialKeyHash> materials_;
    std::unordered_map<std::string, MaterialResidencyRecord> explicitMaterials_;
    std::unordered_map<EnvironmentKey, EnvironmentResidencyRecord, EnvironmentKeyHash>
        environments_;
    bool inertEnvironmentCreated_ = false;
    EnvironmentResidencyRecord inertEnvironment_{};
    RenderResidencyMetrics metrics_{};
    std::vector<RenderResidencyDestroyKind> lastShutdownDestroyOrder_{};
};

} // namespace duct::render_residency
