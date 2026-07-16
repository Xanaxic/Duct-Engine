#include "engine/core/io/atomic_directory.h"

#include "tests/shared/temp_dir.h"

#include <filesystem>
#include <fstream>
#include <gtest/gtest.h>

TEST(AtomicDirectory, RenameNoReplaceCommitsToMissingTarget) {
    auto temp = duct::tests::TempDir::Create("atomic_directory_commit").Unwrap();
    const auto source = temp.Subpath("staging");
    const auto target = temp.Subpath("project");
    std::filesystem::create_directories(source);
    std::ofstream(source / "marker.txt") << "staged";

    auto result = duct::io::RenameDirectoryNoReplace(source, target);

    ASSERT_TRUE(result.IsOk()) << result.GetError().Message();
    EXPECT_FALSE(std::filesystem::exists(source));
    EXPECT_TRUE(std::filesystem::is_regular_file(target / "marker.txt"));
}

TEST(AtomicDirectory, RenameNoReplacePreservesExistingTargetAndSource) {
    auto temp = duct::tests::TempDir::Create("atomic_directory_no_replace").Unwrap();
    const auto source = temp.Subpath("staging");
    const auto target = temp.Subpath("project");
    std::filesystem::create_directories(source);
    std::filesystem::create_directories(target);
    std::ofstream(source / "marker.txt") << "staged";

    auto result = duct::io::RenameDirectoryNoReplace(source, target);

    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError().Code(), duct::ErrorCode::AlreadyExists);
    EXPECT_TRUE(std::filesystem::is_regular_file(source / "marker.txt"));
    EXPECT_TRUE(std::filesystem::is_directory(target));
}
