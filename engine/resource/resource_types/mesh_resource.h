#pragma once

#include "engine/core/error/result.h"
#include "engine/core/identity/asset_id.h"
#include "engine/core/math/geometry.h"
#include "engine/core/math/vec2.h"
#include "engine/core/math/vec3.h"
#include "engine/core/math/vec4.h"
#include "engine/resource/resource_base.h"
#include "engine/resource/resource_traits.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <type_traits>
#include <vector>

namespace duct::resource {

enum class MeshSchemaVersion : std::uint32_t {
    Current = 3,
};

enum class MeshVertexFormat : std::uint8_t {
    StaticPbr,
};

enum class MeshVertexAttributeSemantic : std::uint8_t {
    Position,
    Normal,
    TexCoord0,
    Tangent,
    JointIndices,
    JointWeights,
    MorphDeltaPosition,
    MorphDeltaNormal,
    MorphDeltaTangent,
    TexCoord1,
    Color,
};

enum class MeshVertexAttributeFormat : std::uint8_t {
    Float32x2,
    Float32x3,
    Float32x4,
    UInt16x4,
    UNorm16x4,
};

enum class MeshIndexFormat : std::uint8_t {
    UInt32,
};

enum class MeshPrimitiveTopology : std::uint8_t {
    TriangleList,
};

enum class MeshOptionalBlockPresence : std::uint8_t {
    Absent,
    Present,
};

enum class PoseStreamOwnership : std::uint8_t {
    None,
    CookedMeshData,
    AnimationSkinningProvider,
    RuntimeDeformerSource,
};

enum class GeometryCookProfile : std::uint8_t {
    StaticPbrUncompressed,
    SkinnedPbrUncompressed,
    DeformerReadyUncompressed,
};

enum class GeometryBackendCompatibility : std::uint8_t {
    ForwardTraditionalStaticPbr,
    RequiresSkinning,
    RequiresMorphTargets,
    MeshletReady,
};

// Vertex storage has four-byte alignment; math::float4 is SIMD-aligned to 16 bytes.
struct MeshVertexVector4 {
    float x = 0;
    float y = 0;
    float z = 0;
    float w = 0;

    constexpr MeshVertexVector4() = default;
    constexpr MeshVertexVector4(float xValue, float yValue, float zValue, float wValue)
        : x(xValue), y(yValue), z(zValue), w(wValue) {}
    constexpr MeshVertexVector4(duct::math::float4 value)
        : x(value.x), y(value.y), z(value.z), w(value.w) {}
};

static_assert(sizeof(MeshVertexVector4) == 16 && alignof(MeshVertexVector4) == 4);

struct StaticMeshVertex {
    duct::math::float3 position;
    duct::math::float3 normal;
    duct::math::float2 texCoord0;
    MeshVertexVector4 tangent; // w = handedness sign
    duct::math::float2 texCoord1{};
    MeshVertexVector4 color{1.0F, 1.0F, 1.0F, 1.0F}; // Linear COLOR_0, including alpha.
};

static_assert(sizeof(StaticMeshVertex) == 72, "StaticMeshVertex must be 72 bytes");
static_assert(std::is_standard_layout_v<StaticMeshVertex>,
              "StaticMeshVertex must stay standard-layout");
static_assert(std::is_trivially_copyable_v<StaticMeshVertex>,
              "StaticMeshVertex must stay trivially copyable");
static_assert(offsetof(StaticMeshVertex, position) == 0,
              "StaticMeshVertex position offset changed");
static_assert(offsetof(StaticMeshVertex, normal) == 12, "StaticMeshVertex normal offset changed");
static_assert(offsetof(StaticMeshVertex, texCoord0) == 24,
              "StaticMeshVertex texCoord0 offset changed");
static_assert(offsetof(StaticMeshVertex, tangent) == 32, "StaticMeshVertex tangent offset changed");
static_assert(offsetof(StaticMeshVertex, texCoord1) == 48, "StaticMeshVertex UV1 offset changed");
static_assert(offsetof(StaticMeshVertex, color) == 56, "StaticMeshVertex color offset changed");

struct MeshBounds {
    duct::math::AABB aabb{};
};

struct MeshVertexStreamDesc {
    std::uint32_t streamIndex = 0;
    std::uint32_t byteOffset = 0;
    std::uint32_t byteSize = 0;
    std::uint32_t stride = 0;
};

struct MeshVertexAttributeDesc {
    MeshVertexAttributeSemantic semantic = MeshVertexAttributeSemantic::Position;
    MeshVertexAttributeFormat format = MeshVertexAttributeFormat::Float32x3;
    std::uint32_t streamIndex = 0;
    std::uint32_t byteOffset = 0;
};

struct MeshIndexDesc {
    MeshIndexFormat format = MeshIndexFormat::UInt32;
    MeshPrimitiveTopology topology = MeshPrimitiveTopology::TriangleList;
    std::uint32_t indexCount = 0;
};

struct MeshSubmeshDesc {
    std::uint32_t indexOffset = 0;
    std::uint32_t indexCount = 0;
    std::uint32_t materialSlot = 0;
    std::uint32_t lodIndex = 0;
    MeshBounds bounds{};
};

struct MeshLodGroup {
    std::uint32_t firstSubmesh = 0;
    std::uint32_t submeshCount = 0;
    float screenCoverage = 1.0f;
};

struct MeshClusterData {
    MeshOptionalBlockPresence presence = MeshOptionalBlockPresence::Absent;
    std::uint32_t clusterCount = 0;
};

struct MeshletData {
    MeshOptionalBlockPresence presence = MeshOptionalBlockPresence::Absent;
    std::uint32_t meshletCount = 0;
    std::uint32_t maxVerticesPerMeshlet = 0;
    std::uint32_t maxPrimitivesPerMeshlet = 0;
};

using SkeletonAssetId = duct::core::AssetId;

struct MeshJointStreamDesc {
    MeshOptionalBlockPresence presence = MeshOptionalBlockPresence::Absent;
    std::uint32_t streamIndex = 0;
    std::uint32_t byteOffset = 0;
    std::uint32_t influenceCount = 0;
};

struct MeshWeightStreamDesc {
    MeshOptionalBlockPresence presence = MeshOptionalBlockPresence::Absent;
    std::uint32_t streamIndex = 0;
    std::uint32_t byteOffset = 0;
    std::uint32_t influenceCount = 0;
    float normalizationTolerance = 0.001f;
};

struct BindPoseReference {
    MeshOptionalBlockPresence presence = MeshOptionalBlockPresence::Absent;
    std::uint32_t jointCount = 0;
};

struct MorphTargetStreamDesc {
    MeshOptionalBlockPresence presence = MeshOptionalBlockPresence::Absent;
    std::uint32_t targetCount = 0;
    std::uint32_t streamIndex = 0;
};

struct DeformerStreamMetadata {
    MeshOptionalBlockPresence presence = MeshOptionalBlockPresence::Absent;
    bool hasPositionDeltas = false;
    bool hasNormalDeltas = false;
    bool hasTangentDeltas = false;
};

struct PreviousCurrentPoseBinding {
    PoseStreamOwnership previousPose = PoseStreamOwnership::None;
    PoseStreamOwnership currentPose = PoseStreamOwnership::None;
};

struct MeshAsset {
    MeshSchemaVersion schemaVersion = MeshSchemaVersion::Current;
    GeometryCookProfile cookProfile = GeometryCookProfile::StaticPbrUncompressed;
    GeometryBackendCompatibility compatibility =
        GeometryBackendCompatibility::ForwardTraditionalStaticPbr;
    MeshBounds bounds{};
    std::vector<MeshVertexStreamDesc> vertexStreams;
    std::vector<MeshVertexAttributeDesc> vertexAttributes;
    MeshIndexDesc indexDesc{};
    std::vector<MeshSubmeshDesc> submeshes;
    std::vector<MeshLodGroup> lodGroups;
    MeshClusterData clusterData{};
    MeshletData meshletData{};
    SkeletonAssetId skeletonAssetId{};
    MeshJointStreamDesc jointStream{};
    MeshWeightStreamDesc weightStream{};
    BindPoseReference bindPose{};
    MorphTargetStreamDesc morphTargets{};
    DeformerStreamMetadata deformerMetadata{};
    PreviousCurrentPoseBinding poseBinding{};
};

class MeshResource : public Resource {
    friend struct Traits<MeshResource>;

  public:
    struct SubMesh {
        std::uint32_t indexOffset = 0;
        std::uint32_t indexCount = 0;
        std::uint32_t materialSlot = 0;
    };

    MeshResource();

    MeshResource(std::vector<StaticMeshVertex> vertices, std::vector<std::uint32_t> indices,
                 std::vector<SubMesh> subMeshes = {});

    MeshResource(std::vector<StaticMeshVertex> vertices, std::vector<std::uint32_t> indices,
                 duct::math::AABB boundingBox, std::vector<SubMesh> subMeshes = {});

    MeshResource(MeshResource&& other) noexcept;

    [[nodiscard]] static auto CreateFromCookedAsset(
        std::vector<StaticMeshVertex> vertices, std::vector<std::uint32_t> indices, MeshAsset asset,
        std::vector<std::vector<std::byte>> vertexStreamPayloads = {}) -> Result<MeshResource>;

    [[nodiscard]] auto GetFormat() const noexcept -> MeshVertexFormat;
    [[nodiscard]] auto GetSchemaVersion() const noexcept -> MeshSchemaVersion;
    [[nodiscard]] auto GetAsset() const noexcept -> const MeshAsset&;
    [[nodiscard]] auto GetVertexStreams() const noexcept -> std::span<const MeshVertexStreamDesc>;
    [[nodiscard]] auto GetVertexStreamBytes(std::uint32_t streamIndex) const noexcept
        -> std::span<const std::byte>;
    [[nodiscard]] auto GetVertexAttributes() const noexcept
        -> std::span<const MeshVertexAttributeDesc>;
    [[nodiscard]] auto GetIndexDesc() const noexcept -> const MeshIndexDesc&;
    [[nodiscard]] auto GetLodGroups() const noexcept -> std::span<const MeshLodGroup>;
    [[nodiscard]] auto GetClusterData() const noexcept -> const MeshClusterData&;
    [[nodiscard]] auto GetMeshletData() const noexcept -> const MeshletData&;
    [[nodiscard]] auto HasSkinningData() const noexcept -> bool;
    [[nodiscard]] auto HasMorphTargetData() const noexcept -> bool;
    [[nodiscard]] auto GetStaticVertexStride() const noexcept -> std::uint32_t;
    [[nodiscard]] auto GetStaticVertexBytes() const noexcept -> std::span<const std::byte>;
    [[nodiscard]] auto GetVertices() const noexcept -> std::span<const StaticMeshVertex>;
    [[nodiscard]] auto GetIndices() const noexcept -> std::span<const std::uint32_t>;
    [[nodiscard]] auto GetBoundingBox() const noexcept -> const duct::math::AABB&;
    [[nodiscard]] auto GetVertexCount() const noexcept -> std::uint32_t;
    [[nodiscard]] auto GetIndexCount() const noexcept -> std::uint32_t;
    [[nodiscard]] auto GetSubMeshes() const noexcept -> std::span<const SubMesh>;
    // Maximum local metres per unit UV. Empty denotes missing or degenerate UVs.
    [[nodiscard]] auto UvDensity(std::uint32_t submesh, std::uint32_t uvSet) const noexcept
        -> std::optional<double>;
    [[nodiscard]] auto HasIndices() const noexcept -> bool;
    [[nodiscard]] auto HasValidatedPayload() const noexcept -> bool { return validated_; }

  private:
    void RebuildStaticSchema();
    void BuildUvDensities();

    MeshVertexFormat format_ = MeshVertexFormat::StaticPbr;
    MeshAsset asset_{};
    std::vector<StaticMeshVertex> vertices_;
    // StaticPBR stream zero is backed by vertices_. This owns only higher streams.
    std::vector<std::vector<std::byte>> extraVertexStreams_;
    std::vector<std::uint32_t> indices_;
    duct::math::AABB boundingBox_;
    std::vector<SubMesh> subMeshes_;
    std::vector<std::array<std::optional<double>, 2>> uvDensities_;
    bool validated_ = false;
};

[[nodiscard]] auto ValidateMeshAsset(const MeshResource& mesh) -> Result<void>;
[[nodiscard]] auto WriteMeshToBytes(const MeshResource& mesh) -> Result<std::vector<std::byte>>;

} // namespace duct::resource

DUCT_RESOURCE_TRAITS(duct::resource::MeshResource, "duct.resource.MeshResource")
