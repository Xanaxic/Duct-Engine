#include "engine/resource/resource_types/mesh_resource.h"

#include <algorithm>
#include <cstdint>
#include <gtest/gtest.h>
#include <span>
#include <vector>

namespace {

[[nodiscard]] auto MakeTriangleMesh() -> duct::resource::MeshResource {
    using duct::resource::StaticMeshVertex;
    return duct::resource::MeshResource(
        std::vector<StaticMeshVertex>{
            {{0.0f, 0.0f, 0.0f}, {0.0f, 0.0f, 1.0f}, {0.0f, 0.0f}, {1.0f, 0.0f, 0.0f, 1.0f}},
            {{1.0f, 0.0f, 0.0f}, {0.0f, 0.0f, 1.0f}, {1.0f, 0.0f}, {1.0f, 0.0f, 0.0f, 1.0f}},
            {{0.0f, 1.0f, 0.0f}, {0.0f, 0.0f, 1.0f}, {0.5f, 1.0f}, {1.0f, 0.0f, 0.0f, 1.0f}},
        },
        std::vector<std::uint32_t>{0, 1, 2});
}

[[nodiscard]] auto ReadU32LE(std::span<const std::byte> bytes, std::size_t offset)
    -> std::uint32_t {
    return static_cast<std::uint32_t>(bytes[offset]) |
           (static_cast<std::uint32_t>(bytes[offset + 1]) << 8U) |
           (static_cast<std::uint32_t>(bytes[offset + 2]) << 16U) |
           (static_cast<std::uint32_t>(bytes[offset + 3]) << 24U);
}

} // namespace

TEST(GeometryGolden, DuctMeshV3StaticTriangleLayoutIsStable) {
    const auto mesh = MakeTriangleMesh();
    auto bytesResult = duct::resource::WriteMeshToBytes(mesh);
    ASSERT_TRUE(bytesResult.IsOk()) << bytesResult.GetError().Message();
    const auto& bytes = bytesResult.Unwrap();

    constexpr std::size_t kHeaderSize = 88;
    constexpr std::size_t kStreamDescOffset = kHeaderSize;
    constexpr std::size_t kAttributeDescOffset = kStreamDescOffset + 16;
    constexpr std::size_t kIndexDescOffset = kAttributeDescOffset + 6 * 16;
    constexpr std::size_t kSubmeshOffset = kIndexDescOffset + 16;
    constexpr std::size_t kLodOffset = kSubmeshOffset + 40;
    constexpr std::size_t kOptionalOffset = kLodOffset + 16;
    constexpr std::size_t kVertexPayloadOffset = kOptionalOffset + 128;
    constexpr std::size_t kIndexPayloadOffset =
        kVertexPayloadOffset + 3 * sizeof(duct::resource::StaticMeshVertex);

    EXPECT_EQ(sizeof(duct::resource::StaticMeshVertex), 72U);
    ASSERT_EQ(bytes.size(), kIndexPayloadOffset + 3 * sizeof(std::uint32_t));
    EXPECT_EQ(ReadU32LE(bytes, 0), 0x48534D44U);
    EXPECT_EQ(ReadU32LE(bytes, 4), 3U);
    EXPECT_EQ(ReadU32LE(bytes, 12), 3U);
    EXPECT_EQ(ReadU32LE(bytes, 16), 3U);
    EXPECT_EQ(ReadU32LE(bytes, 20), 1U);
    EXPECT_EQ(ReadU32LE(bytes, 24), 1U);
    EXPECT_EQ(ReadU32LE(bytes, 28), 1U);
    EXPECT_EQ(ReadU32LE(bytes, 32), 6U);
    EXPECT_EQ(ReadU32LE(bytes, 40), 0U);
    EXPECT_EQ(ReadU32LE(bytes, 44), 0U);
    EXPECT_EQ(ReadU32LE(bytes, 48), 0U);

    EXPECT_EQ(ReadU32LE(bytes, 64), 0U);
    EXPECT_EQ(ReadU32LE(bytes, 68), 0U);
    EXPECT_EQ(ReadU32LE(bytes, 72), 0U);
    EXPECT_EQ(ReadU32LE(bytes, 76), 0x3F800000U);
    EXPECT_EQ(ReadU32LE(bytes, 80), 0x3F800000U);
    EXPECT_EQ(ReadU32LE(bytes, 84), 0U);

    EXPECT_EQ(ReadU32LE(bytes, kStreamDescOffset), 0U);
    EXPECT_EQ(ReadU32LE(bytes, kStreamDescOffset + 4), 0U);
    EXPECT_EQ(ReadU32LE(bytes, kStreamDescOffset + 8),
              3U * sizeof(duct::resource::StaticMeshVertex));
    EXPECT_EQ(ReadU32LE(bytes, kStreamDescOffset + 12), sizeof(duct::resource::StaticMeshVertex));

    const auto vertexPayload = std::span<const std::byte>(bytes).subspan(
        kVertexPayloadOffset, mesh.GetStaticVertexBytes().size());
    EXPECT_TRUE(std::equal(vertexPayload.begin(), vertexPayload.end(),
                           mesh.GetStaticVertexBytes().begin(), mesh.GetStaticVertexBytes().end()));
    EXPECT_EQ(ReadU32LE(bytes, kIndexPayloadOffset), 0U);
    EXPECT_EQ(ReadU32LE(bytes, kIndexPayloadOffset + 4), 1U);
    EXPECT_EQ(ReadU32LE(bytes, kIndexPayloadOffset + 8), 2U);
}
