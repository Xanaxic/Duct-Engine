#include "tests/unit/dgui/dgui_test_frame.h"

#include "engine/ui/editor_surfaces/editor_scene_viewport_pane_surface.h"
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

using namespace duct::editor;

constexpr std::array kCells{
    ::duct::editor::scene_viewport::CellModel{"perspective", "Perspective"},
    ::duct::editor::scene_viewport::CellModel{"top", "Top"},
    ::duct::editor::scene_viewport::CellModel{"front", "Front"},
    ::duct::editor::scene_viewport::CellModel{"side", "Side"},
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
        .texture = {.state = ::duct::editor::scene_viewport::TextureState::Unavailable,
                    .unavailableReason = "Viewport output is not ready"},
        .uiScale = duct::test::MakeLayoutScale(),
    };
}

auto ValidPreviewDesc() -> ::duct::editor::scene_viewport::PaneDesc {
    auto desc = ValidDesc();
    desc.texture = {.state = ::duct::editor::scene_viewport::TextureState::Valid,
                    .texture = {.index = 7, .generation = 2}};
    return desc;
}

TEST(EditorSceneViewportPaneSurface, ProductModeRequiresExplicitTextureState) {
    auto desc = ValidDesc();
    EXPECT_TRUE(::duct::editor::scene_viewport::ValidatePane(desc).IsOk());

    desc.texture.unavailableReason = {};
    EXPECT_TRUE(::duct::editor::scene_viewport::ValidatePane(desc).IsErr());

    desc = ValidPreviewDesc();
    EXPECT_TRUE(::duct::editor::scene_viewport::ValidatePane(desc).IsOk());

    desc.texture.unavailableReason = "stale failure";
    EXPECT_TRUE(::duct::editor::scene_viewport::ValidatePane(desc).IsErr());
}

TEST(EditorSceneViewportPaneSurface, GeometryCarriesDpiAndImageInteraction) {
    const auto desc = ValidDesc();
    auto geometry = ::duct::editor::scene_viewport::BuildPaneGeometry(desc);

    ASSERT_TRUE(geometry.IsOk()) << geometry.GetError().Message();
    EXPECT_FLOAT_EQ(geometry.Unwrap().dpiScale, 1.0F);
    EXPECT_FALSE(geometry.Unwrap().paneFocused);
    EXPECT_FALSE(geometry.Unwrap().imageFocused);
    EXPECT_FALSE(geometry.Unwrap().imageHovered);
    EXPECT_FLOAT_EQ(geometry.Unwrap().imageRect.Width(), 800.0F);
    EXPECT_FLOAT_EQ(geometry.Unwrap().imageRect.Height(), 600.0F);
}

TEST(EditorSceneViewportPaneSurface, PaneHoverFollowsTheScreenSpacePointer) {
    auto desc = ValidDesc();
    desc.input.pointerPosition = {.x = 400.0F, .y = 300.0F};

    auto inside = ::duct::editor::scene_viewport::BuildPaneGeometry(desc);
    ASSERT_TRUE(inside.IsOk()) << inside.GetError().Message();
    EXPECT_TRUE(inside.Unwrap().paneHovered);
    EXPECT_TRUE(inside.Unwrap().imageHovered);

    desc.input.pointerPosition = {.x = 900.0F, .y = 300.0F};
    auto outside = ::duct::editor::scene_viewport::BuildPaneGeometry(desc);
    ASSERT_TRUE(outside.IsOk()) << outside.GetError().Message();
    EXPECT_FALSE(outside.Unwrap().paneHovered);
}

TEST(EditorSceneViewportPaneSurface, VisualHarnessAcceptsTexturelessPreviewContract) {
    auto desc = ValidDesc();
    desc.mode = ::duct::editor::scene_viewport::PaneMode::VisualHarness;
    desc.texture.unavailableReason = {};

    EXPECT_TRUE(::duct::editor::scene_viewport::ValidatePane(desc).IsOk());
}

TEST(EditorSceneViewportPaneSurface, EmptyImageInteractionUsesThePaneContentRect) {
    const auto desc = ValidDesc();
    auto geometry = ::duct::editor::scene_viewport::BuildPaneGeometry(desc);
    ASSERT_TRUE(geometry.IsOk()) << geometry.GetError().Message();
    EXPECT_FLOAT_EQ(geometry.Unwrap().imageRect.min.x, desc.contentRect.min.x);
    EXPECT_FLOAT_EQ(geometry.Unwrap().imageRect.min.y, desc.contentRect.min.y);
    EXPECT_FLOAT_EQ(geometry.Unwrap().imageRect.max.x, desc.contentRect.max.x);
    EXPECT_FLOAT_EQ(geometry.Unwrap().imageRect.max.y, desc.contentRect.max.y);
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

class PaneFontResolver final : public duct::ui_theme::IFontResolver {
  public:
    auto ResolveFont(const duct::ui_theme::FontSpec& spec)
        -> duct::Result<duct::ui_theme::FontBinding> override {
        return duct::Result<duct::ui_theme::FontBinding>::Ok({
            .handle = {.slot = 1, .generation = 1},
            .sizePx = spec.sizePx,
        });
    }
};

class EditorSceneViewportPaneSurfaceTest : public ::testing::Test {
  protected:
    void SetUp() override {
        auto source = duct::ui_theme::MakeThemeSource(duct::ui_theme::ThemeId::EditorGraphite);
        ASSERT_TRUE(source.IsOk()) << source.GetError().Message();
        auto tokens = duct::ui_theme::ResolveThemeTokens(source.Unwrap(), fonts_, 1.0F, 1.0F);
        ASSERT_TRUE(tokens.IsOk()) << tokens.GetError().Message();
        ASSERT_TRUE(theme_.Apply(tokens.Unwrap()).IsOk());

        std::array<duct::ui_runtime::IconAtlasDesc,
                   duct::ui_runtime::kGeneratedEditorIconAtlasLayouts.size()>
            atlases{};
        for (std::size_t index = 0; index < atlases.size(); ++index) {
            const auto& layout = duct::ui_runtime::kGeneratedEditorIconAtlasLayouts[index];
            atlases[index] = {
                .texture = duct::ui_runtime::UiTextureHandle::Unpack(0x0000000200000001ULL + index),
                .width = layout.width,
                .height = layout.height,
            };
        }
        ASSERT_TRUE(
            icons_.ApplyAtlases(atlases, duct::ui_runtime::GeneratedEditorIconManifest()).IsOk());

        const duct::ui_runtime::TextureRoleAvailabilityDesc availability{
            .role = duct::ui_runtime::TextureRole::IconAtlas,
            .availableSlots = 1,
        };
        duct::ui_runtime::TexturePolicyDesc policy{};
        policy.availability = &availability;
        policy.availabilityCount = 1;
        ASSERT_TRUE(texturePolicy_.Initialize(policy).IsOk());
        ui_ = {.theme = &theme_, .icons = &icons_, .texturePolicy = &texturePolicy_};
    }

    duct::dgui::test::ImGuiContextGuard imguiGuard_{900.0F, 700.0F};
    PaneFontResolver fonts_{};
    duct::ui_theme::RuntimeStore theme_{};
    duct::ui_runtime::IconRegistry icons_{};
    duct::ui_runtime::TexturePolicy texturePolicy_{};
    duct::ui_runtime::UiDrawContext ui_{};
};

TEST_F(EditorSceneViewportPaneSurfaceTest, OverlayDrawsDuringThePanePass) {
    duct::dgui::test::ImGuiWindowScope window{"viewport-pane-overlay", 900.0F, 700.0F};
    duct::dgui::Runtime runtime;
    auto frameResult = duct::dgui::test::BeginFrame(runtime, ui_);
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
    EXPECT_FALSE(drawn.Unwrap().scenePreviewAvailable);
    EXPECT_FALSE(drawn.Unwrap().chromePointerClaimed);
    EXPECT_FALSE(drawn.Unwrap().overlayClaim.pointerHovered);
    EXPECT_FALSE(drawn.Unwrap().overlayClaim.pointerActive);
}

TEST_F(EditorSceneViewportPaneSurfaceTest, OverlayFailureStillClosesClip) {
    duct::dgui::test::ImGuiWindowScope window{"viewport-pane-overlay-failure", 900.0F, 700.0F};
    duct::dgui::Runtime runtime;
    auto frameResult = duct::dgui::test::BeginFrame(runtime, ui_);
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
    auto frameResult = duct::dgui::test::BeginFrame(runtime, ui_);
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
    desc.viewportKeyboardOwned = true;
    auto drawn = ::duct::editor::scene_viewport::DrawPane(canvas, desc);
    ASSERT_TRUE(drawn.IsOk()) << drawn.GetError().Message();
    EXPECT_TRUE(overlay.lastActivationAllowed);
    EXPECT_TRUE(frame.End().IsOk());
}

TEST_F(EditorSceneViewportPaneSurfaceTest, PointerWithoutKeyboardOwnershipCannotActivate) {
    duct::dgui::test::ImGuiWindowScope window{"viewport-pane-activation-unowned", 900.0F, 700.0F};
    duct::dgui::Runtime runtime;
    auto frameResult = duct::dgui::test::BeginFrame(runtime, ui_);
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
    EXPECT_FALSE(overlay.lastActivationAllowed);
    EXPECT_TRUE(frame.End().IsOk());
}

TEST_F(EditorSceneViewportPaneSurfaceTest, ChromePointerCannotActivateTheOverlay) {
    duct::dgui::test::ImGuiWindowScope window{"viewport-pane-activation-chrome", 900.0F, 700.0F};
    duct::dgui::Runtime runtime;
    auto frameResult = duct::dgui::test::BeginFrame(runtime, ui_);
    ASSERT_TRUE(frameResult.IsOk()) << frameResult.GetError().Message();
    auto frame = std::move(frameResult).Unwrap();
    auto canvasResult = duct::dgui::Canvas::Create(frame);
    ASSERT_TRUE(canvasResult.IsOk()) << canvasResult.GetError().Message();
    auto canvas = std::move(canvasResult).Unwrap();

    RecordingViewportOverlay overlay;
    auto desc = ValidPreviewDesc();
    desc.input.pointerPosition = {.x = 740.0F, .y = 45.0F};
    desc.context = &frame.Context();
    desc.overlay = &overlay;
    desc.viewportKeyboardOwned = true;
    auto drawn = ::duct::editor::scene_viewport::DrawPane(canvas, desc);
    ASSERT_TRUE(drawn.IsOk()) << drawn.GetError().Message();
    EXPECT_FALSE(overlay.lastActivationAllowed);
    EXPECT_TRUE(drawn.Unwrap().chromePointerClaimed);
    EXPECT_TRUE(frame.End().IsOk());
}

TEST_F(EditorSceneViewportPaneSurfaceTest, OverlayClaimPropagatesToThePaneResult) {
    duct::dgui::test::ImGuiWindowScope window{"viewport-pane-claim", 900.0F, 700.0F};
    duct::dgui::Runtime runtime;
    auto frameResult = duct::dgui::test::BeginFrame(runtime, ui_);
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
    EXPECT_TRUE(drawn.Unwrap().overlayClaim.pointerHovered);
    EXPECT_TRUE(drawn.Unwrap().overlayClaim.pointerActive);
    EXPECT_TRUE(frame.End().IsOk());
}

TEST_F(EditorSceneViewportPaneSurfaceTest, HarnessPreviewReportsLayoutChrome) {
    duct::dgui::test::ImGuiWindowScope window{"viewport-pane-chrome", 900.0F, 700.0F};
    duct::dgui::Runtime runtime;
    auto frameResult = duct::dgui::test::BeginFrame(runtime, ui_);
    ASSERT_TRUE(frameResult.IsOk()) << frameResult.GetError().Message();
    auto frame = std::move(frameResult).Unwrap();
    auto canvasResult = duct::dgui::Canvas::Create(frame);
    ASSERT_TRUE(canvasResult.IsOk()) << canvasResult.GetError().Message();
    auto canvas = std::move(canvasResult).Unwrap();

    RecordingViewportOverlay overlay;
    auto desc = ValidDesc();
    desc.mode = ::duct::editor::scene_viewport::PaneMode::VisualHarness;
    desc.texture.unavailableReason = {};
    desc.input.pointerPosition = {.x = 740.0F, .y = 45.0F};
    desc.context = &frame.Context();
    desc.overlay = &overlay;
    auto drawn = ::duct::editor::scene_viewport::DrawPane(canvas, desc);
    auto ended = frame.End();
    ASSERT_TRUE(drawn.IsOk()) << drawn.GetError().Message();
    EXPECT_TRUE(ended.IsOk()) << ended.GetError().Message();
    EXPECT_EQ(overlay.drawCount, 1);
    EXPECT_TRUE(drawn.Unwrap().chromePointerClaimed);
    EXPECT_FALSE(drawn.Unwrap().scenePreviewAvailable);
}

} // namespace
