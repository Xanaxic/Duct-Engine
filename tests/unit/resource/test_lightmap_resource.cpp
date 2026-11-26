#include "engine/core/io/atomic_file.h"
#include "engine/core/io/vfs.h"
#include "engine/resource/resource_load_queue.h"
#include "engine/resource/resource_types/lightmap_codec.h"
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
            .pageWidth = 1,
            .pageHeight = 2,
            .inputRevision = "revision",
            .dependencies = {{3, 4}},
            .surfaces = {{{5, 6}, {3, 4}, {7, 8}, {.5F, .5F, 0, .5F}},
                         {{9, 10}, {3, 4}, {7, 8}, {.5F, .5F, .5F, .5F}}},
            .planes = LightmapPlaneSource::FromMemory(std::vector<std::byte>(32, std::byte{0x3C}))};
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
        std::vector<std::byte> payload(32, std::byte{0x3C});
        replaceLastChannel(payload, bits);
        invalid.planes = LightmapPlaneSource::FromMemory(std::move(payload));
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
    ASSERT_EQ(bytes.size(), 56U + 8U + 16U + 2U * 80U + 32U);
    const std::array<std::byte, 8> prefix{std::byte{'D'}, std::byte{'L'}, std::byte{'M'},
                                          std::byte{'0'}, std::byte{2}};
    EXPECT_TRUE(std::ranges::equal(prefix, std::span{bytes}.first<8>()));
    EXPECT_EQ(bytes[24], std::byte{1});
    EXPECT_EQ(bytes[28], std::byte{2});
    EXPECT_EQ(bytes[32], std::byte{1});
    EXPECT_EQ(bytes[36], std::byte{2});
    EXPECT_EQ(bytes[40], std::byte{8});
    EXPECT_EQ(bytes[44], std::byte{1});
    EXPECT_EQ(bytes[48], std::byte{32});
    EXPECT_EQ(bytes[56 + 8 + 16], std::byte{5});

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
    EXPECT_EQ(decoded.pageWidth, desc.pageWidth);
    EXPECT_EQ(decoded.pageHeight, desc.pageHeight);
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
    std::array<std::byte, 16> l1{};
    const auto rows = decoded.ReadPlaneRows(0, 1, 0, 2, l1, 8);
    ASSERT_TRUE(rows.IsOk()) << FormatError(rows.GetError());
    EXPECT_TRUE(std::ranges::all_of(l1, [](auto b) { return b == std::byte{0x3C}; }));
}

TEST(LightmapResource, RejectsMalformedHeaderPayloadAndSurfaces) {
    const auto valid = MakeLightmap();
    const auto encoded = WriteLightmapToBytes(valid);
    ASSERT_TRUE(encoded.IsOk());
    const auto& original = encoded.Unwrap();
    constexpr std::size_t firstSurface = 56 + 8 + 16;
    const auto expectInvalid = [](std::span<const std::byte> bytes) {
        auto result = Traits<LightmapResource>::LoadFromBytes(bytes);
        ASSERT_TRUE(result.IsErr());
        EXPECT_EQ(result.GetError().Code(), ErrorCode::InvalidData);
    };
    for (const auto offset : {0U, 24U, 32U, 36U, 40U, 44U, 48U}) {
        SCOPED_TRACE(offset);
        auto bytes = original;
        bytes[offset + 1] = std::byte{0x20};
        expectInvalid(bytes);
    }
    auto bytes = original;
    bytes[4] = std::byte{3};
    auto version = Traits<LightmapResource>::LoadFromBytes(bytes);
    ASSERT_TRUE(version.IsErr());
    EXPECT_EQ(version.GetError().Code(), ErrorCode::SchemaVersionMismatch);
    expectInvalid(std::span{original}.first(55));
    expectInvalid(std::span{original}.first(original.size() - 1));
    bytes = original;
    bytes.push_back(std::byte{0});
    expectInvalid(bytes);
    bytes = original;
    std::copy_n(bytes.data() + firstSurface, 16, bytes.data() + firstSurface + 80);
    expectInvalid(bytes);
    bytes = original;
    // uvScaleBias.w = 1.0, so scaleY + biasY exceeds 1.0.
    constexpr auto bits = std::bit_cast<std::uint32_t>(1.0F);
    for (std::size_t i = 0; i != 4; ++i)
        bytes[firstSurface + 76 + i] = static_cast<std::byte>((bits >> (8 * i)) & 0xFFU);
    expectInvalid(bytes);

    auto malformed = valid;
    malformed.planes = LightmapPlaneSource::FromMemory(std::vector<std::byte>(31));
    EXPECT_TRUE(WriteLightmapToBytes(malformed).IsErr());
    malformed = valid;
    malformed.surfaces[1].entity = malformed.surfaces[0].entity;
    EXPECT_TRUE(WriteLightmapToBytes(malformed).IsErr());
    malformed = valid;
    malformed.surfaces[0].uvScaleBias.w = std::numeric_limits<float>::infinity();
    EXPECT_TRUE(WriteLightmapToBytes(malformed).IsErr());
}

TEST(LightmapResource, V1FixtureMapsTwoOriginalHalfPagesWithoutChangingTheRect) {
    constexpr std::string_view hex =
        "444c4d300100000001000000000000000200000000000000"
        "010000000100000001000000000000000000000010000000"
        "0500000000000000060000000000000003000000000000000400000000000000"
        "070000000000000008000000000000000000003f0000803e0000003e0000403f"
        "003c00400042003c00340038003a003c";
    const auto digit = [](char c) { return c <= '9' ? c - '0' : c - 'a' + 10; };
    std::vector<std::byte> bytes;
    for (std::size_t i = 0; i < hex.size(); i += 2)
        bytes.push_back(static_cast<std::byte>(16 * digit(hex[i]) + digit(hex[i + 1])));
    const auto loaded = Traits<LightmapResource>::LoadFromBytes(bytes);
    ASSERT_TRUE(loaded.IsOk()) << FormatError(loaded.GetError());
    const auto& desc = loaded.Unwrap().GetDesc();
    ASSERT_EQ(desc.surfaces.size(), 1U);
    const auto& surface = desc.surfaces.front();
    EXPECT_EQ(desc.pageCount, 1U);
    EXPECT_EQ(surface.pageIndex, 0U);
    EXPECT_EQ(surface.tilesX, 1U);
    EXPECT_EQ(surface.tilesY, 1U);
    EXPECT_FLOAT_EQ(surface.uvScaleBias.z, .125F);
    EXPECT_FLOAT_EQ(surface.uvScaleBias.w, .75F);
    for (std::uint32_t plane = 0; plane != 2; ++plane) {
        std::array<std::byte, 8> row{};
        const auto read = desc.ReadPlaneRows(0, plane, 0, 1, row, row.size());
        ASSERT_TRUE(read.IsOk()) << FormatError(read.GetError());
        EXPECT_TRUE(std::ranges::equal(row, std::span{bytes}.subspan(112 + 8 * plane, 8)));
    }
}

TEST(LightmapResource, WritesDeterministicMultipageMetadataAndRejectsExclusiveOverlap) {
    auto desc = MakeLightmap();
    desc.pageWidth = desc.pageHeight = 5;
    desc.pageCount = 5;
    desc.surfaces[0].tilesX = desc.surfaces[0].tilesY = 2;
    desc.surfaces[1].pageIndex = 4;
    desc.dependencies.push_back({1, 3});
    std::vector<std::byte> pixels(5 * 5 * 5 * 16);
    const auto planeOffset = (2 * 4 + 1) * 5 * 5 * 8;
    pixels[planeOffset + 1] = std::byte{0x3c};
    desc.planes = LightmapPlaneSource::FromMemory(pixels);
    const auto original = WriteLightmapToBytes(desc);
    ASSERT_TRUE(original.IsOk()) << FormatError(original.GetError());
    std::ranges::reverse(desc.surfaces);
    std::ranges::reverse(desc.dependencies);
    const auto shuffled = WriteLightmapToBytes(desc);
    ASSERT_TRUE(shuffled.IsOk()) << FormatError(shuffled.GetError());
    EXPECT_EQ(original.Unwrap(), shuffled.Unwrap());
    const auto loaded = Traits<LightmapResource>::LoadFromBytes(shuffled.Unwrap());
    ASSERT_TRUE(loaded.IsOk()) << FormatError(loaded.GetError());
    std::array<std::byte, 96> output{};
    output[40] = std::byte{0x11}; // Padding must not be read from disk.
    const auto rows = loaded.Unwrap().GetDesc().ReadPlaneRows(4, 1, 0, 2, output, 48);
    ASSERT_TRUE(rows.IsOk()) << FormatError(rows.GetError());
    EXPECT_EQ(output[1], std::byte{0x3c});
    EXPECT_EQ(output[40], std::byte{0x11});
    EXPECT_EQ(output[49], std::byte{0});
    desc.surfaces[0].pageIndex = 3;
    const auto overlap = EncodeLightmapHeader(desc);
    ASSERT_TRUE(overlap.IsErr());
    EXPECT_EQ(overlap.GetError().Code(), ErrorCode::InvalidData);
}

TEST(LightmapResource, Uses64BitPayloadLengthBeforeAllocating) {
    auto desc = MakeLightmap();
    desc.pageWidth = desc.pageHeight = 16384;
    desc.pageCount = 2;
    const auto bytes = LightmapPixelBytes(desc.pageWidth, desc.pageHeight, desc.pageCount);
    ASSERT_TRUE(bytes.IsOk()) << FormatError(bytes.GetError());
    EXPECT_EQ(bytes.Unwrap(), 1ULL << 33);
    const auto prefix = EncodeLightmapHeader(desc);
    ASSERT_TRUE(prefix.IsOk()) << FormatError(prefix.GetError());
    EXPECT_EQ(prefix.Unwrap()[52], std::byte{2});
    const auto truncated = Traits<LightmapResource>::LoadFromBytes(prefix.Unwrap());
    ASSERT_TRUE(truncated.IsErr());
    EXPECT_EQ(truncated.GetError().Code(), ErrorCode::InvalidData);
    const auto overflow = LightmapPixelBytes(0xffff'ffffU, 0xffff'ffffU, 2);
    ASSERT_TRUE(overflow.IsErr());
    EXPECT_EQ(overflow.GetError().Code(), ErrorCode::InvalidData);
}

} // namespace
