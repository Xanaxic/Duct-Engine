#include "tests/unit/dgui/dgui_test_frame.h"

#include "engine/ui/editor_widgets/duct_pane_tab_strip.h"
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
    std::array<duct::ui_runtime::IconAtlasDesc,
               duct::ui_runtime::kGeneratedEditorIconAtlasLayouts.size()>
        atlases{};
    for (std::size_t index = 0; index < atlases.size(); ++index) {
        const auto& layout = duct::ui_runtime::kGeneratedEditorIconAtlasLayouts[index];
        atlases[index] = duct::ui_runtime::IconAtlasDesc{
            .texture = duct::ui_runtime::UiTextureHandle::Unpack(0x0000000200000001ULL + index),
            .width = layout.width,
            .height = layout.height,
        };
    }
    return atlases;
}

inline constexpr auto kGeneratedTestAtlases = MakeGeneratedTestAtlases();

class TestFontResolver final : public duct::ui_theme::IFontResolver {
  public:
    auto ResolveFont(const duct::ui_theme::FontSpec& spec)
        -> duct::Result<duct::ui_theme::FontBinding> override {
        return duct::Result<duct::ui_theme::FontBinding>::Ok({
            .handle = {.slot = 1, .generation = 1},
            .sizePx = spec.sizePx,
        });
    }
};

struct PaneTabStripFixture {
    duct::ui_theme::RuntimeStore theme;
    duct::ui_runtime::IconRegistry icons;
    duct::ui_runtime::TexturePolicy texturePolicy;
    duct::ui_runtime::UiDrawContext ui;

    PaneTabStripFixture() {
        TestFontResolver resolver;
        auto source = duct::ui_theme::MakeThemeSource(duct::ui_theme::ThemeId::EditorGraphite);
        EXPECT_TRUE(source.IsOk()) << source.GetError().Message();
        auto tokens = duct::ui_theme::ResolveThemeTokens(source.Unwrap(), resolver, 1.0F, 1.0F);
        EXPECT_TRUE(tokens.IsOk()) << tokens.GetError().Message();
        EXPECT_TRUE(theme.Apply(tokens.Unwrap()).IsOk());
        EXPECT_TRUE(icons
                        .ApplyAtlases(kGeneratedTestAtlases,
                                      duct::ui_runtime::GeneratedEditorIconManifest())
                        .IsOk());
        const duct::ui_runtime::TextureRoleAvailabilityDesc availability{
            .role = duct::ui_runtime::TextureRole::IconAtlas,
            .availableSlots = 1,
        };
        duct::ui_runtime::TexturePolicyDesc policy{};
        policy.availability = &availability;
        policy.availabilityCount = 1;
        EXPECT_TRUE(texturePolicy.Initialize(policy).IsOk());
        ui = {.theme = &theme, .icons = &icons, .texturePolicy = &texturePolicy};
    }
};

[[nodiscard]] auto DrawPaneTabStrip(duct::dgui::Runtime& runtime, PaneTabStripFixture& fixture,
                                    const duct::editor_widgets::PaneTabStripDesc& desc)
    -> duct::Result<duct::editor_widgets::PaneTabStripResult> {
    duct::dgui::test::ImGuiWindowScope window{"pane tab strip", 420.0F, 220.0F};
    auto frameResult = duct::dgui::test::BeginFrame(runtime, fixture.ui);
    if (frameResult.IsErr()) {
        return duct::Result<duct::editor_widgets::PaneTabStripResult>::Err(
            std::move(frameResult).TakeError());
    }
    auto frame = std::move(frameResult).Unwrap();
    auto canvasResult = duct::dgui::Canvas::Create(frame);
    if (canvasResult.IsErr()) {
        return duct::Result<duct::editor_widgets::PaneTabStripResult>::Err(
            std::move(canvasResult).TakeError());
    }
    auto canvas = std::move(canvasResult).Unwrap();
    auto result = duct::editor_widgets::PaneTabStrip(frame, canvas, desc);
    auto ended = frame.End();
    if (result.IsErr()) {
        return result;
    }
    if (ended.IsErr()) {
        return duct::Result<duct::editor_widgets::PaneTabStripResult>::Err(
            std::move(ended).TakeError());
    }
    return result;
}

constexpr duct::dgui::Id kGroupDragHandleId{.value = "pane-tab-group-drag"};

constexpr auto MakeItems() {
    return std::array{
        duct::editor_widgets::PaneTabDesc{
            .id = {.value = "pane-tab-hierarchy"},
            .label = "Hierarchy",
            .icon = duct::ui_theme::EditorIconRole::EditorCollection,
            .selected = true,
        },
        duct::editor_widgets::PaneTabDesc{
            .id = {.value = "pane-tab-inspector"},
            .label = "Inspector",
            .icon = duct::ui_theme::EditorIconRole::EditorPanel,
        },
        duct::editor_widgets::PaneTabDesc{
            .id = {.value = "pane-tab-output"},
            .label = "Output Log",
            .icon = duct::ui_theme::EditorIconRole::EditorOutput,
        },
    };
}

} // namespace

TEST(DuctPaneTabStrip, OwnsCompactGeometryAndVisibleSpacing) {
    duct::dgui::test::ImGuiContextGuard guard(420.0F, 220.0F);
    PaneTabStripFixture fixture;
    duct::dgui::Runtime runtime;
    const auto items = MakeItems();

    auto result = DrawPaneTabStrip(
        runtime, fixture,
        {.availableRect = {.min = {.x = 20.0F, .y = 40.0F}, .max = {.x = 400.0F, .y = 200.0F}},
         .tabs = items,
         .groupDragHandleId = kGroupDragHandleId,
         .scale = duct::test::MakeLayoutScale()});

    ASSERT_TRUE(result.IsOk()) << result.GetError().Message();
    const auto& layout = result.Unwrap().layout;
    ASSERT_EQ(layout.tabs.size(), items.size());
    EXPECT_FLOAT_EQ(layout.stripRect.min.x, 20.0F);
    EXPECT_FLOAT_EQ(layout.stripRect.min.y, 40.0F);
    EXPECT_FLOAT_EQ(layout.stripRect.max.y, 59.0F);
    ASSERT_TRUE(layout.groupDragHandleRect.has_value());
    EXPECT_FLOAT_EQ(layout.groupDragHandleRect->min.x, 20.0F);
    EXPECT_FLOAT_EQ(layout.groupDragHandleRect->max.x, 42.0F);
    EXPECT_FLOAT_EQ(layout.tabs[0].rect.min.x, 46.0F);
    EXPECT_FLOAT_EQ(layout.tabs[1].rect.min.x - layout.tabs[0].rect.max.x, 4.0F);
    EXPECT_LT(layout.tabs.back().rect.max.x, layout.stripRect.max.x);
    ASSERT_TRUE(layout.unusedBackdropRect.has_value());
    EXPECT_FLOAT_EQ(layout.unusedBackdropRect->min.x, layout.tabs.back().rect.max.x);
    EXPECT_FLOAT_EQ(layout.unusedBackdropRect->min.y, layout.stripRect.min.y);
    EXPECT_FLOAT_EQ(layout.unusedBackdropRect->max.x, layout.stripRect.max.x);
    EXPECT_FLOAT_EQ(layout.unusedBackdropRect->max.y, layout.stripRect.max.y);
}

TEST(DuctPaneTabStrip, ReportsTheHeldItemBySourceIndex) {
    duct::dgui::test::ImGuiContextGuard guard(420.0F, 220.0F);
    PaneTabStripFixture fixture;
    duct::dgui::Runtime runtime;
    const auto items = MakeItems();
    duct::editor_widgets::PaneTabStripDesc desc{
        .availableRect = {.min = {.x = 20.0F, .y = 40.0F}, .max = {.x = 400.0F, .y = 200.0F}},
        .tabs = items,
        .groupDragHandleId = kGroupDragHandleId,
        .scale = duct::test::MakeLayoutScale(),
    };
    auto initial = DrawPaneTabStrip(runtime, fixture, desc);
    ASSERT_TRUE(initial.IsOk()) << initial.GetError().Message();
    const auto target = initial.Unwrap().layout.tabs[1].rect;
    duct::dgui::test::QueueMousePosition((target.min.x + target.max.x) * 0.5F,
                                         (target.min.y + target.max.y) * 0.5F);
    duct::dgui::test::QueuePrimaryMouseButton(true);
    desc.input.primaryPointerDown = true;
    desc.input.primaryPointerPressed = true;

    auto held = DrawPaneTabStrip(runtime, fixture, desc);

    ASSERT_TRUE(held.IsOk()) << held.GetError().Message();
    ASSERT_TRUE(held.Unwrap().heldTabIndex.has_value());
    EXPECT_EQ(*held.Unwrap().heldTabIndex, 1U);
    ASSERT_TRUE(held.Unwrap().pressedTabIndex.has_value());
    EXPECT_EQ(*held.Unwrap().pressedTabIndex, 1U);

    duct::dgui::test::QueueMousePosition((target.min.x + target.max.x) * 0.5F,
                                         (target.min.y + target.max.y) * 0.5F);
    duct::dgui::test::QueuePrimaryMouseButton(false);
    desc.input = {.primaryPointerReleased = true,
                  .pointerPosition = {.x = (target.min.x + target.max.x) * 0.5F,
                                      .y = (target.min.y + target.max.y) * 0.5F}};
    auto released = DrawPaneTabStrip(runtime, fixture, desc);
    ASSERT_TRUE(released.IsOk()) << released.GetError().Message();
    ASSERT_TRUE(released.Unwrap().releasedTabIndex.has_value());
    EXPECT_EQ(*released.Unwrap().releasedTabIndex, 1U);
}

TEST(DuctPaneTabStrip, ReportsPointerGestureAndExactSameStripInsertion) {
    duct::dgui::test::ImGuiContextGuard guard(420.0F, 220.0F);
    PaneTabStripFixture fixture;
    duct::dgui::Runtime runtime;
    const auto items = MakeItems();
    const duct::editor_widgets::PaneTabStripDesc baseDesc{
        .availableRect = {.min = {.x = 20.0F, .y = 40.0F}, .max = {.x = 400.0F, .y = 200.0F}},
        .tabs = items,
        .groupDragHandleId = kGroupDragHandleId,
        .scale = duct::test::MakeLayoutScale(),
    };
    auto initial = DrawPaneTabStrip(runtime, fixture, baseDesc);
    ASSERT_TRUE(initial.IsOk()) << initial.GetError().Message();
    const auto secondTab = initial.Unwrap().layout.tabs[1].rect;
    const duct::dgui::Vec2 pointer{
        .x = secondTab.max.x + 12.0F,
        .y = (secondTab.min.y + secondTab.max.y) * 0.5F,
    };

    auto dragging = DrawPaneTabStrip(runtime, fixture,
                                     {.availableRect = baseDesc.availableRect,
                                      .tabs = items,
                                      .drag =
                                          duct::editor_widgets::PaneTabDragVisual{
                                              .sourceIndex = 0U,
                                              .pointer = pointer,
                                          },
                                      .groupDragHandleId = kGroupDragHandleId,
                                      .scale = duct::test::MakeLayoutScale()});

    ASSERT_TRUE(dragging.IsOk()) << dragging.GetError().Message();
    const auto& layout = dragging.Unwrap().layout;
    ASSERT_TRUE(layout.sourcePlaceholderRect.has_value());
    EXPECT_FLOAT_EQ(layout.sourcePlaceholderRect->min.x, layout.tabs[0].rect.min.x);
    ASSERT_TRUE(layout.ghostRect.has_value());
    EXPECT_NEAR(layout.ghostRect->min.x, pointer.x + 6.0F, 0.001F);
    EXPECT_NEAR(layout.ghostRect->min.y, pointer.y + 4.0F, 0.001F);
    ASSERT_TRUE(layout.insertionIndex.has_value());
    EXPECT_EQ(*layout.insertionIndex, 1U);
    EXPECT_TRUE(layout.insertionLineRect.has_value());

    const duct::dgui::Vec2 afterLast{
        .x = initial.Unwrap().layout.tabs.back().rect.max.x + 2.0F,
        .y = pointer.y,
    };
    auto insertAtEnd = DrawPaneTabStrip(runtime, fixture,
                                        {.availableRect = baseDesc.availableRect,
                                         .tabs = items,
                                         .drag =
                                             duct::editor_widgets::PaneTabDragVisual{
                                                 .sourceIndex = 0U,
                                                 .pointer = afterLast,
                                             },
                                         .groupDragHandleId = kGroupDragHandleId,
                                         .scale = duct::test::MakeLayoutScale()});
    ASSERT_TRUE(insertAtEnd.IsOk()) << insertAtEnd.GetError().Message();
    ASSERT_TRUE(insertAtEnd.Unwrap().layout.insertionIndex.has_value());
    EXPECT_EQ(*insertAtEnd.Unwrap().layout.insertionIndex, 2U);
    EXPECT_TRUE(insertAtEnd.Unwrap().layout.insertionLineRect.has_value());
}

TEST(DuctPaneTabStrip, HidesInsertionLineWhenTheSourceSlotDoesNotChange) {
    duct::dgui::test::ImGuiContextGuard guard(420.0F, 220.0F);
    PaneTabStripFixture fixture;
    duct::dgui::Runtime runtime;
    const auto items = MakeItems();
    const duct::editor_widgets::PaneTabStripDesc baseDesc{
        .availableRect = {.min = {.x = 20.0F, .y = 40.0F}, .max = {.x = 400.0F, .y = 200.0F}},
        .tabs = items,
        .groupDragHandleId = kGroupDragHandleId,
        .scale = duct::test::MakeLayoutScale(),
    };
    auto initial = DrawPaneTabStrip(runtime, fixture, baseDesc);
    ASSERT_TRUE(initial.IsOk()) << initial.GetError().Message();
    const auto firstTab = initial.Unwrap().layout.tabs.front().rect;
    const auto lastTab = initial.Unwrap().layout.tabs.back().rect;

    auto firstUnchanged =
        DrawPaneTabStrip(runtime, fixture,
                         {.availableRect = baseDesc.availableRect,
                          .tabs = items,
                          .drag =
                              duct::editor_widgets::PaneTabDragVisual{
                                  .sourceIndex = 0U,
                                  .pointer = {.x = firstTab.min.x + 2.0F,
                                              .y = (firstTab.min.y + firstTab.max.y) * 0.5F},
                              },
                          .groupDragHandleId = kGroupDragHandleId,
                          .scale = duct::test::MakeLayoutScale()});
    ASSERT_TRUE(firstUnchanged.IsOk()) << firstUnchanged.GetError().Message();
    ASSERT_TRUE(firstUnchanged.Unwrap().layout.insertionIndex.has_value());
    EXPECT_EQ(*firstUnchanged.Unwrap().layout.insertionIndex, 0U);
    EXPECT_FALSE(firstUnchanged.Unwrap().layout.insertionLineRect.has_value());

    auto lastUnchanged =
        DrawPaneTabStrip(runtime, fixture,
                         {.availableRect = baseDesc.availableRect,
                          .tabs = items,
                          .drag =
                              duct::editor_widgets::PaneTabDragVisual{
                                  .sourceIndex = 2U,
                                  .pointer = {.x = lastTab.max.x - 2.0F,
                                              .y = (lastTab.min.y + lastTab.max.y) * 0.5F},
                              },
                          .groupDragHandleId = kGroupDragHandleId,
                          .scale = duct::test::MakeLayoutScale()});
    ASSERT_TRUE(lastUnchanged.IsOk()) << lastUnchanged.GetError().Message();
    ASSERT_TRUE(lastUnchanged.Unwrap().layout.insertionIndex.has_value());
    EXPECT_EQ(*lastUnchanged.Unwrap().layout.insertionIndex, 2U);
    EXPECT_FALSE(lastUnchanged.Unwrap().layout.insertionLineRect.has_value());
}

TEST(DuctPaneTabStrip, ResolvesForeignInsertionAlongTheDestinationStrip) {
    duct::dgui::test::ImGuiContextGuard guard(420.0F, 220.0F);
    PaneTabStripFixture fixture;
    duct::dgui::Runtime runtime;
    const auto items = MakeItems();
    const duct::editor_widgets::PaneTabStripDesc baseDesc{
        .availableRect = {.min = {.x = 20.0F, .y = 40.0F}, .max = {.x = 400.0F, .y = 200.0F}},
        .tabs = items,
        .groupDragHandleId = kGroupDragHandleId,
        .scale = duct::test::MakeLayoutScale(),
    };
    auto initial = DrawPaneTabStrip(runtime, fixture, baseDesc);
    ASSERT_TRUE(initial.IsOk()) << initial.GetError().Message();
    const auto firstTab = initial.Unwrap().layout.tabs.front().rect;
    const auto lastTab = initial.Unwrap().layout.tabs.back().rect;

    auto beforeFirst =
        DrawPaneTabStrip(runtime, fixture,
                         {.availableRect = baseDesc.availableRect,
                          .tabs = items,
                          .drop =
                              duct::editor_widgets::PaneTabDropVisual{
                                  .pointer = {.x = firstTab.min.x + 2.0F,
                                              .y = (firstTab.min.y + firstTab.max.y) * 0.5F},
                              },
                          .groupDragHandleId = kGroupDragHandleId,
                          .scale = duct::test::MakeLayoutScale()});
    ASSERT_TRUE(beforeFirst.IsOk()) << beforeFirst.GetError().Message();
    ASSERT_TRUE(beforeFirst.Unwrap().layout.insertionIndex.has_value());
    EXPECT_EQ(*beforeFirst.Unwrap().layout.insertionIndex, 0U);
    EXPECT_TRUE(beforeFirst.Unwrap().layout.insertionLineRect.has_value());
    EXPECT_FALSE(beforeFirst.Unwrap().layout.ghostRect.has_value());

    auto afterLast =
        DrawPaneTabStrip(runtime, fixture,
                         {.availableRect = baseDesc.availableRect,
                          .tabs = items,
                          .drop =
                              duct::editor_widgets::PaneTabDropVisual{
                                  .pointer = {.x = lastTab.max.x + 2.0F,
                                              .y = (lastTab.min.y + lastTab.max.y) * 0.5F},
                              },
                          .groupDragHandleId = kGroupDragHandleId,
                          .scale = duct::test::MakeLayoutScale()});
    ASSERT_TRUE(afterLast.IsOk()) << afterLast.GetError().Message();
    ASSERT_TRUE(afterLast.Unwrap().layout.insertionIndex.has_value());
    EXPECT_EQ(*afterLast.Unwrap().layout.insertionIndex, 3U);
    EXPECT_TRUE(afterLast.Unwrap().layout.insertionLineRect.has_value());
}

TEST(DuctPaneTabStrip, OccupiesIncomingSlotAndShiftsDestinationTabs) {
    duct::dgui::test::ImGuiContextGuard guard(420.0F, 220.0F);
    PaneTabStripFixture fixture;
    duct::dgui::Runtime runtime;
    const std::array destTabs{
        duct::editor_widgets::PaneTabDesc{
            .id = {.value = "pane-tab-output"},
            .label = "Output Log",
            .icon = duct::ui_theme::EditorIconRole::EditorOutput,
            .selected = true,
        },
    };
    const duct::editor_widgets::PaneTabDesc incoming{
        .id = {.value = "editor.workspace.incoming_tab.console"},
        .label = "Console",
        .icon = duct::ui_theme::EditorIconRole::EditorPanel,
        .selected = true,
    };
    const duct::dgui::Rect available{
        .min = {.x = 20.0F, .y = 40.0F},
        .max = {.x = 400.0F, .y = 200.0F},
    };
    auto idle = DrawPaneTabStrip(runtime, fixture,
                                 {.availableRect = available,
                                  .tabs = destTabs,
                                  .groupDragHandleId = kGroupDragHandleId,
                                  .scale = duct::test::MakeLayoutScale()});
    ASSERT_TRUE(idle.IsOk()) << idle.GetError().Message();
    const auto idleDest = idle.Unwrap().layout.tabs.front().rect;
    const duct::dgui::Vec2 paneTargetPointer{
        .x = 210.0F,
        .y = 120.0F,
    };

    auto atFront = DrawPaneTabStrip(runtime, fixture,
                                    {.availableRect = available,
                                     .tabs = destTabs,
                                     .drop =
                                         duct::editor_widgets::PaneTabDropVisual{
                                             .pointer = paneTargetPointer,
                                             .insertionIndex = 0U,
                                             .incomingTabs = {incoming},
                                         },
                                     .groupDragHandleId = kGroupDragHandleId,
                                     .scale = duct::test::MakeLayoutScale()});
    ASSERT_TRUE(atFront.IsOk()) << atFront.GetError().Message();
    const auto& frontLayout = atFront.Unwrap().layout;
    ASSERT_TRUE(frontLayout.incomingRect.has_value());
    ASSERT_EQ(frontLayout.tabs.size(), 1U);
    EXPECT_FLOAT_EQ(frontLayout.incomingRect->min.x, frontLayout.stripRect.min.x);
    EXPECT_LE(frontLayout.incomingRect->max.x, frontLayout.tabs.front().rect.min.x);
    EXPECT_GT(frontLayout.tabs.front().rect.min.x, idleDest.min.x);
    EXPECT_FALSE(frontLayout.insertionLineRect.has_value());
    ASSERT_TRUE(frontLayout.insertionIndex.has_value());
    EXPECT_EQ(*frontLayout.insertionIndex, 0U);

    auto atEnd = DrawPaneTabStrip(runtime, fixture,
                                  {.availableRect = available,
                                   .tabs = destTabs,
                                   .drop =
                                       duct::editor_widgets::PaneTabDropVisual{
                                           .pointer = paneTargetPointer,
                                           .insertionIndex = 1U,
                                           .incomingTabs = {incoming},
                                       },
                                   .groupDragHandleId = kGroupDragHandleId,
                                   .scale = duct::test::MakeLayoutScale()});
    ASSERT_TRUE(atEnd.IsOk()) << atEnd.GetError().Message();
    const auto& endLayout = atEnd.Unwrap().layout;
    ASSERT_TRUE(endLayout.incomingRect.has_value());
    ASSERT_EQ(endLayout.tabs.size(), 1U);
    EXPECT_FLOAT_EQ(endLayout.tabs.front().rect.min.x, endLayout.stripRect.min.x);
    EXPECT_LE(endLayout.tabs.front().rect.max.x, endLayout.incomingRect->min.x);
    EXPECT_FALSE(endLayout.insertionLineRect.has_value());
}

TEST(DuctPaneTabStrip, LeavesDestinationTabsUnmovedWhenPointerIsOnTheStrip) {
    duct::dgui::test::ImGuiContextGuard guard(420.0F, 220.0F);
    PaneTabStripFixture fixture;
    duct::dgui::Runtime runtime;
    const auto items = MakeItems();
    const duct::dgui::Rect available{
        .min = {.x = 20.0F, .y = 40.0F},
        .max = {.x = 400.0F, .y = 200.0F},
    };
    auto idle = DrawPaneTabStrip(runtime, fixture,
                                 {.availableRect = available,
                                  .tabs = items,
                                  .groupDragHandleId = kGroupDragHandleId,
                                  .scale = duct::test::MakeLayoutScale()});
    ASSERT_TRUE(idle.IsOk()) << idle.GetError().Message();
    const auto idleFirst = idle.Unwrap().layout.tabs.front().rect;
    const duct::editor_widgets::PaneTabDesc incoming{
        .id = {.value = "editor.workspace.incoming_tab.console"},
        .label = "Console",
        .icon = duct::ui_theme::EditorIconRole::EditorPanel,
        .selected = true,
    };

    auto onStrip =
        DrawPaneTabStrip(runtime, fixture,
                         {.availableRect = available,
                          .tabs = items,
                          .drop =
                              duct::editor_widgets::PaneTabDropVisual{
                                  .pointer = {.x = idleFirst.min.x + 2.0F,
                                              .y = (idleFirst.min.y + idleFirst.max.y) * 0.5F},
                                  .insertionIndex = 0U,
                                  .incomingTabs = {incoming},
                              },
                          .groupDragHandleId = kGroupDragHandleId,
                          .scale = duct::test::MakeLayoutScale()});
    ASSERT_TRUE(onStrip.IsOk()) << onStrip.GetError().Message();
    const auto& layout = onStrip.Unwrap().layout;
    EXPECT_FALSE(layout.incomingRect.has_value());
    ASSERT_EQ(layout.tabs.size(), items.size());
    EXPECT_FLOAT_EQ(layout.tabs.front().rect.min.x, idleFirst.min.x);
    EXPECT_FLOAT_EQ(layout.tabs.front().rect.max.x, idleFirst.max.x);
    EXPECT_TRUE(layout.insertionLineRect.has_value());
}

TEST(DuctPaneTabStrip, RejectsAmbiguousSelectionAndControlIdentity) {
    duct::dgui::test::ImGuiContextGuard guard(420.0F, 220.0F);
    PaneTabStripFixture fixture;
    duct::dgui::Runtime runtime;
    auto items = MakeItems();
    items[0].selected = false;
    auto missingSelection = DrawPaneTabStrip(
        runtime, fixture,
        {.availableRect = {.min = {.x = 20.0F, .y = 40.0F}, .max = {.x = 400.0F, .y = 200.0F}},
         .tabs = items,
         .groupDragHandleId = kGroupDragHandleId,
         .scale = duct::test::MakeLayoutScale()});
    ASSERT_TRUE(missingSelection.IsErr());
    EXPECT_EQ(missingSelection.GetError().Code(), duct::ErrorCode::InvalidData);

    items = MakeItems();
    items[1].id = items[0].id;
    auto duplicateIdentity = DrawPaneTabStrip(
        runtime, fixture,
        {.availableRect = {.min = {.x = 20.0F, .y = 40.0F}, .max = {.x = 400.0F, .y = 200.0F}},
         .tabs = items,
         .groupDragHandleId = kGroupDragHandleId,
         .scale = duct::test::MakeLayoutScale()});
    ASSERT_TRUE(duplicateIdentity.IsErr());
    EXPECT_EQ(duplicateIdentity.GetError().Code(), duct::ErrorCode::InvalidData);
}

TEST(DuctPaneTabStrip, OmitsGroupDragHandleForASingleTab) {
    duct::dgui::test::ImGuiContextGuard guard(420.0F, 220.0F);
    PaneTabStripFixture fixture;
    duct::dgui::Runtime runtime;
    const std::array items{
        duct::editor_widgets::PaneTabDesc{
            .id = {.value = "pane-tab-console"},
            .label = "Console",
            .icon = duct::ui_theme::EditorIconRole::EditorConsole,
            .selected = true,
        },
    };
    auto result = DrawPaneTabStrip(
        runtime, fixture,
        {.availableRect = {.min = {.x = 20.0F, .y = 40.0F}, .max = {.x = 400.0F, .y = 200.0F}},
         .tabs = items,
         .groupDragHandleId = kGroupDragHandleId,
         .scale = duct::test::MakeLayoutScale()});
    ASSERT_TRUE(result.IsOk()) << result.GetError().Message();
    EXPECT_FALSE(result.Unwrap().layout.groupDragHandleRect.has_value());
    EXPECT_FLOAT_EQ(result.Unwrap().layout.tabs.front().rect.min.x, 20.0F);
}

TEST(DuctPaneTabStrip, ReportsGroupDragHandlePress) {
    duct::dgui::test::ImGuiContextGuard guard(420.0F, 220.0F);
    PaneTabStripFixture fixture;
    duct::dgui::Runtime runtime;
    const auto items = MakeItems();
    duct::editor_widgets::PaneTabStripDesc desc{
        .availableRect = {.min = {.x = 20.0F, .y = 40.0F}, .max = {.x = 400.0F, .y = 200.0F}},
        .tabs = items,
        .groupDragHandleId = kGroupDragHandleId,
        .scale = duct::test::MakeLayoutScale(),
    };
    auto idle = DrawPaneTabStrip(runtime, fixture, desc);
    ASSERT_TRUE(idle.IsOk()) << idle.GetError().Message();
    ASSERT_TRUE(idle.Unwrap().layout.groupDragHandleRect.has_value());
    const auto handle = *idle.Unwrap().layout.groupDragHandleRect;
    duct::dgui::test::QueueMousePosition((handle.min.x + handle.max.x) * 0.5F,
                                         (handle.min.y + handle.max.y) * 0.5F);
    duct::dgui::test::QueuePrimaryMouseButton(true);
    desc.input.primaryPointerDown = true;
    desc.input.primaryPointerPressed = true;
    auto pressed = DrawPaneTabStrip(runtime, fixture, desc);
    ASSERT_TRUE(pressed.IsOk()) << pressed.GetError().Message();
    EXPECT_TRUE(pressed.Unwrap().pressedGroupDragHandle);
    EXPECT_FALSE(pressed.Unwrap().pressedTabIndex.has_value());
}

TEST(DuctPaneTabStrip, GroupDragGhostLaysOutIconOnlyTabsInARow) {
    duct::dgui::test::ImGuiContextGuard guard(420.0F, 220.0F);
    PaneTabStripFixture fixture;
    duct::dgui::Runtime runtime;
    const auto items = MakeItems();
    auto result = DrawPaneTabStrip(
        runtime, fixture,
        {.availableRect = {.min = {.x = 20.0F, .y = 40.0F}, .max = {.x = 400.0F, .y = 200.0F}},
         .tabs = items,
         .groupDrag =
             duct::editor_widgets::PaneGroupDragVisual{.pointer = {.x = 80.0F, .y = 70.0F}},
         .groupDragHandleId = kGroupDragHandleId,
         .scale = duct::test::MakeLayoutScale()});
    ASSERT_TRUE(result.IsOk()) << result.GetError().Message();
    const auto& layout = result.Unwrap().layout;
    ASSERT_EQ(layout.ghostRects.size(), items.size());
    EXPECT_FLOAT_EQ(layout.ghostRects[0].min.y, layout.ghostRects[1].min.y);
    EXPECT_GT(layout.ghostRects[1].min.x, layout.ghostRects[0].max.x);
    EXPECT_LT(layout.ghostRects.back().max.x - layout.ghostRects.front().min.x, 120.0F);
    const auto vertices = duct::dgui::test::WindowDrawListVertexCount(
        "Pointer Preview###pane-tab-group-drag.preview");
    ASSERT_TRUE(vertices.has_value());
    EXPECT_GT(*vertices, 0U);
}

TEST(DuctPaneTabStrip, TabGhostDrawsInItsOwnWindowOutsideTheSourceBounds) {
    duct::dgui::test::ImGuiContextGuard guard(1280.0F, 720.0F);
    PaneTabStripFixture fixture;
    duct::dgui::Runtime runtime;
    const auto items = MakeItems();
    const duct::editor_widgets::PaneTabStripDesc desc{
        .availableRect = {.min = {.x = 20.0F, .y = 40.0F}, .max = {.x = 400.0F, .y = 200.0F}},
        .tabs = items,
        .drag = duct::editor_widgets::PaneTabDragVisual{.sourceIndex = 0,
                                                        .pointer = {.x = 600.0F, .y = 80.0F}},
        .groupDragHandleId = kGroupDragHandleId,
        .scale = duct::test::MakeLayoutScale(),
    };
    auto drawn = DrawPaneTabStrip(runtime, fixture, desc);
    ASSERT_TRUE(drawn.IsOk()) << drawn.GetError().Message();
    ASSERT_TRUE(drawn.Unwrap().layout.ghostRect.has_value());
    EXPECT_GT(drawn.Unwrap().layout.ghostRect->min.x, desc.availableRect.max.x);
    const auto vertices =
        duct::dgui::test::WindowDrawListVertexCount("Pointer Preview###pane-tab-hierarchy.preview");
    ASSERT_TRUE(vertices.has_value());
    EXPECT_GT(*vertices, 0U);
}
