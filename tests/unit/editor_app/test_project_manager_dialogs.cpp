#include "editor-app/app/manager/project_manager_dialogs.h"

#include <gtest/gtest.h>

#include <filesystem>

TEST(ProjectManagerDialogs, OpenProjectDialogUsesDuctProjectFilterAndCurrentParent) {
    auto desc = duct::editor::BuildOpenProjectDialogDesc(
        nullptr, std::filesystem::path{"C:/Duct/Projects/Sample/Sample.ductproj"});

    EXPECT_EQ(desc.title, "Open Project");
    ASSERT_EQ(desc.filters.size(), 1U);
    EXPECT_EQ(desc.filters[0].name, "Duct Project");
    EXPECT_EQ(desc.filters[0].pattern, "ductproj");
    EXPECT_EQ(desc.initialDirectory.generic_string(), "C:/Duct/Projects/Sample");
    EXPECT_TRUE(desc.defaultFileName.empty());
}

TEST(ProjectManagerDialogs, ImportProjectDialogUsesDuctProjectFilter) {
    auto desc = duct::editor::BuildImportProjectDialogDesc(
        reinterpret_cast<duct::platform::Window*>(0x1), std::filesystem::path{"D:/Projects"});

    EXPECT_EQ(desc.owner, reinterpret_cast<duct::platform::Window*>(0x1));
    EXPECT_EQ(desc.title, "Import Project");
    ASSERT_EQ(desc.filters.size(), 1U);
    EXPECT_EQ(desc.filters[0].pattern, "ductproj");
    EXPECT_EQ(desc.initialDirectory.generic_string(), "D:/Projects");
}

TEST(ProjectManagerDialogs, CreateProjectParentDialogUsesCurrentFolder) {
    auto desc = duct::editor::BuildCreateProjectParentDialogDesc(
        nullptr, std::filesystem::path{"C:/Duct/Projects"});

    EXPECT_EQ(desc.title, "Select Project Parent Folder");
    EXPECT_EQ(desc.initialDirectory.generic_string(), "C:/Duct/Projects");
}

TEST(ProjectManagerDialogs, ScanProjectFolderDialogUsesCurrentFolder) {
    auto desc = duct::editor::BuildScanProjectFolderDialogDesc(
        reinterpret_cast<duct::platform::Window*>(0x1), "D:/Projects");

    EXPECT_EQ(desc.owner, reinterpret_cast<duct::platform::Window*>(0x1));
    EXPECT_EQ(desc.title, "Scan Project Folder");
    EXPECT_EQ(desc.initialDirectory, std::filesystem::path("D:/Projects"));
}

TEST(ProjectManagerDialogs, BrowseProjectLocationDialogUsesCurrentFolder) {
    auto desc = duct::editor::BuildBrowseProjectLocationDialogDesc(
        reinterpret_cast<duct::platform::Window*>(0x1), "D:/Projects/New");

    EXPECT_EQ(desc.owner, reinterpret_cast<duct::platform::Window*>(0x1));
    EXPECT_EQ(desc.title, "Select Project Location");
    EXPECT_EQ(desc.initialDirectory, std::filesystem::path("D:/Projects/New"));
}
