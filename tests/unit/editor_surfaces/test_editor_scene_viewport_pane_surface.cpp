#include "tests/unit/dgui/dgui_test_frame.h"

#include "engine/ui/editor_surfaces/editor_scene_viewport_pane_surface.h"
#include "engine/ui/ui_runtime/generated/editor_icon_manifest.generated.h"
#include "engine/ui/ui_runtime/ui_icon_registry.h"
#include "engine/ui/ui_runtime/ui_texture_policy.h"
#include "engine/ui/ui_theme/ui_theme.h"
#include "tests/support/ui_layout_scale_test_support.h"

#include <imgui.h>

#include <gtest/gtest.h>

#include <array>
#include <cstddef>
#include <utility>

namespace {

using namespace duct::editor;

constexpr std::array kCells{
    EditorSceneViewportCellModel{"perspective", "Perspective"},
    EditorSceneViewportCellModel{"top", "Top"},
    EditorSceneViewportCellModel{"front", "Front"},
    EditorSceneViewportCellModel{"side", "Side"},
};
constexpr std::array<std::string_view, 3> kStats{"1920 × 1080", "Camera 0, 2, -6", "FOV 60.0°"};

auto ValidDesc() -> EditorSceneViewportPaneDesc {
    return {
        .contentRect = {.min = {.x = 20.0F, .y = 30.0F}, .max = {.x = 820.0F, .y = 630.0F}},
        .mode = EditorSceneViewportPaneMode::Product,
        .model = {.cells = kCells,
                  .activeCellId = "perspective",
                  .stats = kStats,
                  .toolLabel = "Select",
                  .coordinateSummary = "CAMERA · PERSPECTIVE"},
        .fonts = {.body = {.handle = {.slot = 1, .generation = 1}, .sizePx = 11.0F}},
        .texture = {.state = EditorSceneViewportTextureState::Unavailable,
                    .unavailableReason = "Viewport output is not ready"},
        .uiScale = duct::test::MakeUiLayoutScale(),
    };
}

TEST(EditorSceneViewportPaneSurface, ProductModeRequiresExplicitTextureState) {
    auto desc = ValidDesc();
    EXPECT_TRUE(ValidateEditorSceneViewportPane(desc).IsOk());

    desc.texture.unavailableReason = {};
    EXPECT_TRUE(ValidateEditorSceneViewportPane(desc).IsErr());

    desc = ValidDesc();
    desc.texture = {.state = EditorSceneViewportTextureState::Valid,
                    .texture = {.index = 7, .generation = 2}};
    EXPECT_TRUE(ValidateEditorSceneViewportPane(desc).IsOk());

    desc.texture.unavailableReason = "stale failure";
    EXPECT_TRUE(ValidateEditorSceneViewportPane(desc).IsErr());
}

TEST(EditorSceneViewportPaneSurface, GeometryCarriesDpiAndImageInteraction) {
    const auto desc = ValidDesc();
    auto geometry = BuildEditorSceneViewportPaneGeometry(desc);

    ASSERT_TRUE(geometry.IsOk()) << geometry.GetError().Message();
    EXPECT_FLOAT_EQ(geometry.Unwrap().dpiScale, 1.0F);
    EXPECT_FALSE(geometry.Unwrap().paneFocused);
    EXPECT_FALSE(geometry.Unwrap().imageFocused);
    EXPECT_FALSE(geometry.Unwrap().imageHovered);
    EXPECT_FLOAT_EQ(geometry.Unwrap().imageRect.Width(), 800.0F);
    EXPECT_FLOAT_EQ(geometry.Unwrap().imageRect.Height(), 600.0F);
}

TEST(EditorSceneViewportPaneSurface, PaneHoverFollowsTheScreenSpacePointerNotTheImageItem) {
    auto desc = ValidDesc();
    // The pane rect is (20,30)-(820,630); the pointer sits inside it but no image item exists,
    // which is exactly the case the viewport input gate cares about.
    desc.input.pointerPosition = {.x = 400.0F, .y = 300.0F};

    auto inside = BuildEditorSceneViewportPaneGeometry(desc);
    ASSERT_TRUE(inside.IsOk()) << inside.GetError().Message();
    EXPECT_TRUE(inside.Unwrap().paneHovered);
    EXPECT_TRUE(inside.Unwrap().imageHovered);

    desc.input.pointerPosition = {.x = 900.0F, .y = 300.0F};
    auto outside = BuildEditorSceneViewportPaneGeometry(desc);
    ASSERT_TRUE(outside.IsOk()) << outside.GetError().Message();
    EXPECT_FALSE(outside.Unwrap().paneHovered);
}

TEST(EditorSceneViewportPaneSurface, VisualHarnessRetainsTexturelessPreviewContract) {
    auto desc = ValidDesc();
    desc.mode = EditorSceneViewportPaneMode::VisualHarness;
    desc.texture.unavailableReason = {};

    EXPECT_TRUE(ValidateEditorSceneViewportPane(desc).IsOk());
}

TEST(EditorSceneViewportPaneSurface, EmptyImageInteractionUsesThePaneContentRect) {
    const auto desc = ValidDesc();
    auto geometry = BuildEditorSceneViewportPaneGeometry(desc);
    ASSERT_TRUE(geometry.IsOk()) << geometry.GetError().Message();
    EXPECT_FLOAT_EQ(geometry.Unwrap().imageRect.min.x, desc.contentRect.min.x);
    EXPECT_FLOAT_EQ(geometry.Unwrap().imageRect.min.y, desc.contentRect.min.y);
    EXPECT_FLOAT_EQ(geometry.Unwrap().imageRect.max.x, desc.contentRect.max.x);
    EXPECT_FLOAT_EQ(geometry.Unwrap().imageRect.max.y, desc.contentRect.max.y);
}

TEST(EditorSceneViewportPaneSurface, OverlayRequiresADguiContext) {
    class UnusedOverlay final : public IEditorSceneViewportOverlay {
      public:
        auto Draw(duct::dgui::DguiCanvas&, const duct::dgui::DguiContext&,
                  const EditorSceneViewportOverlayFrame&)
            -> duct::Result<EditorSceneViewportOverlayResult> override {
            return duct::Result<EditorSceneViewportOverlayResult>::Ok({});
        }
    };

    UnusedOverlay overlay;
    auto desc = ValidDesc();
    desc.overlay = &overlay;

    auto result = ValidateEditorSceneViewportPane(desc);

    ASSERT_TRUE(result.IsErr());
    EXPECT_NE(result.GetError().Message().find("DGUI context"), std::string_view::npos);
}

class RecordingViewportOverlay final : public IEditorSceneViewportOverlay {
  public:
    int drawCount = 0;
    duct::dgui::DguiRect lastImageRect{};
    bool lastInteractionEnabled = false;
    bool lastActivationAllowed = false;
    duct::editor::EditorSceneViewportOverlayResult result{};

    auto Draw(duct::dgui::DguiCanvas&, const duct::dgui::DguiContext&,
              const EditorSceneViewportOverlayFrame& frame)
        -> duct::Result<EditorSceneViewportOverlayResult> override {
        ++drawCount;
        lastImageRect = frame.imageRect;
        lastInteractionEnabled = frame.interactionEnabled;
        lastActivationAllowed = frame.activationAllowed;
        return duct::Result<EditorSceneViewportOverlayResult>::Ok(result);
    }
};

class PaneFontResolver final : public duct::ui_theme::IUiFontResolver {
  public:
    auto ResolveFont(const duct::ui_theme::UiFontSpec& spec)
        -> duct::Result<duct::ui_theme::UiFontBinding> override {
        return duct::Result<duct::ui_theme::UiFontBinding>::Ok({
            .handle = {.slot = 1, .generation = 1},
            .sizePx = spec.sizePx,
        });
    }
};

TEST(EditorSceneViewportPaneSurface, OverlayDrawsDuringThePanePass) {
    duct::dgui::test::ImGuiContextGuard imguiGuard{900.0F, 700.0F};
    PaneFontResolver fonts;
    auto source = duct::ui_theme::MakeThemeSource(duct::ui_theme::UiThemeId::EditorGraphite);
    ASSERT_TRUE(source.IsOk()) << source.GetError().Message();
    auto tokens = duct::ui_theme::ResolveThemeTokens(source.Unwrap(), fonts, 1.0F, 1.0F);
    ASSERT_TRUE(tokens.IsOk()) << tokens.GetError().Message();
    duct::ui_theme::UiThemeRuntimeStore theme;
    ASSERT_TRUE(theme.Apply(tokens.Unwrap()).IsOk());
    duct::ui_runtime::UiIconRegistry icons;
    std::array<duct::ui_runtime::UiIconAtlasDesc,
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
        icons.ApplyAtlases(atlases, duct::ui_runtime::GeneratedEditorIconManifest()).IsOk());
    duct::ui_runtime::UiTexturePolicy texturePolicy;
    const duct::ui_runtime::UiTextureRoleAvailabilityDesc availability{
        .role = duct::ui_runtime::UiTextureRole::IconAtlas,
        .availableSlots = 1,
    };
    duct::ui_runtime::UiTexturePolicyDesc policy{};
    policy.availability = &availability;
    policy.availabilityCount = 1;
    ASSERT_TRUE(texturePolicy.Initialize(policy).IsOk());
    const duct::ui_runtime::UiDrawContext ui{
        .theme = &theme,
        .icons = &icons,
        .texturePolicy = &texturePolicy,
    };

    duct::dgui::test::ImGuiWindowScope window{"viewport-pane-overlay", 900.0F, 700.0F};
    duct::dgui::DguiRuntime runtime;
    auto frameResult = duct::dgui::test::BeginFrame(runtime, ui);
    ASSERT_TRUE(frameResult.IsOk()) << frameResult.GetError().Message();
    auto frame = std::move(frameResult).Unwrap();
    auto canvasResult = duct::dgui::DguiCanvas::Create(frame);
    ASSERT_TRUE(canvasResult.IsOk()) << canvasResult.GetError().Message();
    auto canvas = std::move(canvasResult).Unwrap();

    RecordingViewportOverlay overlay;
    auto desc = ValidDesc();
    desc.input.pointerPosition = {.x = 740.0F, .y = 45.0F};
    desc.context = &frame.Context();
    desc.overlay = &overlay;
    auto drawn = DrawEditorSceneViewportPane(canvas, desc);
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

class FailingViewportOverlay final : public IEditorSceneViewportOverlay {
  public:
    auto Draw(duct::dgui::DguiCanvas&, const duct::dgui::DguiContext&,
              const EditorSceneViewportOverlayFrame&)
        -> duct::Result<EditorSceneViewportOverlayResult> override {
        return duct::Result<EditorSceneViewportOverlayResult>::Err(
            duct::ErrorCode::InvalidState, "viewport overlay failed", duct::ErrorSubsystem::Editor);
    }
};

TEST(EditorSceneViewportPaneSurface, OverlayFailureStillClosesClip) {
    duct::dgui::test::ImGuiContextGuard imguiGuard{900.0F, 700.0F};
    PaneFontResolver fonts;
    auto source = duct::ui_theme::MakeThemeSource(duct::ui_theme::UiThemeId::EditorGraphite);
    ASSERT_TRUE(source.IsOk()) << source.GetError().Message();
    auto tokens = duct::ui_theme::ResolveThemeTokens(source.Unwrap(), fonts, 1.0F, 1.0F);
    ASSERT_TRUE(tokens.IsOk()) << tokens.GetError().Message();
    duct::ui_theme::UiThemeRuntimeStore theme;
    ASSERT_TRUE(theme.Apply(tokens.Unwrap()).IsOk());
    duct::ui_runtime::UiIconRegistry icons;
    std::array<duct::ui_runtime::UiIconAtlasDesc,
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
        icons.ApplyAtlases(atlases, duct::ui_runtime::GeneratedEditorIconManifest()).IsOk());
    duct::ui_runtime::UiTexturePolicy texturePolicy;
    const duct::ui_runtime::UiTextureRoleAvailabilityDesc availability{
        .role = duct::ui_runtime::UiTextureRole::IconAtlas,
        .availableSlots = 1,
    };
    duct::ui_runtime::UiTexturePolicyDesc policy{};
    policy.availability = &availability;
    policy.availabilityCount = 1;
    ASSERT_TRUE(texturePolicy.Initialize(policy).IsOk());
    const duct::ui_runtime::UiDrawContext ui{
        .theme = &theme,
        .icons = &icons,
        .texturePolicy = &texturePolicy,
    };

    duct::dgui::test::ImGuiWindowScope window{"viewport-pane-overlay-failure", 900.0F, 700.0F};
    duct::dgui::DguiRuntime runtime;
    auto frameResult = duct::dgui::test::BeginFrame(runtime, ui);
    ASSERT_TRUE(frameResult.IsOk()) << frameResult.GetError().Message();
    auto frame = std::move(frameResult).Unwrap();
    auto canvasResult = duct::dgui::DguiCanvas::Create(frame);
    ASSERT_TRUE(canvasResult.IsOk()) << canvasResult.GetError().Message();
    auto canvas = std::move(canvasResult).Unwrap();

    FailingViewportOverlay overlay;
    auto desc = ValidDesc();
    desc.context = &frame.Context();
    desc.overlay = &overlay;
    auto drawn = DrawEditorSceneViewportPane(canvas, desc);
    auto ended = frame.End();
    ASSERT_TRUE(drawn.IsErr());
    EXPECT_NE(drawn.GetError().Message().find("viewport overlay failed"), std::string_view::npos);
    EXPECT_TRUE(drawn.GetError().RelatedErrors().empty());
    EXPECT_TRUE(ended.IsOk()) << ended.GetError().Message();
}

TEST(EditorSceneViewportPaneSurface, ProductPaneGatesActivationOnKeyboardOwnershipAndChrome) {
    duct::dgui::test::ImGuiContextGuard imguiGuard{900.0F, 700.0F};
    PaneFontResolver fonts;
    auto source = duct::ui_theme::MakeThemeSource(duct::ui_theme::UiThemeId::EditorGraphite);
    ASSERT_TRUE(source.IsOk()) << source.GetError().Message();
    auto tokens = duct::ui_theme::ResolveThemeTokens(source.Unwrap(), fonts, 1.0F, 1.0F);
    ASSERT_TRUE(tokens.IsOk()) << tokens.GetError().Message();
    duct::ui_theme::UiThemeRuntimeStore theme;
    ASSERT_TRUE(theme.Apply(tokens.Unwrap()).IsOk());
    duct::ui_runtime::UiIconRegistry icons;
    std::array<duct::ui_runtime::UiIconAtlasDesc,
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
        icons.ApplyAtlases(atlases, duct::ui_runtime::GeneratedEditorIconManifest()).IsOk());
    duct::ui_runtime::UiTexturePolicy texturePolicy;
    const duct::ui_runtime::UiTextureRoleAvailabilityDesc availability{
        .role = duct::ui_runtime::UiTextureRole::IconAtlas,
        .availableSlots = 1,
    };
    duct::ui_runtime::UiTexturePolicyDesc policy{};
    policy.availability = &availability;
    policy.availabilityCount = 1;
    ASSERT_TRUE(texturePolicy.Initialize(policy).IsOk());
    const duct::ui_runtime::UiDrawContext ui{
        .theme = &theme,
        .icons = &icons,
        .texturePolicy = &texturePolicy,
    };

    duct::dgui::test::ImGuiWindowScope window{"viewport-pane-activation", 900.0F, 700.0F};
    duct::dgui::DguiRuntime runtime;
    auto frameResult = duct::dgui::test::BeginFrame(runtime, ui);
    ASSERT_TRUE(frameResult.IsOk()) << frameResult.GetError().Message();
    auto frame = std::move(frameResult).Unwrap();
    auto canvasResult = duct::dgui::DguiCanvas::Create(frame);
    ASSERT_TRUE(canvasResult.IsOk()) << canvasResult.GetError().Message();
    auto canvas = std::move(canvasResult).Unwrap();

    RecordingViewportOverlay overlay;
    auto desc = ValidDesc();
    desc.input.pointerPosition = {.x = 740.0F, .y = 45.0F};
    desc.context = &frame.Context();
    desc.overlay = &overlay;
    desc.viewportKeyboardOwned = false;
    auto drawn = DrawEditorSceneViewportPane(canvas, desc);
    ASSERT_TRUE(drawn.IsOk()) << drawn.GetError().Message();
    EXPECT_FALSE(overlay.lastActivationAllowed);
    EXPECT_TRUE(frame.End().IsOk());
}

TEST(EditorSceneViewportPaneSurface, ProductPaneNoHitTargetCoversTheImageRect) {
    duct::dgui::test::ImGuiContextGuard imguiGuard{900.0F, 700.0F};
    PaneFontResolver fonts;
    auto source = duct::ui_theme::MakeThemeSource(duct::ui_theme::UiThemeId::EditorGraphite);
    ASSERT_TRUE(source.IsOk()) << source.GetError().Message();
    auto tokens = duct::ui_theme::ResolveThemeTokens(source.Unwrap(), fonts, 1.0F, 1.0F);
    ASSERT_TRUE(tokens.IsOk()) << tokens.GetError().Message();
    duct::ui_theme::UiThemeRuntimeStore theme;
    ASSERT_TRUE(theme.Apply(tokens.Unwrap()).IsOk());
    duct::ui_runtime::UiIconRegistry icons;
    std::array<duct::ui_runtime::UiIconAtlasDesc,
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
        icons.ApplyAtlases(atlases, duct::ui_runtime::GeneratedEditorIconManifest()).IsOk());
    duct::ui_runtime::UiTexturePolicy texturePolicy;
    const duct::ui_runtime::UiTextureRoleAvailabilityDesc availability{
        .role = duct::ui_runtime::UiTextureRole::IconAtlas,
        .availableSlots = 1,
    };
    duct::ui_runtime::UiTexturePolicyDesc policy{};
    policy.availability = &availability;
    policy.availabilityCount = 1;
    ASSERT_TRUE(texturePolicy.Initialize(policy).IsOk());
    const duct::ui_runtime::UiDrawContext ui{
        .theme = &theme,
        .icons = &icons,
        .texturePolicy = &texturePolicy,
    };

    duct::dgui::test::ImGuiWindowScope window{"viewport-pane-no-hit", 900.0F, 700.0F};
    duct::dgui::DguiRuntime runtime;
    auto frameResult = duct::dgui::test::BeginFrame(runtime, ui);
    ASSERT_TRUE(frameResult.IsOk()) << frameResult.GetError().Message();
    auto frame = std::move(frameResult).Unwrap();
    auto canvasResult = duct::dgui::DguiCanvas::Create(frame);
    ASSERT_TRUE(canvasResult.IsOk()) << canvasResult.GetError().Message();
    auto canvas = std::move(canvasResult).Unwrap();

    RecordingViewportOverlay overlay;
    auto desc = ValidDesc();
    desc.input.pointerPosition = {.x = 740.0F, .y = 45.0F};
    desc.context = &frame.Context();
    desc.overlay = &overlay;
    auto drawn = DrawEditorSceneViewportPane(canvas, desc);
    ASSERT_TRUE(drawn.IsOk()) << drawn.GetError().Message();
    EXPECT_FALSE(ImGui::IsAnyItemHovered());
    EXPECT_FALSE(ImGui::IsAnyItemActive());
    EXPECT_TRUE(frame.End().IsOk());
}

TEST(EditorSceneViewportPaneSurface, OverlayClaimPropagatesToThePaneResult) {
    duct::dgui::test::ImGuiContextGuard imguiGuard{900.0F, 700.0F};
    PaneFontResolver fonts;
    auto source = duct::ui_theme::MakeThemeSource(duct::ui_theme::UiThemeId::EditorGraphite);
    ASSERT_TRUE(source.IsOk()) << source.GetError().Message();
    auto tokens = duct::ui_theme::ResolveThemeTokens(source.Unwrap(), fonts, 1.0F, 1.0F);
    ASSERT_TRUE(tokens.IsOk()) << tokens.GetError().Message();
    duct::ui_theme::UiThemeRuntimeStore theme;
    ASSERT_TRUE(theme.Apply(tokens.Unwrap()).IsOk());
    duct::ui_runtime::UiIconRegistry icons;
    std::array<duct::ui_runtime::UiIconAtlasDesc,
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
        icons.ApplyAtlases(atlases, duct::ui_runtime::GeneratedEditorIconManifest()).IsOk());
    duct::ui_runtime::UiTexturePolicy texturePolicy;
    const duct::ui_runtime::UiTextureRoleAvailabilityDesc availability{
        .role = duct::ui_runtime::UiTextureRole::IconAtlas,
        .availableSlots = 1,
    };
    duct::ui_runtime::UiTexturePolicyDesc policy{};
    policy.availability = &availability;
    policy.availabilityCount = 1;
    ASSERT_TRUE(texturePolicy.Initialize(policy).IsOk());
    const duct::ui_runtime::UiDrawContext ui{
        .theme = &theme,
        .icons = &icons,
        .texturePolicy = &texturePolicy,
    };

    duct::dgui::test::ImGuiWindowScope window{"viewport-pane-claim", 900.0F, 700.0F};
    duct::dgui::DguiRuntime runtime;
    auto frameResult = duct::dgui::test::BeginFrame(runtime, ui);
    ASSERT_TRUE(frameResult.IsOk()) << frameResult.GetError().Message();
    auto frame = std::move(frameResult).Unwrap();
    auto canvasResult = duct::dgui::DguiCanvas::Create(frame);
    ASSERT_TRUE(canvasResult.IsOk()) << canvasResult.GetError().Message();
    auto canvas = std::move(canvasResult).Unwrap();

    RecordingViewportOverlay overlay;
    overlay.result = {.pointerHovered = true, .pointerActive = true};
    auto desc = ValidDesc();
    desc.input.pointerPosition = {.x = 740.0F, .y = 45.0F};
    desc.context = &frame.Context();
    desc.overlay = &overlay;
    auto drawn = DrawEditorSceneViewportPane(canvas, desc);
    ASSERT_TRUE(drawn.IsOk()) << drawn.GetError().Message();
    EXPECT_TRUE(drawn.Unwrap().overlayClaim.pointerHovered);
    EXPECT_TRUE(drawn.Unwrap().overlayClaim.pointerActive);
    EXPECT_TRUE(frame.End().IsOk());
}

TEST(EditorSceneViewportPaneSurface, HarnessPreviewReportsLayoutChrome) {
    duct::dgui::test::ImGuiContextGuard imguiGuard{900.0F, 700.0F};
    PaneFontResolver fonts;
    auto source = duct::ui_theme::MakeThemeSource(duct::ui_theme::UiThemeId::EditorGraphite);
    ASSERT_TRUE(source.IsOk()) << source.GetError().Message();
    auto tokens = duct::ui_theme::ResolveThemeTokens(source.Unwrap(), fonts, 1.0F, 1.0F);
    ASSERT_TRUE(tokens.IsOk()) << tokens.GetError().Message();
    duct::ui_theme::UiThemeRuntimeStore theme;
    ASSERT_TRUE(theme.Apply(tokens.Unwrap()).IsOk());
    duct::ui_runtime::UiIconRegistry icons;
    std::array<duct::ui_runtime::UiIconAtlasDesc,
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
        icons.ApplyAtlases(atlases, duct::ui_runtime::GeneratedEditorIconManifest()).IsOk());
    duct::ui_runtime::UiTexturePolicy texturePolicy;
    const duct::ui_runtime::UiTextureRoleAvailabilityDesc availability{
        .role = duct::ui_runtime::UiTextureRole::IconAtlas,
        .availableSlots = 1,
    };
    duct::ui_runtime::UiTexturePolicyDesc policy{};
    policy.availability = &availability;
    policy.availabilityCount = 1;
    ASSERT_TRUE(texturePolicy.Initialize(policy).IsOk());
    const duct::ui_runtime::UiDrawContext ui{
        .theme = &theme,
        .icons = &icons,
        .texturePolicy = &texturePolicy,
    };

    duct::dgui::test::ImGuiWindowScope window{"viewport-pane-chrome", 900.0F, 700.0F};
    duct::dgui::DguiRuntime runtime;
    auto frameResult = duct::dgui::test::BeginFrame(runtime, ui);
    ASSERT_TRUE(frameResult.IsOk()) << frameResult.GetError().Message();
    auto frame = std::move(frameResult).Unwrap();
    auto canvasResult = duct::dgui::DguiCanvas::Create(frame);
    ASSERT_TRUE(canvasResult.IsOk()) << canvasResult.GetError().Message();
    auto canvas = std::move(canvasResult).Unwrap();

    RecordingViewportOverlay overlay;
    auto desc = ValidDesc();
    desc.mode = EditorSceneViewportPaneMode::VisualHarness;
    desc.texture.unavailableReason = {};
    desc.input.pointerPosition = {.x = 740.0F, .y = 45.0F};
    desc.context = &frame.Context();
    desc.overlay = &overlay;
    auto drawn = DrawEditorSceneViewportPane(canvas, desc);
    auto ended = frame.End();
    ASSERT_TRUE(drawn.IsOk()) << drawn.GetError().Message();
    EXPECT_TRUE(ended.IsOk()) << ended.GetError().Message();
    EXPECT_EQ(overlay.drawCount, 1);
    EXPECT_TRUE(drawn.Unwrap().chromePointerClaimed);
    EXPECT_FALSE(drawn.Unwrap().scenePreviewAvailable);
}

} // namespace
