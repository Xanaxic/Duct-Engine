#include "engine/ui/editor_widgets/duct_button.h"
#include "engine/ui/editor_widgets/duct_status_pill.h"

#include "engine/ui/imgui_theme/imgui_theme.h"
#include "engine/ui/ui_runtime/generated/editor_icon_manifest.generated.h"
#include "engine/ui/ui_runtime/ui_icon_registry.h"

#include <gtest/gtest.h>

#include <array>
#include <string_view>

namespace {

constexpr auto MakeGeneratedTestAtlases() {
    std::array<duct::ui_runtime::UiIconAtlasDesc,
               duct::ui_runtime::kGeneratedEditorIconAtlasLayouts.size()>
        atlases{};
    for (std::size_t i = 0; i < atlases.size(); ++i) {
        const auto& layout = duct::ui_runtime::kGeneratedEditorIconAtlasLayouts[i];
        atlases[i] = duct::ui_runtime::UiIconAtlasDesc{
            .textureId = 0x0000000200000001ULL + i,
            .width = layout.width,
            .height = layout.height,
        };
    }
    return atlases;
}

inline constexpr auto kGeneratedTestAtlases = MakeGeneratedTestAtlases();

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

TEST(DuctButtonCompile, IconButtonReportsMissingIconRegistry) {
    duct::imgui_theme::EditorThemeRuntimeStore store;
    ApplyStore(store);

    duct::ui_runtime::UiDrawContext ui{};
    ui.theme = &store;

    duct::editor_widgets::DuctButtonDesc desc{};
    desc.label = "Duct Logo";
    desc.iconRole = duct::imgui_theme::EditorIconRole::DuctLogo;

    const auto result = duct::editor_widgets::DuctIconButton(ui, desc);

    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError(), duct::ErrorCode::InvalidData);
    EXPECT_NE(result.GetMessage().find("icon"), std::string_view::npos);
}

TEST(DuctButtonCompile, InvalidVariantReturnsErrForAllButtonKinds) {
    duct::ui_runtime::UiDrawContext ui{};

    duct::editor_widgets::DuctButtonDesc desc{};
    desc.label = "Invalid Variant";
    desc.variant = static_cast<duct::editor_widgets::DuctButtonVariant>(255);

    const auto text = duct::editor_widgets::DuctTextButton(ui, desc);
    ASSERT_TRUE(text.IsErr());
    EXPECT_EQ(text.GetError(), duct::ErrorCode::InvalidData);
    EXPECT_NE(text.GetMessage().find("variant"), std::string_view::npos);

    const auto icon = duct::editor_widgets::DuctIconButton(ui, desc);
    ASSERT_TRUE(icon.IsErr());
    EXPECT_EQ(icon.GetError(), duct::ErrorCode::InvalidData);
    EXPECT_NE(icon.GetMessage().find("variant"), std::string_view::npos);

    const auto tool = duct::editor_widgets::DuctToolButton(ui, desc);
    ASSERT_TRUE(tool.IsErr());
    EXPECT_EQ(tool.GetError(), duct::ErrorCode::InvalidData);
    EXPECT_NE(tool.GetMessage().find("variant"), std::string_view::npos);
}

TEST(DuctButtonCompile, ToolButtonWithRasterIconRequiresLiveContextAfterValidation) {
    duct::imgui_theme::EditorThemeRuntimeStore store;
    ApplyStore(store);
    duct::ui_runtime::UiIconRegistry icons;
    ASSERT_TRUE(
        icons.ApplyAtlases(kGeneratedTestAtlases, duct::ui_runtime::GeneratedEditorIconManifest())
            .IsOk());

    duct::ui_runtime::UiDrawContext ui{};
    ui.theme = &store;
    ui.icons = &icons;

    duct::editor_widgets::DuctButtonDesc desc{};
    desc.label = "Duct Logo";
    desc.iconRole = duct::imgui_theme::EditorIconRole::DuctLogo;
    desc.variant = duct::editor_widgets::DuctButtonVariant::Secondary;
    desc.state = duct::editor_widgets::DuctButtonStateFlags::Selected |
                 duct::editor_widgets::DuctButtonStateFlags::Disabled;

    const auto result = duct::editor_widgets::DuctToolButton(ui, desc);

    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError(), duct::ErrorCode::InvalidData);
    EXPECT_NE(result.GetMessage().find("live ImGui context"), std::string_view::npos);
}

TEST(DuctButtonCompile, ToolButtonInvalidIconRoleIsReportedBeforeLiveContext) {
    duct::imgui_theme::EditorThemeRuntimeStore store;
    ApplyStore(store);
    duct::ui_runtime::UiIconRegistry icons;
    ASSERT_TRUE(
        icons.ApplyAtlases(kGeneratedTestAtlases, duct::ui_runtime::GeneratedEditorIconManifest())
            .IsOk());

    duct::ui_runtime::UiDrawContext ui{};
    ui.theme = &store;
    ui.icons = &icons;

    duct::editor_widgets::DuctButtonDesc desc{};
    desc.label = "Invalid Icon";
    desc.iconRole = static_cast<duct::imgui_theme::EditorIconRole>(255);

    const auto result = duct::editor_widgets::DuctToolButton(ui, desc);

    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError(), duct::ErrorCode::InvalidData);
    EXPECT_NE(result.GetMessage().find("icon role"), std::string_view::npos);
    EXPECT_EQ(result.GetMessage().find("live ImGui context"), std::string_view::npos);
}

TEST(DuctStatusPill, RequiresThemeStore) {
    duct::ui_runtime::UiDrawContext ui{};

    const auto result =
        duct::editor_widgets::DuctStatusPill(ui, duct::editor_widgets::DuctStatusPillDesc{
                                                     .label = "Workspace",
                                                 });

    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError(), duct::ErrorCode::InvalidData);
    EXPECT_NE(result.GetMessage().find("theme"), std::string_view::npos);
}
