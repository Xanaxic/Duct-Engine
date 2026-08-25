#include "tests/unit/dgui/dgui_test_frame.h"

#include "engine/ui/editor_widgets/duct_tab.h"
#include "engine/ui/ui_runtime/generated/editor_icon_manifest.generated.h"
#include "engine/ui/ui_runtime/ui_icon_registry.h"
#include "engine/ui/ui_runtime/ui_texture_policy.h"
#include "engine/ui/ui_theme/ui_theme.h"
#include "tests/support/ui_layout_scale_test_support.h"

#include <gtest/gtest.h>

#include <array>
#include <cstddef>
#include <utility>

namespace {

constexpr auto MakeGeneratedTestAtlases() {
    std::array<duct::ui_runtime::UiIconAtlasDesc,
               duct::ui_runtime::kGeneratedEditorIconAtlasLayouts.size()>
        atlases{};
    for (std::size_t index = 0; index < atlases.size(); ++index) {
        const auto& layout = duct::ui_runtime::kGeneratedEditorIconAtlasLayouts[index];
        atlases[index] = duct::ui_runtime::UiIconAtlasDesc{
            .texture = duct::ui_runtime::UiTextureHandle::Unpack(0x0000000200000001ULL + index),
            .width = layout.width,
            .height = layout.height,
        };
    }
    return atlases;
}

inline constexpr auto kGeneratedTestAtlases = MakeGeneratedTestAtlases();

class TestFontResolver final : public duct::ui_theme::IUiFontResolver {
  public:
    auto ResolveFont(const duct::ui_theme::UiFontSpec& spec)
        -> duct::Result<duct::ui_theme::UiFontBinding> override {
        return duct::Result<duct::ui_theme::UiFontBinding>::Ok({
            .handle = {.slot = 1, .generation = 1},
            .sizePx = spec.sizePx,
        });
    }
};

struct TabFixture {
    duct::ui_theme::UiThemeRuntimeStore theme;
    duct::ui_runtime::UiIconRegistry icons;
    duct::ui_runtime::UiTexturePolicy texturePolicy;
    duct::ui_runtime::UiDrawContext ui;

    TabFixture() {
        TestFontResolver resolver;
        auto source = duct::ui_theme::MakeThemeSource(duct::ui_theme::UiThemeId::EditorGraphite);
        EXPECT_TRUE(source.IsOk()) << source.GetError().Message();
        auto tokens = duct::ui_theme::ResolveThemeTokens(source.Unwrap(), resolver, 1.0F, 1.0F);
        EXPECT_TRUE(tokens.IsOk()) << tokens.GetError().Message();
        EXPECT_TRUE(theme.Apply(tokens.Unwrap()).IsOk());
        EXPECT_TRUE(icons
                        .ApplyAtlases(kGeneratedTestAtlases,
                                      duct::ui_runtime::GeneratedEditorIconManifest())
                        .IsOk());
        const duct::ui_runtime::UiTextureRoleAvailabilityDesc availability{
            .role = duct::ui_runtime::UiTextureRole::IconAtlas,
            .availableSlots = 1,
        };
        duct::ui_runtime::UiTexturePolicyDesc policy{};
        policy.availability = &availability;
        policy.availabilityCount = 1;
        EXPECT_TRUE(texturePolicy.Initialize(policy).IsOk());
        ui = {.theme = &theme, .icons = &icons, .texturePolicy = &texturePolicy};
    }
};

[[nodiscard]] auto MakeBasicDesc() -> duct::editor_widgets::DuctTabDesc {
    return {
        .id = {.value = "test.hierarchy.tab.scene"},
        .rect = {.min = {.x = 20.0F, .y = 40.0F}, .max = {.x = 82.0F, .y = 67.0F}},
        .label = "Scene",
        .kind = duct::editor_widgets::DuctTabKind::Basic,
        .fontRole = duct::ui_theme::UiFontRole::Annotation,
        .scale = duct::test::MakeUiLayoutScale(),
    };
}

[[nodiscard]] auto DrawTab(duct::dgui::DguiRuntime& runtime, TabFixture& fixture,
                           const duct::editor_widgets::DuctTabDesc& desc)
    -> duct::Result<duct::editor_widgets::DuctTabResult> {
    duct::dgui::test::ImGuiWindowScope window{"ordinary tab", 320.0F, 180.0F};
    auto frameResult = duct::dgui::test::BeginFrame(runtime, fixture.ui);
    if (frameResult.IsErr()) {
        return duct::Result<duct::editor_widgets::DuctTabResult>::Err(
            std::move(frameResult).TakeError());
    }
    auto frame = std::move(frameResult).Unwrap();
    auto canvasResult = duct::dgui::DguiCanvas::Create(frame);
    if (canvasResult.IsErr()) {
        return duct::Result<duct::editor_widgets::DuctTabResult>::Err(
            std::move(canvasResult).TakeError());
    }
    auto canvas = std::move(canvasResult).Unwrap();
    auto result = duct::editor_widgets::DuctTab(frame.Context(), canvas, desc);
    auto ended = frame.End();
    if (result.IsErr()) {
        return result;
    }
    if (ended.IsErr()) {
        return duct::Result<duct::editor_widgets::DuctTabResult>::Err(std::move(ended).TakeError());
    }
    return result;
}

} // namespace

TEST(DuctTab, RejectsInvalidStaticContractsBeforeDrawing) {
    duct::dgui::DguiCanvas inactiveCanvas;
    const duct::dgui::DguiFrame inactiveFrame;
    const auto& inactiveContext = inactiveFrame.Context();

    auto missingId = MakeBasicDesc();
    missingId.id = {};
    auto missingIdResult =
        duct::editor_widgets::DuctTab(inactiveContext, inactiveCanvas, missingId);
    ASSERT_TRUE(missingIdResult.IsErr());
    EXPECT_EQ(missingIdResult.GetError().Code(), duct::ErrorCode::InvalidData);

    auto emptyLabel = MakeBasicDesc();
    emptyLabel.label = {};
    auto emptyLabelResult =
        duct::editor_widgets::DuctTab(inactiveContext, inactiveCanvas, emptyLabel);
    ASSERT_TRUE(emptyLabelResult.IsErr());
    EXPECT_EQ(emptyLabelResult.GetError().Code(), duct::ErrorCode::InvalidData);

    auto emptyRect = MakeBasicDesc();
    emptyRect.rect.max = emptyRect.rect.min;
    auto emptyRectResult =
        duct::editor_widgets::DuctTab(inactiveContext, inactiveCanvas, emptyRect);
    ASSERT_TRUE(emptyRectResult.IsErr());
    EXPECT_EQ(emptyRectResult.GetError().Code(), duct::ErrorCode::InvalidData);
}

TEST(DuctTab, SelectedBasicTabDrawsWithoutOwningProductState) {
    duct::dgui::test::ImGuiContextGuard guard(320.0F, 180.0F);
    TabFixture fixture;
    duct::dgui::DguiRuntime runtime;
    auto desc = MakeBasicDesc();
    desc.selected = true;

    auto result = DrawTab(runtime, fixture, desc);
    ASSERT_TRUE(result.IsOk()) << result.GetError().Message();
    EXPECT_EQ(result.Unwrap().interactionState, duct::dgui::DguiButtonInteractionState::Selected);
    EXPECT_FALSE(result.Unwrap().interaction.pressed);
}

TEST(DuctTab, PressedHitReportsInteractionWithoutMutatingCallerSelection) {
    duct::dgui::test::ImGuiContextGuard guard(320.0F, 180.0F);
    TabFixture fixture;
    duct::dgui::DguiRuntime runtime;
    auto desc = MakeBasicDesc();

    ASSERT_TRUE(DrawTab(runtime, fixture, desc).IsOk());
    duct::dgui::test::QueueMousePosition(50.0F, 52.0F);
    duct::dgui::test::QueuePrimaryMouseButton(true);
    ASSERT_TRUE(DrawTab(runtime, fixture, desc).IsOk());
    duct::dgui::test::QueueMousePosition(50.0F, 52.0F);
    duct::dgui::test::QueuePrimaryMouseButton(false);
    auto pressed = DrawTab(runtime, fixture, desc);

    ASSERT_TRUE(pressed.IsOk()) << pressed.GetError().Message();
    EXPECT_TRUE(pressed.Unwrap().interaction.pressed);
    EXPECT_NE(pressed.Unwrap().interactionState, duct::dgui::DguiButtonInteractionState::Selected);
    EXPECT_FALSE(desc.selected);
}

TEST(DuctTab, WorkspaceKindDrawsIdleChromeWithoutDragOrOverflow) {
    duct::dgui::test::ImGuiContextGuard guard(320.0F, 180.0F);
    TabFixture fixture;
    duct::dgui::DguiRuntime runtime;
    const duct::editor_widgets::DuctTabDesc desc{
        .id = {.value = "workspace-tab-1"},
        .rect = {.min = {.x = 20.0F, .y = 40.0F}, .max = {.x = 152.0F, .y = 74.0F}},
        .label = "Scene",
        .kind = duct::editor_widgets::DuctTabKind::Workspace,
        .fontRole = duct::ui_theme::UiFontRole::Ui,
        .scale = duct::test::MakeUiLayoutScale(),
    };

    auto result = DrawTab(runtime, fixture, desc);
    ASSERT_TRUE(result.IsOk()) << result.GetError().Message();
    EXPECT_EQ(result.Unwrap().interactionState, duct::dgui::DguiButtonInteractionState::Idle);
}

TEST(DuctTab, BasicIconTabDrawsWithoutOwningProductState) {
    duct::dgui::test::ImGuiContextGuard guard(320.0F, 180.0F);
    TabFixture fixture;
    duct::dgui::DguiRuntime runtime;
    const duct::editor_widgets::DuctTabDesc desc{
        .id = {.value = "editor.work_tray.tab.0"},
        .rect = {.min = {.x = 20.0F, .y = 40.0F}, .max = {.x = 132.0F, .y = 67.0F}},
        .label = "Asset Browser",
        .kind = duct::editor_widgets::DuctTabKind::Basic,
        .fontRole = duct::ui_theme::UiFontRole::Body,
        .icon = duct::ui_theme::EditorIconRole::EditorAssetBrowser,
        .selected = true,
        .scale = duct::test::MakeUiLayoutScale(),
    };

    auto result = DrawTab(runtime, fixture, desc);
    ASSERT_TRUE(result.IsOk()) << result.GetError().Message();
    EXPECT_EQ(result.Unwrap().interactionState, duct::dgui::DguiButtonInteractionState::Selected);
    EXPECT_FALSE(result.Unwrap().interaction.pressed);
}

TEST(DuctTab, PaneKindDrawsCompactIconTabAndReportsSelectedState) {
    duct::dgui::test::ImGuiContextGuard guard(320.0F, 180.0F);
    TabFixture fixture;
    duct::dgui::DguiRuntime runtime;
    const duct::editor_widgets::DuctTabDesc desc{
        .id = {.value = "editor.workspace.pane_tab.asset_browser"},
        .rect = {.min = {.x = 20.0F, .y = 40.0F}, .max = {.x = 109.0F, .y = 59.0F}},
        .label = "Asset Browser",
        .kind = duct::editor_widgets::DuctTabKind::Pane,
        .fontRole = duct::ui_theme::UiFontRole::Body,
        .icon = duct::ui_theme::EditorIconRole::EditorAssetBrowser,
        .selected = true,
        .scale = duct::test::MakeUiLayoutScale(),
    };

    auto result = DrawTab(runtime, fixture, desc);

    ASSERT_TRUE(result.IsOk()) << result.GetError().Message();
    EXPECT_EQ(result.Unwrap().interactionState, duct::dgui::DguiButtonInteractionState::Selected);
}
