#include "engine/ui/editor_widgets/duct_toolbar.h"

#include <gtest/gtest.h>

#include <string_view>

namespace {

using duct::editor_widgets::DuctToolbarItemDesc;
using duct::editor_widgets::DuctToolbarItemFlags;
using duct::editor_widgets::DuctToolbarState;
using duct::editor_widgets::DuctToolbarTool;

} // namespace

TEST(DuctToolbarState, DefaultsToSelectTool) {
    const DuctToolbarState state{};

    EXPECT_EQ(state.activeTool, DuctToolbarTool::Select);
}

TEST(DuctToolbarState, ActivatesEnabledTool) {
    DuctToolbarState state{};

    const auto result = ActivateToolbarItem(state, DuctToolbarItemDesc{
                                                       .tool = DuctToolbarTool::Translate,
                                                       .label = "Translate",
                                                   });

    ASSERT_TRUE(result.IsOk()) << result.GetMessage();
    EXPECT_TRUE(result.Unwrap().activated);
    EXPECT_EQ(result.Unwrap().activeTool, DuctToolbarTool::Translate);
    EXPECT_EQ(state.activeTool, DuctToolbarTool::Translate);
}

TEST(DuctToolbarState, RejectsDisabledToolActivation) {
    DuctToolbarState state{};
    state.activeTool = DuctToolbarTool::Rotate;

    const auto result = ActivateToolbarItem(state, DuctToolbarItemDesc{
                                                       .tool = DuctToolbarTool::Scale,
                                                       .label = "Scale",
                                                       .flags = DuctToolbarItemFlags::Disabled,
                                                   });

    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError(), duct::ErrorCode::InvalidData);
    EXPECT_NE(result.GetMessage().find("disabled"), std::string_view::npos);
    EXPECT_EQ(state.activeTool, DuctToolbarTool::Rotate);
}

TEST(DuctToolbarState, RequiresStableLabel) {
    DuctToolbarState state{};

    const auto result = ActivateToolbarItem(state, DuctToolbarItemDesc{
                                                       .tool = DuctToolbarTool::Translate,
                                                   });

    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError(), duct::ErrorCode::InvalidData);
    EXPECT_NE(result.GetMessage().find("label"), std::string_view::npos);
}

TEST(DuctToolbarState, RejectsUnknownToolValue) {
    DuctToolbarState state{};
    state.activeTool = DuctToolbarTool::Rotate;

    const auto result = ActivateToolbarItem(state, DuctToolbarItemDesc{
                                                       .tool = static_cast<DuctToolbarTool>(255),
                                                       .label = "Invalid",
                                                   });

    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError(), duct::ErrorCode::InvalidData);
    EXPECT_NE(result.GetMessage().find("tool"), std::string_view::npos);
    EXPECT_EQ(state.activeTool, DuctToolbarTool::Rotate);
}
