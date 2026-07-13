#include "engine/resource/resource_types/mesh_resource.h"

#include "engine/core/error/assert.h"
#include "engine/core/error/result.h"
#include "engine/resource/resource_types/resource_binary_io.h"

#include <cmath>
#include <cstring>
#include <limits>
#include <string>
#include <utility>

namespace {

using duct::resource::detail::ReadFloat2LE;
using duct::resource::detail::ReadFloat3LE;
using duct::resource::detail::ReadFloat4LE;
using duct::resource::detail::ReadFloatLE;
using duct::resource::detail::ReadU32LE;
using duct::resource::detail::ReadU64LE;
using duct::resource::detail::WriteFloat3LE;
using duct::resource::detail::WriteFloatLE;
using duct::resource::detail::WriteU32LE;
using duct::resource::detail::WriteU64LE;

bool VertexFieldsFinite(const duct::resource::StaticMeshVertex& v) {
    return std::isfinite(v.position.x) && std::isfinite(v.position.y) &&
           std::isfinite(v.position.z) && std::isfinite(v.normal.x) && std::isfinite(v.normal.y) &&
           std::isfinite(v.normal.z) && std::isfinite(v.texCoord0.x) &&
           std::isfinite(v.texCoord0.y) && std::isfinite(v.tangent.x) &&
           std::isfinite(v.tangent.y) && std::isfinite(v.tangent.z) && std::isfinite(v.tangent.w);
}

bool AABBValid(const duct::math::AABB& bb) {
    return std::isfinite(bb.min.x) && std::isfinite(bb.min.y) && std::isfinite(bb.min.z) &&
           std::isfinite(bb.max.x) && std::isfinite(bb.max.y) && std::isfinite(bb.max.z) &&
           bb.min.x <= bb.max.x && bb.min.y <= bb.max.y && bb.min.z <= bb.max.z;
}

bool AABBContainsAllPositions(const duct::math::AABB& bb,
                              std::span<const duct::resource::StaticMeshVertex> vertices) {
    for (const auto& v : vertices) {
        if (!duct::math::Contains(bb, v.position)) {
            return false;
        }
    }
    return true;
}

auto CopyStaticVertexBytes(std::span<const duct::resource::StaticMeshVertex> vertices)
    -> std::vector<std::byte> {
    const auto bytes = std::as_bytes(vertices);
    return {bytes.begin(), bytes.end()};
}

bool BytesEqual(std::span<const std::byte> lhs, std::span<const std::byte> rhs) {
    if (lhs.size() != rhs.size()) {
        return false;
    }
    if (lhs.empty()) {
        return true;
    }
    return std::memcmp(lhs.data(), rhs.data(), lhs.size()) == 0;
}

bool IsKnown(duct::resource::MeshVertexAttributeSemantic semantic) {
    using duct::resource::MeshVertexAttributeSemantic;
    switch (semantic) {
    case MeshVertexAttributeSemantic::Position:
    case MeshVertexAttributeSemantic::Normal:
    case MeshVertexAttributeSemantic::TexCoord0:
    case MeshVertexAttributeSemantic::Tangent:
    case MeshVertexAttributeSemantic::JointIndices:
    case MeshVertexAttributeSemantic::JointWeights:
    case MeshVertexAttributeSemantic::MorphDeltaPosition:
    case MeshVertexAttributeSemantic::MorphDeltaNormal:
    case MeshVertexAttributeSemantic::MorphDeltaTangent:
        return true;
    }
    return false;
}

bool IsKnown(duct::resource::MeshVertexAttributeFormat format) {
    using duct::resource::MeshVertexAttributeFormat;
    switch (format) {
    case MeshVertexAttributeFormat::Float32x2:
    case MeshVertexAttributeFormat::Float32x3:
    case MeshVertexAttributeFormat::Float32x4:
    case MeshVertexAttributeFormat::UInt16x4:
    case MeshVertexAttributeFormat::UNorm16x4:
        return true;
    }
    return false;
}

auto AttributeFormatByteSize(duct::resource::MeshVertexAttributeFormat format) -> std::uint32_t {
    using duct::resource::MeshVertexAttributeFormat;
    switch (format) {
    case MeshVertexAttributeFormat::Float32x2:
        return 8;
    case MeshVertexAttributeFormat::Float32x3:
        return 12;
    case MeshVertexAttributeFormat::Float32x4:
        return 16;
    case MeshVertexAttributeFormat::UInt16x4:
    case MeshVertexAttributeFormat::UNorm16x4:
        return 8;
    }
    return 0;
}

bool IsKnown(duct::resource::MeshOptionalBlockPresence presence) {
    using duct::resource::MeshOptionalBlockPresence;
    switch (presence) {
    case MeshOptionalBlockPresence::Absent:
    case MeshOptionalBlockPresence::Present:
        return true;
    }
    return false;
}

bool IsKnown(duct::resource::PoseStreamOwnership ownership) {
    using duct::resource::PoseStreamOwnership;
    switch (ownership) {
    case PoseStreamOwnership::None:
    case PoseStreamOwnership::CookedMeshData:
    case PoseStreamOwnership::AnimationSkinningProvider:
    case PoseStreamOwnership::RuntimeDeformerSource:
        return true;
    }
    return false;
}

bool IsKnown(duct::resource::GeometryCookProfile profile) {
    using duct::resource::GeometryCookProfile;
    switch (profile) {
    case GeometryCookProfile::StaticPbrUncompressed:
    case GeometryCookProfile::SkinnedPbrUncompressed:
    case GeometryCookProfile::DeformerReadyUncompressed:
        return true;
    }
    return false;
}

bool IsKnown(duct::resource::GeometryBackendCompatibility compatibility) {
    using duct::resource::GeometryBackendCompatibility;
    switch (compatibility) {
    case GeometryBackendCompatibility::ForwardTraditionalStaticPbr:
    case GeometryBackendCompatibility::RequiresSkinning:
    case GeometryBackendCompatibility::RequiresMorphTargets:
    case GeometryBackendCompatibility::MeshletReady:
        return true;
    }
    return false;
}

std::string
ValidateSubMeshesRuntime(std::span<const duct::resource::MeshResource::SubMesh> subMeshes,
                         std::uint32_t indexCount) {
    if (subMeshes.empty()) {
        return {};
    }
    for (std::size_t i = 0; i < subMeshes.size(); ++i) {
        const auto& sub = subMeshes[i];
        if (sub.indexCount == 0) {
            return "SubMesh " + std::to_string(i) + " has zero index count";
        }
        if (sub.indexCount % 3U != 0U) {
            return "SubMesh " + std::to_string(i) + " index count is not a multiple of 3";
        }
        const std::uint64_t end = static_cast<std::uint64_t>(sub.indexOffset) + sub.indexCount;
        if (end > indexCount) {
            return "SubMesh " + std::to_string(i) + " range exceeds index buffer bounds";
        }
        if (i == 0 && sub.indexOffset != 0) {
            return "SubMesh 0 does not start at offset 0";
        }
        if (i > 0) {
            const auto& prev = subMeshes[i - 1];
            const std::uint64_t prevEnd =
                static_cast<std::uint64_t>(prev.indexOffset) + prev.indexCount;
            if (sub.indexOffset < prevEnd) {
                return "SubMesh " + std::to_string(i) + " overlaps with previous submesh";
            }
            if (sub.indexOffset > prevEnd) {
                return "SubMesh " + std::to_string(i) + " has a gap after previous submesh";
            }
        }
    }
    const auto& last = subMeshes.back();
    const std::uint64_t lastEnd = static_cast<std::uint64_t>(last.indexOffset) + last.indexCount;
    if (lastEnd != indexCount) {
        return "SubMeshes do not cover the entire index buffer";
    }
    return {};
}

bool HasAttribute(std::span<const duct::resource::MeshVertexAttributeDesc> attributes,
                  duct::resource::MeshVertexAttributeSemantic semantic,
                  duct::resource::MeshVertexAttributeFormat format, std::uint32_t streamIndex,
                  std::uint32_t byteOffset) {
    for (const auto& attribute : attributes) {
        if (attribute.semantic == semantic && attribute.format == format &&
            attribute.streamIndex == streamIndex && attribute.byteOffset == byteOffset) {
            return true;
        }
    }
    return false;
}

bool HasAttributeInStream(std::span<const duct::resource::MeshVertexAttributeDesc> attributes,
                          duct::resource::MeshVertexAttributeSemantic semantic,
                          duct::resource::MeshVertexAttributeFormat format,
                          std::uint32_t streamIndex) {
    for (const auto& attribute : attributes) {
        if (attribute.semantic == semantic && attribute.format == format &&
            attribute.streamIndex == streamIndex) {
            return true;
        }
    }
    return false;
}

} // namespace

namespace duct::resource {

static constexpr std::uint32_t kMagicDMSH = 0x48534D44; // "DMSH" in LE
static constexpr std::uint32_t kVersionLegacyStaticPbr = 1;
static constexpr std::uint32_t kVersionCurrent = 2;
static constexpr std::size_t kLegacyHeaderSize = 32;
static constexpr std::size_t kHeaderSize = 64;
static constexpr std::size_t kAABBSize = 24;
static constexpr std::size_t kVertexStreamDescSize = 16;
static constexpr std::size_t kVertexAttributeDescSize = 16;
static constexpr std::size_t kIndexDescSize = 16;
static constexpr std::size_t kSubmeshDescSize = 40;
static constexpr std::size_t kLodGroupSize = 16;
static constexpr std::size_t kOptionalBlockSize = 128;

static auto ComputeAABB(std::span<const StaticMeshVertex> vertices) -> duct::math::AABB {
    if (vertices.empty()) {
        return {};
    }
    duct::math::AABB bounds{vertices[0].position, vertices[0].position};
    for (std::size_t i = 1; i < vertices.size(); ++i) {
        bounds.min = duct::math::Min(bounds.min, vertices[i].position);
        bounds.max = duct::math::Max(bounds.max, vertices[i].position);
    }
    return bounds;
}

static void ValidateSubMeshes([[maybe_unused]] std::span<const std::uint32_t> indices,
                              std::span<const MeshResource::SubMesh> subMeshes) {
    for (const auto& sub : subMeshes) {
        [[maybe_unused]] const std::size_t end =
            static_cast<std::size_t>(sub.indexOffset) + sub.indexCount;
        DUCT_ASSERT(end <= indices.size(), "SubMesh range exceeds index buffer bounds");
    }
}

MeshResource::MeshResource() : ResourceBase(ResourceTypeHash("duct.resource.MeshResource")) {
    RebuildStaticSchema();
}

MeshResource::MeshResource(MeshResource&& other) noexcept : ResourceBase(std::move(other)) {
    format_ = other.format_;
    boundingBox_ = other.boundingBox_;
    asset_ = std::move(other.asset_);
    vertices_ = std::move(other.vertices_);
    vertexStreamPayloads_ = std::move(other.vertexStreamPayloads_);
    indices_ = std::move(other.indices_);
    subMeshes_ = std::move(other.subMeshes_);
}

MeshResource::MeshResource(std::vector<StaticMeshVertex> vertices,
                           std::vector<std::uint32_t> indices, std::vector<SubMesh> subMeshes)
    : ResourceBase(ResourceTypeHash("duct.resource.MeshResource")), vertices_(std::move(vertices)),
      indices_(std::move(indices)), subMeshes_(std::move(subMeshes)) {
    boundingBox_ = ComputeAABB(vertices_);
    if (!subMeshes_.empty()) {
        DUCT_ASSERT(!indices_.empty(), "SubMeshes require an index buffer");
        ValidateSubMeshes(indices_, subMeshes_);
    }
    RebuildStaticSchema();
}

auto MeshResource::CreateFromCookedAsset(std::vector<StaticMeshVertex> vertices,
                                         std::vector<std::uint32_t> indices, MeshAsset asset,
                                         std::vector<std::vector<std::byte>> vertexStreamPayloads)
    -> Result<MeshResource> {
    MeshResource mesh;
    mesh.vertices_ = std::move(vertices);
    mesh.indices_ = std::move(indices);
    mesh.boundingBox_ = asset.bounds.aabb;
    mesh.subMeshes_.clear();
    mesh.subMeshes_.reserve(asset.submeshes.size());
    for (const auto& submesh : asset.submeshes) {
        mesh.subMeshes_.push_back(
            SubMesh{submesh.indexOffset, submesh.indexCount, submesh.materialSlot});
    }
    mesh.asset_ = std::move(asset);
    mesh.vertexStreamPayloads_ = std::move(vertexStreamPayloads);
    if (mesh.vertexStreamPayloads_.empty() && !mesh.vertices_.empty()) {
        mesh.vertexStreamPayloads_.push_back(CopyStaticVertexBytes(mesh.vertices_));
    }

    auto validation = ValidateMeshAsset(mesh);
    if (validation.IsErr()) {
        return Result<MeshResource>::Err(std::move(validation).TakeError());
    }
    return Result<MeshResource>::Ok(std::move(mesh));
}

MeshResource::MeshResource(std::vector<StaticMeshVertex> vertices,
                           std::vector<std::uint32_t> indices, duct::math::AABB boundingBox,
                           std::vector<SubMesh> subMeshes)
    : ResourceBase(ResourceTypeHash("duct.resource.MeshResource")), vertices_(std::move(vertices)),
      indices_(std::move(indices)), boundingBox_(boundingBox), subMeshes_(std::move(subMeshes)) {
    if (!subMeshes_.empty()) {
        DUCT_ASSERT(!indices_.empty(), "SubMeshes require an index buffer");
        ValidateSubMeshes(indices_, subMeshes_);
    }
    RebuildStaticSchema();
}

void MeshResource::RebuildStaticSchema() {
    asset_ = {};
    vertexStreamPayloads_.clear();
    asset_.schemaVersion = MeshSchemaVersion::Current;
    asset_.cookProfile = GeometryCookProfile::StaticPbrUncompressed;
    asset_.compatibility = GeometryBackendCompatibility::ForwardTraditionalStaticPbr;
    asset_.bounds = MeshBounds{boundingBox_};
    asset_.indexDesc = MeshIndexDesc{
        MeshIndexFormat::UInt32,
        MeshPrimitiveTopology::TriangleList,
        GetIndexCount(),
    };

    const auto vertexByteSize =
        static_cast<std::uint32_t>(vertices_.size() * sizeof(StaticMeshVertex));
    if (!vertices_.empty()) {
        asset_.vertexStreams.push_back(MeshVertexStreamDesc{
            0,
            0,
            vertexByteSize,
            static_cast<std::uint32_t>(sizeof(StaticMeshVertex)),
        });
        vertexStreamPayloads_.push_back(CopyStaticVertexBytes(vertices_));
        asset_.vertexAttributes = {
            {MeshVertexAttributeSemantic::Position, MeshVertexAttributeFormat::Float32x3, 0, 0},
            {MeshVertexAttributeSemantic::Normal, MeshVertexAttributeFormat::Float32x3, 0, 12},
            {MeshVertexAttributeSemantic::TexCoord0, MeshVertexAttributeFormat::Float32x2, 0, 24},
            {MeshVertexAttributeSemantic::Tangent, MeshVertexAttributeFormat::Float32x4, 0, 32},
        };
    }

    asset_.submeshes.reserve(subMeshes_.empty() ? 1U : subMeshes_.size());
    if (subMeshes_.empty() && !indices_.empty()) {
        asset_.submeshes.push_back(MeshSubmeshDesc{0, GetIndexCount(), 0, 0, asset_.bounds});
    } else {
        for (const auto& subMesh : subMeshes_) {
            asset_.submeshes.push_back(MeshSubmeshDesc{
                subMesh.indexOffset,
                subMesh.indexCount,
                subMesh.materialSlot,
                0,
                asset_.bounds,
            });
        }
    }
    if (!asset_.submeshes.empty()) {
        asset_.lodGroups.push_back(MeshLodGroup{
            0,
            static_cast<std::uint32_t>(asset_.submeshes.size()),
            1.0f,
        });
    }
}

auto MeshResource::GetFormat() const noexcept -> MeshVertexFormat {
    return format_;
}

auto MeshResource::GetSchemaVersion() const noexcept -> MeshSchemaVersion {
    return asset_.schemaVersion;
}

auto MeshResource::GetAsset() const noexcept -> const MeshAsset& {
    return asset_;
}

auto MeshResource::GetVertexStreams() const noexcept -> std::span<const MeshVertexStreamDesc> {
    return asset_.vertexStreams;
}

auto MeshResource::GetVertexStreamBytes(std::uint32_t streamIndex) const noexcept
    -> std::span<const std::byte> {
    if (streamIndex >= vertexStreamPayloads_.size()) {
        return {};
    }
    return vertexStreamPayloads_[streamIndex];
}

auto MeshResource::GetVertexAttributes() const noexcept
    -> std::span<const MeshVertexAttributeDesc> {
    return asset_.vertexAttributes;
}

auto MeshResource::GetIndexDesc() const noexcept -> const MeshIndexDesc& {
    return asset_.indexDesc;
}

auto MeshResource::GetLodGroups() const noexcept -> std::span<const MeshLodGroup> {
    return asset_.lodGroups;
}

auto MeshResource::GetClusterData() const noexcept -> const MeshClusterData& {
    return asset_.clusterData;
}

auto MeshResource::GetMeshletData() const noexcept -> const MeshletData& {
    return asset_.meshletData;
}

auto MeshResource::HasSkinningData() const noexcept -> bool {
    return !asset_.skeletonAssetId.IsNull() ||
           asset_.jointStream.presence == MeshOptionalBlockPresence::Present ||
           asset_.weightStream.presence == MeshOptionalBlockPresence::Present ||
           asset_.bindPose.presence == MeshOptionalBlockPresence::Present;
}

auto MeshResource::HasMorphTargetData() const noexcept -> bool {
    return asset_.morphTargets.presence == MeshOptionalBlockPresence::Present ||
           asset_.deformerMetadata.presence == MeshOptionalBlockPresence::Present;
}

auto MeshResource::GetStaticVertexStride() const noexcept -> std::uint32_t {
    if (asset_.vertexStreams.empty()) {
        return 0;
    }
    return asset_.vertexStreams.front().stride;
}

auto MeshResource::GetStaticVertexBytes() const noexcept -> std::span<const std::byte> {
    const auto payload = GetVertexStreamBytes(0);
    if (!payload.empty() || vertices_.empty()) {
        return payload;
    }
    return std::as_bytes(std::span<const StaticMeshVertex>(vertices_));
}

auto MeshResource::GetVertices() const noexcept -> std::span<const StaticMeshVertex> {
    return vertices_;
}

auto MeshResource::GetIndices() const noexcept -> std::span<const std::uint32_t> {
    return indices_;
}

auto MeshResource::GetBoundingBox() const noexcept -> const duct::math::AABB& {
    return boundingBox_;
}

auto MeshResource::GetVertexCount() const noexcept -> std::uint32_t {
    DUCT_ASSERT(vertices_.size() <=
                    static_cast<std::size_t>(std::numeric_limits<std::uint32_t>::max()),
                "vertex count exceeds uint32_t max");
    return static_cast<std::uint32_t>(vertices_.size());
}

auto MeshResource::GetIndexCount() const noexcept -> std::uint32_t {
    DUCT_ASSERT(indices_.size() <=
                    static_cast<std::size_t>(std::numeric_limits<std::uint32_t>::max()),
                "index count exceeds uint32_t max");
    return static_cast<std::uint32_t>(indices_.size());
}

auto MeshResource::GetSubMeshes() const noexcept -> std::span<const SubMesh> {
    return subMeshes_;
}

auto MeshResource::HasIndices() const noexcept -> bool {
    return !indices_.empty();
}

auto ValidateMeshAsset(const MeshResource& mesh) -> Result<void> {
    if (mesh.GetSchemaVersion() != MeshSchemaVersion::Current) {
        return Result<void>::Err(ErrorCode::InvalidData, "MeshAsset: unsupported schema version",
                                 duct::ErrorSubsystem::Resource);
    }
    const auto& asset = mesh.GetAsset();
    if (!IsKnown(asset.cookProfile)) {
        return Result<void>::Err(ErrorCode::InvalidData, "MeshAsset: unknown cook profile",
                                 duct::ErrorSubsystem::Resource);
    }
    if (!IsKnown(asset.compatibility)) {
        return Result<void>::Err(ErrorCode::InvalidData, "MeshAsset: unknown backend compatibility",
                                 duct::ErrorSubsystem::Resource);
    }
    if (mesh.GetVertexCount() == 0) {
        return Result<void>::Err(ErrorCode::InvalidData, "MeshAsset: zero vertices",
                                 duct::ErrorSubsystem::Resource);
    }
    if (mesh.GetIndexCount() == 0) {
        return Result<void>::Err(ErrorCode::InvalidData, "MeshAsset: zero indices",
                                 duct::ErrorSubsystem::Resource);
    }
    if (mesh.GetIndexDesc().format != MeshIndexFormat::UInt32 ||
        mesh.GetIndexDesc().topology != MeshPrimitiveTopology::TriangleList) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "MeshAsset: only UInt32 triangle-list indices are supported",
                                 duct::ErrorSubsystem::Resource);
    }
    if (mesh.GetIndexDesc().indexCount != mesh.GetIndexCount()) {
        return Result<void>::Err(ErrorCode::InvalidData, "MeshAsset: index desc count mismatch",
                                 duct::ErrorSubsystem::Resource);
    }
    if (mesh.GetVertexStreams().empty()) {
        return Result<void>::Err(ErrorCode::InvalidData, "MeshAsset: missing vertex stream",
                                 duct::ErrorSubsystem::Resource);
    }
    for (std::size_t i = 0; i < mesh.GetVertexStreams().size(); ++i) {
        const auto& checkedStream = mesh.GetVertexStreams()[i];
        if (checkedStream.streamIndex != i) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "MeshAsset: vertex stream index is not dense",
                                     duct::ErrorSubsystem::Resource);
        }
        if (checkedStream.byteSize == 0 || checkedStream.stride == 0) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "MeshAsset: vertex stream has empty layout",
                                     duct::ErrorSubsystem::Resource);
        }
        if (checkedStream.byteOffset >= checkedStream.byteSize) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "MeshAsset: vertex stream offset exceeds byte size",
                                     duct::ErrorSubsystem::Resource);
        }
        if (checkedStream.byteSize % checkedStream.stride != 0) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "MeshAsset: vertex stream byte size is not stride-aligned",
                                     duct::ErrorSubsystem::Resource);
        }
        const auto payload = mesh.GetVertexStreamBytes(checkedStream.streamIndex);
        if (payload.size() != checkedStream.byteSize) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "MeshAsset: vertex stream payload size mismatch",
                                     duct::ErrorSubsystem::Resource);
        }
    }
    const auto stream = mesh.GetVertexStreams().front();
    if (stream.streamIndex != 0 || stream.byteOffset != 0 ||
        stream.stride != sizeof(StaticMeshVertex) ||
        stream.byteSize != mesh.GetStaticVertexBytes().size()) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "MeshAsset: invalid StaticPBR vertex stream layout",
                                 duct::ErrorSubsystem::Resource);
    }
    const auto staticVertexBytes = std::as_bytes(mesh.GetVertices());
    if (!BytesEqual(mesh.GetStaticVertexBytes(), staticVertexBytes)) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "MeshAsset: StaticPBR stream payload does not match vertex view",
                                 duct::ErrorSubsystem::Resource);
    }
    const auto attributes = mesh.GetVertexAttributes();
    if (!HasAttribute(attributes, MeshVertexAttributeSemantic::Position,
                      MeshVertexAttributeFormat::Float32x3, 0, 0) ||
        !HasAttribute(attributes, MeshVertexAttributeSemantic::Normal,
                      MeshVertexAttributeFormat::Float32x3, 0, 12) ||
        !HasAttribute(attributes, MeshVertexAttributeSemantic::TexCoord0,
                      MeshVertexAttributeFormat::Float32x2, 0, 24) ||
        !HasAttribute(attributes, MeshVertexAttributeSemantic::Tangent,
                      MeshVertexAttributeFormat::Float32x4, 0, 32)) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "MeshAsset: missing required StaticPBR attributes",
                                 duct::ErrorSubsystem::Resource);
    }
    for (const auto& attribute : attributes) {
        if (!IsKnown(attribute.semantic) || !IsKnown(attribute.format)) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "MeshAsset: vertex attribute has unknown enum value",
                                     duct::ErrorSubsystem::Resource);
        }
        if (attribute.streamIndex >= mesh.GetVertexStreams().size()) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "MeshAsset: attribute references missing vertex stream",
                                     duct::ErrorSubsystem::Resource);
        }
        const auto& attributeStream = mesh.GetVertexStreams()[attribute.streamIndex];
        const auto attributeSize = AttributeFormatByteSize(attribute.format);
        const std::uint64_t attributeEnd =
            static_cast<std::uint64_t>(attribute.byteOffset) + attributeSize;
        if (attributeSize == 0 || attributeEnd > attributeStream.stride) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "MeshAsset: vertex attribute exceeds stream stride",
                                     duct::ErrorSubsystem::Resource);
        }
    }
    if (mesh.GetIndexCount() % 3U != 0U) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "MeshAsset: index count is not divisible by 3",
                                 duct::ErrorSubsystem::Resource);
    }
    const auto vertexCount = static_cast<std::uint64_t>(mesh.GetVertexCount());
    for (const auto index : mesh.GetIndices()) {
        if (static_cast<std::uint64_t>(index) >= vertexCount) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "MeshAsset: index exceeds vertex buffer bounds",
                                     duct::ErrorSubsystem::Resource);
        }
    }
    for (std::size_t i = 0; i < mesh.GetVertices().size(); ++i) {
        if (!VertexFieldsFinite(mesh.GetVertices()[i])) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "MeshAsset: vertex contains non-finite values",
                                     duct::ErrorSubsystem::Resource);
        }
    }
    if (!AABBValid(mesh.GetBoundingBox())) {
        return Result<void>::Err(ErrorCode::InvalidData, "MeshAsset: invalid bounds",
                                 duct::ErrorSubsystem::Resource);
    }
    if (!AABBContainsAllPositions(mesh.GetBoundingBox(), mesh.GetVertices())) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "MeshAsset: bounds do not contain all positions",
                                 duct::ErrorSubsystem::Resource);
    }
    const auto subErr = ValidateSubMeshesRuntime(mesh.GetSubMeshes(), mesh.GetIndexCount());
    if (!subErr.empty()) {
        return Result<void>::Err(ErrorCode::InvalidData, subErr, duct::ErrorSubsystem::Resource);
    }
    if (mesh.GetLodGroups().empty()) {
        return Result<void>::Err(ErrorCode::InvalidData, "MeshAsset: missing LOD group",
                                 duct::ErrorSubsystem::Resource);
    }
    for (const auto& lod : mesh.GetLodGroups()) {
        if (lod.submeshCount == 0) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "MeshAsset: LOD group has zero submeshes",
                                     duct::ErrorSubsystem::Resource);
        }
        const std::uint64_t end = static_cast<std::uint64_t>(lod.firstSubmesh) + lod.submeshCount;
        if (end > mesh.GetAsset().submeshes.size()) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "MeshAsset: LOD group range exceeds submesh array",
                                     duct::ErrorSubsystem::Resource);
        }
        if (!std::isfinite(lod.screenCoverage) || lod.screenCoverage < 0.0f ||
            lod.screenCoverage > 1.0f) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "MeshAsset: invalid LOD screen coverage",
                                     duct::ErrorSubsystem::Resource);
        }
    }
    if (!IsKnown(mesh.GetClusterData().presence) || !IsKnown(mesh.GetMeshletData().presence) ||
        !IsKnown(asset.jointStream.presence) || !IsKnown(asset.weightStream.presence) ||
        !IsKnown(asset.bindPose.presence) || !IsKnown(asset.morphTargets.presence) ||
        !IsKnown(asset.deformerMetadata.presence)) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "MeshAsset: optional block has unknown presence value",
                                 duct::ErrorSubsystem::Resource);
    }
    if (!IsKnown(asset.poseBinding.previousPose) || !IsKnown(asset.poseBinding.currentPose)) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "MeshAsset: pose binding has unknown ownership value",
                                 duct::ErrorSubsystem::Resource);
    }
    if (mesh.GetClusterData().presence == MeshOptionalBlockPresence::Present &&
        mesh.GetClusterData().clusterCount == 0) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "MeshAsset: present cluster block has zero clusters",
                                 duct::ErrorSubsystem::Resource);
    }
    if (mesh.GetMeshletData().presence == MeshOptionalBlockPresence::Present &&
        mesh.GetMeshletData().meshletCount == 0) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "MeshAsset: present meshlet block has zero meshlets",
                                 duct::ErrorSubsystem::Resource);
    }
    if (mesh.GetMeshletData().presence == MeshOptionalBlockPresence::Present &&
        (mesh.GetMeshletData().maxVerticesPerMeshlet == 0 ||
         mesh.GetMeshletData().maxPrimitivesPerMeshlet == 0)) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "MeshAsset: present meshlet block has empty execution limits",
                                 duct::ErrorSubsystem::Resource);
    }
    const bool hasSkinning = mesh.HasSkinningData();
    const bool hasMorphTargets = mesh.HasMorphTargetData();
    const bool hasMeshlets = mesh.GetMeshletData().presence == MeshOptionalBlockPresence::Present;
    if (asset.cookProfile == GeometryCookProfile::StaticPbrUncompressed &&
        (hasSkinning || hasMorphTargets)) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "MeshAsset: static cook profile cannot contain deformer data",
                                 duct::ErrorSubsystem::Resource);
    }
    if (asset.cookProfile == GeometryCookProfile::SkinnedPbrUncompressed && !hasSkinning) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "MeshAsset: skinned cook profile requires skinning data",
                                 duct::ErrorSubsystem::Resource);
    }
    if (asset.cookProfile == GeometryCookProfile::DeformerReadyUncompressed && !hasMorphTargets) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "MeshAsset: deformer cook profile requires morph/deformer data",
                                 duct::ErrorSubsystem::Resource);
    }
    if (asset.compatibility == GeometryBackendCompatibility::ForwardTraditionalStaticPbr &&
        (hasSkinning || hasMorphTargets || hasMeshlets)) {
        return Result<void>::Err(
            ErrorCode::InvalidData,
            "MeshAsset: backend compatibility understates geometry requirements",
            duct::ErrorSubsystem::Resource);
    }
    if (asset.compatibility == GeometryBackendCompatibility::RequiresSkinning && !hasSkinning) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "MeshAsset: skinning compatibility requires skinning data",
                                 duct::ErrorSubsystem::Resource);
    }
    if (asset.compatibility == GeometryBackendCompatibility::RequiresMorphTargets &&
        !hasMorphTargets) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "MeshAsset: morph compatibility requires morph data",
                                 duct::ErrorSubsystem::Resource);
    }
    if (asset.compatibility == GeometryBackendCompatibility::MeshletReady && !hasMeshlets) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "MeshAsset: meshlet compatibility requires meshlet data",
                                 duct::ErrorSubsystem::Resource);
    }
    if (hasSkinning) {
        if (asset.skeletonAssetId.IsNull()) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "MeshAsset: skinned mesh is missing skeleton asset id",
                                     duct::ErrorSubsystem::Resource);
        }
        if (asset.jointStream.presence != MeshOptionalBlockPresence::Present ||
            asset.weightStream.presence != MeshOptionalBlockPresence::Present ||
            asset.bindPose.presence != MeshOptionalBlockPresence::Present) {
            return Result<void>::Err(
                ErrorCode::InvalidData,
                "MeshAsset: skinned mesh requires joint, weight, and bind pose blocks",
                duct::ErrorSubsystem::Resource);
        }
        if (asset.jointStream.streamIndex >= mesh.GetVertexStreams().size() ||
            asset.weightStream.streamIndex >= mesh.GetVertexStreams().size()) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "MeshAsset: skinning streams reference missing vertex stream",
                                     duct::ErrorSubsystem::Resource);
        }
        if (asset.jointStream.byteOffset >=
                mesh.GetVertexStreams()[asset.jointStream.streamIndex].stride ||
            asset.weightStream.byteOffset >=
                mesh.GetVertexStreams()[asset.weightStream.streamIndex].stride) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "MeshAsset: skinning stream offset exceeds stride",
                                     duct::ErrorSubsystem::Resource);
        }
        const auto& jointStream = mesh.GetVertexStreams()[asset.jointStream.streamIndex];
        const auto& weightStream = mesh.GetVertexStreams()[asset.weightStream.streamIndex];
        if (jointStream.byteSize <
                static_cast<std::uint64_t>(mesh.GetVertexCount()) * jointStream.stride ||
            weightStream.byteSize <
                static_cast<std::uint64_t>(mesh.GetVertexCount()) * weightStream.stride) {
            return Result<void>::Err(
                ErrorCode::InvalidData,
                "MeshAsset: skinning stream payload is shorter than vertex count",
                duct::ErrorSubsystem::Resource);
        }
        if (asset.jointStream.influenceCount == 0 ||
            asset.jointStream.influenceCount != asset.weightStream.influenceCount) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "MeshAsset: skinning influence counts are invalid",
                                     duct::ErrorSubsystem::Resource);
        }
        if (!HasAttribute(attributes, MeshVertexAttributeSemantic::JointIndices,
                          MeshVertexAttributeFormat::UInt16x4, asset.jointStream.streamIndex,
                          asset.jointStream.byteOffset) ||
            !HasAttribute(attributes, MeshVertexAttributeSemantic::JointWeights,
                          MeshVertexAttributeFormat::UNorm16x4, asset.weightStream.streamIndex,
                          asset.weightStream.byteOffset)) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "MeshAsset: skinned mesh is missing joint/weight attributes",
                                     duct::ErrorSubsystem::Resource);
        }
        if (!std::isfinite(asset.weightStream.normalizationTolerance) ||
            asset.weightStream.normalizationTolerance <= 0.0f) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "MeshAsset: weight normalization tolerance is invalid",
                                     duct::ErrorSubsystem::Resource);
        }
        if (asset.bindPose.jointCount == 0) {
            return Result<void>::Err(ErrorCode::InvalidData, "MeshAsset: bind pose has zero joints",
                                     duct::ErrorSubsystem::Resource);
        }
    }
    const bool hasDeformingGeometry = hasSkinning || hasMorphTargets;
    if (hasDeformingGeometry && (asset.poseBinding.previousPose == PoseStreamOwnership::None ||
                                 asset.poseBinding.currentPose == PoseStreamOwnership::None)) {
        return Result<void>::Err(
            ErrorCode::InvalidData,
            "MeshAsset: deforming geometry requires previous/current pose ownership",
            duct::ErrorSubsystem::Resource);
    }
    if (!hasDeformingGeometry && (asset.poseBinding.previousPose != PoseStreamOwnership::None ||
                                  asset.poseBinding.currentPose != PoseStreamOwnership::None)) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "MeshAsset: pose binding requires deforming geometry data",
                                 duct::ErrorSubsystem::Resource);
    }
    if (hasMorphTargets) {
        if (asset.morphTargets.presence != MeshOptionalBlockPresence::Present ||
            asset.deformerMetadata.presence != MeshOptionalBlockPresence::Present) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "MeshAsset: morph mesh requires target and deformer metadata",
                                     duct::ErrorSubsystem::Resource);
        }
        if (asset.morphTargets.targetCount == 0) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "MeshAsset: morph target count is zero",
                                     duct::ErrorSubsystem::Resource);
        }
        if (asset.morphTargets.streamIndex >= mesh.GetVertexStreams().size()) {
            return Result<void>::Err(
                ErrorCode::InvalidData,
                "MeshAsset: morph target stream references missing vertex stream",
                duct::ErrorSubsystem::Resource);
        }
        const auto& morphStream = mesh.GetVertexStreams()[asset.morphTargets.streamIndex];
        if (morphStream.byteSize < static_cast<std::uint64_t>(mesh.GetVertexCount()) *
                                       asset.morphTargets.targetCount * morphStream.stride) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "MeshAsset: morph target stream payload is too small",
                                     duct::ErrorSubsystem::Resource);
        }
        if (asset.deformerMetadata.hasPositionDeltas &&
            !HasAttributeInStream(attributes, MeshVertexAttributeSemantic::MorphDeltaPosition,
                                  MeshVertexAttributeFormat::Float32x3,
                                  asset.morphTargets.streamIndex)) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "MeshAsset: morph mesh is missing delta position attribute",
                                     duct::ErrorSubsystem::Resource);
        }
        if (asset.deformerMetadata.hasNormalDeltas &&
            !HasAttributeInStream(attributes, MeshVertexAttributeSemantic::MorphDeltaNormal,
                                  MeshVertexAttributeFormat::Float32x3,
                                  asset.morphTargets.streamIndex)) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "MeshAsset: morph mesh is missing delta normal attribute",
                                     duct::ErrorSubsystem::Resource);
        }
        if (asset.deformerMetadata.hasTangentDeltas &&
            !HasAttributeInStream(attributes, MeshVertexAttributeSemantic::MorphDeltaTangent,
                                  MeshVertexAttributeFormat::Float32x4,
                                  asset.morphTargets.streamIndex)) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "MeshAsset: morph mesh is missing delta tangent attribute",
                                     duct::ErrorSubsystem::Resource);
        }
        if (!asset.deformerMetadata.hasPositionDeltas && !asset.deformerMetadata.hasNormalDeltas &&
            !asset.deformerMetadata.hasTangentDeltas) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "MeshAsset: deformer metadata has no delta streams",
                                     duct::ErrorSubsystem::Resource);
        }
    }
    return Result<void>::Ok();
}

auto WriteMeshToBytes(const MeshResource& mesh) -> Result<std::vector<std::byte>> {
    auto validation = ValidateMeshAsset(mesh);
    if (validation.IsErr()) {
        return Result<std::vector<std::byte>>::Err(std::move(validation).TakeError());
    }

    const auto vertexCount = mesh.GetVertexCount();
    const auto indexCount = mesh.GetIndexCount();
    const auto subMeshes = mesh.GetSubMeshes();
    const auto assetSubmeshes = mesh.GetAsset().submeshes;
    const auto lodGroups = mesh.GetLodGroups();
    const auto vertexStreams = mesh.GetVertexStreams();
    const auto vertexAttributes = mesh.GetVertexAttributes();
    std::size_t vertexStreamPayloadBytes = 0;
    for (const auto& stream : vertexStreams) {
        vertexStreamPayloadBytes += mesh.GetVertexStreamBytes(stream.streamIndex).size();
    }
    const std::size_t totalSize = kHeaderSize + vertexStreams.size() * kVertexStreamDescSize +
                                  vertexAttributes.size() * kVertexAttributeDescSize +
                                  kIndexDescSize + assetSubmeshes.size() * kSubmeshDescSize +
                                  lodGroups.size() * kLodGroupSize + kOptionalBlockSize +
                                  vertexStreamPayloadBytes +
                                  static_cast<std::size_t>(indexCount) * sizeof(std::uint32_t);

    std::vector<std::byte> out;
    out.reserve(totalSize);
    WriteU32LE(out, kMagicDMSH);
    WriteU32LE(out, kVersionCurrent);
    WriteU32LE(out, 0);
    WriteU32LE(out, vertexCount);
    WriteU32LE(out, indexCount);
    WriteU32LE(out, static_cast<std::uint32_t>(assetSubmeshes.size()));
    WriteU32LE(out, static_cast<std::uint32_t>(lodGroups.size()));
    WriteU32LE(out, static_cast<std::uint32_t>(vertexStreams.size()));
    WriteU32LE(out, static_cast<std::uint32_t>(vertexAttributes.size()));
    WriteU32LE(out, static_cast<std::uint32_t>(mesh.GetIndexDesc().format));
    WriteU32LE(out, static_cast<std::uint32_t>(mesh.GetIndexDesc().topology));
    WriteU32LE(out, static_cast<std::uint32_t>(mesh.GetAsset().cookProfile));
    WriteU32LE(out, static_cast<std::uint32_t>(mesh.GetAsset().compatibility));
    WriteU32LE(out, 0);
    WriteU32LE(out, 0);
    WriteU32LE(out, 0);

    for (const auto& stream : vertexStreams) {
        WriteU32LE(out, stream.streamIndex);
        WriteU32LE(out, stream.byteOffset);
        WriteU32LE(out, stream.byteSize);
        WriteU32LE(out, stream.stride);
    }
    for (const auto& attribute : vertexAttributes) {
        WriteU32LE(out, static_cast<std::uint32_t>(attribute.semantic));
        WriteU32LE(out, static_cast<std::uint32_t>(attribute.format));
        WriteU32LE(out, attribute.streamIndex);
        WriteU32LE(out, attribute.byteOffset);
    }
    WriteU32LE(out, static_cast<std::uint32_t>(mesh.GetIndexDesc().format));
    WriteU32LE(out, static_cast<std::uint32_t>(mesh.GetIndexDesc().topology));
    WriteU32LE(out, mesh.GetIndexDesc().indexCount);
    WriteU32LE(out, 0);

    for (const auto& sub : assetSubmeshes) {
        WriteU32LE(out, sub.indexOffset);
        WriteU32LE(out, sub.indexCount);
        WriteU32LE(out, sub.materialSlot);
        WriteU32LE(out, sub.lodIndex);
        WriteFloat3LE(out, sub.bounds.aabb.min);
        WriteFloat3LE(out, sub.bounds.aabb.max);
        (void)subMeshes;
    }
    for (const auto& lod : lodGroups) {
        WriteU32LE(out, lod.firstSubmesh);
        WriteU32LE(out, lod.submeshCount);
        WriteFloatLE(out, lod.screenCoverage);
        WriteU32LE(out, 0);
    }

    WriteU32LE(out, static_cast<std::uint32_t>(mesh.GetClusterData().presence));
    WriteU32LE(out, mesh.GetClusterData().clusterCount);
    WriteU32LE(out, static_cast<std::uint32_t>(mesh.GetMeshletData().presence));
    WriteU32LE(out, mesh.GetMeshletData().meshletCount);
    WriteU32LE(out, mesh.GetMeshletData().maxVerticesPerMeshlet);
    WriteU32LE(out, mesh.GetMeshletData().maxPrimitivesPerMeshlet);
    WriteU64LE(out, mesh.GetAsset().skeletonAssetId.hi);
    WriteU64LE(out, mesh.GetAsset().skeletonAssetId.lo);
    WriteU32LE(out, static_cast<std::uint32_t>(mesh.GetAsset().jointStream.presence));
    WriteU32LE(out, mesh.GetAsset().jointStream.streamIndex);
    WriteU32LE(out, mesh.GetAsset().jointStream.byteOffset);
    WriteU32LE(out, mesh.GetAsset().jointStream.influenceCount);
    WriteU32LE(out, static_cast<std::uint32_t>(mesh.GetAsset().weightStream.presence));
    WriteU32LE(out, mesh.GetAsset().weightStream.streamIndex);
    WriteU32LE(out, mesh.GetAsset().weightStream.byteOffset);
    WriteU32LE(out, mesh.GetAsset().weightStream.influenceCount);
    WriteFloatLE(out, mesh.GetAsset().weightStream.normalizationTolerance);
    WriteU32LE(out, static_cast<std::uint32_t>(mesh.GetAsset().bindPose.presence));
    WriteU32LE(out, mesh.GetAsset().bindPose.jointCount);
    WriteU32LE(out, static_cast<std::uint32_t>(mesh.GetAsset().morphTargets.presence));
    WriteU32LE(out, mesh.GetAsset().morphTargets.targetCount);
    WriteU32LE(out, mesh.GetAsset().morphTargets.streamIndex);
    WriteU32LE(out, static_cast<std::uint32_t>(mesh.GetAsset().deformerMetadata.presence));
    std::uint32_t deformerFlags = 0;
    deformerFlags |= mesh.GetAsset().deformerMetadata.hasPositionDeltas ? 1U : 0U;
    deformerFlags |= mesh.GetAsset().deformerMetadata.hasNormalDeltas ? 2U : 0U;
    deformerFlags |= mesh.GetAsset().deformerMetadata.hasTangentDeltas ? 4U : 0U;
    WriteU32LE(out, deformerFlags);
    WriteU32LE(out, static_cast<std::uint32_t>(mesh.GetAsset().poseBinding.previousPose));
    WriteU32LE(out, static_cast<std::uint32_t>(mesh.GetAsset().poseBinding.currentPose));
    WriteU32LE(out, 0);
    WriteU32LE(out, 0);
    WriteU32LE(out, 0);
    WriteU32LE(out, 0);

    for (const auto& stream : vertexStreams) {
        const auto vertexBytes = mesh.GetVertexStreamBytes(stream.streamIndex);
        out.insert(out.end(), vertexBytes.begin(), vertexBytes.end());
    }
    for (auto idx : mesh.GetIndices()) {
        WriteU32LE(out, idx);
    }

    return Result<std::vector<std::byte>>::Ok(std::move(out));
}

static auto LoadLegacyStaticPbrMeshBytes(std::span<const std::byte> data) -> Result<MeshResource> {
    if (data.size() < kLegacyHeaderSize) {
        return Result<MeshResource>::Err(ErrorCode::InvalidData, "Legacy ductmesh header too small",
                                         duct::ErrorSubsystem::Resource);
    }
    const std::byte* ptr = data.data() + 8;
    const std::uint32_t flags = ReadU32LE(ptr);
    ptr += 4;
    if (flags != 0) {
        return Result<MeshResource>::Err(ErrorCode::InvalidData,
                                         "Legacy ductmesh has non-zero flags",
                                         duct::ErrorSubsystem::Resource);
    }
    const std::uint32_t vertexCount = ReadU32LE(ptr);
    ptr += 4;
    const std::uint32_t indexCount = ReadU32LE(ptr);
    ptr += 4;
    const std::uint32_t subMeshCount = ReadU32LE(ptr);
    ptr += 4;
    if (ReadU32LE(ptr) != 0 || ReadU32LE(ptr + 4) != 0) {
        return Result<MeshResource>::Err(ErrorCode::InvalidData,
                                         "Legacy ductmesh has non-zero reserved bytes",
                                         duct::ErrorSubsystem::Resource);
    }
    ptr += 8;
    const std::size_t expectedSize =
        kLegacyHeaderSize + static_cast<std::size_t>(vertexCount) * sizeof(StaticMeshVertex) +
        static_cast<std::size_t>(indexCount) * sizeof(std::uint32_t) +
        static_cast<std::size_t>(subMeshCount) * 12U + kAABBSize;
    if (data.size() != expectedSize) {
        return Result<MeshResource>::Err(ErrorCode::InvalidData, "Legacy ductmesh size mismatch",
                                         duct::ErrorSubsystem::Resource);
    }

    std::vector<StaticMeshVertex> vertices;
    vertices.reserve(vertexCount);
    for (std::uint32_t i = 0; i < vertexCount; ++i) {
        StaticMeshVertex v;
        v.position = ReadFloat3LE(ptr);
        ptr += 12;
        v.normal = ReadFloat3LE(ptr);
        ptr += 12;
        v.texCoord0 = ReadFloat2LE(ptr);
        ptr += 8;
        v.tangent = ReadFloat4LE(ptr);
        ptr += 16;
        vertices.push_back(v);
    }

    std::vector<std::uint32_t> indices;
    indices.reserve(indexCount);
    for (std::uint32_t i = 0; i < indexCount; ++i) {
        indices.push_back(ReadU32LE(ptr));
        ptr += 4;
    }

    std::vector<MeshResource::SubMesh> subMeshes;
    subMeshes.reserve(subMeshCount);
    for (std::uint32_t i = 0; i < subMeshCount; ++i) {
        MeshResource::SubMesh sub;
        sub.indexOffset = ReadU32LE(ptr);
        ptr += 4;
        sub.indexCount = ReadU32LE(ptr);
        ptr += 4;
        sub.materialSlot = ReadU32LE(ptr);
        ptr += 4;
        subMeshes.push_back(sub);
    }

    const duct::math::AABB bounds{ReadFloat3LE(ptr), ReadFloat3LE(ptr + 12)};
    MeshResource mesh(std::move(vertices), std::move(indices), bounds, std::move(subMeshes));
    auto validation = ValidateMeshAsset(mesh);
    if (validation.IsErr()) {
        return Result<MeshResource>::Err(std::move(validation).TakeError());
    }
    return Result<MeshResource>::Ok(std::move(mesh));
}

auto MigrateLegacyStaticPbrMeshBytesForCook(std::span<const std::byte> data)
    -> Result<std::vector<std::byte>> {
    if (data.size() < 8) {
        return Result<std::vector<std::byte>>::Err(ErrorCode::InvalidData,
                                                   "Legacy ductmesh data too small",
                                                   duct::ErrorSubsystem::Resource);
    }
    if (ReadU32LE(data.data()) != kMagicDMSH ||
        ReadU32LE(data.data() + 4) != kVersionLegacyStaticPbr) {
        return Result<std::vector<std::byte>>::Err(
            ErrorCode::InvalidData, "Cook migration accepts only legacy DMSH v1 StaticPBR input",
            duct::ErrorSubsystem::Resource);
    }
    auto legacy = LoadLegacyStaticPbrMeshBytes(data);
    if (legacy.IsErr()) {
        return Result<std::vector<std::byte>>::Err(std::move(legacy).TakeError());
    }
    return WriteMeshToBytes(legacy.Unwrap());
}

} // namespace duct::resource

auto duct::resource::ResourceTraits<duct::resource::MeshResource>::LoadFromBytes(
    std::span<const std::byte> data) -> duct::Result<duct::resource::MeshResource> {
    using namespace duct::resource;

    if (data.size() < kHeaderSize) {
        return duct::Result<MeshResource>::Err(duct::ErrorCode::InvalidData,
                                               "Data too small for DMSH v2 header",
                                               duct::ErrorSubsystem::Resource);
    }
    const std::byte* ptr = data.data();
    if (ReadU32LE(ptr) != kMagicDMSH) {
        return duct::Result<MeshResource>::Err(duct::ErrorCode::InvalidData, "Bad DMSH magic",
                                               duct::ErrorSubsystem::Resource);
    }
    ptr += 4;
    const std::uint32_t version = ReadU32LE(ptr);
    if (version != kVersionCurrent) {
        return duct::Result<MeshResource>::Err(
            duct::ErrorCode::InvalidData,
            "Unsupported DMSH runtime version: " + std::to_string(version) +
                "; run the mesh cook/migration path before runtime load",
            duct::ErrorSubsystem::Resource);
    }
    ptr += 4;
    if (ReadU32LE(ptr) != 0) {
        return duct::Result<MeshResource>::Err(
            duct::ErrorCode::InvalidData, "DMSH v2 non-zero flags", duct::ErrorSubsystem::Resource);
    }
    ptr += 4;
    const std::uint32_t vertexCount = ReadU32LE(ptr);
    ptr += 4;
    const std::uint32_t indexCount = ReadU32LE(ptr);
    ptr += 4;
    const std::uint32_t subMeshCount = ReadU32LE(ptr);
    ptr += 4;
    const std::uint32_t lodCount = ReadU32LE(ptr);
    ptr += 4;
    const std::uint32_t vertexStreamCount = ReadU32LE(ptr);
    ptr += 4;
    const std::uint32_t attributeCount = ReadU32LE(ptr);
    ptr += 4;
    const auto indexFormat = static_cast<MeshIndexFormat>(ReadU32LE(ptr));
    ptr += 4;
    const auto topology = static_cast<MeshPrimitiveTopology>(ReadU32LE(ptr));
    ptr += 4;
    const auto cookProfile = static_cast<GeometryCookProfile>(ReadU32LE(ptr));
    ptr += 4;
    const auto compatibility = static_cast<GeometryBackendCompatibility>(ReadU32LE(ptr));
    ptr += 4;
    if (ReadU32LE(ptr) != 0 || ReadU32LE(ptr + 4) != 0 || ReadU32LE(ptr + 8) != 0) {
        return duct::Result<MeshResource>::Err(duct::ErrorCode::InvalidData,
                                               "DMSH v2 non-zero reserved header fields",
                                               duct::ErrorSubsystem::Resource);
    }
    ptr += 12;

    const std::size_t descriptorBytes =
        static_cast<std::size_t>(vertexStreamCount) * kVertexStreamDescSize +
        static_cast<std::size_t>(attributeCount) * kVertexAttributeDescSize + kIndexDescSize +
        static_cast<std::size_t>(subMeshCount) * kSubmeshDescSize +
        static_cast<std::size_t>(lodCount) * kLodGroupSize + kOptionalBlockSize;
    const std::size_t descriptorEnd = kHeaderSize + descriptorBytes;
    if (data.size() < descriptorEnd) {
        return duct::Result<MeshResource>::Err(duct::ErrorCode::InvalidData,
                                               "DMSH v2 descriptor section truncated",
                                               duct::ErrorSubsystem::Resource);
    }

    std::vector<MeshVertexStreamDesc> streams;
    streams.reserve(vertexStreamCount);
    for (std::uint32_t i = 0; i < vertexStreamCount; ++i) {
        streams.push_back(MeshVertexStreamDesc{
            ReadU32LE(ptr),
            ReadU32LE(ptr + 4),
            ReadU32LE(ptr + 8),
            ReadU32LE(ptr + 12),
        });
        ptr += 16;
    }

    std::vector<MeshVertexAttributeDesc> attributes;
    attributes.reserve(attributeCount);
    for (std::uint32_t i = 0; i < attributeCount; ++i) {
        attributes.push_back(MeshVertexAttributeDesc{
            static_cast<MeshVertexAttributeSemantic>(ReadU32LE(ptr)),
            static_cast<MeshVertexAttributeFormat>(ReadU32LE(ptr + 4)),
            ReadU32LE(ptr + 8),
            ReadU32LE(ptr + 12),
        });
        ptr += 16;
    }

    const MeshIndexDesc indexDesc{
        static_cast<MeshIndexFormat>(ReadU32LE(ptr)),
        static_cast<MeshPrimitiveTopology>(ReadU32LE(ptr + 4)),
        ReadU32LE(ptr + 8),
    };
    ptr += 16;
    if (indexDesc.format != indexFormat || indexDesc.topology != topology ||
        indexDesc.indexCount != indexCount) {
        return duct::Result<MeshResource>::Err(duct::ErrorCode::InvalidData,
                                               "DMSH v2 index descriptor mismatch",
                                               duct::ErrorSubsystem::Resource);
    }

    std::vector<MeshSubmeshDesc> assetSubmeshes;
    std::vector<MeshResource::SubMesh> subMeshes;
    assetSubmeshes.reserve(subMeshCount);
    subMeshes.reserve(subMeshCount);
    for (std::uint32_t i = 0; i < subMeshCount; ++i) {
        MeshSubmeshDesc sub;
        sub.indexOffset = ReadU32LE(ptr);
        sub.indexCount = ReadU32LE(ptr + 4);
        sub.materialSlot = ReadU32LE(ptr + 8);
        sub.lodIndex = ReadU32LE(ptr + 12);
        sub.bounds.aabb = {ReadFloat3LE(ptr + 16), ReadFloat3LE(ptr + 28)};
        ptr += 40;
        assetSubmeshes.push_back(sub);
        subMeshes.push_back(
            MeshResource::SubMesh{sub.indexOffset, sub.indexCount, sub.materialSlot});
    }

    std::vector<MeshLodGroup> lodGroups;
    lodGroups.reserve(lodCount);
    for (std::uint32_t i = 0; i < lodCount; ++i) {
        lodGroups.push_back(MeshLodGroup{ReadU32LE(ptr), ReadU32LE(ptr + 4), ReadFloatLE(ptr + 8)});
        ptr += 16;
    }

    MeshClusterData clusterData{static_cast<MeshOptionalBlockPresence>(ReadU32LE(ptr)),
                                ReadU32LE(ptr + 4)};
    MeshletData meshletData{static_cast<MeshOptionalBlockPresence>(ReadU32LE(ptr + 8)),
                            ReadU32LE(ptr + 12), ReadU32LE(ptr + 16), ReadU32LE(ptr + 20)};
    const SkeletonAssetId skeletonAssetId{ReadU64LE(ptr + 24), ReadU64LE(ptr + 32)};
    const MeshJointStreamDesc jointStream{
        static_cast<MeshOptionalBlockPresence>(ReadU32LE(ptr + 40)),
        ReadU32LE(ptr + 44),
        ReadU32LE(ptr + 48),
        ReadU32LE(ptr + 52),
    };
    const MeshWeightStreamDesc weightStream{
        static_cast<MeshOptionalBlockPresence>(ReadU32LE(ptr + 56)),
        ReadU32LE(ptr + 60),
        ReadU32LE(ptr + 64),
        ReadU32LE(ptr + 68),
        ReadFloatLE(ptr + 72),
    };
    const BindPoseReference bindPose{
        static_cast<MeshOptionalBlockPresence>(ReadU32LE(ptr + 76)),
        ReadU32LE(ptr + 80),
    };
    const MorphTargetStreamDesc morphTargets{
        static_cast<MeshOptionalBlockPresence>(ReadU32LE(ptr + 84)),
        ReadU32LE(ptr + 88),
        ReadU32LE(ptr + 92),
    };
    const auto deformerFlags = ReadU32LE(ptr + 100);
    const DeformerStreamMetadata deformerMetadata{
        static_cast<MeshOptionalBlockPresence>(ReadU32LE(ptr + 96)),
        (deformerFlags & 1U) != 0,
        (deformerFlags & 2U) != 0,
        (deformerFlags & 4U) != 0,
    };
    const PreviousCurrentPoseBinding poseBinding{
        static_cast<PoseStreamOwnership>(ReadU32LE(ptr + 104)),
        static_cast<PoseStreamOwnership>(ReadU32LE(ptr + 108)),
    };
    if (ReadU32LE(ptr + 112) != 0 || ReadU32LE(ptr + 116) != 0 || ReadU32LE(ptr + 120) != 0 ||
        ReadU32LE(ptr + 124) != 0) {
        return duct::Result<MeshResource>::Err(duct::ErrorCode::InvalidData,
                                               "DMSH v2 non-zero optional reserved fields",
                                               duct::ErrorSubsystem::Resource);
    }
    ptr += kOptionalBlockSize;

    std::size_t vertexStreamPayloadBytes = 0;
    for (const auto& stream : streams) {
        vertexStreamPayloadBytes += stream.byteSize;
    }
    const std::size_t payloadBytes =
        vertexStreamPayloadBytes + static_cast<std::size_t>(indexCount) * sizeof(std::uint32_t);
    const std::size_t expectedSize = descriptorEnd + payloadBytes;
    if (data.size() != expectedSize) {
        return duct::Result<MeshResource>::Err(
            duct::ErrorCode::InvalidData, "DMSH v2 size mismatch", duct::ErrorSubsystem::Resource);
    }

    std::vector<std::vector<std::byte>> vertexStreamPayloads;
    vertexStreamPayloads.reserve(vertexStreamCount);
    for (const auto& stream : streams) {
        std::vector<std::byte> payload;
        payload.reserve(stream.byteSize);
        payload.insert(payload.end(), ptr, ptr + stream.byteSize);
        ptr += stream.byteSize;
        vertexStreamPayloads.push_back(std::move(payload));
    }
    if (vertexStreamPayloads.empty()) {
        return duct::Result<MeshResource>::Err(duct::ErrorCode::InvalidData,
                                               "DMSH v2 has no vertex stream payload",
                                               duct::ErrorSubsystem::Resource);
    }
    if (vertexStreamPayloads.front().size() !=
        static_cast<std::size_t>(vertexCount) * sizeof(StaticMeshVertex)) {
        return duct::Result<MeshResource>::Err(duct::ErrorCode::InvalidData,
                                               "DMSH v2 StaticPBR payload size mismatch",
                                               duct::ErrorSubsystem::Resource);
    }

    std::vector<StaticMeshVertex> vertices;
    vertices.reserve(vertexCount);
    for (std::uint32_t i = 0; i < vertexCount; ++i) {
        StaticMeshVertex v;
        std::memcpy(&v, vertexStreamPayloads.front().data() + i * sizeof(v), sizeof(v));
        vertices.push_back(v);
    }
    std::vector<std::uint32_t> indices;
    indices.reserve(indexCount);
    for (std::uint32_t i = 0; i < indexCount; ++i) {
        indices.push_back(ReadU32LE(ptr));
        ptr += 4;
    }

    const duct::math::AABB bounds =
        assetSubmeshes.empty() ? ComputeAABB(vertices) : assetSubmeshes.front().bounds.aabb;
    MeshResource mesh(std::move(vertices), std::move(indices), bounds, std::move(subMeshes));
    mesh.asset_.vertexStreams = std::move(streams);
    mesh.asset_.vertexAttributes = std::move(attributes);
    mesh.asset_.indexDesc = indexDesc;
    mesh.asset_.submeshes = std::move(assetSubmeshes);
    mesh.asset_.lodGroups = std::move(lodGroups);
    mesh.asset_.clusterData = clusterData;
    mesh.asset_.meshletData = meshletData;
    mesh.asset_.skeletonAssetId = skeletonAssetId;
    mesh.asset_.jointStream = jointStream;
    mesh.asset_.weightStream = weightStream;
    mesh.asset_.bindPose = bindPose;
    mesh.asset_.morphTargets = morphTargets;
    mesh.asset_.deformerMetadata = deformerMetadata;
    mesh.asset_.poseBinding = poseBinding;
    mesh.asset_.cookProfile = cookProfile;
    mesh.asset_.compatibility = compatibility;
    mesh.vertexStreamPayloads_ = std::move(vertexStreamPayloads);

    auto validation = ValidateMeshAsset(mesh);
    if (validation.IsErr()) {
        return duct::Result<MeshResource>::Err(std::move(validation).TakeError());
    }
    return duct::Result<MeshResource>::Ok(std::move(mesh));
}
