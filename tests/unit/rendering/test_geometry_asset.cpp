#include "engine/rendering/render_assets/geometry/geometry_asset.h"
#include "engine/resource/resource_traits.h"
#include "engine/resource/resource_types/mesh_resource.h"

#include <cstdint>
#include <gtest/gtest.h>
#include <span>
#include <string_view>
#include <utility>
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

void WriteU32LE(std::vector<std::byte>& bytes, std::size_t offset, std::uint32_t value) {
    bytes[offset + 0] = static_cast<std::byte>(value & 0xFFU);
    bytes[offset + 1] = static_cast<std::byte>((value >> 8U) & 0xFFU);
    bytes[offset + 2] = static_cast<std::byte>((value >> 16U) & 0xFFU);
    bytes[offset + 3] = static_cast<std::byte>((value >> 24U) & 0xFFU);
}

[[nodiscard]] auto CopyStreamPayload(std::span<const std::byte> bytes) -> std::vector<std::byte> {
    return {bytes.begin(), bytes.end()};
}

[[nodiscard]] auto MakeSkinnedTriangleMesh() -> duct::resource::MeshResource {
    auto base = MakeTriangleMesh();
    auto asset = base.GetAsset();
    const auto vertexCount = base.GetVertexCount();
    asset.cookProfile = duct::resource::GeometryCookProfile::SkinnedPbrUncompressed;
    asset.compatibility = duct::resource::GeometryBackendCompatibility::RequiresSkinning;
    asset.vertexStreams.push_back(duct::resource::MeshVertexStreamDesc{
        1,
        0,
        vertexCount * 8U,
        8,
    });
    asset.vertexStreams.push_back(duct::resource::MeshVertexStreamDesc{
        2,
        0,
        vertexCount * 8U,
        8,
    });
    asset.vertexAttributes.push_back(duct::resource::MeshVertexAttributeDesc{
        duct::resource::MeshVertexAttributeSemantic::JointIndices,
        duct::resource::MeshVertexAttributeFormat::UInt16x4,
        1,
        0,
    });
    asset.vertexAttributes.push_back(duct::resource::MeshVertexAttributeDesc{
        duct::resource::MeshVertexAttributeSemantic::JointWeights,
        duct::resource::MeshVertexAttributeFormat::UNorm16x4,
        2,
        0,
    });
    asset.skeletonAssetId = duct::core::AssetId{0xAAAAULL, 0xBBBBULL};
    asset.jointStream = duct::resource::MeshJointStreamDesc{
        duct::resource::MeshOptionalBlockPresence::Present,
        1,
        0,
        4,
    };
    asset.weightStream = duct::resource::MeshWeightStreamDesc{
        duct::resource::MeshOptionalBlockPresence::Present, 2, 0, 4, 0.001f,
    };
    asset.bindPose = duct::resource::BindPoseReference{
        duct::resource::MeshOptionalBlockPresence::Present,
        4,
    };
    asset.poseBinding = duct::resource::PreviousCurrentPoseBinding{
        duct::resource::PoseStreamOwnership::AnimationSkinningProvider,
        duct::resource::PoseStreamOwnership::AnimationSkinningProvider,
    };

    auto mesh = duct::resource::MeshResource::CreateFromCookedAsset(
        std::vector<duct::resource::StaticMeshVertex>(base.GetVertices().begin(),
                                                      base.GetVertices().end()),
        std::vector<std::uint32_t>(base.GetIndices().begin(), base.GetIndices().end()),
        std::move(asset),
        std::vector<std::vector<std::byte>>{
            CopyStreamPayload(base.GetStaticVertexBytes()),
            std::vector<std::byte>(static_cast<std::size_t>(vertexCount) * 8U, std::byte{0x01}),
            std::vector<std::byte>(static_cast<std::size_t>(vertexCount) * 8U, std::byte{0x40}),
        });
    EXPECT_TRUE(mesh.IsOk()) << mesh.GetError().Message();
    return std::move(mesh).Unwrap();
}

} // namespace

TEST(GeometryAsset, ForwardTraditionalAcceptsCurrentStaticPbrSchema) {
    auto mesh = MakeTriangleMesh();
    auto result = duct::render_assets::geometry::ValidateGeometryBackendCompatibility(mesh);
    ASSERT_TRUE(result.IsOk()) << result.GetError().Message();
}

TEST(GeometryAsset, ForwardTraditionalRejectsMeshletExecutionExplicitly) {
    auto bytesResult = duct::resource::WriteMeshToBytes(MakeTriangleMesh());
    ASSERT_TRUE(bytesResult.IsOk()) << bytesResult.GetError().Message();
    auto bytes = std::move(bytesResult).Unwrap();

    constexpr std::size_t kOptionalBlockOffset = 64U + 16U + (4U * 16U) + 16U + 40U + 16U;
    WriteU32LE(
        bytes, 48U,
        static_cast<std::uint32_t>(duct::resource::GeometryBackendCompatibility::MeshletReady));
    WriteU32LE(bytes, kOptionalBlockOffset + 8U, 1U);
    WriteU32LE(bytes, kOptionalBlockOffset + 12U, 1U);
    WriteU32LE(bytes, kOptionalBlockOffset + 16U, 64U);
    WriteU32LE(bytes, kOptionalBlockOffset + 20U, 126U);

    auto loadResult =
        duct::resource::ResourceTraits<duct::resource::MeshResource>::LoadFromBytes(bytes);
    ASSERT_TRUE(loadResult.IsOk()) << loadResult.GetError().Message();
    auto mesh = std::move(loadResult).Unwrap();
    auto result = duct::render_assets::geometry::ValidateGeometryBackendCompatibility(mesh);
    ASSERT_TRUE(result.IsErr());
    EXPECT_TRUE(result.GetError().Message().find("meshlet") != std::string_view::npos);
}

TEST(GeometryAsset, BackendSupportAcceptsSkinnedCompatibilityWhenDeclared) {
    auto mesh = MakeSkinnedTriangleMesh();
    duct::render_assets::geometry::GeometryBackendSupport support{
        .staticPbr = true,
        .skinning = true,
        .morphTargets = false,
        .meshlets = false,
    };

    auto result =
        duct::render_assets::geometry::ValidateGeometryBackendCompatibility(mesh, support);

    ASSERT_TRUE(result.IsOk()) << result.GetError().Message();
}

TEST(GeometryAsset, BackendSupportRequiresStaticPbrBaseStream) {
    auto mesh = MakeSkinnedTriangleMesh();
    duct::render_assets::geometry::GeometryBackendSupport support{
        .staticPbr = false,
        .skinning = true,
        .morphTargets = false,
        .meshlets = false,
    };

    auto result =
        duct::render_assets::geometry::ValidateGeometryBackendCompatibility(mesh, support);

    ASSERT_TRUE(result.IsErr());
    EXPECT_TRUE(result.GetError().Message().find("StaticPBR") != std::string_view::npos);
}
