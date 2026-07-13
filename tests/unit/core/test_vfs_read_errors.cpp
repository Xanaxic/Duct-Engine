#include "engine/core/io/vfs.h"

#include <cstddef>
#include <filesystem>
#include <fstream>
#include <gtest/gtest.h>
#include <string>
#include <thread>
#include <vector>

using duct::ErrorCode;
using duct::io::VFS;

namespace {

class TempDir {
  public:
    explicit TempDir(const char* name) : path_(std::filesystem::temp_directory_path() / name) {
        std::error_code ec;
        std::filesystem::remove_all(path_, ec);
        std::filesystem::create_directories(path_);
    }

    ~TempDir() {
        std::error_code ec;
        std::filesystem::remove_all(path_, ec);
    }

    [[nodiscard]] auto Path() const -> const std::filesystem::path& { return path_; }

  private:
    std::filesystem::path path_;
};

void WriteText(const std::filesystem::path& path, const std::string& content) {
    std::filesystem::create_directories(path.parent_path());
    std::ofstream stream(path, std::ios::out | std::ios::binary);
    stream << content;
}

void WriteBinary(const std::filesystem::path& path, const std::vector<std::byte>& content) {
    std::filesystem::create_directories(path.parent_path());
    std::ofstream stream(path, std::ios::out | std::ios::binary);
    stream.write(reinterpret_cast<const char*>(content.data()),
                 static_cast<std::streamsize>(content.size()));
}

[[nodiscard]] auto MakeMountedVfs(const std::filesystem::path& high,
                                  const std::filesystem::path& low) -> VFS {
    VFS vfs;
    EXPECT_TRUE(vfs.Mount({"/assets", low, 0}).IsOk());
    EXPECT_TRUE(vfs.Mount({"/assets", high, 10}).IsOk());
    return vfs;
}

} // namespace

TEST(VfsReadErrors, HighPriorityMissingFallsBackToLowForTextAndBinary) {
    TempDir high{"duct_vfs_read_errors_missing_high"};
    TempDir low{"duct_vfs_read_errors_missing_low"};

    WriteText(low.Path() / "shared.txt", "low text");
    const std::vector<std::byte> bytes{std::byte{0x01}, std::byte{0x02}, std::byte{0xFE}};
    WriteBinary(low.Path() / "shared.bin", bytes);

    VFS vfs = MakeMountedVfs(high.Path(), low.Path());

    auto text = vfs.ReadText("/assets/shared.txt");
    ASSERT_TRUE(text.IsOk()) << text.GetError().Message();
    EXPECT_EQ(text.Unwrap(), "low text");

    auto binary = vfs.ReadBinary("/assets/shared.bin");
    ASSERT_TRUE(binary.IsOk()) << binary.GetError().Message();
    EXPECT_EQ(binary.Unwrap(), bytes);
}

TEST(VfsReadErrors, MissingIntermediateDirectoryFallsBackToLowForTextAndBinary) {
    TempDir high{"duct_vfs_read_errors_missing_nested_high"};
    TempDir low{"duct_vfs_read_errors_missing_nested_low"};

    WriteText(low.Path() / "nested" / "shared.txt", "low nested text");
    const std::vector<std::byte> bytes{std::byte{0x03}, std::byte{0x04}};
    WriteBinary(low.Path() / "nested" / "shared.bin", bytes);

    VFS vfs = MakeMountedVfs(high.Path(), low.Path());

    auto text = vfs.ReadText("/assets/nested/shared.txt");
    ASSERT_TRUE(text.IsOk()) << text.GetError().Message();
    EXPECT_EQ(text.Unwrap(), "low nested text");

    auto binary = vfs.ReadBinary("/assets/nested/shared.bin");
    ASSERT_TRUE(binary.IsOk()) << binary.GetError().Message();
    EXPECT_EQ(binary.Unwrap(), bytes);
}

TEST(VfsReadErrors, HighPriorityDirectoryBlocksLowPriorityText) {
    TempDir high{"duct_vfs_read_errors_directory_text_high"};
    TempDir low{"duct_vfs_read_errors_directory_text_low"};

    std::filesystem::create_directories(high.Path() / "shared.txt");
    WriteText(low.Path() / "shared.txt", "low text must not be read");

    VFS vfs = MakeMountedVfs(high.Path(), low.Path());
    auto result = vfs.ReadText("/assets/shared.txt");

    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError().Code(), ErrorCode::InvalidData);
}

TEST(VfsReadErrors, HighPriorityDirectoryBlocksLowPriorityBinary) {
    TempDir high{"duct_vfs_read_errors_directory_binary_high"};
    TempDir low{"duct_vfs_read_errors_directory_binary_low"};

    std::filesystem::create_directories(high.Path() / "shared.bin");
    WriteBinary(low.Path() / "shared.bin", {std::byte{0xAA}, std::byte{0xBB}});

    VFS vfs = MakeMountedVfs(high.Path(), low.Path());
    auto result = vfs.ReadBinary("/assets/shared.bin");

    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError().Code(), ErrorCode::InvalidData);
}

TEST(VfsReadErrors, HighPriorityDanglingSymlinkBlocksLowPriorityTextAndBinary) {
    TempDir high{"duct_vfs_read_errors_dangling_symlink_high"};
    TempDir low{"duct_vfs_read_errors_dangling_symlink_low"};

    WriteText(low.Path() / "shared.txt", "low text must not be read");
    WriteBinary(low.Path() / "shared.bin", {std::byte{0xCA}, std::byte{0xFE}});

    std::error_code ec;
    std::filesystem::create_symlink(high.Path() / "missing_text_target.txt",
                                    high.Path() / "shared.txt", ec);
    if (ec) {
        GTEST_SKIP() << "File symlink creation is unavailable on this platform: " << ec.message();
    }
    std::filesystem::create_symlink(high.Path() / "missing_binary_target.bin",
                                    high.Path() / "shared.bin", ec);
    if (ec) {
        GTEST_SKIP() << "File symlink creation is unavailable on this platform: " << ec.message();
    }

    VFS vfs = MakeMountedVfs(high.Path(), low.Path());

    auto text = vfs.ReadText("/assets/shared.txt");
    ASSERT_TRUE(text.IsErr());
    EXPECT_EQ(text.GetError().Code(), ErrorCode::InvalidPath);

    auto binary = vfs.ReadBinary("/assets/shared.bin");
    ASSERT_TRUE(binary.IsErr());
    EXPECT_EQ(binary.GetError().Code(), ErrorCode::InvalidPath);
}

TEST(VfsReadErrors, HighPriorityIntermediateDanglingSymlinkBlocksLowPriorityContent) {
    TempDir high{"duct_vfs_read_errors_intermediate_symlink_high"};
    TempDir low{"duct_vfs_read_errors_intermediate_symlink_low"};

    WriteText(low.Path() / "pkg" / "shared.txt", "low nested text must not be read");
    WriteBinary(low.Path() / "pkg" / "shared.bin", {std::byte{0x0D}, std::byte{0x0A}});

    std::error_code ec;
    std::filesystem::create_directory_symlink(high.Path() / "missing_pkg_target",
                                              high.Path() / "pkg", ec);
    if (ec) {
        GTEST_SKIP() << "Directory symlink creation is unavailable on this platform: "
                     << ec.message();
    }

    VFS vfs = MakeMountedVfs(high.Path(), low.Path());

    auto text = vfs.ReadText("/assets/pkg/shared.txt");
    ASSERT_TRUE(text.IsErr());
    EXPECT_EQ(text.GetError().Code(), ErrorCode::InvalidPath);

    auto binary = vfs.ReadBinary("/assets/pkg/shared.bin");
    ASSERT_TRUE(binary.IsErr());
    EXPECT_EQ(binary.GetError().Code(), ErrorCode::InvalidPath);
}

TEST(VfsReadErrors, HighPriorityIntermediateFileBlocksLowPriorityContent) {
    TempDir high{"duct_vfs_read_errors_intermediate_file_high"};
    TempDir low{"duct_vfs_read_errors_intermediate_file_low"};

    WriteText(high.Path() / "pkg", "not a directory");
    WriteText(low.Path() / "pkg" / "shared.txt", "low nested text must not be read");
    WriteBinary(low.Path() / "pkg" / "shared.bin", {std::byte{0x11}, std::byte{0x22}});

    VFS vfs = MakeMountedVfs(high.Path(), low.Path());

    auto text = vfs.ReadText("/assets/pkg/shared.txt");
    ASSERT_TRUE(text.IsErr());
    EXPECT_EQ(text.GetError().Code(), ErrorCode::InvalidData);

    auto binary = vfs.ReadBinary("/assets/pkg/shared.bin");
    ASSERT_TRUE(binary.IsErr());
    EXPECT_EQ(binary.GetError().Code(), ErrorCode::InvalidData);
}

TEST(VfsReadErrors, ExistsRejectsSymlinkEscapingMountRoot) {
    TempDir root{"duct_vfs_exists_symlink_root"};
    TempDir outside{"duct_vfs_exists_symlink_outside"};

    WriteText(outside.Path() / "secret.txt", "secret");

    std::error_code ec;
    std::filesystem::create_symlink(outside.Path() / "secret.txt", root.Path() / "escape.txt", ec);
    if (ec) {
        GTEST_SKIP() << "File symlink creation is unavailable on this platform: " << ec.message();
    }

    VFS vfs;
    ASSERT_TRUE(vfs.Mount({"/assets", root.Path(), 0}).IsOk());

    EXPECT_FALSE(vfs.Exists("/assets/escape.txt"));

    auto read = vfs.ReadText("/assets/escape.txt");
    ASSERT_TRUE(read.IsErr());
    EXPECT_EQ(read.GetError().Code(), ErrorCode::InvalidPath);
}

TEST(VfsReadErrors, TraversalInvalidPathForTextAndBinary) {
    TempDir root{"duct_vfs_read_errors_traversal"};

    VFS vfs;
    ASSERT_TRUE(vfs.Mount({"/assets", root.Path(), 0}).IsOk());

    auto text = vfs.ReadText("/assets/../secret.txt");
    ASSERT_TRUE(text.IsErr());
    EXPECT_EQ(text.GetError().Code(), ErrorCode::InvalidPath);

    auto binary = vfs.ReadBinary("/assets/nested/../../secret.bin");
    ASSERT_TRUE(binary.IsErr());
    EXPECT_EQ(binary.GetError().Code(), ErrorCode::InvalidPath);
}

TEST(VfsReadErrors, NoMountReturnsFileNotFoundForTextAndBinary) {
    VFS vfs;

    auto text = vfs.ReadText("/assets/missing.txt");
    ASSERT_TRUE(text.IsErr());
    EXPECT_EQ(text.GetError().Code(), ErrorCode::FileNotFound);

    auto binary = vfs.ReadBinary("/assets/missing.bin");
    ASSERT_TRUE(binary.IsErr());
    EXPECT_EQ(binary.GetError().Code(), ErrorCode::FileNotFound);
}

TEST(VfsReadErrors, AllMatchingMountsMissingReturnFileNotFoundForTextAndBinary) {
    TempDir high{"duct_vfs_read_errors_all_missing_high"};
    TempDir low{"duct_vfs_read_errors_all_missing_low"};

    VFS vfs = MakeMountedVfs(high.Path(), low.Path());

    auto text = vfs.ReadText("/assets/missing.txt");
    ASSERT_TRUE(text.IsErr());
    EXPECT_EQ(text.GetError().Code(), ErrorCode::FileNotFound);

    auto binary = vfs.ReadBinary("/assets/missing.bin");
    ASSERT_TRUE(binary.IsErr());
    EXPECT_EQ(binary.GetError().Code(), ErrorCode::FileNotFound);
}

TEST(VfsReadErrors, SamePriorityFirstMountedWinsForTextAndBinary) {
    TempDir first{"duct_vfs_read_errors_same_priority_first"};
    TempDir second{"duct_vfs_read_errors_same_priority_second"};

    WriteText(first.Path() / "shared.txt", "first text");
    WriteText(second.Path() / "shared.txt", "second text");
    const std::vector<std::byte> firstBytes{std::byte{0x10}, std::byte{0x11}};
    const std::vector<std::byte> secondBytes{std::byte{0x20}, std::byte{0x21}};
    WriteBinary(first.Path() / "shared.bin", firstBytes);
    WriteBinary(second.Path() / "shared.bin", secondBytes);

    VFS vfs;
    ASSERT_TRUE(vfs.Mount({"/assets", first.Path(), 5}).IsOk());
    ASSERT_TRUE(vfs.Mount({"/assets", second.Path(), 5}).IsOk());

    auto text = vfs.ReadText("/assets/shared.txt");
    ASSERT_TRUE(text.IsOk()) << text.GetError().Message();
    EXPECT_EQ(text.Unwrap(), "first text");

    auto binary = vfs.ReadBinary("/assets/shared.bin");
    ASSERT_TRUE(binary.IsOk()) << binary.GetError().Message();
    EXPECT_EQ(binary.Unwrap(), firstBytes);
}

#if defined(DUCT_DEBUG) || defined(DUCT_DEVELOPMENT)
TEST(VfsReadErrors, CrossThreadReadAsserts) {
    ::testing::FLAGS_gtest_death_test_style = "threadsafe";

    VFS vfs;
    EXPECT_DEATH(
        {
            std::thread worker([&vfs]() { (void)vfs.ReadText("/assets/file.txt"); });
            worker.join();
        },
        "cross-thread access detected");
}
#endif
