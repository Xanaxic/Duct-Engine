#include "editor-app/app/editor_scene_file_io.h"

#include "engine/core/error/error_code.h"

#include <gtest/gtest.h>

#include <array>
#include <cstddef>
#include <filesystem>
#include <fstream>
#include <span>
#include <string>
#include <vector>

namespace {

[[nodiscard]] auto TempRoot() -> std::filesystem::path {
    return std::filesystem::temp_directory_path() / "duct_editor_scene_file_io_tests";
}

TEST(EditorSceneFileIo, CreatesParentDirsAndRoundTripsBytes) {
    const auto root = TempRoot();
    std::filesystem::remove_all(root);
    const auto file = root / "nested" / "scene.bin";
    const std::array<std::byte, 4> payload{std::byte{0x01}, std::byte{0x02}, std::byte{0x7F},
                                           std::byte{0x00}};

    auto wrote = duct::editor::WriteBinaryFile(file, std::span<const std::byte>{payload});
    ASSERT_TRUE(wrote.IsOk()) << wrote.GetMessage();

    std::ifstream in(file, std::ios::binary);
    ASSERT_TRUE(in.good());
    std::vector<char> bytes((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    ASSERT_EQ(bytes.size(), payload.size());
    EXPECT_EQ(static_cast<unsigned char>(bytes[2]), 0x7F);
}

TEST(EditorSceneFileIo, OverwritingExistingDirIsNotAnError) {
    const auto root = TempRoot();
    std::filesystem::remove_all(root);
    const auto file = root / "existing" / "scene.bin";
    std::filesystem::create_directories(file.parent_path());
    const std::array<std::byte, 1> payload{std::byte{0x2A}};

    auto wrote = duct::editor::WriteBinaryFile(file, std::span<const std::byte>{payload});

    EXPECT_TRUE(wrote.IsOk()) << wrote.GetMessage();
}

TEST(EditorSceneFileIo, UnopenablePathReturnsInvalidPath) {
    const auto root = TempRoot();
    std::filesystem::remove_all(root);
    std::filesystem::create_directories(root);
    const std::array<std::byte, 1> payload{std::byte{0x2A}};
    const auto bad = root;

    auto wrote = duct::editor::WriteBinaryFile(bad, std::span<const std::byte>{payload});

    ASSERT_TRUE(wrote.IsErr());
    EXPECT_EQ(wrote.GetError(), duct::ErrorCode::InvalidPath);
    EXPECT_NE(std::string(wrote.GetMessage()).find("WriteBinaryFile open"), std::string::npos);
}

} // namespace
