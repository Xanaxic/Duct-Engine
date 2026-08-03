#include "engine/ui/editor_surfaces/editor_workspace_shell_surface.h"

#include <gtest/gtest.h>

#include <array>

namespace {

using namespace duct::editor;

TEST(EditorWorkspaceShellContract, AcceptsContainedStackAndStructuralDividers) {
    constexpr std::array dividers{
        EditorWorkspaceShellDivider{EditorWorkspaceShellDividerOrientation::Vertical, 40.0F, 80.0F,
                                    900.0F},
        EditorWorkspaceShellDivider{EditorWorkspaceShellDividerOrientation::Horizontal, 420.0F,
                                    1200.0F, 1500.0F},
    };
    EXPECT_TRUE(ValidateEditorWorkspaceShell(
                    {.layout = {.workspaceBackground = {{0.0F, 40.0F}, {1600.0F, 940.0F}},
                                .sceneRightStack =
                                    duct::dgui::DguiRect{{1200.0F, 80.0F}, {1500.0F, 900.0F}},
                                .structuralDividers = dividers,
                                .sceneRightStackRounding = 3.0F}})
                    .IsOk());
}

TEST(EditorWorkspaceShellContract, RejectsInvalidOrUncontainedGeometry) {
    EXPECT_TRUE(ValidateEditorWorkspaceShell({}).IsErr());
    EXPECT_TRUE(ValidateEditorWorkspaceShell(
                    {.layout = {.workspaceBackground = {{0.0F, 40.0F}, {1600.0F, 940.0F}},
                                .sceneRightStack =
                                    duct::dgui::DguiRect{{1200.0F, 80.0F}, {1700.0F, 900.0F}}}})
                    .IsErr());

    constexpr std::array invalid{
        EditorWorkspaceShellDivider{EditorWorkspaceShellDividerOrientation::Vertical, 40.0F, 900.0F,
                                    80.0F},
    };
    EXPECT_TRUE(ValidateEditorWorkspaceShell(
                    {.layout = {.workspaceBackground = {{0.0F, 40.0F}, {1600.0F, 940.0F}},
                                .structuralDividers = invalid}})
                    .IsErr());
}

TEST(EditorWorkspaceShellContract, RejectsUnknownDividerOrientation) {
    constexpr std::array invalid{
        EditorWorkspaceShellDivider{static_cast<EditorWorkspaceShellDividerOrientation>(255), 40.0F,
                                    80.0F, 900.0F},
    };
    EXPECT_TRUE(ValidateEditorWorkspaceShell(
                    {.layout = {.workspaceBackground = {{0.0F, 40.0F}, {1600.0F, 940.0F}},
                                .structuralDividers = invalid}})
                    .IsErr());
}

} // namespace
