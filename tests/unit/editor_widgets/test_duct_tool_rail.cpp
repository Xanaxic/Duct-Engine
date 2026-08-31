#include "tests/unit/dgui/dgui_test_frame.h"

#include "engine/ui/editor_widgets/duct_compact_divider.h"
#include "engine/ui/editor_widgets/duct_tool_rail.h"
#include "engine/ui/ui_runtime/generated/editor_icon_manifest.generated.h"
#include "engine/ui/ui_runtime/ui_icon_registry.h"
#include "engine/ui/ui_runtime/ui_texture_policy.h"
#include "engine/ui/ui_theme/ui_theme.h"
#include "tests/support/ui_layout_scale_test_support.h"

#include <gtest/gtest.h>

#include <array>
#include <cstddef>
#include <limits>
#include <span>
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
        if (spec.family.empty() || spec.style.empty() || spec.sizePx <= 0.0F) {
            return duct::Result<duct::ui_theme::UiFontBinding>::Err(
                duct::ErrorCode::InvalidData, "TestFontResolver: invalid font specification",
                duct::ErrorSubsystem::Editor);
        }
        return duct::Result<duct::ui_theme::UiFontBinding>::Ok(duct::ui_theme::UiFontBinding{
            .handle = duct::ui_theme::UiFontHandle{.slot = 1, .generation = 1},
            .sizePx = spec.sizePx,
        });
    }
};

struct ToolRailFixture {
    duct::ui_theme::UiThemeRuntimeStore store{};
    duct::ui_runtime::UiIconRegistry icons{};
    duct::ui_runtime::UiTexturePolicy texturePolicy{};
    duct::ui_runtime::UiDrawContext ui{};

    ToolRailFixture() {
        TestFontResolver fonts;
        auto source = duct::ui_theme::MakeThemeSource(duct::ui_theme::UiThemeId::EditorGraphite);
        EXPECT_TRUE(source.IsOk()) << source.GetError().Message();
        auto tokens = duct::ui_theme::ResolveThemeTokens(source.Unwrap(), fonts, 1.0F, 1.0F);
        EXPECT_TRUE(tokens.IsOk()) << tokens.GetError().Message();
        EXPECT_TRUE(store.Apply(tokens.Unwrap()).IsOk());

        auto appliedIcons = icons.ApplyAtlases(kGeneratedTestAtlases,
                                               duct::ui_runtime::GeneratedEditorIconManifest());
        EXPECT_TRUE(appliedIcons.IsOk()) << appliedIcons.GetError().Message();
        const duct::ui_runtime::UiTextureRoleAvailabilityDesc availability{
            .role = duct::ui_runtime::UiTextureRole::IconAtlas,
            .availableSlots = 1,
        };
        duct::ui_runtime::UiTexturePolicyDesc policyDesc{};
        policyDesc.availability = &availability;
        policyDesc.availabilityCount = 1;
        EXPECT_TRUE(texturePolicy.Initialize(policyDesc).IsOk());

        ui = duct::ui_runtime::UiDrawContext{
            .theme = &store,
            .icons = &icons,
            .texturePolicy = &texturePolicy,
        };
    }

    [[nodiscard]] auto Style() const -> duct::editor_widgets::DuctToolRailStyle {
        const auto* tokens = store.Current();
        EXPECT_NE(tokens, nullptr);
        const auto body = tokens->fonts[static_cast<std::size_t>(duct::ui_theme::UiFontRole::Body)];
        const auto annotation =
            tokens->fonts[static_cast<std::size_t>(duct::ui_theme::UiFontRole::Annotation)];
        return duct::editor_widgets::DuctToolRailStyle{
            .bodyFont = body,
            .annotationFont = annotation,
            .surface = 0xFF202020U,
            .selectedSurface = 0xFF303030U,
            .accent = 0xFF0080FFU,
            .primaryText = 0xFFFFFFFFU,
            .secondaryText = 0xFFB0B0B0U,
            .mutedText = 0xFF707070U,
            .tooltipSurface = 0xFF181818U,
            .tooltipBorder = 0xFF404040U,
            .tooltipShortcut = 0xFF40A0FFU,
        };
    }
};

constexpr std::array kItems{
    duct::editor_widgets::DuctToolRailItemDesc{
        .id = {.value = "select"},
        .iconRole = duct::ui_theme::EditorIconRole::EditorSelect,
        .label = "Select",
        .tooltip =
            duct::editor_widgets::DuctToolRailTooltipDesc{
                .shortcut = "Q",
                .hint = "Select an item",
            },
    },
    duct::editor_widgets::DuctToolRailItemDesc{
        .id = {.value = "move"},
        .iconRole = duct::ui_theme::EditorIconRole::EditorMove,
        .label = "Move",
        .tooltip =
            duct::editor_widgets::DuctToolRailTooltipDesc{
                .shortcut = "W",
                .hint = "Move an item",
            },
        .separatorBefore = true,
    },
};

constexpr std::array kLongItems{
    duct::editor_widgets::DuctToolRailItemDesc{.id = {.value = "tool-0"},
                                               .iconRole =
                                                   duct::ui_theme::EditorIconRole::EditorSelect,
                                               .label = "Tool 0"},
    duct::editor_widgets::DuctToolRailItemDesc{.id = {.value = "tool-1"},
                                               .iconRole =
                                                   duct::ui_theme::EditorIconRole::EditorMove,
                                               .label = "Tool 1"},
    duct::editor_widgets::DuctToolRailItemDesc{.id = {.value = "tool-2"},
                                               .iconRole =
                                                   duct::ui_theme::EditorIconRole::EditorRotate,
                                               .label = "Tool 2"},
    duct::editor_widgets::DuctToolRailItemDesc{.id = {.value = "tool-3"},
                                               .iconRole =
                                                   duct::ui_theme::EditorIconRole::EditorScale,
                                               .label = "Tool 3"},
    duct::editor_widgets::DuctToolRailItemDesc{.id = {.value = "tool-4"},
                                               .iconRole =
                                                   duct::ui_theme::EditorIconRole::EditorTransform,
                                               .label = "Tool 4"},
    duct::editor_widgets::DuctToolRailItemDesc{.id = {.value = "tool-5"},
                                               .iconRole =
                                                   duct::ui_theme::EditorIconRole::EditorPivot,
                                               .label = "Tool 5"},
    duct::editor_widgets::DuctToolRailItemDesc{
        .id = {.value = "tool-6"},
        .iconRole = duct::ui_theme::EditorIconRole::EditorCreateGeometry,
        .label = "Tool 6"},
    duct::editor_widgets::DuctToolRailItemDesc{
        .id = {.value = "tool-7"},
        .iconRole = duct::ui_theme::EditorIconRole::EditorContextDeck,
        .label = "Tool 7"},
};

[[nodiscard]] auto MakeDesc(const ToolRailFixture& fixture)
    -> duct::editor_widgets::DuctToolRailDesc {
    return duct::editor_widgets::DuctToolRailDesc{
        .id = {.value = "test.tool-rail"},
        .rect = {.min = {.x = 10.0F, .y = 20.0F}, .max = {.x = 43.0F, .y = 170.0F}},
        .items = kItems,
        .selectedIndex = 0,
        .auxiliary =
            duct::editor_widgets::DuctToolRailAuxiliaryDesc{
                .id = {.value = "auxiliary"},
                .inactiveIconRole = duct::ui_theme::EditorIconRole::EditorContextDeckCollapsed,
                .activeIconRole = duct::ui_theme::EditorIconRole::EditorContextDeck,
            },
        .scale = duct::test::MakeUiLayoutScale(),
        .style = fixture.Style(),
    };
}

[[nodiscard]] auto DrawRail(duct::dgui::DguiRuntime& runtime, ToolRailFixture& fixture,
                            duct::editor_widgets::DuctToolRailDesc desc)
    -> duct::Result<duct::editor_widgets::DuctToolRailResult> {
    duct::dgui::test::ImGuiWindowScope window{"tool rail", 320.0F, 200.0F};
    auto frameResult = duct::dgui::test::BeginFrame(runtime, fixture.ui);
    if (frameResult.IsErr()) {
        return duct::Result<duct::editor_widgets::DuctToolRailResult>::Err(
            std::move(frameResult).TakeError());
    }
    auto frame = std::move(frameResult).Unwrap();
    auto canvasResult = duct::dgui::DguiCanvas::Create(frame);
    if (canvasResult.IsErr()) {
        auto aborted = frame.Abort();
        if (aborted.IsErr()) {
            return duct::Result<duct::editor_widgets::DuctToolRailResult>::Err(
                std::move(aborted).TakeError());
        }
        return duct::Result<duct::editor_widgets::DuctToolRailResult>::Err(
            std::move(canvasResult).TakeError());
    }
    auto canvas = std::move(canvasResult).Unwrap();
    auto foregroundResult =
        duct::dgui::DguiCanvas::Create(frame, duct::dgui::DguiCanvasLayer::Foreground);
    if (foregroundResult.IsErr()) {
        auto aborted = frame.Abort();
        if (aborted.IsErr()) {
            return duct::Result<duct::editor_widgets::DuctToolRailResult>::Err(
                std::move(aborted).TakeError());
        }
        return duct::Result<duct::editor_widgets::DuctToolRailResult>::Err(
            std::move(foregroundResult).TakeError());
    }
    auto foreground = std::move(foregroundResult).Unwrap();
    auto result = duct::editor_widgets::DuctToolRail(frame.Context(), canvas, foreground, desc);
    auto ended = frame.End();
    if (result.IsErr()) {
        return result;
    }
    if (ended.IsErr()) {
        return duct::Result<duct::editor_widgets::DuctToolRailResult>::Err(
            std::move(ended).TakeError());
    }
    return result;
}

[[nodiscard]] auto DrawRail(duct::dgui::DguiRuntime& runtime, ToolRailFixture& fixture)
    -> duct::Result<duct::editor_widgets::DuctToolRailResult> {
    return DrawRail(runtime, fixture, MakeDesc(fixture));
}

} // namespace

TEST(DuctCompactDivider, BuildsTheApprovedFourBandProfile) {
    const auto bands = duct::editor_widgets::BuildDuctCompactDividerBands(
        duct::editor_widgets::DuctCompactDividerDesc{
            .orientation = duct::editor_widgets::DuctCompactDividerOrientation::Horizontal,
            .position = 20.75F,
            .start = 5.25F,
            .end = 27.25F,
            .baseColor = 0xFF202020U,
        });
    ASSERT_TRUE(bands.IsOk()) << bands.GetError().Message();

    EXPECT_FLOAT_EQ(bands.Unwrap()[0].rect.min.x, 5.0F);
    EXPECT_FLOAT_EQ(bands.Unwrap()[0].rect.max.x, 28.0F);
    EXPECT_FLOAT_EQ(bands.Unwrap()[0].rect.min.y, 19.0F);
    EXPECT_FLOAT_EQ(bands.Unwrap()[3].rect.min.y, 22.0F);
    EXPECT_EQ(bands.Unwrap()[1].color, duct::dgui::MakeSrgbDeltaOverlay(0xFF202020U, -8));
    EXPECT_EQ(bands.Unwrap()[2].color, duct::dgui::MakeSrgbDeltaOverlay(0xFF202020U, 6));
}

TEST(DuctToolRailLayout, PreservesApprovedGeometryAtOneHundredPercent) {
    ToolRailFixture fixture;
    const auto layout = duct::editor_widgets::BuildDuctToolRailLayout(MakeDesc(fixture));
    ASSERT_TRUE(layout.IsOk()) << layout.GetError().Message();

    ASSERT_EQ(layout.Unwrap().itemRects.size(), 2U);
    EXPECT_FLOAT_EQ(layout.Unwrap().itemRects[0].min.x, 12.0F);
    EXPECT_FLOAT_EQ(layout.Unwrap().itemRects[0].min.y, 24.0F);
    EXPECT_FLOAT_EQ(layout.Unwrap().itemRects[0].max.x, 41.0F);
    EXPECT_FLOAT_EQ(layout.Unwrap().itemRects[0].max.y, 53.0F);
    EXPECT_FLOAT_EQ(layout.Unwrap().separatorPositions[0], 57.0F);
    EXPECT_FLOAT_EQ(layout.Unwrap().itemRects[1].min.y, 62.0F);
    ASSERT_TRUE(layout.Unwrap().auxiliaryRect.has_value());
    EXPECT_FLOAT_EQ(layout.Unwrap().auxiliaryRect->min.y, 137.0F);
    EXPECT_FLOAT_EQ(layout.Unwrap().auxiliaryRect->max.y, 166.0F);
}

TEST(DuctToolRailLayout, ScalesLogicalMetricsAtOneHundredTwentyFivePercent) {
    ToolRailFixture fixture;
    auto desc = MakeDesc(fixture);
    desc.rect = {.min = {.x = 12.5F, .y = 25.0F}, .max = {.x = 53.75F, .y = 212.5F}};
    desc.scale = duct::test::MakeUiLayoutScale(duct::ui_runtime::UiUserScale::Percent125);
    const auto layout = duct::editor_widgets::BuildDuctToolRailLayout(desc);
    ASSERT_TRUE(layout.IsOk()) << layout.GetError().Message();

    EXPECT_FLOAT_EQ(layout.Unwrap().itemRects[0].min.x, 15.0F);
    EXPECT_FLOAT_EQ(layout.Unwrap().itemRects[0].min.y, 30.0F);
    EXPECT_FLOAT_EQ(layout.Unwrap().itemRects[0].max.x, 51.25F);
    EXPECT_FLOAT_EQ(layout.Unwrap().itemRects[0].max.y, 66.25F);
    EXPECT_FLOAT_EQ(layout.Unwrap().separatorPositions[0], 71.25F);
    EXPECT_FLOAT_EQ(layout.Unwrap().itemRects[1].min.y, 77.5F);
}

TEST(DuctToolRailLayout, OnePixelAllocationIsEmptyAndNeverErrors) {
    ToolRailFixture fixture;
    auto desc = MakeDesc(fixture);
    desc.rect = {.min = {0.0F, 0.0F}, .max = {1.0F, 1.0F}};
    auto layout = duct::editor_widgets::BuildDuctToolRailLayout(desc);
    ASSERT_TRUE(layout.IsOk()) << layout.GetError().Message();
    EXPECT_EQ(layout.Unwrap().mode, duct::editor_widgets::DuctToolRailLayoutMode::Empty);
    EXPECT_FALSE(layout.Unwrap().auxiliaryRect.has_value());
    ASSERT_EQ(layout.Unwrap().itemRects.size(), desc.items.size());
    for (const auto& item : layout.Unwrap().itemRects) {
        EXPECT_FLOAT_EQ(item.Width(), 0.0F);
        EXPECT_FLOAT_EQ(item.Height(), 0.0F);
    }
}

TEST(DuctToolRailLayout, AuxiliaryExactlyFitsAndOwnsTheBottomWithoutOverlap) {
    ToolRailFixture fixture;
    auto desc = MakeDesc(fixture);
    desc.rect = {.min = {0.0F, 0.0F}, .max = {33.0F, 33.0F}};
    auto layout = duct::editor_widgets::BuildDuctToolRailLayout(desc);
    ASSERT_TRUE(layout.IsOk()) << layout.GetError().Message();
    ASSERT_TRUE(layout.Unwrap().auxiliaryRect.has_value());
    EXPECT_FLOAT_EQ(layout.Unwrap().auxiliaryRect->min.y, 0.0F);
    EXPECT_FLOAT_EQ(layout.Unwrap().auxiliaryRect->max.y, 29.0F);
    EXPECT_EQ(layout.Unwrap().mode, duct::editor_widgets::DuctToolRailLayoutMode::Empty);
    for (const auto& item : layout.Unwrap().itemRects) {
        EXPECT_LE(item.max.y, layout.Unwrap().auxiliaryRect->min.y);
    }
}

TEST(DuctToolRailLayout, SingleItemExactlyFitsWithoutAuxiliary) {
    ToolRailFixture fixture;
    auto desc = MakeDesc(fixture);
    desc.items = std::span{kItems}.first<1>();
    desc.auxiliary.reset();
    desc.rect = {.min = {0.0F, 0.0F}, .max = {33.0F, 33.0F}};
    auto layout = duct::editor_widgets::BuildDuctToolRailLayout(desc);
    ASSERT_TRUE(layout.IsOk()) << layout.GetError().Message();
    EXPECT_EQ(layout.Unwrap().mode, duct::editor_widgets::DuctToolRailLayoutMode::Full);
    EXPECT_FLOAT_EQ(layout.Unwrap().maximumScrollOffset, 0.0F);
    ASSERT_EQ(layout.Unwrap().itemRects.size(), 1U);
    EXPECT_FLOAT_EQ(layout.Unwrap().itemRects[0].min.y, 4.0F);
    EXPECT_FLOAT_EQ(layout.Unwrap().itemRects[0].max.y, 33.0F);
}

TEST(DuctToolRailLayout, LongListScrollOffsetClampsToBothBoundaries) {
    ToolRailFixture fixture;
    auto desc = MakeDesc(fixture);
    desc.items = kLongItems;
    desc.rect = {.min = {0.0F, 0.0F}, .max = {33.0F, 100.0F}};
    auto start = duct::editor_widgets::BuildDuctToolRailLayout(desc);
    ASSERT_TRUE(start.IsOk()) << start.GetError().Message();
    EXPECT_EQ(start.Unwrap().mode, duct::editor_widgets::DuctToolRailLayoutMode::Scrollable);
    EXPECT_GT(start.Unwrap().maximumScrollOffset, 0.0F);
    EXPECT_FLOAT_EQ(start.Unwrap().scrollOffset, 0.0F);
    ASSERT_TRUE(start.Unwrap().auxiliaryRect.has_value());
    for (const auto& item : start.Unwrap().itemRects) {
        EXPECT_LE(item.max.y, start.Unwrap().auxiliaryRect->min.y);
    }

    desc.scrollOffset = std::numeric_limits<float>::max();
    auto end = duct::editor_widgets::BuildDuctToolRailLayout(desc);
    ASSERT_TRUE(end.IsOk()) << end.GetError().Message();
    EXPECT_FLOAT_EQ(end.Unwrap().scrollOffset, end.Unwrap().maximumScrollOffset);
    ASSERT_TRUE(end.Unwrap().auxiliaryRect.has_value());
    for (const auto& item : end.Unwrap().itemRects) {
        EXPECT_LE(item.max.y, end.Unwrap().auxiliaryRect->min.y);
    }
}

TEST(DuctToolRailLayout, RejectsInvalidCapabilityMasks) {
    ToolRailFixture fixture;
    constexpr std::array wrongSize{true};
    auto desc = MakeDesc(fixture);
    desc.itemEnabled = wrongSize;
    EXPECT_TRUE(duct::editor_widgets::BuildDuctToolRailLayout(desc).IsErr());

    constexpr std::array disabledSelection{false, true};
    desc.itemEnabled = disabledSelection;
    EXPECT_TRUE(duct::editor_widgets::BuildDuctToolRailLayout(desc).IsErr());
}

TEST(DuctToolRailInteraction, ReturnsActivatedItemWithoutOwningSelectionState) {
    duct::dgui::test::ImGuiContextGuard guard;
    ToolRailFixture fixture;
    duct::dgui::DguiRuntime runtime;

    ASSERT_TRUE(DrawRail(runtime, fixture).IsOk());
    duct::dgui::test::QueueMousePosition(26.0F, 76.0F);
    duct::dgui::test::QueuePrimaryMouseButton(true);
    ASSERT_TRUE(DrawRail(runtime, fixture).IsOk());
    duct::dgui::test::QueueMousePosition(26.0F, 76.0F);
    duct::dgui::test::QueuePrimaryMouseButton(false);
    const auto released = DrawRail(runtime, fixture);
    ASSERT_TRUE(released.IsOk()) << released.GetError().Message();

    ASSERT_TRUE(released.Unwrap().activatedIndex.has_value());
    EXPECT_EQ(*released.Unwrap().activatedIndex, 1U);
}

TEST(DuctToolRailInteraction, DisabledItemCannotActivate) {
    duct::dgui::test::ImGuiContextGuard guard;
    ToolRailFixture fixture;
    duct::dgui::DguiRuntime runtime;
    constexpr std::array capabilities{true, false};
    auto desc = MakeDesc(fixture);
    desc.itemEnabled = capabilities;

    ASSERT_TRUE(DrawRail(runtime, fixture, desc).IsOk());
    duct::dgui::test::QueueMousePosition(26.0F, 76.0F);
    duct::dgui::test::QueuePrimaryMouseButton(true);
    ASSERT_TRUE(DrawRail(runtime, fixture, desc).IsOk());
    duct::dgui::test::QueueMousePosition(26.0F, 76.0F);
    duct::dgui::test::QueuePrimaryMouseButton(false);
    const auto released = DrawRail(runtime, fixture, desc);
    ASSERT_TRUE(released.IsOk()) << released.GetError().Message();

    EXPECT_FALSE(released.Unwrap().activatedIndex.has_value());
    EXPECT_FALSE(released.Unwrap().hoveredIndex.has_value());
}

TEST(DuctToolRailRendering, DoesNotRequireTooltipFontsWhenItemsDoNotDeclareTooltips) {
    duct::dgui::test::ImGuiContextGuard guard;
    ToolRailFixture fixture;
    duct::dgui::DguiRuntime runtime;
    constexpr std::array items{
        duct::editor_widgets::DuctToolRailItemDesc{
            .id = {.value = "select-without-tooltip"},
            .iconRole = duct::ui_theme::EditorIconRole::EditorSelect,
            .label = "Select",
        },
    };
    auto desc = MakeDesc(fixture);
    desc.items = items;
    desc.selectedIndex = 0;
    desc.auxiliary.reset();
    desc.style.bodyFont = {};
    desc.style.annotationFont = {};

    ASSERT_TRUE(DrawRail(runtime, fixture, desc).IsOk());
    duct::dgui::test::QueueMousePosition(26.0F, 38.0F);
    const auto rendered = DrawRail(runtime, fixture, desc);
    ASSERT_TRUE(rendered.IsOk()) << rendered.GetError().Message();
    ASSERT_TRUE(rendered.Unwrap().hoveredIndex.has_value());
    EXPECT_EQ(*rendered.Unwrap().hoveredIndex, 0U);
}

TEST(DuctToolRailInteraction, ReturnsAuxiliaryIntentWithoutOwningProductState) {
    duct::dgui::test::ImGuiContextGuard guard;
    ToolRailFixture fixture;
    duct::dgui::DguiRuntime runtime;

    ASSERT_TRUE(DrawRail(runtime, fixture).IsOk());
    duct::dgui::test::QueueMousePosition(26.0F, 151.0F);
    duct::dgui::test::QueuePrimaryMouseButton(true);
    ASSERT_TRUE(DrawRail(runtime, fixture).IsOk());
    duct::dgui::test::QueueMousePosition(26.0F, 151.0F);
    duct::dgui::test::QueuePrimaryMouseButton(false);
    const auto released = DrawRail(runtime, fixture);
    ASSERT_TRUE(released.IsOk()) << released.GetError().Message();

    EXPECT_TRUE(released.Unwrap().auxiliaryPressed);
    EXPECT_FALSE(released.Unwrap().activatedIndex.has_value());
}
