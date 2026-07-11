#include "tests/unit/dgui/dgui_test_frame.h"

#include "engine/ui/editor_widgets/duct_button.h"
#include "engine/ui/editor_widgets/duct_status_pill.h"

#include "engine/ui/ui_theme/ui_theme.h"
#include "engine/ui/ui_runtime/generated/editor_icon_manifest.generated.h"
#include "engine/ui/ui_runtime/ui_icon_registry.h"
#include "engine/ui/ui_runtime/ui_texture_policy.h"

#include <gtest/gtest.h>

#include <array>
#include <string_view>
#include <utility>

namespace {

constexpr auto MakeGeneratedTestAtlases() {
    std::array<duct::ui_runtime::UiIconAtlasDesc,
               duct::ui_runtime::kGeneratedEditorIconAtlasLayouts.size()>
        atlases{};
    for (std::size_t i = 0; i < atlases.size(); ++i) {
        const auto& layout = duct::ui_runtime::kGeneratedEditorIconAtlasLayouts[i];
        atlases[i] = duct::ui_runtime::UiIconAtlasDesc{
            .texture = duct::ui_runtime::UiTextureHandle::Unpack(0x0000000200000001ULL + i),
            .width = layout.width,
            .height = layout.height,
        };
    }
    return atlases;
}

inline constexpr auto kGeneratedTestAtlases = MakeGeneratedTestAtlases();

void ApplyStore(duct::ui_theme::UiThemeRuntimeStore& store) {
    duct::ui_theme::UiThemeRuntimeTokens tokens{};
    tokens.disabledAlpha = 0.45F;
    for (auto& font : tokens.fonts) {
        font = duct::ui_theme::UiFontBinding{
            .handle = duct::ui_theme::UiFontHandle{1},
            .sizePx = 16.0F,
        };
    }
    auto applied = store.Apply(tokens);
    EXPECT_TRUE(applied.IsOk()) << applied.GetMessage();
}

struct WidgetFixture {
    duct::ui_theme::UiThemeRuntimeStore store{};
    duct::ui_runtime::UiIconRegistry icons{};
    duct::ui_runtime::UiTexturePolicy texturePolicy{};
    duct::ui_runtime::UiDrawContext ui{};

    WidgetFixture() {
        ApplyStore(store);
        auto appliedIcons =
            icons.ApplyAtlases(kGeneratedTestAtlases,
                               duct::ui_runtime::GeneratedEditorIconManifest());
        EXPECT_TRUE(appliedIcons.IsOk()) << appliedIcons.GetMessage();

        const duct::ui_runtime::UiTextureRoleAvailabilityDesc availability{
            .role = duct::ui_runtime::UiTextureRole::IconAtlas,
            .availableSlots = 1,
        };
        duct::ui_runtime::UiTexturePolicyDesc policyDesc{};
        policyDesc.availability = &availability;
        policyDesc.availabilityCount = 1;
        auto initializedPolicy = texturePolicy.Initialize(policyDesc);
        EXPECT_TRUE(initializedPolicy.IsOk()) << initializedPolicy.GetMessage();

        ui = duct::ui_runtime::UiDrawContext{
            .theme = &store,
            .icons = &icons,
            .texturePolicy = &texturePolicy,
        };
    }
};

[[nodiscard]] auto BeginFrame(duct::dgui::DguiRuntime& runtime, WidgetFixture& fixture)
    -> duct::Result<duct::dgui::DguiFrame> {
    return duct::dgui::test::BeginFrame(runtime, fixture.ui);
}

} // namespace

TEST(DuctButtonCompile, TextButtonRequiresActiveDguiContext) {
    duct::editor_widgets::DuctButtonDesc desc{};
    desc.label = "Primary";
    desc.variant = duct::editor_widgets::DuctButtonVariant::Primary;

    const auto result = duct::editor_widgets::DuctTextButton(duct::dgui::DguiFrame{}.Context(), desc);

    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError(), duct::ErrorCode::InvalidData);
    EXPECT_NE(result.GetMessage().find("active DGUI context"), std::string_view::npos);
}

TEST(DuctButtonCompile, IconButtonRequiresActiveDguiContext) {
    duct::editor_widgets::DuctButtonDesc desc{};
    desc.label = "Duct Logo";
    desc.iconRole = duct::ui_theme::EditorIconRole::DuctLogo;

    const auto result = duct::editor_widgets::DuctIconButton(duct::dgui::DguiFrame{}.Context(), desc);

    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError(), duct::ErrorCode::InvalidData);
    EXPECT_NE(result.GetMessage().find("active DGUI context"), std::string_view::npos);
}

TEST(DuctButtonCompile, InvalidVariantReturnsErrForAllButtonKinds) {
    duct::dgui::test::ImGuiContextGuard guard;
    WidgetFixture fixture;
    duct::dgui::DguiRuntime runtime;
    auto frameResult = BeginFrame(runtime, fixture);
    ASSERT_TRUE(frameResult.IsOk()) << frameResult.GetMessage();
    auto frame = std::move(frameResult).Unwrap();

    duct::editor_widgets::DuctButtonDesc desc{};
    desc.label = "Invalid Variant";
    desc.variant = static_cast<duct::editor_widgets::DuctButtonVariant>(255);

    const auto text = duct::editor_widgets::DuctTextButton(frame.Context(), desc);
    ASSERT_TRUE(text.IsErr());
    EXPECT_EQ(text.GetError(), duct::ErrorCode::InvalidData);
    EXPECT_NE(text.GetMessage().find("variant"), std::string_view::npos);

    const auto icon = duct::editor_widgets::DuctIconButton(frame.Context(), desc);
    ASSERT_TRUE(icon.IsErr());
    EXPECT_EQ(icon.GetError(), duct::ErrorCode::InvalidData);
    EXPECT_NE(icon.GetMessage().find("variant"), std::string_view::npos);

    const auto tool = duct::editor_widgets::DuctToolButton(frame.Context(), desc);
    ASSERT_TRUE(tool.IsErr());
    EXPECT_EQ(tool.GetError(), duct::ErrorCode::InvalidData);
    EXPECT_NE(tool.GetMessage().find("variant"), std::string_view::npos);

    auto aborted = frame.Abort();
    EXPECT_TRUE(aborted.IsOk()) << aborted.GetMessage();
}

TEST(DuctButtonCompile, ToolButtonWithRasterIconDrawsInActiveWindow) {
    duct::dgui::test::ImGuiContextGuard guard;
    duct::dgui::test::ImGuiWindowScope window{"editor widget button", 240.0F, 120.0F};
    WidgetFixture fixture;
    duct::dgui::DguiRuntime runtime;
    auto frameResult = BeginFrame(runtime, fixture);
    ASSERT_TRUE(frameResult.IsOk()) << frameResult.GetMessage();
    auto frame = std::move(frameResult).Unwrap();
    duct::editor_widgets::DuctButtonDesc desc{};
    desc.label = "Duct Logo";
    desc.iconRole = duct::ui_theme::EditorIconRole::DuctLogo;
    desc.variant = duct::editor_widgets::DuctButtonVariant::Secondary;
    desc.state = duct::editor_widgets::DuctButtonStateFlags::Selected |
                 duct::editor_widgets::DuctButtonStateFlags::Disabled;

    const auto result = duct::editor_widgets::DuctToolButton(frame.Context(), desc);
    auto ended = frame.End();

    EXPECT_TRUE(ended.IsOk()) << ended.GetMessage();
    ASSERT_TRUE(result.IsOk()) << result.GetMessage();
    EXPECT_FALSE(result.Unwrap().clicked);
}

TEST(DuctButtonCompile, ToolButtonInvalidIconRoleIsReportedBeforeLiveContext) {
    duct::dgui::test::ImGuiContextGuard guard;
    WidgetFixture fixture;
    duct::dgui::DguiRuntime runtime;
    auto frameResult = BeginFrame(runtime, fixture);
    ASSERT_TRUE(frameResult.IsOk()) << frameResult.GetMessage();
    auto frame = std::move(frameResult).Unwrap();

    duct::editor_widgets::DuctButtonDesc desc{};
    desc.label = "Invalid Icon";
    desc.iconRole = static_cast<duct::ui_theme::EditorIconRole>(255);

    const auto result = duct::editor_widgets::DuctToolButton(frame.Context(), desc);
    auto aborted = frame.Abort();

    EXPECT_TRUE(aborted.IsOk()) << aborted.GetMessage();
    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError(), duct::ErrorCode::InvalidData);
    EXPECT_NE(result.GetMessage().find("icon role"), std::string_view::npos);
    EXPECT_EQ(result.GetMessage().find("live ImGui context"), std::string_view::npos);
}

TEST(DuctStatusPill, RequiresActiveDguiContext) {
    const auto result =
        duct::editor_widgets::DuctStatusPill(duct::dgui::DguiFrame{}.Context(),
                                             duct::editor_widgets::DuctStatusPillDesc{
                                                 .label = "Workspace",
                                             });

    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError(), duct::ErrorCode::InvalidData);
    EXPECT_NE(result.GetMessage().find("active DGUI"), std::string_view::npos);
}
