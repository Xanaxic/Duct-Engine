#include "editor-app/app/product/editor_texture_thumbnail.h"
#include "engine/core/io/atomic_file.h"
#include "engine/core/io/vfs.h"
#include "engine/core/math/packing.h"
#include "engine/resource/resource_types/mesh_resource.h"
#include "tests/shared/temp_dir.h"
#include "tools/texture_codec/texture_codec.h"

#include <cstring>
#include <gtest/gtest.h>

namespace duct::editor {
namespace {

TEST(EditorTextureThumbnail, BuiltinMaterialSphereHasRequestedGeometryAndOutwardFaces) {
    io::VFS files;
    ASSERT_TRUE(
        files.Mount({.virtualRoot = "/engine", .physicalRoot = DUCT_ENGINE_RESOURCE_DIR}).IsOk());
    auto bytes = files.ReadBinary("/engine/preview_sphere.ductmesh");
    ASSERT_TRUE(bytes.IsOk()) << FormatError(bytes.GetError());
    auto loaded = resource::Traits<resource::MeshResource>::LoadFromBytes(bytes.Unwrap());
    ASSERT_TRUE(loaded.IsOk()) << FormatError(loaded.GetError());
    const auto& sphere = loaded.Unwrap();
    const auto vertices = sphere.GetVertices();
    const auto indices = sphere.GetIndices();
    ASSERT_EQ(vertices.size(), 33U * 17U);
    ASSERT_EQ(indices.size(), 32U * 30U * 3U);
    ASSERT_EQ(sphere.GetSubMeshes().size(), 1U);
    EXPECT_EQ(sphere.GetSubMeshes()[0].materialSlot, 0U);
    for (const auto& vertex : vertices) {
        EXPECT_NEAR(math::Length(vertex.position), .5F, 1e-5F);
        EXPECT_NEAR(math::Length(vertex.normal), 1, 1e-5F);
        EXPECT_GT(math::Dot(vertex.position, vertex.normal), .49F);
        const math::float3 tangent{vertex.tangent.x, vertex.tangent.y, vertex.tangent.z};
        EXPECT_NEAR(math::Length(tangent), 1, 1e-5F);
        EXPECT_NEAR(math::Dot(vertex.normal, tangent), 0, 1e-5F);
        EXPECT_GE(vertex.texCoord0.x, 0);
        EXPECT_LE(vertex.texCoord0.x, 1);
        EXPECT_GE(vertex.texCoord0.y, 0);
        EXPECT_LE(vertex.texCoord0.y, 1);
    }
    for (std::size_t index = 0; index < indices.size(); index += 3) {
        const auto a = vertices[indices[index]].position;
        const auto b = vertices[indices[index + 1]].position;
        const auto c = vertices[indices[index + 2]].position;
        EXPECT_GT(math::Dot(math::Cross(b - a, c - a), a + b + c), 0);
    }
}

TEST(EditorTextureThumbnail, ForwardKeyTracksAssetAndEveryDependencyArtifact) {
    const core::AssetId asset{1, 2};
    const std::array<core::ArtifactId, 3> dependencies{{{3, 4}, {5, 6}, {7, 8}}};
    const auto key = ForwardThumbnailKey(asset, dependencies);
    EXPECT_EQ(key, ForwardThumbnailKey(asset, dependencies));
    EXPECT_NE(key, ForwardThumbnailKey(core::AssetId{2, 1}, dependencies));
    for (std::size_t index = 0; index < dependencies.size(); ++index) {
        auto changed = dependencies;
        changed[index] = core::ArtifactId{10, 11};
        EXPECT_NE(key, ForwardThumbnailKey(asset, changed)) << index;
    }
}

TEST(EditorTextureThumbnail, FitsLongestEdgeWithoutUpscaling) {
    resource::TextureResource wide(256, 64, resource::TextureFormat::R8G8B8A8_UNorm,
                                   std::vector<std::byte>(256 * 64 * 4));
    const auto resized = ResizeTextureThumbnail(wide);
    EXPECT_EQ(resized.GetWidth(), 128U);
    EXPECT_EQ(resized.GetHeight(), 32U);
    resource::TextureResource small(3, 7, resource::TextureFormat::R8G8B8A8_UNorm,
                                    std::vector<std::byte>(3 * 7 * 4));
    const auto kept = ResizeTextureThumbnail(small);
    EXPECT_EQ(kept.GetWidth(), 3U);
    EXPECT_EQ(kept.GetHeight(), 7U);
}

TEST(EditorTextureThumbnail, DecodesBcSrgbBeforeResizeAndCachesTheResult) {
    auto directory = tests::TempDir::Create("bc_texture_thumbnail").Unwrap();
    std::vector<std::byte> rgba(4 * 4 * 4, std::byte{128});
    for (std::size_t i = 3; i < rgba.size(); i += 4)
        rgba[i] = std::byte{255};
    auto encoded = texture_codec::EncodeImage({4, 4, resource::TextureFormat::R8G8B8A8_SRGB, rgba},
                                              resource::TextureFormat::BC7_SRGB);
    ASSERT_TRUE(encoded.IsOk()) << FormatError(encoded.GetError());
    resource::TextureResource source(4, 4, resource::TextureFormat::BC7_SRGB,
                                     std::move(encoded).Unwrap());
    auto bytes = resource::WriteTextureToBytes(source);
    ASSERT_TRUE(bytes.IsOk()) << FormatError(bytes.GetError());
    const auto input = directory.Subpath("source.ducttex");
    const auto cache = directory.Subpath("cache.ducttex");
    ASSERT_TRUE(io::WriteBinaryFileAtomic(input, bytes.Unwrap()).IsOk());
    const std::atomic_bool cancelled{false};
    auto loaded = LoadTextureThumbnail(input, cache, cancelled);
    ASSERT_TRUE(loaded.IsOk()) << FormatError(loaded.GetError());
    EXPECT_FALSE(loaded.Unwrap().cacheHit);
    for (std::size_t channel = 0; channel < 3; ++channel)
        EXPECT_NEAR(std::to_integer<int>(loaded.Unwrap().texture.GetData()[channel]), 128, 2);
    auto cached = LoadTextureThumbnail(input, cache, cancelled);
    ASSERT_TRUE(cached.IsOk()) << FormatError(cached.GetError());
    EXPECT_TRUE(cached.Unwrap().cacheHit);
    EXPECT_EQ(cached.Unwrap().texture.GetFormat(), resource::TextureFormat::R8G8B8A8_SRGB);
}

TEST(EditorTextureThumbnail, FiltersSrgbBlackAndWhiteInLinearSpace) {
    std::vector<std::byte> bytes(256 * 4);
    for (std::size_t x = 0; x < 256; ++x) {
        for (std::size_t c = 0; c < 3; ++c)
            bytes[x * 4 + c] = x % 2 ? std::byte{255} : std::byte{0};
        bytes[x * 4 + 3] = std::byte{255};
    }
    resource::TextureResource source(256, 1, resource::TextureFormat::R8G8B8A8_SRGB,
                                     std::move(bytes));
    const auto image = ResizeTextureThumbnail(source);
    EXPECT_EQ(image.GetFormat(), resource::TextureFormat::R8G8B8A8_SRGB);
    EXPECT_EQ(std::to_integer<unsigned char>(image.GetData()[0]), 188);
    EXPECT_EQ(std::to_integer<unsigned char>(image.GetData()[3]), 255);
}

TEST(EditorTextureThumbnail, ClampsHalfFloatBeforeFiltering) {
    const std::array values{math::FloatToHalfBits(-2), math::FloatToHalfBits(4),
                            math::FloatToHalfBits(0), math::FloatToHalfBits(2)};
    const auto data = std::as_bytes(std::span{values});
    resource::TextureResource source(1, 1, resource::TextureFormat::R16G16B16A16_SFloat,
                                     {data.begin(), data.end()});
    const auto image = ResizeTextureThumbnail(source);
    const std::array expected{std::byte{0}, std::byte{255}, std::byte{0}, std::byte{255}};
    EXPECT_EQ(std::vector(image.GetData().begin(), image.GetData().end()),
              std::vector(expected.begin(), expected.end()));
}

TEST(EditorTextureThumbnail, FillsBlueAndAlphaForRgHalfFloat) {
    const std::array values{math::FloatToHalfBits(1), math::FloatToHalfBits(0)};
    const auto data = std::as_bytes(std::span{values});
    resource::TextureResource source(1, 1, resource::TextureFormat::R16G16_SFloat,
                                     {data.begin(), data.end()});
    const auto image = ResizeTextureThumbnail(source);
    EXPECT_EQ(image.GetData()[2], std::byte{0});
    EXPECT_EQ(image.GetData()[3], std::byte{255});
}

TEST(EditorTextureThumbnail, CacheKeyIncludesIdentityContentAndArtifact) {
    const core::AssetId id{1, 2};
    core::Sha256Digest content;
    const auto original = TextureThumbnailKey(id, content, {3, 4});
    EXPECT_NE(original, TextureThumbnailKey({1, 3}, content, {3, 4}));
    content.bytes[0] = std::byte{1};
    EXPECT_NE(original, TextureThumbnailKey(id, content, {3, 4}));
    EXPECT_NE(original, TextureThumbnailKey(id, {}, {3, 5}));
}

TEST(EditorTextureThumbnail, RegeneratesCorruptDiskCacheAndThenHitsIt) {
    auto created = tests::TempDir::Create("texture_thumbnail");
    ASSERT_TRUE(created.IsOk()) << created.GetError().Message();
    auto directory = std::move(created).Unwrap();
    const auto source = directory.Path() / "source.ducttex";
    const auto cache = directory.Path() / "cache.ducttex";
    resource::TextureResource texture(
        1, 1, resource::TextureFormat::R8G8B8A8_SRGB,
        {std::byte{80}, std::byte{90}, std::byte{100}, std::byte{255}});
    auto bytes = resource::WriteTextureToBytes(texture);
    ASSERT_TRUE(bytes.IsOk()) << bytes.GetError().Message();
    ASSERT_TRUE(io::WriteBinaryFileAtomic(source, bytes.Unwrap()).IsOk());
    ASSERT_TRUE(io::WriteTextFileAtomic(cache, "corrupt").IsOk());
    std::atomic_bool cancelled{false};
    auto regenerated = LoadTextureThumbnail(source, cache, cancelled);
    ASSERT_TRUE(regenerated.IsOk()) << regenerated.GetError().Message();
    EXPECT_FALSE(regenerated.Unwrap().cacheHit);
    auto hit = LoadTextureThumbnail(source, cache, cancelled);
    ASSERT_TRUE(hit.IsOk()) << hit.GetError().Message();
    EXPECT_TRUE(hit.Unwrap().cacheHit);
    EXPECT_EQ(hit.Unwrap().texture.GetData()[0], std::byte{80});
}

TEST(EditorTextureThumbnail, EvictionSkipsVisibleCellsAndInvalidatesPreviousKey) {
    ThumbnailSlots slots;
    slots.Reset(1);
    for (std::size_t i = 0; i < kThumbnailCellCount; ++i) {
        const auto reserved = slots.Reserve(std::to_string(i), 1);
        ASSERT_TRUE(reserved.has_value());
        slots.Confirm(*reserved);
    }
    const std::array visible{std::string("0")};
    slots.SetVisible(visible);
    const auto replacement = slots.Reserve("replacement", 1);
    ASSERT_TRUE(replacement.has_value());
    EXPECT_EQ(*replacement, 1U);
    EXPECT_TRUE(slots.Find("0").has_value());
    EXPECT_FALSE(slots.Find("1").has_value());
    EXPECT_FALSE(slots.Find("replacement").has_value());
    slots.Confirm(*replacement);
    EXPECT_TRUE(slots.Find("replacement").has_value());
}

TEST(EditorTextureThumbnail, EpochSwitchDiscardsOldResult) {
    ThumbnailSlots slots;
    slots.Reset(1);
    const auto old = slots.Reserve("old", 1);
    ASSERT_TRUE(old.has_value());
    slots.Confirm(*old);
    slots.Reset(2);
    EXPECT_FALSE(slots.Find("old").has_value());
    EXPECT_FALSE(slots.Reserve("old-result", 1).has_value());
    EXPECT_TRUE(slots.Reserve("current", 2).has_value());
}

} // namespace
} // namespace duct::editor
