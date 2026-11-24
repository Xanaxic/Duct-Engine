#include "tests/shared/ui_draw_test_support.h"
#include "tests/unit/dgui/dgui_test_frame.h"

#include "engine/ui/dgui/dgui_controls.h"
#include "engine/ui/editor_widgets/duct_button.h"
#include "engine/ui/editor_widgets/duct_feedback.h"
#include "engine/ui/editor_widgets/duct_window_chrome.h"

#include "engine/ui/ui_theme/ui_theme.h"
#include "tests/support/ui_layout_scale_test_support.h"

#include <algorithm>
#include <gtest/gtest.h>

#include <array>
#include <cstdint>
#include <string_view>
#include <utility>

namespace {

[[nodiscard]] auto BeginFrame(duct::dgui::Runtime& runtime, duct::tests::ui_draw::Context& fixture)
    -> duct::Result<duct::dgui::Frame> {
    return duct::dgui::test::BeginFrame(runtime, fixture.ui);
}

[[nodiscard]] auto DrawWindowChrome(duct::dgui::Frame& frame)
    -> duct::Result<duct::editor_widgets::WindowChromeResult> {
    auto canvasResult = duct::dgui::Canvas::Create(frame);
    if (canvasResult.IsErr()) {
        return duct::Result<duct::editor_widgets::WindowChromeResult>::Err(
            std::move(canvasResult).TakeError());
    }
    auto canvas = std::move(canvasResult).Unwrap();
    const auto origin = canvas.WindowPosition();
    return duct::editor_widgets::WindowChrome(
        frame.Context(), canvas,
        duct::editor_widgets::WindowChromeDesc{
            .id = duct::dgui::Id{.value = "test.window_chrome"},
            .rect = duct::dgui::Rect{.min = origin,
                                     .max = duct::dgui::Vec2{.x = origin.x + 320.0F,
                                                             .y = origin.y + 32.0F}},
            .strip = duct::editor_widgets::WindowChromeButtonStripDesc{
                .logicalWidth = 320,
                .titleBarHeight = 32,
                .buttonWidth = 46,
            }});
}

[[nodiscard]] auto DrawWindowChromeInDguiWindow(duct::dgui::Runtime& runtime,
                                                duct::tests::ui_draw::Context& fixture)
    -> duct::editor_widgets::WindowChromeAction {
    duct::dgui::test::BeginNativeFrame();
    auto frameResult = BeginFrame(runtime, fixture);
    EXPECT_TRUE(frameResult.IsOk()) << frameResult.GetError().Message();
    if (frameResult.IsErr()) {
        duct::dgui::test::EndNativeFrame();
        return duct::editor_widgets::WindowChromeAction::None;
    }
    auto frame = std::move(frameResult).Unwrap();
    auto positioned =
        duct::dgui::SetNextWindowPosition(frame.Context(), duct::dgui::Vec2{.x = 0.0F, .y = 0.0F});
    EXPECT_TRUE(positioned.IsOk()) << positioned.GetError().Message();
    auto sized =
        duct::dgui::SetNextWindowSize(frame.Context(), duct::dgui::Vec2{.x = 320.0F, .y = 32.0F});
    EXPECT_TRUE(sized.IsOk()) << sized.GetError().Message();
    if (positioned.IsErr() || sized.IsErr()) {
        EXPECT_TRUE(frame.Abort().IsOk());
        duct::dgui::test::EndNativeFrame();
        return duct::editor_widgets::WindowChromeAction::None;
    }

    auto windowResult = duct::dgui::WindowScope::Begin(
        frame, duct::dgui::WindowDesc{.stableId = "duct.test.window_chrome",
                                      .title = "Window Chrome",
                                      .noSavedState = true,
                                      .noBackground = true,
                                      .noTitleBar = true,
                                      .noCollapse = true,
                                      .noResize = true,
                                      .noMove = true,
                                      .noScrollbar = true,
                                      .noScrollWithMouse = true,
                                      .noWindowPadding = true});
    EXPECT_TRUE(windowResult.IsOk()) << windowResult.GetError().Message();
    if (windowResult.IsErr()) {
        EXPECT_TRUE(frame.Abort().IsOk());
        duct::dgui::test::EndNativeFrame();
        return duct::editor_widgets::WindowChromeAction::None;
    }
    auto window = std::move(windowResult).Unwrap();
    auto chrome = DrawWindowChrome(frame);
    auto closed = window.End();
    auto ended = frame.End();
    duct::dgui::test::EndNativeFrame();

    EXPECT_TRUE(chrome.IsOk()) << chrome.GetError().Message();
    EXPECT_TRUE(closed.IsOk()) << closed.GetError().Message();
    EXPECT_TRUE(ended.IsOk()) << ended.GetError().Message();
    return chrome.IsOk() ? chrome.Unwrap().action : duct::editor_widgets::WindowChromeAction::None;
}

[[nodiscard]] auto ClickWindowChromeButton(duct::editor_widgets::WindowChromeRect rect)
    -> duct::editor_widgets::WindowChromeAction {
    duct::dgui::test::ImGuiContextGuard guard;
    duct::tests::ui_draw::Context fixture;
    auto fixtureInitialized = fixture.Initialize();
    EXPECT_TRUE(fixtureInitialized.IsOk()) << fixtureInitialized.GetError().Message();
    if (fixtureInitialized.IsErr()) {
        return duct::editor_widgets::WindowChromeAction::None;
    }
    duct::dgui::Runtime runtime;
    const float x = rect.x + rect.width * 0.5F;
    const float y = rect.y + rect.height * 0.5F;

    EXPECT_EQ(DrawWindowChromeInDguiWindow(runtime, fixture),
              duct::editor_widgets::WindowChromeAction::None);

    duct::dgui::test::QueueMousePosition(x, y);
    duct::dgui::test::QueuePrimaryMouseButton(true);
    {
        EXPECT_EQ(DrawWindowChromeInDguiWindow(runtime, fixture),
                  duct::editor_widgets::WindowChromeAction::None);
    }

    duct::dgui::test::QueueMousePosition(x, y);
    duct::dgui::test::QueuePrimaryMouseButton(false);
    duct::editor_widgets::WindowChromeAction action =
        duct::editor_widgets::WindowChromeAction::None;
    {
        action = DrawWindowChromeInDguiWindow(runtime, fixture);
    }
    return action;
}

} // namespace

TEST(DuctWindowChrome, ProducesTypedActionsForEveryButton) {
    const auto geometry = duct::editor_widgets::WindowChromeButtonStrip(
        duct::editor_widgets::WindowChromeButtonStripDesc{
            .logicalWidth = 320,
            .titleBarHeight = 32,
            .buttonWidth = 46,
        });
    ASSERT_TRUE(geometry.IsOk()) << geometry.GetError().Message();

    EXPECT_EQ(ClickWindowChromeButton(geometry.Unwrap().minimizeButtonRect),
              duct::editor_widgets::WindowChromeAction::Minimize);
    EXPECT_EQ(ClickWindowChromeButton(geometry.Unwrap().maximizeButtonRect),
              duct::editor_widgets::WindowChromeAction::ToggleMaximize);
    EXPECT_EQ(ClickWindowChromeButton(geometry.Unwrap().closeButtonRect),
              duct::editor_widgets::WindowChromeAction::Close);
}

TEST(DuctWindowChromeButton, RejectsInvalidCanvasContractBeforeDrawing) {
    duct::dgui::Canvas inactiveCanvas;
    const duct::dgui::Frame inactiveFrame;
    const auto& inactiveContext = inactiveFrame.Context();
    duct::editor_widgets::WindowChromeButtonDesc desc{
        .id = {.value = "test.window_control"},
        .rect = {.min = {.x = 10.0F, .y = 10.0F}, .max = {.x = 56.0F, .y = 42.0F}},
        .kind = duct::editor_widgets::WindowChromeButtonKind::ProjectManager,
        .role = duct::editor_widgets::WindowChromeButtonRole::Minimize,
        .scale = duct::test::MakeLayoutScale(),
    };

    auto missingId = desc;
    missingId.id = {};
    auto missingIdResult =
        duct::editor_widgets::WindowChromeButton(inactiveContext, inactiveCanvas, missingId);
    ASSERT_TRUE(missingIdResult.IsErr());
    EXPECT_EQ(missingIdResult.GetError().Code(), duct::ErrorCode::InvalidData);

    auto emptyRect = desc;
    emptyRect.rect.max = emptyRect.rect.min;
    auto emptyRectResult =
        duct::editor_widgets::WindowChromeButton(inactiveContext, inactiveCanvas, emptyRect);
    ASSERT_TRUE(emptyRectResult.IsErr());
    EXPECT_EQ(emptyRectResult.GetError().Code(), duct::ErrorCode::InvalidData);
}

TEST(DuctFeedbackBanner, RejectsInvalidCanvasContractBeforeDrawing) {
    duct::dgui::Canvas inactiveCanvas;
    const duct::dgui::Frame inactiveFrame;
    const auto& inactiveContext = inactiveFrame.Context();
    duct::editor_widgets::FeedbackBannerDesc desc{
        .id = {.value = "test.feedback_banner"},
        .rect = {.min = {.x = 10.0F, .y = 10.0F}, .max = {.x = 310.0F, .y = 200.0F}},
        .diagnostic = "test diagnostic",
    };

    auto missingId = desc;
    missingId.id = {};
    auto missingIdResult =
        duct::editor_widgets::FeedbackBanner(inactiveContext, inactiveCanvas, missingId);
    ASSERT_TRUE(missingIdResult.IsErr());
    EXPECT_EQ(missingIdResult.GetError().Code(), duct::ErrorCode::InvalidData);

    auto emptyRect = desc;
    emptyRect.rect.max = emptyRect.rect.min;
    auto emptyRectResult =
        duct::editor_widgets::FeedbackBanner(inactiveContext, inactiveCanvas, emptyRect);
    ASSERT_TRUE(emptyRectResult.IsErr());
    EXPECT_EQ(emptyRectResult.GetError().Code(), duct::ErrorCode::InvalidData);

    auto missingDiagnostic = desc;
    missingDiagnostic.diagnostic = {};
    auto missingDiagnosticResult =
        duct::editor_widgets::FeedbackBanner(inactiveContext, inactiveCanvas, missingDiagnostic);
    ASSERT_TRUE(missingDiagnosticResult.IsErr());
    EXPECT_EQ(missingDiagnosticResult.GetError().Code(), duct::ErrorCode::InvalidData);
}

[[nodiscard]] auto MakeDialogButtonDesc() -> duct::editor_widgets::ButtonDesc {
    return {
        .id = {.value = "test.dialog.button"},
        .rect = {.min = {.x = 20.0F, .y = 40.0F}, .max = {.x = 140.0F, .y = 72.0F}},
        .kind = duct::editor_widgets::ButtonKind::Dialog,
        .semantics = {.role = duct::editor_widgets::ActionRole::Primary},
        .label = "Primary",
        .scale = duct::test::MakeLayoutScale(),
    };
}

TEST(DuctButton, RejectsInvalidStaticContractsBeforeDrawing) {
    duct::dgui::Canvas inactiveCanvas;
    const duct::dgui::Frame inactiveFrame;
    const auto& inactiveContext = inactiveFrame.Context();

    auto missingId = MakeDialogButtonDesc();
    missingId.id = {};
    auto missingIdResult = duct::editor_widgets::Button(inactiveContext, inactiveCanvas, missingId);
    ASSERT_TRUE(missingIdResult.IsErr());
    EXPECT_EQ(missingIdResult.GetError().Code(), duct::ErrorCode::InvalidData);

    auto emptyRect = MakeDialogButtonDesc();
    emptyRect.rect = {};
    auto emptyRectResult = duct::editor_widgets::Button(inactiveContext, inactiveCanvas, emptyRect);
    ASSERT_TRUE(emptyRectResult.IsErr());
    EXPECT_EQ(emptyRectResult.GetError().Code(), duct::ErrorCode::InvalidData);

    auto missingLabel = MakeDialogButtonDesc();
    missingLabel.label = {};
    auto missingLabelResult =
        duct::editor_widgets::Button(inactiveContext, inactiveCanvas, missingLabel);
    ASSERT_TRUE(missingLabelResult.IsErr());
    EXPECT_EQ(missingLabelResult.GetError().Code(), duct::ErrorCode::InvalidData);

    auto invalidSemantics = MakeDialogButtonDesc();
    invalidSemantics.semantics.role = static_cast<duct::editor_widgets::ActionRole>(255);
    auto invalidSemanticsResult =
        duct::editor_widgets::Button(inactiveContext, inactiveCanvas, invalidSemantics);
    ASSERT_TRUE(invalidSemanticsResult.IsErr());
    EXPECT_EQ(invalidSemanticsResult.GetError().Code(), duct::ErrorCode::InvalidData);
    EXPECT_NE(invalidSemanticsResult.GetError().Message().find("semantics"),
              std::string_view::npos);

    auto utilityDialog = MakeDialogButtonDesc();
    utilityDialog.semantics.role = duct::editor_widgets::ActionRole::Utility;
    auto utilityDialogResult =
        duct::editor_widgets::Button(inactiveContext, inactiveCanvas, utilityDialog);
    ASSERT_TRUE(utilityDialogResult.IsErr());
    EXPECT_EQ(utilityDialogResult.GetError().Code(), duct::ErrorCode::InvalidData);
}

TEST(DuctButton, AssetTreatmentsAreExplicitAndLimitedToAssetToolbar) {
    duct::dgui::Canvas inactiveCanvas;
    const duct::dgui::Frame inactiveFrame;
    const auto& inactiveContext = inactiveFrame.Context();

    auto dialog = MakeDialogButtonDesc();
    dialog.assetTreatment = duct::editor_widgets::ButtonAssetTreatment::Navigation;

    auto result = duct::editor_widgets::Button(inactiveContext, inactiveCanvas, dialog);

    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError().Code(), duct::ErrorCode::InvalidData);
    EXPECT_NE(result.GetError().Message().find("asset treatment"), std::string_view::npos);
}

TEST(DuctButton, DialogKindDrawsWithoutOwningProductState) {
    duct::dgui::test::ImGuiContextGuard guard;
    duct::dgui::test::ImGuiWindowScope window{"editor widget button", 240.0F, 120.0F};
    duct::tests::ui_draw::Context fixture;
    auto fixtureInitialized = fixture.Initialize();
    ASSERT_TRUE(fixtureInitialized.IsOk()) << fixtureInitialized.GetError().Message();
    duct::dgui::Runtime runtime;
    auto frameResult = BeginFrame(runtime, fixture);
    ASSERT_TRUE(frameResult.IsOk()) << frameResult.GetError().Message();
    auto frame = std::move(frameResult).Unwrap();
    auto canvasResult = duct::dgui::Canvas::Create(frame);
    ASSERT_TRUE(canvasResult.IsOk()) << canvasResult.GetError().Message();
    auto canvas = std::move(canvasResult).Unwrap();

    const auto result =
        duct::editor_widgets::Button(frame.Context(), canvas, MakeDialogButtonDesc());
    auto ended = frame.End();

    EXPECT_TRUE(ended.IsOk()) << ended.GetError().Message();
    ASSERT_TRUE(result.IsOk()) << result.GetError().Message();
    EXPECT_FALSE(result.Unwrap().clicked);
}

TEST(DuctButton, SecondaryDialogButtonUsesRaisedFillAndBorder) {
    using namespace duct;
    dgui::test::ImGuiContextGuard guard;
    dgui::test::ImGuiWindowScope window{"dialog contrast", 240, 120};
    tests::ui_draw::Context fixture;
    ASSERT_TRUE(fixture.Initialize().IsOk());
    dgui::Runtime runtime;
    auto frame = BeginFrame(runtime, fixture).Unwrap();
    auto canvas = dgui::Canvas::Create(frame).Unwrap();
    auto desc = MakeDialogButtonDesc();
    desc.semantics.role = editor_widgets::ActionRole::Secondary;
    const auto* list = ImGui::GetWindowDrawList();
    const int first = list->VtxBuffer.Size;
    ASSERT_TRUE(editor_widgets::Button(frame.Context(), canvas, desc).IsOk());
    for (const auto role : {ui_theme::ColorRole::SurfaceRaised, ui_theme::ColorRole::Border}) {
        const auto color = frame.Context().ResolveColor(role).Unwrap();
        EXPECT_TRUE(std::any_of(list->VtxBuffer.begin() + first, list->VtxBuffer.end(),
                                [color](const auto& v) { return v.col == color; }));
    }
    ASSERT_TRUE(frame.End().IsOk());
}

TEST(DuctButton, AssetToolbarIconRejectsInvalidIconRoleBeforeLiveContext) {
    duct::dgui::test::ImGuiContextGuard guard;
    duct::dgui::test::ImGuiWindowScope window{"invalid asset button", 240.0F, 120.0F};
    duct::tests::ui_draw::Context fixture;
    auto fixtureInitialized = fixture.Initialize();
    ASSERT_TRUE(fixtureInitialized.IsOk()) << fixtureInitialized.GetError().Message();
    duct::dgui::Runtime runtime;
    auto frameResult = BeginFrame(runtime, fixture);
    ASSERT_TRUE(frameResult.IsOk()) << frameResult.GetError().Message();
    auto frame = std::move(frameResult).Unwrap();
    auto canvasResult = duct::dgui::Canvas::Create(frame);
    ASSERT_TRUE(canvasResult.IsOk()) << canvasResult.GetError().Message();
    auto canvas = std::move(canvasResult).Unwrap();

    duct::editor_widgets::ButtonDesc desc{
        .id = {.value = "test.invalid_icon"},
        .rect = {.min = {.x = 20.0F, .y = 40.0F}, .max = {.x = 48.0F, .y = 64.0F}},
        .kind = duct::editor_widgets::ButtonKind::AssetToolbar,
        .semantics = {.role = duct::editor_widgets::ActionRole::Utility},
        .presentation = duct::editor_widgets::ButtonPresentation::Icon,
        .iconRole = static_cast<duct::ui_theme::EditorIconRole>(255),
        .scale = duct::test::MakeLayoutScale(),
    };
    const auto result = duct::editor_widgets::Button(frame.Context(), canvas, desc);
    auto aborted = frame.Abort();

    EXPECT_TRUE(aborted.IsOk()) << aborted.GetError().Message();
    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError().Code(), duct::ErrorCode::InvalidData);
    EXPECT_NE(result.GetError().Message().find("icon role"), std::string_view::npos);
    EXPECT_EQ(result.GetError().Message().find("live ImGui context"), std::string_view::npos);
}

TEST(DuctButton, AssetToggleIconsStayCenteredAtNormalAndCompactWidthsAcrossScales) {
    struct ToggleCase {
        std::string_view id;
        float width;
        duct::ui_theme::EditorIconRole icon;
        float centerYAt150;
    };
    constexpr std::array cases{
        ToggleCase{"filter", 30.0F, duct::ui_theme::EditorIconRole::EditorAssetFilter, 78.5F},
        ToggleCase{"grid", 28.0F, duct::ui_theme::EditorIconRole::EditorAssetTile, 78.0F},
        ToggleCase{"list", 28.0F, duct::ui_theme::EditorIconRole::EditorAssetList, 78.0F},
        ToggleCase{"compact-grid", 26.0F, duct::ui_theme::EditorIconRole::EditorAssetTile, 78.5F},
        ToggleCase{"compact-list", 26.0F, duct::ui_theme::EditorIconRole::EditorAssetList, 78.5F},
    };
    for (const float scale : {1.0F, 1.25F, 1.5F}) {
        duct::dgui::test::ImGuiContextGuard guard(400.0F, 240.0F);
        duct::tests::ui_draw::Context fixture;
        ASSERT_TRUE(fixture
                        .Initialize({.themeUserScale = scale,
                                     .drawScale = {.userScale = scale, .fontRasterScale = scale}})
                        .IsOk());
        duct::dgui::Runtime runtime;
        duct::dgui::test::ImGuiWindowScope window{"asset-toggle-centering", 400.0F, 240.0F};
        auto started = BeginFrame(runtime, fixture);
        ASSERT_TRUE(started.IsOk());
        auto frame = std::move(started).Unwrap();
        auto created = duct::dgui::Canvas::Create(frame);
        ASSERT_TRUE(created.IsOk());
        auto canvas = std::move(created).Unwrap();
        auto layoutScale = frame.Context().LayoutScale();
        ASSERT_TRUE(layoutScale.IsOk());
        for (const auto& entry : cases) {
            SCOPED_TRACE(entry.id);
            SCOPED_TRACE(scale);
            auto drawn = duct::editor_widgets::Button(
                frame.Context(), canvas,
                {.id = {.value = entry.id},
                 .rect = {{40.0F * scale, 40.0F * scale},
                          {(40.0F + entry.width) * scale, 64.0F * scale}},
                 .kind = duct::editor_widgets::ButtonKind::AssetToolbar,
                 .semantics = {.role = duct::editor_widgets::ActionRole::Utility},
                 .presentation = duct::editor_widgets::ButtonPresentation::Icon,
                 .assetTreatment = duct::editor_widgets::ButtonAssetTreatment::Toggle,
                 .iconRole = entry.icon,
                 .scale = layoutScale.Unwrap()});
            ASSERT_TRUE(drawn.IsOk()) << drawn.GetError().Message();
            const auto count =
                duct::dgui::test::WindowDrawListVertexCount("asset-toggle-centering");
            ASSERT_TRUE(count.has_value());
            ASSERT_GE(*count, 4U);
            const auto quad =
                duct::dgui::test::WindowDrawListQuadAt("asset-toggle-centering", *count - 4U);
            ASSERT_TRUE(quad.has_value());
            // At 150%, odd icon extents have two half-pixel edges. DGUI rounds both upward.
            const float expectedCenterY = scale == 1.5F ? entry.centerYAt150 : 52.0F * scale;
            EXPECT_FLOAT_EQ((quad->topLeft.y + quad->bottomRight.y) * 0.5F, expectedCenterY);
            // Horizontal centers may land between pixels after the canvas snaps both edges.
            EXPECT_NEAR((quad->topLeft.x + quad->bottomRight.x) * 0.5F,
                        (40.0F + entry.width * 0.5F) * scale, 0.5F);
        }
        ASSERT_TRUE(frame.End().IsOk());
    }
}

namespace {
TEST(DuctButton, EverySupportedIconPresentationHasVisibleSeparatedContent) {
    using namespace duct;
    using namespace editor_widgets;
    for (const auto kind :
         {ButtonKind::ProjectManagerMain, ButtonKind::ProjectManagerModalFooter, ButtonKind::Dialog,
          ButtonKind::AssetToolbar, ButtonKind::ConsoleToolbar, ButtonKind::ModalClose}) {
        for (const auto presentation :
             {ButtonPresentation::Icon, ButtonPresentation::IconAndText}) {
            if (kind == ButtonKind::ModalClose && presentation == ButtonPresentation::IconAndText)
                continue; // ModalClose and WorkspaceEmpty intentionally constrain presentation.
            SCOPED_TRACE(static_cast<int>(kind));
            SCOPED_TRACE(static_cast<int>(presentation));
            dgui::test::ImGuiContextGuard guard(400, 240);
            tests::ui_draw::Context fixture;
            ASSERT_TRUE(fixture.Initialize().IsOk());
            dgui::Runtime runtime;
            dgui::test::ImGuiWindowScope window{"button-content", 400, 240};
            auto started = BeginFrame(runtime, fixture);
            ASSERT_TRUE(started.IsOk());
            auto frame = std::move(started).Unwrap();
            auto created = dgui::Canvas::Create(frame);
            ASSERT_TRUE(created.IsOk());
            auto canvas = std::move(created).Unwrap();
            auto* draw = ImGui::GetWindowDrawList();
            const int begin = draw->VtxBuffer.Size;
            const auto drawn =
                Button(frame.Context(), canvas,
                       {.id = {"content"},
                        .rect = {{40, 40}, {200, 80}},
                        .kind = kind,
                        .semantics = {.role = kind == ButtonKind::Dialog ? ActionRole::Secondary
                                                                         : ActionRole::Utility},
                        .presentation = presentation,
                        .label = presentation == ButtonPresentation::IconAndText ? "Action" : "",
                        .iconRole = ui_theme::EditorIconRole::EditorPause,
                        .fontRole = ui_theme::FontRole::Body,
                        .scale = frame.Context().LayoutScale().Unwrap()});
            ASSERT_TRUE(drawn.IsOk()) << drawn.GetError().Message();
            bool iconFound = false;
            for (const auto& command : draw->CmdBuffer) {
                if (command.GetTexID() < tests::ui_draw::kDefaultTextureHandleBase ||
                    command.GetTexID() >= tests::ui_draw::kDefaultTextureHandleBase +
                                              ui_runtime::kGeneratedEditorIconAtlasLayouts.size())
                    continue;
                for (unsigned index = command.IdxOffset;
                     index + 5 < command.IdxOffset + command.ElemCount; index += 6) {
                    const auto& a = draw->VtxBuffer[command.VtxOffset + draw->IdxBuffer[index]];
                    const auto& b = draw->VtxBuffer[command.VtxOffset + draw->IdxBuffer[index + 2]];
                    if (&a < draw->VtxBuffer.Data + begin)
                        continue;
                    iconFound = true;
                    EXPECT_GE(b.pos.x - a.pos.x, 14);
                    EXPECT_GE(b.pos.y - a.pos.y, 14);
                    EXPECT_GE(a.pos.x, 40);
                    EXPECT_LE(b.pos.x, 200);
                    EXPECT_GE(a.pos.y, 40);
                    EXPECT_LE(b.pos.y, 80);
                    if (presentation == ButtonPresentation::Icon) {
                        EXPECT_FLOAT_EQ((a.pos.x + b.pos.x) / 2, 120);
                    } else {
                        const auto labels = dgui::test::RecordWindowLabelDrawCommands(
                            "Action", 11, "button-content");
                        ASSERT_EQ(labels.size(), 1U);
                        EXPECT_GE(labels[0].bounds[0], b.pos.x + 1);
                    }
                }
            }
            EXPECT_TRUE(iconFound);
            ASSERT_TRUE(frame.End().IsOk());
        }
    }
}

TEST(DuctButton, AssetTextActionCentersItsLabelWithinTheHitRectangle) {
    duct::dgui::test::ImGuiContextGuard guard(400, 240);
    duct::tests::ui_draw::Context fixture;
    auto fixtureInitialized = fixture.Initialize();
    ASSERT_TRUE(fixtureInitialized.IsOk()) << fixtureInitialized.GetError().Message();
    duct::dgui::Runtime runtime;
    duct::dgui::test::ImGuiWindowScope window("asset-action", 400, 240);
    auto started = duct::dgui::test::BeginFrame(runtime, fixture.ui);
    ASSERT_TRUE(started.IsOk());
    auto frame = std::move(started).Unwrap();
    auto created = duct::dgui::Canvas::Create(frame);
    ASSERT_TRUE(created.IsOk());
    auto canvas = std::move(created).Unwrap();
    auto* draw = ImGui::GetWindowDrawList();
    const int begin = draw->VtxBuffer.Size;
    auto button = duct::editor_widgets::Button(
        frame.Context(), canvas,
        {.id = {"centered-refresh"},
         .rect = {{100, 80}, {162, 104}},
         .kind = duct::editor_widgets::ButtonKind::AssetToolbar,
         .semantics = {.role = duct::editor_widgets::ActionRole::Utility},
         .presentation = duct::editor_widgets::ButtonPresentation::Text,
         .label = "Refresh",
         .fontRole = duct::ui_theme::FontRole::Body,
         .scale = frame.Context().LayoutScale().Unwrap()});
    ASSERT_TRUE(button.IsOk()) << button.GetError().Message();
    float minX = 400, maxX = 0, minY = 240, maxY = 0;
    for (int i = begin; i < draw->VtxBuffer.Size; ++i) {
        const auto& p = draw->VtxBuffer[i].pos;
        minX = std::min(minX, p.x);
        maxX = std::max(maxX, p.x);
        minY = std::min(minY, p.y);
        maxY = std::max(maxY, p.y);
    }
    EXPECT_NEAR((minX + maxX) * 0.5F, 131.0F, 2.0F);
    EXPECT_NEAR((minY + maxY) * 0.5F, 92.0F, 2.0F);
    ASSERT_TRUE(frame.End().IsOk());
}
} // namespace
