#include "tests/shared/ui_draw_test_support.h"
#include "tests/unit/dgui/dgui_test_frame.h"

#include "engine/ui/dgui/dgui_color.h"
#include "engine/ui/editor_surfaces/editor_scene_hierarchy_surface.h"
#include "engine/ui/ui_theme/ui_theme.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <unordered_set>
#include <utility>
#include <variant>
#include <vector>

namespace {

constexpr std::array kSceneRows{
    duct::editor::hierarchy::RowModel{
        .key = duct::editor::UiKey{1},
        .label = "Foundry",
        .kind = duct::editor::hierarchy::RowKind::SceneRoot,
        .expandable = true,
        .expanded = false,
    },
    duct::editor::hierarchy::RowModel{
        .key = duct::editor::UiKey{2},
        .label = "Architecture",
        .depth = 1,
        .kind = duct::editor::hierarchy::RowKind::Collection,
        .expandable = true,
        .expanded = true,
    },
    duct::editor::hierarchy::RowModel{
        .key = duct::editor::UiKey{3},
        .label = "Main Hall",
        .depth = 2,
        .kind = duct::editor::hierarchy::RowKind::Object,
    },
    duct::editor::hierarchy::RowModel{
        .key = duct::editor::UiKey{4},
        .label = "Lighting",
        .depth = 1,
        .kind = duct::editor::hierarchy::RowKind::Collection,
        .expandable = true,
        .expanded = true,
    },
};

struct HierarchyFixture : duct::tests::ui_draw::Context {
    duct::editor::hierarchy::Fonts fonts;
    duct::editor::hierarchy::GestureState gesture;
    bool focused = false;
    bool releaseOnPress = false;
    auto Initialize(float userScale = 1.0F) -> duct::Result<void> {
        DUCT_TRY(duct::tests::ui_draw::Context::Initialize({.themeUserScale = userScale}));
        const auto* current = theme.Current();
        fonts = {
            .body = current->fonts[static_cast<std::size_t>(duct::ui_theme::FontRole::Body)],
            .annotation =
                current->fonts[static_cast<std::size_t>(duct::ui_theme::FontRole::Annotation)],
        };
        return duct::Result<void>::Ok();
    }
};

[[nodiscard]] auto DrawHierarchy(duct::dgui::Runtime& runtime, HierarchyFixture& fixture,
                                 duct::dgui::Rect rect = {.min = {.x = 10.0F, .y = 10.0F},
                                                          .max = {.x = 344.0F, .y = 350.0F}},
                                 float uiScale = 1.0F,
                                 const duct::editor::hierarchy::Model* model = nullptr)
    -> duct::Result<duct::editor::hierarchy::DrawResult> {
    duct::dgui::test::ImGuiWindowScope window{"hierarchy", 420.0F, 380.0F};
    auto ui = fixture.ui;
    auto scaleEnvironment = duct::ui_runtime::MakeScaleEnvironment(1.0F, uiScale);
    if (scaleEnvironment.IsErr()) {
        return duct::Result<duct::editor::hierarchy::DrawResult>::Err(
            std::move(scaleEnvironment).TakeError());
    }
    ui.scale = scaleEnvironment.Unwrap();
    auto frameResult = duct::dgui::test::BeginFrame(runtime, ui);
    if (frameResult.IsErr()) {
        return duct::Result<duct::editor::hierarchy::DrawResult>::Err(
            std::move(frameResult).TakeError());
    }
    auto frame = std::move(frameResult).Unwrap();
    auto canvasResult = duct::dgui::Canvas::Create(frame);
    if (canvasResult.IsErr()) {
        return duct::Result<duct::editor::hierarchy::DrawResult>::Err(
            std::move(canvasResult).TakeError());
    }
    auto canvas = std::move(canvasResult).Unwrap();
    auto input = duct::dgui::QueryInputState(frame.Context());
    if (input.IsErr()) {
        return duct::Result<duct::editor::hierarchy::DrawResult>::Err(std::move(input).TakeError());
    }
    auto inputState = input.Unwrap();
    if (fixture.releaseOnPress && inputState.primaryPointerPressed)
        inputState.primaryPointerReleased = true;
    auto result = duct::editor::hierarchy::Draw(
        canvas, frame.Context(),
        {.rect = rect,
         .model = model ? *model : duct::editor::hierarchy::Model{.rows = kSceneRows},
         .fonts = fixture.fonts,
         .style = {.panel = 0xFF181818U,
                   .header = 0xFF202020U,
                   .headerShadow = 0xFF000000U,
                   .border = 0xFF303030U,
                   .raisedHover = 0xFF282828U,
                   .tabSelected = 0xFF202020U,
                   .surfaceSelected = 0xFF3F3833U,
                   .accent = 0xFF0080FFU,
                   .text = 0xFFFFFFFFU,
                   .textSecondary = 0xFFB0B0B0U,
                   .textMuted = 0xFF707070U},
         .input = inputState,
         .focused = fixture.focused,
         .gesture = &fixture.gesture});
    auto ended = frame.End();
    if (result.IsErr()) {
        return result;
    }
    if (ended.IsErr()) {
        return duct::Result<duct::editor::hierarchy::DrawResult>::Err(std::move(ended).TakeError());
    }
    return result;
}

} // namespace

namespace duct::editor::test {

TEST(EditorSceneHierarchyContract, EveryRowKindHasItsOwnIconAtBothRasterScales) {
    HierarchyFixture fixture;
    const auto initialized = fixture.Initialize();
    ASSERT_TRUE(initialized.IsOk()) << initialized.GetError().Message();
    std::unordered_set<ui_theme::EditorIconRole> roles;
    const auto last = static_cast<std::size_t>(hierarchy::RowKind::SelectionSet);
    for (std::size_t i = 0; i <= last; ++i) {
        SCOPED_TRACE(i);
        const auto role = hierarchy::IconForKind(static_cast<hierarchy::RowKind>(i));
        EXPECT_TRUE(roles.insert(role).second);
        const auto normal = fixture.icons.Icon(role, 1.0F);
        const auto dense = fixture.icons.Icon(role, 2.0F);
        ASSERT_TRUE(normal.IsOk()) << normal.GetError().Message();
        ASSERT_TRUE(dense.IsOk()) << dense.GetError().Message();
        EXPECT_NE(normal.Unwrap().texture, dense.Unwrap().texture);
        EXPECT_EQ(dense.Unwrap().pixelWidth, 2U * normal.Unwrap().pixelWidth);
        EXPECT_EQ(dense.Unwrap().pixelHeight, 2U * normal.Unwrap().pixelHeight);
    }
    EXPECT_EQ(roles.size(), last + 1);
}

TEST(EditorSceneHierarchyContract, IdentityTintGroupsTypesAndPreservesRowStates) {
    using Kind = hierarchy::RowKind;
    using Role = ui_theme::EditorIconRole;
    const auto tint = [](std::uint8_t r, std::uint8_t g, std::uint8_t b) {
        return dgui::PackColor(ui_theme::MakeLinearColorFromSrgb8(r, g, b));
    };
    const auto gold = tint(216, 187, 125);
    const auto probe = tint(159, 170, 212);
    struct Sample {
        Kind kind;
        dgui::Color expected;
        bool selected = false;
        bool visible = true;
        std::optional<Role> identityIcon{};
    };
    const std::array samples{
        Sample{Kind::Light, gold},
        Sample{Kind::PointLight, gold, true},
        Sample{Kind::SpotLight, gold},
        Sample{Kind::RectangleLight, dgui::WithAlpha(gold, 122), false, false},
        Sample{Kind::Environment, tint(128, 185, 182)},
        Sample{Kind::ReflectionProbe, probe},
        Sample{Kind::IrradianceVolume, probe},
        Sample{Kind::Camera, tint(199, 164, 190)},
        Sample{Kind::Geometry, 0xFFB0B0B0U},
        Sample{Kind::Object, 0xFFFFFFFFU, true},
        Sample{Kind::Object, tint(217, 134, 131), false, true, Role::EditorPlayerStart},
        Sample{Kind::Object, tint(199, 164, 190), true, true, Role::EditorHudAnchor},
        Sample{Kind::Object, dgui::WithAlpha(tint(128, 185, 182), 122), false, false,
               Role::EditorAmbience},
    };
    std::array<hierarchy::RowModel, samples.size()> rows{};
    for (std::size_t i = 0; i < samples.size(); ++i) {
        rows[i] = {.key = UiKey{i + 1},
                   .label = "Entity",
                   .kind = samples[i].kind,
                   .selected = samples[i].selected,
                   .visible = samples[i].visible,
                   .identityIcon = samples[i].identityIcon};
    }

    dgui::test::ImGuiContextGuard guard(420.0F, 380.0F);
    HierarchyFixture fixture;
    ASSERT_TRUE(fixture.Initialize().IsOk());
    dgui::Runtime runtime;
    const hierarchy::Model model{.rows = rows};
    const auto drawn = DrawHierarchy(runtime, fixture, {{10, 10}, {344, 375}}, 1.0F, &model);
    ASSERT_TRUE(drawn.IsOk()) << drawn.GetError().Message();
    const auto vertices = dgui::test::WindowDrawListVertices("hierarchy");
    ASSERT_TRUE(vertices.has_value());
    for (const auto& sample : samples) {
        const auto role = sample.identityIcon.value_or(hierarchy::IconForKind(sample.kind));
        SCOPED_TRACE(static_cast<int>(role));
        const auto icon = fixture.icons.Icon(role);
        ASSERT_TRUE(icon.IsOk());
        const auto uv = icon.Unwrap().uv;
        const auto vertex = std::ranges::find_if(*vertices, [uv](const ImDrawVert& item) {
            return item.uv.x == uv.u0 && item.uv.y == uv.v0;
        });
        ASSERT_NE(vertex, vertices->end());
        EXPECT_EQ(vertex->col, sample.expected);
    }
}

TEST(EditorSceneHierarchyContract, CollapsedParentHidesItsDescendants) {
    const hierarchy::Model model{.rows = kSceneRows};

    auto projected = hierarchy::ProjectRows(model);

    ASSERT_TRUE(projected.IsOk()) << projected.GetError().Message();
    ASSERT_EQ(projected.Unwrap().size(), 1U);
    EXPECT_EQ(projected.Unwrap()[0], 0U);
}

TEST(EditorSceneHierarchyContract, FilterKeepsAncestorPathWithoutChangingExpansion) {
    const hierarchy::Model model{.rows = kSceneRows, .filter = "MAIN"};

    auto projected = hierarchy::ProjectRows(model);

    ASSERT_TRUE(projected.IsOk()) << projected.GetError().Message();
    const std::vector<std::size_t> expected{0, 1, 2};
    EXPECT_EQ(projected.Unwrap(), expected);
    EXPECT_FALSE(model.rows[0].expanded);

    auto rows = kSceneRows;
    rows[1].filterCollapsed = true;
    const hierarchy::Model folded{.rows = rows, .filter = model.filter};
    auto foldedProjection = hierarchy::ProjectRows(folded);
    ASSERT_TRUE(foldedProjection.IsOk());
    EXPECT_EQ(foldedProjection.Unwrap(), (std::vector<std::size_t>{0, 1}));

    auto cleared = hierarchy::ProjectRows({.rows = rows});
    ASSERT_TRUE(cleared.IsOk());
    EXPECT_EQ(cleared.Unwrap(), (std::vector<std::size_t>{0}));
}

TEST(EditorSceneHierarchyContract, RejectsFlatTabsWithHierarchyState) {
    constexpr std::array invalidRows{
        hierarchy::RowModel{
            .key = UiKey{1},
            .label = "Layer",
            .depth = 1,
            .kind = hierarchy::RowKind::Layer,
        },
    };
    const hierarchy::Model model{
        .activeTab = hierarchy::Tab::Layers,
        .rows = invalidRows,
    };

    EXPECT_TRUE(hierarchy::ValidateModel(model).IsErr());
}

TEST(EditorSceneHierarchyContract, StoresOwningTypedIntents) {
    hierarchy::DrawResult result{
        .intents =
            {
                hierarchy::SelectTabIntent{hierarchy::Tab::Sets},
                hierarchy::SetFilterIntent{.filter = "light"},
                hierarchy::SelectRowIntent{.key = UiKey{3}},
                hierarchy::SetRowExpandedIntent{.key = UiKey{2}, .expanded = false},
                hierarchy::SetRowVisibleIntent{.key = UiKey{3}, .visible = false},
                hierarchy::SetRowLockedIntent{.key = UiKey{3}, .locked = true},
                hierarchy::SetScrollIntent{46.0F},
            },
    };

    ASSERT_EQ(result.intents.size(), 7U);
    EXPECT_TRUE(std::holds_alternative<hierarchy::SelectTabIntent>(result.intents[0]));
    const auto* filter = std::get_if<hierarchy::SetFilterIntent>(&result.intents[1]);
    ASSERT_NE(filter, nullptr);
    EXPECT_EQ(filter->filter, "light");
    const auto* selected = std::get_if<hierarchy::SelectRowIntent>(&result.intents[2]);
    ASSERT_NE(selected, nullptr);
    EXPECT_EQ(selected->key, UiKey{3});
    EXPECT_TRUE(std::holds_alternative<hierarchy::SetRowExpandedIntent>(result.intents[3]));
    EXPECT_TRUE(std::holds_alternative<hierarchy::SetRowVisibleIntent>(result.intents[4]));
    EXPECT_TRUE(std::holds_alternative<hierarchy::SetRowLockedIntent>(result.intents[5]));
    EXPECT_TRUE(std::holds_alternative<hierarchy::SetScrollIntent>(result.intents[6]));
}

TEST(EditorSceneHierarchyContract, SkipsTransientEmptyRowsViewportAtHighScale) {
    dgui::test::ImGuiContextGuard guard(420.0F, 380.0F);
    HierarchyFixture fixture;
    auto fixtureInitialized = fixture.Initialize(1.5F);
    ASSERT_TRUE(fixtureInitialized.IsOk()) << fixtureInitialized.GetError().Message();
    dgui::Runtime runtime;

    auto drawn =
        DrawHierarchy(runtime, fixture,
                      {.min = {.x = 10.0F, .y = 10.0F}, .max = {.x = 344.0F, .y = 70.0F}}, 1.5F);

    ASSERT_TRUE(drawn.IsOk()) << drawn.GetError().Message();
    EXPECT_TRUE(drawn.Unwrap().intents.empty());
}

TEST(EditorSceneHierarchyInteraction, ReturnsSelectionWithoutOwningSessionState) {
    dgui::test::ImGuiContextGuard guard(420.0F, 380.0F);
    HierarchyFixture fixture;
    auto fixtureInitialized = fixture.Initialize();
    ASSERT_TRUE(fixtureInitialized.IsOk()) << fixtureInitialized.GetError().Message();
    dgui::Runtime runtime;

    const std::array rows{hierarchy::RowModel{.key = UiKey{1}, .label = "Entity"}};
    const hierarchy::Model model{.rows = rows};
    const dgui::Rect rect{{10, 10}, {344, 350}};
    ASSERT_TRUE(DrawHierarchy(runtime, fixture, rect, 1.0F, &model).IsOk());
    dgui::test::QueueMousePosition(100.0F, 80.0F);
    dgui::test::QueuePrimaryMouseButton(true);
    auto pressed = DrawHierarchy(runtime, fixture, rect, 1.0F, &model);

    ASSERT_TRUE(pressed.IsOk()) << pressed.GetError().Message();
    ASSERT_EQ(pressed.Unwrap().intents.size(), 1U);
    const auto* selected = std::get_if<hierarchy::SelectRowIntent>(&pressed.Unwrap().intents[0]);
    ASSERT_NE(selected, nullptr);
    EXPECT_EQ(selected->key, UiKey{1});
    dgui::test::QueuePrimaryMouseButton(false);
    const auto released = DrawHierarchy(runtime, fixture, rect, 1.0F, &model);
    ASSERT_TRUE(released.IsOk());
    EXPECT_TRUE(released.Unwrap().intents.empty());
}

TEST(EditorSceneHierarchyInteraction, FourPixelThresholdPreservesMultiSelectionUntilDrop) {
    dgui::test::ImGuiContextGuard guard(420.0F, 380.0F);
    HierarchyFixture fixture;
    ASSERT_TRUE(fixture.Initialize().IsOk());
    dgui::Runtime runtime;
    auto rows = kSceneRows;
    rows[0].expanded = true;
    rows[0].selectable = false;
    rows[1].selected = true;
    rows[2].selected = true;
    const hierarchy::Model model{.rows = rows};
    const dgui::Rect rect{{10, 10}, {344, 350}};
    const auto draw = [&] { return DrawHierarchy(runtime, fixture, rect, 1.0F, &model); };
    ASSERT_TRUE(draw().IsOk());

    dgui::test::QueueMousePosition(100, 103);
    dgui::test::QueuePrimaryMouseButton(true);
    auto pressed = draw();
    ASSERT_TRUE(pressed.IsOk());
    EXPECT_TRUE(pressed.Unwrap().intents.empty());
    dgui::test::QueueMousePosition(103, 103);
    ASSERT_TRUE(draw().IsOk());
    EXPECT_EQ(fixture.gesture.phase, hierarchy::GestureState::Phase::Press);
    dgui::test::QueueMousePosition(104, 103);
    ASSERT_TRUE(draw().IsOk());
    EXPECT_EQ(fixture.gesture.phase, hierarchy::GestureState::Phase::Drag);
    ASSERT_EQ(fixture.gesture.sources.size(), 1U);
    EXPECT_EQ(fixture.gesture.sources[0].key, UiKey{2});

    dgui::test::QueueMousePosition(100, 149);
    ASSERT_TRUE(draw().IsOk());
    dgui::test::QueuePrimaryMouseButton(false);
    auto released = draw();
    ASSERT_TRUE(released.IsOk());
    const auto& intents = released.Unwrap().intents;
    const auto move = std::ranges::find_if(intents, [](const auto& intent) {
        return std::holds_alternative<hierarchy::MoveRowsIntent>(intent);
    });
    ASSERT_NE(move, intents.end());
    const auto& drop = std::get<hierarchy::MoveRowsIntent>(*move);
    EXPECT_EQ(drop.parent, UiKey{4});
    EXPECT_EQ(drop.sources, (std::vector{UiKey{2}}));
    EXPECT_EQ(drop.index, 0U);
}

struct HierarchyDropCase {
    float destinationY;
    float sourceY;
    bool lockedTarget;
    UiKey parent;
    std::size_t slot;
    bool lockedSource = false;
};
class HierarchyDropZones : public ::testing::TestWithParam<HierarchyDropCase> {};

TEST_P(HierarchyDropZones, ReleaseResolvesTheAuthoredInsertionSlot) {
    const auto sample = GetParam();
    dgui::test::ImGuiContextGuard guard(420.0F, 380.0F);
    HierarchyFixture fixture;
    ASSERT_TRUE(fixture.Initialize().IsOk());
    dgui::Runtime runtime;
    std::vector rows(kSceneRows.begin(), kSceneRows.end());
    rows.push_back({.key = UiKey{5}, .label = "Lantern", .depth = 2});
    rows[0].expanded = true;
    rows[0].selectable = false;
    rows[1].locked = sample.lockedTarget;
    rows[3].locked = sample.lockedSource;
    const hierarchy::Model model{.rows = rows};
    const dgui::Rect rect{{10, 10}, {344, 350}};
    const auto draw = [&] { return DrawHierarchy(runtime, fixture, rect, 1.0F, &model); };
    ASSERT_TRUE(draw().IsOk());
    dgui::test::QueueMousePosition(100, sample.sourceY);
    dgui::test::QueuePrimaryMouseButton(true);
    ASSERT_TRUE(draw().IsOk());
    dgui::test::QueueMousePosition(105, sample.destinationY);
    ASSERT_TRUE(draw().IsOk());
    ASSERT_EQ(fixture.gesture.phase, hierarchy::GestureState::Phase::Drag);
    if (!sample.parent.IsValid()) {
        const auto colors = dgui::test::WindowDrawListColors("hierarchy");
        EXPECT_EQ(std::ranges::find(colors, dgui::WithAlpha(0xFF0080FFU, 30)), colors.end());
    }
    dgui::test::QueuePrimaryMouseButton(false);
    const auto released = draw();
    ASSERT_TRUE(released.IsOk());
    const auto& intents = released.Unwrap().intents;
    const auto move = std::ranges::find_if(intents, [](const auto& intent) {
        return std::holds_alternative<hierarchy::MoveRowsIntent>(intent);
    });
    const auto pulse = std::ranges::find_if(intents, [](const auto& intent) {
        return std::holds_alternative<hierarchy::PulseLockSourceIntent>(intent);
    });
    if (sample.lockedTarget || sample.lockedSource) {
        ASSERT_NE(pulse, intents.end());
        EXPECT_EQ(std::get<hierarchy::PulseLockSourceIntent>(*pulse).key,
                  sample.lockedTarget ? UiKey{2} : UiKey{4});
    } else {
        EXPECT_EQ(pulse, intents.end());
    }
    if (!sample.parent.IsValid()) {
        EXPECT_EQ(move, intents.end());
        return;
    }
    ASSERT_NE(move, intents.end());
    const auto& drop = std::get<hierarchy::MoveRowsIntent>(*move);
    EXPECT_EQ(drop.parent, sample.parent);
    EXPECT_EQ(drop.index, sample.slot);
}

INSTANTIATE_TEST_SUITE_P(SceneSlots, HierarchyDropZones,
                         ::testing::Values(HierarchyDropCase{94, 149, false, UiKey{1}, 0},
                                           HierarchyDropCase{103, 149, false, UiKey{2}, 1},
                                           HierarchyDropCase{113, 149, false, UiKey{}, 0},
                                           HierarchyDropCase{137, 149, false, UiKey{2}, 1},
                                           HierarchyDropCase{194, 127, false, UiKey{1}, 2},
                                           HierarchyDropCase{157, 103, false, UiKey{1}, 1},
                                           HierarchyDropCase{103, 149, true, UiKey{}, 0},
                                           HierarchyDropCase{103, 149, false, UiKey{}, 0, true},
                                           HierarchyDropCase{149, 149, false, UiKey{}, 0}));

template <typename Intent> auto FindIntent(const hierarchy::DrawResult& result) -> const Intent* {
    for (const auto& intent : result.intents) {
        if (const auto* found = std::get_if<Intent>(&intent))
            return found;
    }
    return nullptr;
}

TEST(EditorSceneHierarchyInteraction, SceneRootHasNoVisibilityOrLockControls) {
    dgui::test::ImGuiContextGuard guard(420.0F, 380.0F);
    HierarchyFixture fixture;
    ASSERT_TRUE(fixture.Initialize().IsOk());
    dgui::Runtime runtime;
    ASSERT_TRUE(DrawHierarchy(runtime, fixture).IsOk());
    const auto vertices = dgui::test::WindowDrawListVertices("hierarchy");
    ASSERT_TRUE(vertices);
    for (auto role :
         {ui_theme::EditorIconRole::EditorVisibility, ui_theme::EditorIconRole::EditorUnlock}) {
        const auto icon = fixture.icons.Icon(role);
        ASSERT_TRUE(icon.IsOk());
        const auto uv = icon.Unwrap().uv;
        EXPECT_FALSE(std::ranges::any_of(*vertices, [&](const auto& vertex) {
            return vertex.pos.y >= 69.0F && vertex.pos.y < 92.0F && vertex.uv.x == uv.u0 &&
                   vertex.uv.y == uv.v0;
        }));
    }
    dgui::test::QueueMousePosition(309, 80);
    dgui::test::QueuePrimaryMouseButton(true);
    const auto pressed = DrawHierarchy(runtime, fixture);
    ASSERT_TRUE(pressed.IsOk());
    EXPECT_TRUE(pressed.Unwrap().intents.empty());
    EXPECT_EQ(fixture.gesture.phase, hierarchy::GestureState::Phase::Idle);
}

TEST(EditorSceneHierarchyInteraction,
     SameFrameClickOnSelectedRowCollapsesSelectionAndKeepsDoubleClick) {
    dgui::test::ImGuiContextGuard guard(420.0F, 380.0F);
    HierarchyFixture fixture;
    ASSERT_TRUE(fixture.Initialize().IsOk());
    fixture.releaseOnPress = true;
    dgui::Runtime runtime;
    auto rows = kSceneRows;
    rows[0].expanded = true;
    rows[1].selected = true;
    rows[3].selected = true;
    const hierarchy::Model model{.rows = rows};
    const dgui::Rect rect{{10, 10}, {344, 350}};
    const auto draw = [&] { return DrawHierarchy(runtime, fixture, rect, 1.0F, &model); };
    ASSERT_TRUE(draw().IsOk());
    dgui::test::QueueMousePosition(100, 103);
    dgui::test::QueuePrimaryMouseButton(true);
    const auto first = draw();
    ASSERT_TRUE(first.IsOk());
    ASSERT_NE(FindIntent<hierarchy::SelectRowIntent>(first.Unwrap()), nullptr);
    EXPECT_EQ(fixture.gesture.phase, hierarchy::GestureState::Phase::Idle);
    dgui::test::QueuePrimaryMouseButton(false);
    ASSERT_TRUE(draw().IsOk());
    dgui::test::QueuePrimaryMouseButton(true);
    const auto second = draw();
    ASSERT_TRUE(second.IsOk());
    EXPECT_EQ(FindIntent<hierarchy::SetRowExpandedIntent>(second.Unwrap()), nullptr);
    const auto* frame = FindIntent<hierarchy::FrameRowIntent>(second.Unwrap());
    ASSERT_NE(frame, nullptr);
    EXPECT_EQ(frame->key, UiKey{2});
}

class HierarchySearchHighlight : public ::testing::TestWithParam<float> {};

TEST_P(HierarchySearchHighlight, DrawsOnlyTheMatchingLabelSegmentInNeutralHighlight) {
    const float scale = GetParam();
    dgui::test::ImGuiContextGuard guard(420.0F, 380.0F);
    HierarchyFixture fixture;
    ASSERT_TRUE(fixture.Initialize(scale).IsOk());
    dgui::Runtime runtime;
    const hierarchy::Model model{.rows = kSceneRows, .filter = "hALL"};
    const auto result = DrawHierarchy(runtime, fixture, {{10, 10}, {410, 370}}, scale, &model);
    ASSERT_TRUE(result.IsOk()) << result.GetError().Message();
    const auto vertices = dgui::test::WindowDrawListVertices("hierarchy");
    ASSERT_TRUE(vertices);
    const float rowTop = 10 + scale * (59 + 2 * 23);
    const auto inMatchRow = [&](const auto& v) {
        return v.pos.y >= rowTop && v.pos.y < rowTop + 23 * scale;
    };
    for (const auto color : {0xFFB0B0B0U, 0xFFFFFFFFU, dgui::WithAlpha(0xFFFFFFFFU, 34)}) {
        EXPECT_TRUE(std::ranges::any_of(
            *vertices, [&](const auto& v) { return v.col == color && inMatchRow(v); }));
    }
    EXPECT_EQ(std::ranges::count_if(*vertices,
                                    [&](const auto& v) {
                                        return v.col == dgui::WithAlpha(0xFFFFFFFFU, 34) &&
                                               !inMatchRow(v);
                                    }),
              0);
}

INSTANTIATE_TEST_SUITE_P(UiScale, HierarchySearchHighlight, ::testing::Values(1.0F, 1.25F, 1.5F));

TEST(EditorSceneHierarchyInteraction, DisclosureTogglesOnlyOnReleaseOnEveryTab) {
    for (const auto tab : {hierarchy::Tab::Scene, hierarchy::Tab::Layers, hierarchy::Tab::Sets}) {
        SCOPED_TRACE(static_cast<int>(tab));
        dgui::test::ImGuiContextGuard guard(420.0F, 380.0F);
        HierarchyFixture fixture;
        ASSERT_TRUE(fixture.Initialize().IsOk());
        dgui::Runtime runtime;
        const bool group = tab != hierarchy::Tab::Scene;
        const auto kind = tab == hierarchy::Tab::Layers ? hierarchy::RowKind::Layer
                          : group                       ? hierarchy::RowKind::SelectionSet
                                                        : hierarchy::RowKind::SceneRoot;
        const std::array rows{
            hierarchy::RowModel{.key = UiKey{1},
                                .label = "Parent",
                                .kind = kind,
                                .expandable = true,
                                .selectable = false,
                                .group = group
                                             ? std::optional{hierarchy::GroupRow{.memberCount = 1}}
                                             : std::nullopt},
            hierarchy::RowModel{.key = UiKey{2},
                                .label = "Child",
                                .depth = 1,
                                .groupKey = group ? UiKey{1} : UiKey{}},
        };
        const hierarchy::Model model{.activeTab = tab, .rows = rows};
        const auto draw = [&] {
            return DrawHierarchy(runtime, fixture, {{10, 10}, {344, 350}}, 1, &model);
        };
        ASSERT_TRUE(draw().IsOk());
        dgui::test::QueueMousePosition(24, 79);
        ASSERT_TRUE(draw().IsOk());
        dgui::test::QueuePrimaryMouseButton(true);
        const auto press = draw();
        ASSERT_TRUE(press.IsOk());
        EXPECT_TRUE(press.Unwrap().intents.empty());
        dgui::test::QueuePrimaryMouseButton(false);
        const auto release = draw();
        ASSERT_TRUE(release.IsOk());
        const auto& intents = release.Unwrap().intents;
        const auto found = std::ranges::find_if(intents, [](const auto& intent) {
            return std::holds_alternative<hierarchy::SetRowExpandedIntent>(intent);
        });
        ASSERT_NE(found, intents.end());
        EXPECT_EQ(std::get<hierarchy::SetRowExpandedIntent>(*found).key, UiKey{1});
        EXPECT_TRUE(std::get<hierarchy::SetRowExpandedIntent>(*found).expanded);
        EXPECT_EQ(intents.size(), group ? 2U : 1U);
        EXPECT_FALSE(std::ranges::any_of(intents, [](const auto& intent) {
            return std::holds_alternative<hierarchy::SelectRowIntent>(intent);
        }));
    }
}

TEST(EditorSceneHierarchyInteraction, GroupsFilterByHeaderOrMatchingMember) {
    const std::array rows{
        hierarchy::RowModel{.key = UiKey{1},
                            .label = "Lights",
                            .kind = hierarchy::RowKind::Layer,
                            .expandable = true,
                            .group = hierarchy::GroupRow{.memberCount = 2}},
        hierarchy::RowModel{
            .key = UiKey{2}, .label = "West Sconce", .depth = 1, .groupKey = UiKey{1}},
        hierarchy::RowModel{.key = UiKey{3}, .label = "Sun", .depth = 1, .groupKey = UiKey{1}},
        hierarchy::RowModel{.key = UiKey{4},
                            .label = "Empty",
                            .kind = hierarchy::RowKind::Layer,
                            .group = hierarchy::GroupRow{}},
    };
    hierarchy::Model model{.activeTab = hierarchy::Tab::Layers, .rows = rows};
    EXPECT_EQ(hierarchy::ProjectRows(model).Unwrap(), (std::vector<std::size_t>{0, 3}));
    model.filter = "light";
    EXPECT_EQ(hierarchy::ProjectRows(model).Unwrap(), (std::vector<std::size_t>{0, 1, 2}));
    model.filter = "sCONCE";
    EXPECT_EQ(hierarchy::ProjectRows(model).Unwrap(), (std::vector<std::size_t>{0, 1}));
    model.filter = "not found";
    EXPECT_TRUE(hierarchy::ProjectRows(model).Unwrap().empty());
}

TEST(EditorSceneHierarchyInteraction, GroupTitlesDragWholeBranchesWithoutMovingMembers) {
    for (const auto tab : {hierarchy::Tab::Layers, hierarchy::Tab::Sets}) {
        SCOPED_TRACE(static_cast<int>(tab));
        dgui::test::ImGuiContextGuard guard(420.0F, 380.0F);
        HierarchyFixture fixture;
        ASSERT_TRUE(fixture.Initialize().IsOk());
        dgui::Runtime runtime;
        const bool layers = tab == hierarchy::Tab::Layers;
        const auto kind = layers ? hierarchy::RowKind::Layer : hierarchy::RowKind::SelectionSet;
        const std::array rows{
            hierarchy::RowModel{.key = UiKey{1},
                                .label = "First",
                                .kind = kind,
                                .group = hierarchy::GroupRow{.editable = !layers}},
            hierarchy::RowModel{.key = UiKey{2},
                                .label = "Front",
                                .kind = kind,
                                .expandable = true,
                                .expanded = true,
                                .group = hierarchy::GroupRow{.memberCount = 1, .editable = true}},
            hierarchy::RowModel{.key = UiKey{3},
                                .label = "Selected member",
                                .depth = 1,
                                .selected = true,
                                .groupKey = UiKey{2}},
            hierarchy::RowModel{.key = UiKey{4},
                                .label = "Back",
                                .kind = kind,
                                .group = hierarchy::GroupRow{.editable = true}},
        };
        const hierarchy::Model model{.activeTab = tab, .rows = rows};
        const auto draw = [&] {
            return DrawHierarchy(runtime, fixture, {{10, 10}, {344, 350}}, 1, &model);
        };
        const auto drag = [&](float from, float to) {
            dgui::test::QueueMousePosition(110, from);
            EXPECT_TRUE(draw().IsOk());
            dgui::test::QueuePrimaryMouseButton(true);
            EXPECT_TRUE(draw().IsOk());
            dgui::test::QueueMousePosition(110, to);
            EXPECT_TRUE(draw().IsOk());
            dgui::test::QueuePrimaryMouseButton(false);
            return draw();
        };
        ASSERT_TRUE(draw().IsOk());
        const auto movedUp = drag(148, 97);
        ASSERT_TRUE(movedUp.IsOk());
        const auto* before = FindIntent<hierarchy::ReorderGroupIntent>(movedUp.Unwrap());
        ASSERT_NE(before, nullptr);
        EXPECT_EQ(before->key, UiKey{4});
        EXPECT_EQ(before->index, 1U);
        EXPECT_EQ(FindIntent<hierarchy::DropGroupMembersIntent>(movedUp.Unwrap()), nullptr);

        const auto movedDown = drag(103, 156);
        ASSERT_TRUE(movedDown.IsOk());
        const auto* after = FindIntent<hierarchy::ReorderGroupIntent>(movedDown.Unwrap());
        ASSERT_NE(after, nullptr);
        EXPECT_EQ(after->key, UiKey{2});
        EXPECT_EQ(after->index, 2U);

        const auto tail = drag(103, 235);
        ASSERT_TRUE(tail.IsOk());
        const auto* last = FindIntent<hierarchy::ReorderGroupIntent>(tail.Unwrap());
        ASSERT_NE(last, nullptr);
        EXPECT_EQ(last->key, UiKey{2});
        EXPECT_EQ(last->index, 2U);

        if (layers) {
            const auto fixed = drag(103, 73);
            ASSERT_TRUE(fixed.IsOk());
            EXPECT_EQ(FindIntent<hierarchy::ReorderGroupIntent>(fixed.Unwrap()), nullptr);
            const auto defaultSource = drag(79, 156);
            ASSERT_TRUE(defaultSource.IsOk());
            EXPECT_EQ(FindIntent<hierarchy::ReorderGroupIntent>(defaultSource.Unwrap()), nullptr);
        }
    }
}

TEST(EditorSceneHierarchyInteraction, GroupControlsKeepSelectionAndDropOntoTheTargetHeader) {
    dgui::test::ImGuiContextGuard guard(420.0F, 380.0F);
    HierarchyFixture fixture;
    ASSERT_TRUE(fixture.Initialize().IsOk());
    dgui::Runtime runtime;
    const std::array rows{
        hierarchy::RowModel{.key = UiKey{1},
                            .label = "Lights",
                            .kind = hierarchy::RowKind::Layer,
                            .expandable = true,
                            .expanded = true,
                            .selectable = false,
                            .group = hierarchy::GroupRow{.memberCount = 1,
                                                         .editable = true,
                                                         .canAdd = true,
                                                         .canRemove = true},
                            .focused = true},
        hierarchy::RowModel{.key = UiKey{2},
                            .label = "West Sconce",
                            .depth = 1,
                            .selected = true,
                            .entity = core::SceneEntityId{1, 2},
                            .groupKey = UiKey{1},
                            .removable = true},
        hierarchy::RowModel{.key = UiKey{3},
                            .label = "Other",
                            .kind = hierarchy::RowKind::Layer,
                            .expandable = true,
                            .expanded = true,
                            .selectable = false,
                            .group = hierarchy::GroupRow{.memberCount = 1, .editable = true}},
        hierarchy::RowModel{.key = UiKey{4},
                            .label = "Sun",
                            .depth = 1,
                            .entity = core::SceneEntityId{3, 4},
                            .groupKey = UiKey{3}},
    };
    constexpr std::array<dgui::Color, 6> palette{0xFFB3937EU, 0xFF7FC2A7U, 0xFFD99C7AU,
                                                 0xFF6B7BC2U, 0xFFC1A2E1U, 0xFFD7CBC3U};
    const hierarchy::Model model{.activeTab = hierarchy::Tab::Layers,
                                 .rows = rows,
                                 .selection = {.name = "West Sconce", .count = 1},
                                 .layerPalette = palette};
    const auto draw = [&] {
        return DrawHierarchy(runtime, fixture, {{10, 10}, {344, 350}}, 1, &model);
    };
    const auto click = [&](float x, float y) {
        dgui::test::QueueMousePosition(x, y);
        dgui::test::QueuePrimaryMouseButton(true);
        EXPECT_TRUE(draw().IsOk());
        dgui::test::QueuePrimaryMouseButton(false);
        return draw();
    };
    ASSERT_TRUE(draw().IsOk());
    const auto vertices = dgui::test::WindowDrawListVertices("hierarchy");
    ASSERT_TRUE(vertices);
    const auto accent = dgui::PackColor(
        fixture.theme.Current()->colors[static_cast<std::size_t>(ui_theme::ColorRole::Accent)]);
    const auto hasAccentVertex = [&](float x, float y) {
        return std::ranges::any_of(*vertices, [&](const auto& vertex) {
            return vertex.col == accent && vertex.pos.x == x && vertex.pos.y == y;
        });
    };
    EXPECT_TRUE(hasAccentVertex(74, 35)); // Layers tab underline.
    EXPECT_TRUE(hasAccentVertex(10, 69)); // Focused group row indicator.

    const auto title = click(110, 80);
    ASSERT_TRUE(title.IsOk());
    EXPECT_EQ(FindIntent<hierarchy::SetRowExpandedIntent>(title.Unwrap()), nullptr);
    EXPECT_EQ(FindIntent<hierarchy::SelectRowIntent>(title.Unwrap()), nullptr);
    dgui::test::QueuePrimaryMouseButton(true);
    const auto secondClick = draw();
    ASSERT_TRUE(secondClick.IsOk());
    EXPECT_EQ(FindIntent<hierarchy::SetRowExpandedIntent>(secondClick.Unwrap()), nullptr);
    dgui::test::QueuePrimaryMouseButton(false);
    const auto releasedTitle = draw();
    ASSERT_TRUE(releasedTitle.IsOk());
    const auto* selectedMembers = FindIntent<hierarchy::GroupActionIntent>(releasedTitle.Unwrap());
    ASSERT_NE(selectedMembers, nullptr);
    EXPECT_EQ(selectedMembers->action, hierarchy::GroupAction::SelectMembers);

    for (const auto [x, action] : {std::pair{252.0F, hierarchy::GroupAction::AddSelected},
                                   std::pair{272.0F, hierarchy::GroupAction::RemoveSelected},
                                   std::pair{328.0F, hierarchy::GroupAction::RemoveMember}}) {
        const auto result =
            click(x, action == hierarchy::GroupAction::RemoveMember ? 103.0F : 80.0F);
        ASSERT_TRUE(result.IsOk());
        const auto* picked = FindIntent<hierarchy::GroupActionIntent>(result.Unwrap());
        ASSERT_NE(picked, nullptr) << x;
        EXPECT_EQ(picked->action, action);
    }

    dgui::test::QueueMousePosition(105, 103);
    dgui::test::QueuePrimaryMouseButton(true);
    ASSERT_TRUE(draw().IsOk());
    dgui::test::QueueMousePosition(106, 147);
    ASSERT_TRUE(draw().IsOk());
    dgui::test::QueuePrimaryMouseButton(false);
    const auto dropped = draw();
    ASSERT_TRUE(dropped.IsOk());
    const auto* move = FindIntent<hierarchy::DropGroupMembersIntent>(dropped.Unwrap());
    ASSERT_NE(move, nullptr);
    EXPECT_EQ(move->group, UiKey{3});
    EXPECT_EQ(move->sources, (std::vector{UiKey{2}}));

    auto cleared = click(327, 338);
    ASSERT_TRUE(cleared.IsOk());
    EXPECT_NE(FindIntent<hierarchy::DeselectAllIntent>(cleared.Unwrap()), nullptr);

    ASSERT_TRUE(click(42, 80).IsOk());
    ASSERT_TRUE(draw().IsOk());
    const auto recolored = click(92, 110);
    ASSERT_TRUE(recolored.IsOk());
    const auto* color = FindIntent<hierarchy::SetLayerColorIntent>(recolored.Unwrap());
    ASSERT_NE(color, nullptr);
    EXPECT_EQ(color->key, UiKey{1});
    EXPECT_EQ(color->paletteIndex, 2U);
}

TEST(EditorSceneHierarchyInteraction, MemberPressPreservesGroupActionOpacity) {
    for (const auto tab : {hierarchy::Tab::Layers, hierarchy::Tab::Sets}) {
        SCOPED_TRACE(static_cast<int>(tab));
        dgui::test::ImGuiContextGuard guard(420.0F, 380.0F);
        HierarchyFixture fixture;
        ASSERT_TRUE(fixture.Initialize().IsOk());
        dgui::Runtime runtime;
        const std::array rows{
            hierarchy::RowModel{
                .key = UiKey{1},
                .label = "Group",
                .kind = tab == hierarchy::Tab::Layers ? hierarchy::RowKind::Layer
                                                      : hierarchy::RowKind::SelectionSet,
                .expandable = true,
                .expanded = true,
                .selectable = false,
                .group = hierarchy::GroupRow{.memberCount = 1, .canAdd = true, .canRemove = true}},
            hierarchy::RowModel{.key = UiKey{2},
                                .label = "Member",
                                .depth = 1,
                                .selected = true,
                                .entity = core::SceneEntityId{1, 2},
                                .groupKey = UiKey{1}},
        };
        const hierarchy::Model model{.activeTab = tab, .rows = rows};
        const auto draw = [&] {
            return DrawHierarchy(runtime, fixture, {{10, 10}, {344, 350}}, 1, &model);
        };
        const auto expectActionsVisible = [&] {
            const auto vertices = dgui::test::WindowDrawListVertices("hierarchy");
            ASSERT_TRUE(vertices);
            for (const float x : {246.0F, 265.0F, 284.0F, 303.0F, 322.0F}) {
                const auto icon = [&](const auto& v) {
                    return v.pos.x >= x && v.pos.x <= x + 13 && v.pos.y >= 74 && v.pos.y <= 87 &&
                           v.col == dgui::WithAlpha(0xFFFFFFFFU, 166);
                };
                EXPECT_TRUE(std::ranges::any_of(*vertices, icon)) << x;
            }
        };
        ASSERT_TRUE(draw().IsOk());
        expectActionsVisible();
        dgui::test::QueueMousePosition(110, 104);
        dgui::test::QueuePrimaryMouseButton(true);
        ASSERT_TRUE(draw().IsOk());
        ASSERT_EQ(fixture.gesture.phase, hierarchy::GestureState::Phase::Press);
        ASSERT_TRUE(draw().IsOk());
        expectActionsVisible();
    }
}

TEST(EditorSceneHierarchyInteraction, SearchClearsFromItsInlineButtonAndFocusedEscape) {
    dgui::test::ImGuiContextGuard guard(420.0F, 380.0F);
    HierarchyFixture fixture;
    ASSERT_TRUE(fixture.Initialize().IsOk());
    fixture.focused = true;
    dgui::Runtime runtime;
    const hierarchy::Model model{.rows = kSceneRows, .filter = "Hall"};
    const auto draw = [&] {
        return DrawHierarchy(runtime, fixture, {{10, 10}, {344, 350}}, 1.0F, &model);
    };
    ASSERT_TRUE(draw().IsOk());
    dgui::test::QueueMousePosition(300, 52);
    dgui::test::QueuePrimaryMouseButton(true);
    ASSERT_TRUE(draw().IsOk());
    dgui::test::QueuePrimaryMouseButton(false);
    const auto cleared = draw();
    ASSERT_TRUE(cleared.IsOk());
    const auto* clicked = FindIntent<hierarchy::SetFilterIntent>(cleared.Unwrap());
    ASSERT_NE(clicked, nullptr);
    EXPECT_TRUE(clicked->filter.empty());

    dgui::test::QueueMousePosition(115, 52);
    dgui::test::QueuePrimaryMouseButton(true);
    ASSERT_TRUE(draw().IsOk());
    dgui::test::QueuePrimaryMouseButton(false);
    ASSERT_TRUE(draw().IsOk());
    dgui::test::QueueKey(ImGuiKey_Escape, true);
    const auto escaped = draw();
    ASSERT_TRUE(escaped.IsOk());
    const auto* cancelled = FindIntent<hierarchy::SetFilterIntent>(escaped.Unwrap());
    ASSERT_NE(cancelled, nullptr);
    EXPECT_TRUE(cancelled->filter.empty());
}

TEST(EditorSceneHierarchyInteraction, CtrlFFocusesSearchOnlyInTheFocusedPane) {
    dgui::test::ImGuiContextGuard guard(420.0F, 380.0F);
    HierarchyFixture fixture;
    ASSERT_TRUE(fixture.Initialize().IsOk());
    dgui::Runtime runtime;
    ASSERT_TRUE(DrawHierarchy(runtime, fixture).IsOk());
    dgui::test::QueueKey(ImGuiMod_Ctrl, true);
    dgui::test::QueueKey(ImGuiKey_F, true);
    ASSERT_TRUE(DrawHierarchy(runtime, fixture).IsOk());
    ASSERT_TRUE(DrawHierarchy(runtime, fixture).IsOk());
    EXPECT_EQ(GImGui->ActiveId, 0U);
    dgui::test::QueueKey(ImGuiKey_F, false);
    ASSERT_TRUE(DrawHierarchy(runtime, fixture).IsOk());
    fixture.focused = true;
    dgui::test::QueueKey(ImGuiKey_F, true);
    ASSERT_TRUE(DrawHierarchy(runtime, fixture).IsOk());
    dgui::test::QueueKey(ImGuiKey_F, false);
    dgui::test::QueueKey(ImGuiMod_Ctrl, false);
    ASSERT_TRUE(DrawHierarchy(runtime, fixture).IsOk());
    ASSERT_NE(GImGui->ActiveId, 0U);
    EXPECT_EQ(GImGui->InputTextState.ID, GImGui->ActiveId);
    dgui::test::QueueKey(ImGuiKey_DownArrow, true);
    const auto withText = DrawHierarchy(runtime, fixture);
    ASSERT_TRUE(withText.IsOk());
    EXPECT_EQ(FindIntent<hierarchy::SelectRowIntent>(withText.Unwrap()), nullptr);
}

TEST(EditorSceneHierarchyInteraction, ArrowNavigationUsesPrimaryVisibleRowsAndScrollsImmediately) {
    dgui::test::ImGuiContextGuard guard(420.0F, 380.0F);
    HierarchyFixture fixture;
    ASSERT_TRUE(fixture.Initialize().IsOk());
    fixture.focused = true;
    dgui::Runtime runtime;
    auto rows = kSceneRows;
    rows[0].expanded = true;
    const hierarchy::Model model{.rows = rows};
    const dgui::Rect rect{{10, 10}, {344, 126}};
    const auto draw = [&] { return DrawHierarchy(runtime, fixture, rect, 1.0F, &model); };
    ASSERT_TRUE(draw().IsOk());
    const auto press = [&](ImGuiKey key) {
        dgui::test::QueueKey(key, true);
        auto result = draw();
        dgui::test::QueueKey(key, false);
        EXPECT_TRUE(draw().IsOk());
        return result;
    };
    const auto expectSelection = [&](ImGuiKey key, UiKey expected) {
        const auto result = press(key);
        ASSERT_TRUE(result.IsOk());
        const auto* selected = FindIntent<hierarchy::SelectRowIntent>(result.Unwrap());
        ASSERT_NE(selected, nullptr);
        EXPECT_EQ(selected->key, expected);
        if (expected == UiKey{3} || expected == UiKey{4}) {
            const auto* scroll = FindIntent<hierarchy::SetScrollIntent>(result.Unwrap());
            ASSERT_NE(scroll, nullptr);
            EXPECT_FLOAT_EQ(scroll->offset, expected == UiKey{3} ? 12.0F : 35.0F);
        }
    };
    expectSelection(ImGuiKey_DownArrow, UiKey{2});
    expectSelection(ImGuiKey_UpArrow, UiKey{4});
    rows[1].primary = true;
    expectSelection(ImGuiKey_RightArrow, UiKey{3});
    expectSelection(ImGuiKey_DownArrow, UiKey{3});
    dgui::test::QueueKey(ImGuiMod_Alt, true);
    const auto collapsed = press(ImGuiKey_LeftArrow);
    ASSERT_TRUE(collapsed.IsOk());
    const auto* collapse = FindIntent<hierarchy::SetRowExpandedIntent>(collapsed.Unwrap());
    ASSERT_NE(collapse, nullptr);
    EXPECT_FALSE(collapse->expanded);
    EXPECT_TRUE(collapse->recursive);
    rows[1].expanded = false;
    const auto reopened = press(ImGuiKey_RightArrow);
    ASSERT_TRUE(reopened.IsOk());
    const auto* expand = FindIntent<hierarchy::SetRowExpandedIntent>(reopened.Unwrap());
    ASSERT_NE(expand, nullptr);
    EXPECT_TRUE(expand->expanded);
    EXPECT_TRUE(expand->recursive);
    dgui::test::QueueKey(ImGuiMod_Alt, false);
    rows[1].expanded = true;
    rows[1].primary = false;
    rows[2].primary = true;
    expectSelection(ImGuiKey_LeftArrow, UiKey{2});
    expectSelection(ImGuiKey_UpArrow, UiKey{2});
    fixture.focused = false;
    const auto inactive = press(ImGuiKey_DownArrow);
    ASSERT_TRUE(inactive.IsOk());
    EXPECT_TRUE(inactive.Unwrap().intents.empty());
}

TEST(EditorSceneHierarchyInteraction, EscapeRestoresTheBranchOpenedByDragDwell) {
    dgui::test::ImGuiContextGuard guard(420.0F, 380.0F);
    HierarchyFixture fixture;
    ASSERT_TRUE(fixture.Initialize().IsOk());
    dgui::Runtime runtime;
    auto rows = kSceneRows;
    rows[0].expanded = true;
    rows[0].selectable = false;
    rows[1].expanded = false;
    const hierarchy::Model model{.rows = rows};
    const dgui::Rect rect{{10, 10}, {344, 350}};
    const auto draw = [&] { return DrawHierarchy(runtime, fixture, rect, 1.0F, &model); };
    ASSERT_TRUE(draw().IsOk());
    dgui::test::QueueMousePosition(100, 125);
    dgui::test::QueuePrimaryMouseButton(true);
    ASSERT_TRUE(draw().IsOk());
    dgui::test::QueueMousePosition(105, 103);
    for (int i = 0; i < 24; ++i)
        ASSERT_TRUE(draw().IsOk());
    EXPECT_TRUE(fixture.gesture.autoExpanded.empty());
    for (int i = 0; i < 4 && fixture.gesture.autoExpanded.empty(); ++i)
        ASSERT_TRUE(draw().IsOk());
    ASSERT_EQ(fixture.gesture.autoExpanded.size(), 1U);
    rows[1].expanded = true;
    dgui::test::QueueKey(ImGuiKey_Escape, true);
    const auto cancelled = draw();
    ASSERT_TRUE(cancelled.IsOk());
    EXPECT_EQ(fixture.gesture.phase, hierarchy::GestureState::Phase::Idle);
    const auto& intents = cancelled.Unwrap().intents;
    const auto found = std::ranges::find_if(intents, [](const auto& intent) {
        const auto* expand = std::get_if<hierarchy::SetRowExpandedIntent>(&intent);
        return expand && !expand->expanded;
    });
    ASSERT_NE(found, intents.end());
    EXPECT_EQ(std::get<hierarchy::SetRowExpandedIntent>(*found).key, UiKey{2});
}

TEST(EditorSceneHierarchyInteraction, LockBrushSkipsRowsWithOnlyInheritedLock) {
    dgui::test::ImGuiContextGuard guard(420.0F, 380.0F);
    HierarchyFixture fixture;
    ASSERT_TRUE(fixture.Initialize().IsOk());
    dgui::Runtime runtime;
    auto rows = kSceneRows;
    rows[0].expanded = true;
    rows[0].selectable = false;
    rows[2].locked = true;
    rows[2].inheritedLocked = true;
    const hierarchy::Model model{.rows = rows};
    const dgui::Rect rect{{10, 10}, {344, 350}};
    const auto draw = [&] { return DrawHierarchy(runtime, fixture, rect, 1.0F, &model); };
    ASSERT_TRUE(draw().IsOk());
    dgui::test::QueueMousePosition(328, 149);
    dgui::test::QueuePrimaryMouseButton(true);
    const auto pressed = draw();
    ASSERT_TRUE(pressed.IsOk());
    ASSERT_EQ(fixture.gesture.phase, hierarchy::GestureState::Phase::LockBrush);
    ASSERT_EQ(pressed.Unwrap().intents.size(), 1U);
    EXPECT_EQ(std::get<hierarchy::SetRowLockedIntent>(pressed.Unwrap().intents.front()).key,
              UiKey{4});
    dgui::test::QueueMousePosition(328, 127);
    const auto brushed = draw();
    ASSERT_TRUE(brushed.IsOk());
    EXPECT_TRUE(brushed.Unwrap().intents.empty());
}

TEST(EditorSceneHierarchyInteraction, VisibilityBrushAppliesTheStartingStateAcrossRows) {
    dgui::test::ImGuiContextGuard guard(420.0F, 380.0F);
    HierarchyFixture fixture;
    ASSERT_TRUE(fixture.Initialize().IsOk());
    dgui::Runtime runtime;
    auto rows = kSceneRows;
    rows[0].expanded = true;
    rows[0].selectable = false;
    rows[2].visible = true;
    rows[3].visible = true;
    const hierarchy::Model model{.rows = rows};
    const dgui::Rect rect{{10, 10}, {344, 350}};
    const auto draw = [&] { return DrawHierarchy(runtime, fixture, rect, 1.0F, &model); };
    ASSERT_TRUE(draw().IsOk());
    dgui::test::QueueMousePosition(309, 149);
    dgui::test::QueuePrimaryMouseButton(true);
    const auto pressed = draw();
    ASSERT_TRUE(pressed.IsOk());
    ASSERT_EQ(pressed.Unwrap().intents.size(), 1U);
    const auto& first = std::get<hierarchy::SetRowVisibleIntent>(pressed.Unwrap().intents.front());
    EXPECT_EQ(first.key, UiKey{4});
    EXPECT_FALSE(first.visible);

    dgui::test::QueueMousePosition(309, 127);
    const auto brushed = draw();
    ASSERT_TRUE(brushed.IsOk());
    ASSERT_EQ(brushed.Unwrap().intents.size(), 1U);
    const auto& second = std::get<hierarchy::SetRowVisibleIntent>(brushed.Unwrap().intents.front());
    EXPECT_EQ(second.key, UiKey{3});
    EXPECT_FALSE(second.visible);
}

TEST(EditorSceneHierarchyInteraction, RenameFocusScrollsOffscreenRowIntoView) {
    dgui::test::ImGuiContextGuard guard(420.0F, 380.0F);
    HierarchyFixture fixture;
    ASSERT_TRUE(fixture.Initialize().IsOk());
    dgui::Runtime runtime;
    std::vector<hierarchy::RowModel> rows;
    rows.push_back({.key = UiKey{1},
                    .label = "Scene",
                    .kind = hierarchy::RowKind::SceneRoot,
                    .expandable = true,
                    .expanded = true});
    for (std::uint64_t key = 2; key <= 20; ++key)
        rows.push_back({.key = UiKey{key}, .label = "Object", .depth = 1});
    rows.back().editing = true;
    rows.back().editingName = "Lamp";
    rows.back().editingFocus = true;
    const hierarchy::Model model{.rows = rows};
    const dgui::Rect rect{{10, 10}, {344, 250}};
    auto drawn = DrawHierarchy(runtime, fixture, rect, 1.0F, &model);
    ASSERT_TRUE(drawn.IsOk());
    const auto scroll = std::ranges::find_if(drawn.Unwrap().intents, [](const auto& intent) {
        return std::holds_alternative<hierarchy::SetScrollIntent>(intent);
    });
    ASSERT_NE(scroll, drawn.Unwrap().intents.end());
    // 20 rows at 23 px, minus a 181 px viewport (240 px panel minus 59 px header).
    EXPECT_FLOAT_EQ(std::get<hierarchy::SetScrollIntent>(*scroll).offset, 279.0F);
    ASSERT_TRUE(DrawHierarchy(runtime, fixture, rect, 1.0F, &model).IsOk());
    ASSERT_NE(GImGui->ActiveId, 0U);
    EXPECT_EQ(GImGui->InputTextState.ID, GImGui->ActiveId);
    EXPECT_EQ(GImGui->InputTextState.TextLen, 4);
}

class HierarchyRenameAlignment : public ::testing::TestWithParam<float> {};

TEST_P(HierarchyRenameAlignment, EditingPreservesLabelPositionAndSelectedRowBackground) {
    dgui::test::ImGuiContextGuard guard(420.0F, 380.0F);
    HierarchyFixture fixture;
    ASSERT_TRUE(fixture.Initialize(GetParam()).IsOk());
    dgui::Runtime runtime;
    std::array rows{hierarchy::RowModel{.key = UiKey{1}, .label = "Qx", .selected = true}};
    const hierarchy::Model model{.rows = rows};
    const dgui::Rect rect{{10, 10}, {344, 350}};
    ASSERT_TRUE(DrawHierarchy(runtime, fixture, rect, GetParam(), &model).IsOk());
    const auto label = dgui::test::FindWindowGlyphRect("hierarchy", 'Q', fixture.fonts.body.sizePx);
    ASSERT_TRUE(label);
    rows[0].editing = true;
    rows[0].editingName = "Qx";
    rows[0].editingFocus = true;
    ASSERT_TRUE(DrawHierarchy(runtime, fixture, rect, GetParam(), &model).IsOk());
    const auto input = dgui::test::FindWindowGlyphRect("hierarchy", 'Q', fixture.fonts.body.sizePx);
    ASSERT_TRUE(input);
    // Native input snaps text to pixels; the canvas label may retain a fractional position.
    EXPECT_NEAR(input->min.x, label->min.x, 1.0F);
    EXPECT_NEAR(input->min.y, label->min.y, 1.0F);
    const auto colors = dgui::test::WindowDrawListColors("hierarchy");
    const auto selected = dgui::PackColor(
        fixture.theme.Current()
            ->colors[static_cast<std::size_t>(ui_theme::ColorRole::SurfaceSelected)]);
    EXPECT_NE(std::ranges::find(colors, selected), colors.end());
    for (const auto color : dgui::test::InputBackgroundColors())
        EXPECT_EQ(std::ranges::find(colors, color), colors.end());
}

INSTANTIATE_TEST_SUITE_P(UiScale, HierarchyRenameAlignment, ::testing::Values(1.0F, 1.25F, 1.5F));

} // namespace duct::editor::test
