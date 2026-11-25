#include "engine/core/io/vfs.h"
#include "engine/core/math/geometry.h"
#include "engine/resource/resource_registry.h"
#include "engine/resource/resource_traits.h"
#include "engine/resource/resource_types/mesh_resource.h"

#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <gtest/gtest.h>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#ifdef _WIN32
#include <process.h>
#else
#include <unistd.h>
#endif

static auto GetProcessIdForTempDir() -> int {
#ifdef _WIN32
    return _getpid();
#else
    return getpid();
#endif
}

// Helper: create a simple valid mesh (1 triangle, 3 vertices)
static auto MakeSimpleMesh() -> duct::resource::MeshResource {
    std::vector<duct::resource::StaticMeshVertex> verts(3);
    verts[0].position = {0.0f, 0.0f, 0.0f};
    verts[0].normal = {0.0f, 1.0f, 0.0f};
    verts[0].texCoord0 = {0.0f, 0.0f};
    verts[0].tangent = {1.0f, 0.0f, 0.0f, 1.0f};

    verts[1].position = {1.0f, 0.0f, 0.0f};
    verts[1].normal = {0.0f, 1.0f, 0.0f};
    verts[1].texCoord0 = {1.0f, 0.0f};
    verts[1].tangent = {1.0f, 0.0f, 0.0f, 1.0f};

    verts[2].position = {0.0f, 0.0f, 1.0f};
    verts[2].normal = {0.0f, 1.0f, 0.0f};
    verts[2].texCoord0 = {0.0f, 1.0f};
    verts[2].tangent = {1.0f, 0.0f, 0.0f, 1.0f};

    std::vector<std::uint32_t> indices = {0, 1, 2};
    return duct::resource::MeshResource(std::move(verts), std::move(indices));
}

// Helper: create a valid byte buffer from a mesh
static auto MakeValidBytes() -> std::vector<std::byte> {
    auto result = duct::resource::WriteMeshToBytes(MakeSimpleMesh());
    if (result.IsErr()) {
        ADD_FAILURE() << result.GetError().Message();
        return {};
    }
    return std::move(result).Unwrap();
}

static auto CopyStreamPayload(std::span<const std::byte> bytes) -> std::vector<std::byte> {
    return {bytes.begin(), bytes.end()};
}

static auto CreateTempDir() -> std::filesystem::path {
    static std::uint32_t counter = 0;
    auto dir = std::filesystem::temp_directory_path() /
               ("duct_test_mesh_resource_" + std::to_string(GetProcessIdForTempDir()) + "_" +
                std::to_string(counter++));
    std::error_code ec;
    std::filesystem::remove_all(dir, ec);
    std::filesystem::create_directories(dir);
    return dir;
}

static void RemoveTempDir(const std::filesystem::path& dir) {
    std::error_code ec;
    std::filesystem::remove_all(dir, ec);
}

static void WriteBinaryFile(const std::filesystem::path& path,
                            const std::vector<std::byte>& bytes) {
    std::ofstream file(path, std::ios::binary | std::ios::trunc);
    EXPECT_TRUE(file);
    file.write(reinterpret_cast<const char*>(bytes.data()),
               static_cast<std::streamsize>(bytes.size()));
    EXPECT_TRUE(file.good());
}

static void SetupVFS(duct::io::VFS& vfs, const std::filesystem::path& tempDir) {
    duct::io::MountDesc mount;
    mount.virtualRoot = "/test/";
    mount.physicalRoot = tempDir;
    auto result = vfs.Mount(mount);
    EXPECT_TRUE(result.IsOk());
}

// --- Original tests ---

TEST(MeshResource, MeshResourceDefault) {
    duct::resource::MeshResource mesh;
    EXPECT_TRUE(mesh.GetFormat() == duct::resource::MeshVertexFormat::StaticPbr);
    EXPECT_TRUE(mesh.GetVertexCount() == 0);
    EXPECT_TRUE(mesh.GetIndexCount() == 0);
    EXPECT_TRUE(mesh.HasIndices() == false);
    EXPECT_TRUE(mesh.GetSchemaVersion() == duct::resource::MeshSchemaVersion::Current);
    EXPECT_TRUE(mesh.GetStaticVertexStride() == 0);
    EXPECT_TRUE(mesh.GetVertices().empty());
    EXPECT_TRUE(mesh.GetIndices().empty());
    EXPECT_TRUE(mesh.GetSubMeshes().empty());
}

TEST(MeshResource, MeshResourceVerticesNoIndices) {
    duct::resource::StaticMeshVertex v0{};
    v0.position = {0.0f, 0.0f, 0.0f};
    v0.normal = {0.0f, 1.0f, 0.0f};
    v0.texCoord0 = {0.0f, 0.0f};
    v0.tangent = {1.0f, 0.0f, 0.0f, 1.0f};

    duct::resource::StaticMeshVertex v1{};
    v1.position = {1.0f, 0.0f, 0.0f};
    v1.normal = {0.0f, 1.0f, 0.0f};
    v1.texCoord0 = {1.0f, 0.0f};
    v1.tangent = {1.0f, 0.0f, 0.0f, 1.0f};

    std::vector<duct::resource::StaticMeshVertex> verts = {v0, v1};
    duct::resource::MeshResource mesh(std::move(verts), {});

    EXPECT_TRUE(mesh.GetVertexCount() == 2);
    EXPECT_TRUE(mesh.HasIndices() == false);
    EXPECT_TRUE(mesh.GetIndices().empty());
}

TEST(MeshResource, MeshResourceWithIndices) {
    duct::resource::StaticMeshVertex v{};
    std::vector<duct::resource::StaticMeshVertex> verts = {v, v, v};
    std::vector<std::uint32_t> indices = {0, 1, 2};

    duct::resource::MeshResource mesh(std::move(verts), std::move(indices));

    EXPECT_TRUE(mesh.HasIndices() == true);
    EXPECT_TRUE(mesh.GetIndexCount() == 3);
    EXPECT_TRUE(mesh.GetIndices().size() == 3);
    EXPECT_TRUE(mesh.GetIndices()[0] == 0);
    EXPECT_TRUE(mesh.GetIndices()[1] == 1);
    EXPECT_TRUE(mesh.GetIndices()[2] == 2);
}

TEST(MeshResource, MeshResourceAABBAutoCompute) {
    duct::resource::StaticMeshVertex v0{};
    v0.position = {-1.0f, 0.0f, 0.0f};
    duct::resource::StaticMeshVertex v1{};
    v1.position = {1.0f, 2.0f, 3.0f};

    std::vector<duct::resource::StaticMeshVertex> verts = {v0, v1};
    duct::resource::MeshResource mesh(std::move(verts), {});

    const auto& bb = mesh.GetBoundingBox();
    EXPECT_TRUE(bb.min.x == -1.0f);
    EXPECT_TRUE(bb.min.y == 0.0f);
    EXPECT_TRUE(bb.min.z == 0.0f);
    EXPECT_TRUE(bb.max.x == 1.0f);
    EXPECT_TRUE(bb.max.y == 2.0f);
    EXPECT_TRUE(bb.max.z == 3.0f);
}

TEST(MeshResource, MeshResourceAABBExplicit) {
    duct::resource::StaticMeshVertex v{};
    v.position = {10.0f, 10.0f, 10.0f};
    std::vector<duct::resource::StaticMeshVertex> verts = {v};

    duct::math::AABB explicitBB{};
    explicitBB.min = {-2.0f, -2.0f, -2.0f};
    explicitBB.max = {2.0f, 2.0f, 2.0f};

    duct::resource::MeshResource mesh(std::move(verts), {}, explicitBB, {});

    const auto& bb = mesh.GetBoundingBox();
    EXPECT_TRUE(bb.min.x == -2.0f);
    EXPECT_TRUE(bb.min.y == -2.0f);
    EXPECT_TRUE(bb.min.z == -2.0f);
    EXPECT_TRUE(bb.max.x == 2.0f);
    EXPECT_TRUE(bb.max.y == 2.0f);
    EXPECT_TRUE(bb.max.z == 2.0f);
}

TEST(MeshResource, MeshResourceSubMeshes) {
    duct::resource::StaticMeshVertex v{};
    std::vector<duct::resource::StaticMeshVertex> verts = {v, v, v, v, v, v};
    std::vector<std::uint32_t> indices = {0, 1, 2, 3, 4, 5};

    duct::resource::MeshResource::SubMesh sub0{};
    sub0.indexOffset = 0;
    sub0.indexCount = 3;
    sub0.materialSlot = 0;

    duct::resource::MeshResource::SubMesh sub1{};
    sub1.indexOffset = 3;
    sub1.indexCount = 3;
    sub1.materialSlot = 1;

    std::vector<duct::resource::MeshResource::SubMesh> subs = {sub0, sub1};
    duct::resource::MeshResource mesh(std::move(verts), std::move(indices), std::move(subs));

    EXPECT_TRUE(mesh.GetSubMeshes().size() == 2);
    EXPECT_TRUE(mesh.GetSubMeshes()[0].indexOffset == 0);
    EXPECT_TRUE(mesh.GetSubMeshes()[0].indexCount == 3);
    EXPECT_TRUE(mesh.GetSubMeshes()[1].indexOffset == 3);
    EXPECT_TRUE(mesh.GetSubMeshes()[1].indexCount == 3);
}

TEST(MeshResource, MeshResourceMove) {
    duct::resource::StaticMeshVertex v0{};
    v0.position = {1.0f, 2.0f, 3.0f};
    v0.normal = {0.0f, 1.0f, 0.0f};
    v0.texCoord0 = {0.5f, 0.5f};
    v0.tangent = {1.0f, 0.0f, 0.0f, 1.0f};

    std::vector<duct::resource::StaticMeshVertex> verts = {v0};
    std::vector<std::uint32_t> indices = {0};

    duct::resource::MeshResource original(std::move(verts), std::move(indices));
    duct::resource::MeshResource moved(std::move(original));

    EXPECT_TRUE(moved.GetVertexCount() == 1);
    EXPECT_TRUE(moved.GetVertices()[0].position.x == 1.0f);
    EXPECT_TRUE(moved.GetVertices()[0].position.y == 2.0f);
    EXPECT_TRUE(moved.GetVertices()[0].position.z == 3.0f);
    EXPECT_TRUE(moved.HasIndices() == true);
    EXPECT_TRUE(moved.GetState() == duct::resource::State::NotLoaded);
    EXPECT_TRUE(moved.GetRefCount() == 0);
}

TEST(MeshResource, LargeMeshMoveThroughResultPreservesCookedSchema) {
    constexpr std::uint32_t kVertexCount = 14'556;
    constexpr std::uint32_t kIndexCount = 46'356;

    std::vector<duct::resource::StaticMeshVertex> verts(kVertexCount);
    for (std::uint32_t i = 0; i < kVertexCount; ++i) {
        auto& vertex = verts[i];
        vertex.position = {static_cast<float>(i % 257U), static_cast<float>((i / 257U) % 97U),
                           static_cast<float>(i % 31U)};
        vertex.normal = {0.0f, 1.0f, 0.0f};
        vertex.texCoord0 = {static_cast<float>(i % 64U) / 63.0f,
                            static_cast<float>((i / 64U) % 64U) / 63.0f};
        vertex.tangent = {1.0f, 0.0f, 0.0f, 1.0f};
    }

    std::vector<std::uint32_t> indices(kIndexCount);
    for (std::uint32_t i = 0; i < kIndexCount; i += 3U) {
        const auto base = static_cast<std::uint32_t>((i / 3U) % (kVertexCount - 2U));
        indices[i + 0U] = base;
        indices[i + 1U] = base + 1U;
        indices[i + 2U] = base + 2U;
    }

    duct::resource::MeshResource::SubMesh subMesh{};
    subMesh.indexOffset = 0;
    subMesh.indexCount = kIndexCount;
    subMesh.materialSlot = 3;

    duct::resource::MeshResource mesh(std::move(verts), std::move(indices), {subMesh});
    duct::resource::MeshResource moved(std::move(mesh));
    auto result = duct::Result<duct::resource::MeshResource>::Ok(std::move(moved));

    ASSERT_TRUE(result.IsOk());
    const auto& wrapped = result.Unwrap();
    EXPECT_EQ(wrapped.GetVertexCount(), kVertexCount);
    EXPECT_EQ(wrapped.GetIndexCount(), kIndexCount);
    ASSERT_EQ(wrapped.GetSubMeshes().size(), 1U);
    EXPECT_EQ(wrapped.GetSubMeshes()[0].materialSlot, 3U);
    EXPECT_EQ(wrapped.GetStaticVertexBytes().size(),
              static_cast<std::size_t>(kVertexCount) * sizeof(duct::resource::StaticMeshVertex));
    ASSERT_EQ(wrapped.GetVertexStreams().size(), 1U);
    EXPECT_EQ(wrapped.GetVertexStreams()[0].byteSize,
              static_cast<std::uint32_t>(wrapped.GetStaticVertexBytes().size()));
    ASSERT_EQ(wrapped.GetAsset().submeshes.size(), 1U);
    EXPECT_EQ(wrapped.GetAsset().submeshes[0].materialSlot, 3U);
    EXPECT_EQ(wrapped.GetState(), duct::resource::State::NotLoaded);
    EXPECT_EQ(wrapped.GetRefCount(), 0U);
}

TEST(MeshResource, MeshResourceTraits) {
    auto hash = duct::resource::Traits<duct::resource::MeshResource>::GetTypeHash();
    EXPECT_TRUE(hash == duct::resource::TypeHash("duct.resource.MeshResource"));

    auto name = duct::resource::Traits<duct::resource::MeshResource>::GetTypeName();
    EXPECT_TRUE(name == "duct.resource.MeshResource");
}

TEST(MeshResource, StaticVertexStreamAliasesImmutableDecodedVertices) {
    using namespace duct::resource;
    const auto original = MakeSimpleMesh();
    EXPECT_FALSE(original.HasValidatedPayload());
    EXPECT_EQ(original.GetStaticVertexBytes().data(), std::as_bytes(original.GetVertices()).data());
    const auto serialized = WriteMeshToBytes(original);
    ASSERT_TRUE(serialized.IsOk());
    auto decoded = Traits<MeshResource>::LoadFromBytes(serialized.Unwrap());
    ASSERT_TRUE(decoded.IsOk()) << duct::FormatError(decoded.GetError());
    auto moved = std::move(decoded).Unwrap();
    EXPECT_TRUE(moved.HasValidatedPayload());
    EXPECT_FALSE(decoded.Unwrap().HasValidatedPayload());
    EXPECT_EQ(moved.GetVertexStreamBytes(0).data(), std::as_bytes(moved.GetVertices()).data());
    EXPECT_EQ(moved.GetStaticVertexBytes().data(), moved.GetVertexStreamBytes(0).data());
    EXPECT_EQ(moved.GetIndices().size(), original.GetIndices().size());
    EXPECT_EQ(WriteMeshToBytes(moved).Unwrap(), serialized.Unwrap());
    EXPECT_TRUE(ValidateMeshAsset(moved).IsOk());

    auto vertices =
        std::vector<StaticMeshVertex>(moved.GetVertices().begin(), moved.GetVertices().end());
    const MeshResource malformed(std::move(vertices), {0, 1, 900});
    EXPECT_FALSE(malformed.HasValidatedPayload());
    const auto invalid = ValidateMeshAsset(malformed);
    ASSERT_TRUE(invalid.IsErr());
    EXPECT_EQ(invalid.GetError().Code(), duct::ErrorCode::InvalidData);
}

// --- WriteMeshToBytes tests ---

TEST(MeshResource, WriteMeshToBytesValidHeader) {
    auto result = duct::resource::WriteMeshToBytes(MakeSimpleMesh());
    ASSERT_TRUE(result.IsOk());
    auto& bytes = result.Unwrap();

    // Magic bytes: "DMSH"
    EXPECT_TRUE(bytes[0] == std::byte{0x44});
    EXPECT_TRUE(bytes[1] == std::byte{0x4D});
    EXPECT_TRUE(bytes[2] == std::byte{0x53});
    EXPECT_TRUE(bytes[3] == std::byte{0x48});

    // Version LE: 3
    EXPECT_EQ(bytes[4], std::byte{0x03});
    EXPECT_TRUE(bytes[5] == std::byte{0x00});
    EXPECT_TRUE(bytes[6] == std::byte{0x00});
    EXPECT_TRUE(bytes[7] == std::byte{0x00});

    // Flags are 0
    EXPECT_TRUE(bytes[8] == std::byte{0x00});
    EXPECT_TRUE(bytes[9] == std::byte{0x00});
    EXPECT_TRUE(bytes[10] == std::byte{0x00});
    EXPECT_TRUE(bytes[11] == std::byte{0x00});

    // vertexCount LE: 3
    EXPECT_TRUE(bytes[12] == std::byte{0x03});

    // indexCount LE: 3
    EXPECT_TRUE(bytes[16] == std::byte{0x03});

    // subMeshCount: synthesized full-range submesh, lodCount: 1, streamCount: 1, attrCount: 6.
    EXPECT_TRUE(bytes[20] == std::byte{0x01});
    EXPECT_TRUE(bytes[24] == std::byte{0x01});
    EXPECT_TRUE(bytes[28] == std::byte{0x01});
    EXPECT_EQ(bytes[32], std::byte{0x06});

    // Reserved tail fields are zero.
    for (int i = 52; i < 64; ++i) {
        EXPECT_TRUE(bytes[i] == std::byte{0x00});
    }

    EXPECT_TRUE(bytes.size() > 64);
    EXPECT_EQ(MakeSimpleMesh().GetVertexStreams()[0].stride, 72U);
}

// --- LoadFromBytes error tests ---

TEST(MeshResource, LoadFromBytesBadMagic) {
    auto bytes = MakeValidBytes();
    bytes[0] = std::byte{0xFF};
    auto result = duct::resource::Traits<duct::resource::MeshResource>::LoadFromBytes(bytes);
    ASSERT_TRUE(result.IsErr());
    EXPECT_TRUE(result.GetError().Code() == duct::ErrorCode::InvalidData);
}

TEST(MeshResource, LoadFromBytesUnsupportedVersion) {
    auto bytes = MakeValidBytes();
    bytes[4] = std::byte{99};
    auto result = duct::resource::Traits<duct::resource::MeshResource>::LoadFromBytes(bytes);
    ASSERT_TRUE(result.IsErr());
    EXPECT_TRUE(result.GetError().Code() == duct::ErrorCode::InvalidData);
}

TEST(MeshResource, PreviousMeshFormatRequiresReimport) {
    auto bytes = MakeValidBytes();
    bytes[4] = std::byte{2};
    auto loaded = duct::resource::Traits<duct::resource::MeshResource>::LoadFromBytes(bytes);
    ASSERT_TRUE(loaded.IsErr());
    EXPECT_EQ(loaded.GetError().Code(), duct::ErrorCode::InvalidData);
    EXPECT_NE(loaded.GetError().Message().find("reimport"), std::string_view::npos);
}

TEST(MeshResource, SubmeshBoundsAndVertexAttributesSurviveRoundtrip) {
    std::vector<duct::resource::StaticMeshVertex> vertices(6);
    for (unsigned i = 0; i < 6; ++i) {
        vertices[i].position = {static_cast<float>(i), 0, 0};
        vertices[i].normal = {0, 1, 0};
        vertices[i].tangent = {1, 0, 0, 1};
        vertices[i].texCoord1 = {0.25F, 0.75F};
        vertices[i].color = {0.2F, 0.4F, 0.6F, 0.8F};
    }
    duct::resource::MeshResource mesh(
        std::move(vertices), {0, 1, 2, 3, 4, 5},
        std::vector<duct::resource::MeshResource::SubMesh>{{0, 3, 0}, {3, 3, 1}});
    auto encoded = duct::resource::WriteMeshToBytes(mesh);
    ASSERT_TRUE(encoded.IsOk()) << encoded.GetError().Message();
    auto decoded =
        duct::resource::Traits<duct::resource::MeshResource>::LoadFromBytes(encoded.Unwrap());
    ASSERT_TRUE(decoded.IsOk()) << decoded.GetError().Message();
    const auto& value = decoded.Unwrap();
    ASSERT_EQ(value.GetAsset().submeshes.size(), 2U);
    EXPECT_FLOAT_EQ(value.GetAsset().submeshes[0].bounds.aabb.min.x, 0);
    EXPECT_FLOAT_EQ(value.GetAsset().submeshes[0].bounds.aabb.max.x, 2);
    EXPECT_FLOAT_EQ(value.GetAsset().submeshes[1].bounds.aabb.min.x, 3);
    EXPECT_FLOAT_EQ(value.GetAsset().submeshes[1].bounds.aabb.max.x, 5);
    EXPECT_FLOAT_EQ(value.GetBoundingBox().max.x, 5);
    EXPECT_EQ(value.GetVertexStreams()[0].stride, 72U);
    for (const auto& vertex : value.GetVertices()) {
        EXPECT_FLOAT_EQ(vertex.texCoord1.x, 0.25F);
        EXPECT_FLOAT_EQ(vertex.texCoord1.y, 0.75F);
        EXPECT_FLOAT_EQ(vertex.color.x, 0.2F);
        EXPECT_FLOAT_EQ(vertex.color.w, 0.8F);
    }
}

TEST(MeshResource, MeshAssetSchemaDescriptorsPresent) {
    auto mesh = MakeSimpleMesh();
    ASSERT_TRUE(duct::resource::ValidateMeshAsset(mesh).IsOk());
    ASSERT_TRUE(mesh.GetVertexStreams().size() == 1);
    EXPECT_TRUE(mesh.GetVertexStreams()[0].stride == sizeof(duct::resource::StaticMeshVertex));
    EXPECT_EQ(mesh.GetVertexAttributes().size(), 6U);
    EXPECT_TRUE(mesh.GetIndexDesc().format == duct::resource::MeshIndexFormat::UInt32);
    EXPECT_TRUE(mesh.GetIndexDesc().topology ==
                duct::resource::MeshPrimitiveTopology::TriangleList);
    ASSERT_TRUE(mesh.GetLodGroups().size() == 1);
    EXPECT_TRUE(mesh.GetLodGroups()[0].submeshCount == 1);
    EXPECT_TRUE(!mesh.HasSkinningData());
    EXPECT_TRUE(!mesh.HasMorphTargetData());
}

TEST(MeshResource, MeshAssetRoundtripsSkinningAndMorphMetadata) {
    auto base = MakeSimpleMesh();
    auto asset = base.GetAsset();
    asset.cookProfile = duct::resource::GeometryCookProfile::DeformerReadyUncompressed;
    asset.compatibility = duct::resource::GeometryBackendCompatibility::RequiresMorphTargets;
    const auto vertexCount = base.GetVertexCount();
    const std::uint32_t jointStride = 8;
    const std::uint32_t weightStride = 8;
    const std::uint32_t morphStride = 12;
    asset.vertexStreams.push_back(duct::resource::MeshVertexStreamDesc{
        1,
        0,
        vertexCount * jointStride,
        jointStride,
    });
    asset.vertexStreams.push_back(duct::resource::MeshVertexStreamDesc{
        2,
        0,
        vertexCount * weightStride,
        weightStride,
    });
    asset.vertexStreams.push_back(duct::resource::MeshVertexStreamDesc{
        3,
        0,
        vertexCount * morphStride * 3U,
        morphStride,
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
    asset.vertexAttributes.push_back(duct::resource::MeshVertexAttributeDesc{
        duct::resource::MeshVertexAttributeSemantic::MorphDeltaPosition,
        duct::resource::MeshVertexAttributeFormat::Float32x3,
        3,
        0,
    });
    asset.skeletonAssetId = duct::core::AssetId{0x1111'2222'3333'4444ULL, 0x5555'6666'7777'8888ULL};
    asset.jointStream = duct::resource::MeshJointStreamDesc{
        duct::resource::MeshOptionalBlockPresence::Present,
        1,
        0,
        4,
    };
    asset.weightStream = duct::resource::MeshWeightStreamDesc{
        duct::resource::MeshOptionalBlockPresence::Present, 2, 0, 4, 0.0001f,
    };
    asset.bindPose = duct::resource::BindPoseReference{
        duct::resource::MeshOptionalBlockPresence::Present,
        12,
    };
    asset.morphTargets = duct::resource::MorphTargetStreamDesc{
        duct::resource::MeshOptionalBlockPresence::Present,
        3,
        3,
    };
    asset.deformerMetadata = duct::resource::DeformerStreamMetadata{
        duct::resource::MeshOptionalBlockPresence::Present,
        true,
        false,
        false,
    };
    asset.poseBinding = duct::resource::PreviousCurrentPoseBinding{
        duct::resource::PoseStreamOwnership::CookedMeshData,
        duct::resource::PoseStreamOwnership::AnimationSkinningProvider,
    };
    std::vector<std::vector<std::byte>> streamPayloads;
    streamPayloads.push_back(CopyStreamPayload(base.GetStaticVertexBytes()));
    streamPayloads.push_back(std::vector<std::byte>(
        static_cast<std::size_t>(vertexCount) * jointStride, std::byte{0x01}));
    streamPayloads.push_back(std::vector<std::byte>(
        static_cast<std::size_t>(vertexCount) * weightStride, std::byte{0x40}));
    streamPayloads.push_back(std::vector<std::byte>(
        static_cast<std::size_t>(vertexCount) * morphStride * 3U, std::byte{0x00}));

    auto cooked = duct::resource::MeshResource::CreateFromCookedAsset(
        std::vector<duct::resource::StaticMeshVertex>(base.GetVertices().begin(),
                                                      base.GetVertices().end()),
        std::vector<std::uint32_t>(base.GetIndices().begin(), base.GetIndices().end()),
        std::move(asset), std::move(streamPayloads));
    ASSERT_TRUE(cooked.IsOk()) << cooked.GetError().Message();
    auto writeResult = duct::resource::WriteMeshToBytes(cooked.Unwrap());
    ASSERT_TRUE(writeResult.IsOk()) << writeResult.GetError().Message();

    auto loadResult =
        duct::resource::Traits<duct::resource::MeshResource>::LoadFromBytes(writeResult.Unwrap());
    ASSERT_TRUE(loadResult.IsOk()) << loadResult.GetError().Message();
    const auto& loaded = loadResult.Unwrap();
    EXPECT_TRUE(loaded.HasSkinningData());
    EXPECT_TRUE(loaded.HasMorphTargetData());
    EXPECT_TRUE(loaded.GetAsset().skeletonAssetId.hi == 0x1111'2222'3333'4444ULL);
    EXPECT_TRUE(loaded.GetAsset().skeletonAssetId.lo == 0x5555'6666'7777'8888ULL);
    EXPECT_TRUE(loaded.GetAsset().jointStream.influenceCount == 4);
    EXPECT_TRUE(loaded.GetAsset().weightStream.influenceCount == 4);
    EXPECT_TRUE(loaded.GetAsset().bindPose.jointCount == 12);
    EXPECT_TRUE(loaded.GetAsset().morphTargets.targetCount == 3);
    EXPECT_TRUE(loaded.GetAsset().deformerMetadata.hasPositionDeltas);
    EXPECT_TRUE(!loaded.GetAsset().deformerMetadata.hasNormalDeltas);
    EXPECT_TRUE(!loaded.GetAsset().deformerMetadata.hasTangentDeltas);
    ASSERT_TRUE(loaded.GetVertexStreams().size() == 4);
    EXPECT_TRUE(loaded.GetVertexStreamBytes(1).size() ==
                static_cast<std::size_t>(vertexCount) * jointStride);
    EXPECT_TRUE(loaded.GetVertexStreamBytes(2).size() ==
                static_cast<std::size_t>(vertexCount) * weightStride);
    EXPECT_TRUE(loaded.GetVertexStreamBytes(3).size() ==
                static_cast<std::size_t>(vertexCount) * morphStride * 3U);
    EXPECT_TRUE(loaded.GetAsset().poseBinding.previousPose ==
                duct::resource::PoseStreamOwnership::CookedMeshData);
    EXPECT_TRUE(loaded.GetAsset().poseBinding.currentPose ==
                duct::resource::PoseStreamOwnership::AnimationSkinningProvider);
}

TEST(MeshResource, MeshAssetRejectsStreamPayloadSizeMismatch) {
    auto base = MakeSimpleMesh();
    auto asset = base.GetAsset();
    auto streamPayload = CopyStreamPayload(base.GetStaticVertexBytes());
    streamPayload.pop_back();

    auto cooked = duct::resource::MeshResource::CreateFromCookedAsset(
        std::vector<duct::resource::StaticMeshVertex>(base.GetVertices().begin(),
                                                      base.GetVertices().end()),
        std::vector<std::uint32_t>(base.GetIndices().begin(), base.GetIndices().end()),
        std::move(asset), std::vector<std::vector<std::byte>>{std::move(streamPayload)});

    ASSERT_TRUE(cooked.IsErr());
    EXPECT_TRUE(cooked.GetError().Message().find("payload size") != std::string_view::npos);
}

TEST(MeshResource, MeshAssetRejectsDeformingMeshWithoutPoseOwnership) {
    auto base = MakeSimpleMesh();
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
    asset.skeletonAssetId = duct::core::AssetId{0x1000ULL, 0x2000ULL};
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

    auto cooked = duct::resource::MeshResource::CreateFromCookedAsset(
        std::vector<duct::resource::StaticMeshVertex>(base.GetVertices().begin(),
                                                      base.GetVertices().end()),
        std::vector<std::uint32_t>(base.GetIndices().begin(), base.GetIndices().end()),
        std::move(asset),
        std::vector<std::vector<std::byte>>{
            CopyStreamPayload(base.GetStaticVertexBytes()),
            std::vector<std::byte>(static_cast<std::size_t>(vertexCount) * 8U, std::byte{0x01}),
            std::vector<std::byte>(static_cast<std::size_t>(vertexCount) * 8U, std::byte{0x40}),
        });

    ASSERT_TRUE(cooked.IsErr());
    EXPECT_TRUE(cooked.GetError().Message().find("pose ownership") != std::string_view::npos);
}

TEST(MeshResource, LoadFromBytesNonZeroFlags) {
    auto bytes = MakeValidBytes();
    bytes[8] = std::byte{0x01};
    auto result = duct::resource::Traits<duct::resource::MeshResource>::LoadFromBytes(bytes);
    ASSERT_TRUE(result.IsErr());
    EXPECT_TRUE(result.GetError().Code() == duct::ErrorCode::InvalidData);
}

TEST(MeshResource, LoadFromBytesNonZeroReserved) {
    auto bytes = MakeValidBytes();
    bytes[52] = std::byte{0x01};
    auto result = duct::resource::Traits<duct::resource::MeshResource>::LoadFromBytes(bytes);
    ASSERT_TRUE(result.IsErr());
    EXPECT_TRUE(result.GetError().Code() == duct::ErrorCode::InvalidData);
}

TEST(MeshResource, LoadFromBytesZeroVertices) {
    auto bytes = MakeValidBytes();
    bytes[12] = std::byte{0x00};
    auto result = duct::resource::Traits<duct::resource::MeshResource>::LoadFromBytes(bytes);
    ASSERT_TRUE(result.IsErr());
    EXPECT_TRUE(result.GetError().Code() == duct::ErrorCode::InvalidData);
}

TEST(MeshResource, LoadFromBytesZeroIndices) {
    auto bytes = MakeValidBytes();
    bytes[16] = std::byte{0x00};
    auto result = duct::resource::Traits<duct::resource::MeshResource>::LoadFromBytes(bytes);
    ASSERT_TRUE(result.IsErr());
    EXPECT_TRUE(result.GetError().Code() == duct::ErrorCode::InvalidData);
}

TEST(MeshResource, LoadFromBytesNonTriangleIndexCount) {
    auto bytes = MakeValidBytes();
    bytes[16] = std::byte{0x04};
    auto result = duct::resource::Traits<duct::resource::MeshResource>::LoadFromBytes(bytes);
    ASSERT_TRUE(result.IsErr());
    EXPECT_TRUE(result.GetError().Code() == duct::ErrorCode::InvalidData);
}

TEST(MeshResource, LoadFromBytesTruncatedData) {
    auto bytes = MakeValidBytes();
    auto truncated = std::span<const std::byte>(bytes.data(), bytes.size() / 2);
    auto result = duct::resource::Traits<duct::resource::MeshResource>::LoadFromBytes(truncated);
    ASSERT_TRUE(result.IsErr());
    EXPECT_TRUE(result.GetError().Code() == duct::ErrorCode::InvalidData);
}

TEST(MeshResource, LoadFromBytesRejectsTrailingData) {
    auto bytes = MakeValidBytes();
    bytes.push_back(std::byte{0x00});
    auto result = duct::resource::Traits<duct::resource::MeshResource>::LoadFromBytes(bytes);
    ASSERT_TRUE(result.IsErr());
    EXPECT_TRUE(result.GetError().Code() == duct::ErrorCode::InvalidData);
}

TEST(MeshResource, LoadFromBytesIndexOutOfBounds) {
    auto bytes = MakeValidBytes();
    // Index data follows the v3 header, six attributes, optional metadata and 3*72B vertices.
    // Change first index from 0 to 999
    bytes[616] = std::byte{0xE7};
    bytes[617] = std::byte{0x03};
    auto result = duct::resource::Traits<duct::resource::MeshResource>::LoadFromBytes(bytes);
    ASSERT_TRUE(result.IsErr());
    EXPECT_TRUE(result.GetError().Code() == duct::ErrorCode::InvalidData);
}

TEST(MeshResource, LoadFromBytesBadSubMeshRanges) {
    // Overlap
    {
        std::vector<duct::resource::StaticMeshVertex> verts(3);
        for (auto& v : verts) {
            v.normal = {0, 1, 0};
            v.tangent = {1, 0, 0, 1};
        }
        verts[0].position = {0, 0, 0};
        verts[1].position = {1, 0, 0};
        verts[2].position = {0, 0, 1};
        std::vector<std::uint32_t> indices = {0, 1, 2, 0, 1, 2};
        std::vector<duct::resource::MeshResource::SubMesh> subs(2);
        subs[0].indexOffset = 0;
        subs[0].indexCount = 3;
        subs[1].indexOffset = 2;
        subs[1].indexCount = 3;
        duct::resource::MeshResource mesh(std::move(verts), std::move(indices), std::move(subs));
        auto result = duct::resource::WriteMeshToBytes(mesh);
        ASSERT_TRUE(result.IsErr());
        EXPECT_TRUE(result.GetError().Code() == duct::ErrorCode::InvalidData);
    }

    // Gap
    {
        std::vector<duct::resource::StaticMeshVertex> verts(3);
        for (auto& v : verts) {
            v.normal = {0, 1, 0};
            v.tangent = {1, 0, 0, 1};
        }
        verts[0].position = {0, 0, 0};
        verts[1].position = {1, 0, 0};
        verts[2].position = {0, 0, 1};
        std::vector<std::uint32_t> indices = {0, 1, 2, 0, 1, 2};
        std::vector<duct::resource::MeshResource::SubMesh> subs(2);
        subs[0].indexOffset = 0;
        subs[0].indexCount = 3;
        subs[1].indexOffset = 4;
        subs[1].indexCount = 2;
        duct::resource::MeshResource mesh(std::move(verts), std::move(indices), std::move(subs));
        auto result = duct::resource::WriteMeshToBytes(mesh);
        ASSERT_TRUE(result.IsErr());
        EXPECT_TRUE(result.GetError().Code() == duct::ErrorCode::InvalidData);
    }

    // Zero count
    {
        std::vector<duct::resource::StaticMeshVertex> verts(3);
        for (auto& v : verts) {
            v.normal = {0, 1, 0};
            v.tangent = {1, 0, 0, 1};
        }
        verts[0].position = {0, 0, 0};
        verts[1].position = {1, 0, 0};
        verts[2].position = {0, 0, 1};
        std::vector<std::uint32_t> indices = {0, 1, 2};
        std::vector<duct::resource::MeshResource::SubMesh> subs(1);
        subs[0].indexOffset = 0;
        subs[0].indexCount = 0;
        duct::resource::MeshResource mesh(std::move(verts), std::move(indices), std::move(subs));
        auto result = duct::resource::WriteMeshToBytes(mesh);
        ASSERT_TRUE(result.IsErr());
        EXPECT_TRUE(result.GetError().Code() == duct::ErrorCode::InvalidData);
    }
}

TEST(MeshResource, LoadFromBytesNonFiniteVertex) {
    auto bytes = MakeValidBytes();
    // Vertex data starts at 400 in v3. Corrupt position.x to NaN.
    bytes[400] = std::byte{0x00};
    bytes[401] = std::byte{0x00};
    bytes[402] = std::byte{0xC0};
    bytes[403] = std::byte{0x7F};
    auto result = duct::resource::Traits<duct::resource::MeshResource>::LoadFromBytes(bytes);
    ASSERT_TRUE(result.IsErr());
    EXPECT_TRUE(result.GetError().Code() == duct::ErrorCode::InvalidData);
}

TEST(MeshResource, LoadFromBytesInvalidAABBMinGtMax) {
    auto bytes = MakeValidBytes();
    // First submesh bounds min.x at 232. Set min.x to 2.0 (max.x is 1.0).
    bytes[232] = std::byte{0x00};
    bytes[233] = std::byte{0x00};
    bytes[234] = std::byte{0x00};
    bytes[235] = std::byte{0x40};
    auto result = duct::resource::Traits<duct::resource::MeshResource>::LoadFromBytes(bytes);
    ASSERT_TRUE(result.IsErr());
    EXPECT_TRUE(result.GetError().Code() == duct::ErrorCode::InvalidData);
}

TEST(MeshResource, LoadFromBytesAABBDoesNotContainPositions) {
    auto bytes = MakeValidBytes();
    // First submesh bounds max.x at 244. Set max.x=0.5 (vertex x=1 lies outside).
    bytes[244] = std::byte{0x00};
    bytes[245] = std::byte{0x00};
    bytes[246] = std::byte{0x00};
    bytes[247] = std::byte{0x3F};
    auto result = duct::resource::Traits<duct::resource::MeshResource>::LoadFromBytes(bytes);
    ASSERT_TRUE(result.IsErr());
    EXPECT_TRUE(result.GetError().Code() == duct::ErrorCode::InvalidData);
}

// --- Roundtrip tests ---

TEST(MeshResource, MeshResourceRoundtripNoSubMeshes) {
    auto original = MakeSimpleMesh();
    auto writeResult = duct::resource::WriteMeshToBytes(original);
    ASSERT_TRUE(writeResult.IsOk());
    auto& bytes = writeResult.Unwrap();

    auto loadResult = duct::resource::Traits<duct::resource::MeshResource>::LoadFromBytes(bytes);
    ASSERT_TRUE(loadResult.IsOk());
    auto& loaded = loadResult.Unwrap();

    EXPECT_TRUE(loaded.GetVertexCount() == original.GetVertexCount());
    EXPECT_TRUE(loaded.GetIndexCount() == original.GetIndexCount());

    auto origVerts = original.GetVertices();
    auto loadVerts = loaded.GetVertices();
    EXPECT_TRUE(origVerts.size() == loadVerts.size());
    for (std::size_t i = 0; i < origVerts.size(); ++i) {
        EXPECT_TRUE(std::memcmp(&origVerts[i], &loadVerts[i],
                                sizeof(duct::resource::StaticMeshVertex)) == 0);
    }

    auto origIdx = original.GetIndices();
    auto loadIdx = loaded.GetIndices();
    EXPECT_TRUE(origIdx.size() == loadIdx.size());
    for (std::size_t i = 0; i < origIdx.size(); ++i) {
        EXPECT_TRUE(origIdx[i] == loadIdx[i]);
    }

    const auto& origBB = original.GetBoundingBox();
    const auto& loadBB = loaded.GetBoundingBox();
    EXPECT_TRUE(origBB.min.x == loadBB.min.x);
    EXPECT_TRUE(origBB.min.y == loadBB.min.y);
    EXPECT_TRUE(origBB.min.z == loadBB.min.z);
    EXPECT_TRUE(origBB.max.x == loadBB.max.x);
    EXPECT_TRUE(origBB.max.y == loadBB.max.y);
    EXPECT_TRUE(origBB.max.z == loadBB.max.z);

    ASSERT_TRUE(loaded.GetSubMeshes().size() == 1);
    EXPECT_TRUE(loaded.GetSubMeshes()[0].indexOffset == 0);
    EXPECT_TRUE(loaded.GetSubMeshes()[0].indexCount == loaded.GetIndexCount());
}

TEST(MeshResource, MeshResourceRoundtripWithSubMeshes) {
    std::vector<duct::resource::StaticMeshVertex> verts(6);
    for (int i = 0; i < 6; ++i) {
        verts[i].position = {static_cast<float>(i), 0.0f, 0.0f};
        verts[i].normal = {0.0f, 1.0f, 0.0f};
        verts[i].texCoord0 = {static_cast<float>(i) * 0.1f, 0.0f};
        verts[i].tangent = {1.0f, 0.0f, 0.0f, 1.0f};
    }
    std::vector<std::uint32_t> indices = {0, 1, 2, 3, 4, 5};
    std::vector<duct::resource::MeshResource::SubMesh> subs(2);
    subs[0].indexOffset = 0;
    subs[0].indexCount = 3;
    subs[0].materialSlot = 42;
    subs[1].indexOffset = 3;
    subs[1].indexCount = 3;
    subs[1].materialSlot = 7;

    duct::resource::MeshResource original(std::move(verts), std::move(indices), std::move(subs));

    auto writeResult = duct::resource::WriteMeshToBytes(original);
    ASSERT_TRUE(writeResult.IsOk());
    auto& bytes = writeResult.Unwrap();

    auto loadResult = duct::resource::Traits<duct::resource::MeshResource>::LoadFromBytes(bytes);
    ASSERT_TRUE(loadResult.IsOk());
    auto& loaded = loadResult.Unwrap();

    EXPECT_TRUE(loaded.GetSubMeshes().size() == 2);
    EXPECT_TRUE(loaded.GetSubMeshes()[0].indexOffset == 0);
    EXPECT_TRUE(loaded.GetSubMeshes()[0].indexCount == 3);
    EXPECT_TRUE(loaded.GetSubMeshes()[0].materialSlot == 42);
    EXPECT_TRUE(loaded.GetSubMeshes()[1].indexOffset == 3);
    EXPECT_TRUE(loaded.GetSubMeshes()[1].indexCount == 3);
    EXPECT_TRUE(loaded.GetSubMeshes()[1].materialSlot == 7);
    EXPECT_TRUE(loaded.GetVertexCount() == 6);
    EXPECT_TRUE(loaded.GetIndexCount() == 6);
}

TEST(MeshResource, MeshResourceRoundtripExplicitAABB) {
    std::vector<duct::resource::StaticMeshVertex> verts(3);
    verts[0].position = {1.0f, 2.0f, 3.0f};
    verts[0].normal = {0.0f, 1.0f, 0.0f};
    verts[0].texCoord0 = {0.0f, 0.0f};
    verts[0].tangent = {1.0f, 0.0f, 0.0f, 1.0f};
    verts[1].position = {4.0f, 5.0f, 6.0f};
    verts[1].normal = {0.0f, 1.0f, 0.0f};
    verts[1].texCoord0 = {1.0f, 0.0f};
    verts[1].tangent = {1.0f, 0.0f, 0.0f, 1.0f};
    verts[2].position = {7.0f, 8.0f, 9.0f};
    verts[2].normal = {0.0f, 1.0f, 0.0f};
    verts[2].texCoord0 = {0.0f, 1.0f};
    verts[2].tangent = {1.0f, 0.0f, 0.0f, 1.0f};
    std::vector<std::uint32_t> indices = {0, 1, 2};

    duct::math::AABB explicitBB{};
    explicitBB.min = {0.0f, 0.0f, 0.0f};
    explicitBB.max = {10.0f, 10.0f, 10.0f};

    duct::resource::MeshResource original(std::move(verts), std::move(indices), explicitBB, {});

    auto writeResult = duct::resource::WriteMeshToBytes(original);
    ASSERT_TRUE(writeResult.IsOk());
    auto& bytes = writeResult.Unwrap();

    auto loadResult = duct::resource::Traits<duct::resource::MeshResource>::LoadFromBytes(bytes);
    ASSERT_TRUE(loadResult.IsOk());
    auto& loaded = loadResult.Unwrap();

    const auto& bb = loaded.GetBoundingBox();
    EXPECT_TRUE(bb.min.x == 0.0f);
    EXPECT_TRUE(bb.min.y == 0.0f);
    EXPECT_TRUE(bb.min.z == 0.0f);
    EXPECT_TRUE(bb.max.x == 10.0f);
    EXPECT_TRUE(bb.max.y == 10.0f);
    EXPECT_TRUE(bb.max.z == 10.0f);
}

TEST(MeshResource, MeshResourceRegistryLoadDuctMesh) {
    auto tempDir = CreateTempDir();
    auto bytes = MakeValidBytes();
    WriteBinaryFile(tempDir / "triangle.ductmesh", bytes);

    duct::io::VFS vfs;
    SetupVFS(vfs, tempDir);

    duct::resource::Registry registry(vfs);
    auto loadResult = registry.Load<duct::resource::MeshResource>("/test/triangle.ductmesh");
    ASSERT_TRUE(loadResult.IsOk());
    auto handle = std::move(loadResult).Unwrap();

    auto getResult = registry.Get<duct::resource::MeshResource>(handle);
    ASSERT_TRUE(getResult.IsOk());
    auto& mesh = std::move(getResult).Unwrap().get();
    EXPECT_TRUE(mesh.GetVertexCount() == 3);
    EXPECT_TRUE(mesh.GetIndexCount() == 3);

    RemoveTempDir(tempDir);
}

TEST(MeshResource, MeshResourceLoadFromBytesError) {
    std::byte dummy[1] = {};
    auto result = duct::resource::Traits<duct::resource::MeshResource>::LoadFromBytes(dummy);
    ASSERT_TRUE(result.IsErr());
    EXPECT_TRUE(result.GetError().Code() == duct::ErrorCode::InvalidData);
    auto msg = result.GetError().Message();
    EXPECT_TRUE(msg.find("Data too small") != std::string_view::npos ||
                msg.find("header") != std::string_view::npos);
}
