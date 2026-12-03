#include "tests/shared/ui_draw_test_support.h"
#include "tests/unit/dgui/dgui_test_frame.h"

#include "engine/ui/dgui/dgui_color.h"
#include "engine/ui/editor_surfaces/editor_inspector_surface.h"
#include "engine/ui/ui_theme/ui_theme.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <cstddef>
#include <optional>
#include <string_view>
#include <utility>
#include <variant>

namespace {

struct InspectorFixture : duct::tests::ui_draw::Context {
    duct::editor::inspector::Fonts fonts;
    duct::editor_widgets::ColorPickerState colorPicker;
    duct::editor::inspector::RotationEditState rotationEdit;
    std::string_view observedTarget;
    std::optional<duct::dgui::Rect> observedRect;
    auto Initialize(float userScale = 1.0F) -> duct::Result<void> {
        DUCT_TRY(duct::tests::ui_draw::Context::Initialize({.themeUserScale = userScale}));
        const auto* current = theme.Current();
        fonts = {
            .body = current->fonts[static_cast<std::size_t>(duct::ui_theme::FontRole::Body)],
            .panelTitle =
                current->fonts[static_cast<std::size_t>(duct::ui_theme::FontRole::PanelTitle)],
        };
        return duct::Result<void>::Ok();
    }
};

[[nodiscard]] auto MakeStyle() -> duct::editor::inspector::Style {
    return {
        .panel = 0xFF181818U,
        .toolbar = 0xFF202020U,
        .border = 0xFF303030U,
        .borderStrong = 0xFF404040U,
        .surfaceActive = 0xFF202020U,
        .raised = 0xFF282828U,
        .headerShadow = 0xFF060606U,
        .accent = 0xFF0080FFU,
        .accentHigh = 0xFF20A0FFU,
        .text = 0xFFFFFFFFU,
        .textSecondary = 0xFFB0B0B0U,
        .textMuted = 0xFF707070U,
        .axisColors = {0xFF0080FFU, 0xFF68A06CU, 0xFF6282BAU},
        .meshGradient = {0xFF717065U, 0xFF383730U, 0xFF1E1D19U, 0xFF47463EU},
        .materialBase = 0xFF35332FU,
        .materialMid = 0xFF5B574EU,
        .materialHighlight = 0xFF918C7DU,
        .materialOutline = 0xFF767369U,
    };
}

[[nodiscard]] auto DrawInspector(duct::dgui::Runtime& runtime, InspectorFixture& fixture,
                                 const duct::editor::inspector::Model& model,
                                 duct::dgui::Rect rect = {.min = {.x = 10.0F, .y = 10.0F},
                                                          .max = {.x = 330.0F, .y = 240.0F}},
                                 std::optional<duct::dgui::InputState> inputOverride = std::nullopt,
                                 float uiScale = 1.0F)
    -> duct::Result<duct::editor::inspector::DrawResult> {
    duct::dgui::test::ImGuiWindowScope window{"inspector", std::max(360.0F, rect.max.x + 10),
                                              std::max(280.0F, rect.max.y + 10)};
    auto ui = fixture.ui;
    auto scaleEnvironment = duct::ui_runtime::MakeScaleEnvironment(1.0F, uiScale);
    if (scaleEnvironment.IsErr()) {
        return duct::Result<duct::editor::inspector::DrawResult>::Err(
            std::move(scaleEnvironment).TakeError());
    }
    ui.scale = scaleEnvironment.Unwrap();
    auto frameResult = duct::dgui::test::BeginFrame(runtime, ui);
    if (frameResult.IsErr()) {
        return duct::Result<duct::editor::inspector::DrawResult>::Err(
            std::move(frameResult).TakeError());
    }
    auto frame = std::move(frameResult).Unwrap();
    if (!fixture.observedTarget.empty())
        DUCT_TRY(frame.ObserveSemanticTarget(fixture.observedTarget));
    auto canvasResult = duct::dgui::Canvas::Create(frame);
    if (canvasResult.IsErr()) {
        return duct::Result<duct::editor::inspector::DrawResult>::Err(
            std::move(canvasResult).TakeError());
    }
    auto canvas = std::move(canvasResult).Unwrap();
    DUCT_TRY_ASSIGN(auto tooltipCanvas,
                    duct::dgui::Canvas::Create(frame, duct::dgui::CanvasLayer::Foreground));
    auto input = duct::dgui::QueryInputState(frame.Context());
    if (input.IsErr()) {
        return duct::Result<duct::editor::inspector::DrawResult>::Err(std::move(input).TakeError());
    }
    auto result = duct::editor::inspector::Draw(canvas, frame.Context(),
                                                {.rect = rect,
                                                 .model = model,
                                                 .fonts = fixture.fonts,
                                                 .style = MakeStyle(),
                                                 .input = inputOverride.value_or(input.Unwrap()),
                                                 .tooltipCanvas = &tooltipCanvas,
                                                 .colorPicker = &fixture.colorPicker,
                                                 .rotationEdit = &fixture.rotationEdit});
    fixture.observedRect.reset();
    if (!fixture.observedTarget.empty()) {
        auto target = frame.ObservedSemanticTarget();
        if (target.IsOk())
            fixture.observedRect = target.Unwrap().logicalRect;
    }
    auto ended = frame.End();
    if (result.IsErr()) {
        return result;
    }
    if (ended.IsErr()) {
        return duct::Result<duct::editor::inspector::DrawResult>::Err(std::move(ended).TakeError());
    }
    return result;
}

} // namespace

namespace duct::editor::test {

TEST(EditorInspectorInteraction, InlineLayerChipKeepsIdentityLabelsClearAndCommitsLayer) {
    dgui::test::ImGuiContextGuard guard(360, 280);
    InspectorFixture fixture;
    ASSERT_TRUE(fixture.Initialize().IsOk());
    fixture.observedTarget = "editor.inspector.layer";
    dgui::Runtime runtime;
    const std::array layers{
        inspector::LayerOption{.id = "default", .name = "Default"},
        inspector::LayerOption{.id = "arch", .name = "Architecture", .colorSrgb = {20, 100, 140}},
    };
    const std::array rows{
        inspector::RowModel{inspector::TextRowModel{.label = "Position", .value = "0"}}};
    const std::array sections{inspector::SectionModel{
        .key = UiKey{1}, .title = "Transform", .bodySurfaceHeight = 24, .rows = rows}};
    inspector::Model model{.identity = {.name = "Exceptional Entrance Environment",
                                        .typeLabel = "Very Long Entity Type Label",
                                        .status = "Locked by Architecture",
                                        .locked = true,
                                        .layers = layers,
                                        .selectedLayer = 1,
                                        .layerEditable = true},
                           .sections = sections};
    const auto draw = [&] {
        return DrawInspector(runtime, fixture, model, {{10, 10}, {230, 265}});
    };
    ASSERT_TRUE(draw().IsOk());
    ASSERT_TRUE(fixture.observedRect);
    const auto single = *fixture.observedRect;
    EXPECT_FLOAT_EQ(single.max.x, 218);
    EXPECT_FLOAT_EQ(single.Height(), 20);
    const auto vertices = dgui::test::WindowDrawListVertices("inspector");
    ASSERT_TRUE(vertices);
    const auto swatch = dgui::PackColor(ui_theme::MakeLinearColorFromSrgb8(20, 100, 140));
    EXPECT_TRUE(std::ranges::any_of(*vertices, [&](const auto& v) {
        return v.col == swatch && v.pos.x > single.min.x && v.pos.x < single.max.x;
    }));
    const auto type = dgui::test::FindWindowGlyphRect("inspector", 'V', fixture.fonts.body.sizePx);
    ASSERT_TRUE(type);
    EXPECT_LT(type->max.x + 8, single.min.x);

    model.identity.selectedLayer.reset();
    ASSERT_TRUE(draw().IsOk());
    ASSERT_TRUE(fixture.observedRect);
    const auto mixed = *fixture.observedRect;
    EXPECT_FLOAT_EQ(mixed.max.x, single.max.x);
    EXPECT_FLOAT_EQ(mixed.min.y, single.min.y);
    EXPECT_LT(mixed.Width(), single.Width());
    dgui::test::QueueMousePosition((mixed.min.x + mixed.max.x) * 0.5F, mixed.min.y + 10);
    dgui::test::QueuePrimaryMouseButton(true);
    ASSERT_TRUE(draw().IsOk());
    dgui::test::QueuePrimaryMouseButton(false);
    ASSERT_TRUE(draw().IsOk());
    ASSERT_TRUE(draw().IsOk());

    const ImGuiWindow* popup = nullptr;
    for (const auto* window : GImGui->Windows) {
        if (window->Active && (window->Flags & ImGuiWindowFlags_Popup) != 0)
            popup = window;
    }
    ASSERT_NE(popup, nullptr);
    EXPECT_GE(popup->Size.x, 140);
    EXPECT_LE(popup->Pos.x + popup->Size.x, 230);
    dgui::test::QueueMousePosition(popup->Pos.x + 30, popup->Pos.y + 40);
    dgui::test::QueuePrimaryMouseButton(true);
    ASSERT_TRUE(draw().IsOk());
    dgui::test::QueuePrimaryMouseButton(false);
    const auto selected = draw();
    ASSERT_TRUE(selected.IsOk());
    const auto& intents = selected.Unwrap().intents;
    const auto change = std::ranges::find_if(intents, [](const auto& intent) {
        return std::holds_alternative<inspector::SetEntityLayerIntent>(intent);
    });
    ASSERT_NE(change, intents.end());
    EXPECT_EQ(std::get<inspector::SetEntityLayerIntent>(*change).index, 1U);
}

TEST(EditorInspectorInteraction, WarningIconTracksTheFirstTextLineAtBothScales) {
    for (float scale : {1.0F, 1.25F}) {
        SCOPED_TRACE(scale);
        dgui::test::ImGuiContextGuard guard(360, 280);
        InspectorFixture fixture;
        ASSERT_TRUE(fixture.Initialize(scale).IsOk());
        dgui::Runtime runtime;
        const std::array rows{inspector::RowModel{
            inspector::TextRowModel{.key = UiKey{12},
                                    .value = "Watch the first line\nAnother line below it",
                                    .warning = true,
                                    .fullWidth = true}}};
        const std::array cards{inspector::SectionModel{
            .key = UiKey{11}, .title = "Environment", .bodySurfaceHeight = 40, .rows = rows}};
        const inspector::Model model{
            .identity = {.name = "Probe", .typeLabel = "Scene Entity", .status = "Editable"},
            .sections = cards};
        auto drawn =
            DrawInspector(runtime, fixture, model, {{10, 10}, {330, 250}}, std::nullopt, scale);
        ASSERT_TRUE(drawn.IsOk()) << FormatError(drawn.GetError());
        const auto icon = fixture.icons.Icon(ui_theme::EditorIconRole::EditorWarning);
        ASSERT_TRUE(icon.IsOk());
        const auto uv = icon.Unwrap().uv;
        const auto glyph =
            dgui::test::FindWindowGlyphRect("inspector", 'W', fixture.fonts.body.sizePx);
        const auto marker =
            dgui::test::FindWindowIconRect("inspector", {uv.u0, uv.v0, uv.u1, uv.v1});
        ASSERT_TRUE(glyph);
        ASSERT_TRUE(marker);
        EXPECT_NEAR((marker->min.y + marker->max.y) * .5F, (glyph->min.y + glyph->max.y) * .5F,
                    2.0F * scale);
    }
}

TEST(EditorInspectorInteraction, InlineWarningOnlyReservesSpaceForItsRenderedLines) {
    const auto check = [](float width, bool wraps) {
        dgui::test::ImGuiContextGuard guard(360, 280);
        InspectorFixture fixture;
        ASSERT_TRUE(fixture.Initialize().IsOk());
        dgui::Runtime runtime;
        const std::array rows{
            inspector::RowModel{inspector::TextRowModel{.label = "Source", .value = "None"}},
            inspector::RowModel{
                inspector::TextRowModel{.value = "K Choose the HDRI asset before continuing W",
                                        .advance = 40.0F,
                                        .warning = true,
                                        .fullWidth = true}}};
        const std::array cards{
            inspector::SectionModel{
                .key = UiKey{11}, .title = "Environment", .bodySurfaceHeight = 24, .rows = rows},
            inspector::SectionModel{.key = UiKey{12},
                                    .title = "Zone",
                                    .bodySurfaceHeight = 24,
                                    .rows = std::span{rows}.first(1)}};
        const inspector::Model model{
            .identity = {.name = "Probe", .typeLabel = "Scene Entity", .status = "Editable"},
            .sections = cards};
        auto drawn = DrawInspector(runtime, fixture, model, {{10, 10}, {10 + width, 258}});
        ASSERT_TRUE(drawn.IsOk()) << FormatError(drawn.GetError());
        const auto first =
            dgui::test::FindWindowGlyphRect("inspector", 'K', fixture.fonts.body.sizePx);
        const auto last =
            dgui::test::FindWindowGlyphRect("inspector", 'W', fixture.fonts.body.sizePx);
        const auto next =
            dgui::test::FindWindowGlyphRect("inspector", 'Z', fixture.fonts.panelTitle.sizePx);
        ASSERT_TRUE(first);
        ASSERT_TRUE(last);
        ASSERT_TRUE(next);
        if (wraps)
            EXPECT_GT(last->min.y, first->min.y);
        else
            EXPECT_NEAR(last->min.y, first->min.y, 1.0F);
        EXPECT_GT(next->min.y - last->max.y, 10.0F);
        EXPECT_LT(next->min.y - last->max.y, 30.0F);
    };
    check(335, false);
    check(142, true);
}

TEST(EditorInspectorInteraction, SegmentsCommitOneEditOnlyWhenTheChoiceChanges) {
    dgui::test::ImGuiContextGuard guard(360, 280);
    InspectorFixture fixture;
    ASSERT_TRUE(fixture.Initialize().IsOk());
    dgui::Runtime runtime;
    constexpr std::array options{inspector::EnumOptionModel{.label = "Static",
                                                            .rawValue = 1,
                                                            .hint = "Bakes into lightmaps."},
                                 inspector::EnumOptionModel{.label = "Movable", .rawValue = 0}};
    constexpr UiKey key{25};
    std::array rows{inspector::RowModel{
        inspector::EnumRowModel{.key = key,
                                .label = "Mobility",
                                .options = options,
                                .presentation = inspector::EnumPresentation::Segments}}};
    const std::array sections{inspector::SectionModel{
        .key = UiKey{10}, .title = "Transform", .bodySurfaceHeight = 24, .rows = rows}};
    const inspector::Model model{
        .identity = {.name = "Mesh", .typeLabel = "Scene Entity", .status = "Editable"},
        .sections = sections};

    fixture.observedTarget = "editor.inspector.segment.25.0";
    ASSERT_TRUE(DrawInspector(runtime, fixture, model).IsOk());
    ASSERT_TRUE(fixture.observedRect.has_value());
    const auto rect = *fixture.observedRect;
    const float rowCenter = (rect.min.y + rect.max.y) * 0.5F;
    dgui::test::SetFrameDelta(0.1F);
    dgui::test::QueueMousePosition(38.0F, rowCenter);
    for (int frame = 0; frame < 6; ++frame)
        ASSERT_TRUE(DrawInspector(runtime, fixture, model).IsOk());
    EXPECT_EQ(dgui::test::ForegroundDrawListVertexCount(), 0U);
    dgui::test::QueueMousePosition((rect.min.x + rect.max.x) * 0.5F, rowCenter);
    for (int frame = 0; frame < 5; ++frame) {
        ASSERT_TRUE(DrawInspector(runtime, fixture, model).IsOk());
        EXPECT_EQ(dgui::test::ForegroundDrawListVertexCount(), 0U);
    }
    ASSERT_TRUE(DrawInspector(runtime, fixture, model).IsOk());
    EXPECT_GT(dgui::test::ForegroundDrawListVertexCount(), 0U);
    for (const bool choiceChanges : {true, false}) {
        dgui::test::QueuePrimaryMouseButton(true);
        auto pressed = DrawInspector(runtime, fixture, model);
        ASSERT_TRUE(pressed.IsOk()) << pressed.GetError().Message();
        EXPECT_TRUE(pressed.Unwrap().intents.empty());
        EXPECT_EQ(dgui::test::ForegroundDrawListVertexCount(), 0U);
        dgui::test::QueuePrimaryMouseButton(false);
        auto released = DrawInspector(runtime, fixture, model);
        ASSERT_TRUE(released.IsOk()) << released.GetError().Message();
        const auto& intents = released.Unwrap().intents;
        if (!choiceChanges) {
            EXPECT_TRUE(intents.empty());
            break;
        }
        constexpr std::array phases{inspector::PropertyEditPhase::Begin,
                                    inspector::PropertyEditPhase::Update,
                                    inspector::PropertyEditPhase::Commit};
        ASSERT_EQ(intents.size(), phases.size());
        for (std::size_t i = 0; i < phases.size(); ++i) {
            const auto* edit = std::get_if<inspector::EditPropertyIntent>(&intents[i]);
            ASSERT_NE(edit, nullptr);
            EXPECT_EQ(edit->key, key);
            EXPECT_EQ(edit->phase, phases[i]);
        }
        EXPECT_EQ(std::get<inspector::EditPropertyIntent>(intents[1]).value,
                  inspector::PropertyValue{std::uint64_t{1}});
        std::get<inspector::EnumRowModel>(rows[0]).rawValue = 1;
    }
}

TEST(EditorInspectorContract, RecessedDividerFollowsTheDynamicLabelColumn) {
    dgui::test::ImGuiContextGuard guard(460, 480);
    InspectorFixture fixture;
    ASSERT_TRUE(fixture.Initialize().IsOk());
    dgui::Runtime runtime;
    const std::array rows{
        inspector::RowModel{inspector::TextRowModel{.label = "Reflection", .value = "Not baked"}}};
    const std::array sections{inspector::SectionModel{
        .key = UiKey{1}, .title = "Reflection Probe", .bodySurfaceHeight = 24, .rows = rows}};
    const inspector::Model model{
        .identity = {.name = "Probe", .typeLabel = "Scene Entity", .status = "Editable"},
        .sections = sections};

    for (const float width : {320.0F, 440.0F}) {
        SCOPED_TRACE(width);
        ASSERT_TRUE(
            DrawInspector(runtime, fixture, model, {.min = {10, 10}, .max = {10 + width, 470}})
                .IsOk());
        const auto count = dgui::test::WindowDrawListVertexCount("inspector");
        ASSERT_TRUE(count.has_value());
        // At 320px the label is 121.6px wide; at 440px it reaches the 158px limit.
        const float dividerX = width == 320.0F ? 131.0F : 168.0F;
        std::array<bool, 4> bands{};
        for (std::size_t index = 0; index + 4 <= *count; ++index) {
            const auto quad = dgui::test::WindowDrawListQuadAt("inspector", index);
            for (std::size_t band = 0; band < bands.size(); ++band) {
                const float x = dividerX + static_cast<float>(band) - 1;
                bands[band] = bands[band] || (quad->topLeft.x == x && quad->topRight.x == x + 1 &&
                                              quad->topLeft.y == 123 && quad->bottomLeft.y == 147 &&
                                              quad->topLeftAlpha > 0 && quad->bottomLeftAlpha > 0);
            }
        }
        for (const bool drawn : bands)
            EXPECT_TRUE(drawn);
    }
}

TEST(EditorInspectorContract, DisabledResourceAndEditableEnumShareTriggerChromeAndBodyFont) {
    dgui::test::ImGuiContextGuard guard(460.0F, 480.0F);
    InspectorFixture fixture;
    ASSERT_TRUE(fixture.Initialize().IsOk());
    dgui::Runtime runtime;
    constexpr std::array options{inspector::EnumOptionModel{.label = "VALUE", .rawValue = 0}};
    const std::array rows{
        inspector::RowModel{inspector::AssetRowModel{.label = "Resource", .value = "VALUE"}},
        inspector::RowModel{inspector::EnumRowModel{
            .key = UiKey{2}, .label = "Enum", .options = options, .rawValue = 0}},
    };
    const std::array sections{inspector::SectionModel{
        .key = UiKey{1}, .title = "PROPERTIES", .bodySurfaceHeight = 130.0F, .rows = rows}};
    const inspector::Model model{
        .identity = {.name = "Entity", .typeLabel = "Scene Entity", .status = "Static"},
        .sections = sections};
    dgui::test::ImGuiWindowScope window{"trigger inspector", 460.0F, 480.0F};
    auto frameResult = dgui::test::BeginFrame(runtime, fixture.ui);
    ASSERT_TRUE(frameResult.IsOk());
    auto frame = std::move(frameResult).Unwrap();
    auto canvasResult = dgui::Canvas::Create(frame);
    ASSERT_TRUE(canvasResult.IsOk());
    auto canvas = std::move(canvasResult).Unwrap();
    const auto drawn = inspector::Draw(canvas, frame.Context(),
                                       {.rect = {.min = {10.0F, 10.0F}, .max = {450.0F, 470.0F}},
                                        .model = model,
                                        .fonts = fixture.fonts,
                                        .style = MakeStyle()});
    const auto records =
        dgui::test::RecordWindowLabelDrawCommands("VALUE", fixture.fonts.body.sizePx);
    const auto background =
        frame.Context().ResolveColor(ui_theme::ColorRole::SurfaceInset).Unwrap();
    const auto border = frame.Context().ResolveColor(ui_theme::ColorRole::Border).Unwrap();
    const auto insetBorder = dgui::WithAlpha(border, 96);
    const auto text = frame.Context().ResolveColor(ui_theme::ColorRole::TextPrimary).Unwrap();
    const auto disabled = frame.Context().ResolveColor(ui_theme::ColorRole::TextDisabled).Unwrap();
    ASSERT_TRUE(frame.End().IsOk());
    ASSERT_TRUE(drawn.IsOk()) << drawn.GetError().Message();
    ASSERT_EQ(records.size(), 2U);
    for (const auto& record : records) {
        EXPECT_NE(std::ranges::find(record.precedingColors, background),
                  record.precedingColors.end());
        EXPECT_EQ(std::ranges::find(record.precedingColors, border), record.precedingColors.end());
        EXPECT_NE(std::ranges::find(record.precedingColors, insetBorder),
                  record.precedingColors.end());
    }
    EXPECT_EQ(records[0].textColor, disabled);
    EXPECT_EQ(records[0].followingIconColor, disabled);
    EXPECT_EQ(records[1].textColor, text);
    EXPECT_EQ(records[1].followingIconColor, disabled);
    EXPECT_TRUE(drawn.Unwrap().intents.empty());
}

TEST(EditorInspectorContract, ValueControlsAlignAndRespectComfortWidthsOnWideAndNarrowPanes) {
    dgui::test::ImGuiContextGuard guard(720, 560);
    InspectorFixture fixture;
    ASSERT_TRUE(fixture.Initialize().IsOk());
    dgui::Runtime runtime;
    constexpr auto longLabel =
        "Environment/Studio/Natural Lighting/Very Long Afternoon Panorama.ductenv";
    constexpr std::array segments{inspector::EnumOptionModel{.label = "HDRI"},
                                  inspector::EnumOptionModel{.label = "Physical", .rawValue = 1}};
    constexpr std::array shortAsset{inspector::AssetChoice{.label = "None"}};
    constexpr std::array longAsset{inspector::AssetChoice{.label = longLabel}};
    constexpr std::array shortEnum{inspector::EnumOptionModel{.label = "Perspective"}};
    constexpr std::array longEnum{inspector::EnumOptionModel{.label = longLabel}};
    std::array rows{
        inspector::RowModel{
            inspector::EnumRowModel{.key = UiKey{1},
                                    .label = "Sky Mode",
                                    .options = segments,
                                    .presentation = inspector::EnumPresentation::Segments}},
        inspector::RowModel{
            inspector::AssetChoiceRowModel{.key = UiKey{2},
                                           .label = "Environment",
                                           .choices = shortAsset,
                                           .access = inspector::PropertyAccess::Editable}},
        inspector::RowModel{
            inspector::EnumRowModel{.key = UiKey{3}, .label = "Projection", .options = shortEnum}},
        inspector::RowModel{inspector::Float3RowModel{.key = UiKey{4}, .label = "Position"}},
        inspector::RowModel{inspector::RotationRowModel{.key = UiKey{5}, .label = "Rotation"}},
        inspector::RowModel{inspector::FloatRowModel{.key = UiKey{6}, .label = "Compensation"}},
        inspector::RowModel{inspector::IntegerRowModel{.key = UiKey{7}, .label = "Samples"}},
        inspector::RowModel{inspector::ColorRowModel{.key = UiKey{8}, .label = "Tint"}},
        inspector::RowModel{inspector::BoolRowModel{
            .key = UiKey{9}, .label = "Active", .access = inspector::PropertyAccess::Editable}},
    };
    const std::array sections{inspector::SectionModel{
        .key = UiKey{20}, .title = "Properties", .bodySurfaceHeight = 216, .rows = rows}};
    const inspector::Model model{
        .identity = {.name = "Entity", .typeLabel = "Scene Entity", .status = "Editable"},
        .sections = sections};
    constexpr std::array targets{"editor.inspector.segment.1.0",  "editor.inspector.segment.1.1",
                                 "editor.inspector.enum.2.0",     "editor.inspector.enum.3.0",
                                 "editor.inspector.float3.4.0",   "editor.inspector.float3.4.2",
                                 "editor.inspector.rotation.5.0", "editor.inspector.rotation.5.2",
                                 "editor.inspector.float.6.0",    "editor.inspector.integer.7.0",
                                 "editor.inspector.color.8.0",    "editor.inspector.bool.9.0"};
    for (const float paneWidth : {600.0F, 260.0F}) {
        SCOPED_TRACE(paneWidth);
        const auto draw = [&](std::string_view target) {
            fixture.observedTarget = target;
            return DrawInspector(runtime, fixture, model, {{10, 10}, {10 + paneWidth, 450}});
        };
        for (const bool longLabels : {false, true}) {
            SCOPED_TRACE(longLabels);
            std::get<inspector::AssetChoiceRowModel>(rows[1]).choices =
                longLabels ? std::span{longAsset} : std::span{shortAsset};
            std::get<inspector::EnumRowModel>(rows[2]).options =
                longLabels ? std::span{longEnum} : std::span{shortEnum};
            std::array<dgui::Rect, targets.size()> bounds{};
            for (std::size_t i = 0; i < targets.size(); ++i) {
                SCOPED_TRACE(targets[i]);
                const auto drawn = draw(targets[i]);
                ASSERT_TRUE(drawn.IsOk()) << drawn.GetError().Message();
                ASSERT_TRUE(fixture.observedRect);
                bounds[i] = *fixture.observedRect;
            }
            const float right = 10 + paneWidth - 24;
            const float left = 10 + std::clamp(paneWidth * 0.38F, 118.0F, 158.0F) + 7;
            const float colWidth = right - left;
            const auto width = [&](std::size_t i, std::size_t j = 0U) {
                return j == 0U ? bounds[i].Width() : bounds[j].max.x - bounds[i].min.x;
            };
            // SegmentedControl's hit boxes are inset two pixels from its shell.
            EXPECT_NEAR(bounds[0].min.x - 2, left, 0.001F);
            EXPECT_NEAR(width(0, 1) + 4, std::min(colWidth, 148.0F), 0.001F);
            EXPECT_NEAR(width(2), std::min(colWidth, 144.0F), 0.001F);
            EXPECT_NEAR(width(3), std::min(colWidth, longLabels ? 184.0F : 108.0F), 0.001F);
            EXPECT_NEAR(width(4, 5), std::min(colWidth, 224.0F), 0.001F);
            EXPECT_NEAR(width(6, 7), std::min(colWidth, 224.0F), 0.001F);
            EXPECT_NEAR(width(8), std::min(colWidth, 118.0F), 0.001F);
            EXPECT_NEAR(width(9), std::min(colWidth, 118.0F), 0.001F);
            EXPECT_NEAR(bounds[2].min.x, left + (colWidth >= 184 ? 40 : 0), 0.001F);
            for (const auto i : {3U, 4U, 6U, 8U, 9U, 10U, 11U})
                EXPECT_NEAR(bounds[i].min.x, left, 0.001F);
            for (const auto& bound : bounds)
                EXPECT_LE(bound.max.x, right + 0.001F);
        }
    }
}

TEST(EditorInspectorInteraction, ResetColumnEmitsOneDiscreteEditAndDoesNotToggleTheRow) {
    dgui::test::ImGuiContextGuard guard(400, 380);
    InspectorFixture fixture;
    ASSERT_TRUE(fixture.Initialize().IsOk());
    dgui::Runtime runtime;
    const std::array rows{
        inspector::RowModel{inspector::BoolRowModel{.key = UiKey{2},
                                                    .label = "Visible",
                                                    .checked = true,
                                                    .access = inspector::PropertyAccess::Editable,
                                                    .defaultValue = false}},
        inspector::RowModel{inspector::FloatRowModel{
            .key = UiKey{3}, .label = "Intensity", .value = 1, .defaultValue = 0.5F}},
    };
    const std::array sections{inspector::SectionModel{
        .key = UiKey{1}, .title = "Properties", .bodySurfaceHeight = 52, .rows = rows}};
    const inspector::Model model{
        .identity = {.name = "Entity", .typeLabel = "Scene Entity", .status = "Editable"},
        .sections = sections};
    fixture.observedTarget = "editor.inspector.reset.2.0";
    ASSERT_TRUE(DrawInspector(runtime, fixture, model).IsOk());
    ASSERT_TRUE(fixture.observedRect);
    const auto first = *fixture.observedRect;
    fixture.observedTarget = "editor.inspector.reset.3.0";
    ASSERT_TRUE(DrawInspector(runtime, fixture, model).IsOk());
    ASSERT_TRUE(fixture.observedRect);
    EXPECT_FLOAT_EQ(fixture.observedRect->min.x, first.min.x);
    EXPECT_FLOAT_EQ(first.Width(), 24.0F);
    dgui::test::QueueMousePosition(first.min.x + 12, first.min.y + 10);
    dgui::test::QueuePrimaryMouseButton(true);
    ASSERT_TRUE(DrawInspector(runtime, fixture, model).IsOk());
    dgui::test::QueuePrimaryMouseButton(false);
    auto released = DrawInspector(runtime, fixture, model);
    ASSERT_TRUE(released.IsOk());
    const auto& intents = released.Unwrap().intents;
    ASSERT_EQ(intents.size(), 3U);
    EXPECT_EQ(std::get<inspector::EditPropertyIntent>(intents[0]).phase,
              inspector::PropertyEditPhase::Begin);
    const auto& update = std::get<inspector::EditPropertyIntent>(intents[1]);
    EXPECT_EQ(update.key, UiKey{2});
    EXPECT_EQ(update.phase, inspector::PropertyEditPhase::Update);
    EXPECT_FALSE(std::get<bool>(update.value));
    EXPECT_EQ(std::get<inspector::EditPropertyIntent>(intents[2]).phase,
              inspector::PropertyEditPhase::Commit);
}

TEST(EditorInspectorInteraction, AssetCardBrowseUsesTheSelectPopupAtNarrowWidth) {
    dgui::test::ImGuiContextGuard guard(360, 280);
    InspectorFixture fixture;
    ASSERT_TRUE(fixture.Initialize().IsOk());
    dgui::Runtime runtime;
    constexpr std::array choices{
        inspector::AssetChoice{.label = "None"},
        inspector::AssetChoice{.asset = core::AssetId{1, 2}, .label = "Skies/Courtyard.ductenv"}};
    const std::array rows{inspector::RowModel{
        inspector::AssetChoiceRowModel{.key = UiKey{2},
                                       .label = "Environment",
                                       .choices = choices,
                                       .access = inspector::PropertyAccess::Editable}}};
    const std::array sections{inspector::SectionModel{
        .key = UiKey{1}, .title = "Environment", .bodySurfaceHeight = 44, .rows = rows}};
    const inspector::Model model{
        .identity = {.name = "Environment", .typeLabel = "Scene Entity", .status = "Editable"},
        .sections = sections};
    fixture.observedTarget = "editor.inspector.asset.browse.2.0";
    ASSERT_TRUE(DrawInspector(runtime, fixture, model).IsOk());
    ASSERT_TRUE(fixture.observedRect);
    const auto button = *fixture.observedRect;
    dgui::test::QueueMousePosition(button.min.x + 9, button.min.y + 8);
    dgui::test::QueuePrimaryMouseButton(true);
    ASSERT_TRUE(DrawInspector(runtime, fixture, model).IsOk());
    dgui::test::QueuePrimaryMouseButton(false);
    const auto drawn = DrawInspector(runtime, fixture, model);
    ASSERT_TRUE(drawn.IsOk()) << drawn.GetError().Message();
    EXPECT_TRUE(drawn.Unwrap().intents.empty());
    ASSERT_TRUE(DrawInspector(runtime, fixture, model).IsOk());
    const ImGuiWindow* popup = nullptr;
    for (const auto* window : GImGui->Windows) {
        if (window->Active && (window->Flags & ImGuiWindowFlags_Popup) != 0)
            popup = window;
    }
    ASSERT_NE(popup, nullptr);
    dgui::test::QueueMousePosition(popup->Pos.x + 30, popup->Pos.y + 40);
    dgui::test::QueuePrimaryMouseButton(true);
    ASSERT_TRUE(DrawInspector(runtime, fixture, model).IsOk());
    dgui::test::QueuePrimaryMouseButton(false);
    const auto chosen = DrawInspector(runtime, fixture, model);
    ASSERT_TRUE(chosen.IsOk()) << chosen.GetError().Message();
    ASSERT_EQ(chosen.Unwrap().intents.size(), 1U);
    const auto* assign = std::get_if<inspector::AssignAssetIntent>(&chosen.Unwrap().intents[0]);
    ASSERT_NE(assign, nullptr);
    EXPECT_EQ(assign->asset, choices[1].asset);
}

TEST(EditorInspectorInteraction, AssetCardLocateAndClearHaveDistinctAssetIntents) {
    dgui::test::ImGuiContextGuard guard(360, 280);
    InspectorFixture fixture;
    ASSERT_TRUE(fixture.Initialize().IsOk());
    dgui::Runtime runtime;
    constexpr core::AssetId asset{1, 2};
    constexpr std::array choices{
        inspector::AssetChoice{.label = "None"},
        inspector::AssetChoice{.asset = asset, .label = "Skies/Courtyard.ductenv"}};
    const std::array rows{inspector::RowModel{
        inspector::AssetChoiceRowModel{.key = UiKey{2},
                                       .label = "Environment",
                                       .choices = choices,
                                       .selected = asset,
                                       .access = inspector::PropertyAccess::Editable}}};
    const std::array sections{inspector::SectionModel{
        .key = UiKey{1}, .title = "Environment", .bodySurfaceHeight = 44, .rows = rows}};
    const inspector::Model model{
        .identity = {.name = "Environment", .typeLabel = "Scene Entity", .status = "Editable"},
        .sections = sections};
    for (const bool locate : {true, false}) {
        SCOPED_TRACE(locate);
        fixture.observedTarget =
            locate ? "editor.inspector.asset.locate.2.0" : "editor.inspector.asset.clear.2.0";
        ASSERT_TRUE(DrawInspector(runtime, fixture, model).IsOk());
        ASSERT_TRUE(fixture.observedRect);
        const auto button = *fixture.observedRect;
        dgui::test::QueueMousePosition(button.min.x + 9, button.min.y + 8);
        dgui::test::QueuePrimaryMouseButton(true);
        ASSERT_TRUE(DrawInspector(runtime, fixture, model).IsOk());
        dgui::test::QueuePrimaryMouseButton(false);
        auto released = DrawInspector(runtime, fixture, model);
        ASSERT_TRUE(released.IsOk());
        const auto& intents = released.Unwrap().intents;
        ASSERT_EQ(intents.size(), 1U);
        if (locate) {
            const auto* intent = std::get_if<inspector::LocateAssetIntent>(&intents.front());
            ASSERT_NE(intent, nullptr);
            EXPECT_EQ(intent->key, UiKey{2});
            EXPECT_EQ(intent->asset, asset);
        } else {
            const auto* intent = std::get_if<inspector::AssignAssetIntent>(&intents.front());
            ASSERT_NE(intent, nullptr);
            EXPECT_EQ(intent->key, UiKey{2});
            EXPECT_TRUE(intent->asset.IsNull());
        }
    }
}

TEST(EditorInspectorContract, RejectsDuplicateSectionIds) {
    constexpr std::array rows{
        inspector::RowModel{inspector::TextRowModel{.label = "Value", .value = "1"}},
    };
    const std::array sections{
        inspector::SectionModel{
            .key = UiKey{1}, .title = "FIRST", .bodySurfaceHeight = 27.0F, .rows = rows},
        inspector::SectionModel{
            .key = UiKey{1}, .title = "SECOND", .bodySurfaceHeight = 27.0F, .rows = rows},
    };

    EXPECT_TRUE(inspector::ValidateModel(
                    {.identity = {.name = "Entity", .typeLabel = "Actor", .status = "Static"},
                     .sections = sections})
                    .IsErr());
}

TEST(EditorInspectorContract, AcceptsTypedEditableReadOnlyAndUnsupportedRows) {
    constexpr std::array enumOptions{
        inspector::EnumOptionModel{.label = "Perspective", .rawValue = 0},
        inspector::EnumOptionModel{.label = "Orthographic", .rawValue = 1},
    };
    const std::array rows{
        inspector::RowModel{inspector::BoolRowModel{
            .key = UiKey{21},
            .label = "Active",
            .checked = true,
            .access = inspector::PropertyAccess::Editable,
        }},
        inspector::RowModel{
            inspector::IntegerRowModel{.key = UiKey{22}, .label = "Priority", .value = 2}},
        inspector::RowModel{
            inspector::FloatRowModel{.key = UiKey{23}, .label = "Fov Y", .value = 1.2F}},
        inspector::RowModel{inspector::Float3RowModel{
            .key = UiKey{24}, .label = "Position", .value = {1.0F, 2.0F, 3.0F}}},
        inspector::RowModel{inspector::EnumRowModel{
            .key = UiKey{25},
            .label = "Projection",
            .options = enumOptions,
            .rawValue = 0,
        }},
        inspector::RowModel{inspector::TextRowModel{
            .key = UiKey{26},
            .label = "Name",
            .value = "Camera Rig",
            .access = inspector::PropertyAccess::ReadOnly,
        }},
        inspector::RowModel{inspector::UnsupportedRowModel{
            .key = UiKey{27}, .label = "Rotation", .typeLabel = "Quaternion"}},
    };
    const std::array sections{inspector::SectionModel{
        .key = UiKey{20},
        .title = "CAMERA",
        .bodySurfaceHeight = 165.0F,
        .rows = rows,
    }};

    const auto valid = inspector::ValidateModel(
        {.identity = {.name = "Camera Rig", .typeLabel = "Scene Entity", .status = "Editable"},
         .sections = sections});

    EXPECT_TRUE(valid.IsOk()) << valid.GetError().Message();
}

TEST(EditorInspectorContract, DrawsEditableFloat3WithinItsPropertyRow) {
    dgui::test::ImGuiContextGuard guard(360.0F, 280.0F);
    InspectorFixture fixture;
    auto fixtureInitialized = fixture.Initialize();
    ASSERT_TRUE(fixtureInitialized.IsOk()) << fixtureInitialized.GetError().Message();
    dgui::Runtime runtime;
    constexpr std::array rows{
        inspector::RowModel{inspector::Float3RowModel{
            .key = UiKey{24}, .label = "Position", .value = {1.0F, 2.0F, 3.0F}}},
    };
    const std::array sections{inspector::SectionModel{
        .key = UiKey{20},
        .title = "TRANSFORM",
        .bodySurfaceHeight = 23.0F,
        .rows = rows,
    }};
    const inspector::Model model{
        .identity = {.name = "Delete Root", .typeLabel = "Scene Entity", .status = "Editable"},
        .sections = sections,
    };

    auto drawn = DrawInspector(runtime, fixture, model);

    ASSERT_TRUE(drawn.IsOk()) << drawn.GetError().Message();
}

TEST(EditorInspectorContract, StoresExplicitPropertyEditPhases) {
    const UiKey key{31};
    inspector::DrawResult result{
        .intents = {
            inspector::EditPropertyIntent{.key = key, .phase = inspector::PropertyEditPhase::Begin},
            inspector::EditPropertyIntent{
                .key = key, .phase = inspector::PropertyEditPhase::Update, .value = 4.0F},
            inspector::EditPropertyIntent{.key = key,
                                          .phase = inspector::PropertyEditPhase::Commit},
            inspector::EditPropertyIntent{.key = key,
                                          .phase = inspector::PropertyEditPhase::Cancel},
        }};

    ASSERT_EQ(result.intents.size(), 4U);
    for (std::size_t index = 0; index < result.intents.size(); ++index) {
        const auto* edit = std::get_if<inspector::EditPropertyIntent>(&result.intents[index]);
        ASSERT_NE(edit, nullptr);
        EXPECT_EQ(edit->key, key);
        EXPECT_EQ(edit->phase, static_cast<inspector::PropertyEditPhase>(index));
    }
}

TEST(EditorInspectorContract, ContinuousLeaveRetainsNativePointerOwnership) {
    dgui::test::ImGuiContextGuard guard(360.0F, 280.0F);
    InspectorFixture fixture;
    auto fixtureInitialized = fixture.Initialize();
    ASSERT_TRUE(fixtureInitialized.IsOk()) << fixtureInitialized.GetError().Message();
    dgui::Runtime runtime;
    constexpr std::array rows{
        inspector::RowModel{inspector::FloatRowModel{
            .key = UiKey{23}, .label = "Fov Y", .value = 1.2F, .editing = true}},
        inspector::RowModel{inspector::IntegerRowModel{
            .key = UiKey{22}, .label = "Priority", .value = 2, .editing = false}},
    };
    const std::array sections{inspector::SectionModel{
        .key = UiKey{20},
        .title = "CAMERA",
        .bodySurfaceHeight = 46.0F,
        .rows = rows,
    }};
    const inspector::Model model{
        .identity = {.name = "Camera Rig", .typeLabel = "Scene Entity", .status = "Editable"},
        .sections = sections,
    };
    ASSERT_TRUE(DrawInspector(runtime, fixture, model).IsOk());
    dgui::test::QueueMousePosition(155, 134);
    ASSERT_TRUE(DrawInspector(runtime, fixture, model).IsOk());
    dgui::test::QueuePrimaryMouseButton(true);
    ASSERT_TRUE(DrawInspector(runtime, fixture, model).IsOk());
    dgui::test::QueueMousePosition(800, 500);
    auto drawn = DrawInspector(runtime, fixture, model);

    ASSERT_TRUE(drawn.IsOk()) << drawn.GetError().Message();
    EXPECT_TRUE(drawn.Unwrap().owner.paneDrawn);
    EXPECT_TRUE(drawn.Unwrap().owner.ownsEditFocus);
    EXPECT_EQ(drawn.Unwrap().owner.observedKey, UiKey{23});
    ASSERT_EQ(drawn.Unwrap().intents.size(), 1U);
    const auto* edit = std::get_if<inspector::EditPropertyIntent>(&drawn.Unwrap().intents[0]);
    ASSERT_NE(edit, nullptr);
    EXPECT_EQ(edit->key, UiKey{23});
    EXPECT_EQ(edit->phase, inspector::PropertyEditPhase::Update);
}

TEST(EditorInspectorContract, ContinuousReleaseOutsideCommitsNativeGesture) {
    dgui::test::ImGuiContextGuard guard(360.0F, 280.0F);
    InspectorFixture fixture;
    auto fixtureInitialized = fixture.Initialize();
    ASSERT_TRUE(fixtureInitialized.IsOk()) << fixtureInitialized.GetError().Message();
    dgui::Runtime runtime;
    constexpr std::array rows{
        inspector::RowModel{inspector::FloatRowModel{
            .key = UiKey{23}, .label = "Fov Y", .value = 1.2F, .editing = true}},
    };
    const std::array sections{inspector::SectionModel{
        .key = UiKey{20},
        .title = "CAMERA",
        .bodySurfaceHeight = 23.0F,
        .rows = rows,
    }};
    const inspector::Model model{
        .identity = {.name = "Camera Rig", .typeLabel = "Scene Entity", .status = "Editable"},
        .sections = sections,
    };
    ASSERT_TRUE(DrawInspector(runtime, fixture, model).IsOk());
    dgui::test::QueueMousePosition(155, 134);
    ASSERT_TRUE(DrawInspector(runtime, fixture, model).IsOk());
    dgui::test::QueuePrimaryMouseButton(true);
    ASSERT_TRUE(DrawInspector(runtime, fixture, model).IsOk());
    dgui::test::QueueMousePosition(800, 500);
    ASSERT_TRUE(DrawInspector(runtime, fixture, model).IsOk());
    dgui::test::QueuePrimaryMouseButton(false);
    auto drawn = DrawInspector(runtime, fixture, model);

    ASSERT_TRUE(drawn.IsOk()) << drawn.GetError().Message();
    ASSERT_FALSE(drawn.Unwrap().intents.empty());
    const auto* edit = std::get_if<inspector::EditPropertyIntent>(&drawn.Unwrap().intents.back());
    ASSERT_NE(edit, nullptr);
    EXPECT_EQ(edit->phase, inspector::PropertyEditPhase::Commit);
}

TEST(EditorInspectorContract, ContinuousFloat3ReleaseInsideEmitsSingleCommit) {
    dgui::test::ImGuiContextGuard guard(360.0F, 280.0F);
    InspectorFixture fixture;
    auto fixtureInitialized = fixture.Initialize();
    ASSERT_TRUE(fixtureInitialized.IsOk()) << fixtureInitialized.GetError().Message();
    dgui::Runtime runtime;
    constexpr std::array rows{
        inspector::RowModel{inspector::Float3RowModel{
            .key = UiKey{24}, .label = "Position", .value = {1.0F, 2.0F, 3.0F}, .editing = true}},
    };
    const std::array sections{inspector::SectionModel{
        .key = UiKey{20},
        .title = "TRANSFORM",
        .bodySurfaceHeight = 23.0F,
        .rows = rows,
    }};
    const inspector::Model model{
        .identity = {.name = "Delete Root", .typeLabel = "Scene Entity", .status = "Editable"},
        .sections = sections,
    };
    ASSERT_TRUE(DrawInspector(runtime, fixture, model).IsOk());
    dgui::test::QueueMousePosition(155, 134);
    ASSERT_TRUE(DrawInspector(runtime, fixture, model).IsOk());
    dgui::test::QueuePrimaryMouseButton(true);
    ASSERT_TRUE(DrawInspector(runtime, fixture, model).IsOk());
    dgui::test::QueueMousePosition(175, 134);
    ASSERT_TRUE(DrawInspector(runtime, fixture, model).IsOk());
    dgui::test::QueuePrimaryMouseButton(false);
    auto drawn = DrawInspector(runtime, fixture, model);

    ASSERT_TRUE(drawn.IsOk()) << drawn.GetError().Message();
    EXPECT_TRUE(drawn.Unwrap().owner.pointerInsideControl);
    std::size_t commits = 0;
    std::size_t cancels = 0;
    for (const auto& intent : drawn.Unwrap().intents) {
        const auto* edit = std::get_if<inspector::EditPropertyIntent>(&intent);
        if (edit == nullptr) {
            continue;
        }
        if (edit->phase == inspector::PropertyEditPhase::Commit) {
            ++commits;
        }
        if (edit->phase == inspector::PropertyEditPhase::Cancel) {
            ++cancels;
        }
    }
    EXPECT_EQ(commits, 1U);
    EXPECT_EQ(cancels, 0U);
}

TEST(EditorInspectorContract, ContinuousReleaseWithoutEditingDoesNotCommit) {
    dgui::test::ImGuiContextGuard guard(360.0F, 280.0F);
    InspectorFixture fixture;
    auto fixtureInitialized = fixture.Initialize();
    ASSERT_TRUE(fixtureInitialized.IsOk()) << fixtureInitialized.GetError().Message();
    dgui::Runtime runtime;
    constexpr std::array rows{
        inspector::RowModel{inspector::Float3RowModel{
            .key = UiKey{24}, .label = "Position", .value = {1.0F, 2.0F, 3.0F}}},
    };
    const std::array sections{inspector::SectionModel{
        .key = UiKey{20},
        .title = "TRANSFORM",
        .bodySurfaceHeight = 23.0F,
        .rows = rows,
    }};
    const inspector::Model model{
        .identity = {.name = "Delete Root", .typeLabel = "Scene Entity", .status = "Editable"},
        .sections = sections,
    };
    dgui::InputState input{};
    input.primaryPointerReleased = true;
    input.pointerPosition = {.x = 180.0F, .y = 130.0F};

    auto drawn =
        DrawInspector(runtime, fixture, model,
                      {.min = {.x = 10.0F, .y = 10.0F}, .max = {.x = 330.0F, .y = 240.0F}}, input);

    ASSERT_TRUE(drawn.IsOk()) << drawn.GetError().Message();
    for (const auto& intent : drawn.Unwrap().intents) {
        const auto* edit = std::get_if<inspector::EditPropertyIntent>(&intent);
        if (edit != nullptr) {
            EXPECT_NE(edit->phase, inspector::PropertyEditPhase::Commit);
            EXPECT_NE(edit->phase, inspector::PropertyEditPhase::Cancel);
        }
    }
}

TEST(EditorInspectorContract, SkipsTransientEmptySectionsViewportAtHighScale) {
    dgui::test::ImGuiContextGuard guard(360.0F, 280.0F);
    InspectorFixture fixture;
    auto fixtureInitialized = fixture.Initialize(1.5F);
    ASSERT_TRUE(fixtureInitialized.IsOk()) << fixtureInitialized.GetError().Message();
    dgui::Runtime runtime;
    constexpr std::array rows{
        inspector::RowModel{inspector::TextRowModel{.label = "Value", .value = "1"}},
    };
    const std::array sections{inspector::SectionModel{
        .key = UiKey{10}, .title = "TRANSFORM", .bodySurfaceHeight = 27.0F, .rows = rows}};
    const inspector::Model model{
        .identity = {.name = "Entity", .typeLabel = "Actor", .status = "Static"},
        .sections = sections,
    };

    auto drawn = DrawInspector(runtime, fixture, model,
                               {.min = {.x = 10.0F, .y = 10.0F}, .max = {.x = 330.0F, .y = 100.0F}},
                               std::nullopt, 1.5F);

    ASSERT_TRUE(drawn.IsOk()) << drawn.GetError().Message();
    EXPECT_TRUE(drawn.Unwrap().intents.empty());
}

TEST(EditorInspectorInteraction, ReturnsOwningSectionIntentWithoutMutatingModel) {
    dgui::test::ImGuiContextGuard guard(360.0F, 280.0F);
    InspectorFixture fixture;
    auto fixtureInitialized = fixture.Initialize();
    ASSERT_TRUE(fixtureInitialized.IsOk()) << fixtureInitialized.GetError().Message();
    dgui::Runtime runtime;
    constexpr std::array rows{
        inspector::RowModel{inspector::TextRowModel{.label = "Value", .value = "1"}},
    };
    const std::array sections{
        inspector::SectionModel{
            .key = UiKey{10}, .title = "TRANSFORM", .bodySurfaceHeight = 27.0F, .rows = rows},
    };
    const inspector::Model model{
        .identity = {.name = "Entity", .typeLabel = "Actor", .status = "Static"},
        .sections = sections,
    };

    ASSERT_TRUE(DrawInspector(runtime, fixture, model).IsOk());
    dgui::test::QueueMousePosition(100.0F, 102.0F);
    dgui::test::QueuePrimaryMouseButton(true);
    ASSERT_TRUE(DrawInspector(runtime, fixture, model).IsOk());
    dgui::test::QueueMousePosition(100.0F, 102.0F);
    dgui::test::QueuePrimaryMouseButton(false);
    auto released = DrawInspector(runtime, fixture, model);

    ASSERT_TRUE(released.IsOk()) << released.GetError().Message();
    ASSERT_EQ(released.Unwrap().intents.size(), 1U);
    const auto* expanded =
        std::get_if<inspector::SetSectionExpandedIntent>(&released.Unwrap().intents[0]);
    ASSERT_NE(expanded, nullptr);
    EXPECT_EQ(expanded->key, UiKey{10});
    EXPECT_FALSE(expanded->expanded);
    EXPECT_TRUE(model.sections[0].expanded);
}

TEST(EditorInspectorInteraction, ReturnsClampedScrollIntentWithoutMutatingModel) {
    dgui::test::ImGuiContextGuard guard(360.0F, 280.0F);
    InspectorFixture fixture;
    auto fixtureInitialized = fixture.Initialize();
    ASSERT_TRUE(fixtureInitialized.IsOk()) << fixtureInitialized.GetError().Message();
    dgui::Runtime runtime;
    constexpr std::array rows{
        inspector::RowModel{inspector::BoolRowModel{.label = "One"}},
        inspector::RowModel{inspector::BoolRowModel{.label = "Two"}},
        inspector::RowModel{inspector::BoolRowModel{.label = "Three"}},
        inspector::RowModel{inspector::BoolRowModel{.label = "Four"}},
        inspector::RowModel{inspector::BoolRowModel{.label = "Five"}},
        inspector::RowModel{inspector::BoolRowModel{.label = "Six"}},
    };
    const std::array sections{
        inspector::SectionModel{
            .key = UiKey{11}, .title = "RENDERING", .bodySurfaceHeight = 138.0F, .rows = rows},
    };
    const inspector::Model model{
        .identity = {.name = "Entity", .typeLabel = "Actor", .status = "Static"},
        .sections = sections,
    };

    // Wheel routing uses the native window/popup ownership as well as the domain input snapshot.
    ASSERT_TRUE(DrawInspector(runtime, fixture, model).IsOk());
    dgui::test::QueueMousePosition(100.0F, 110.0F);
    ASSERT_TRUE(DrawInspector(runtime, fixture, model).IsOk());
    auto scrolled =
        DrawInspector(runtime, fixture, model,
                      {.min = {.x = 10.0F, .y = 10.0F}, .max = {.x = 330.0F, .y = 150.0F}},
                      dgui::InputState{.pointerPosition = {.x = 100.0F, .y = 110.0F},
                                       .scrollDelta = {.x = 0.0F, .y = -1.0F}});

    ASSERT_TRUE(scrolled.IsOk()) << scrolled.GetError().Message();
    ASSERT_EQ(scrolled.Unwrap().intents.size(), 1U);
    const auto* scroll = std::get_if<inspector::SetScrollIntent>(&scrolled.Unwrap().intents[0]);
    ASSERT_NE(scroll, nullptr);
    EXPECT_FLOAT_EQ(scroll->offset, 34.0F);
    EXPECT_FLOAT_EQ(model.scrollOffset, 0.0F);
}

} // namespace duct::editor::test
