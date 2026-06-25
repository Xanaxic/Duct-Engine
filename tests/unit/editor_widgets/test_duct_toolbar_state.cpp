#include "engine/ui/editor_widgets/duct_toolbar.h"

#include <gtest/gtest.h>

#include <string_view>

namespace {

using duct::editor_widgets::DuctToolbarItemDesc;
using duct::editor_widgets::DuctToolbarItemFlags;
using duct::editor_widgets::DuctToolbarItemId;
using duct::editor_widgets::DuctToolbarState;
using duct::editor_widgets::IsValid;

constexpr DuctToolbarItemId kSelectItem{.value = 1U};
constexpr DuctToolbarItemId kTranslateItem{.value = 2U};
constexpr DuctToolbarItemId kRotateItem{.value = 3U};
constexpr DuctToolbarItemId kScaleItem{.value = 4U};

} // namespace

TEST(DuctToolbarState, DefaultsToNoSelectedItem) {
    const DuctToolbarState state{};

    EXPECT_FALSE(IsValid(state.activeItemId));
}

TEST(DuctToolbarState, ActivatesEnabledItem) {
    DuctToolbarState state{};

    const auto result = ActivateToolbarItem(state, DuctToolbarItemDesc{
                                                       .itemId = kTranslateItem,
                                                       .label = "Translate",
                                                   });

    ASSERT_TRUE(result.IsOk()) << result.GetMessage();
    EXPECT_TRUE(result.Unwrap().activated);
    EXPECT_EQ(result.Unwrap().activeItemId, kTranslateItem);
    EXPECT_EQ(state.activeItemId, kTranslateItem);
}

TEST(DuctToolbarState, RejectsDisabledItemActivation) {
    DuctToolbarState state{};
    state.activeItemId = kRotateItem;

    const auto result = ActivateToolbarItem(state, DuctToolbarItemDesc{
                                                       .itemId = kScaleItem,
                                                       .label = "Scale",
                                                       .flags = DuctToolbarItemFlags::Disabled,
                                                   });

    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError(), duct::ErrorCode::InvalidData);
    EXPECT_NE(result.GetMessage().find("disabled"), std::string_view::npos);
    EXPECT_EQ(state.activeItemId, kRotateItem);
}

TEST(DuctToolbarState, RequiresStableLabel) {
    DuctToolbarState state{};

    const auto result = ActivateToolbarItem(state, DuctToolbarItemDesc{
                                                       .itemId = kTranslateItem,
                                                   });

    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError(), duct::ErrorCode::InvalidData);
    EXPECT_NE(result.GetMessage().find("label"), std::string_view::npos);
}

TEST(DuctToolbarState, RejectsMissingItemId) {
    DuctToolbarState state{};
    state.activeItemId = kRotateItem;

    const auto result = ActivateToolbarItem(state, DuctToolbarItemDesc{
                                                       .label = "Invalid",
                                                   });

    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError(), duct::ErrorCode::InvalidData);
    EXPECT_NE(result.GetMessage().find("item id"), std::string_view::npos);
    EXPECT_EQ(state.activeItemId, kRotateItem);
}
