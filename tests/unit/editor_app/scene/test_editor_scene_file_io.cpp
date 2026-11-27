#include "editor-app/app/workbench/document/editor_scene_file_io.h"

#include "engine/core/error/error_code.h"
#include "tests/shared/temp_dir.h"

#include <gtest/gtest.h>

#include <array>
#include <cstddef>
#include <filesystem>
#include <fstream>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace {

[[nodiscard]] auto ReadBinaryFile(const std::filesystem::path& file) -> std::vector<char> {
    std::ifstream in(file, std::ios::binary);
    return std::vector<char>((std::istreambuf_iterator<char>(in)),
                             std::istreambuf_iterator<char>());
}

[[nodiscard]] auto HasTempSibling(const std::filesystem::path& root, std::string_view prefix)
    -> bool {
    for (const auto& entry : std::filesystem::directory_iterator(root)) {
        if (entry.path().filename().string().starts_with(prefix)) {
            return true;
        }
    }
    return false;
}

TEST(EditorSceneFileIo, CreatesParentDirsAndRoundTripsBytes) {
    auto temp = duct::tests::TempDir::Create("editor_scene_file_io");
    ASSERT_TRUE(temp.IsOk()) << temp.GetError().Message();
    auto directory = std::move(temp).Unwrap();
    const auto& root = directory.Path();
    const auto file = root / "nested" / "scene.bin";
    const std::array<std::byte, 4> payload{std::byte{0x01}, std::byte{0x02}, std::byte{0x7F},
                                           std::byte{0x00}};

    auto wrote = duct::editor::WriteBinaryFileAtomic(file, std::span<const std::byte>{payload});
    ASSERT_TRUE(wrote.IsOk()) << wrote.GetError().Message();

    const auto bytes = ReadBinaryFile(file);
    ASSERT_EQ(bytes.size(), payload.size());
    EXPECT_EQ(static_cast<unsigned char>(bytes[2]), 0x7F);
}

TEST(EditorSceneFileIo, ReadBinaryFileReturnsBytes) {
    auto temp = duct::tests::TempDir::Create("editor_scene_file_io");
    ASSERT_TRUE(temp.IsOk()) << temp.GetError().Message();
    auto directory = std::move(temp).Unwrap();
    const auto& root = directory.Path();
    const auto file = root / "read.bin";
    {
        std::ofstream out(file, std::ios::binary);
        out << "abc";
    }

    auto read = duct::editor::ReadBinaryFile(file);

    ASSERT_TRUE(read.IsOk()) << read.GetError().Message();
    ASSERT_EQ(read.Unwrap().size(), 3U);
    EXPECT_EQ(read.Unwrap()[0], std::byte{'a'});
    EXPECT_EQ(read.Unwrap()[2], std::byte{'c'});
}

TEST(EditorSceneFileIo, ReadBinaryFileRejectsEmptyPath) {
    auto read = duct::editor::ReadBinaryFile(std::filesystem::path{});

    ASSERT_TRUE(read.IsErr());
    EXPECT_EQ(read.GetError().Code(), duct::ErrorCode::InvalidPath);
}

TEST(EditorSceneFileIo, ReadByteLimitIsInclusiveAndOptional) {
    auto temp = duct::tests::TempDir::Create("scene_file_byte_limit").Unwrap();
    const auto file = temp.Subpath("scene.bin");
    {
        std::ofstream(file, std::ios::binary) << "abc";
    }

    auto atLimit = duct::editor::ReadBinaryFile(file, 3);
    ASSERT_TRUE(atLimit.IsOk());
    EXPECT_EQ(atLimit.Unwrap().size(), 3U);
    auto overLimit = duct::editor::ReadBinaryFile(file, 2);
    ASSERT_TRUE(overLimit.IsErr());
    EXPECT_EQ(overLimit.GetError().Code(), duct::ErrorCode::InvalidData);
    EXPECT_NE(overLimit.GetError().Message().find(file.string()), std::string_view::npos);
    EXPECT_NE(overLimit.GetError().Message().find("limit 2, actual 3"), std::string_view::npos);
    auto unlimited = duct::editor::ReadBinaryFile(file);
    ASSERT_TRUE(unlimited.IsOk());
    EXPECT_EQ(unlimited.Unwrap(), atLimit.Unwrap());
}

TEST(EditorSceneFileIo, ReadBinaryFileMissingPathIsExplicitError) {
    auto temp = duct::tests::TempDir::Create("editor_scene_file_io");
    ASSERT_TRUE(temp.IsOk()) << temp.GetError().Message();
    auto directory = std::move(temp).Unwrap();
    const auto& root = directory.Path();

    auto read = duct::editor::ReadBinaryFile(root / "missing.bin");

    ASSERT_TRUE(read.IsErr());
    EXPECT_EQ(read.GetError().Code(), duct::ErrorCode::PermissionDenied);
}

TEST(EditorSceneFileIo, OverwritingExistingDirIsNotAnError) {
    auto temp = duct::tests::TempDir::Create("editor_scene_file_io");
    ASSERT_TRUE(temp.IsOk()) << temp.GetError().Message();
    auto directory = std::move(temp).Unwrap();
    const auto& root = directory.Path();
    const auto file = root / "existing" / "scene.bin";
    std::filesystem::create_directories(file.parent_path());
    const std::array<std::byte, 1> payload{std::byte{0x2A}};

    auto wrote = duct::editor::WriteBinaryFileAtomic(file, std::span<const std::byte>{payload});

    EXPECT_TRUE(wrote.IsOk()) << wrote.GetError().Message();
}

TEST(EditorSceneFileIo, ReplacesExistingFileOnlyAfterTempWriteSucceeds) {
    auto temp = duct::tests::TempDir::Create("editor_scene_file_io");
    ASSERT_TRUE(temp.IsOk()) << temp.GetError().Message();
    auto directory = std::move(temp).Unwrap();
    const auto& root = directory.Path();
    const auto file = root / "scene.bin";
    {
        std::ofstream out(file, std::ios::binary);
        out << "old";
    }
    const std::array<std::byte, 3> payload{std::byte{'n'}, std::byte{'e'}, std::byte{'w'}};

    auto wrote = duct::editor::WriteBinaryFileAtomic(file, std::span<const std::byte>{payload});

    ASSERT_TRUE(wrote.IsOk()) << wrote.GetError().Message();
    const auto bytes = ReadBinaryFile(file);
    ASSERT_EQ(bytes.size(), 3U);
    EXPECT_EQ(bytes[0], 'n');
    EXPECT_FALSE(HasTempSibling(root, "scene.bin.tmp-"));
}

TEST(EditorSceneFileIo, ReplaceFailureLeavesExistingTargetUntouched) {
    auto temp = duct::tests::TempDir::Create("editor_scene_file_io");
    ASSERT_TRUE(temp.IsOk()) << temp.GetError().Message();
    auto directory = std::move(temp).Unwrap();
    const auto& root = directory.Path();
    const auto targetDirectory = root / "scene.bin";
    std::filesystem::create_directories(targetDirectory);
    const std::array<std::byte, 1> payload{std::byte{0x2A}};

    auto wrote =
        duct::editor::WriteBinaryFileAtomic(targetDirectory, std::span<const std::byte>{payload});

    ASSERT_TRUE(wrote.IsErr());
    EXPECT_EQ(wrote.GetError().Code(), duct::ErrorCode::PlatformFailure);
    EXPECT_NE(std::string(wrote.GetError().Message()).find("WriteBinaryFileAtomic replace"),
              std::string::npos);
    EXPECT_TRUE(std::filesystem::is_directory(targetDirectory));
    EXPECT_FALSE(HasTempSibling(root, "scene.bin.tmp-"));
}

TEST(EditorSceneFileIo, ParentPathAsFileReturnsInvalidPath) {
    auto temp = duct::tests::TempDir::Create("editor_scene_file_io");
    ASSERT_TRUE(temp.IsOk()) << temp.GetError().Message();
    auto directory = std::move(temp).Unwrap();
    const auto& root = directory.Path();
    const auto parentFile = root / "not-a-directory";
    {
        std::ofstream out(parentFile, std::ios::binary);
        out << "file";
    }
    const auto bad = parentFile / "scene.bin";
    const std::array<std::byte, 1> payload{std::byte{0x2A}};

    auto wrote = duct::editor::WriteBinaryFileAtomic(bad, std::span<const std::byte>{payload});

    ASSERT_TRUE(wrote.IsErr());
    EXPECT_EQ(wrote.GetError().Code(), duct::ErrorCode::InvalidPath);
    EXPECT_NE(std::string(wrote.GetError().Message()).find("WriteBinaryFileAtomic mkdir"),
              std::string::npos);
}

} // namespace
