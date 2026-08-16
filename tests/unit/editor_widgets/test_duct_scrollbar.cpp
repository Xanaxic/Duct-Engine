#include "engine/ui/editor_widgets/duct_scrollbar.h"

#include "engine/core/error/error_code.h"
#include "engine/ui/dgui/dgui_frame.h"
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

struct ScrollbarFixture {
    duct::ui_theme::UiThemeRuntimeStore theme;
    duct::ui_runtime::UiIconRegistry icons;
    duct::ui_runtime::UiTexturePolicy texturePolicy;
    duct::ui_runtime::UiDrawContext ui;

    ScrollbarFixture() {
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

[[nodiscard]] auto MakeDesc() -> duct::editor_widgets::DuctScrollbarDesc {
    return {
        .id = {.value = "test.scrollbar"},
        .rect = {.min = {.x = 20.0F, .y = 20.0F}, .max = {.x = 31.0F, .y = 70.0F}},
        .kind = duct::editor_widgets::DuctScrollbarKind::WorkTray,
        .contentHeight = 100.0F,
        .offset = 0.0F,
        .scale = 1.0F,
    };
}

[[nodiscard]] auto DrawScrollbar(duct::dgui::DguiRuntime& runtime, ScrollbarFixture& fixture,
                                 const duct::editor_widgets::DuctScrollbarDesc& desc)
    -> duct::Result<duct::editor_widgets::DuctScrollbarResult> {
    duct::dgui::test::ImGuiWindowScope window{"duct scrollbar", 220.0F, 160.0F};
    auto frameResult = duct::dgui::test::BeginFrame(runtime, fixture.ui);
    if (frameResult.IsErr()) {
        return duct::Result<duct::editor_widgets::DuctScrollbarResult>::Err(
            std::move(frameResult).TakeError());
    }
    auto frame = std::move(frameResult).Unwrap();
    auto canvasResult = duct::dgui::DguiCanvas::Create(frame);
    if (canvasResult.IsErr()) {
        return duct::Result<duct::editor_widgets::DuctScrollbarResult>::Err(
            std::move(canvasResult).TakeError());
    }
    auto canvas = std::move(canvasResult).Unwrap();
    auto result = duct::editor_widgets::DuctScrollbar(frame.Context(), canvas, desc);
    auto ended = frame.End();
    if (result.IsErr()) {
        return result;
    }
    if (ended.IsErr()) {
        return duct::Result<duct::editor_widgets::DuctScrollbarResult>::Err(
            std::move(ended).TakeError());
    }
    return result;
}

} // namespace

TEST(DuctScrollbar, RejectsInvalidStaticContractsBeforeDrawing) {
    duct::dgui::DguiCanvas inactiveCanvas;
    const duct::dgui::DguiFrame inactiveFrame;
    const auto& inactiveContext = inactiveFrame.Context();

    auto missingId = MakeDesc();
    missingId.id = {};
    auto missingIdResult =
        duct::editor_widgets::DuctScrollbar(inactiveContext, inactiveCanvas, missingId);
    ASSERT_TRUE(missingIdResult.IsErr());
    EXPECT_EQ(missingIdResult.GetError().Code(), duct::ErrorCode::InvalidData);

    auto invalidScale = MakeDesc();
    invalidScale.scale = 0.0F;
    auto invalidScaleResult =
        duct::editor_widgets::DuctScrollbar(inactiveContext, inactiveCanvas, invalidScale);
    ASSERT_TRUE(invalidScaleResult.IsErr());
    EXPECT_EQ(invalidScaleResult.GetError().Code(), duct::ErrorCode::InvalidData);

    auto invalidDomain = MakeDesc();
    invalidDomain.rect.max.y = invalidDomain.rect.min.y;
    auto invalidDomainResult =
        duct::editor_widgets::DuctScrollbar(inactiveContext, inactiveCanvas, invalidDomain);
    ASSERT_TRUE(invalidDomainResult.IsErr());
    EXPECT_EQ(invalidDomainResult.GetError().Code(), duct::ErrorCode::InvalidData);
}

TEST(DuctScrollbar, FittingContentProducesNoVisibleScrollbar) {
    duct::dgui::test::ImGuiContextGuard guard(220.0F, 160.0F);
    ScrollbarFixture fixture;
    duct::dgui::DguiRuntime runtime;
    auto desc = MakeDesc();
    desc.contentHeight = desc.rect.Height();

    auto result = DrawScrollbar(runtime, fixture, desc);

    ASSERT_TRUE(result.IsOk()) << result.GetError().Message();
    EXPECT_FALSE(result.Unwrap().visible);
    EXPECT_FALSE(result.Unwrap().offsetChanged);
    EXPECT_FLOAT_EQ(result.Unwrap().offset, 0.0F);
}

TEST(DuctScrollbar, DrawsApprovedWorkTrayAndInspectorKinds) {
    duct::dgui::test::ImGuiContextGuard guard(220.0F, 160.0F);
    ScrollbarFixture fixture;
    duct::dgui::DguiRuntime runtime;
    auto workTray = MakeDesc();

    auto workTrayResult = DrawScrollbar(runtime, fixture, workTray);
    ASSERT_TRUE(workTrayResult.IsOk()) << workTrayResult.GetError().Message();
    EXPECT_TRUE(workTrayResult.Unwrap().visible);

    auto inspector = MakeDesc();
    inspector.id = {.value = "test.inspector.scrollbar"};
    inspector.kind = duct::editor_widgets::DuctScrollbarKind::Inspector;
    inspector.scale = 1.25F;
    inspector.rect.max.x = inspector.rect.min.x + 11.0F * inspector.scale;
    auto inspectorResult = DrawScrollbar(runtime, fixture, inspector);
    ASSERT_TRUE(inspectorResult.IsOk()) << inspectorResult.GetError().Message();
    EXPECT_TRUE(inspectorResult.Unwrap().visible);
}

TEST(DuctScrollbar, DrawsApprovedHierarchyKind) {
    duct::dgui::test::ImGuiContextGuard guard(220.0F, 160.0F);
    ScrollbarFixture fixture;
    duct::dgui::DguiRuntime runtime;
    auto hierarchy = MakeDesc();
    hierarchy.id = {.value = "test.hierarchy.scrollbar"};
    hierarchy.kind = duct::editor_widgets::DuctScrollbarKind::Hierarchy;

    auto result = DrawScrollbar(runtime, fixture, hierarchy);

    ASSERT_TRUE(result.IsOk()) << result.GetError().Message();
    EXPECT_TRUE(result.Unwrap().visible);
}

TEST(DuctScrollbar, DrawsApprovedAssetBrowserKind) {
    duct::dgui::test::ImGuiContextGuard guard(220.0F, 160.0F);
    ScrollbarFixture fixture;
    duct::dgui::DguiRuntime runtime;
    auto assetBrowser = MakeDesc();
    assetBrowser.id = {.value = "test.asset_browser.scrollbar.thumb"};
    assetBrowser.kind = duct::editor_widgets::DuctScrollbarKind::AssetBrowser;

    auto result = DrawScrollbar(runtime, fixture, assetBrowser);

    ASSERT_TRUE(result.IsOk()) << result.GetError().Message();
    EXPECT_TRUE(result.Unwrap().visible);
}

TEST(DuctScrollbar, ActiveThumbDragReturnsClampedPhysicalOffset) {
    duct::dgui::test::ImGuiContextGuard guard(220.0F, 160.0F);
    ScrollbarFixture fixture;
    duct::dgui::DguiRuntime runtime;
    auto desc = MakeDesc();

    ASSERT_TRUE(DrawScrollbar(runtime, fixture, desc).IsOk());
    duct::dgui::test::QueueMousePosition(25.0F, 35.0F);
    duct::dgui::test::QueuePrimaryMouseButton(true);
    ASSERT_TRUE(DrawScrollbar(runtime, fixture, desc).IsOk());
    duct::dgui::test::QueueMousePosition(25.0F, 45.0F);
    desc.dragDeltaY = 10.0F;
    auto dragged = DrawScrollbar(runtime, fixture, desc);

    ASSERT_TRUE(dragged.IsOk()) << dragged.GetError().Message();
    EXPECT_TRUE(dragged.Unwrap().interaction.active);
    EXPECT_TRUE(dragged.Unwrap().offsetChanged);
    EXPECT_FLOAT_EQ(dragged.Unwrap().offset, 20.0F);

    duct::dgui::test::QueuePrimaryMouseButton(false);
}
