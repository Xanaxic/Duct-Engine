#include "tests/shared/ui_draw_test_support.h"
#include "tests/unit/dgui/dgui_test_frame.h"

#include "engine/ui/editor_widgets/duct_inspector_section_header.h"
#include "engine/ui/ui_theme/ui_theme.h"
#include "tests/support/ui_layout_scale_test_support.h"

#include <gtest/gtest.h>

#include <array>
#include <cstddef>
#include <utility>

namespace {

struct InspectorHeaderFixture : duct::tests::ui_draw::Context {
    duct::ui_theme::FontBinding font;

    auto Initialize() -> duct::Result<void> {
        DUCT_TRY(duct::tests::ui_draw::Context::Initialize());
        const auto* current = theme.Current();
        font = current->fonts[static_cast<std::size_t>(duct::ui_theme::FontRole::PanelTitle)];
        return duct::Result<void>::Ok();
    }
};

[[nodiscard]] auto MakeDesc(const InspectorHeaderFixture& fixture)
    -> duct::editor_widgets::InspectorSectionHeaderDesc {
    return {
        .id = {.value = "test.inspector.transform"},
        .rect = {.min = {.x = 10.0F, .y = 20.0F}, .max = {.x = 310.0F, .y = 47.0F}},
        .interactionClip = {.min = {.x = 10.0F, .y = 20.0F}, .max = {.x = 310.0F, .y = 180.0F}},
        .label = "TRANSFORM",
        .font = fixture.font,
        .style = {.surface = 0xFF202020U,
                  .surfaceHovered = 0xFF282828U,
                  .surfacePressed = 0xFF181818U,
                  .shadow = 0x2C000000U,
                  .border = 0xFF404040U,
                  .accent = 0xFF0080FFU,
                  .text = 0xFFB0B0B0U,
                  .textMuted = 0xFF707070U},
        .uiScale = duct::test::MakeLayoutScale(),
    };
}

[[nodiscard]] auto DrawHeader(duct::dgui::Runtime& runtime, InspectorHeaderFixture& fixture,
                              const duct::editor_widgets::InspectorSectionHeaderDesc& desc)
    -> duct::Result<duct::editor_widgets::InspectorSectionHeaderResult> {
    duct::dgui::test::ImGuiWindowScope window{"inspector header", 340.0F, 200.0F};
    auto frameResult = duct::dgui::test::BeginFrame(runtime, fixture.ui);
    if (frameResult.IsErr()) {
        return duct::Result<duct::editor_widgets::InspectorSectionHeaderResult>::Err(
            std::move(frameResult).TakeError());
    }
    auto frame = std::move(frameResult).Unwrap();
    auto canvasResult = duct::dgui::Canvas::Create(frame);
    if (canvasResult.IsErr()) {
        return duct::Result<duct::editor_widgets::InspectorSectionHeaderResult>::Err(
            std::move(canvasResult).TakeError());
    }
    auto canvas = std::move(canvasResult).Unwrap();
    auto result = duct::editor_widgets::DrawInspectorSectionHeader(canvas, desc);
    auto ended = frame.End();
    if (result.IsErr()) {
        return result;
    }
    if (ended.IsErr()) {
        return duct::Result<duct::editor_widgets::InspectorSectionHeaderResult>::Err(
            std::move(ended).TakeError());
    }
    return result;
}

} // namespace

TEST(DuctInspectorSectionHeader, AcceptsFiniteZeroWidthGeometryWithoutDrawing) {
    InspectorHeaderFixture fixture;
    auto fixtureInitialized = fixture.Initialize();
    ASSERT_TRUE(fixtureInitialized.IsOk()) << fixtureInitialized.GetError().Message();
    auto desc = MakeDesc(fixture);
    desc.rect.max.x = desc.rect.min.x;
    duct::dgui::Canvas inactiveCanvas;

    const auto result = duct::editor_widgets::DrawInspectorSectionHeader(inactiveCanvas, desc);

    ASSERT_TRUE(result.IsOk()) << result.GetError().Message();
    EXPECT_FALSE(result.Unwrap().hovered);
    EXPECT_FALSE(result.Unwrap().active);
    EXPECT_FALSE(result.Unwrap().toggleRequested);
}

TEST(DuctInspectorSectionHeader, RejectsReversedGeometryBeforeDrawing) {
    InspectorHeaderFixture fixture;
    auto fixtureInitialized = fixture.Initialize();
    ASSERT_TRUE(fixtureInitialized.IsOk()) << fixtureInitialized.GetError().Message();
    auto desc = MakeDesc(fixture);
    desc.rect.max.x = desc.rect.min.x - 1.0F;
    duct::dgui::Canvas inactiveCanvas;

    const auto result = duct::editor_widgets::DrawInspectorSectionHeader(inactiveCanvas, desc);

    EXPECT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError().Code(), duct::ErrorCode::InvalidData);
}

TEST(DuctInspectorSectionHeader, ReturnsToggleIntentWithoutOwningExpandedState) {
    duct::dgui::test::ImGuiContextGuard guard(340.0F, 200.0F);
    InspectorHeaderFixture fixture;
    auto fixtureInitialized = fixture.Initialize();
    ASSERT_TRUE(fixtureInitialized.IsOk()) << fixtureInitialized.GetError().Message();
    duct::dgui::Runtime runtime;

    const auto desc = MakeDesc(fixture);
    ASSERT_TRUE(DrawHeader(runtime, fixture, desc).IsOk());
    duct::dgui::test::QueueMousePosition(60.0F, 34.0F);
    duct::dgui::test::QueuePrimaryMouseButton(true);
    ASSERT_TRUE(DrawHeader(runtime, fixture, desc).IsOk());
    duct::dgui::test::QueueMousePosition(60.0F, 34.0F);
    duct::dgui::test::QueuePrimaryMouseButton(false);
    auto released = DrawHeader(runtime, fixture, desc);

    ASSERT_TRUE(released.IsOk()) << released.GetError().Message();
    EXPECT_TRUE(released.Unwrap().toggleRequested);
}

TEST(DuctInspectorSectionHeader, TouchingInteractionClipDoesNotSubmitAnEmptyHitTarget) {
    duct::dgui::test::ImGuiContextGuard guard(340.0F, 200.0F);
    InspectorHeaderFixture fixture;
    auto fixtureInitialized = fixture.Initialize();
    ASSERT_TRUE(fixtureInitialized.IsOk()) << fixtureInitialized.GetError().Message();
    duct::dgui::Runtime runtime;
    auto desc = MakeDesc(fixture);
    desc.interactionClip.min.y = desc.rect.max.y;

    const auto result = DrawHeader(runtime, fixture, desc);

    ASSERT_TRUE(result.IsOk()) << result.GetError().Message();
    EXPECT_FALSE(result.Unwrap().hovered);
    EXPECT_FALSE(result.Unwrap().active);
    EXPECT_FALSE(result.Unwrap().toggleRequested);
}
