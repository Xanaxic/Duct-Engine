#include "editor-app/app/launcher/project_launcher_dialogs.h"

#include "engine/core/error/error_code.h"

#include <gtest/gtest.h>

#include <array>
#include <filesystem>
#include <string_view>

TEST(ProjectLauncherDialogs, CopyDialogPathToBufferReplacesExistingText) {
    std::array<char, 64> buffer{};
    buffer[0] = 'o';
    buffer[1] = 'l';
    buffer[2] = 'd';

    const auto copied = duct::editor::CopyDialogPathToBuffer(
        std::filesystem::path{"C:/Duct/Project.ductproj"}, buffer, "project");

    ASSERT_TRUE(copied.IsOk()) << copied.GetMessage();
    EXPECT_EQ(std::string_view(buffer.data()), "C:/Duct/Project.ductproj");
}

TEST(ProjectLauncherDialogs, CopyDialogPathToBufferRejectsTooLongPathWithoutTruncating) {
    std::array<char, 8> buffer{};
    buffer[0] = 'k';
    buffer[1] = 'e';
    buffer[2] = 'p';
    buffer[3] = 't';

    const auto copied = duct::editor::CopyDialogPathToBuffer(
        std::filesystem::path{"C:/too/long/project.ductproj"}, buffer, "project");

    ASSERT_TRUE(copied.IsErr());
    EXPECT_EQ(copied.GetError(), duct::ErrorCode::InvalidData);
    EXPECT_EQ(std::string_view(buffer.data()), "kept");
}

TEST(ProjectLauncherDialogs, OpenProjectDialogUsesDuctProjectFilterAndCurrentParent) {
    auto desc = duct::editor::BuildOpenProjectDialogDesc(
        nullptr, std::filesystem::path{"C:/Duct/Projects/Sample/Sample.ductproj"});

    EXPECT_EQ(desc.title, "Open Project");
    ASSERT_EQ(desc.filters.size(), 1U);
    EXPECT_EQ(desc.filters[0].name, "Duct Project");
    EXPECT_EQ(desc.filters[0].pattern, "ductproj");
    EXPECT_EQ(desc.initialDirectory.generic_string(), "C:/Duct/Projects/Sample");
    EXPECT_TRUE(desc.defaultFileName.empty());
}

TEST(ProjectLauncherDialogs, CreateProjectParentDialogUsesCurrentFolder) {
    auto desc = duct::editor::BuildCreateProjectParentDialogDesc(
        nullptr, std::filesystem::path{"C:/Duct/Projects"});

    EXPECT_EQ(desc.title, "Select Project Parent Folder");
    EXPECT_EQ(desc.initialDirectory.generic_string(), "C:/Duct/Projects");
}
