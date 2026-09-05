#include "tests/unit/dgui/dgui_test_frame.h"

#include "engine/ui/dgui/dgui_controls.h"
#include "engine/ui/editor_widgets/duct_button.h"
#include "engine/ui/editor_widgets/duct_feedback.h"
#include "engine/ui/editor_widgets/duct_window_chrome.h"

#include "engine/ui/ui_runtime/generated/editor_icon_manifest.generated.h"
#include "engine/ui/ui_runtime/ui_icon_registry.h"
#include "engine/ui/ui_runtime/ui_texture_policy.h"
#include "engine/ui/ui_theme/ui_theme.h"
#include "tests/support/ui_layout_scale_test_support.h"

#include <algorithm>
#include <gtest/gtest.h>

#include <array>
#include <cstdint>
#include <string_view>
#include <utility>

namespace {

constexpr auto MakeGeneratedTestAtlases() {
    std::array<duct::ui_runtime::UiIconAtlasDesc,
               duct::ui_runtime::kGeneratedEditorIconAtlasLayouts.size()>
        atlases{};
    for (std::size_t i = 0; i < atlases.size(); ++i) {
        const auto& layout = duct::ui_runtime::kGeneratedEditorIconAtlasLayouts[i];
        atlases[i] = duct::ui_runtime::UiIconAtlasDesc{
            .texture = duct::ui_runtime::UiTextureHandle::Unpack(0x0000000200000001ULL + i),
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

void ApplyStore(duct::ui_theme::UiThemeRuntimeStore& store) {
    TestFontResolver fonts;
    auto source = duct::ui_theme::MakeThemeSource(duct::ui_theme::UiThemeId::EditorGraphite);
    ASSERT_TRUE(source.IsOk()) << source.GetError().Message();
    auto tokens = duct::ui_theme::ResolveThemeTokens(source.Unwrap(), fonts, 1.0F, 1.0F);
    ASSERT_TRUE(tokens.IsOk()) << tokens.GetError().Message();
    auto applied = store.Apply(tokens.Unwrap());
    EXPECT_TRUE(applied.IsOk()) << applied.GetError().Message();
}

struct WidgetFixture {
    duct::ui_theme::UiThemeRuntimeStore store{};
    duct::ui_runtime::UiIconRegistry icons{};
    duct::ui_runtime::UiTexturePolicy texturePolicy{};
    duct::ui_runtime::UiDrawContext ui{};

    WidgetFixture() {
        ApplyStore(store);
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
        auto initializedPolicy = texturePolicy.Initialize(policyDesc);
        EXPECT_TRUE(initializedPolicy.IsOk()) << initializedPolicy.GetError().Message();

        ui = duct::ui_runtime::UiDrawContext{
            .theme = &store,
            .icons = &icons,
            .texturePolicy = &texturePolicy,
        };
    }
};

[[nodiscard]] auto BeginFrame(duct::dgui::DguiRuntime& runtime, WidgetFixture& fixture)
    -> duct::Result<duct::dgui::DguiFrame> {
    return duct::dgui::test::BeginFrame(runtime, fixture.ui);
}

[[nodiscard]] auto DrawWindowChrome(duct::dgui::DguiFrame& frame)
    -> duct::Result<duct::editor_widgets::DuctWindowChromeResult> {
    auto canvasResult = duct::dgui::DguiCanvas::Create(frame);
    if (canvasResult.IsErr()) {
        return duct::Result<duct::editor_widgets::DuctWindowChromeResult>::Err(
            std::move(canvasResult).TakeError());
    }
    auto canvas = std::move(canvasResult).Unwrap();
    const auto origin = canvas.WindowPosition();
    return duct::editor_widgets::DuctWindowChrome(
        frame.Context(), canvas,
        duct::editor_widgets::DuctWindowChromeDesc{
            .id = duct::dgui::DguiId{.value = "test.window_chrome"},
            .rect = duct::dgui::DguiRect{.min = origin,
                                         .max = duct::dgui::DguiVec2{.x = origin.x + 320.0F,
                                                                     .y = origin.y + 32.0F}},
            .strip = duct::editor_widgets::DuctWindowChromeButtonStripDesc{
                .logicalWidth = 320,
                .titleBarHeight = 32,
                .buttonWidth = 46,
            }});
}

[[nodiscard]] auto DrawWindowChromeInDguiWindow(duct::dgui::DguiRuntime& runtime,
                                                WidgetFixture& fixture)
    -> duct::editor_widgets::DuctWindowChromeAction {
    duct::dgui::test::BeginNativeFrame();
    auto frameResult = BeginFrame(runtime, fixture);
    EXPECT_TRUE(frameResult.IsOk()) << frameResult.GetError().Message();
    if (frameResult.IsErr()) {
        duct::dgui::test::EndNativeFrame();
        return duct::editor_widgets::DuctWindowChromeAction::None;
    }
    auto frame = std::move(frameResult).Unwrap();
    auto positioned = duct::dgui::SetNextWindowPosition(frame.Context(),
                                                        duct::dgui::DguiVec2{.x = 0.0F, .y = 0.0F});
    EXPECT_TRUE(positioned.IsOk()) << positioned.GetError().Message();
    auto sized = duct::dgui::SetNextWindowSize(frame.Context(),
                                               duct::dgui::DguiVec2{.x = 320.0F, .y = 32.0F});
    EXPECT_TRUE(sized.IsOk()) << sized.GetError().Message();
    if (positioned.IsErr() || sized.IsErr()) {
        EXPECT_TRUE(frame.Abort().IsOk());
        duct::dgui::test::EndNativeFrame();
        return duct::editor_widgets::DuctWindowChromeAction::None;
    }

    auto windowResult = duct::dgui::DguiWindowScope::Begin(
        frame, duct::dgui::DguiWindowDesc{.stableId = "duct.test.window_chrome",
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
        return duct::editor_widgets::DuctWindowChromeAction::None;
    }
    auto window = std::move(windowResult).Unwrap();
    auto chrome = DrawWindowChrome(frame);
    auto closed = window.End();
    auto ended = frame.End();
    duct::dgui::test::EndNativeFrame();

    EXPECT_TRUE(chrome.IsOk()) << chrome.GetError().Message();
    EXPECT_TRUE(closed.IsOk()) << closed.GetError().Message();
    EXPECT_TRUE(ended.IsOk()) << ended.GetError().Message();
    return chrome.IsOk() ? chrome.Unwrap().action
                         : duct::editor_widgets::DuctWindowChromeAction::None;
}

[[nodiscard]] auto ClickWindowChromeButton(duct::editor_widgets::DuctWindowChromeRect rect)
    -> duct::editor_widgets::DuctWindowChromeAction {
    duct::dgui::test::ImGuiContextGuard guard;
    WidgetFixture fixture;
    duct::dgui::DguiRuntime runtime;
    const float x = rect.x + rect.width * 0.5F;
    const float y = rect.y + rect.height * 0.5F;

    EXPECT_EQ(DrawWindowChromeInDguiWindow(runtime, fixture),
              duct::editor_widgets::DuctWindowChromeAction::None);

    duct::dgui::test::QueueMousePosition(x, y);
    duct::dgui::test::QueuePrimaryMouseButton(true);
    {
        EXPECT_EQ(DrawWindowChromeInDguiWindow(runtime, fixture),
                  duct::editor_widgets::DuctWindowChromeAction::None);
    }

    duct::dgui::test::QueueMousePosition(x, y);
    duct::dgui::test::QueuePrimaryMouseButton(false);
    duct::editor_widgets::DuctWindowChromeAction action =
        duct::editor_widgets::DuctWindowChromeAction::None;
    {
        action = DrawWindowChromeInDguiWindow(runtime, fixture);
    }
    return action;
}

} // namespace

TEST(DuctWindowChrome, ProducesTypedActionsForEveryButton) {
    const auto geometry = duct::editor_widgets::DuctWindowChromeButtonStrip(
        duct::editor_widgets::DuctWindowChromeButtonStripDesc{
            .logicalWidth = 320,
            .titleBarHeight = 32,
            .buttonWidth = 46,
        });
    ASSERT_TRUE(geometry.IsOk()) << geometry.GetError().Message();

    EXPECT_EQ(ClickWindowChromeButton(geometry.Unwrap().minimizeButtonRect),
              duct::editor_widgets::DuctWindowChromeAction::Minimize);
    EXPECT_EQ(ClickWindowChromeButton(geometry.Unwrap().maximizeButtonRect),
              duct::editor_widgets::DuctWindowChromeAction::MaximizeOrRestore);
    EXPECT_EQ(ClickWindowChromeButton(geometry.Unwrap().closeButtonRect),
              duct::editor_widgets::DuctWindowChromeAction::Close);
}

TEST(DuctWindowChromeButton, RejectsInvalidCanvasContractBeforeDrawing) {
    duct::dgui::DguiCanvas inactiveCanvas;
    const duct::dgui::DguiFrame inactiveFrame;
    const auto& inactiveContext = inactiveFrame.Context();
    duct::editor_widgets::DuctWindowChromeButtonDesc desc{
        .id = {.value = "test.window_control"},
        .rect = {.min = {.x = 10.0F, .y = 10.0F}, .max = {.x = 56.0F, .y = 42.0F}},
        .kind = duct::editor_widgets::DuctWindowChromeButtonKind::ProjectManager,
        .role = duct::editor_widgets::DuctWindowChromeButtonRole::Minimize,
        .scale = duct::test::MakeUiLayoutScale(),
    };

    auto missingId = desc;
    missingId.id = {};
    auto missingIdResult =
        duct::editor_widgets::DuctWindowChromeButton(inactiveContext, inactiveCanvas, missingId);
    ASSERT_TRUE(missingIdResult.IsErr());
    EXPECT_EQ(missingIdResult.GetError().Code(), duct::ErrorCode::InvalidData);

    auto emptyRect = desc;
    emptyRect.rect.max = emptyRect.rect.min;
    auto emptyRectResult =
        duct::editor_widgets::DuctWindowChromeButton(inactiveContext, inactiveCanvas, emptyRect);
    ASSERT_TRUE(emptyRectResult.IsErr());
    EXPECT_EQ(emptyRectResult.GetError().Code(), duct::ErrorCode::InvalidData);
}

TEST(DuctFeedbackBanner, RejectsInvalidCanvasContractBeforeDrawing) {
    duct::dgui::DguiCanvas inactiveCanvas;
    const duct::dgui::DguiFrame inactiveFrame;
    const auto& inactiveContext = inactiveFrame.Context();
    duct::editor_widgets::DuctFeedbackBannerDesc desc{
        .id = {.value = "test.feedback_banner"},
        .rect = {.min = {.x = 10.0F, .y = 10.0F}, .max = {.x = 310.0F, .y = 200.0F}},
        .diagnostic = "test diagnostic",
    };

    auto missingId = desc;
    missingId.id = {};
    auto missingIdResult =
        duct::editor_widgets::DuctFeedbackBanner(inactiveContext, inactiveCanvas, missingId);
    ASSERT_TRUE(missingIdResult.IsErr());
    EXPECT_EQ(missingIdResult.GetError().Code(), duct::ErrorCode::InvalidData);

    auto emptyRect = desc;
    emptyRect.rect.max = emptyRect.rect.min;
    auto emptyRectResult =
        duct::editor_widgets::DuctFeedbackBanner(inactiveContext, inactiveCanvas, emptyRect);
    ASSERT_TRUE(emptyRectResult.IsErr());
    EXPECT_EQ(emptyRectResult.GetError().Code(), duct::ErrorCode::InvalidData);

    auto missingDiagnostic = desc;
    missingDiagnostic.diagnostic = {};
    auto missingDiagnosticResult = duct::editor_widgets::DuctFeedbackBanner(
        inactiveContext, inactiveCanvas, missingDiagnostic);
    ASSERT_TRUE(missingDiagnosticResult.IsErr());
    EXPECT_EQ(missingDiagnosticResult.GetError().Code(), duct::ErrorCode::InvalidData);
}

[[nodiscard]] auto MakeDialogButtonDesc() -> duct::editor_widgets::DuctButtonDesc {
    return {
        .id = {.value = "test.dialog.button"},
        .rect = {.min = {.x = 20.0F, .y = 40.0F}, .max = {.x = 140.0F, .y = 72.0F}},
        .kind = duct::editor_widgets::DuctButtonKind::Dialog,
        .semantics = {.role = duct::editor_widgets::DuctActionRole::Primary},
        .label = "Primary",
        .scale = duct::test::MakeUiLayoutScale(),
    };
}

TEST(DuctButton, RejectsInvalidStaticContractsBeforeDrawing) {
    duct::dgui::DguiCanvas inactiveCanvas;
    const duct::dgui::DguiFrame inactiveFrame;
    const auto& inactiveContext = inactiveFrame.Context();

    auto missingId = MakeDialogButtonDesc();
    missingId.id = {};
    auto missingIdResult =
        duct::editor_widgets::DuctButton(inactiveContext, inactiveCanvas, missingId);
    ASSERT_TRUE(missingIdResult.IsErr());
    EXPECT_EQ(missingIdResult.GetError().Code(), duct::ErrorCode::InvalidData);

    auto emptyRect = MakeDialogButtonDesc();
    emptyRect.rect = {};
    auto emptyRectResult =
        duct::editor_widgets::DuctButton(inactiveContext, inactiveCanvas, emptyRect);
    ASSERT_TRUE(emptyRectResult.IsErr());
    EXPECT_EQ(emptyRectResult.GetError().Code(), duct::ErrorCode::InvalidData);

    auto missingLabel = MakeDialogButtonDesc();
    missingLabel.label = {};
    auto missingLabelResult =
        duct::editor_widgets::DuctButton(inactiveContext, inactiveCanvas, missingLabel);
    ASSERT_TRUE(missingLabelResult.IsErr());
    EXPECT_EQ(missingLabelResult.GetError().Code(), duct::ErrorCode::InvalidData);

    auto invalidSemantics = MakeDialogButtonDesc();
    invalidSemantics.semantics.role = static_cast<duct::editor_widgets::DuctActionRole>(255);
    auto invalidSemanticsResult =
        duct::editor_widgets::DuctButton(inactiveContext, inactiveCanvas, invalidSemantics);
    ASSERT_TRUE(invalidSemanticsResult.IsErr());
    EXPECT_EQ(invalidSemanticsResult.GetError().Code(), duct::ErrorCode::InvalidData);
    EXPECT_NE(invalidSemanticsResult.GetError().Message().find("semantics"),
              std::string_view::npos);

    auto utilityDialog = MakeDialogButtonDesc();
    utilityDialog.semantics.role = duct::editor_widgets::DuctActionRole::Utility;
    auto utilityDialogResult =
        duct::editor_widgets::DuctButton(inactiveContext, inactiveCanvas, utilityDialog);
    ASSERT_TRUE(utilityDialogResult.IsErr());
    EXPECT_EQ(utilityDialogResult.GetError().Code(), duct::ErrorCode::InvalidData);
}

TEST(DuctButton, AssetTreatmentsAreExplicitAndLimitedToAssetToolbar) {
    duct::dgui::DguiCanvas inactiveCanvas;
    const duct::dgui::DguiFrame inactiveFrame;
    const auto& inactiveContext = inactiveFrame.Context();

    auto dialog = MakeDialogButtonDesc();
    dialog.assetTreatment = duct::editor_widgets::DuctButtonAssetTreatment::Navigation;

    auto result = duct::editor_widgets::DuctButton(inactiveContext, inactiveCanvas, dialog);

    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError().Code(), duct::ErrorCode::InvalidData);
    EXPECT_NE(result.GetError().Message().find("asset treatment"), std::string_view::npos);
}

TEST(DuctButton, DialogKindDrawsWithoutOwningProductState) {
    duct::dgui::test::ImGuiContextGuard guard;
    duct::dgui::test::ImGuiWindowScope window{"editor widget button", 240.0F, 120.0F};
    WidgetFixture fixture;
    duct::dgui::DguiRuntime runtime;
    auto frameResult = BeginFrame(runtime, fixture);
    ASSERT_TRUE(frameResult.IsOk()) << frameResult.GetError().Message();
    auto frame = std::move(frameResult).Unwrap();
    auto canvasResult = duct::dgui::DguiCanvas::Create(frame);
    ASSERT_TRUE(canvasResult.IsOk()) << canvasResult.GetError().Message();
    auto canvas = std::move(canvasResult).Unwrap();

    const auto result =
        duct::editor_widgets::DuctButton(frame.Context(), canvas, MakeDialogButtonDesc());
    auto ended = frame.End();

    EXPECT_TRUE(ended.IsOk()) << ended.GetError().Message();
    ASSERT_TRUE(result.IsOk()) << result.GetError().Message();
    EXPECT_FALSE(result.Unwrap().clicked);
}

TEST(DuctButton, AssetToolbarIconRejectsInvalidIconRoleBeforeLiveContext) {
    duct::dgui::test::ImGuiContextGuard guard;
    duct::dgui::test::ImGuiWindowScope window{"invalid asset button", 240.0F, 120.0F};
    WidgetFixture fixture;
    duct::dgui::DguiRuntime runtime;
    auto frameResult = BeginFrame(runtime, fixture);
    ASSERT_TRUE(frameResult.IsOk()) << frameResult.GetError().Message();
    auto frame = std::move(frameResult).Unwrap();
    auto canvasResult = duct::dgui::DguiCanvas::Create(frame);
    ASSERT_TRUE(canvasResult.IsOk()) << canvasResult.GetError().Message();
    auto canvas = std::move(canvasResult).Unwrap();

    duct::editor_widgets::DuctButtonDesc desc{
        .id = {.value = "test.invalid_icon"},
        .rect = {.min = {.x = 20.0F, .y = 40.0F}, .max = {.x = 48.0F, .y = 64.0F}},
        .kind = duct::editor_widgets::DuctButtonKind::AssetToolbar,
        .semantics = {.role = duct::editor_widgets::DuctActionRole::Utility},
        .presentation = duct::editor_widgets::DuctButtonPresentation::Icon,
        .iconRole = static_cast<duct::ui_theme::EditorIconRole>(255),
        .scale = duct::test::MakeUiLayoutScale(),
    };
    const auto result = duct::editor_widgets::DuctButton(frame.Context(), canvas, desc);
    auto aborted = frame.Abort();

    EXPECT_TRUE(aborted.IsOk()) << aborted.GetError().Message();
    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError().Code(), duct::ErrorCode::InvalidData);
    EXPECT_NE(result.GetError().Message().find("icon role"), std::string_view::npos);
    EXPECT_EQ(result.GetError().Message().find("live ImGui context"), std::string_view::npos);
}

namespace {
TEST(DuctButton, AssetTextActionCentersItsLabelWithinTheHitRectangle) {
    duct::dgui::test::ImGuiContextGuard guard(400, 240);
    WidgetFixture fixture;
    duct::dgui::DguiRuntime runtime;
    duct::dgui::test::ImGuiWindowScope window("asset-action", 400, 240);
    auto started = duct::dgui::test::BeginFrame(runtime, fixture.ui);
    ASSERT_TRUE(started.IsOk());
    auto frame = std::move(started).Unwrap();
    auto created = duct::dgui::DguiCanvas::Create(frame);
    ASSERT_TRUE(created.IsOk());
    auto canvas = std::move(created).Unwrap();
    auto* draw = ImGui::GetWindowDrawList();
    const int begin = draw->VtxBuffer.Size;
    auto button = duct::editor_widgets::DuctButton(
        frame.Context(), canvas,
        {.id = {"centered-refresh"},
         .rect = {{100, 80}, {162, 104}},
         .kind = duct::editor_widgets::DuctButtonKind::AssetToolbar,
         .semantics = {.role = duct::editor_widgets::DuctActionRole::Utility},
         .presentation = duct::editor_widgets::DuctButtonPresentation::Text,
         .label = "Refresh",
         .fontRole = duct::ui_theme::UiFontRole::Body,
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
