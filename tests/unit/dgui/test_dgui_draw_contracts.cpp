#include "tests/unit/dgui/dgui_test_frame.h"

#include "engine/ui/dgui/dgui_canvas.h"
#include "engine/ui/dgui/dgui_controls.h"
#include "engine/ui/dgui/dgui_draw.h"
#include "engine/ui/dgui/dgui_style.h"
#include "engine/ui/ui_runtime/generated/editor_icon_manifest.generated.h"
#include "engine/ui/ui_runtime/ui_icon_registry.h"
#include "engine/ui/ui_runtime/ui_texture_policy.h"

#include <gtest/gtest.h>
#include <imgui.h>

#include <limits>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>

namespace {

static_assert(!std::is_copy_constructible_v<duct::dgui::DguiCanvas>);
static_assert(!std::is_copy_assignable_v<duct::dgui::DguiCanvas>);
static_assert(std::is_move_constructible_v<duct::dgui::DguiCanvas>);
static_assert(std::is_move_assignable_v<duct::dgui::DguiCanvas>);
static_assert(!std::is_copy_constructible_v<duct::dgui::DguiStyleScope>);
static_assert(!std::is_copy_constructible_v<duct::dgui::DguiPopupScope>);
static_assert(!std::is_copy_constructible_v<duct::dgui::DguiChildScope>);
static_assert(!std::is_copy_constructible_v<duct::dgui::DguiDisabledScope>);
static_assert(!std::is_copy_constructible_v<duct::dgui::DguiCanvasClipScope>);
static_assert(std::is_move_constructible_v<duct::dgui::DguiStyleScope>);
static_assert(std::is_move_constructible_v<duct::dgui::DguiPopupScope>);
static_assert(std::is_move_constructible_v<duct::dgui::DguiChildScope>);
static_assert(std::is_move_constructible_v<duct::dgui::DguiDisabledScope>);
static_assert(std::is_move_constructible_v<duct::dgui::DguiCanvasClipScope>);

class FontResolver final : public duct::ui_theme::IUiFontResolver {
  public:
    auto ResolveFont(const duct::ui_theme::UiFontSpec& spec)
        -> duct::Result<duct::ui_theme::UiFontBinding> override {
        if (spec.family.empty() || spec.style.empty() || spec.sizePx <= 0.0F) {
            return duct::Result<duct::ui_theme::UiFontBinding>::Err(
                duct::ErrorCode::InvalidData, "FontResolver: invalid font spec");
        }
        return duct::Result<duct::ui_theme::UiFontBinding>::Ok(duct::ui_theme::UiFontBinding{
            .handle = duct::ui_theme::UiFontHandle{1}, .sizePx = spec.sizePx});
    }
};

class ImGuiContextGuard {
  public:
    ImGuiContextGuard() {
        IMGUI_CHECKVERSION();
        context_ = ImGui::CreateContext();
        ImGui::SetCurrentContext(context_);
        ImGui::GetIO().Fonts->AddFontDefault();
        unsigned char* pixels = nullptr;
        int width = 0;
        int height = 0;
        ImGui::GetIO().Fonts->GetTexDataAsRGBA32(&pixels, &width, &height);
        ImGui::GetIO().Fonts->SetTexID(static_cast<ImTextureID>(1));
        ImGui::GetIO().DisplaySize = ImVec2{320.0F, 240.0F};
    }

    ~ImGuiContextGuard() {
        if (context_ != nullptr) {
            ImGui::DestroyContext(context_);
        }
    }

    ImGuiContextGuard(const ImGuiContextGuard&) = delete;
    auto operator=(const ImGuiContextGuard&) -> ImGuiContextGuard& = delete;

  private:
    ImGuiContext* context_ = nullptr;
};

[[nodiscard]] auto MakeDrawContext(duct::ui_theme::UiThemeRuntimeStore& theme,
                                   duct::ui_runtime::UiIconRegistry& icons,
                                   duct::ui_runtime::UiTexturePolicy& texturePolicy)
    -> duct::Result<duct::ui_runtime::UiDrawContext> {
    FontResolver fonts;
    auto source = duct::ui_theme::MakeThemeSource(duct::ui_theme::UiThemeId::PreviewGraphite);
    if (source.IsErr()) {
        return duct::Result<duct::ui_runtime::UiDrawContext>::Err(source.GetError(),
                                                                  std::string(source.GetMessage()));
    }
    auto tokens = duct::ui_theme::ResolveThemeTokens(source.Unwrap(), fonts, 1.0F);
    if (tokens.IsErr()) {
        return duct::Result<duct::ui_runtime::UiDrawContext>::Err(tokens.GetError(),
                                                                  std::string(tokens.GetMessage()));
    }
    auto themeResult = theme.Apply(tokens.Unwrap());
    if (themeResult.IsErr()) {
        return duct::Result<duct::ui_runtime::UiDrawContext>::Err(
            themeResult.GetError(), std::string(themeResult.GetMessage()));
    }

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
    auto iconResult = icons.ApplyAtlases(atlases, duct::ui_runtime::GeneratedEditorIconManifest());
    if (iconResult.IsErr()) {
        return duct::Result<duct::ui_runtime::UiDrawContext>::Err(
            iconResult.GetError(), std::string(iconResult.GetMessage()));
    }

    const duct::ui_runtime::UiTextureRoleAvailabilityDesc availability{
        .role = duct::ui_runtime::UiTextureRole::IconAtlas,
        .availableSlots = 1,
    };
    duct::ui_runtime::UiTexturePolicyDesc policyDesc{};
    policyDesc.availability = &availability;
    policyDesc.availabilityCount = 1;
    auto policyResult = texturePolicy.Initialize(policyDesc);
    if (policyResult.IsErr()) {
        return duct::Result<duct::ui_runtime::UiDrawContext>::Err(
            policyResult.GetError(), std::string(policyResult.GetMessage()));
    }

    return duct::Result<duct::ui_runtime::UiDrawContext>::Ok(duct::ui_runtime::UiDrawContext{
        .theme = &theme, .icons = &icons, .texturePolicy = &texturePolicy});
}

[[nodiscard]] auto TestRect() noexcept -> duct::dgui::DguiRect {
    return duct::dgui::DguiRect{.min = {.x = 16.0F, .y = 20.0F}, .max = {.x = 112.0F, .y = 56.0F}};
}

void BeginTestWindow() {
    ImGui::NewFrame();
    ImGui::SetNextWindowPos(ImVec2{0.0F, 0.0F});
    ImGui::SetNextWindowSize(ImVec2{220.0F, 120.0F});
    ImGui::Begin("DGUI draw contracts");
}

void EndTestWindow() {
    ImGui::End();
    ImGui::Render();
}

} // namespace

TEST(DguiDrawContracts, InvalidContextReturnsErr) {
    auto result = duct::dgui::DrawBorder(duct::dgui::DguiFrame{}.Context(), TestRect(),
                                         duct::dgui::DguiStrokeRole::Subtle, 0.0F, 1.0F);

    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError(), duct::ErrorCode::InvalidData);
}

TEST(DguiDrawContracts, InvalidRoleReturnsErr) {
    ImGuiContextGuard guard;
    duct::dgui::DguiRuntime runtime;
    duct::ui_theme::UiThemeRuntimeStore theme;
    duct::ui_runtime::UiIconRegistry icons;
    duct::ui_runtime::UiTexturePolicy texturePolicy;
    auto draw = MakeDrawContext(theme, icons, texturePolicy);
    ASSERT_TRUE(draw.IsOk()) << draw.GetMessage();

    BeginTestWindow();
    auto frameResult = duct::dgui::test::BeginFrame(runtime, draw.Unwrap());
    ASSERT_TRUE(frameResult.IsOk()) << frameResult.GetMessage();
    auto frame = std::move(frameResult).Unwrap();
    auto result = duct::dgui::DrawBorder(frame.Context(), TestRect(),
                                         static_cast<duct::dgui::DguiStrokeRole>(255), 0.0F, 1.0F);
    auto aborted = frame.Abort();
    EndTestWindow();

    EXPECT_TRUE(aborted.IsOk()) << aborted.GetMessage();
    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError(), duct::ErrorCode::InvalidData);
    EXPECT_NE(result.GetMessage().find("role"), std::string_view::npos);
}

TEST(DguiDrawContracts, DguiFrameRejectsMissingIconRegistry) {
    ImGuiContextGuard guard;
    duct::dgui::DguiRuntime runtime;
    duct::ui_theme::UiThemeRuntimeStore theme;
    duct::ui_runtime::UiIconRegistry icons;
    duct::ui_runtime::UiTexturePolicy texturePolicy;
    auto draw = MakeDrawContext(theme, icons, texturePolicy);
    ASSERT_TRUE(draw.IsOk()) << draw.GetMessage();
    draw.Unwrap().icons = nullptr;

    auto result = duct::dgui::test::BeginFrame(runtime, draw.Unwrap());

    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError(), duct::ErrorCode::InvalidData);
    EXPECT_NE(result.GetMessage().find("icon registry"), std::string_view::npos);
}

TEST(DguiDrawContracts, ValidDrawInsideImGuiFrameReturnsOk) {
    ImGuiContextGuard guard;
    duct::dgui::DguiRuntime runtime;
    duct::ui_theme::UiThemeRuntimeStore theme;
    duct::ui_runtime::UiIconRegistry icons;
    duct::ui_runtime::UiTexturePolicy texturePolicy;
    auto draw = MakeDrawContext(theme, icons, texturePolicy);
    ASSERT_TRUE(draw.IsOk()) << draw.GetMessage();

    BeginTestWindow();
    auto frameResult = duct::dgui::test::BeginFrame(runtime, draw.Unwrap());
    ASSERT_TRUE(frameResult.IsOk()) << frameResult.GetMessage();
    auto frame = std::move(frameResult).Unwrap();
    EXPECT_TRUE(
        duct::dgui::DrawSurface(frame.Context(),
                                duct::dgui::DguiSurfaceDesc{.rect = TestRect(), .radius = 4.0F})
            .IsOk());
    EXPECT_TRUE(duct::dgui::DrawBorder(frame.Context(), TestRect(),
                                       duct::dgui::DguiStrokeRole::Accent, 4.0F, 1.0F)
                    .IsOk());
    EXPECT_TRUE(duct::dgui::DrawVerticalAccent(frame.Context(), TestRect(),
                                               duct::dgui::DguiStrokeRole::Accent, 3.0F)
                    .IsOk());
    EXPECT_TRUE(duct::dgui::DrawTextClipped(frame.Context(), TestRect(),
                                            duct::dgui::DguiTextRole::Primary, "DGUI",
                                            duct::dgui::DguiTextAlign::Center)
                    .IsOk());
    EXPECT_TRUE(duct::dgui::DrawIcon(frame.Context(), duct::ui_theme::EditorIconRole::DuctLogo,
                                     TestRect(), duct::dgui::DguiTextRole::Primary)
                    .IsOk());
    auto ended = frame.End();
    EXPECT_TRUE(ended.IsOk()) << ended.GetMessage();
    EndTestWindow();
}

TEST(DguiControls, DockspaceRequiresStableIdentityAndPositiveSize) {
    auto emptyId = duct::dgui::Dockspace(
        duct::dgui::DguiFrame{}.Context(),
        duct::dgui::DguiDockspaceDesc{.stableId = "", .size = {.x = 100.0F, .y = 100.0F}});
    ASSERT_TRUE(emptyId.IsErr());
    EXPECT_EQ(emptyId.GetError(), duct::ErrorCode::InvalidData);

    auto invalidSize =
        duct::dgui::Dockspace(duct::dgui::DguiFrame{}.Context(),
                              duct::dgui::DguiDockspaceDesc{.stableId = "duct.test.dockspace",
                                                            .size = {.x = 0.0F, .y = 100.0F}});
    ASSERT_TRUE(invalidSize.IsErr());
    EXPECT_EQ(invalidSize.GetError(), duct::ErrorCode::InvalidData);
}

TEST(DguiControls, DockspaceReturnsStableNativeIdInsideActiveWindow) {
    ImGuiContextGuard guard;
    duct::dgui::DguiRuntime runtime;
    duct::ui_theme::UiThemeRuntimeStore theme;
    duct::ui_runtime::UiIconRegistry icons;
    duct::ui_runtime::UiTexturePolicy texturePolicy;
    auto draw = MakeDrawContext(theme, icons, texturePolicy);
    ASSERT_TRUE(draw.IsOk()) << draw.GetMessage();

    BeginTestWindow();
    auto frameResult = duct::dgui::test::BeginFrame(runtime, draw.Unwrap());
    ASSERT_TRUE(frameResult.IsOk()) << frameResult.GetMessage();
    auto frame = std::move(frameResult).Unwrap();
    auto result = duct::dgui::Dockspace(
        frame.Context(), duct::dgui::DguiDockspaceDesc{.stableId = "duct.test.dockspace",
                                                       .size = {.x = 128.0F, .y = 96.0F}});
    auto aborted = frame.Abort();
    EndTestWindow();

    EXPECT_TRUE(aborted.IsOk()) << aborted.GetMessage();
    ASSERT_TRUE(result.IsOk()) << result.GetMessage();
    EXPECT_EQ(result.Unwrap().nativeId,
              static_cast<std::uint32_t>(duct::dgui::HashStableId("duct.test.dockspace")));
}

TEST(DguiDrawContracts, MeasureTextUsesRequestedFontRoleSize) {
    ImGuiContextGuard guard;
    duct::dgui::DguiRuntime runtime;
    duct::ui_theme::UiThemeRuntimeStore theme;
    duct::ui_runtime::UiIconRegistry icons;
    duct::ui_runtime::UiTexturePolicy texturePolicy;
    auto draw = MakeDrawContext(theme, icons, texturePolicy);
    ASSERT_TRUE(draw.IsOk()) << draw.GetMessage();

    BeginTestWindow();
    auto frameResult = duct::dgui::test::BeginFrame(runtime, draw.Unwrap());
    ASSERT_TRUE(frameResult.IsOk()) << frameResult.GetMessage();
    auto frame = std::move(frameResult).Unwrap();
    auto heading =
        duct::dgui::MeasureText(frame.Context(), "Project", duct::ui_theme::UiFontRole::Heading);
    auto small =
        duct::dgui::MeasureText(frame.Context(), "Project", duct::ui_theme::UiFontRole::Small);
    auto ended = frame.End();
    EXPECT_TRUE(ended.IsOk()) << ended.GetMessage();
    EndTestWindow();

    ASSERT_TRUE(heading.IsOk()) << heading.GetMessage();
    ASSERT_TRUE(small.IsOk()) << small.GetMessage();
    EXPECT_GT(heading.Unwrap().y, small.Unwrap().y);
}

TEST(DguiDrawContracts, CanvasBindsActiveFrameSerial) {
    ImGuiContextGuard guard;
    duct::dgui::DguiRuntime runtime;
    duct::ui_theme::UiThemeRuntimeStore theme;
    duct::ui_runtime::UiIconRegistry icons;
    duct::ui_runtime::UiTexturePolicy texturePolicy;
    auto draw = MakeDrawContext(theme, icons, texturePolicy);
    ASSERT_TRUE(draw.IsOk()) << draw.GetMessage();

    BeginTestWindow();
    auto frameResult = duct::dgui::test::BeginFrame(runtime, draw.Unwrap());
    ASSERT_TRUE(frameResult.IsOk()) << frameResult.GetMessage();
    auto frame = std::move(frameResult).Unwrap();

    auto canvas = duct::dgui::DguiCanvas::Create(frame);
    ASSERT_TRUE(canvas.IsOk()) << canvas.GetMessage();
    EXPECT_EQ(canvas.Unwrap().HostFrameSerial(), frame.Context().HostFrameSerial());

    auto ended = frame.End();
    EXPECT_TRUE(ended.IsOk()) << ended.GetMessage();
    EndTestWindow();
}

TEST(DguiDrawContracts, CanvasRejectsInactiveFrame) {
    duct::dgui::DguiFrame frame;

    auto canvas = duct::dgui::DguiCanvas::Create(frame);

    ASSERT_TRUE(canvas.IsErr());
    EXPECT_NE(canvas.GetMessage().find("active DguiFrame"), std::string_view::npos);
}

TEST(DguiDrawContracts, CanvasDrawPrimitivesReturnResultAndValidateResources) {
    duct::dgui::DguiCanvas inactiveCanvas;

    EXPECT_TRUE(inactiveCanvas
                    .AddRectFilled(duct::dgui::DguiVec2{1.0F, 1.0F},
                                   duct::dgui::DguiVec2{10.0F, 10.0F}, 0xFFFFFFFFU)
                    .IsErr());

    ImGuiContextGuard guard;
    duct::dgui::DguiRuntime runtime;
    duct::ui_theme::UiThemeRuntimeStore theme;
    duct::ui_runtime::UiIconRegistry icons;
    duct::ui_runtime::UiTexturePolicy texturePolicy;
    auto draw = MakeDrawContext(theme, icons, texturePolicy);
    ASSERT_TRUE(draw.IsOk()) << draw.GetMessage();

    BeginTestWindow();
    auto frameResult = duct::dgui::test::BeginFrame(runtime, draw.Unwrap());
    ASSERT_TRUE(frameResult.IsOk()) << frameResult.GetMessage();
    auto frame = std::move(frameResult).Unwrap();
    auto canvasResult = duct::dgui::DguiCanvas::Create(frame);
    ASSERT_TRUE(canvasResult.IsOk()) << canvasResult.GetMessage();
    auto canvas = std::move(canvasResult).Unwrap();

    EXPECT_TRUE(canvas
                    .AddRectFilled(duct::dgui::DguiVec2{1.0F, 1.0F},
                                   duct::dgui::DguiVec2{10.0F, 10.0F}, 0xFFFFFFFFU)
                    .IsOk());
    EXPECT_TRUE(canvas
                    .AddText(duct::ui_theme::UiFontBinding{}, duct::dgui::DguiVec2{1.0F, 1.0F},
                             0xFFFFFFFFU, "bad font")
                    .IsErr());
    EXPECT_TRUE(canvas
                    .AddImage(duct::ui_runtime::UiTextureHandle{}, duct::dgui::DguiVec2{1.0F, 1.0F},
                              duct::dgui::DguiVec2{10.0F, 10.0F}, duct::dgui::DguiUvRect{},
                              0xFFFFFFFFU)
                    .IsErr());

    auto ended = frame.End();
    EXPECT_TRUE(ended.IsOk()) << ended.GetMessage();
    EndTestWindow();
}

TEST(DguiDrawContracts, CanvasHitTargetRejectsMissingStableId) {
    ImGuiContextGuard guard;
    duct::dgui::DguiRuntime runtime;
    duct::ui_theme::UiThemeRuntimeStore theme;
    duct::ui_runtime::UiIconRegistry icons;
    duct::ui_runtime::UiTexturePolicy texturePolicy;
    auto draw = MakeDrawContext(theme, icons, texturePolicy);
    ASSERT_TRUE(draw.IsOk()) << draw.GetMessage();

    BeginTestWindow();
    auto frameResult = duct::dgui::test::BeginFrame(runtime, draw.Unwrap());
    ASSERT_TRUE(frameResult.IsOk()) << frameResult.GetMessage();
    auto frame = std::move(frameResult).Unwrap();
    auto canvasResult = duct::dgui::DguiCanvas::Create(frame);
    ASSERT_TRUE(canvasResult.IsOk()) << canvasResult.GetMessage();
    auto canvas = std::move(canvasResult).Unwrap();

    auto hit = canvas.HitTarget(duct::dgui::DguiHitTargetDesc{
        .rect =
            duct::dgui::DguiRect{.min = {.x = 1.0F, .y = 1.0F}, .max = {.x = 20.0F, .y = 20.0F}},
    });
    EXPECT_TRUE(hit.IsErr());

    auto ended = frame.End();
    EXPECT_TRUE(ended.IsOk()) << ended.GetMessage();
    EndTestWindow();
}

TEST(DguiDrawContracts, ControlScopesRejectMissingStableId) {
    ImGuiContextGuard guard;
    duct::dgui::DguiRuntime runtime;
    duct::ui_theme::UiThemeRuntimeStore theme;
    duct::ui_runtime::UiIconRegistry icons;
    duct::ui_runtime::UiTexturePolicy texturePolicy;
    auto draw = MakeDrawContext(theme, icons, texturePolicy);
    ASSERT_TRUE(draw.IsOk()) << draw.GetMessage();

    BeginTestWindow();
    auto frameResult = duct::dgui::test::BeginFrame(runtime, draw.Unwrap());
    ASSERT_TRUE(frameResult.IsOk()) << frameResult.GetMessage();
    auto frame = std::move(frameResult).Unwrap();
    auto popup = duct::dgui::DguiPopupScope::Begin(frame.Context(), duct::dgui::DguiPopupDesc{});
    auto modal =
        duct::dgui::DguiPopupScope::BeginModal(frame.Context(), duct::dgui::DguiPopupDesc{});
    auto child = duct::dgui::DguiChildScope::Begin(
        frame.Context(), duct::dgui::DguiChildDesc{.size = duct::dgui::DguiVec2{40.0F, 40.0F}});
    auto open = duct::dgui::OpenPopup(frame.Context(), {});
    auto query = duct::dgui::IsPopupOpen(frame.Context(), {});

    EXPECT_TRUE(popup.IsErr());
    EXPECT_TRUE(modal.IsErr());
    EXPECT_TRUE(child.IsErr());
    EXPECT_TRUE(open.IsErr());
    EXPECT_TRUE(query.IsErr());

    auto ended = frame.End();
    EXPECT_TRUE(ended.IsOk()) << ended.GetMessage();
    EndTestWindow();
}

TEST(DguiDrawContracts, ControlsInputAndSelectValidatePublicDesc) {
    ImGuiContextGuard guard;
    duct::dgui::DguiRuntime runtime;
    duct::ui_theme::UiThemeRuntimeStore theme;
    duct::ui_runtime::UiIconRegistry icons;
    duct::ui_runtime::UiTexturePolicy texturePolicy;
    auto draw = MakeDrawContext(theme, icons, texturePolicy);
    ASSERT_TRUE(draw.IsOk()) << draw.GetMessage();

    BeginTestWindow();
    auto frameResult = duct::dgui::test::BeginFrame(runtime, draw.Unwrap());
    ASSERT_TRUE(frameResult.IsOk()) << frameResult.GetMessage();
    auto frame = std::move(frameResult).Unwrap();
    auto missingBuffer = duct::dgui::TextInput(frame.Context(), duct::dgui::DguiTextInputDesc{
                                                                    .stableId = "test.input",
                                                                });
    auto missingId = duct::dgui::SelectOption(frame.Context(), duct::dgui::DguiSelectOptionDesc{
                                                                   .label = "Option",
                                                               });
    auto missingLabel = duct::dgui::SelectOption(frame.Context(), duct::dgui::DguiSelectOptionDesc{
                                                                      .stableId = "test.option",
                                                                  });
    auto selectedOption =
        duct::dgui::SelectOption(frame.Context(), duct::dgui::DguiSelectOptionDesc{
                                                      .stableId = "test.option.selected",
                                                      .label = "Selected option",
                                                      .selected = true,
                                                  });

    EXPECT_TRUE(missingBuffer.IsErr());
    EXPECT_TRUE(missingId.IsErr());
    EXPECT_TRUE(missingLabel.IsErr());
    ASSERT_TRUE(selectedOption.IsOk()) << selectedOption.GetMessage();
    EXPECT_TRUE(selectedOption.Unwrap().selected);

    auto ended = frame.End();
    EXPECT_TRUE(ended.IsOk()) << ended.GetMessage();
    EndTestWindow();
}

TEST(DguiDrawContracts, FrameEndRejectsOpenSemanticScope) {
    ImGuiContextGuard guard;
    duct::dgui::DguiRuntime runtime;
    duct::ui_theme::UiThemeRuntimeStore theme;
    duct::ui_runtime::UiIconRegistry icons;
    duct::ui_runtime::UiTexturePolicy texturePolicy;
    auto draw = MakeDrawContext(theme, icons, texturePolicy);
    ASSERT_TRUE(draw.IsOk()) << draw.GetMessage();

    BeginTestWindow();
    auto frameResult = duct::dgui::test::BeginFrame(runtime, draw.Unwrap());
    ASSERT_TRUE(frameResult.IsOk()) << frameResult.GetMessage();
    auto frame = std::move(frameResult).Unwrap();

    auto styleResult = duct::dgui::DguiStyleScope::Begin(
        frame.Context(), duct::dgui::DguiStyleScopeDesc{
                             .preset = duct::dgui::DguiStylePreset::TransparentInput,
                             .padding = duct::dgui::DguiVec2{2.0F, 2.0F},
                         });
    ASSERT_TRUE(styleResult.IsOk()) << styleResult.GetMessage();
    auto style = std::move(styleResult).Unwrap();

    auto blocked = frame.End();
    EXPECT_TRUE(blocked.IsErr());
    EXPECT_TRUE(style.End().IsOk());

    auto ended = frame.End();
    EXPECT_TRUE(ended.IsOk()) << ended.GetMessage();
    EndTestWindow();
}

TEST(DguiDrawContracts, FrameAbortUnwindsSemanticScopes) {
    ImGuiContextGuard guard;
    duct::dgui::DguiRuntime runtime;
    duct::ui_theme::UiThemeRuntimeStore theme;
    duct::ui_runtime::UiIconRegistry icons;
    duct::ui_runtime::UiTexturePolicy texturePolicy;
    auto draw = MakeDrawContext(theme, icons, texturePolicy);
    ASSERT_TRUE(draw.IsOk()) << draw.GetMessage();

    BeginTestWindow();
    auto frameResult = duct::dgui::test::BeginFrame(runtime, draw.Unwrap());
    ASSERT_TRUE(frameResult.IsOk()) << frameResult.GetMessage();
    auto frame = std::move(frameResult).Unwrap();

    {
        auto styleResult = duct::dgui::DguiStyleScope::Begin(
            frame.Context(), duct::dgui::DguiStyleScopeDesc{
                                 .preset = duct::dgui::DguiStylePreset::ChildList,
                                 .padding = duct::dgui::DguiVec2{2.0F, 2.0F},
                             });
        ASSERT_TRUE(styleResult.IsOk()) << styleResult.GetMessage();
        auto style = std::move(styleResult).Unwrap();
        auto childResult = duct::dgui::DguiChildScope::Begin(
            frame.Context(), duct::dgui::DguiChildDesc{
                                 .stableId = "duct.test.abort.child",
                                 .size = duct::dgui::DguiVec2{48.0F, 48.0F},
                             });
        ASSERT_TRUE(childResult.IsOk()) << childResult.GetMessage();
        auto child = std::move(childResult).Unwrap();

        auto aborted = frame.Abort();
        EXPECT_TRUE(aborted.IsOk()) << aborted.GetMessage();
    }

    EndTestWindow();
}

TEST(DguiDrawContracts, FrameEndRejectsOpenGroupAndTreeScopes) {
    ImGuiContextGuard guard;
    duct::dgui::DguiRuntime runtime;
    duct::ui_theme::UiThemeRuntimeStore theme;
    duct::ui_runtime::UiIconRegistry icons;
    duct::ui_runtime::UiTexturePolicy texturePolicy;
    auto draw = MakeDrawContext(theme, icons, texturePolicy);
    ASSERT_TRUE(draw.IsOk()) << draw.GetMessage();

    BeginTestWindow();
    auto frameResult = duct::dgui::test::BeginFrame(runtime, draw.Unwrap());
    ASSERT_TRUE(frameResult.IsOk()) << frameResult.GetMessage();
    auto frame = std::move(frameResult).Unwrap();

    auto groupResult = duct::dgui::DguiGroupScope::Begin(frame.Context());
    ASSERT_TRUE(groupResult.IsOk()) << groupResult.GetMessage();
    auto group = std::move(groupResult).Unwrap();
    auto treeResult = duct::dgui::DguiTreeNodeScope::Begin(
        frame.Context(), duct::dgui::DguiTreeNodeDesc{.stableId = "scene.entity.open-scope",
                                                      .label = "Entity",
                                                      .defaultOpen = true});
    ASSERT_TRUE(treeResult.IsOk()) << treeResult.GetMessage();
    auto tree = std::move(treeResult).Unwrap();
    ASSERT_TRUE(tree.IsOpen());

    auto blocked = frame.End();
    EXPECT_TRUE(blocked.IsErr());
    EXPECT_TRUE(tree.End().IsOk());
    EXPECT_TRUE(group.End().IsOk());

    auto ended = frame.End();
    EXPECT_TRUE(ended.IsOk()) << ended.GetMessage();
    EndTestWindow();
}

TEST(DguiDrawContracts, FrameAbortUnwindsGroupAndTreeScopes) {
    ImGuiContextGuard guard;
    duct::dgui::DguiRuntime runtime;
    duct::ui_theme::UiThemeRuntimeStore theme;
    duct::ui_runtime::UiIconRegistry icons;
    duct::ui_runtime::UiTexturePolicy texturePolicy;
    auto draw = MakeDrawContext(theme, icons, texturePolicy);
    ASSERT_TRUE(draw.IsOk()) << draw.GetMessage();

    BeginTestWindow();
    auto frameResult = duct::dgui::test::BeginFrame(runtime, draw.Unwrap());
    ASSERT_TRUE(frameResult.IsOk()) << frameResult.GetMessage();
    auto frame = std::move(frameResult).Unwrap();

    {
        auto groupResult = duct::dgui::DguiGroupScope::Begin(frame.Context());
        ASSERT_TRUE(groupResult.IsOk()) << groupResult.GetMessage();
        auto group = std::move(groupResult).Unwrap();
        auto treeResult = duct::dgui::DguiTreeNodeScope::Begin(
            frame.Context(), duct::dgui::DguiTreeNodeDesc{
                                 .stableId = "scene.entity.abort-scope",
                                 .label = "Entity",
                                 .defaultOpen = true,
                             });
        ASSERT_TRUE(treeResult.IsOk()) << treeResult.GetMessage();
        auto tree = std::move(treeResult).Unwrap();
        ASSERT_TRUE(tree.IsOpen());

        auto aborted = frame.Abort();
        EXPECT_TRUE(aborted.IsOk()) << aborted.GetMessage();
    }

    EndTestWindow();
}

TEST(DguiDrawContracts, FrameEndRejectsOpenDisabledScope) {
    ImGuiContextGuard guard;
    duct::dgui::DguiRuntime runtime;
    duct::ui_theme::UiThemeRuntimeStore theme;
    duct::ui_runtime::UiIconRegistry icons;
    duct::ui_runtime::UiTexturePolicy texturePolicy;
    auto draw = MakeDrawContext(theme, icons, texturePolicy);
    ASSERT_TRUE(draw.IsOk()) << draw.GetMessage();

    BeginTestWindow();
    auto frameResult = duct::dgui::test::BeginFrame(runtime, draw.Unwrap());
    ASSERT_TRUE(frameResult.IsOk()) << frameResult.GetMessage();
    auto frame = std::move(frameResult).Unwrap();
    auto disabledResult = duct::dgui::DguiDisabledScope::Begin(frame.Context());
    ASSERT_TRUE(disabledResult.IsOk()) << disabledResult.GetMessage();
    auto disabled = std::move(disabledResult).Unwrap();

    auto blocked = frame.End();
    EXPECT_TRUE(blocked.IsErr());
    EXPECT_TRUE(disabled.End().IsOk());

    auto ended = frame.End();
    EXPECT_TRUE(ended.IsOk()) << ended.GetMessage();
    EndTestWindow();
}

TEST(DguiDrawContracts, FrameAbortUnwindsDisabledScope) {
    ImGuiContextGuard guard;
    duct::dgui::DguiRuntime runtime;
    duct::ui_theme::UiThemeRuntimeStore theme;
    duct::ui_runtime::UiIconRegistry icons;
    duct::ui_runtime::UiTexturePolicy texturePolicy;
    auto draw = MakeDrawContext(theme, icons, texturePolicy);
    ASSERT_TRUE(draw.IsOk()) << draw.GetMessage();

    BeginTestWindow();
    auto frameResult = duct::dgui::test::BeginFrame(runtime, draw.Unwrap());
    ASSERT_TRUE(frameResult.IsOk()) << frameResult.GetMessage();
    auto frame = std::move(frameResult).Unwrap();

    {
        auto disabledResult = duct::dgui::DguiDisabledScope::Begin(frame.Context());
        ASSERT_TRUE(disabledResult.IsOk()) << disabledResult.GetMessage();
        auto disabled = std::move(disabledResult).Unwrap();

        auto aborted = frame.Abort();
        EXPECT_TRUE(aborted.IsOk()) << aborted.GetMessage();
    }

    EndTestWindow();
}

TEST(DguiDrawContracts, CanvasClipScopeValidatesRectangle) {
    ImGuiContextGuard guard;
    duct::dgui::DguiRuntime runtime;
    duct::ui_theme::UiThemeRuntimeStore theme;
    duct::ui_runtime::UiIconRegistry icons;
    duct::ui_runtime::UiTexturePolicy texturePolicy;
    auto draw = MakeDrawContext(theme, icons, texturePolicy);
    ASSERT_TRUE(draw.IsOk()) << draw.GetMessage();

    BeginTestWindow();
    auto frameResult = duct::dgui::test::BeginFrame(runtime, draw.Unwrap());
    ASSERT_TRUE(frameResult.IsOk()) << frameResult.GetMessage();
    auto frame = std::move(frameResult).Unwrap();
    auto canvasResult = duct::dgui::DguiCanvas::Create(frame);
    ASSERT_TRUE(canvasResult.IsOk()) << canvasResult.GetMessage();
    auto canvas = std::move(canvasResult).Unwrap();

    auto invalid = canvas.BeginClipScope(duct::dgui::DguiCanvasClipScopeDesc{
        .min = {.x = 10.0F, .y = 10.0F},
        .max = {.x = 10.0F, .y = 20.0F},
    });
    auto valid = canvas.BeginClipScope(duct::dgui::DguiCanvasClipScopeDesc{
        .min = {.x = 1.0F, .y = 1.0F},
        .max = {.x = 20.0F, .y = 20.0F},
    });

    EXPECT_TRUE(invalid.IsErr());
    ASSERT_TRUE(valid.IsOk()) << valid.GetMessage();
    auto scope = std::move(valid).Unwrap();
    EXPECT_TRUE(scope.IsActive());
    EXPECT_TRUE(scope.End().IsOk());
    EXPECT_FALSE(scope.IsActive());

    auto ended = frame.End();
    EXPECT_TRUE(ended.IsOk()) << ended.GetMessage();
    EndTestWindow();
}

TEST(DguiDrawContracts, FrameEndRejectsOpenCanvasClipScope) {
    ImGuiContextGuard guard;
    duct::dgui::DguiRuntime runtime;
    duct::ui_theme::UiThemeRuntimeStore theme;
    duct::ui_runtime::UiIconRegistry icons;
    duct::ui_runtime::UiTexturePolicy texturePolicy;
    auto draw = MakeDrawContext(theme, icons, texturePolicy);
    ASSERT_TRUE(draw.IsOk()) << draw.GetMessage();

    BeginTestWindow();
    auto frameResult = duct::dgui::test::BeginFrame(runtime, draw.Unwrap());
    ASSERT_TRUE(frameResult.IsOk()) << frameResult.GetMessage();
    auto frame = std::move(frameResult).Unwrap();
    auto canvasResult = duct::dgui::DguiCanvas::Create(frame);
    ASSERT_TRUE(canvasResult.IsOk()) << canvasResult.GetMessage();
    auto canvas = std::move(canvasResult).Unwrap();
    auto clipResult = canvas.BeginClipScope(duct::dgui::DguiCanvasClipScopeDesc{
        .min = {.x = 1.0F, .y = 1.0F},
        .max = {.x = 20.0F, .y = 20.0F},
    });
    ASSERT_TRUE(clipResult.IsOk()) << clipResult.GetMessage();
    auto clip = std::move(clipResult).Unwrap();

    auto blocked = frame.End();
    EXPECT_TRUE(blocked.IsErr());
    EXPECT_TRUE(clip.End().IsOk());

    auto ended = frame.End();
    EXPECT_TRUE(ended.IsOk()) << ended.GetMessage();
    EndTestWindow();
}

TEST(DguiDrawContracts, FrameAbortUnwindsCanvasClipScope) {
    ImGuiContextGuard guard;
    duct::dgui::DguiRuntime runtime;
    duct::ui_theme::UiThemeRuntimeStore theme;
    duct::ui_runtime::UiIconRegistry icons;
    duct::ui_runtime::UiTexturePolicy texturePolicy;
    auto draw = MakeDrawContext(theme, icons, texturePolicy);
    ASSERT_TRUE(draw.IsOk()) << draw.GetMessage();

    BeginTestWindow();
    auto frameResult = duct::dgui::test::BeginFrame(runtime, draw.Unwrap());
    ASSERT_TRUE(frameResult.IsOk()) << frameResult.GetMessage();
    auto frame = std::move(frameResult).Unwrap();
    auto canvasResult = duct::dgui::DguiCanvas::Create(frame);
    ASSERT_TRUE(canvasResult.IsOk()) << canvasResult.GetMessage();
    auto canvas = std::move(canvasResult).Unwrap();

    {
        auto clipResult = canvas.BeginClipScope(duct::dgui::DguiCanvasClipScopeDesc{
            .min = {.x = 1.0F, .y = 1.0F},
            .max = {.x = 20.0F, .y = 20.0F},
        });
        ASSERT_TRUE(clipResult.IsOk()) << clipResult.GetMessage();
        auto clip = std::move(clipResult).Unwrap();

        auto aborted = frame.Abort();
        EXPECT_TRUE(aborted.IsOk()) << aborted.GetMessage();
    }

    EndTestWindow();
}

TEST(DguiDrawContracts, ControlLayoutRequiresActiveContext) {
    auto inactiveFrame = duct::dgui::DguiFrame{};
    const auto& context = inactiveFrame.Context();

    EXPECT_TRUE(
        duct::dgui::SetCursorScreenPosition(context, duct::dgui::DguiVec2{1.0F, 1.0F}).IsErr());
    EXPECT_TRUE(duct::dgui::SetNextItemWidth(context, 10.0F).IsErr());
    EXPECT_TRUE(
        duct::dgui::SetNextWindowPosition(context, duct::dgui::DguiVec2{1.0F, 1.0F}).IsErr());
    EXPECT_TRUE(duct::dgui::SetNextWindowSize(context, duct::dgui::DguiVec2{10.0F, 10.0F}).IsErr());
    EXPECT_TRUE(duct::dgui::Spacing(context).IsErr());
    EXPECT_TRUE(
        duct::dgui::KeyPressed(inactiveFrame.Context(), duct::dgui::DguiKey::Escape).IsErr());
    EXPECT_TRUE(duct::dgui::Dummy(context, duct::dgui::DguiVec2{1.0F, 1.0F}).IsErr());
}

TEST(DguiDrawContracts, CanvasLayoutAndDguiKeyQueriesValidatePublicInputs) {
    ImGuiContextGuard guard;
    duct::dgui::DguiRuntime runtime;
    duct::ui_theme::UiThemeRuntimeStore theme;
    duct::ui_runtime::UiIconRegistry icons;
    duct::ui_runtime::UiTexturePolicy texturePolicy;
    auto draw = MakeDrawContext(theme, icons, texturePolicy);
    ASSERT_TRUE(draw.IsOk()) << draw.GetMessage();

    BeginTestWindow();
    auto frameResult = duct::dgui::test::BeginFrame(runtime, draw.Unwrap());
    ASSERT_TRUE(frameResult.IsOk()) << frameResult.GetMessage();
    auto frame = std::move(frameResult).Unwrap();

    const float nan = std::numeric_limits<float>::quiet_NaN();
    EXPECT_TRUE(
        duct::dgui::SetCursorScreenPosition(frame.Context(), duct::dgui::DguiVec2{nan, 0.0F})
            .IsErr());
    EXPECT_TRUE(duct::dgui::SetNextItemWidth(frame.Context(), -1.0F).IsErr());
    EXPECT_TRUE(duct::dgui::SetNextWindowPosition(frame.Context(), duct::dgui::DguiVec2{0.0F, nan})
                    .IsErr());
    EXPECT_TRUE(
        duct::dgui::SetNextWindowSize(frame.Context(), duct::dgui::DguiVec2{-1.0F, 10.0F}).IsErr());
    EXPECT_TRUE(duct::dgui::Dummy(frame.Context(), duct::dgui::DguiVec2{1.0F, -1.0F}).IsErr());

    EXPECT_TRUE(
        duct::dgui::SetCursorScreenPosition(frame.Context(), duct::dgui::DguiVec2{4.0F, 4.0F})
            .IsOk());
    EXPECT_TRUE(duct::dgui::SetNextItemWidth(frame.Context(), 20.0F).IsOk());
    EXPECT_TRUE(duct::dgui::SetNextWindowPosition(frame.Context(), duct::dgui::DguiVec2{8.0F, 8.0F})
                    .IsOk());
    EXPECT_TRUE(
        duct::dgui::SetNextWindowSize(frame.Context(), duct::dgui::DguiVec2{40.0F, 0.0F}).IsOk());
    EXPECT_TRUE(duct::dgui::Spacing(frame.Context()).IsOk());
    auto key = duct::dgui::KeyPressed(frame.Context(), duct::dgui::DguiKey::Escape);
    ASSERT_TRUE(key.IsOk()) << key.GetMessage();
    EXPECT_FALSE(key.Unwrap().pressed);
    EXPECT_TRUE(duct::dgui::Dummy(frame.Context(), duct::dgui::DguiVec2{1.0F, 1.0F}).IsOk());

    auto ended = frame.End();
    EXPECT_TRUE(ended.IsOk()) << ended.GetMessage();
    EndTestWindow();
}

TEST(DguiDrawContracts, MenuScopesRequireActiveWindowAndUseRaii) {
    auto missing = duct::dgui::DguiMenuBarScope::Begin(duct::dgui::DguiFrame{}.Context());
    ASSERT_TRUE(missing.IsErr());

    ImGuiContextGuard guard;
    duct::dgui::DguiRuntime runtime;
    duct::ui_theme::UiThemeRuntimeStore theme;
    duct::ui_runtime::UiIconRegistry icons;
    duct::ui_runtime::UiTexturePolicy texturePolicy;
    auto draw = MakeDrawContext(theme, icons, texturePolicy);
    ASSERT_TRUE(draw.IsOk()) << draw.GetMessage();

    ImGui::NewFrame();
    auto frameResult = duct::dgui::test::BeginFrame(runtime, draw.Unwrap());
    ASSERT_TRUE(frameResult.IsOk()) << frameResult.GetMessage();
    auto frame = std::move(frameResult).Unwrap();
    auto windowResult = duct::dgui::DguiWindowScope::Begin(
        frame, duct::dgui::DguiWindowDesc{.stableId = "duct.test.menu.window",
                                          .title = "Menu Window",
                                          .noSavedState = true,
                                          .menuBar = true});
    ASSERT_TRUE(windowResult.IsOk()) << windowResult.GetMessage();
    auto window = std::move(windowResult).Unwrap();
    ASSERT_TRUE(window.IsActive());

    auto missingMenu = duct::dgui::DguiMenuScope::Begin(frame.Context(), "");
    EXPECT_TRUE(missingMenu.IsErr());

    auto menuBarResult = duct::dgui::DguiMenuBarScope::Begin(frame.Context());
    ASSERT_TRUE(menuBarResult.IsOk()) << menuBarResult.GetMessage();
    auto menuBar = std::move(menuBarResult).Unwrap();
    if (menuBar.IsVisible()) {
        auto menuResult = duct::dgui::DguiMenuScope::Begin(frame.Context(), "File");
        ASSERT_TRUE(menuResult.IsOk()) << menuResult.GetMessage();
        auto menu = std::move(menuResult).Unwrap();
        if (menu.IsVisible()) {
            auto missingItem =
                duct::dgui::MenuItem(frame.Context(), duct::dgui::DguiMenuItemDesc{});
            EXPECT_TRUE(missingItem.IsErr());
            auto item = duct::dgui::MenuItem(
                frame.Context(),
                duct::dgui::DguiMenuItemDesc{.label = "Save", .shortcut = "Ctrl+S"});
            ASSERT_TRUE(item.IsOk()) << item.GetMessage();
            EXPECT_FALSE(item.Unwrap().activated);
            EXPECT_TRUE(menu.End().IsOk());
        }
        EXPECT_TRUE(menuBar.End().IsOk());
    }

    EXPECT_TRUE(window.End().IsOk());
    auto ended = frame.End();
    EXPECT_TRUE(ended.IsOk()) << ended.GetMessage();
    ImGui::Render();
}

TEST(DguiDrawContracts, TreeNodeScopeRequiresStableIdentityAndUsesRaii) {
    ImGuiContextGuard guard;
    duct::dgui::DguiRuntime runtime;
    duct::ui_theme::UiThemeRuntimeStore theme;
    duct::ui_runtime::UiIconRegistry icons;
    duct::ui_runtime::UiTexturePolicy texturePolicy;
    auto draw = MakeDrawContext(theme, icons, texturePolicy);
    ASSERT_TRUE(draw.IsOk()) << draw.GetMessage();

    BeginTestWindow();
    auto frameResult = duct::dgui::test::BeginFrame(runtime, draw.Unwrap());
    ASSERT_TRUE(frameResult.IsOk()) << frameResult.GetMessage();
    auto frame = std::move(frameResult).Unwrap();

    auto missingId = duct::dgui::DguiTreeNodeScope::Begin(
        frame.Context(), duct::dgui::DguiTreeNodeDesc{.label = "Entity"});
    auto missingLabel = duct::dgui::DguiTreeNodeScope::Begin(
        frame.Context(), duct::dgui::DguiTreeNodeDesc{.stableId = "scene.entity.test"});
    auto valid = duct::dgui::DguiTreeNodeScope::Begin(
        frame.Context(), duct::dgui::DguiTreeNodeDesc{.stableId = "scene.entity.test",
                                                      .label = "Entity",
                                                      .defaultOpen = true});

    EXPECT_TRUE(missingId.IsErr());
    EXPECT_TRUE(missingLabel.IsErr());
    ASSERT_TRUE(valid.IsOk()) << valid.GetMessage();
    auto scope = std::move(valid).Unwrap();
    EXPECT_TRUE(scope.IsOpen());
    EXPECT_FALSE(scope.WasClicked());
    EXPECT_TRUE(scope.End().IsOk());

    auto ended = frame.End();
    EXPECT_TRUE(ended.IsOk()) << ended.GetMessage();
    EndTestWindow();
}

TEST(DguiDrawContracts, PropertyEditControlsRequireStableIdentity) {
    ImGuiContextGuard guard;
    duct::dgui::DguiRuntime runtime;
    duct::ui_theme::UiThemeRuntimeStore theme;
    duct::ui_runtime::UiIconRegistry icons;
    duct::ui_runtime::UiTexturePolicy texturePolicy;
    auto draw = MakeDrawContext(theme, icons, texturePolicy);
    ASSERT_TRUE(draw.IsOk()) << draw.GetMessage();

    BeginTestWindow();
    auto frameResult = duct::dgui::test::BeginFrame(runtime, draw.Unwrap());
    ASSERT_TRUE(frameResult.IsOk()) << frameResult.GetMessage();
    auto frame = std::move(frameResult).Unwrap();

    auto missingBool = duct::dgui::BoolEdit(
        frame.Context(), duct::dgui::DguiBoolEditDesc{.label = "Enabled", .value = true});
    auto missingInt = duct::dgui::Int32Edit(
        frame.Context(), duct::dgui::DguiInt32EditDesc{.label = "Count", .value = 1});
    auto missingFloat = duct::dgui::FloatEdit(
        frame.Context(), duct::dgui::DguiFloatEditDesc{.label = "Speed", .value = 1.0F});
    auto missingFloat3 = duct::dgui::Float3Edit(
        frame.Context(), duct::dgui::DguiFloat3EditDesc{.label = "Position"});

    EXPECT_TRUE(missingBool.IsErr());
    EXPECT_TRUE(missingInt.IsErr());
    EXPECT_TRUE(missingFloat.IsErr());
    EXPECT_TRUE(missingFloat3.IsErr());

    auto valid = duct::dgui::FloatEdit(
        frame.Context(), duct::dgui::DguiFloatEditDesc{
                             .stableId = "inspector.speed", .label = "Speed", .value = 1.0F});
    ASSERT_TRUE(valid.IsOk()) << valid.GetMessage();
    EXPECT_FALSE(valid.Unwrap().changed);

    auto ended = frame.End();
    EXPECT_TRUE(ended.IsOk()) << ended.GetMessage();
    EndTestWindow();
}
