#include "engine/core/io/atomic_file.h"
#include "engine/core/io/vfs.h"
#include "engine/resource/resource_load_queue.h"
#include "engine/resource/resource_types/lightmap_resource.h"
#include "tests/shared/temp_dir.h"

#include <algorithm>
#include <array>
#include <bit>
#include <gtest/gtest.h>
#include <limits>

namespace {

using namespace duct;
using namespace duct::resource;

auto MakeLightmap() -> LightmapResourceDesc {
    return {.sourceScene = {1, 2},
            .width = 1,
            .height = 2,
            .inputRevision = "revision",
            .dependencies = {{3, 4}},
            .surfaces = {{{5, 6}, {3, 4}, {7, 8}, {.5F, .5F, 0, .5F}},
                         {{9, 10}, {3, 4}, {7, 8}, {.5F, .5F, .5F, .5F}}},
            .pixels = std::vector<std::byte>(32, std::byte{0x3C})};
}

TEST(LightmapResource, RejectsNonFiniteHalfChannelsOnValidationWriteAndLoad) {
    const auto valid = MakeLightmap();
    const auto encoded = WriteLightmapToBytes(valid);
    ASSERT_TRUE(encoded.IsOk()) << FormatError(encoded.GetError());
    const auto replaceLastChannel = [](auto& bytes, std::uint16_t bits) {
        bytes[bytes.size() - 2] = static_cast<std::byte>(bits & 0xffU);
        bytes.back() = static_cast<std::byte>(bits >> 8);
    };
    for (const auto bits : std::array<std::uint16_t, 3>{0x7e00U, 0x7c00U, 0xfc00U}) {
        SCOPED_TRACE(bits);
        auto invalid = valid;
        replaceLastChannel(invalid.pixels, bits);
        const auto validated = ValidateLightmap(invalid);
        const auto written = WriteLightmapToBytes(invalid);
        auto bytes = encoded.Unwrap();
        replaceLastChannel(bytes, bits);
        const auto loaded = Traits<LightmapResource>::LoadFromBytes(bytes);
        ASSERT_TRUE(validated.IsErr());
        ASSERT_TRUE(written.IsErr());
        ASSERT_TRUE(loaded.IsErr());
        EXPECT_EQ(validated.GetError().Code(), ErrorCode::InvalidData);
        EXPECT_EQ(written.GetError().Code(), ErrorCode::InvalidData);
        EXPECT_EQ(loaded.GetError().Code(), ErrorCode::InvalidData);
    }
}

TEST(LightmapResource, LittleEndianLayoutAndTypedLoadQueueRoundTrip) {
    const auto desc = MakeLightmap();
    auto encoded = WriteLightmapToBytes(desc);
    ASSERT_TRUE(encoded.IsOk()) << encoded.GetError().Message();
    const auto& bytes = encoded.Unwrap();
    ASSERT_EQ(bytes.size(), 48U + 8U + 16U + 2U * 64U + 32U);
    const std::array<std::byte, 8> prefix{std::byte{'D'}, std::byte{'L'}, std::byte{'M'},
                                          std::byte{'0'}, std::byte{1}};
    EXPECT_TRUE(std::ranges::equal(prefix, std::span{bytes}.first<8>()));
    EXPECT_EQ(bytes[24], std::byte{1});
    EXPECT_EQ(bytes[28], std::byte{2});
    EXPECT_EQ(bytes[32], std::byte{2});
    EXPECT_EQ(bytes[36], std::byte{8});
    EXPECT_EQ(bytes[40], std::byte{1});
    EXPECT_EQ(bytes[44], std::byte{32});
    EXPECT_EQ(bytes[48 + 8 + 16], std::byte{5});

    const auto kind = DefaultAssetKinds().Find(asset_kind_ids::kSurfaceLightmap);
    ASSERT_TRUE(kind.IsOk()) << kind.GetError().Message();
    const auto& registered = kind.Unwrap().get();
    EXPECT_EQ(registered.fileExtension, ".ductlightmap");
    EXPECT_EQ(registered.typeName, "duct.resource.LightmapResource");
    EXPECT_EQ(registered.typeHash, Traits<LightmapResource>::GetTypeHash());

    auto temp = tests::TempDir::Create("lightmap_load_queue");
    ASSERT_TRUE(temp.IsOk()) << temp.GetError().Message();
    const auto path = temp.Unwrap().Path();
    ASSERT_TRUE(io::WriteBinaryFileAtomic(path / "surface.ductlightmap", bytes).IsOk());
    io::VFS vfs;
    ASSERT_TRUE(vfs.Mount({.virtualRoot = "/test/", .physicalRoot = path}).IsOk());
    Registry resources(vfs);
    AssetRegistry assets;
    const core::AssetId asset{11, 12};
    ASSERT_TRUE(
        assets.RegisterAsset(asset, "/test/surface.ductlightmap", registered.typeHash).IsOk());
    LoadQueue queue(resources, assets);
    auto ticket = queue.Submit(LoadRequest::For<LightmapResource>(asset));
    ASSERT_TRUE(ticket.IsOk());
    ASSERT_TRUE(queue.DrainReady().IsOk());
    auto handle = queue.GetReadyHandle<LightmapResource>(ticket.Unwrap());
    ASSERT_TRUE(handle.IsOk()) << handle.GetError().Message();
    auto loaded = resources.Get(handle.Unwrap());
    ASSERT_TRUE(loaded.IsOk());
    const auto& decoded = loaded.Unwrap().get().GetDesc();
    EXPECT_EQ(decoded.sourceScene, desc.sourceScene);
    EXPECT_EQ(decoded.width, desc.width);
    EXPECT_EQ(decoded.height, desc.height);
    EXPECT_EQ(decoded.inputRevision, desc.inputRevision);
    EXPECT_EQ(decoded.dependencies, desc.dependencies);
    ASSERT_EQ(decoded.surfaces.size(), desc.surfaces.size());
    for (std::size_t i = 0; i < decoded.surfaces.size(); ++i) {
        const auto& surface = decoded.surfaces[i];
        EXPECT_EQ(surface.entity, desc.surfaces[i].entity);
        EXPECT_EQ(surface.mesh, desc.surfaces[i].mesh);
        EXPECT_EQ(surface.artifact, desc.surfaces[i].artifact);
        EXPECT_FLOAT_EQ(surface.uvScaleBias.x, desc.surfaces[i].uvScaleBias.x);
        EXPECT_FLOAT_EQ(surface.uvScaleBias.y, desc.surfaces[i].uvScaleBias.y);
        EXPECT_FLOAT_EQ(surface.uvScaleBias.z, desc.surfaces[i].uvScaleBias.z);
        EXPECT_FLOAT_EQ(surface.uvScaleBias.w, desc.surfaces[i].uvScaleBias.w);
    }
    EXPECT_EQ(decoded.pixels, desc.pixels);
}

TEST(LightmapResource, RejectsMalformedHeaderPayloadAndSurfaces) {
    const auto valid = MakeLightmap();
    const auto encoded = WriteLightmapToBytes(valid);
    ASSERT_TRUE(encoded.IsOk());
    const auto& original = encoded.Unwrap();
    constexpr std::size_t firstSurface = 48 + 8 + 16;
    const auto expectInvalid = [](std::span<const std::byte> bytes) {
        auto result = Traits<LightmapResource>::LoadFromBytes(bytes);
        ASSERT_TRUE(result.IsErr());
        EXPECT_EQ(result.GetError().Code(), ErrorCode::InvalidData);
    };
    for (const auto offset : {0U, 24U, 32U, 40U, 44U}) {
        SCOPED_TRACE(offset);
        auto bytes = original;
        bytes[offset + 1] = std::byte{0x20};
        expectInvalid(bytes);
    }
    auto bytes = original;
    bytes[4] = std::byte{2};
    auto version = Traits<LightmapResource>::LoadFromBytes(bytes);
    ASSERT_TRUE(version.IsErr());
    EXPECT_EQ(version.GetError().Code(), ErrorCode::SchemaVersionMismatch);
    expectInvalid(std::span{original}.first(47));
    expectInvalid(std::span{original}.first(original.size() - 1));
    bytes = original;
    bytes.push_back(std::byte{0});
    expectInvalid(bytes);
    bytes = original;
    std::copy_n(bytes.data() + firstSurface, 16, bytes.data() + firstSurface + 64);
    expectInvalid(bytes);
    bytes = original;
    // uvScaleBias.w = 1.0, so scaleY + biasY exceeds 1.0.
    constexpr auto bits = std::bit_cast<std::uint32_t>(1.0F);
    for (std::size_t i = 0; i != 4; ++i)
        bytes[firstSurface + 60 + i] = static_cast<std::byte>((bits >> (8 * i)) & 0xFFU);
    expectInvalid(bytes);

    auto malformed = valid;
    malformed.width = 4097;
    EXPECT_TRUE(WriteLightmapToBytes(malformed).IsErr());
    malformed = valid;
    malformed.pixels.pop_back();
    EXPECT_TRUE(WriteLightmapToBytes(malformed).IsErr());
    malformed = valid;
    malformed.surfaces[1].entity = malformed.surfaces[0].entity;
    EXPECT_TRUE(WriteLightmapToBytes(malformed).IsErr());
    malformed = valid;
    malformed.surfaces[0].uvScaleBias.w = std::numeric_limits<float>::infinity();
    EXPECT_TRUE(WriteLightmapToBytes(malformed).IsErr());
}

} // namespace
