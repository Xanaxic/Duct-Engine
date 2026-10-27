#include "engine/core/io/atomic_file.h"

#include "tests/shared/temp_dir.h"

#include <algorithm>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <gtest/gtest.h>
#include <iterator>
#include <string>

namespace {

auto ReadText(const std::filesystem::path& path) -> std::string {
    std::ifstream input(path, std::ios::binary);
    return {std::istreambuf_iterator<char>(input), std::istreambuf_iterator<char>()};
}

} // namespace

TEST(AtomicFile, ReplacesExistingContentsAndLeavesNoTempFile) {
    auto temp = duct::tests::TempDir::Create("atomic_file_replace").Unwrap();
    const auto target = temp.Subpath("saved.txt");
    std::ofstream(target) << "previous contents";

    auto result = duct::io::WriteTextFileAtomic(target, "saved");

    ASSERT_TRUE(result.IsOk()) << result.GetError().Message();
    EXPECT_EQ(ReadText(target), "saved");
    EXPECT_EQ(std::distance(std::filesystem::directory_iterator(temp.Path()),
                            std::filesystem::directory_iterator()),
              1);
    ASSERT_TRUE(duct::io::WriteTextFileAtomic(target, "").IsOk());
    EXPECT_TRUE(ReadText(target).empty());
}

TEST(AtomicFile, LongTargetsAndTempSuffixesPreserveAtomicReplacement) {
    auto temp = duct::tests::TempDir::Create("atomic_long_path").Unwrap();
    const auto directory = temp.Subpath(std::string(40, 'd'));
    std::filesystem::create_directories(directory);
    // One target fits Win32 MAX_PATH but its sibling temp does not; the other matches the
    // 265-character lighting recipe that failed during real Editor publication.
    for (const std::size_t length : {255U, 265U}) {
        SCOPED_TRACE(length);
        const std::string suffix = ".ductbake";
        ASSERT_LT(directory.native().size() + suffix.size() + 1, length);
        const auto target =
            directory /
            (std::string(length - directory.native().size() - suffix.size() - 1, 'r') + suffix);
        ASSERT_EQ(target.native().size(), length);
        std::ofstream(target, std::ios::binary) << "previous";
        ASSERT_EQ(ReadText(target), "previous") << "the target must be independently writable";

        const auto replaced = duct::io::WriteTextFileAtomic(target, "complete");
        EXPECT_TRUE(replaced.IsOk()) << duct::FormatError(replaced.GetError());
        if (replaced.IsErr())
            continue;
        EXPECT_EQ(ReadText(target), "complete");
        bool wrote = false;
        const auto failed = duct::io::WriteBinaryStreamAtomic(
            target, [&](std::span<std::byte> buffer) -> duct::Result<std::size_t> {
                if (wrote)
                    return duct::Result<std::size_t>::Err(
                        duct::ErrorCode::InvalidState, "source failed", duct::ErrorSubsystem::IO);
                wrote = true;
                buffer.front() = std::byte{'x'};
                return duct::Result<std::size_t>::Ok(1);
            });
        ASSERT_TRUE(failed.IsErr());
        EXPECT_EQ(failed.GetError().Code(), duct::ErrorCode::InvalidState);
        EXPECT_EQ(ReadText(target), "complete");
    }
    EXPECT_EQ(std::distance(std::filesystem::directory_iterator(directory),
                            std::filesystem::directory_iterator()),
              2);
}

TEST(AtomicFile, FailedReplacementPreservesTargetAndCleansTempFile) {
    auto temp = duct::tests::TempDir::Create("atomic_file_failure").Unwrap();
    const auto target = temp.Subpath("directory");
    std::filesystem::create_directory(target);
    std::ofstream(target / "marker") << "preserved";

    auto result = duct::io::WriteTextFileAtomic(target, "replacement");

    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError().Code(), duct::ErrorCode::PlatformFailure);
    EXPECT_TRUE(result.GetError().NativeCode().has_value());
    EXPECT_EQ(ReadText(target / "marker"), "preserved");
    EXPECT_EQ(std::distance(std::filesystem::directory_iterator(temp.Path()),
                            std::filesystem::directory_iterator()),
              1);
}

TEST(AtomicFile, RetriesCollisionsWithoutTruncatingExistingFiles) {
    // A fresh process guarantees the private counter starts at one, independent of test order.
    GTEST_FLAG_SET(death_test_style, "threadsafe");
#if defined(_WIN32)
    const auto processId = _getpid();
#else
    const auto processId = getpid();
#endif
    ASSERT_EXIT(
        {
            {
                auto temp = duct::tests::TempDir::Create("atomic_file_collisions").Unwrap();
                const auto target = temp.Subpath("saved.txt");
                const auto prefix = target.string() + ".tmp-" + std::to_string(processId) + "-";
                for (int i = 1; i <= 3; ++i) {
                    std::ofstream(prefix + std::to_string(i)) << "existing";
                }
                auto result = duct::io::WriteTextFileAtomic(target, "saved");
                EXPECT_TRUE(result.IsOk());
                EXPECT_EQ(ReadText(target), "saved");
                for (int i = 1; i <= 3; ++i) {
                    EXPECT_EQ(ReadText(prefix + std::to_string(i)), "existing");
                }
                EXPECT_EQ(std::distance(std::filesystem::directory_iterator(temp.Path()),
                                        std::filesystem::directory_iterator()),
                          4);
            }
            std::exit(::testing::Test::HasFailure() ? 1 : 0);
        },
        ::testing::ExitedWithCode(0), "");
}

TEST(AtomicFile, StreamPublishesCompleteUnevenChunksAndSupportsEmptyFiles) {
    auto temp = duct::tests::TempDir::Create("atomic_stream").Unwrap();
    const auto target = temp.Subpath("saved.bin");
    const std::string contents(180123, 's');
    std::size_t offset = 0;
    auto result = duct::io::WriteBinaryStreamAtomic(
        target, [&](std::span<std::byte> buffer) -> duct::Result<std::size_t> {
            const auto count =
                std::min({buffer.size(), contents.size() - offset, std::size_t{1031}});
            std::memcpy(buffer.data(), contents.data() + offset, count);
            offset += count;
            return duct::Result<std::size_t>::Ok(count);
        });
    ASSERT_TRUE(result.IsOk()) << duct::FormatError(result.GetError());
    EXPECT_EQ(ReadText(target), contents);
    ASSERT_TRUE(duct::io::WriteBinaryStreamAtomic(target, [](auto) {
                    return duct::Result<std::size_t>::Ok(0);
                }).IsOk());
    EXPECT_TRUE(ReadText(target).empty());
}

TEST(AtomicFile, StreamReaderFailureAfterPartialWritePreservesPreviousTarget) {
    auto temp = duct::tests::TempDir::Create("atomic_stream_failure").Unwrap();
    const auto target = temp.Subpath("saved.bin");
    ASSERT_TRUE(duct::io::WriteTextFileAtomic(target, "previous").IsOk());
    bool wrote = false;
    auto result = duct::io::WriteBinaryStreamAtomic(
        target, [&](std::span<std::byte> buffer) -> duct::Result<std::size_t> {
            if (wrote)
                return duct::Result<std::size_t>::Err(duct::ErrorCode::InvalidState,
                                                      "source changed", duct::ErrorSubsystem::IO);
            wrote = true;
            buffer.front() = std::byte{'x'};
            return duct::Result<std::size_t>::Ok(1);
        });
    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError().Code(), duct::ErrorCode::InvalidState);
    EXPECT_EQ(ReadText(target), "previous");
    EXPECT_EQ(std::distance(std::filesystem::directory_iterator(temp.Path()),
                            std::filesystem::directory_iterator()),
              1);
}
