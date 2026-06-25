#include "engine/ui/editor_widgets/duct_button.h"

#include "engine/ui/imgui_theme/imgui_theme.h"
#include "engine/ui/ui_runtime/ui_icon_registry.h"

#include <gtest/gtest.h>

#include <string_view>

namespace {

void ApplyStore(duct::imgui_theme::EditorThemeRuntimeStore& store) {
    duct::imgui_theme::EditorThemeRuntimeTokens tokens{};
    tokens.disabledAlpha = 0.45F;
    auto applied = store.Apply(tokens);
    EXPECT_TRUE(applied.IsOk()) << applied.GetMessage();
}

} // namespace

TEST(DuctButtonCompile, TextButtonRequiresThemeStore) {
    duct::ui_runtime::UiDrawContext ui{};
    duct::editor_widgets::DuctButtonDesc desc{};
    desc.label = "Primary";
    desc.variant = duct::editor_widgets::DuctButtonVariant::Primary;

    const auto result = duct::editor_widgets::DuctTextButton(ui, desc);

    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError(), duct::ErrorCode::InvalidData);
    EXPECT_NE(result.GetMessage().find("theme"), std::string_view::npos);
}

TEST(DuctButtonCompile, IconButtonReportsUnboundIcon) {
    duct::imgui_theme::EditorThemeRuntimeStore store;
    ApplyStore(store);
    duct::ui_runtime::UiIconRegistry icons;
    auto source = duct::imgui_theme::MakeDuctIndustrialGraphiteSource();
    ASSERT_TRUE(icons.Apply(source.icons).IsOk());

    duct::ui_runtime::UiDrawContext ui{};
    ui.theme = &store;
    ui.icons = &icons;

    duct::editor_widgets::DuctButtonDesc desc{};
    desc.label = "Save";
    desc.iconRole = duct::imgui_theme::EditorIconRole::Save;

    const auto result = duct::editor_widgets::DuctIconButton(ui, desc);

    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError(), duct::ErrorCode::InvalidData);
    EXPECT_NE(result.GetMessage().find("icon"), std::string_view::npos);
}

TEST(DuctButtonCompile, ToolButtonAcceptsSelectedAndDisabledFlags) {
    duct::imgui_theme::EditorThemeRuntimeStore store;
    ApplyStore(store);
    duct::ui_runtime::UiIconRegistry icons;
    auto source = duct::imgui_theme::MakeDuctIndustrialGraphiteSource();
    ASSERT_TRUE(icons.Apply(source.icons).IsOk());

    duct::ui_runtime::UiDrawContext ui{};
    ui.theme = &store;
    ui.icons = &icons;

    duct::editor_widgets::DuctButtonDesc desc{};
    desc.label = "Translate";
    desc.iconRole = duct::imgui_theme::EditorIconRole::Translate;
    desc.variant = duct::editor_widgets::DuctButtonVariant::Secondary;
    desc.state = duct::editor_widgets::DuctButtonStateFlags::Selected |
                 duct::editor_widgets::DuctButtonStateFlags::Disabled;

    const auto result = duct::editor_widgets::DuctToolButton(ui, desc);

    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError(), duct::ErrorCode::InvalidData);
    EXPECT_NE(result.GetMessage().find("icon"), std::string_view::npos);
}
