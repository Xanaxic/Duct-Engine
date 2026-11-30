#include "engine/application/pipeline_cache_file.h"

#include "engine/core/io/atomic_file.h"
#include "tests/shared/temp_dir.h"

#include <gtest/gtest.h>

#include <barrier>
#include <charconv>
#include <fstream>
#include <thread>

namespace {
using namespace duct;
using namespace duct::app;
using namespace duct::rhi;

constexpr std::string_view kGolden =
    "4455435450534f000100a800010000000300000001000000de100000042d0000"
    "f0debc9a78563412410000000000000000000000000000004200000000000000"
    "0000000000000000000000000000000000000000000000004300000000000000"
    "0000000000000000000000000000000000000000000000000200000020000000"
    "030000000000000004b6734288d88e17f5f4289daf4f4fcc6bfe4d1f7819751c"
    "1274d13c1a90507e1a0000000000000000000000000000000000000000000000"
    "00000000000000005e0000000000000000000000000000000000000000000000"
    "0000000000000000a0b0c0";
static_assert(kGolden.size() == 2 * (168 + 2 * 32 + 3));

auto GoldenBytes() -> std::vector<std::byte> {
    std::vector<std::byte> bytes;
    for (std::size_t i = 0; i < kGolden.size(); i += 2) {
        unsigned value{};
        const auto result = std::from_chars(kGolden.data() + i, kGolden.data() + i + 2, value, 16);
        EXPECT_EQ(result.ec, std::errc{});
        bytes.push_back(static_cast<std::byte>(value));
    }
    return bytes;
}

void RecomputeChecksum(std::vector<std::byte>& bytes) {
    const auto view = std::span{bytes};
    core::Sha256Hasher hash;
    hash.Update(view.first(136));
    hash.Update(view.subspan(168));
    std::ranges::copy(hash.Digest().bytes, bytes.begin() + 136);
}

class PipelineCacheFileTest : public testing::Test {
  protected:
    void SetUp() override {
        auto temp = tests::TempDir::Create("pso-file");
        ASSERT_TRUE(temp.IsOk()) << FormatError(temp.GetError());
        temp_.emplace(std::move(temp).Unwrap());
        file.path = temp_->Path() / "pipelines.bin";
        file.identity.backend = Backend::Vulkan;
        file.identity.vendorId = 0x10de;
        file.identity.deviceId = 0x2d04;
        file.identity.driverVersion = 0x123456789abcdef0ULL;
        file.identity.cacheUuid[0] = std::byte{0x41};
        file.manifest.bytes[0] = std::byte{0x42};
        file.identity.backendProfileDigest.bytes[0] = std::byte{0x43};
        seed.directory.resize(2);
        seed.directory[0].bytes[0] = std::byte{0x1a};
        seed.directory[1].bytes[0] = std::byte{0x5e};
        seed.nativeBlob = {std::byte{0xa0}, std::byte{0xb0}, std::byte{0xc0}};
    }

    PipelineCacheFile file;
    PipelineCacheSeed seed;

  private:
    std::optional<tests::TempDir> temp_;
};

TEST_F(PipelineCacheFileTest, WritesExactV1BytesAndRecoversBothPayloads) {
    const auto written = WritePipelineCacheFile(file, seed);
    ASSERT_TRUE(written.IsOk()) << FormatError(written.GetError());
    const auto expected = GoldenBytes();
    ASSERT_EQ(std::filesystem::file_size(file.path), expected.size());
    std::vector<std::byte> bytes(expected.size());
    std::ifstream input(file.path, std::ios::binary);
    input.read(reinterpret_cast<char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
    ASSERT_TRUE(input.good());
    EXPECT_EQ(bytes, expected);
    auto loaded = ReadPipelineCacheFile(file);
    ASSERT_TRUE(loaded.IsOk()) << FormatError(loaded.GetError());
    ASSERT_TRUE(loaded.Unwrap().has_value());
    EXPECT_EQ(loaded.Unwrap()->directory, seed.directory);
    EXPECT_EQ(loaded.Unwrap()->nativeBlob, seed.nativeBlob);
}

TEST_F(PipelineCacheFileTest, RejectsIncompatibleHeadersWithValidPayloadChecksum) {
    struct Change {
        std::size_t offset;
        std::string_view detail;
    };
    const std::array changes{Change{8, "file format version"},
                             Change{10, "header size"},
                             Change{12, "RHI cache ABI"},
                             Change{16, "schema"},
                             Change{20, "backend"},
                             Change{24, "vendor"},
                             Change{28, "device"},
                             Change{32, "driver version"},
                             Change{40, "UUID"},
                             Change{56, "shader manifest"},
                             Change{88, "backend profile"}};
    for (const auto& change : changes) {
        SCOPED_TRACE(change.detail);
        auto bytes = GoldenBytes();
        bytes[change.offset] ^= std::byte{1};
        RecomputeChecksum(bytes);
        ASSERT_TRUE(io::WriteBinaryFileAtomic(file.path, bytes).IsOk());
        auto result = ReadPipelineCacheFile(file);
        ASSERT_TRUE(result.IsErr());
        EXPECT_EQ(result.GetError().Code(), ErrorCode::FileCorrupted);
        EXPECT_NE(result.GetError().Message().find(change.detail), std::string_view::npos);
    }
}

TEST_F(PipelineCacheFileTest, MissingIsColdButTruncationAndTrailingBytesAreRejected) {
    auto missing = ReadPipelineCacheFile(file);
    ASSERT_TRUE(missing.IsOk());
    EXPECT_FALSE(missing.Unwrap().has_value());
    for (const auto size : {0U, 167U, 168U, 234U, 236U}) {
        SCOPED_TRACE(size);
        auto bytes = GoldenBytes();
        bytes.resize(size);
        ASSERT_TRUE(io::WriteBinaryFileAtomic(file.path, bytes).IsOk());
        const auto result = ReadPipelineCacheFile(file);
        ASSERT_TRUE(result.IsErr());
        EXPECT_EQ(result.GetError().Code(), ErrorCode::FileCorrupted);
    }
}

TEST_F(PipelineCacheFileTest, RejectsOverflowAndBadPermutationBeforeUsingNativeData) {
    const auto tryBytes = [&](const std::vector<std::byte>& bytes) {
        ASSERT_TRUE(io::WriteBinaryFileAtomic(file.path, bytes).IsOk());
        const auto result = ReadPipelineCacheFile(file);
        ASSERT_TRUE(result.IsErr());
        EXPECT_EQ(result.GetError().Code(), ErrorCode::FileCorrupted);
    };
    auto bytes = GoldenBytes();
    bytes[234] ^= std::byte{1};
    ASSERT_NO_FATAL_FAILURE(tryBytes(bytes));
    bytes = GoldenBytes();
    bytes[122] = std::byte{2};
    RecomputeChecksum(bytes);
    ASSERT_NO_FATAL_FAILURE(tryBytes(bytes));
    bytes = GoldenBytes();
    bytes[135] = std::byte{0x80};
    RecomputeChecksum(bytes);
    ASSERT_NO_FATAL_FAILURE(tryBytes(bytes));
    for (const auto first : {std::byte{0x5e}, std::byte{0xfe}}) {
        bytes = GoldenBytes();
        bytes[168] = first;
        RecomputeChecksum(bytes);
        ASSERT_NO_FATAL_FAILURE(tryBytes(bytes));
    }
}

TEST_F(PipelineCacheFileTest, InvalidExportLeavesExistingFileUsable) {
    ASSERT_TRUE(WritePipelineCacheFile(file, seed).IsOk());
    auto invalid = seed;
    invalid.nativeBlob.clear();
    EXPECT_TRUE(WritePipelineCacheFile(file, invalid).IsErr());
    auto loaded = ReadPipelineCacheFile(file);
    ASSERT_TRUE(loaded.IsOk());
    ASSERT_TRUE(loaded.Unwrap());
    EXPECT_EQ(loaded.Unwrap()->nativeBlob, seed.nativeBlob);
}

TEST_F(PipelineCacheFileTest, ConcurrentWritersLeaveOneCompleteFile) {
    auto other = seed;
    other.directory[0].bytes[2] = std::byte{0x7f};
    other.nativeBlob.resize(120'001, std::byte{0x37});
    std::barrier begin(2);
    bool firstOk = false, secondOk = false;
    {
        std::jthread first([&] {
            begin.arrive_and_wait();
            firstOk = WritePipelineCacheFile(file, seed).IsOk();
        });
        std::jthread second([&] {
            begin.arrive_and_wait();
            secondOk = WritePipelineCacheFile(file, other).IsOk();
        });
    }
    ASSERT_TRUE(firstOk);
    ASSERT_TRUE(secondOk);
    auto read = ReadPipelineCacheFile(file);
    ASSERT_TRUE(read.IsOk()) << FormatError(read.GetError());
    ASSERT_TRUE(read.Unwrap().has_value());
    const auto& expected =
        read.Unwrap()->nativeBlob.size() == seed.nativeBlob.size() ? seed : other;
    EXPECT_EQ(read.Unwrap()->nativeBlob, expected.nativeBlob);
    EXPECT_EQ(read.Unwrap()->directory, expected.directory);
}

} // namespace
