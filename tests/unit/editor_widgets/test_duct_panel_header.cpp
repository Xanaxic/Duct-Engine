#include "tests/unit/dgui/dgui_test_frame.h"

#include "engine/ui/editor_widgets/duct_panel_shell.h"
#include "engine/ui/ui_runtime/generated/editor_icon_manifest.generated.h"
#include "engine/ui/ui_runtime/ui_icon_registry.h"
#include "engine/ui/ui_runtime/ui_texture_policy.h"
#include "engine/ui/ui_theme/ui_theme.h"
#include "tests/unit/dgui/dgui_test_frame.h"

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

struct HeaderFixture {
    duct::ui_theme::UiThemeRuntimeStore theme;
    duct::ui_runtime::UiIconRegistry icons;
    duct::ui_runtime::UiTexturePolicy texturePolicy;
    duct::ui_runtime::UiDrawContext ui;

    HeaderFixture() {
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

[[nodiscard]] auto MakeInspectorDesc() -> duct::editor_widgets::DuctPanelHeaderDesc {
    return {
        .id = {.value = "editor.inspector.panel.header"},
        .rect = {.min = {.x = 20.0F, .y = 40.0F}, .max = {.x = 280.0F, .y = 67.0F}},
        .kind = duct::editor_widgets::DuctPanelHeaderKind::Inspector,
        .title = "CONTEXT INSPECTOR",
    };
}

[[nodiscard]] auto DrawHeader(duct::dgui::DguiRuntime& runtime, HeaderFixture& fixture,
                              const duct::editor_widgets::DuctPanelHeaderDesc& desc)
    -> duct::Result<duct::editor_widgets::DuctPanelHeaderResult> {
    duct::dgui::test::ImGuiWindowScope window{"ordinary panel header", 320.0F, 180.0F};
    auto frameResult = duct::dgui::test::BeginFrame(runtime, fixture.ui);
    if (frameResult.IsErr()) {
        return duct::Result<duct::editor_widgets::DuctPanelHeaderResult>::Err(
            std::move(frameResult).TakeError());
    }
    auto frame = std::move(frameResult).Unwrap();
    auto canvasResult = duct::dgui::DguiCanvas::Create(frame);
    if (canvasResult.IsErr()) {
        return duct::Result<duct::editor_widgets::DuctPanelHeaderResult>::Err(
            std::move(canvasResult).TakeError());
    }
    auto canvas = std::move(canvasResult).Unwrap();
    auto result = duct::editor_widgets::DuctPanelHeader(frame.Context(), canvas, desc);
    auto ended = frame.End();
    if (result.IsErr()) {
        return result;
    }
    if (ended.IsErr()) {
        return duct::Result<duct::editor_widgets::DuctPanelHeaderResult>::Err(
            std::move(ended).TakeError());
    }
    return result;
}

} // namespace

TEST(DuctPanelHeader, RejectsInvalidStaticContractsBeforeDrawing) {
    duct::dgui::DguiCanvas inactiveCanvas;
    const duct::dgui::DguiFrame inactiveFrame;
    const auto& inactiveContext = inactiveFrame.Context();

    auto missingId = MakeInspectorDesc();
    missingId.id = {};
    auto missingIdResult =
        duct::editor_widgets::DuctPanelHeader(inactiveContext, inactiveCanvas, missingId);
    ASSERT_TRUE(missingIdResult.IsErr());
    EXPECT_EQ(missingIdResult.GetError().Code(), duct::ErrorCode::InvalidData);

    auto emptyRect = MakeInspectorDesc();
    emptyRect.rect = {};
    auto emptyRectResult =
        duct::editor_widgets::DuctPanelHeader(inactiveContext, inactiveCanvas, emptyRect);
    ASSERT_TRUE(emptyRectResult.IsErr());
    EXPECT_EQ(emptyRectResult.GetError().Code(), duct::ErrorCode::InvalidData);

    auto missingTitle = MakeInspectorDesc();
    missingTitle.title = {};
    auto missingTitleResult =
        duct::editor_widgets::DuctPanelHeader(inactiveContext, inactiveCanvas, missingTitle);
    ASSERT_TRUE(missingTitleResult.IsErr());
    EXPECT_EQ(missingTitleResult.GetError().Code(), duct::ErrorCode::InvalidData);

    auto badScale = MakeInspectorDesc();
    badScale.scale = 0.0F;
    auto badScaleResult =
        duct::editor_widgets::DuctPanelHeader(inactiveContext, inactiveCanvas, badScale);
    ASSERT_TRUE(badScaleResult.IsErr());
    EXPECT_EQ(badScaleResult.GetError().Code(), duct::ErrorCode::InvalidData);
}

TEST(DuctPanelHeader, InspectorKindDrawsWithoutOwningProductState) {
    duct::dgui::test::ImGuiContextGuard guard(320.0F, 180.0F);
    HeaderFixture fixture;
    duct::dgui::DguiRuntime runtime;
    auto result = DrawHeader(runtime, fixture, MakeInspectorDesc());
    ASSERT_TRUE(result.IsOk()) << result.GetError().Message();
}

TEST(DuctPanelHeader, WorkspaceKindAllowsChromeOnly) {
    duct::dgui::test::ImGuiContextGuard guard(320.0F, 180.0F);
    HeaderFixture fixture;
    duct::dgui::DguiRuntime runtime;
    const duct::editor_widgets::DuctPanelHeaderDesc chromeOnly{
        .id = {.value = "editor.material.viewport.toolbar"},
        .rect = {.min = {.x = 20.0F, .y = 40.0F}, .max = {.x = 480.0F, .y = 67.0F}},
        .kind = duct::editor_widgets::DuctPanelHeaderKind::Workspace,
    };
    auto chromeResult = DrawHeader(runtime, fixture, chromeOnly);
    ASSERT_TRUE(chromeResult.IsOk()) << chromeResult.GetError().Message();
}

TEST(DuctPanelHeader, WorkspaceKindDrawsOptionalTitle) {
    duct::dgui::test::ImGuiContextGuard guard(320.0F, 180.0F);
    HeaderFixture fixture;
    duct::dgui::DguiRuntime runtime;
    const duct::editor_widgets::DuctPanelHeaderDesc titled{
        .id = {.value = "editor.material.parameters.header"},
        .rect = {.min = {.x = 20.0F, .y = 80.0F}, .max = {.x = 280.0F, .y = 107.0F}},
        .kind = duct::editor_widgets::DuctPanelHeaderKind::Workspace,
        .title = "MATERIAL PARAMETERS",
    };
    auto titledResult = DrawHeader(runtime, fixture, titled);
    ASSERT_TRUE(titledResult.IsOk()) << titledResult.GetError().Message();
}

TEST(DuctHeaderDropShadow, DrawsOneDownwardFadeWithoutAnOpaqueSeparatorLine) {
    duct::dgui::test::ImGuiContextGuard guard(320.0F, 180.0F);
    HeaderFixture fixture;
    duct::dgui::DguiRuntime runtime;
    duct::dgui::test::ImGuiWindowScope window{"header shadow", 320.0F, 180.0F};
    auto frameResult = duct::dgui::test::BeginFrame(runtime, fixture.ui);
    ASSERT_TRUE(frameResult.IsOk()) << frameResult.GetError().Message();
    auto frame = std::move(frameResult).Unwrap();
    auto canvasResult = duct::dgui::DguiCanvas::Create(frame);
    ASSERT_TRUE(canvasResult.IsOk()) << canvasResult.GetError().Message();
    auto canvas = std::move(canvasResult).Unwrap();
    const auto vertexCountBefore = duct::dgui::test::WindowDrawListVertexCount("header shadow");
    ASSERT_TRUE(vertexCountBefore.has_value());

    auto shadow = duct::editor_widgets::DrawDuctHeaderDropShadow(
        frame.Context(), canvas,
        {.headerRect = {.min = {.x = 20.0F, .y = 40.0F}, .max = {.x = 280.0F, .y = 67.0F}},
         .scale = 1.0F});

    ASSERT_TRUE(shadow.IsOk()) << shadow.GetError().Message();
    const auto vertexCountAfter = duct::dgui::test::WindowDrawListVertexCount("header shadow");
    ASSERT_TRUE(vertexCountAfter.has_value());
    ASSERT_EQ(*vertexCountAfter, *vertexCountBefore + 4U);

    const auto quad = duct::dgui::test::WindowDrawListQuadAt("header shadow", *vertexCountBefore);
    ASSERT_TRUE(quad.has_value());
    EXPECT_FLOAT_EQ(quad->topLeft.x, 20.0F);
    EXPECT_FLOAT_EQ(quad->topLeft.y, 67.0F);
    EXPECT_FLOAT_EQ(quad->topRight.x, 280.0F);
    EXPECT_FLOAT_EQ(quad->topRight.y, 67.0F);
    EXPECT_FLOAT_EQ(quad->bottomRight.x, 280.0F);
    EXPECT_FLOAT_EQ(quad->bottomRight.y, 71.0F);
    EXPECT_FLOAT_EQ(quad->bottomLeft.x, 20.0F);
    EXPECT_FLOAT_EQ(quad->bottomLeft.y, 71.0F);
    EXPECT_EQ(quad->topLeftAlpha, 64U);
    EXPECT_EQ(quad->topRightAlpha, 64U);
    EXPECT_EQ(quad->bottomRightAlpha, 0U);
    EXPECT_EQ(quad->bottomLeftAlpha, 0U);
    EXPECT_TRUE(frame.End().IsOk());
}
