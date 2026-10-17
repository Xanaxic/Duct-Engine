#include "engine/core/error/result.h"
#include "engine/core/io/vfs.h"
#include "engine/core/log/log.h"
#include "engine/core/log/recent_log.h"
#include "tests/shared/temp_dir.h"

#include <filesystem>
#include <fstream>
#include <gtest/gtest.h>
#include <string>
#include <thread>
#include <vector>

using namespace duct::io;
using duct::ErrorCode;
using duct::Result;

namespace {

/// Create a temp directory for VFS tests and return its path.
auto CreateTempDir(const std::string& name) -> std::filesystem::path {
    auto dir = std::filesystem::temp_directory_path() / name;
    std::filesystem::create_directories(dir);
    return dir;
}
/// Write a text file with the given content.
void WriteFile(const std::filesystem::path& path, const std::string& content) {
    std::ofstream stream(path, std::ios::out | std::ios::binary);
    stream << content;
}

/// Write a binary file with the given bytes.
void WriteBinaryFile(const std::filesystem::path& path, const std::vector<char>& data) {
    std::ofstream stream(path, std::ios::out | std::ios::binary);
    stream.write(data.data(), static_cast<std::streamsize>(data.size()));
}

/// Remove a temp directory recursively.
void RemoveTempDir(const std::filesystem::path& dir) {
    std::error_code ec;
    std::filesystem::remove_all(dir, ec);
    (void)ec;
}

} // namespace

TEST(Vfs, MountLogNamesNewEntryBeforePrioritySort) {
    auto temp = duct::tests::TempDir::Create("vfs_mount_log").Unwrap();
    ASSERT_TRUE(duct::log::Shutdown().IsOk());
    ASSERT_TRUE(duct::log::Init({.enableConsoleSink = false, .enableFileSink = false}).IsOk());

    VFS vfs;
    ASSERT_TRUE(vfs.Mount({"/low", temp.Path(), 0}).IsOk());
    ASSERT_TRUE(vfs.Mount({"/high", temp.Path(), 10}).IsOk());

    const auto history = duct::log::SnapshotRecentEntries();
    ASSERT_FALSE(history.entries.empty());
    const auto& message = history.entries.back().entry.message;
    EXPECT_NE(message.find("Mounted '/high'"), std::string::npos) << message;
    EXPECT_NE(message.find(temp.Path().string()), std::string::npos) << message;
    EXPECT_NE(message.find("priority=10"), std::string::npos) << message;
    EXPECT_TRUE(duct::log::Shutdown().IsOk());
}

// ---------------------------------------------------------------------------
// Test 1: Basic mount + ReadText of a known file
// ---------------------------------------------------------------------------
TEST(Vfs, BasicMountAndReadText) {
    const auto dir = CreateTempDir("duct_vfs_test_readtext");
    WriteFile(dir / "hello.txt", "Hello, VFS!");

    VFS vfs;
    auto mountResult = vfs.Mount({"/data", dir, 0});
    EXPECT_TRUE(mountResult.IsOk());
    auto readResult = vfs.ReadText("/data/hello.txt");
    ASSERT_TRUE(readResult.IsOk());
    EXPECT_TRUE(readResult.Unwrap() == "Hello, VFS!");
    RemoveTempDir(dir);
}

// ---------------------------------------------------------------------------
// Test 2: Exists returns true for existing, false for non-existing
// ---------------------------------------------------------------------------
TEST(Vfs, Exists) {
    const auto dir = CreateTempDir("duct_vfs_test_exists");
    WriteFile(dir / "real.txt", "content");

    VFS vfs;
    EXPECT_TRUE(vfs.Mount({"/assets", dir, 0}).IsOk());
    EXPECT_TRUE(vfs.Exists("/assets/real.txt") == true);
    EXPECT_TRUE(vfs.Exists("/assets/nonexistent.txt") == false);
    EXPECT_TRUE(vfs.Exists("/unmounted/path.txt") == false);
    RemoveTempDir(dir);
}

// ---------------------------------------------------------------------------
// Test 3: ".." path traversal returns error
// ---------------------------------------------------------------------------
TEST(Vfs, PathTraversal) {
    const auto dir = CreateTempDir("duct_vfs_test_traversal");
    WriteFile(dir / "safe.txt", "safe");

    VFS vfs;
    EXPECT_TRUE(vfs.Mount({"/config", dir, 0}).IsOk());
    // Direct ".." traversal
    auto result1 = vfs.Resolve("/config/../secret.txt");
    ASSERT_TRUE(result1.IsErr());
    EXPECT_TRUE(result1.GetError().Code() == ErrorCode::InvalidPath);
    // Deeper traversal
    auto result2 = vfs.Resolve("/config/foo/../../etc/passwd");
    ASSERT_TRUE(result2.IsErr());
    EXPECT_TRUE(result2.GetError().Code() == ErrorCode::InvalidPath);
    // Traversal at root level
    auto result3 = vfs.Resolve("/../../../etc/passwd");
    EXPECT_TRUE(result3.IsErr());
    RemoveTempDir(dir);
}

// ---------------------------------------------------------------------------
// Test 4: Multiple mounts with different priorities
// ---------------------------------------------------------------------------
TEST(Vfs, PriorityOrdering) {
    const auto dirHigh = CreateTempDir("duct_vfs_test_high");
    const auto dirLow = CreateTempDir("duct_vfs_test_low");

    WriteFile(dirHigh / "shared.txt", "from_high");
    WriteFile(dirLow / "shared.txt", "from_low");
    WriteFile(dirLow / "low_only.txt", "only_in_low");

    VFS vfs;

    // Mount low priority first
    EXPECT_TRUE(vfs.Mount({"/assets", dirLow, 1}).IsOk());
    // Mount high priority second
    EXPECT_TRUE(vfs.Mount({"/assets", dirHigh, 10}).IsOk());
    // High priority mount should win for shared files
    auto readResult = vfs.ReadText("/assets/shared.txt");
    ASSERT_TRUE(readResult.IsOk());
    EXPECT_TRUE(readResult.Unwrap() == "from_high");
    // Low priority mount should still be accessible for unique files
    auto lowResult = vfs.ReadText("/assets/low_only.txt");
    ASSERT_TRUE(lowResult.IsOk());
    EXPECT_TRUE(lowResult.Unwrap() == "only_in_low");
    RemoveTempDir(dirHigh);
    RemoveTempDir(dirLow);
}

// ---------------------------------------------------------------------------
// Test 5: Resolve returns correct physical path
// ---------------------------------------------------------------------------
TEST(Vfs, Resolve) {
    const auto dir = CreateTempDir("duct_vfs_test_resolve");
    WriteFile(dir / "test.txt", "test");

    VFS vfs;
    EXPECT_TRUE(vfs.Mount({"/config", dir, 0}).IsOk());
    auto result = vfs.Resolve("/config/test.txt");
    ASSERT_TRUE(result.IsOk());
    auto expected = std::filesystem::weakly_canonical(dir / "test.txt");
    EXPECT_TRUE(result.Unwrap() == expected);
    RemoveTempDir(dir);
}

// ---------------------------------------------------------------------------
// Test 6: Windows backslash input normalized (platform-conditional)
// ---------------------------------------------------------------------------
TEST(Vfs, BackslashNormalization) {
    const auto dir = CreateTempDir("duct_vfs_test_backslash");
    WriteFile(dir / "file.txt", "backslash content");

    VFS vfs;
    EXPECT_TRUE(vfs.Mount({"/data", dir, 0}).IsOk());
#ifdef DUCT_PLATFORM_WINDOWS
    // On Windows, backslash input should be normalized to forward slash
    auto result = vfs.ReadText("\\data\\file.txt");
    ASSERT_TRUE(result.IsOk());
    EXPECT_TRUE(result.Unwrap() == "backslash content");
#else
    // On non-Windows, backslash is a valid filename character — skip this test.
    // Instead, verify that forward-slash paths work correctly.
    auto result = vfs.ReadText("/data/file.txt");
    ASSERT_TRUE(result.IsOk());
    EXPECT_TRUE(result.Unwrap() == "backslash content");
#endif

    RemoveTempDir(dir);
}

// ---------------------------------------------------------------------------
// Test 7: Unmount removes the mount and file no longer resolvable
// ---------------------------------------------------------------------------
TEST(Vfs, Unmount) {
    const auto dir = CreateTempDir("duct_vfs_test_unmount");
    WriteFile(dir / "gone.txt", "will be gone");

    VFS vfs;
    EXPECT_TRUE(vfs.Mount({"/temp", dir, 0}).IsOk());
    EXPECT_TRUE(vfs.GetMountCount() == 1);
    // File should be accessible before unmount
    EXPECT_TRUE(vfs.Exists("/temp/gone.txt") == true);
    // Unmount
    auto unmountResult = vfs.Unmount("/temp");
    EXPECT_TRUE(unmountResult.IsOk());
    EXPECT_TRUE(vfs.GetMountCount() == 0);
    // File should no longer be resolvable
    EXPECT_TRUE(vfs.Exists("/temp/gone.txt") == false);
    // Unmounting again should return error
    auto unmountAgain = vfs.Unmount("/temp");
    ASSERT_TRUE(unmountAgain.IsErr());
    EXPECT_TRUE(unmountAgain.GetError().Code() == ErrorCode::FileNotFound);
    RemoveTempDir(dir);
}

// ---------------------------------------------------------------------------
// Test 8: ReadBinary returns correct bytes
// ---------------------------------------------------------------------------
TEST(Vfs, ReadBinary) {
    const auto dir = CreateTempDir("duct_vfs_test_binary");
    std::vector<char> rawData = {0x00, 0x01, 0x02, static_cast<char>(0xFF),
                                 static_cast<char>(0xFE)};
    WriteBinaryFile(dir / "binary.dat", rawData);

    VFS vfs;
    EXPECT_TRUE(vfs.Mount({"/assets", dir, 0}).IsOk());
    auto result = vfs.ReadBinary("/assets/binary.dat");
    ASSERT_TRUE(result.IsOk());
    const auto& bytes = result.Unwrap();
    EXPECT_TRUE(bytes.size() == rawData.size());
    for (std::size_t i = 0; i < rawData.size(); ++i) {
        EXPECT_TRUE(static_cast<unsigned char>(bytes[i]) == static_cast<unsigned char>(rawData[i]));
    }

    RemoveTempDir(dir);
}

// ---------------------------------------------------------------------------
// Test 9: Clear removes all mounts
// ---------------------------------------------------------------------------
TEST(Vfs, Clear) {
    const auto dir1 = CreateTempDir("duct_vfs_test_clear1");
    const auto dir2 = CreateTempDir("duct_vfs_test_clear2");

    VFS vfs;
    EXPECT_TRUE(vfs.Mount({"/a", dir1, 0}).IsOk());
    EXPECT_TRUE(vfs.Mount({"/b", dir2, 0}).IsOk());
    EXPECT_TRUE(vfs.GetMountCount() == 2);
    vfs.Clear();
    EXPECT_TRUE(vfs.GetMountCount() == 0);
    // Neither mount should be resolvable
    EXPECT_TRUE(vfs.Exists("/a/anything") == false);
    EXPECT_TRUE(vfs.Exists("/b/anything") == false);
    RemoveTempDir(dir1);
    RemoveTempDir(dir2);
}

// ---------------------------------------------------------------------------
// Test 10: Mount with empty or invalid physicalRoot returns error
// ---------------------------------------------------------------------------
TEST(Vfs, InvalidMount) {
    VFS vfs;

    // Empty virtual root
    auto result1 = vfs.Mount({"", "/some/path", 0});
    ASSERT_TRUE(result1.IsErr());
    EXPECT_TRUE(result1.GetError().Code() == ErrorCode::InvalidPath);
    // Empty physical root
    auto result2 = vfs.Mount({"/config", "", 0});
    ASSERT_TRUE(result2.IsErr());
    EXPECT_TRUE(result2.GetError().Code() == ErrorCode::InvalidPath);
    // Non-existent physical root
    auto result3 = vfs.Mount({"/config", "/nonexistent_dir_that_does_not_exist_12345", 0});
    ASSERT_TRUE(result3.IsErr());
    EXPECT_TRUE(result3.GetError().Code() == ErrorCode::InvalidPath);
}

// ---------------------------------------------------------------------------
// Additional: Subdirectory resolution
// ---------------------------------------------------------------------------
TEST(Vfs, SubdirectoryResolution) {
    const auto dir = CreateTempDir("duct_vfs_test_subdir");
    std::filesystem::create_directories(dir / "sub");
    WriteFile(dir / "sub" / "nested.txt", "nested content");

    VFS vfs;
    EXPECT_TRUE(vfs.Mount({"/assets", dir, 0}).IsOk());
    auto result = vfs.ReadText("/assets/sub/nested.txt");
    ASSERT_TRUE(result.IsOk());
    EXPECT_TRUE(result.Unwrap() == "nested content");
    RemoveTempDir(dir);
}

// ---------------------------------------------------------------------------
// Additional: Same-priority mount ordering (first-mounted wins)
// ---------------------------------------------------------------------------
TEST(Vfs, SamePriorityFirstMountedWins) {
    const auto dir1 = CreateTempDir("duct_vfs_test_same1");
    const auto dir2 = CreateTempDir("duct_vfs_test_same2");

    WriteFile(dir1 / "file.txt", "first");
    WriteFile(dir2 / "file.txt", "second");

    VFS vfs;
    EXPECT_TRUE(vfs.Mount({"/data", dir1, 5}).IsOk());
    EXPECT_TRUE(vfs.Mount({"/data", dir2, 5}).IsOk());
    // Same priority: first-mounted should win
    auto result = vfs.ReadText("/data/file.txt");
    ASSERT_TRUE(result.IsOk());
    EXPECT_TRUE(result.Unwrap() == "first");
    RemoveTempDir(dir1);
    RemoveTempDir(dir2);
}

#if defined(DUCT_DEBUG) || defined(DUCT_DEVELOPMENT)
TEST(Vfs, CrossThreadAccessAsserts) {
    ::testing::FLAGS_gtest_death_test_style = "threadsafe";

    VFS vfs;
    EXPECT_DEATH(
        {
            std::thread worker([&vfs]() { (void)vfs.GetMountCount(); });
            worker.join();
        },
        "cross-thread access detected");
}
#endif

TEST(Vfs, ClonedMountsKeepPriorityFallbackAndCanTransferToWorker) {
    auto temp = duct::tests::TempDir::Create("vfs_clone").Unwrap();
    const auto low = temp.Subpath("low"), high = temp.Subpath("high");
    std::filesystem::create_directories(low);
    std::filesystem::create_directories(high);
    WriteFile(low / "fallback.txt", "fallback");
    WriteFile(low / "priority.txt", "low");
    WriteFile(high / "priority.txt", "high");
    VFS files;
    ASSERT_TRUE(files.Mount({"/assets", low, 0}).IsOk());
    ASSERT_TRUE(files.Mount({"/assets", high, 1}).IsOk());
    auto copy = files.Clone();
    files.Clear();
    std::thread worker([captured = std::move(copy)]() mutable {
        VFS owned(std::move(captured));
        auto fallback = owned.ReadText("/assets/fallback.txt");
        ASSERT_TRUE(fallback.IsOk());
        EXPECT_EQ(fallback.Unwrap(), "fallback");
        auto priority = owned.ReadText("/assets/priority.txt");
        ASSERT_TRUE(priority.IsOk());
        EXPECT_EQ(priority.Unwrap(), "high");
        EXPECT_TRUE(owned.ReadText("/assets/../escape").IsErr());
    });
    worker.join();
}
