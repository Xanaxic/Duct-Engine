#include "tests/shared/ui_draw_test_support.h"
#include "tests/unit/dgui/dgui_test_frame.h"

#include "engine/ui/dgui/dgui_layout.h"
#include "engine/ui/editor_surfaces/editor_scene_viewport_pane_surface.h"
#include "tests/support/ui_layout_scale_test_support.h"

#include <gtest/gtest.h>

#include <array>
#include <cstddef>
#include <utility>

namespace {

using namespace duct::editor;

constexpr std::array kCells{
    ::duct::editor::scene_viewport::CellModel{"perspective", "Perspective"},
    ::duct::editor::scene_viewport::CellModel{"top", "Top"},
    ::duct::editor::scene_viewport::CellModel{"front", "Front"},
    ::duct::editor::scene_viewport::CellModel{"right", "Right"},
};
constexpr std::array<std::string_view, 3> kStats{"1920 × 1080", "Camera 0, 2, -6", "FOV 90.0°"};

auto ValidDesc() -> ::duct::editor::scene_viewport::PaneDesc {
    return {
        .contentRect = {.min = {.x = 20.0F, .y = 30.0F}, .max = {.x = 820.0F, .y = 630.0F}},
        .mode = ::duct::editor::scene_viewport::PaneMode::Product,
        .model = {.cells = kCells,
                  .activeCellId = "perspective",
                  .stats = kStats,
                  .toolLabel = "Select",
                  .coordinateSummary = "CAMERA · PERSPECTIVE"},
        .fonts = {.body = {.handle = {.slot = 1, .generation = 1}, .sizePx = 11.0F}},
        .textures = {{{.state = ::duct::editor::scene_viewport::TextureState::Unavailable,
                       .unavailableReason = "Viewport output is not ready"}}},
        .uiScale = duct::test::MakeLayoutScale(),
    };
}

auto ValidPreviewDesc() -> ::duct::editor::scene_viewport::PaneDesc {
    auto desc = ValidDesc();
    desc.textures[0] = {.state = ::duct::editor::scene_viewport::TextureState::Valid,
                        .texture = {.index = 7, .generation = 2}};
    return desc;
}

TEST(EditorSceneViewportPaneSurface, ProductModeRequiresExplicitTextureState) {
    auto desc = ValidDesc();
    EXPECT_TRUE(::duct::editor::scene_viewport::ValidatePane(desc).IsOk());

    desc.textures[0].unavailableReason = {};
    EXPECT_TRUE(::duct::editor::scene_viewport::ValidatePane(desc).IsErr());

    desc = ValidPreviewDesc();
    EXPECT_TRUE(::duct::editor::scene_viewport::ValidatePane(desc).IsOk());

    desc.textures[0].unavailableReason = "stale failure";
    EXPECT_TRUE(::duct::editor::scene_viewport::ValidatePane(desc).IsErr());
}

TEST(EditorSceneViewportPaneSurface, GeometryCarriesDpiAndImageInteraction) {
    duct::dgui::test::ImGuiContextGuard native{900, 700};
    duct::dgui::test::ImGuiWindowScope window{"viewport geometry", 900, 700};
    const auto desc = ValidDesc();
    auto geometry = ::duct::editor::scene_viewport::BuildPaneGeometry(desc);

    ASSERT_TRUE(geometry.IsOk()) << geometry.GetError().Message();
    EXPECT_FLOAT_EQ(geometry.Unwrap().geometry.dpiScale, 1.0F);
    EXPECT_FALSE(geometry.Unwrap().geometry.paneFocused);
    EXPECT_FALSE(geometry.Unwrap().geometry.imageFocused);
    EXPECT_FALSE(geometry.Unwrap().geometry.imageHovered);
    EXPECT_FLOAT_EQ(geometry.Unwrap().geometry.imageRect.Width(), 800.0F);
    EXPECT_FLOAT_EQ(geometry.Unwrap().geometry.imageRect.Height(), 600.0F);
}

TEST(EditorSceneViewportPaneSurface, PaneHoverFollowsTheScreenSpacePointer) {
    duct::dgui::test::ImGuiContextGuard native{900, 700};
    duct::dgui::test::ImGuiWindowScope window{"viewport geometry", 900, 700};
    auto desc = ValidDesc();
    desc.input.pointerPosition = {.x = 400.0F, .y = 300.0F};

    auto inside = ::duct::editor::scene_viewport::BuildPaneGeometry(desc);
    ASSERT_TRUE(inside.IsOk()) << inside.GetError().Message();
    EXPECT_TRUE(inside.Unwrap().geometry.paneHovered);
    EXPECT_TRUE(inside.Unwrap().geometry.imageHovered);

    desc.input.pointerPosition = {.x = 900.0F, .y = 300.0F};
    auto outside = ::duct::editor::scene_viewport::BuildPaneGeometry(desc);
    ASSERT_TRUE(outside.IsOk()) << outside.GetError().Message();
    EXPECT_FALSE(outside.Unwrap().geometry.paneHovered);
}

TEST(EditorSceneViewportPaneSurface, OccludedPointerDoesNotHoverPaneOrCells) {
    duct::dgui::test::ImGuiContextGuard native{900, 700};
    duct::dgui::test::ImGuiWindowScope window{"viewport geometry", 900, 700};
    auto desc = ValidDesc();
    desc.model.layoutMode = scene_viewport::LayoutMode::Four;
    desc.textures.fill(desc.textures[0]);
    desc.input.pointerPosition = {100.0F, 100.0F};
    desc.input.pointerHoverAllowed = false;

    auto geometry = scene_viewport::BuildPaneGeometry(desc);
    ASSERT_TRUE(geometry.IsOk()) << geometry.GetError().Message();
    EXPECT_FALSE(geometry.Unwrap().geometry.paneHovered);
    EXPECT_FALSE(geometry.Unwrap().geometry.imageHovered);
    ASSERT_EQ(geometry.Unwrap().viewCount, 4U);
    for (const auto& cell : geometry.Unwrap().cells) {
        EXPECT_FALSE(cell.paneHovered);
        EXPECT_FALSE(cell.imageHovered);
    }
}

TEST(EditorSceneViewportPaneSurface, VisualHarnessAcceptsTexturelessPreviewContract) {
    auto desc = ValidDesc();
    desc.mode = ::duct::editor::scene_viewport::PaneMode::VisualHarness;
    desc.textures[0].unavailableReason = {};

    EXPECT_TRUE(::duct::editor::scene_viewport::ValidatePane(desc).IsOk());
}

TEST(EditorSceneViewportPaneSurface, EmptyImageInteractionUsesThePaneContentRect) {
    duct::dgui::test::ImGuiContextGuard native{900, 700};
    duct::dgui::test::ImGuiWindowScope window{"viewport geometry", 900, 700};
    const auto desc = ValidDesc();
    auto geometry = ::duct::editor::scene_viewport::BuildPaneGeometry(desc);
    ASSERT_TRUE(geometry.IsOk()) << geometry.GetError().Message();
    EXPECT_FLOAT_EQ(geometry.Unwrap().geometry.imageRect.min.x, desc.contentRect.min.x);
    EXPECT_FLOAT_EQ(geometry.Unwrap().geometry.imageRect.min.y, desc.contentRect.min.y);
    EXPECT_FLOAT_EQ(geometry.Unwrap().geometry.imageRect.max.x, desc.contentRect.max.x);
    EXPECT_FLOAT_EQ(geometry.Unwrap().geometry.imageRect.max.y, desc.contentRect.max.y);
}

TEST(EditorSceneViewportPaneSurface, OverlayRequiresADguiContext) {
    class UnusedOverlay final : public ::duct::editor::scene_viewport::IOverlay {
      public:
        auto Draw(duct::dgui::Canvas&, const duct::dgui::Context&,
                  const ::duct::editor::scene_viewport::OverlayFrame&)
            -> duct::Result<::duct::editor::scene_viewport::OverlayResult> override {
            return duct::Result<::duct::editor::scene_viewport::OverlayResult>::Ok({});
        }
    };

    UnusedOverlay overlay;
    auto desc = ValidDesc();
    desc.overlay = &overlay;

    auto result = ::duct::editor::scene_viewport::ValidatePane(desc);

    ASSERT_TRUE(result.IsErr());
    EXPECT_NE(result.GetError().Message().find("DGUI context"), std::string_view::npos);
}

TEST(EditorSceneViewportPaneSurface, PresetsPartitionImagesAndHoverOnlyTheSecondCell) {
    duct::dgui::test::ImGuiContextGuard native{900, 700};
    duct::dgui::test::ImGuiWindowScope window{"viewport geometry", 900, 700};
    using scene_viewport::LayoutMode;
    struct Expected {
        LayoutMode mode;
        std::size_t count;
        float firstWidth;
        float firstHeight;
        float secondWidth;
        float secondHeight;
    };
    constexpr std::array cases{
        Expected{LayoutMode::Single, 1, 800, 600, 0, 0},
        Expected{LayoutMode::TwoColumns, 2, 399, 600, 399, 600},
        Expected{LayoutMode::TwoRows, 2, 800, 299, 800, 299},
        Expected{LayoutMode::Three, 3, 399, 600, 399, 299},
        Expected{LayoutMode::Four, 4, 399, 299, 399, 299},
    };
    for (const auto& expected : cases) {
        SCOPED_TRACE(static_cast<int>(expected.mode));
        auto desc = ValidDesc();
        desc.mode = scene_viewport::PaneMode::VisualHarness;
        desc.model.layoutMode = expected.mode;
        auto built = scene_viewport::BuildPaneGeometry(desc);
        ASSERT_TRUE(built.IsOk()) << built.GetError().Message();
        const auto& layout = built.Unwrap();
        ASSERT_EQ(layout.viewCount, expected.count);
        EXPECT_FLOAT_EQ(layout.cells[0].imageRect.Width(), expected.firstWidth);
        EXPECT_FLOAT_EQ(layout.cells[0].imageRect.Height(), expected.firstHeight);
        if (expected.count > 1) {
            const auto& second = layout.cells[1].imageRect;
            EXPECT_FLOAT_EQ(second.Width(), expected.secondWidth);
            EXPECT_FLOAT_EQ(second.Height(), expected.secondHeight);
            desc.input.pointerPosition = {(second.min.x + second.max.x) * 0.5F,
                                          (second.min.y + second.max.y) * 0.5F};
            auto hovered = scene_viewport::BuildPaneGeometry(desc);
            ASSERT_TRUE(hovered.IsOk());
            for (std::size_t slot = 0; slot < expected.count; ++slot) {
                EXPECT_EQ(hovered.Unwrap().cells[slot].imageHovered, slot == 1);
            }
        }
        for (std::size_t slot = expected.count; slot < 4; ++slot) {
            EXPECT_FLOAT_EQ(layout.cells[slot].imageRect.Width(), 0);
        }
        if (expected.mode == LayoutMode::Three) {
            EXPECT_FLOAT_EQ(layout.cells[2].imageRect.min.x, layout.cells[1].imageRect.min.x);
            EXPECT_GT(layout.cells[2].imageRect.min.y, layout.cells[1].imageRect.max.y);
        }
    }
}

class RecordingViewportOverlay final : public ::duct::editor::scene_viewport::IOverlay {
  public:
    int drawCount = 0;
    duct::dgui::Rect lastImageRect{};
    bool lastInteractionEnabled = false;
    bool lastActivationAllowed = false;
    ::duct::editor::scene_viewport::OverlayResult result{};

    auto Draw(duct::dgui::Canvas&, const duct::dgui::Context&,
              const ::duct::editor::scene_viewport::OverlayFrame& frame)
        -> duct::Result<::duct::editor::scene_viewport::OverlayResult> override {
        ++drawCount;
        lastImageRect = frame.imageRect;
        lastInteractionEnabled = frame.interactionEnabled;
        lastActivationAllowed = frame.activationAllowed;
        return duct::Result<::duct::editor::scene_viewport::OverlayResult>::Ok(result);
    }
};

class FailingViewportOverlay final : public ::duct::editor::scene_viewport::IOverlay {
  public:
    auto Draw(duct::dgui::Canvas&, const duct::dgui::Context&,
              const ::duct::editor::scene_viewport::OverlayFrame&)
        -> duct::Result<::duct::editor::scene_viewport::OverlayResult> override {
        return duct::Result<::duct::editor::scene_viewport::OverlayResult>::Err(
            duct::ErrorCode::InvalidState, "viewport overlay failed", duct::ErrorSubsystem::Editor);
    }
};

class EditorSceneViewportPaneSurfaceTest : public ::testing::Test {
  protected:
    void SetUp() override {
        auto initialized = draw_.Initialize();
        ASSERT_TRUE(initialized.IsOk()) << initialized.GetError().Message();
    }

    duct::dgui::test::ImGuiContextGuard imguiGuard_{900.0F, 700.0F};
    duct::tests::ui_draw::Context draw_;
};

TEST_F(EditorSceneViewportPaneSurfaceTest, OverlayDrawsDuringThePanePass) {
    duct::dgui::test::ImGuiWindowScope window{"viewport-pane-overlay", 900.0F, 700.0F};
    duct::dgui::Runtime runtime;
    auto frameResult = duct::dgui::test::BeginFrame(runtime, draw_.ui);
    ASSERT_TRUE(frameResult.IsOk()) << frameResult.GetError().Message();
    auto frame = std::move(frameResult).Unwrap();
    auto canvasResult = duct::dgui::Canvas::Create(frame);
    ASSERT_TRUE(canvasResult.IsOk()) << canvasResult.GetError().Message();
    auto canvas = std::move(canvasResult).Unwrap();

    RecordingViewportOverlay overlay;
    auto desc = ValidDesc();
    desc.input.pointerPosition = {.x = 740.0F, .y = 45.0F};
    desc.context = &frame.Context();
    desc.overlay = &overlay;
    auto drawn = ::duct::editor::scene_viewport::DrawPane(canvas, desc);
    auto ended = frame.End();
    ASSERT_TRUE(drawn.IsOk()) << drawn.GetError().Message();
    EXPECT_TRUE(ended.IsOk()) << ended.GetError().Message();
    EXPECT_EQ(overlay.drawCount, 1);
    EXPECT_FLOAT_EQ(overlay.lastImageRect.min.x, desc.contentRect.min.x);
    EXPECT_FLOAT_EQ(overlay.lastImageRect.min.y, desc.contentRect.min.y);
    EXPECT_FLOAT_EQ(overlay.lastImageRect.max.x, desc.contentRect.max.x);
    EXPECT_FLOAT_EQ(overlay.lastImageRect.max.y, desc.contentRect.max.y);
    EXPECT_EQ(overlay.lastInteractionEnabled, desc.interactionEnabled);
    EXPECT_FALSE(drawn.Unwrap().scenePreviewAvailable[0]);
    EXPECT_FALSE(drawn.Unwrap().chromePointerClaimed);
    EXPECT_FALSE(drawn.Unwrap().overlayClaims[0].pointerHovered);
    EXPECT_FALSE(drawn.Unwrap().overlayClaims[0].pointerActive);
}

TEST_F(EditorSceneViewportPaneSurfaceTest, OverlayFailureStillClosesClip) {
    duct::dgui::test::ImGuiWindowScope window{"viewport-pane-overlay-failure", 900.0F, 700.0F};
    duct::dgui::Runtime runtime;
    auto frameResult = duct::dgui::test::BeginFrame(runtime, draw_.ui);
    ASSERT_TRUE(frameResult.IsOk()) << frameResult.GetError().Message();
    auto frame = std::move(frameResult).Unwrap();
    auto canvasResult = duct::dgui::Canvas::Create(frame);
    ASSERT_TRUE(canvasResult.IsOk()) << canvasResult.GetError().Message();
    auto canvas = std::move(canvasResult).Unwrap();

    FailingViewportOverlay overlay;
    auto desc = ValidDesc();
    desc.context = &frame.Context();
    desc.overlay = &overlay;
    auto drawn = ::duct::editor::scene_viewport::DrawPane(canvas, desc);
    auto ended = frame.End();
    ASSERT_TRUE(drawn.IsErr());
    EXPECT_NE(drawn.GetError().Message().find("viewport overlay failed"), std::string_view::npos);
    EXPECT_TRUE(drawn.GetError().RelatedErrors().empty());
    EXPECT_TRUE(ended.IsOk()) << ended.GetError().Message();
}

TEST_F(EditorSceneViewportPaneSurfaceTest, OwnedPointerInsideValidPreviewAllowsActivation) {
    duct::dgui::test::ImGuiWindowScope window{"viewport-pane-activation-owned", 900.0F, 700.0F};
    duct::dgui::Runtime runtime;
    auto frameResult = duct::dgui::test::BeginFrame(runtime, draw_.ui);
    ASSERT_TRUE(frameResult.IsOk()) << frameResult.GetError().Message();
    auto frame = std::move(frameResult).Unwrap();
    auto canvasResult = duct::dgui::Canvas::Create(frame);
    ASSERT_TRUE(canvasResult.IsOk()) << canvasResult.GetError().Message();
    auto canvas = std::move(canvasResult).Unwrap();

    RecordingViewportOverlay overlay;
    auto desc = ValidPreviewDesc();
    desc.input.pointerPosition = {.x = 400.0F, .y = 300.0F};
    desc.context = &frame.Context();
    desc.overlay = &overlay;
    desc.focused = true;
    auto drawn = ::duct::editor::scene_viewport::DrawPane(canvas, desc);
    ASSERT_TRUE(drawn.IsOk()) << drawn.GetError().Message();
    EXPECT_TRUE(overlay.lastActivationAllowed);
    EXPECT_TRUE(frame.End().IsOk());
}

TEST_F(EditorSceneViewportPaneSurfaceTest, PointerActivationDoesNotRequirePublishedFocus) {
    duct::dgui::test::ImGuiWindowScope window{"viewport-pane-activation-unowned", 900.0F, 700.0F};
    duct::dgui::Runtime runtime;
    auto frameResult = duct::dgui::test::BeginFrame(runtime, draw_.ui);
    ASSERT_TRUE(frameResult.IsOk()) << frameResult.GetError().Message();
    auto frame = std::move(frameResult).Unwrap();
    auto canvasResult = duct::dgui::Canvas::Create(frame);
    ASSERT_TRUE(canvasResult.IsOk()) << canvasResult.GetError().Message();
    auto canvas = std::move(canvasResult).Unwrap();

    RecordingViewportOverlay overlay;
    auto desc = ValidPreviewDesc();
    desc.input.pointerPosition = {.x = 400.0F, .y = 300.0F};
    desc.context = &frame.Context();
    desc.overlay = &overlay;
    auto drawn = ::duct::editor::scene_viewport::DrawPane(canvas, desc);
    ASSERT_TRUE(drawn.IsOk()) << drawn.GetError().Message();
    EXPECT_TRUE(overlay.lastActivationAllowed);
    EXPECT_TRUE(frame.End().IsOk());
}

TEST_F(EditorSceneViewportPaneSurfaceTest, ChromePointerCannotActivateTheOverlay) {
    duct::dgui::test::ImGuiWindowScope window{"viewport-pane-activation-chrome", 900.0F, 700.0F};
    duct::dgui::Runtime runtime;
    auto frameResult = duct::dgui::test::BeginFrame(runtime, draw_.ui);
    ASSERT_TRUE(frameResult.IsOk()) << frameResult.GetError().Message();
    auto frame = std::move(frameResult).Unwrap();
    auto canvasResult = duct::dgui::Canvas::Create(frame);
    ASSERT_TRUE(canvasResult.IsOk()) << canvasResult.GetError().Message();
    auto canvas = std::move(canvasResult).Unwrap();

    RecordingViewportOverlay overlay;
    auto desc = ValidPreviewDesc();
    desc.input.pointerPosition = {.x = desc.contentRect.max.x - 30.0F,
                                  .y = desc.contentRect.min.y + 17.0F};
    desc.context = &frame.Context();
    desc.overlay = &overlay;
    desc.focused = true;
    auto drawn = ::duct::editor::scene_viewport::DrawPane(canvas, desc);
    ASSERT_TRUE(drawn.IsOk()) << drawn.GetError().Message();
    EXPECT_FALSE(overlay.lastActivationAllowed);
    EXPECT_TRUE(drawn.Unwrap().chromePointerClaimed);
    EXPECT_TRUE(duct::dgui::ContainsPoint(drawn.Unwrap().cells[0].chromeRects[0],
                                          desc.input.pointerPosition));
    EXPECT_TRUE(frame.End().IsOk());
}

TEST_F(EditorSceneViewportPaneSurfaceTest, OverlayClaimPropagatesToThePaneResult) {
    duct::dgui::test::ImGuiWindowScope window{"viewport-pane-claim", 900.0F, 700.0F};
    duct::dgui::Runtime runtime;
    auto frameResult = duct::dgui::test::BeginFrame(runtime, draw_.ui);
    ASSERT_TRUE(frameResult.IsOk()) << frameResult.GetError().Message();
    auto frame = std::move(frameResult).Unwrap();
    auto canvasResult = duct::dgui::Canvas::Create(frame);
    ASSERT_TRUE(canvasResult.IsOk()) << canvasResult.GetError().Message();
    auto canvas = std::move(canvasResult).Unwrap();

    RecordingViewportOverlay overlay;
    overlay.result = {.pointerHovered = true, .pointerActive = true};
    auto desc = ValidDesc();
    desc.input.pointerPosition = {.x = 740.0F, .y = 45.0F};
    desc.context = &frame.Context();
    desc.overlay = &overlay;
    auto drawn = ::duct::editor::scene_viewport::DrawPane(canvas, desc);
    ASSERT_TRUE(drawn.IsOk()) << drawn.GetError().Message();
    EXPECT_TRUE(drawn.Unwrap().overlayClaims[0].pointerHovered);
    EXPECT_TRUE(drawn.Unwrap().overlayClaims[0].pointerActive);
    EXPECT_TRUE(frame.End().IsOk());
}

TEST_F(EditorSceneViewportPaneSurfaceTest, HarnessPreviewReportsLayoutChrome) {
    duct::dgui::test::ImGuiWindowScope window{"viewport-pane-chrome", 900.0F, 700.0F};
    duct::dgui::Runtime runtime;
    auto frameResult = duct::dgui::test::BeginFrame(runtime, draw_.ui);
    ASSERT_TRUE(frameResult.IsOk()) << frameResult.GetError().Message();
    auto frame = std::move(frameResult).Unwrap();
    auto canvasResult = duct::dgui::Canvas::Create(frame);
    ASSERT_TRUE(canvasResult.IsOk()) << canvasResult.GetError().Message();
    auto canvas = std::move(canvasResult).Unwrap();

    RecordingViewportOverlay overlay;
    auto desc = ValidDesc();
    desc.mode = ::duct::editor::scene_viewport::PaneMode::VisualHarness;
    desc.textures[0].unavailableReason = {};
    desc.input.pointerPosition = {.x = desc.contentRect.max.x - 30.0F,
                                  .y = desc.contentRect.min.y + 17.0F};
    desc.context = &frame.Context();
    desc.overlay = &overlay;
    auto drawn = ::duct::editor::scene_viewport::DrawPane(canvas, desc);
    auto ended = frame.End();
    ASSERT_TRUE(drawn.IsOk()) << drawn.GetError().Message();
    EXPECT_TRUE(ended.IsOk()) << ended.GetError().Message();
    EXPECT_EQ(overlay.drawCount, 1);
    EXPECT_TRUE(drawn.Unwrap().chromePointerClaimed);
    EXPECT_FALSE(drawn.Unwrap().scenePreviewAvailable[0]);
}

} // namespace
