#include "engine/resource/resource_types/mesh_resource.h"
#include "engine/core/error/assert.h"
#include "engine/core/error/result.h"

#include <bit>
#include <cmath>
#include <cstring>
#include <limits>
#include <string>

namespace {

static_assert(std::endian::native == std::endian::little,
              "ductmesh v0 requires little-endian platform");

// --- Little-endian write helpers ---

void WriteU32LE(std::vector<std::byte>& out, std::uint32_t value) {
    out.push_back(static_cast<std::byte>(value & 0xFFU));
    out.push_back(static_cast<std::byte>((value >> 8) & 0xFFU));
    out.push_back(static_cast<std::byte>((value >> 16) & 0xFFU));
    out.push_back(static_cast<std::byte>((value >> 24) & 0xFFU));
}

void WriteFloatLE(std::vector<std::byte>& out, float value) {
    std::uint32_t bits;
    std::memcpy(&bits, &value, sizeof(bits));
    WriteU32LE(out, bits);
}

void WriteFloat2LE(std::vector<std::byte>& out, const duct::math::float2& v) {
    WriteFloatLE(out, v.x);
    WriteFloatLE(out, v.y);
}

void WriteFloat3LE(std::vector<std::byte>& out, const duct::math::float3& v) {
    WriteFloatLE(out, v.x);
    WriteFloatLE(out, v.y);
    WriteFloatLE(out, v.z);
}

void WriteFloat4LE(std::vector<std::byte>& out, const duct::math::float4& v) {
    WriteFloatLE(out, v.x);
    WriteFloatLE(out, v.y);
    WriteFloatLE(out, v.z);
    WriteFloatLE(out, v.w);
}

// --- Little-endian read helpers ---

std::uint32_t ReadU32LE(const std::byte* data) {
    return static_cast<std::uint32_t>(data[0]) |
           (static_cast<std::uint32_t>(data[1]) << 8) |
           (static_cast<std::uint32_t>(data[2]) << 16) |
           (static_cast<std::uint32_t>(data[3]) << 24);
}

float ReadFloatLE(const std::byte* data) {
    std::uint32_t bits = ReadU32LE(data);
    float value;
    std::memcpy(&value, &bits, sizeof(value));
    return value;
}

duct::math::float2 ReadFloat2LE(const std::byte* data) {
    return {ReadFloatLE(data), ReadFloatLE(data + 4)};
}

duct::math::float3 ReadFloat3LE(const std::byte* data) {
    return {ReadFloatLE(data), ReadFloatLE(data + 4), ReadFloatLE(data + 8)};
}

duct::math::float4 ReadFloat4LE(const std::byte* data) {
    return {ReadFloatLE(data), ReadFloatLE(data + 4), ReadFloatLE(data + 8),
            ReadFloatLE(data + 12)};
}

// --- Validation helpers ---

bool VertexFieldsFinite(const duct::resource::StaticMeshVertex& v) {
    return std::isfinite(v.position.x) && std::isfinite(v.position.y) &&
           std::isfinite(v.position.z) && std::isfinite(v.normal.x) &&
           std::isfinite(v.normal.y) && std::isfinite(v.normal.z) &&
           std::isfinite(v.texCoord0.x) && std::isfinite(v.texCoord0.y) &&
           std::isfinite(v.tangent.x) && std::isfinite(v.tangent.y) &&
           std::isfinite(v.tangent.z) && std::isfinite(v.tangent.w);
}

bool AABBValid(const duct::math::AABB& bb) {
    return bb.min.x <= bb.max.x && bb.min.y <= bb.max.y && bb.min.z <= bb.max.z;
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

std::string ValidateSubMeshesRuntime(
    std::span<const duct::resource::MeshResource::SubMesh> subMeshes,
    std::uint32_t indexCount) {
    if (subMeshes.empty()) {
        return {};
    }
    for (std::size_t i = 0; i < subMeshes.size(); ++i) {
        const auto& sub = subMeshes[i];
        if (sub.indexCount == 0) {
            return "SubMesh " + std::to_string(i) + " has zero index count";
        }
        if (sub.indexCount % 3 != 0) {
            return "SubMesh " + std::to_string(i) + " index count is not a multiple of 3";
        }
        std::uint64_t end = static_cast<std::uint64_t>(sub.indexOffset) + sub.indexCount;
        if (end > indexCount) {
            return "SubMesh " + std::to_string(i) + " range exceeds index buffer bounds";
        }
        if (i == 0 && sub.indexOffset != 0) {
            return "SubMesh 0 does not start at offset 0";
        }
        if (i > 0) {
            const auto& prev = subMeshes[i - 1];
            std::uint64_t prevEnd =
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
    std::uint64_t lastEnd = static_cast<std::uint64_t>(last.indexOffset) + last.indexCount;
    if (lastEnd != indexCount) {
        return "SubMeshes do not cover the entire index buffer (last end " +
               std::to_string(lastEnd) + " != indexCount " + std::to_string(indexCount) + ")";
    }
    return {};
}

} // namespace

namespace duct::resource {

static constexpr std::uint32_t kMagicDMSH = 0x48534D44; // "DMSH" in LE
static constexpr std::uint32_t kVersionV0 = 1;
static constexpr std::size_t kHeaderSize = 32;
static constexpr std::size_t kAABBSize = 24;

// Helper: compute AABB from vertices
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

// Validate SubMesh ranges via DUCT_ASSERT
static void ValidateSubMeshes([[maybe_unused]] std::span<const std::uint32_t> indices,
                              std::span<const MeshResource::SubMesh> subMeshes) {
    for (const auto& sub : subMeshes) {
        [[maybe_unused]] const std::size_t end =
            static_cast<std::size_t>(sub.indexOffset) + sub.indexCount;
        DUCT_ASSERT(end <= indices.size(), "SubMesh range exceeds index buffer bounds");
    }
}

MeshResource::MeshResource() : ResourceBase(ResourceTypeHash("duct.resource.MeshResource")) {}

MeshResource::MeshResource(std::vector<StaticMeshVertex> vertices,
                           std::vector<std::uint32_t> indices, std::vector<SubMesh> subMeshes)
    : ResourceBase(ResourceTypeHash("duct.resource.MeshResource")), vertices_(std::move(vertices)),
      indices_(std::move(indices)), subMeshes_(std::move(subMeshes)) {
    boundingBox_ = ComputeAABB(vertices_);
    if (!subMeshes_.empty()) {
        DUCT_ASSERT(!indices_.empty(), "SubMeshes require an index buffer");
        ValidateSubMeshes(indices_, subMeshes_);
    }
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
}

auto MeshResource::GetFormat() const noexcept -> MeshVertexFormat { return format_; }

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

auto MeshResource::HasIndices() const noexcept -> bool { return !indices_.empty(); }

auto WriteMeshToBytes(const MeshResource& mesh) -> Result<std::vector<std::byte>> {
    auto vertexCount = mesh.GetVertexCount();
    if (vertexCount == 0) {
        return Result<std::vector<std::byte>>::Err(ErrorCode::InvalidData,
                                                   "Mesh has zero vertices");
    }

    auto indexCount = mesh.GetIndexCount();
    if (indexCount == 0) {
        return Result<std::vector<std::byte>>::Err(ErrorCode::InvalidData,
                                                   "Mesh has zero indices");
    }
    if (indexCount % 3 != 0) {
        return Result<std::vector<std::byte>>::Err(
            ErrorCode::InvalidData,
            "Index count " + std::to_string(indexCount) + " is not a multiple of 3");
    }

    auto subMeshes = mesh.GetSubMeshes();
    if (!subMeshes.empty()) {
        auto subErr = ValidateSubMeshesRuntime(subMeshes, indexCount);
        if (!subErr.empty()) {
            return Result<std::vector<std::byte>>::Err(ErrorCode::InvalidData,
                                                       std::move(subErr));
        }
    }

    auto vertices = mesh.GetVertices();
    for (std::size_t i = 0; i < vertices.size(); ++i) {
        if (!VertexFieldsFinite(vertices[i])) {
            return Result<std::vector<std::byte>>::Err(
                ErrorCode::InvalidData,
                "Vertex " + std::to_string(i) + " contains non-finite values");
        }
    }

    const auto& bb = mesh.GetBoundingBox();
    if (!AABBValid(bb)) {
        return Result<std::vector<std::byte>>::Err(ErrorCode::InvalidData,
                                                   "AABB min > max component-wise");
    }
    if (!AABBContainsAllPositions(bb, vertices)) {
        return Result<std::vector<std::byte>>::Err(
            ErrorCode::InvalidData, "AABB does not contain all vertex positions");
    }

    std::size_t totalSize =
        kHeaderSize + static_cast<std::size_t>(vertexCount) * sizeof(StaticMeshVertex) +
        static_cast<std::size_t>(indexCount) * sizeof(std::uint32_t) + subMeshes.size() * 12 +
        kAABBSize;

    std::vector<std::byte> out;
    out.reserve(totalSize);

    // Header
    WriteU32LE(out, kMagicDMSH);
    WriteU32LE(out, kVersionV0);
    WriteU32LE(out, 0); // flags
    WriteU32LE(out, vertexCount);
    WriteU32LE(out, indexCount);
    WriteU32LE(out, static_cast<std::uint32_t>(subMeshes.size()));
    WriteU32LE(out, 0); // reserved
    WriteU32LE(out, 0); // reserved

    // Vertex data
    for (const auto& v : vertices) {
        WriteFloat3LE(out, v.position);
        WriteFloat3LE(out, v.normal);
        WriteFloat2LE(out, v.texCoord0);
        WriteFloat4LE(out, v.tangent);
    }

    // Index data
    for (auto idx : mesh.GetIndices()) {
        WriteU32LE(out, idx);
    }

    // SubMesh data
    for (const auto& sub : subMeshes) {
        WriteU32LE(out, sub.indexOffset);
        WriteU32LE(out, sub.indexCount);
        WriteU32LE(out, sub.materialSlot);
    }

    // AABB
    WriteFloat3LE(out, bb.min);
    WriteFloat3LE(out, bb.max);

    return Result<std::vector<std::byte>>::Ok(std::move(out));
}

} // namespace duct::resource

auto duct::resource::ResourceTraits<duct::resource::MeshResource>::LoadFromBytes(
    std::span<const std::byte> data) -> duct::Result<duct::resource::MeshResource> {

    using namespace duct::resource;

    if (data.size() < kHeaderSize) {
        return duct::Result<MeshResource>::Err(
            duct::ErrorCode::InvalidData,
            "Data too small for header (got " + std::to_string(data.size()) +
                " bytes, need >= " + std::to_string(kHeaderSize) + ")");
    }

    const std::byte* ptr = data.data();

    std::uint32_t magic = ReadU32LE(ptr);
    if (magic != kMagicDMSH) {
        return duct::Result<MeshResource>::Err(
            duct::ErrorCode::InvalidData,
            "Bad magic: expected 0x" + std::to_string(kMagicDMSH) + " (DMSH), got 0x" +
                std::to_string(magic));
    }
    ptr += 4;

    std::uint32_t version = ReadU32LE(ptr);
    if (version != kVersionV0) {
        return duct::Result<MeshResource>::Err(
            duct::ErrorCode::InvalidData,
            "Unsupported version: " + std::to_string(version) + ", expected " +
                std::to_string(kVersionV0));
    }
    ptr += 4;

    std::uint32_t flags = ReadU32LE(ptr);
    if (flags != 0) {
        return duct::Result<MeshResource>::Err(duct::ErrorCode::InvalidData,
                                               "Non-zero flags: " + std::to_string(flags));
    }
    ptr += 4;

    std::uint32_t vertexCount = ReadU32LE(ptr);
    if (vertexCount == 0) {
        return duct::Result<MeshResource>::Err(duct::ErrorCode::InvalidData, "Zero vertex count");
    }
    ptr += 4;

    std::uint32_t indexCount = ReadU32LE(ptr);
    if (indexCount == 0) {
        return duct::Result<MeshResource>::Err(duct::ErrorCode::InvalidData, "Zero index count");
    }
    if (indexCount % 3 != 0) {
        return duct::Result<MeshResource>::Err(
            duct::ErrorCode::InvalidData,
            "Index count " + std::to_string(indexCount) + " is not a multiple of 3");
    }
    ptr += 4;

    std::uint32_t subMeshCount = ReadU32LE(ptr);
    ptr += 4;

    std::uint32_t reserved0 = ReadU32LE(ptr);
    std::uint32_t reserved1 = ReadU32LE(ptr + 4);
    if (reserved0 != 0 || reserved1 != 0) {
        return duct::Result<MeshResource>::Err(duct::ErrorCode::InvalidData,
                                               "Non-zero reserved bytes");
    }
    ptr += 8;

    std::size_t expectedSize =
        kHeaderSize + static_cast<std::size_t>(vertexCount) * sizeof(StaticMeshVertex) +
        static_cast<std::size_t>(indexCount) * sizeof(std::uint32_t) +
        static_cast<std::size_t>(subMeshCount) * 12 + kAABBSize;

    if (data.size() != expectedSize) {
        return duct::Result<MeshResource>::Err(
            duct::ErrorCode::InvalidData,
            "Size mismatch: have " + std::to_string(data.size()) + " bytes, expected " +
                std::to_string(expectedSize) + " bytes");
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

        if (!VertexFieldsFinite(v)) {
            return duct::Result<MeshResource>::Err(
                duct::ErrorCode::InvalidData,
                "Vertex " + std::to_string(i) + " contains non-finite values");
        }
        vertices.push_back(v);
    }

    std::vector<std::uint32_t> indices;
    indices.reserve(indexCount);
    for (std::uint32_t i = 0; i < indexCount; ++i) {
        std::uint32_t idx = ReadU32LE(ptr);
        ptr += 4;
        if (idx >= vertexCount) {
            return duct::Result<MeshResource>::Err(
                duct::ErrorCode::InvalidData,
                "Index " + std::to_string(i) + " value " + std::to_string(idx) +
                    " is out of bounds (vertexCount=" + std::to_string(vertexCount) + ")");
        }
        indices.push_back(idx);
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

    if (!subMeshes.empty()) {
        auto subErr = ValidateSubMeshesRuntime(subMeshes, indexCount);
        if (!subErr.empty()) {
            return duct::Result<MeshResource>::Err(duct::ErrorCode::InvalidData,
                                                    std::move(subErr));
        }
    }

    duct::math::float3 aabbMin = ReadFloat3LE(ptr);
    ptr += 12;
    duct::math::float3 aabbMax = ReadFloat3LE(ptr);
    ptr += 12;

    duct::math::AABB aabb{aabbMin, aabbMax};
    if (!AABBValid(aabb)) {
        return duct::Result<MeshResource>::Err(duct::ErrorCode::InvalidData,
                                               "AABB min > max component-wise");
    }
    if (!AABBContainsAllPositions(aabb, vertices)) {
        return duct::Result<MeshResource>::Err(duct::ErrorCode::InvalidData,
                                               "AABB does not contain all vertex positions");
    }

    return duct::Result<MeshResource>::Ok(
        MeshResource(std::move(vertices), std::move(indices), aabb, std::move(subMeshes)));
}
