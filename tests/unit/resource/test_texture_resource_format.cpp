#include "engine/core/io/vfs.h"
#include "engine/resource/resource_registry.h"
#include "engine/resource/resource_traits.h"
#include "engine/resource/resource_types/texture_resource.h"

#include <algorithm>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <gtest/gtest.h>
#include <span>
#include <sstream>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#ifdef _WIN32
#include <process.h>
#else
#include <unistd.h>
#endif

namespace {

class CountedTextureStream final : public std::stringbuf {
  public:
    explicit CountedTextureStream(std::span<const std::byte> bytes)
        : std::stringbuf(std::string(reinterpret_cast<const char*>(bytes.data()), bytes.size()),
                         std::ios::in) {}

    std::vector<std::pair<std::size_t, std::size_t>> reads;

  protected:
    auto xsgetn(char* output, std::streamsize count) -> std::streamsize override {
        const auto offset = static_cast<std::size_t>(gptr() - eback());
        const auto bytes = std::stringbuf::xsgetn(output, count);
        reads.emplace_back(offset, static_cast<std::size_t>(bytes));
        return bytes;
    }
};

auto GetProcessIdForTempDir() -> int {
#ifdef _WIN32
    return _getpid();
#else
    return getpid();
#endif
}

auto CreateTempDir() -> std::filesystem::path {
    static std::uint32_t counter = 0;
    auto dir = std::filesystem::temp_directory_path() /
               ("duct_test_tex_fmt_" + std::to_string(GetProcessIdForTempDir()) + "_" +
                std::to_string(counter++));
    std::error_code ec;
    std::filesystem::remove_all(dir, ec);
    std::filesystem::create_directories(dir);
    return dir;
}

void RemoveTempDir(const std::filesystem::path& dir) {
    std::error_code ec;
    std::filesystem::remove_all(dir, ec);
}

void WriteBinaryFile(const std::filesystem::path& path, const std::vector<std::byte>& bytes) {
    std::ofstream file(path, std::ios::binary | std::ios::trunc);
    EXPECT_TRUE(file);
    file.write(reinterpret_cast<const char*>(bytes.data()),
               static_cast<std::streamsize>(bytes.size()));
    EXPECT_TRUE(file.good());
}

void SetupVFS(duct::io::VFS& vfs, const std::filesystem::path& tempDir) {
    duct::io::MountDesc mount;
    mount.virtualRoot = "/test/";
    mount.physicalRoot = tempDir;
    auto result = vfs.Mount(mount);
    EXPECT_TRUE(result.IsOk());
}

auto MakeUnormTexture() -> duct::resource::TextureResource {
    // 2x2 RGBA8 UNorm texture: solid red
    std::vector<std::byte> pixels(16);
    pixels[0] = std::byte{0xFF}; // R
    pixels[1] = std::byte{0x00}; // G
    pixels[2] = std::byte{0x00}; // B
    pixels[3] = std::byte{0xFF}; // A
    for (int i = 1; i < 4; ++i) {
        pixels[i * 4 + 0] = std::byte{0xFF};
        pixels[i * 4 + 1] = std::byte{0x00};
        pixels[i * 4 + 2] = std::byte{0x00};
        pixels[i * 4 + 3] = std::byte{0xFF};
    }
    return duct::resource::TextureResource(2, 2, duct::resource::TextureFormat::R8G8B8A8_UNorm,
                                           std::move(pixels));
}

auto MakeSrgbTexture() -> duct::resource::TextureResource {
    std::vector<std::byte> pixels(64); // 4x4 * 4
    for (std::size_t i = 0; i < 64; i += 4) {
        pixels[i + 0] = std::byte{0x80};
        pixels[i + 1] = std::byte{0x40};
        pixels[i + 2] = std::byte{0x20};
        pixels[i + 3] = std::byte{0xFF};
    }
    return duct::resource::TextureResource(4, 4, duct::resource::TextureFormat::R8G8B8A8_SRGB,
                                           std::move(pixels));
}

auto MakeRgba16fTexture() -> duct::resource::TextureResource {
    std::vector<std::byte> pixels(32);
    const std::uint16_t px[4] = {0x3C00, 0x3800, 0x3400, 0x3C00};
    for (int i = 0; i < 4; ++i) {
        std::memcpy(pixels.data() + i * 8, px, 8);
    }
    return duct::resource::TextureResource(2, 2, duct::resource::TextureFormat::R16G16B16A16_SFloat,
                                           std::move(pixels));
}

auto MakeValidBytes() -> std::vector<std::byte> {
    auto result = duct::resource::WriteTextureToBytes(MakeUnormTexture());
    if (result.IsErr()) {
        ADD_FAILURE() << result.GetError().Message();
        return {};
    }
    return std::move(result).Unwrap();
}

// T1: Roundtrip UNorm
TEST(TextureResourceFormat, RoundtripUnorm) {
    auto original = MakeUnormTexture();
    auto writeResult = duct::resource::WriteTextureToBytes(original);
    ASSERT_TRUE(writeResult.IsOk());
    auto& bytes = writeResult.Unwrap();

    auto loadResult = duct::resource::Traits<duct::resource::TextureResource>::LoadFromBytes(bytes);
    ASSERT_TRUE(loadResult.IsOk());
    auto& loaded = loadResult.Unwrap();

    EXPECT_TRUE(loaded.GetWidth() == 2);
    EXPECT_TRUE(loaded.GetHeight() == 2);
    EXPECT_TRUE(loaded.GetFormat() == duct::resource::TextureFormat::R8G8B8A8_UNorm);
    EXPECT_TRUE(loaded.GetByteSize() == 16);
    EXPECT_TRUE(loaded.GetBytesPerPixel() == 4);

    auto origData = original.GetData();
    auto loadData = loaded.GetData();
    EXPECT_TRUE(origData.size() == loadData.size());
    for (std::size_t i = 0; i < origData.size(); ++i) {
        EXPECT_TRUE(origData[i] == loadData[i]);
    }
}

// T2: Roundtrip SRGB
TEST(TextureResourceFormat, RoundtripSrgb) {
    auto original = MakeSrgbTexture();
    auto writeResult = duct::resource::WriteTextureToBytes(original);
    ASSERT_TRUE(writeResult.IsOk());
    auto& bytes = writeResult.Unwrap();

    auto loadResult = duct::resource::Traits<duct::resource::TextureResource>::LoadFromBytes(bytes);
    ASSERT_TRUE(loadResult.IsOk());
    auto& loaded = loadResult.Unwrap();

    EXPECT_TRUE(loaded.GetFormat() == duct::resource::TextureFormat::R8G8B8A8_SRGB);
    EXPECT_TRUE(loaded.GetWidth() == 4);
    EXPECT_TRUE(loaded.GetHeight() == 4);
}

TEST(TextureResourceFormat, Rgba16fRoundTrip) {
    auto original = MakeRgba16fTexture();
    auto writeResult = duct::resource::WriteTextureToBytes(original);
    ASSERT_TRUE(writeResult.IsOk()) << writeResult.GetError().Message();
    auto& bytes = writeResult.Unwrap();

    auto loadResult = duct::resource::Traits<duct::resource::TextureResource>::LoadFromBytes(bytes);
    ASSERT_TRUE(loadResult.IsOk()) << loadResult.GetError().Message();
    auto& loaded = loadResult.Unwrap();

    EXPECT_TRUE(loaded.GetWidth() == 2);
    EXPECT_TRUE(loaded.GetHeight() == 2);
    EXPECT_TRUE(loaded.GetFormat() == duct::resource::TextureFormat::R16G16B16A16_SFloat);
    EXPECT_TRUE(loaded.GetBytesPerPixel() == 8);
    EXPECT_TRUE(loaded.GetByteSize() == 32);
    EXPECT_TRUE(std::memcmp(loaded.GetData().data(), original.GetData().data(), 32) == 0);
}

TEST(TextureResourceFormat, R16G16SFloatRoundTrip) {
    std::vector<std::byte> pixels(16, std::byte{0x42});
    duct::resource::TextureResource original(2, 2, duct::resource::TextureFormat::R16G16_SFloat,
                                             std::move(pixels));
    auto writeResult = duct::resource::WriteTextureToBytes(original);
    ASSERT_TRUE(writeResult.IsOk()) << writeResult.GetError().Message();
    auto& bytes = writeResult.Unwrap();

    auto loadResult = duct::resource::Traits<duct::resource::TextureResource>::LoadFromBytes(bytes);
    ASSERT_TRUE(loadResult.IsOk()) << loadResult.GetError().Message();
    auto& loaded = loadResult.Unwrap();

    EXPECT_TRUE(loaded.GetFormat() == duct::resource::TextureFormat::R16G16_SFloat);
    EXPECT_TRUE(loaded.GetBytesPerPixel() == 4);
    EXPECT_TRUE(loaded.GetByteSize() == 16);
    EXPECT_TRUE(std::memcmp(loaded.GetData().data(), original.GetData().data(), 16) == 0);
}

// T3: Bad magic rejected
TEST(TextureResourceFormat, BadMagic) {
    auto bytes = MakeValidBytes();
    bytes[0] = std::byte{0xFF};
    auto result = duct::resource::Traits<duct::resource::TextureResource>::LoadFromBytes(bytes);
    ASSERT_TRUE(result.IsErr());
    EXPECT_TRUE(result.GetError().Code() == duct::ErrorCode::InvalidData);
}

// T4: Bad version rejected
TEST(TextureResourceFormat, BadVersion) {
    auto bytes = MakeValidBytes();
    bytes[4] = std::byte{99};
    auto result = duct::resource::Traits<duct::resource::TextureResource>::LoadFromBytes(bytes);
    ASSERT_TRUE(result.IsErr());
    EXPECT_TRUE(result.GetError().Code() == duct::ErrorCode::InvalidData);
}

// T5: Bad flags rejected
TEST(TextureResourceFormat, BadFlags) {
    auto bytes = MakeValidBytes();
    bytes[8] = std::byte{0x01};
    auto result = duct::resource::Traits<duct::resource::TextureResource>::LoadFromBytes(bytes);
    ASSERT_TRUE(result.IsErr());
    EXPECT_TRUE(result.GetError().Code() == duct::ErrorCode::InvalidData);
}

// T6: Zero dimensions rejected
TEST(TextureResourceFormat, ZeroDimensions) {
    auto bytes = MakeValidBytes();
    // Zero width
    bytes[12] = std::byte{0x00};
    auto result = duct::resource::Traits<duct::resource::TextureResource>::LoadFromBytes(bytes);
    ASSERT_TRUE(result.IsErr());
    EXPECT_TRUE(result.GetError().Code() == duct::ErrorCode::InvalidData);
}

// T7: Bad format rejected
TEST(TextureResourceFormat, BadFormat) {
    auto bytes = MakeValidBytes();
    bytes[20] = std::byte{99};
    auto result = duct::resource::Traits<duct::resource::TextureResource>::LoadFromBytes(bytes);
    ASSERT_TRUE(result.IsErr());
    EXPECT_TRUE(result.GetError().Code() == duct::ErrorCode::InvalidData);
}

// The former reserved field now holds the mip count.
TEST(TextureResourceFormat, ZeroMipLevelsRejected) {
    auto bytes = MakeValidBytes();
    bytes[24] = std::byte{0x00};
    auto result = duct::resource::Traits<duct::resource::TextureResource>::LoadFromBytes(bytes);
    ASSERT_TRUE(result.IsErr());
    EXPECT_TRUE(result.GetError().Code() == duct::ErrorCode::InvalidData);
}

TEST(TextureResourceFormat, OldFormatRequiresReimport) {
    auto bytes = MakeValidBytes();
    bytes[4] = std::byte{1};
    auto result = duct::resource::Traits<duct::resource::TextureResource>::LoadFromBytes(bytes);
    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError().Code(), duct::ErrorCode::InvalidData);
    EXPECT_NE(result.GetError().Message().find("reimport"), std::string_view::npos);
}

TEST(TextureResourceFormat, MipChainRoundTripPreservesEachLevel) {
    std::vector<std::byte> pixels(84);
    for (std::size_t i = 0; i < pixels.size(); ++i) {
        pixels[i] = static_cast<std::byte>(i);
    }
    duct::resource::TextureResource texture(4, 4, duct::resource::TextureFormat::R8G8B8A8_UNorm,
                                            pixels, 3);
    auto bytes = duct::resource::WriteTextureToBytes(texture);
    ASSERT_TRUE(bytes.IsOk()) << bytes.GetError().Message();
    auto loaded =
        duct::resource::Traits<duct::resource::TextureResource>::LoadFromBytes(bytes.Unwrap());
    ASSERT_TRUE(loaded.IsOk()) << loaded.GetError().Message();
    EXPECT_EQ(loaded.Unwrap().GetMipLevels(), 3U);
    EXPECT_EQ(loaded.Unwrap().GetMipData(0).size(), 64U);
    EXPECT_EQ(loaded.Unwrap().GetMipData(1).size(), 16U);
    EXPECT_EQ(loaded.Unwrap().GetMipData(2).size(), 4U);
    EXPECT_EQ(loaded.Unwrap().GetMipData(1)[0], pixels[64]);
    EXPECT_EQ(loaded.Unwrap().GetMipData(2)[0], pixels[80]);
    EXPECT_EQ(loaded.Unwrap().GetByteSize(), pixels.size());
}

// T9: Size mismatch rejected (truncated + trailing)
TEST(TextureResourceFormat, SizeMismatch) {
    auto bytes = MakeValidBytes();

    // Truncated
    {
        auto truncated = std::span<const std::byte>(bytes.data(), bytes.size() / 2);
        auto result =
            duct::resource::Traits<duct::resource::TextureResource>::LoadFromBytes(truncated);
        ASSERT_TRUE(result.IsErr());
        EXPECT_TRUE(result.GetError().Code() == duct::ErrorCode::InvalidData);
    }

    // Extra trailing bytes
    {
        bytes.push_back(std::byte{0x00});
        auto result = duct::resource::Traits<duct::resource::TextureResource>::LoadFromBytes(bytes);
        ASSERT_TRUE(result.IsErr());
        EXPECT_TRUE(result.GetError().Code() == duct::ErrorCode::InvalidData);
    }
}

// T10: Load through ResourceRegistry
TEST(TextureResourceFormat, LoadThroughResourceRegistry) {
    auto tempDir = CreateTempDir();
    auto bytes = MakeValidBytes();
    WriteBinaryFile(tempDir / "test.ducttex", bytes);

    duct::io::VFS vfs;
    SetupVFS(vfs, tempDir);

    duct::resource::Registry registry(vfs);
    auto loadResult = registry.Load<duct::resource::TextureResource>("/test/test.ducttex");
    ASSERT_TRUE(loadResult.IsOk());
    auto handle = std::move(loadResult).Unwrap();

    auto getResult = registry.Get<duct::resource::TextureResource>(handle);
    ASSERT_TRUE(getResult.IsOk());
    auto& tex = std::move(getResult).Unwrap().get();
    EXPECT_TRUE(tex.GetWidth() == 2);
    EXPECT_TRUE(tex.GetHeight() == 2);
    EXPECT_TRUE(tex.GetFormat() == duct::resource::TextureFormat::R8G8B8A8_UNorm);

    RemoveTempDir(tempDir);
}

// Additional: WriteTextureToBytes rejects empty/default textures
TEST(TextureResourceFormat, WriteRejectsDefaultTexture) {
    duct::resource::TextureResource def;
    auto result = duct::resource::WriteTextureToBytes(def);
    ASSERT_TRUE(result.IsErr());
    EXPECT_TRUE(result.GetError().Code() == duct::ErrorCode::InvalidData);
}

} // namespace

TEST(TextureResourceFormat, ReadsOnlyTheHeaderAndSelectedTailAndSupportsBlockRows) {
    using namespace duct::resource;
    constexpr auto formats = {TextureFormat::R8G8B8A8_UNorm, TextureFormat::R16G16B16A16_SFloat,
                              TextureFormat::BC1_UNorm,      TextureFormat::BC3_UNorm,
                              TextureFormat::BC5_UNorm,      TextureFormat::BC6H_UFloat,
                              TextureFormat::BC7_UNorm};
    for (const auto format : formats) {
        SCOPED_TRACE(static_cast<int>(format));
        for (const auto [width, height] : {std::pair{259U, 137U}, std::pair{1U, 259U}}) {
            constexpr auto levels = 9U;
            const auto block = TextureFormatBlockLayout(format);
            std::vector<std::byte> pixels;
            for (unsigned mip = 0; mip < levels; ++mip) {
                const auto bytes = block.RowBytes((std::max)(width >> mip, 1U)) *
                                   block.Rows((std::max)(height >> mip, 1U));
                for (std::uint64_t i = 0; i < bytes; ++i)
                    pixels.push_back(static_cast<std::byte>((37 * mip + i) % 251));
            }
            const TextureResource texture(width, height, format, std::move(pixels), levels);
            auto encoded = WriteTextureToBytes(texture);
            ASSERT_TRUE(encoded.IsOk()) << encoded.GetError().Message();
            CountedTextureStream bytes(encoded.Unwrap());
            std::istream input(&bytes);
            auto result = ReadTextureFileLayout(input, encoded.Unwrap().size());
            ASSERT_TRUE(result.IsOk()) << result.GetError().Message();
            const auto& layout = result.Unwrap();
            ASSERT_EQ(layout.mipCount, levels);
            EXPECT_EQ(layout.width, width);
            EXPECT_EQ(layout.height, height);
            EXPECT_EQ(layout.format, format);
            ASSERT_EQ(bytes.reads.size(), 1U);
            EXPECT_EQ(bytes.reads.front(), (std::pair<std::size_t, std::size_t>{0, 28}));
            constexpr auto tail = 2U; // 259 -> 129 -> 64
            const auto skip = texture.GetMipData(0).size() + texture.GetMipData(1).size();
            const auto expected = texture.GetData().subspan(skip);
            std::vector<std::byte> output(expected.size());
            ASSERT_TRUE(ReadTextureMipRange(input, layout, tail, levels - tail, output).IsOk());
            ASSERT_EQ(bytes.reads.size(), 2U);
            EXPECT_EQ(bytes.reads.back(),
                      (std::pair<std::size_t, std::size_t>{28 + skip, expected.size()}));
            EXPECT_TRUE(std::ranges::equal(output, expected));

            for (unsigned mip = 0; mip < levels; ++mip) {
                const auto& level = layout.levels[mip];
                ASSERT_GT(level.blockRows, 0U);
                const auto count = static_cast<std::size_t>(level.tightRowBytes);
                const auto row = level.blockRows > 1 ? 1U : 0U;
                output.resize(count);
                ASSERT_TRUE(ReadTextureMipRows(input, layout, mip, row, 1, output).IsOk());
                EXPECT_TRUE(std::ranges::equal(
                    output, texture.GetMipData(mip).subspan(row * count, count)));
            }
        }
    }
}

class CompressedTextureFormat : public testing::TestWithParam<duct::resource::TextureFormat> {};

TEST_P(CompressedTextureFormat, RoundTripKeepsCompleteBlocksForBothTailMips) {
    using namespace duct::resource;
    const auto format = GetParam();
    const std::size_t blockBytes =
        (format == TextureFormat::BC1_UNorm || format == TextureFormat::BC1_SRGB) ? 8 : 16;
    std::vector<std::byte> pixels(blockBytes * 3);
    for (std::size_t i = 0; i < pixels.size(); ++i)
        pixels[i] = std::byte(i);
    TextureResource texture(4, 4, format, pixels, 3);
    EXPECT_EQ(texture.GetBytesPerPixel(), 0U);
    for (std::uint32_t level = 0; level < 3; ++level) {
        const auto mip = texture.GetMipData(level);
        ASSERT_EQ(mip.size(), blockBytes) << "mip=" << level;
        EXPECT_EQ(mip.front(), pixels[level * blockBytes]) << "mip=" << level;
    }
    auto bytes = WriteTextureToBytes(texture);
    ASSERT_TRUE(bytes.IsOk()) << bytes.GetError().Message();
    EXPECT_EQ(bytes.Unwrap()[4], std::byte{3});
    auto decoded = Traits<TextureResource>::LoadFromBytes(bytes.Unwrap());
    ASSERT_TRUE(decoded.IsOk()) << decoded.GetError().Message();
    EXPECT_EQ(decoded.Unwrap().GetFormat(), format);
    EXPECT_EQ(std::vector<std::byte>(decoded.Unwrap().GetData().begin(),
                                     decoded.Unwrap().GetData().end()),
              pixels);
}

INSTANTIATE_TEST_SUITE_P(BlockFormats, CompressedTextureFormat,
                         testing::Values(duct::resource::TextureFormat::BC1_UNorm,
                                         duct::resource::TextureFormat::BC1_SRGB,
                                         duct::resource::TextureFormat::BC3_UNorm,
                                         duct::resource::TextureFormat::BC3_SRGB,
                                         duct::resource::TextureFormat::BC5_UNorm,
                                         duct::resource::TextureFormat::BC7_UNorm,
                                         duct::resource::TextureFormat::BC7_SRGB,
                                         duct::resource::TextureFormat::BC6H_UFloat));

TEST(TextureResourceFormat, VersionTwoRequiresRegeneration) {
    auto bytes = MakeValidBytes();
    bytes[4] = std::byte{2};
    auto result = duct::resource::Traits<duct::resource::TextureResource>::LoadFromBytes(bytes);
    ASSERT_TRUE(result.IsErr());
    EXPECT_NE(result.GetError().Message().find("reimport"), std::string_view::npos);
}

TEST(TextureResourceFormat, TruncatedCompressedTailIsRejected) {
    using namespace duct::resource;
    TextureResource texture(4, 4, TextureFormat::BC7_UNorm, std::vector<std::byte>(48), 3);
    auto bytes = WriteTextureToBytes(texture);
    ASSERT_TRUE(bytes.IsOk());
    bytes.Unwrap().pop_back();
    auto result = Traits<TextureResource>::LoadFromBytes(bytes.Unwrap());
    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError().Code(), duct::ErrorCode::InvalidData);
}
