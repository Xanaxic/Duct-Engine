#include "tests/unit/dgui/dgui_test_frame.h"

#include "engine/ui/editor_widgets/duct_pane_tab_strip.h"
#include "engine/ui/ui_runtime/generated/editor_icon_manifest.generated.h"
#include "engine/ui/ui_runtime/ui_icon_registry.h"
#include "engine/ui/ui_runtime/ui_texture_policy.h"
#include "engine/ui/ui_theme/ui_theme.h"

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

struct PaneTabStripFixture {
    duct::ui_theme::UiThemeRuntimeStore theme;
    duct::ui_runtime::UiIconRegistry icons;
    duct::ui_runtime::UiTexturePolicy texturePolicy;
    duct::ui_runtime::UiDrawContext ui;

    PaneTabStripFixture() {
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

[[nodiscard]] auto DrawPaneTabStrip(duct::dgui::DguiRuntime& runtime, PaneTabStripFixture& fixture,
                                    const duct::editor_widgets::DuctPaneTabStripDesc& desc)
    -> duct::Result<duct::editor_widgets::DuctPaneTabStripResult> {
    duct::dgui::test::ImGuiWindowScope window{"pane tab strip", 420.0F, 220.0F};
    auto frameResult = duct::dgui::test::BeginFrame(runtime, fixture.ui);
    if (frameResult.IsErr()) {
        return duct::Result<duct::editor_widgets::DuctPaneTabStripResult>::Err(
            std::move(frameResult).TakeError());
    }
    auto frame = std::move(frameResult).Unwrap();
    auto canvasResult = duct::dgui::DguiCanvas::Create(frame);
    if (canvasResult.IsErr()) {
        return duct::Result<duct::editor_widgets::DuctPaneTabStripResult>::Err(
            std::move(canvasResult).TakeError());
    }
    auto canvas = std::move(canvasResult).Unwrap();
    auto result = duct::editor_widgets::DuctPaneTabStrip(frame.Context(), canvas, desc);
    auto ended = frame.End();
    if (result.IsErr()) {
        return result;
    }
    if (ended.IsErr()) {
        return duct::Result<duct::editor_widgets::DuctPaneTabStripResult>::Err(
            std::move(ended).TakeError());
    }
    return result;
}

constexpr auto MakeItems() {
    return std::array{
        duct::editor_widgets::DuctPaneTabDesc{
            .id = {.value = "pane-tab-hierarchy"},
            .label = "Hierarchy",
            .icon = duct::ui_theme::EditorIconRole::EditorCollection,
            .selected = true,
        },
        duct::editor_widgets::DuctPaneTabDesc{
            .id = {.value = "pane-tab-inspector"},
            .label = "Inspector",
            .icon = duct::ui_theme::EditorIconRole::EditorPanel,
        },
    };
}

} // namespace

TEST(DuctPaneTabStrip, OwnsCompactGeometryAndVisibleSpacing) {
    duct::dgui::test::ImGuiContextGuard guard(420.0F, 220.0F);
    PaneTabStripFixture fixture;
    duct::dgui::DguiRuntime runtime;
    const auto items = MakeItems();

    auto result = DrawPaneTabStrip(
        runtime, fixture,
        {.availableRect = {.min = {.x = 20.0F, .y = 40.0F}, .max = {.x = 400.0F, .y = 200.0F}},
         .tabs = items});

    ASSERT_TRUE(result.IsOk()) << result.GetError().Message();
    const auto& layout = result.Unwrap().layout;
    ASSERT_EQ(layout.tabs.size(), items.size());
    EXPECT_FLOAT_EQ(layout.stripRect.min.x, 20.0F);
    EXPECT_FLOAT_EQ(layout.stripRect.min.y, 40.0F);
    EXPECT_FLOAT_EQ(layout.stripRect.max.y, 59.0F);
    EXPECT_FLOAT_EQ(layout.tabs[1].rect.min.x - layout.tabs[0].rect.max.x, 4.0F);
    EXPECT_LT(layout.tabs.back().rect.max.x, layout.stripRect.max.x);
}

TEST(DuctPaneTabStrip, ReportsTheHeldItemBySourceIndex) {
    duct::dgui::test::ImGuiContextGuard guard(420.0F, 220.0F);
    PaneTabStripFixture fixture;
    duct::dgui::DguiRuntime runtime;
    const auto items = MakeItems();
    const duct::editor_widgets::DuctPaneTabStripDesc desc{
        .availableRect = {.min = {.x = 20.0F, .y = 40.0F}, .max = {.x = 400.0F, .y = 200.0F}},
        .tabs = items,
    };
    auto initial = DrawPaneTabStrip(runtime, fixture, desc);
    ASSERT_TRUE(initial.IsOk()) << initial.GetError().Message();
    const auto target = initial.Unwrap().layout.tabs[1].rect;
    duct::dgui::test::QueueMousePosition((target.min.x + target.max.x) * 0.5F,
                                         (target.min.y + target.max.y) * 0.5F);
    duct::dgui::test::QueuePrimaryMouseButton(true);

    auto held = DrawPaneTabStrip(runtime, fixture, desc);

    ASSERT_TRUE(held.IsOk()) << held.GetError().Message();
    ASSERT_TRUE(held.Unwrap().heldTabIndex.has_value());
    EXPECT_EQ(*held.Unwrap().heldTabIndex, 1U);
}

TEST(DuctPaneTabStrip, RejectsAmbiguousSelectionAndControlIdentity) {
    duct::dgui::test::ImGuiContextGuard guard(420.0F, 220.0F);
    PaneTabStripFixture fixture;
    duct::dgui::DguiRuntime runtime;
    auto items = MakeItems();
    items[0].selected = false;
    auto missingSelection = DrawPaneTabStrip(
        runtime, fixture,
        {.availableRect = {.min = {.x = 20.0F, .y = 40.0F}, .max = {.x = 400.0F, .y = 200.0F}},
         .tabs = items});
    ASSERT_TRUE(missingSelection.IsErr());
    EXPECT_EQ(missingSelection.GetError().Code(), duct::ErrorCode::InvalidData);

    items = MakeItems();
    items[1].id = items[0].id;
    auto duplicateIdentity = DrawPaneTabStrip(
        runtime, fixture,
        {.availableRect = {.min = {.x = 20.0F, .y = 40.0F}, .max = {.x = 400.0F, .y = 200.0F}},
         .tabs = items});
    ASSERT_TRUE(duplicateIdentity.IsErr());
    EXPECT_EQ(duplicateIdentity.GetError().Code(), duct::ErrorCode::InvalidData);
}
