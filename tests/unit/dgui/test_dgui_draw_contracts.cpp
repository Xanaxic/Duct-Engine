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
#include <imgui_internal.h>

#include <algorithm>
#include <array>
#include <iterator>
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
                duct::ErrorCode::InvalidData, "FontResolver: invalid font spec",
                duct::ErrorSubsystem::Editor);
        }
        return duct::Result<duct::ui_theme::UiFontBinding>::Ok(duct::ui_theme::UiFontBinding{
            .handle = duct::ui_theme::UiFontHandle{.slot = 1, .generation = 1},
            .sizePx = spec.sizePx});
    }
};

class ImGuiContextGuard {
  public:
    ImGuiContextGuard() {
        IMGUI_CHECKVERSION();
        context_ = ImGui::CreateContext();
        ImGui::SetCurrentContext(context_);
        duct::dgui::test::AddLogicalTestFont();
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
    auto source = duct::ui_theme::MakeThemeSource(duct::ui_theme::UiThemeId::EditorGraphite);
    if (source.IsErr()) {
        return duct::Result<duct::ui_runtime::UiDrawContext>::Err(std::move(source).TakeError());
    }
    auto tokens = duct::ui_theme::ResolveThemeTokens(source.Unwrap(), fonts, 1.0F, 1.0F);
    if (tokens.IsErr()) {
        return duct::Result<duct::ui_runtime::UiDrawContext>::Err(std::move(tokens).TakeError());
    }
    auto themeResult = theme.Apply(tokens.Unwrap());
    if (themeResult.IsErr()) {
        return duct::Result<duct::ui_runtime::UiDrawContext>::Err(
            std::move(themeResult).TakeError());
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
            std::move(iconResult).TakeError());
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
            std::move(policyResult).TakeError());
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

[[nodiscard]] auto IsValidUtf8(std::string_view text) noexcept -> bool {
    std::size_t index = 0;
    while (index < text.size()) {
        const auto lead = static_cast<unsigned char>(text[index]);
        std::size_t length = 0;
        if (lead <= 0x7FU) {
            length = 1;
        } else if ((lead & 0xE0U) == 0xC0U) {
            length = 2;
        } else if ((lead & 0xF0U) == 0xE0U) {
            length = 3;
        } else if ((lead & 0xF8U) == 0xF0U) {
            length = 4;
        } else {
            return false;
        }
        if (index + length > text.size()) {
            return false;
        }
        for (std::size_t continuation = 1; continuation < length; ++continuation) {
            if ((static_cast<unsigned char>(text[index + continuation]) & 0xC0U) != 0x80U) {
                return false;
            }
        }
        index += length;
    }
    return true;
}

[[nodiscard]] auto DrawViewportImageFrame(duct::dgui::DguiRuntime& runtime,
                                          const duct::ui_runtime::UiDrawContext& draw)
    -> duct::Result<duct::dgui::DguiViewportImageResult> {
    BeginTestWindow();
    auto frameResult = duct::dgui::test::BeginFrame(runtime, draw);
    if (frameResult.IsErr()) {
        EndTestWindow();
        return duct::Result<duct::dgui::DguiViewportImageResult>::Err(
            std::move(frameResult).TakeError());
    }
    auto frame = std::move(frameResult).Unwrap();
    auto canvasResult = duct::dgui::DguiCanvas::Create(frame);
    if (canvasResult.IsErr()) {
        auto aborted = frame.Abort();
        EndTestWindow();
        if (aborted.IsErr()) {
            return duct::Result<duct::dgui::DguiViewportImageResult>::Err(
                std::move(aborted).TakeError());
        }
        return duct::Result<duct::dgui::DguiViewportImageResult>::Err(
            std::move(canvasResult).TakeError());
    }
    auto image = canvasResult.Unwrap().ViewportImage(duct::dgui::DguiViewportImageDesc{
        .id = duct::dgui::DguiId{.value = "duct.test.viewport.image"},
        .texture = duct::ui_runtime::UiTextureHandle::Unpack(0x0000000100000001ULL),
        .rect =
            duct::dgui::DguiRect{.min = {.x = 16.0F, .y = 20.0F}, .max = {.x = 112.0F, .y = 76.0F}},
    });
    auto ended = frame.End();
    EndTestWindow();
    if (image.IsErr()) {
        return image;
    }
    if (ended.IsErr()) {
        return duct::Result<duct::dgui::DguiViewportImageResult>::Err(std::move(ended).TakeError());
    }
    return image;
}

} // namespace

TEST(DguiDrawContracts, InvalidContextReturnsErr) {
    auto result = duct::dgui::DrawBorder(duct::dgui::DguiFrame{}.Context(), TestRect(),
                                         duct::dgui::DguiStrokeRole::Subtle, 0.0F, 1.0F);

    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError().Code(), duct::ErrorCode::InvalidData);
}

TEST(DguiDrawContracts, MainViewportResizePresentationRequiresActiveFrame) {
    auto result = duct::dgui::DguiFrame{}.DrawMainViewportResizePresentation(
        duct::dgui::DguiMainViewportResizePresentationDesc{.label = "Resizing..."});

    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError().Code(), duct::ErrorCode::InvalidState);
}

TEST(DguiDrawContracts, MainViewportResizePresentationRejectsInvalidDescription) {
    ImGuiContextGuard guard;
    duct::dgui::DguiRuntime runtime;
    duct::ui_theme::UiThemeRuntimeStore theme;
    duct::ui_runtime::UiIconRegistry icons;
    duct::ui_runtime::UiTexturePolicy texturePolicy;
    auto draw = MakeDrawContext(theme, icons, texturePolicy);
    ASSERT_TRUE(draw.IsOk()) << draw.GetError().Message();

    ImGui::NewFrame();
    auto frameResult = duct::dgui::test::BeginFrame(runtime, draw.Unwrap());
    ASSERT_TRUE(frameResult.IsOk()) << frameResult.GetError().Message();
    auto frame = std::move(frameResult).Unwrap();
    auto result = frame.DrawMainViewportResizePresentation({});
    auto aborted = frame.Abort();
    ImGui::EndFrame();

    EXPECT_TRUE(aborted.IsOk()) << aborted.GetError().Message();
    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError().Code(), duct::ErrorCode::InvalidData);
}

TEST(DguiDrawContracts, MainViewportResizePresentationRejectsTransparentBackground) {
    ImGuiContextGuard guard;
    duct::dgui::DguiRuntime runtime;
    duct::ui_theme::UiThemeRuntimeStore theme;
    duct::ui_runtime::UiIconRegistry icons;
    duct::ui_runtime::UiTexturePolicy texturePolicy;
    auto draw = MakeDrawContext(theme, icons, texturePolicy);
    ASSERT_TRUE(draw.IsOk()) << draw.GetError().Message();

    ImGui::NewFrame();
    auto frameResult = duct::dgui::test::BeginFrame(runtime, draw.Unwrap());
    ASSERT_TRUE(frameResult.IsOk()) << frameResult.GetError().Message();
    auto frame = std::move(frameResult).Unwrap();
    auto result =
        frame.DrawMainViewportResizePresentation(duct::dgui::DguiMainViewportResizePresentationDesc{
            .label = "Resizing...", .backgroundColor = 0x00131313U});
    auto aborted = frame.Abort();
    ImGui::EndFrame();

    EXPECT_TRUE(aborted.IsOk()) << aborted.GetError().Message();
    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError().Code(), duct::ErrorCode::InvalidData);
}

TEST(DguiDrawContracts, MainViewportResizePresentationUsesForegroundDrawList) {
    ImGuiContextGuard guard;
    duct::dgui::DguiRuntime runtime;
    duct::ui_theme::UiThemeRuntimeStore theme;
    duct::ui_runtime::UiIconRegistry icons;
    duct::ui_runtime::UiTexturePolicy texturePolicy;
    auto draw = MakeDrawContext(theme, icons, texturePolicy);
    ASSERT_TRUE(draw.IsOk()) << draw.GetError().Message();

    ImGui::NewFrame();
    auto frameResult = duct::dgui::test::BeginFrame(runtime, draw.Unwrap());
    ASSERT_TRUE(frameResult.IsOk()) << frameResult.GetError().Message();
    auto frame = std::move(frameResult).Unwrap();
    ImDrawList* foreground = ImGui::GetForegroundDrawList(ImGui::GetMainViewport());
    ASSERT_NE(foreground, nullptr);
    const int verticesBefore = foreground->VtxBuffer.Size;
    const int indicesBefore = foreground->IdxBuffer.Size;

    auto result =
        frame.DrawMainViewportResizePresentation(duct::dgui::DguiMainViewportResizePresentationDesc{
            .label = "Resizing...",
            .backgroundColor = IM_COL32(19, 19, 18, 255),
            .labelColor = IM_COL32(214, 214, 210, 255),
        });

    ASSERT_TRUE(result.IsOk()) << result.GetError().Message();
    EXPECT_GT(foreground->VtxBuffer.Size, verticesBefore + 4);
    EXPECT_GT(foreground->IdxBuffer.Size, indicesBefore + 6);
    ASSERT_GT(foreground->CmdBuffer.Size, 0);
    EXPECT_EQ(foreground->VtxBuffer[verticesBefore].col, IM_COL32(19, 19, 18, 255));
    auto ended = frame.End();
    ImGui::Render();
    EXPECT_TRUE(ended.IsOk()) << ended.GetError().Message();
}

TEST(DguiDrawContracts, MainViewportResizePresentationRejectsOpenDguiWindowScope) {
    ImGuiContextGuard guard;
    duct::dgui::DguiRuntime runtime;
    duct::ui_theme::UiThemeRuntimeStore theme;
    duct::ui_runtime::UiIconRegistry icons;
    duct::ui_runtime::UiTexturePolicy texturePolicy;
    auto draw = MakeDrawContext(theme, icons, texturePolicy);
    ASSERT_TRUE(draw.IsOk()) << draw.GetError().Message();

    ImGui::NewFrame();
    auto frameResult = duct::dgui::test::BeginFrame(runtime, draw.Unwrap());
    ASSERT_TRUE(frameResult.IsOk()) << frameResult.GetError().Message();
    auto frame = std::move(frameResult).Unwrap();
    auto scopeResult =
        duct::dgui::DguiWindowScope::Begin(frame, duct::dgui::DguiWindowDesc{
                                                      .stableId = "duct.test.resize.overlay.scope",
                                                      .title = "Resize Overlay Scope",
                                                      .noSavedState = true,
                                                  });
    ASSERT_TRUE(scopeResult.IsOk()) << scopeResult.GetError().Message();
    auto scope = std::move(scopeResult).Unwrap();

    auto result = frame.DrawMainViewportResizePresentation(
        duct::dgui::DguiMainViewportResizePresentationDesc{.label = "Resizing..."});

    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError().Code(), duct::ErrorCode::InvalidState);
    ASSERT_TRUE(scope.End().IsOk());
    auto ended = frame.End();
    ImGui::Render();
    EXPECT_TRUE(ended.IsOk()) << ended.GetError().Message();
}

TEST(DguiDrawContracts, InvalidRoleReturnsErr) {
    ImGuiContextGuard guard;
    duct::dgui::DguiRuntime runtime;
    duct::ui_theme::UiThemeRuntimeStore theme;
    duct::ui_runtime::UiIconRegistry icons;
    duct::ui_runtime::UiTexturePolicy texturePolicy;
    auto draw = MakeDrawContext(theme, icons, texturePolicy);
    ASSERT_TRUE(draw.IsOk()) << draw.GetError().Message();

    BeginTestWindow();
    auto frameResult = duct::dgui::test::BeginFrame(runtime, draw.Unwrap());
    ASSERT_TRUE(frameResult.IsOk()) << frameResult.GetError().Message();
    auto frame = std::move(frameResult).Unwrap();
    auto result = duct::dgui::DrawBorder(frame.Context(), TestRect(),
                                         static_cast<duct::dgui::DguiStrokeRole>(255), 0.0F, 1.0F);
    auto aborted = frame.Abort();
    EndTestWindow();

    EXPECT_TRUE(aborted.IsOk()) << aborted.GetError().Message();
    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError().Code(), duct::ErrorCode::InvalidData);
    EXPECT_NE(result.GetError().Message().find("role"), std::string_view::npos);
}

TEST(DguiDrawContracts, DguiFrameRejectsMissingIconRegistry) {
    ImGuiContextGuard guard;
    duct::dgui::DguiRuntime runtime;
    duct::ui_theme::UiThemeRuntimeStore theme;
    duct::ui_runtime::UiIconRegistry icons;
    duct::ui_runtime::UiTexturePolicy texturePolicy;
    auto draw = MakeDrawContext(theme, icons, texturePolicy);
    ASSERT_TRUE(draw.IsOk()) << draw.GetError().Message();
    draw.Unwrap().icons = nullptr;

    auto result = duct::dgui::test::BeginFrame(runtime, draw.Unwrap());

    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError().Code(), duct::ErrorCode::InvalidData);
    EXPECT_EQ(result.GetError().Subsystem(), duct::ErrorSubsystem::Editor);
    EXPECT_NE(result.GetError().Message().find("icon registry"), std::string_view::npos);
}

TEST(DguiDrawContracts, DguiFrameRejectsUninitializedIconRegistry) {
    ImGuiContextGuard guard;
    duct::dgui::DguiRuntime runtime;
    duct::ui_theme::UiThemeRuntimeStore theme;
    duct::ui_runtime::UiIconRegistry icons;
    duct::ui_runtime::UiTexturePolicy texturePolicy;
    auto draw = MakeDrawContext(theme, icons, texturePolicy);
    ASSERT_TRUE(draw.IsOk()) << draw.GetError().Message();
    duct::ui_runtime::UiIconRegistry uninitializedIcons;
    draw.Unwrap().icons = &uninitializedIcons;

    auto result = duct::dgui::test::BeginFrame(runtime, draw.Unwrap());

    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError().Code(), duct::ErrorCode::NotInitialized);
    EXPECT_EQ(result.GetError().Subsystem(), duct::ErrorSubsystem::Editor);
    EXPECT_NE(result.GetError().Message().find("initialized icon registry"),
              std::string_view::npos);
}

TEST(DguiDrawContracts, ValidDrawInsideImGuiFrameReturnsOk) {
    ImGuiContextGuard guard;
    duct::dgui::DguiRuntime runtime;
    duct::ui_theme::UiThemeRuntimeStore theme;
    duct::ui_runtime::UiIconRegistry icons;
    duct::ui_runtime::UiTexturePolicy texturePolicy;
    auto draw = MakeDrawContext(theme, icons, texturePolicy);
    ASSERT_TRUE(draw.IsOk()) << draw.GetError().Message();

    BeginTestWindow();
    auto frameResult = duct::dgui::test::BeginFrame(runtime, draw.Unwrap());
    ASSERT_TRUE(frameResult.IsOk()) << frameResult.GetError().Message();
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
    EXPECT_TRUE(ended.IsOk()) << ended.GetError().Message();
    EndTestWindow();
}

TEST(DguiDrawContracts, MeasureTextUsesRequestedFontRoleSize) {
    ImGuiContextGuard guard;
    duct::dgui::DguiRuntime runtime;
    duct::ui_theme::UiThemeRuntimeStore theme;
    duct::ui_runtime::UiIconRegistry icons;
    duct::ui_runtime::UiTexturePolicy texturePolicy;
    auto draw = MakeDrawContext(theme, icons, texturePolicy);
    ASSERT_TRUE(draw.IsOk()) << draw.GetError().Message();

    BeginTestWindow();
    auto frameResult = duct::dgui::test::BeginFrame(runtime, draw.Unwrap());
    ASSERT_TRUE(frameResult.IsOk()) << frameResult.GetError().Message();
    auto frame = std::move(frameResult).Unwrap();
    auto heading =
        duct::dgui::MeasureText(frame.Context(), "Project", duct::ui_theme::UiFontRole::Heading);
    auto small =
        duct::dgui::MeasureText(frame.Context(), "Project", duct::ui_theme::UiFontRole::Small);
    auto ended = frame.End();
    EXPECT_TRUE(ended.IsOk()) << ended.GetError().Message();
    EndTestWindow();

    ASSERT_TRUE(heading.IsOk()) << heading.GetError().Message();
    ASSERT_TRUE(small.IsOk()) << small.GetError().Message();
    EXPECT_GT(heading.Unwrap().y, small.Unwrap().y);
}

TEST(DguiDrawContracts, TextElisionIsMeasuredUtf8SafeAndSupportsEndAndMiddleModes) {
    ImGuiContextGuard guard;
    duct::dgui::DguiRuntime runtime;
    duct::ui_theme::UiThemeRuntimeStore theme;
    duct::ui_runtime::UiIconRegistry icons;
    duct::ui_runtime::UiTexturePolicy texturePolicy;
    auto draw = MakeDrawContext(theme, icons, texturePolicy);
    ASSERT_TRUE(draw.IsOk()) << draw.GetError().Message();

    BeginTestWindow();
    auto frameResult = duct::dgui::test::BeginFrame(runtime, draw.Unwrap());
    ASSERT_TRUE(frameResult.IsOk()) << frameResult.GetError().Message();
    auto frame = std::move(frameResult).Unwrap();
    auto canvasResult = duct::dgui::DguiCanvas::Create(frame);
    ASSERT_TRUE(canvasResult.IsOk()) << canvasResult.GetError().Message();
    auto canvas = std::move(canvasResult).Unwrap();
    ASSERT_NE(theme.Current(), nullptr);
    const auto& font =
        theme.Current()->fonts[static_cast<std::size_t>(duct::ui_theme::UiFontRole::Ui)];

    constexpr std::string_view kAscii = "Documents/VeryLongSceneName.ductscene";
    auto asciiWidth = canvas.MeasureText(font, kAscii);
    ASSERT_TRUE(asciiWidth.IsOk()) << asciiWidth.GetError().Message();
    const float narrowWidth = asciiWidth.Unwrap().x * 0.55F;
    auto end = canvas.ElideText(font, kAscii, narrowWidth, duct::dgui::DguiTextElideMode::End);
    ASSERT_TRUE(end.IsOk()) << end.GetError().Message();
    EXPECT_TRUE(end.Unwrap().elided);
    EXPECT_NE(end.Unwrap().text.find("\xE2\x80\xA6"), std::string::npos);
    auto endWidth = canvas.MeasureText(font, end.Unwrap().text);
    ASSERT_TRUE(endWidth.IsOk()) << endWidth.GetError().Message();
    EXPECT_LE(endWidth.Unwrap().x, narrowWidth);

    auto middle =
        canvas.ElideText(font, kAscii, narrowWidth, duct::dgui::DguiTextElideMode::Middle);
    ASSERT_TRUE(middle.IsOk()) << middle.GetError().Message();
    EXPECT_TRUE(middle.Unwrap().elided);
    EXPECT_NE(middle.Unwrap().text.find("\xE2\x80\xA6"), std::string::npos);
    EXPECT_EQ(middle.Unwrap().text.back(), kAscii.back());

    constexpr std::string_view kCjk =
        "\xE7\xBC\x96\xE8\xBE\x91\xE5\x99\xA8\xE5\xB8\x83\xE5\xB1\x80\xE6\x81\xA2\xE5\xA4\x8D";
    constexpr std::string_view kEmoji = "Dock-\xF0\x9F\x9A\x80-\xF0\x9F\x8C\x8A-Workspace";
    for (const std::string_view sample : std::array{kCjk, kEmoji}) {
        auto sampleWidth = canvas.MeasureText(font, sample);
        ASSERT_TRUE(sampleWidth.IsOk()) << sampleWidth.GetError().Message();
        const float sampleMaximumWidth = sampleWidth.Unwrap().x * 0.5F;
        auto elided = canvas.ElideText(font, sample, sampleMaximumWidth,
                                       duct::dgui::DguiTextElideMode::Middle);
        ASSERT_TRUE(elided.IsOk()) << elided.GetError().Message();
        EXPECT_TRUE(elided.Unwrap().elided);
        EXPECT_TRUE(IsValidUtf8(elided.Unwrap().text));
    }

    auto zero = canvas.ElideText(font, kAscii, 0.0F, duct::dgui::DguiTextElideMode::End);
    ASSERT_TRUE(zero.IsOk()) << zero.GetError().Message();
    EXPECT_TRUE(zero.Unwrap().elided);
    EXPECT_EQ(zero.Unwrap().text, "");
    auto exact =
        canvas.ElideText(font, kAscii, asciiWidth.Unwrap().x, duct::dgui::DguiTextElideMode::End);
    ASSERT_TRUE(exact.IsOk()) << exact.GetError().Message();
    EXPECT_FALSE(exact.Unwrap().elided);
    EXPECT_EQ(exact.Unwrap().text, kAscii);

    auto ended = frame.End();
    EXPECT_TRUE(ended.IsOk()) << ended.GetError().Message();
    EndTestWindow();
}

TEST(DguiDrawContracts, TextWrappedUsesRequestedFontRoleSize) {
    ImGuiContextGuard guard;
    duct::dgui::DguiRuntime runtime;
    duct::ui_theme::UiThemeRuntimeStore theme;
    duct::ui_runtime::UiIconRegistry icons;
    duct::ui_runtime::UiTexturePolicy texturePolicy;
    auto draw = MakeDrawContext(theme, icons, texturePolicy);
    ASSERT_TRUE(draw.IsOk()) << draw.GetError().Message();

    BeginTestWindow();
    auto frameResult = duct::dgui::test::BeginFrame(runtime, draw.Unwrap());
    ASSERT_TRUE(frameResult.IsOk()) << frameResult.GetError().Message();
    auto frame = std::move(frameResult).Unwrap();
    auto heading =
        duct::dgui::TextWrapped(frame.Context(), "Project", duct::ui_theme::UiFontRole::Heading);
    auto headingRect = duct::dgui::LastItemRect(frame.Context());
    auto small =
        duct::dgui::TextWrapped(frame.Context(), "Project", duct::ui_theme::UiFontRole::Small);
    auto smallRect = duct::dgui::LastItemRect(frame.Context());
    auto ended = frame.End();
    EXPECT_TRUE(ended.IsOk()) << ended.GetError().Message();
    EndTestWindow();

    ASSERT_TRUE(heading.IsOk()) << heading.GetError().Message();
    ASSERT_TRUE(headingRect.IsOk()) << headingRect.GetError().Message();
    ASSERT_TRUE(small.IsOk()) << small.GetError().Message();
    ASSERT_TRUE(smallRect.IsOk()) << smallRect.GetError().Message();
    EXPECT_GT(headingRect.Unwrap().Height(), smallRect.Unwrap().Height());
}

TEST(DguiDrawContracts, TextWrappedBreaksLongUnspacedMonoDetailWithinAvailableWidth) {
    ImGuiContextGuard guard;
    duct::dgui::DguiRuntime runtime;
    duct::ui_theme::UiThemeRuntimeStore theme;
    duct::ui_runtime::UiIconRegistry icons;
    duct::ui_runtime::UiTexturePolicy texturePolicy;
    auto draw = MakeDrawContext(theme, icons, texturePolicy);
    ASSERT_TRUE(draw.IsOk()) << draw.GetError().Message();

    BeginTestWindow();
    auto frameResult = duct::dgui::test::BeginFrame(runtime, draw.Unwrap());
    ASSERT_TRUE(frameResult.IsOk()) << frameResult.GetError().Message();
    auto frame = std::move(frameResult).Unwrap();
    constexpr std::string_view kLongPath =
        R"(D:\Projects\Duct-Engine\a_very_long_directory_name_without_spaces\another_very_long_directory_name\project.toml)";
    auto line = duct::dgui::MeasureText(frame.Context(), "Duct", duct::ui_theme::UiFontRole::Mono);
    auto wrapped =
        duct::dgui::TextWrapped(frame.Context(), kLongPath, duct::ui_theme::UiFontRole::Mono);
    auto wrappedRect = duct::dgui::LastItemRect(frame.Context());
    auto ended = frame.End();
    EXPECT_TRUE(ended.IsOk()) << ended.GetError().Message();
    EndTestWindow();

    ASSERT_TRUE(line.IsOk()) << line.GetError().Message();
    ASSERT_TRUE(wrapped.IsOk()) << wrapped.GetError().Message();
    ASSERT_TRUE(wrappedRect.IsOk()) << wrappedRect.GetError().Message();
    EXPECT_GT(wrappedRect.Unwrap().Height(), line.Unwrap().y);
    EXPECT_LE(wrappedRect.Unwrap().Width(), 220.0F);
}

TEST(DguiDrawContracts, StaleLogicalFontHandleReturnsExplicitError) {
    ImGuiContextGuard guard;
    duct::dgui::DguiRuntime runtime;
    duct::ui_theme::UiThemeRuntimeStore theme;
    duct::ui_runtime::UiIconRegistry icons;
    duct::ui_runtime::UiTexturePolicy texturePolicy;
    auto draw = MakeDrawContext(theme, icons, texturePolicy);
    ASSERT_TRUE(draw.IsOk()) << draw.GetError().Message();

    BeginTestWindow();
    auto frameResult = duct::dgui::test::BeginFrame(runtime, draw.Unwrap());
    ASSERT_TRUE(frameResult.IsOk()) << frameResult.GetError().Message();
    auto frame = std::move(frameResult).Unwrap();
    auto canvasResult = duct::dgui::DguiCanvas::Create(frame);
    ASSERT_TRUE(canvasResult.IsOk()) << canvasResult.GetError().Message();
    auto stale = canvasResult.Unwrap().MeasureText(
        duct::ui_theme::UiFontBinding{
            .handle = duct::ui_theme::UiFontHandle{.slot = 1, .generation = 2},
            .sizePx = 16.0F,
        },
        "stale");
    auto ended = frame.End();
    EXPECT_TRUE(ended.IsOk()) << ended.GetError().Message();
    EndTestWindow();

    ASSERT_TRUE(stale.IsErr());
    EXPECT_EQ(stale.GetError().Code(), duct::ErrorCode::InvalidData);
    EXPECT_NE(stale.GetError().Message().find("stale"), std::string_view::npos);
}

TEST(DguiDrawContracts, CanvasBindsActiveFrameSerial) {
    ImGuiContextGuard guard;
    duct::dgui::DguiRuntime runtime;
    duct::ui_theme::UiThemeRuntimeStore theme;
    duct::ui_runtime::UiIconRegistry icons;
    duct::ui_runtime::UiTexturePolicy texturePolicy;
    auto draw = MakeDrawContext(theme, icons, texturePolicy);
    ASSERT_TRUE(draw.IsOk()) << draw.GetError().Message();

    BeginTestWindow();
    auto frameResult = duct::dgui::test::BeginFrame(runtime, draw.Unwrap());
    ASSERT_TRUE(frameResult.IsOk()) << frameResult.GetError().Message();
    auto frame = std::move(frameResult).Unwrap();

    auto canvas = duct::dgui::DguiCanvas::Create(frame);
    ASSERT_TRUE(canvas.IsOk()) << canvas.GetError().Message();
    EXPECT_EQ(canvas.Unwrap().HostFrameSerial(), frame.Context().HostFrameSerial());

    auto ended = frame.End();
    EXPECT_TRUE(ended.IsOk()) << ended.GetError().Message();
    EndTestWindow();
}

TEST(DguiDrawContracts, CanvasAndControlsUseTheImmutableFrameScaleProjection) {
    ImGuiContextGuard guard;
    duct::dgui::DguiRuntime runtime;
    duct::ui_theme::UiThemeRuntimeStore theme;
    duct::ui_runtime::UiIconRegistry icons;
    duct::ui_runtime::UiTexturePolicy texturePolicy;
    auto draw = MakeDrawContext(theme, icons, texturePolicy);
    ASSERT_TRUE(draw.IsOk()) << draw.GetError().Message();
    draw.Unwrap().scale = {
        .framebufferScale = 1.5F,
        .userScale = 1.0F,
        .fontRasterScale = 1.5F,
    };
    ImGui::GetIO().DisplayFramebufferScale = ImVec2{2.0F, 2.0F};

    BeginTestWindow();
    auto frameResult = duct::dgui::test::BeginFrame(runtime, draw.Unwrap());
    ASSERT_TRUE(frameResult.IsOk()) << frameResult.GetError().Message();
    auto frame = std::move(frameResult).Unwrap();
    auto canvas = duct::dgui::DguiCanvas::Create(frame);
    ASSERT_TRUE(canvas.IsOk()) << canvas.GetError().Message();
    auto controlScale = duct::dgui::CurrentFramebufferScale(frame.Context());
    ASSERT_TRUE(controlScale.IsOk()) << controlScale.GetError().Message();

    EXPECT_FLOAT_EQ(canvas.Unwrap().FramebufferScale(), 1.5F);
    EXPECT_FLOAT_EQ(controlScale.Unwrap(), 1.5F);

    auto ended = frame.End();
    EXPECT_TRUE(ended.IsOk()) << ended.GetError().Message();
    EndTestWindow();
}

TEST(DguiDrawContracts, ForegroundCanvasRoutesDrawsAndRejectsInteraction) {
    ImGuiContextGuard guard;
    duct::dgui::DguiRuntime runtime;
    duct::ui_theme::UiThemeRuntimeStore theme;
    duct::ui_runtime::UiIconRegistry icons;
    duct::ui_runtime::UiTexturePolicy texturePolicy;
    auto draw = MakeDrawContext(theme, icons, texturePolicy);
    ASSERT_TRUE(draw.IsOk()) << draw.GetError().Message();

    BeginTestWindow();
    auto frameResult = duct::dgui::test::BeginFrame(runtime, draw.Unwrap());
    ASSERT_TRUE(frameResult.IsOk()) << frameResult.GetError().Message();
    auto frame = std::move(frameResult).Unwrap();
    ImDrawList* window = ImGui::GetWindowDrawList();
    ImDrawList* foreground = ImGui::GetForegroundDrawList();
    ASSERT_NE(window, nullptr);
    ASSERT_NE(foreground, nullptr);
    const int windowVerticesBefore = window->VtxBuffer.Size;
    const int foregroundVerticesBefore = foreground->VtxBuffer.Size;

    auto canvasResult =
        duct::dgui::DguiCanvas::Create(frame, duct::dgui::DguiCanvasLayer::Foreground);
    ASSERT_TRUE(canvasResult.IsOk()) << canvasResult.GetError().Message();
    auto canvas = std::move(canvasResult).Unwrap();
    EXPECT_EQ(canvas.Layer(), duct::dgui::DguiCanvasLayer::Foreground);
    auto drawn =
        canvas.AddRectFilled({.x = 1.0F, .y = 1.0F}, {.x = 10.0F, .y = 10.0F}, 0xFFFFFFFFU);
    ASSERT_TRUE(drawn.IsOk()) << drawn.GetError().Message();
    EXPECT_EQ(window->VtxBuffer.Size, windowVerticesBefore);
    EXPECT_GT(foreground->VtxBuffer.Size, foregroundVerticesBefore);

    auto hit = canvas.HitTarget(duct::dgui::DguiHitTargetDesc{
        .id = duct::dgui::DguiId{.value = "duct.test.foreground.hit"},
        .rect = TestRect(),
    });
    EXPECT_TRUE(hit.IsErr());
    auto image = canvas.ViewportImage(duct::dgui::DguiViewportImageDesc{
        .id = duct::dgui::DguiId{.value = "duct.test.foreground.image"},
        .texture = duct::ui_runtime::UiTextureHandle::Unpack(0x0000000100000001ULL),
        .rect = TestRect(),
    });
    EXPECT_TRUE(image.IsErr());
    auto invalidLayer =
        duct::dgui::DguiCanvas::Create(frame, static_cast<duct::dgui::DguiCanvasLayer>(255));
    EXPECT_TRUE(invalidLayer.IsErr());

    auto ended = frame.End();
    EXPECT_TRUE(ended.IsOk()) << ended.GetError().Message();
    EndTestWindow();
}

TEST(DguiDrawContracts, ForegroundCanvasClipScopeUsesForegroundStack) {
    ImGuiContextGuard guard;
    duct::dgui::DguiRuntime runtime;
    duct::ui_theme::UiThemeRuntimeStore theme;
    duct::ui_runtime::UiIconRegistry icons;
    duct::ui_runtime::UiTexturePolicy texturePolicy;
    auto draw = MakeDrawContext(theme, icons, texturePolicy);
    ASSERT_TRUE(draw.IsOk()) << draw.GetError().Message();

    BeginTestWindow();
    auto frameResult = duct::dgui::test::BeginFrame(runtime, draw.Unwrap());
    ASSERT_TRUE(frameResult.IsOk()) << frameResult.GetError().Message();
    auto frame = std::move(frameResult).Unwrap();
    ImDrawList* window = ImGui::GetWindowDrawList();
    ImDrawList* foreground = ImGui::GetForegroundDrawList();
    ASSERT_NE(window, nullptr);
    ASSERT_NE(foreground, nullptr);
    const int windowClipDepth = window->_ClipRectStack.Size;
    const int foregroundClipDepth = foreground->_ClipRectStack.Size;
    auto canvasResult =
        duct::dgui::DguiCanvas::Create(frame, duct::dgui::DguiCanvasLayer::Foreground);
    ASSERT_TRUE(canvasResult.IsOk()) << canvasResult.GetError().Message();
    auto canvas = std::move(canvasResult).Unwrap();

    auto clipResult = canvas.BeginClipScope(duct::dgui::DguiCanvasClipScopeDesc{
        .min = {.x = 1.0F, .y = 1.0F},
        .max = {.x = 20.0F, .y = 20.0F},
    });
    ASSERT_TRUE(clipResult.IsOk()) << clipResult.GetError().Message();
    auto clip = std::move(clipResult).Unwrap();
    EXPECT_EQ(window->_ClipRectStack.Size, windowClipDepth);
    EXPECT_EQ(foreground->_ClipRectStack.Size, foregroundClipDepth + 1);
    EXPECT_TRUE(clip.End().IsOk());
    EXPECT_EQ(foreground->_ClipRectStack.Size, foregroundClipDepth);

    auto ended = frame.End();
    EXPECT_TRUE(ended.IsOk()) << ended.GetError().Message();
    EndTestWindow();
}

TEST(DguiDrawContracts, CanvasRejectsInactiveFrame) {
    duct::dgui::DguiFrame frame;

    auto canvas = duct::dgui::DguiCanvas::Create(frame);

    ASSERT_TRUE(canvas.IsErr());
    EXPECT_NE(canvas.GetError().Message().find("active DguiFrame"), std::string_view::npos);
}

TEST(DguiDrawContracts, CanvasDrawRejectsAForeignNativeWindow) {
    ImGuiContextGuard guard;
    duct::dgui::DguiRuntime runtime;
    duct::ui_theme::UiThemeRuntimeStore theme;
    duct::ui_runtime::UiIconRegistry icons;
    duct::ui_runtime::UiTexturePolicy texturePolicy;
    auto draw = MakeDrawContext(theme, icons, texturePolicy);
    ASSERT_TRUE(draw.IsOk()) << draw.GetError().Message();

    auto frameResult = duct::dgui::test::BeginFrame(runtime, draw.Unwrap());
    ASSERT_TRUE(frameResult.IsOk()) << frameResult.GetError().Message();
    auto frame = std::move(frameResult).Unwrap();

    ImGui::NewFrame();
    ImGui::SetNextWindowPos(ImVec2{0.0F, 0.0F});
    ImGui::SetNextWindowSize(ImVec2{160.0F, 120.0F});
    ImGui::Begin("DGUI canvas host");
    auto canvasResult = duct::dgui::DguiCanvas::Create(frame);
    ASSERT_TRUE(canvasResult.IsOk()) << canvasResult.GetError().Message();
    auto canvas = std::move(canvasResult).Unwrap();
    ImGui::End();

    ImGui::SetNextWindowPos(ImVec2{160.0F, 0.0F});
    ImGui::SetNextWindowSize(ImVec2{160.0F, 120.0F});
    ImGui::Begin("DGUI canvas other");
    auto drawn =
        canvas.AddRectFilled({.x = 1.0F, .y = 1.0F}, {.x = 10.0F, .y = 10.0F}, 0xFFFFFFFFU);
    ImGui::End();
    auto ended = frame.End();
    EXPECT_TRUE(ended.IsOk()) << ended.GetError().Message();
    ImGui::Render();

    ASSERT_TRUE(drawn.IsErr());
    EXPECT_NE(drawn.GetError().Message().find("bound native window"), std::string_view::npos);
}

TEST(DguiDrawContracts, CanvasCreatedInsideAChildWindowDraws) {
    ImGuiContextGuard guard;
    duct::dgui::DguiRuntime runtime;
    duct::ui_theme::UiThemeRuntimeStore theme;
    duct::ui_runtime::UiIconRegistry icons;
    duct::ui_runtime::UiTexturePolicy texturePolicy;
    auto draw = MakeDrawContext(theme, icons, texturePolicy);
    ASSERT_TRUE(draw.IsOk()) << draw.GetError().Message();

    BeginTestWindow();
    auto frameResult = duct::dgui::test::BeginFrame(runtime, draw.Unwrap());
    ASSERT_TRUE(frameResult.IsOk()) << frameResult.GetError().Message();
    auto frame = std::move(frameResult).Unwrap();
    auto parentResult = duct::dgui::DguiCanvas::Create(frame);
    ASSERT_TRUE(parentResult.IsOk()) << parentResult.GetError().Message();
    auto parent = std::move(parentResult).Unwrap();

    auto childScopeResult = duct::dgui::DguiChildScope::Begin(
        frame.Context(), duct::dgui::DguiChildDesc{
                             .stableId = "duct.test.canvas.child.window",
                             .size = duct::dgui::DguiVec2{80.0F, 40.0F},
                         });
    ASSERT_TRUE(childScopeResult.IsOk()) << childScopeResult.GetError().Message();
    auto childScope = std::move(childScopeResult).Unwrap();
    ASSERT_TRUE(childScope.IsVisible());
    auto childResult = duct::dgui::DguiCanvas::Create(frame);
    ASSERT_TRUE(childResult.IsOk()) << childResult.GetError().Message();
    auto child = std::move(childResult).Unwrap();
    auto childDraw =
        child.AddRectFilled({.x = 1.0F, .y = 1.0F}, {.x = 10.0F, .y = 10.0F}, 0xFFFFFFFFU);
    auto parentInsideChild =
        parent.AddRectFilled({.x = 1.0F, .y = 1.0F}, {.x = 10.0F, .y = 10.0F}, 0xFFFFFFFFU);
    EXPECT_TRUE(childScope.End().IsOk());
    auto parentAfterChild =
        parent.AddRectFilled({.x = 1.0F, .y = 1.0F}, {.x = 10.0F, .y = 10.0F}, 0xFFFFFFFFU);
    auto ended = frame.End();
    EXPECT_TRUE(ended.IsOk()) << ended.GetError().Message();
    EndTestWindow();

    ASSERT_TRUE(childDraw.IsOk()) << childDraw.GetError().Message();
    ASSERT_TRUE(parentInsideChild.IsErr());
    EXPECT_NE(parentInsideChild.GetError().Message().find("bound native window"),
              std::string_view::npos);
    ASSERT_TRUE(parentAfterChild.IsOk()) << parentAfterChild.GetError().Message();
}

TEST(DguiDrawContracts, ClipScopeClosesTheBoundDrawListWhenCurrentWindowChanges) {
    ImGuiContextGuard guard;
    duct::dgui::DguiRuntime runtime;
    duct::ui_theme::UiThemeRuntimeStore theme;
    duct::ui_runtime::UiIconRegistry icons;
    duct::ui_runtime::UiTexturePolicy texturePolicy;
    auto draw = MakeDrawContext(theme, icons, texturePolicy);
    ASSERT_TRUE(draw.IsOk()) << draw.GetError().Message();

    auto frameResult = duct::dgui::test::BeginFrame(runtime, draw.Unwrap());
    ASSERT_TRUE(frameResult.IsOk()) << frameResult.GetError().Message();
    auto frame = std::move(frameResult).Unwrap();

    ImGui::NewFrame();
    ImGui::SetNextWindowPos(ImVec2{0.0F, 0.0F});
    ImGui::SetNextWindowSize(ImVec2{160.0F, 120.0F});
    ImGui::Begin("DGUI clip host");
    ImDrawList* hostList = ImGui::GetWindowDrawList();
    ASSERT_NE(hostList, nullptr);
    const int hostClipDepth = hostList->_ClipRectStack.Size;
    auto canvasResult = duct::dgui::DguiCanvas::Create(frame);
    ASSERT_TRUE(canvasResult.IsOk()) << canvasResult.GetError().Message();
    auto canvas = std::move(canvasResult).Unwrap();
    auto clipResult = canvas.BeginClipScope(duct::dgui::DguiCanvasClipScopeDesc{
        .min = {.x = 1.0F, .y = 1.0F},
        .max = {.x = 20.0F, .y = 20.0F},
    });
    ASSERT_TRUE(clipResult.IsOk()) << clipResult.GetError().Message();
    auto clip = std::move(clipResult).Unwrap();
    EXPECT_EQ(hostList->_ClipRectStack.Size, hostClipDepth + 1);
    ImGui::End();
    const int hostDepthAfterWindowEnd = hostList->_ClipRectStack.Size;

    ImGui::SetNextWindowPos(ImVec2{160.0F, 0.0F});
    ImGui::SetNextWindowSize(ImVec2{160.0F, 120.0F});
    ImGui::Begin("DGUI clip other");
    ImDrawList* otherList = ImGui::GetWindowDrawList();
    ASSERT_NE(otherList, nullptr);
    EXPECT_NE(otherList, hostList);
    const int otherClipDepth = otherList->_ClipRectStack.Size;
    auto closed = clip.End();
    EXPECT_EQ(otherList->_ClipRectStack.Size, otherClipDepth);
    EXPECT_EQ(hostList->_ClipRectStack.Size, hostDepthAfterWindowEnd - 1);
    ImGui::End();
    auto ended = frame.End();
    EXPECT_TRUE(ended.IsOk()) << ended.GetError().Message();
    ImGui::Render();

    ASSERT_TRUE(closed.IsOk()) << closed.GetError().Message();
}

TEST(DguiDrawContracts, CanvasFilledRectangleValidatesRoundedCornerSelection) {
    ImGuiContextGuard guard;
    duct::dgui::DguiRuntime runtime;
    duct::ui_theme::UiThemeRuntimeStore theme;
    duct::ui_runtime::UiIconRegistry icons;
    duct::ui_runtime::UiTexturePolicy texturePolicy;
    auto draw = MakeDrawContext(theme, icons, texturePolicy);
    ASSERT_TRUE(draw.IsOk()) << draw.GetError().Message();

    BeginTestWindow();
    auto frameResult = duct::dgui::test::BeginFrame(runtime, draw.Unwrap());
    ASSERT_TRUE(frameResult.IsOk()) << frameResult.GetError().Message();
    auto frame = std::move(frameResult).Unwrap();
    auto canvasResult = duct::dgui::DguiCanvas::Create(frame);
    ASSERT_TRUE(canvasResult.IsOk()) << canvasResult.GetError().Message();
    auto canvas = std::move(canvasResult).Unwrap();

    EXPECT_TRUE(canvas
                    .AddRectFilled({.x = 12.0F, .y = 1.0F}, {.x = 24.0F, .y = 10.0F}, 0xFFFFFFFFU,
                                   4.0F, duct::dgui::DguiRectRoundedCorners::Top)
                    .IsOk());
    EXPECT_TRUE(canvas
                    .AddRectFilled({.x = 26.0F, .y = 1.0F}, {.x = 38.0F, .y = 10.0F}, 0xFFFFFFFFU,
                                   4.0F, static_cast<duct::dgui::DguiRectRoundedCorners>(255))
                    .IsErr());

    auto ended = frame.End();
    EXPECT_TRUE(ended.IsOk()) << ended.GetError().Message();
    EndTestWindow();
}

TEST(DguiDrawContracts, CanvasDrawPrimitivesReturnResultAndValidateResources) {
    duct::dgui::DguiCanvas inactiveCanvas;

    EXPECT_TRUE(inactiveCanvas
                    .AddRectFilled(duct::dgui::DguiVec2{1.0F, 1.0F},
                                   duct::dgui::DguiVec2{10.0F, 10.0F}, 0xFFFFFFFFU)
                    .IsErr());
    EXPECT_TRUE(inactiveCanvas
                    .AddRectFilledMultiColor(duct::dgui::DguiVec2{1.0F, 1.0F},
                                             duct::dgui::DguiVec2{10.0F, 10.0F}, 0xFFFFFFFFU,
                                             0xFFFFFFFFU, 0xFFFFFFFFU, 0xFFFFFFFFU)
                    .IsErr());
    EXPECT_TRUE(
        inactiveCanvas.AddCircle(duct::dgui::DguiVec2{5.0F, 5.0F}, 4.0F, 0xFFFFFFFFU, 16, 1.0F)
            .IsErr());
    EXPECT_TRUE(
        inactiveCanvas.AddEllipseFilled({.x = 5.0F, .y = 5.0F}, {.x = 4.0F, .y = 2.0F}, 0xFFFFFFFFU)
            .IsErr());
    EXPECT_TRUE(inactiveCanvas
                    .AddBezierCubic({.x = 1.0F, .y = 1.0F}, {.x = 2.0F, .y = 1.0F},
                                    {.x = 3.0F, .y = 2.0F}, {.x = 4.0F, .y = 2.0F}, 0xFFFFFFFFU,
                                    1.0F)
                    .IsErr());
    constexpr std::array<duct::dgui::DguiVec2, 4> kInactiveDiamond{
        duct::dgui::DguiVec2{.x = 5.0F, .y = 1.0F},
        duct::dgui::DguiVec2{.x = 9.0F, .y = 5.0F},
        duct::dgui::DguiVec2{.x = 5.0F, .y = 9.0F},
        duct::dgui::DguiVec2{.x = 1.0F, .y = 5.0F},
    };
    EXPECT_TRUE(inactiveCanvas.AddConvexPolygonFilled(kInactiveDiamond, 0xFFFFFFFFU).IsErr());

    ImGuiContextGuard guard;
    duct::dgui::DguiRuntime runtime;
    duct::ui_theme::UiThemeRuntimeStore theme;
    duct::ui_runtime::UiIconRegistry icons;
    duct::ui_runtime::UiTexturePolicy texturePolicy;
    auto draw = MakeDrawContext(theme, icons, texturePolicy);
    ASSERT_TRUE(draw.IsOk()) << draw.GetError().Message();

    BeginTestWindow();
    auto frameResult = duct::dgui::test::BeginFrame(runtime, draw.Unwrap());
    ASSERT_TRUE(frameResult.IsOk()) << frameResult.GetError().Message();
    auto frame = std::move(frameResult).Unwrap();
    auto canvasResult = duct::dgui::DguiCanvas::Create(frame);
    ASSERT_TRUE(canvasResult.IsOk()) << canvasResult.GetError().Message();
    auto canvas = std::move(canvasResult).Unwrap();
    const auto* themeTokens = theme.Current();
    ASSERT_NE(themeTokens, nullptr);
    const auto font = themeTokens->fonts[static_cast<std::size_t>(duct::ui_theme::UiFontRole::Ui)];

    EXPECT_TRUE(canvas
                    .AddRectFilled(duct::dgui::DguiVec2{1.0F, 1.0F},
                                   duct::dgui::DguiVec2{10.0F, 10.0F}, 0xFFFFFFFFU)
                    .IsOk());
    EXPECT_TRUE(canvas
                    .AddRectFilledMultiColor(duct::dgui::DguiVec2{1.0F, 1.0F},
                                             duct::dgui::DguiVec2{10.0F, 10.0F}, 0xFF0000FFU,
                                             0xFF00FF00U, 0xFFFF0000U, 0xFFFFFFFFU)
                    .IsOk());
    EXPECT_TRUE(canvas
                    .AddRectFilledMultiColor(duct::dgui::DguiVec2{10.0F, 1.0F},
                                             duct::dgui::DguiVec2{1.0F, 10.0F}, 0xFF0000FFU,
                                             0xFF00FF00U, 0xFFFF0000U, 0xFFFFFFFFU)
                    .IsErr());
    EXPECT_TRUE(
        canvas.AddCircleFilled(duct::dgui::DguiVec2{5.0F, 5.0F}, 4.0F, 0xFFFFFFFFU, 16).IsOk());
    EXPECT_TRUE(
        canvas.AddCircle(duct::dgui::DguiVec2{5.0F, 5.0F}, 4.0F, 0xFFFFFFFFU, 16, 1.0F).IsOk());
    EXPECT_TRUE(
        canvas.AddCircle(duct::dgui::DguiVec2{5.0F, 5.0F}, 4.0F, 0xFFFFFFFFU, 2, 1.0F).IsErr());
    EXPECT_TRUE(
        canvas
            .AddEllipseFilled({.x = 5.0F, .y = 5.0F}, {.x = 4.0F, .y = 2.0F}, 0xFFFFFFFFU, 0.0F, 16)
            .IsOk());
    EXPECT_TRUE(canvas.AddEllipseFilled({.x = 5.0F, .y = 5.0F}, {.x = 0.0F, .y = 2.0F}, 0xFFFFFFFFU)
                    .IsErr());
    EXPECT_TRUE(canvas
                    .AddBezierCubic({.x = 1.0F, .y = 1.0F}, {.x = 2.0F, .y = 1.0F},
                                    {.x = 3.0F, .y = 2.0F}, {.x = 4.0F, .y = 2.0F}, 0xFFFFFFFFU,
                                    1.0F)
                    .IsOk());
    EXPECT_TRUE(canvas
                    .AddBezierCubic({.x = 1.0F, .y = 1.0F}, {.x = 2.0F, .y = 1.0F},
                                    {.x = 3.0F, .y = 2.0F}, {.x = 4.0F, .y = 2.0F}, 0xFFFFFFFFU,
                                    0.0F)
                    .IsErr());
    EXPECT_TRUE(canvas.AddConvexPolygonFilled(kInactiveDiamond, 0xFFFFFFFFU).IsOk());
    constexpr std::array<duct::dgui::DguiVec2, 2> kTooFewPoints{
        duct::dgui::DguiVec2{.x = 1.0F, .y = 1.0F},
        duct::dgui::DguiVec2{.x = 2.0F, .y = 2.0F},
    };
    EXPECT_TRUE(canvas.AddConvexPolygonFilled(kTooFewPoints, 0xFFFFFFFFU).IsErr());
    constexpr std::array<duct::dgui::DguiVec2, 5> kConcavePoints{
        duct::dgui::DguiVec2{.x = 1.0F, .y = 1.0F}, duct::dgui::DguiVec2{.x = 9.0F, .y = 1.0F},
        duct::dgui::DguiVec2{.x = 5.0F, .y = 5.0F}, duct::dgui::DguiVec2{.x = 9.0F, .y = 9.0F},
        duct::dgui::DguiVec2{.x = 1.0F, .y = 9.0F},
    };
    EXPECT_TRUE(canvas.AddConvexPolygonFilled(kConcavePoints, 0xFFFFFFFFU).IsErr());
    constexpr std::array<duct::dgui::DguiVec2, 4> kCollinearEdge{
        duct::dgui::DguiVec2{.x = 1.0F, .y = 1.0F},
        duct::dgui::DguiVec2{.x = 5.0F, .y = 1.0F},
        duct::dgui::DguiVec2{.x = 9.0F, .y = 1.0F},
        duct::dgui::DguiVec2{.x = 5.0F, .y = 9.0F},
    };
    EXPECT_TRUE(canvas.AddConvexPolygonFilled(kCollinearEdge, 0xFFFFFFFFU).IsErr());
    constexpr std::array<duct::dgui::DguiVec2, 3> kNonFinitePolygon{
        duct::dgui::DguiVec2{.x = 1.0F, .y = 1.0F},
        duct::dgui::DguiVec2{.x = (std::numeric_limits<float>::infinity)(), .y = 5.0F},
        duct::dgui::DguiVec2{.x = 1.0F, .y = 9.0F},
    };
    EXPECT_TRUE(canvas.AddConvexPolygonFilled(kNonFinitePolygon, 0xFFFFFFFFU).IsErr());
    EXPECT_TRUE(canvas
                    .AddText(duct::ui_theme::UiFontBinding{}, duct::dgui::DguiVec2{1.0F, 1.0F},
                             0xFFFFFFFFU, "bad font")
                    .IsErr());
    auto measuredAtBindingSize = canvas.MeasureText(font, font.sizePx, "binding draw size");
    ASSERT_TRUE(measuredAtBindingSize.IsOk()) << measuredAtBindingSize.GetError().Message();
    EXPECT_GT(measuredAtBindingSize.Unwrap().x, 0.0F);
    EXPECT_TRUE(canvas
                    .AddText(font, font.sizePx, duct::dgui::DguiVec2{1.0F, 1.0F}, 0xFFFFFFFFU,
                             "binding draw size")
                    .IsOk());
    EXPECT_TRUE(canvas.MeasureText(font, font.sizePx + 1.0F, "resampled draw size").IsErr());
    EXPECT_TRUE(canvas
                    .AddText(font, font.sizePx + 1.0F, duct::dgui::DguiVec2{1.0F, 1.0F},
                             0xFFFFFFFFU, "resampled draw size")
                    .IsErr());
    EXPECT_TRUE(canvas.MeasureText(font, 0.0F, "invalid draw size").IsErr());
    EXPECT_TRUE(
        canvas
            .AddText(font, 0.0F, duct::dgui::DguiVec2{1.0F, 1.0F}, 0xFFFFFFFFU, "invalid draw size")
            .IsErr());
    EXPECT_TRUE(canvas
                    .AddImage(duct::ui_runtime::UiTextureHandle{}, duct::dgui::DguiVec2{1.0F, 1.0F},
                              duct::dgui::DguiVec2{10.0F, 10.0F}, duct::dgui::DguiUvRect{},
                              0xFFFFFFFFU)
                    .IsErr());

    auto ended = frame.End();
    EXPECT_TRUE(ended.IsOk()) << ended.GetError().Message();
    EndTestWindow();
}

TEST(DguiDrawContracts, CanvasIconPreservesTheRequestedPackedTint) {
    ImGuiContextGuard guard;
    duct::dgui::DguiRuntime runtime;
    duct::ui_theme::UiThemeRuntimeStore theme;
    duct::ui_runtime::UiIconRegistry icons;
    duct::ui_runtime::UiTexturePolicy texturePolicy;
    auto draw = MakeDrawContext(theme, icons, texturePolicy);
    ASSERT_TRUE(draw.IsOk()) << draw.GetError().Message();

    BeginTestWindow();
    auto frameResult = duct::dgui::test::BeginFrame(runtime, draw.Unwrap());
    ASSERT_TRUE(frameResult.IsOk()) << frameResult.GetError().Message();
    auto frame = std::move(frameResult).Unwrap();
    auto canvasResult = duct::dgui::DguiCanvas::Create(frame);
    ASSERT_TRUE(canvasResult.IsOk()) << canvasResult.GetError().Message();
    auto canvas = std::move(canvasResult).Unwrap();
    ImDrawList* drawList = ImGui::GetWindowDrawList();
    const int vertexCount = drawList->VtxBuffer.Size;
    constexpr duct::dgui::DguiColor kTint = 0xA14F3827U;

    auto icon = canvas.AddIcon(duct::ui_theme::EditorIconRole::EditorSelect,
                               {.x = 10.0F, .y = 20.0F}, {.x = 28.0F, .y = 38.0F}, kTint);
    ASSERT_TRUE(icon.IsOk()) << icon.GetError().Message();
    ASSERT_EQ(drawList->VtxBuffer.Size, vertexCount + 4);
    for (int index = vertexCount; index < drawList->VtxBuffer.Size; ++index) {
        EXPECT_EQ(drawList->VtxBuffer[index].col, kTint);
    }

    EXPECT_TRUE(frame.End().IsOk());
    EndTestWindow();
}

TEST(DguiDrawContracts, CanvasIconRejectsAnUnavailableRole) {
    ImGuiContextGuard guard;
    duct::dgui::DguiRuntime runtime;
    duct::ui_theme::UiThemeRuntimeStore theme;
    duct::ui_runtime::UiIconRegistry icons;
    duct::ui_runtime::UiTexturePolicy texturePolicy;
    auto draw = MakeDrawContext(theme, icons, texturePolicy);
    ASSERT_TRUE(draw.IsOk()) << draw.GetError().Message();

    BeginTestWindow();
    auto frameResult = duct::dgui::test::BeginFrame(runtime, draw.Unwrap());
    ASSERT_TRUE(frameResult.IsOk()) << frameResult.GetError().Message();
    auto frame = std::move(frameResult).Unwrap();
    auto canvasResult = duct::dgui::DguiCanvas::Create(frame);
    ASSERT_TRUE(canvasResult.IsOk()) << canvasResult.GetError().Message();
    auto canvas = std::move(canvasResult).Unwrap();

    const auto icon =
        canvas.AddIcon(static_cast<duct::ui_theme::EditorIconRole>(255), {.x = 10.0F, .y = 20.0F},
                       {.x = 28.0F, .y = 38.0F}, 0xFFFFFFFFU);
    ASSERT_TRUE(icon.IsErr());
    EXPECT_EQ(icon.GetError().Code(), duct::ErrorCode::InvalidData);

    EXPECT_TRUE(frame.End().IsOk());
    EndTestWindow();
}

TEST(DguiDrawContracts, CanvasHitTargetRejectsMissingStableId) {
    ImGuiContextGuard guard;
    duct::dgui::DguiRuntime runtime;
    duct::ui_theme::UiThemeRuntimeStore theme;
    duct::ui_runtime::UiIconRegistry icons;
    duct::ui_runtime::UiTexturePolicy texturePolicy;
    auto draw = MakeDrawContext(theme, icons, texturePolicy);
    ASSERT_TRUE(draw.IsOk()) << draw.GetError().Message();

    BeginTestWindow();
    auto frameResult = duct::dgui::test::BeginFrame(runtime, draw.Unwrap());
    ASSERT_TRUE(frameResult.IsOk()) << frameResult.GetError().Message();
    auto frame = std::move(frameResult).Unwrap();
    auto canvasResult = duct::dgui::DguiCanvas::Create(frame);
    ASSERT_TRUE(canvasResult.IsOk()) << canvasResult.GetError().Message();
    auto canvas = std::move(canvasResult).Unwrap();

    auto hit = canvas.HitTarget(duct::dgui::DguiHitTargetDesc{
        .rect =
            duct::dgui::DguiRect{.min = {.x = 1.0F, .y = 1.0F}, .max = {.x = 20.0F, .y = 20.0F}},
    });
    EXPECT_TRUE(hit.IsErr());

    auto ended = frame.End();
    EXPECT_TRUE(ended.IsOk()) << ended.GetError().Message();
    EndTestWindow();
}

TEST(DguiDrawContracts, CapturesRequestedHitTargetLogicalRect) {
    ImGuiContextGuard guard;
    duct::dgui::DguiRuntime runtime;
    duct::ui_theme::UiThemeRuntimeStore theme;
    duct::ui_runtime::UiIconRegistry icons;
    duct::ui_runtime::UiTexturePolicy texturePolicy;
    auto draw = MakeDrawContext(theme, icons, texturePolicy);
    ASSERT_TRUE(draw.IsOk()) << draw.GetError().Message();

    BeginTestWindow();
    auto frameResult = duct::dgui::test::BeginFrame(runtime, draw.Unwrap());
    ASSERT_TRUE(frameResult.IsOk()) << frameResult.GetError().Message();
    auto frame = std::move(frameResult).Unwrap();
    ASSERT_TRUE(frame.ObserveSemanticTarget("duct.test.semantic.hit").IsOk());
    auto canvasResult = duct::dgui::DguiCanvas::Create(frame);
    ASSERT_TRUE(canvasResult.IsOk()) << canvasResult.GetError().Message();
    auto canvas = std::move(canvasResult).Unwrap();

    auto hit = canvas.HitTarget(duct::dgui::DguiHitTargetDesc{
        .id = duct::dgui::DguiId{.value = "duct.test.semantic.hit"},
        .rect = TestRect(),
    });
    ASSERT_TRUE(hit.IsOk()) << hit.GetError().Message();
    auto target = frame.ObservedSemanticTarget();
    ASSERT_TRUE(target.IsOk()) << target.GetError().Message();
    EXPECT_EQ(target.Unwrap().id, "duct.test.semantic.hit");
    EXPECT_EQ(target.Unwrap().kind, duct::dgui::DguiSemanticTargetKind::HitTarget);
    EXPECT_FLOAT_EQ(target.Unwrap().logicalRect.min.x, TestRect().min.x);
    EXPECT_FLOAT_EQ(target.Unwrap().logicalRect.min.y, TestRect().min.y);
    EXPECT_FLOAT_EQ(target.Unwrap().logicalRect.max.x, TestRect().max.x);
    EXPECT_FLOAT_EQ(target.Unwrap().logicalRect.max.y, TestRect().max.y);

    EXPECT_TRUE(frame.End().IsOk());
    EndTestWindow();
}

TEST(DguiDrawContracts, ViewportImageReportsTypedHoverActiveAndFocus) {
    ImGuiContextGuard guard;
    duct::dgui::DguiRuntime runtime;
    duct::ui_theme::UiThemeRuntimeStore theme;
    duct::ui_runtime::UiIconRegistry icons;
    duct::ui_runtime::UiTexturePolicy texturePolicy;
    auto draw = MakeDrawContext(theme, icons, texturePolicy);
    ASSERT_TRUE(draw.IsOk()) << draw.GetError().Message();

    auto idle = DrawViewportImageFrame(runtime, draw.Unwrap());
    ASSERT_TRUE(idle.IsOk()) << idle.GetError().Message();
    EXPECT_FLOAT_EQ(idle.Unwrap().rect.min.x, 16.0F);
    EXPECT_FLOAT_EQ(idle.Unwrap().rect.min.y, 20.0F);
    EXPECT_FLOAT_EQ(idle.Unwrap().rect.max.x, 112.0F);
    EXPECT_FLOAT_EQ(idle.Unwrap().rect.max.y, 76.0F);
    EXPECT_FALSE(idle.Unwrap().hovered);
    EXPECT_FALSE(idle.Unwrap().active);
    EXPECT_FALSE(idle.Unwrap().focused);

    ImGui::GetIO().AddMousePosEvent(64.0F, 48.0F);
    ImGui::GetIO().AddMouseButtonEvent(ImGuiMouseButton_Left, true);
    auto pressed = DrawViewportImageFrame(runtime, draw.Unwrap());
    ASSERT_TRUE(pressed.IsOk()) << pressed.GetError().Message();
    EXPECT_TRUE(pressed.Unwrap().hovered);
    EXPECT_TRUE(pressed.Unwrap().active);
    EXPECT_TRUE(pressed.Unwrap().focused);

    ImGui::GetIO().AddMousePosEvent(64.0F, 48.0F);
    ImGui::GetIO().AddMouseButtonEvent(ImGuiMouseButton_Left, false);
    auto released = DrawViewportImageFrame(runtime, draw.Unwrap());
    ASSERT_TRUE(released.IsOk()) << released.GetError().Message();
    EXPECT_TRUE(released.Unwrap().hovered);
    EXPECT_FALSE(released.Unwrap().active);
    EXPECT_TRUE(released.Unwrap().focused);
}

TEST(DguiDrawContracts, MainWorkAreaPlacementSupportsBorderlessCustomChromeRoot) {
    ImGuiContextGuard guard;
    duct::dgui::DguiRuntime runtime;
    duct::ui_theme::UiThemeRuntimeStore theme;
    duct::ui_runtime::UiIconRegistry icons;
    duct::ui_runtime::UiTexturePolicy texturePolicy;
    auto draw = MakeDrawContext(theme, icons, texturePolicy);
    ASSERT_TRUE(draw.IsOk()) << draw.GetError().Message();

    ImGui::GetStyle().WindowBorderSize = 3.0F;
    ImGui::NewFrame();
    const ImGuiViewport* viewport = ImGui::GetMainViewport();
    ASSERT_NE(viewport, nullptr);
    auto frameResult = duct::dgui::test::BeginFrame(runtime, draw.Unwrap());
    ASSERT_TRUE(frameResult.IsOk()) << frameResult.GetError().Message();
    auto frame = std::move(frameResult).Unwrap();
    auto windowResult = duct::dgui::DguiWindowScope::Begin(
        frame,
        duct::dgui::DguiWindowDesc{.stableId = "duct.test.main_work_area",
                                   .title = "Main Work Area",
                                   .placement = duct::dgui::DguiWindowPlacement::MainWorkArea,
                                   .topInset = 32.0F,
                                   .noSavedState = true,
                                   .noTitleBar = true,
                                   .noCollapse = true,
                                   .noResize = true,
                                   .noMove = true,
                                   .noBringToFront = true,
                                   .noNavigation = true,
                                   .noScrollbar = true,
                                   .noScrollWithMouse = true,
                                   .noWindowBorder = true,
                                   .menuBar = true});
    ASSERT_TRUE(windowResult.IsOk()) << windowResult.GetError().Message();
    auto window = std::move(windowResult).Unwrap();
    ASSERT_TRUE(window.IsVisible());
    ImGuiWindow* nativeWindow = ImGui::GetCurrentWindowRead();
    ASSERT_NE(nativeWindow, nullptr);
    EXPECT_FLOAT_EQ(nativeWindow->Pos.x, viewport->WorkPos.x);
    EXPECT_FLOAT_EQ(nativeWindow->Pos.y, viewport->WorkPos.y + 32.0F);
    EXPECT_FLOAT_EQ(nativeWindow->Size.x, viewport->WorkSize.x);
    EXPECT_FLOAT_EQ(nativeWindow->Size.y, viewport->WorkSize.y - 32.0F);
    EXPECT_FLOAT_EQ(nativeWindow->WindowBorderSize, 0.0F);
    EXPECT_FLOAT_EQ(ImGui::GetStyle().WindowBorderSize, 0.0F);
    constexpr ImGuiWindowFlags kRequiredFlags =
        ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoTitleBar |
        ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove |
        ImGuiWindowFlags_NoBringToFrontOnFocus | ImGuiWindowFlags_NoNav |
        ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse |
        ImGuiWindowFlags_MenuBar;
    EXPECT_EQ(nativeWindow->Flags & kRequiredFlags, kRequiredFlags);

    EXPECT_TRUE(window.End().IsOk());
    EXPECT_FLOAT_EQ(ImGui::GetStyle().WindowBorderSize, 3.0F);
    EXPECT_TRUE(frame.End().IsOk());
    ImGui::Render();
}

TEST(DguiDrawContracts, NonModalPopupHonorsWindowBehaviorDescriptor) {
    ImGuiContextGuard guard;
    duct::dgui::DguiRuntime runtime;
    duct::ui_theme::UiThemeRuntimeStore theme;
    duct::ui_runtime::UiIconRegistry icons;
    duct::ui_runtime::UiTexturePolicy texturePolicy;
    auto draw = MakeDrawContext(theme, icons, texturePolicy);
    ASSERT_TRUE(draw.IsOk()) << draw.GetError().Message();

    BeginTestWindow();
    auto frameResult = duct::dgui::test::BeginFrame(runtime, draw.Unwrap());
    ASSERT_TRUE(frameResult.IsOk()) << frameResult.GetError().Message();
    auto frame = std::move(frameResult).Unwrap();
    ASSERT_TRUE(duct::dgui::OpenPopup(frame.Context(), "duct.test.popup.behavior").IsOk());
    auto popupResult = duct::dgui::DguiPopupScope::Begin(
        frame.Context(), duct::dgui::DguiPopupDesc{.stableId = "duct.test.popup.behavior",
                                                   .initialSize = {173.0F, 91.0F},
                                                   .noCollapse = true,
                                                   .noSavedState = true,
                                                   .noTitleBar = true,
                                                   .noMove = true});
    ASSERT_TRUE(popupResult.IsOk()) << popupResult.GetError().Message();
    auto popup = std::move(popupResult).Unwrap();
    ASSERT_TRUE(popup.IsVisible());
    ImGuiWindow* nativeWindow = ImGui::GetCurrentWindowRead();
    ASSERT_NE(nativeWindow, nullptr);
    constexpr ImGuiWindowFlags kRequiredFlags =
        ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoSavedSettings |
        ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoMove;
    EXPECT_EQ(nativeWindow->Flags & kRequiredFlags, kRequiredFlags);
    EXPECT_TRUE(popup.End().IsOk());
    EXPECT_TRUE(frame.End().IsOk());
    EndTestWindow();
}

TEST(DguiDrawContracts, ControlScopesRejectMissingStableId) {
    ImGuiContextGuard guard;
    duct::dgui::DguiRuntime runtime;
    duct::ui_theme::UiThemeRuntimeStore theme;
    duct::ui_runtime::UiIconRegistry icons;
    duct::ui_runtime::UiTexturePolicy texturePolicy;
    auto draw = MakeDrawContext(theme, icons, texturePolicy);
    ASSERT_TRUE(draw.IsOk()) << draw.GetError().Message();

    BeginTestWindow();
    auto frameResult = duct::dgui::test::BeginFrame(runtime, draw.Unwrap());
    ASSERT_TRUE(frameResult.IsOk()) << frameResult.GetError().Message();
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
    EXPECT_TRUE(ended.IsOk()) << ended.GetError().Message();
    EndTestWindow();
}

TEST(DguiDrawContracts, ChildScopeCanResetReusedScrollStateToTop) {
    ImGuiContextGuard guard;
    duct::dgui::DguiRuntime runtime;
    duct::ui_theme::UiThemeRuntimeStore theme;
    duct::ui_runtime::UiIconRegistry icons;
    duct::ui_runtime::UiTexturePolicy texturePolicy;
    auto draw = MakeDrawContext(theme, icons, texturePolicy);
    ASSERT_TRUE(draw.IsOk()) << draw.GetError().Message();

    BeginTestWindow();
    auto firstFrameResult = duct::dgui::test::BeginFrame(runtime, draw.Unwrap());
    ASSERT_TRUE(firstFrameResult.IsOk()) << firstFrameResult.GetError().Message();
    auto firstFrame = std::move(firstFrameResult).Unwrap();
    auto firstChildResult = duct::dgui::DguiChildScope::Begin(
        firstFrame.Context(), duct::dgui::DguiChildDesc{
                                  .stableId = "duct.test.child.scroll.reset",
                                  .size = duct::dgui::DguiVec2{80.0F, 40.0F},
                              });
    ASSERT_TRUE(firstChildResult.IsOk()) << firstChildResult.GetError().Message();
    auto firstChild = std::move(firstChildResult).Unwrap();
    ImGui::Dummy(ImVec2{1.0F, 200.0F});
    ImGui::SetScrollY(50.0F);
    EXPECT_TRUE(firstChild.End().IsOk());
    EXPECT_TRUE(firstFrame.End().IsOk());
    EndTestWindow();

    BeginTestWindow();
    auto secondFrameResult = duct::dgui::test::BeginFrame(runtime, draw.Unwrap());
    ASSERT_TRUE(secondFrameResult.IsOk()) << secondFrameResult.GetError().Message();
    auto secondFrame = std::move(secondFrameResult).Unwrap();
    auto secondChildResult = duct::dgui::DguiChildScope::Begin(
        secondFrame.Context(), duct::dgui::DguiChildDesc{
                                   .stableId = "duct.test.child.scroll.reset",
                                   .size = duct::dgui::DguiVec2{80.0F, 40.0F},
                                   .resetScrollToTop = true,
                               });
    ASSERT_TRUE(secondChildResult.IsOk()) << secondChildResult.GetError().Message();
    auto secondChild = std::move(secondChildResult).Unwrap();
    EXPECT_FLOAT_EQ(ImGui::GetScrollY(), 0.0F);
    EXPECT_TRUE(secondChild.End().IsOk());
    EXPECT_TRUE(secondFrame.End().IsOk());
    EndTestWindow();
}

TEST(DguiDrawContracts, CapturesRequestedVerticalScrollbarThumbLogicalRect) {
    ImGuiContextGuard guard;
    duct::dgui::DguiRuntime runtime;
    duct::ui_theme::UiThemeRuntimeStore theme;
    duct::ui_runtime::UiIconRegistry icons;
    duct::ui_runtime::UiTexturePolicy texturePolicy;
    auto draw = MakeDrawContext(theme, icons, texturePolicy);
    ASSERT_TRUE(draw.IsOk()) << draw.GetError().Message();

    constexpr std::string_view kTargetId = "duct.test.child.scrollbar.thumb";
    constexpr std::string_view kChildId = "duct.test.child.scrollbar";

    BeginTestWindow();
    auto firstFrameResult = duct::dgui::test::BeginFrame(runtime, draw.Unwrap());
    ASSERT_TRUE(firstFrameResult.IsOk()) << firstFrameResult.GetError().Message();
    auto firstFrame = std::move(firstFrameResult).Unwrap();
    auto firstChildResult = duct::dgui::DguiChildScope::Begin(
        firstFrame.Context(), duct::dgui::DguiChildDesc{
                                  .stableId = kChildId,
                                  .size = duct::dgui::DguiVec2{80.0F, 40.0F},
                                  .verticalScrollbarSemanticTarget = kTargetId,
                              });
    ASSERT_TRUE(firstChildResult.IsOk()) << firstChildResult.GetError().Message();
    auto firstChild = std::move(firstChildResult).Unwrap();
    ImGui::Dummy(ImVec2{1.0F, 200.0F});
    EXPECT_TRUE(firstChild.End().IsOk());
    EXPECT_TRUE(firstFrame.End().IsOk());
    EndTestWindow();

    BeginTestWindow();
    auto secondFrameResult = duct::dgui::test::BeginFrame(runtime, draw.Unwrap());
    ASSERT_TRUE(secondFrameResult.IsOk()) << secondFrameResult.GetError().Message();
    auto secondFrame = std::move(secondFrameResult).Unwrap();
    ASSERT_TRUE(secondFrame.ObserveSemanticTarget(kTargetId).IsOk());
    auto secondChildResult = duct::dgui::DguiChildScope::Begin(
        secondFrame.Context(), duct::dgui::DguiChildDesc{
                                   .stableId = kChildId,
                                   .size = duct::dgui::DguiVec2{80.0F, 40.0F},
                                   .verticalScrollbarSemanticTarget = kTargetId,
                               });
    ASSERT_TRUE(secondChildResult.IsOk()) << secondChildResult.GetError().Message();
    auto secondChild = std::move(secondChildResult).Unwrap();
    ImGui::Dummy(ImVec2{1.0F, 200.0F});

    auto observed = secondFrame.ObservedSemanticTarget();
    ASSERT_TRUE(observed.IsOk()) << observed.GetError().Message();
    EXPECT_EQ(observed.Unwrap().id, kTargetId);
    EXPECT_EQ(observed.Unwrap().kind, duct::dgui::DguiSemanticTargetKind::VerticalScrollbarThumb);
    EXPECT_GT(observed.Unwrap().logicalRect.Width(), 0.0F);
    EXPECT_GT(observed.Unwrap().logicalRect.Height(), 0.0F);

    EXPECT_TRUE(secondChild.End().IsOk());
    EXPECT_TRUE(secondFrame.End().IsOk());
    EndTestWindow();
}

TEST(DguiDrawContracts, ModalPopupRepeatOpenIsIdempotentAndPreservesDraft) {
    ImGuiContextGuard guard;
    duct::dgui::DguiRuntime runtime;
    duct::ui_theme::UiThemeRuntimeStore theme;
    duct::ui_runtime::UiIconRegistry icons;
    duct::ui_runtime::UiTexturePolicy texturePolicy;
    auto draw = MakeDrawContext(theme, icons, texturePolicy);
    ASSERT_TRUE(draw.IsOk()) << draw.GetError().Message();
    char draft[] = "unchanged draft";

    BeginTestWindow();
    auto firstFrameResult = duct::dgui::test::BeginFrame(runtime, draw.Unwrap());
    ASSERT_TRUE(firstFrameResult.IsOk()) << firstFrameResult.GetError().Message();
    auto firstFrame = std::move(firstFrameResult).Unwrap();
    ASSERT_TRUE(duct::dgui::OpenPopup(firstFrame.Context(), "duct.test.modal.repeat").IsOk());
    ASSERT_TRUE(duct::dgui::OpenPopup(firstFrame.Context(), "duct.test.modal.repeat").IsOk());
    auto firstModalResult = duct::dgui::DguiPopupScope::BeginModal(
        firstFrame.Context(), duct::dgui::DguiPopupDesc{.stableId = "duct.test.modal.repeat",
                                                        .title = "Repeat Modal",
                                                        .initialSize = {.x = 240.0F, .y = 120.0F}});
    ASSERT_TRUE(firstModalResult.IsOk()) << firstModalResult.GetError().Message();
    auto firstModal = std::move(firstModalResult).Unwrap();
    ASSERT_TRUE(firstModal.IsVisible());
    EXPECT_TRUE(ImGui::IsWindowAppearing());
    auto input = duct::dgui::TextInput(
        firstFrame.Context(), duct::dgui::DguiTextInputDesc{
                                  .id = duct::dgui::DguiId{.value = "duct.test.modal.repeat.draft"},
                                  .placeholder = "Draft",
                                  .buffer = draft,
                                  .bufferSize = sizeof(draft),
                              });
    EXPECT_TRUE(input.IsOk()) << input.GetError().Message();
    EXPECT_TRUE(firstModal.End().IsOk());
    EXPECT_TRUE(firstFrame.End().IsOk());
    EndTestWindow();

    BeginTestWindow();
    auto secondFrameResult = duct::dgui::test::BeginFrame(runtime, draw.Unwrap());
    ASSERT_TRUE(secondFrameResult.IsOk()) << secondFrameResult.GetError().Message();
    auto secondFrame = std::move(secondFrameResult).Unwrap();
    ASSERT_TRUE(duct::dgui::OpenPopup(secondFrame.Context(), "duct.test.modal.repeat").IsOk());
    auto secondModalResult = duct::dgui::DguiPopupScope::BeginModal(
        secondFrame.Context(),
        duct::dgui::DguiPopupDesc{.stableId = "duct.test.modal.repeat",
                                  .title = "Repeat Modal",
                                  .initialSize = {.x = 240.0F, .y = 120.0F}});
    ASSERT_TRUE(secondModalResult.IsOk()) << secondModalResult.GetError().Message();
    auto secondModal = std::move(secondModalResult).Unwrap();
    ASSERT_TRUE(secondModal.IsVisible());
    EXPECT_FALSE(ImGui::IsWindowAppearing());
    EXPECT_STREQ(draft, "unchanged draft");
    EXPECT_TRUE(duct::dgui::CloseCurrentPopup(secondFrame.Context()).IsOk());
    EXPECT_TRUE(secondModal.End().IsOk());
    EXPECT_TRUE(secondFrame.End().IsOk());
    EndTestWindow();
}

TEST(DguiDrawContracts, ModalPopupHonorsWindowBehaviorDescriptor) {
    ImGuiContextGuard guard;
    duct::dgui::DguiRuntime runtime;
    duct::ui_theme::UiThemeRuntimeStore theme;
    duct::ui_runtime::UiIconRegistry icons;
    duct::ui_runtime::UiTexturePolicy texturePolicy;
    auto draw = MakeDrawContext(theme, icons, texturePolicy);
    ASSERT_TRUE(draw.IsOk()) << draw.GetError().Message();

    BeginTestWindow();
    auto frameResult = duct::dgui::test::BeginFrame(runtime, draw.Unwrap());
    ASSERT_TRUE(frameResult.IsOk()) << frameResult.GetError().Message();
    auto frame = std::move(frameResult).Unwrap();
    ASSERT_TRUE(duct::dgui::OpenPopup(frame.Context(), "duct.test.modal.behavior").IsOk());
    auto modalResult = duct::dgui::DguiPopupScope::BeginModal(
        frame.Context(), duct::dgui::DguiPopupDesc{.stableId = "duct.test.modal.behavior",
                                                   .title = "Behavior Modal",
                                                   .initialSize = {.x = 240.0F, .y = 120.0F},
                                                   .noSavedState = true,
                                                   .noResize = true,
                                                   .noMove = true,
                                                   .noScrollbar = true,
                                                   .noScrollWithMouse = true,
                                                   .autoResize = false});
    ASSERT_TRUE(modalResult.IsOk()) << modalResult.GetError().Message();
    auto modal = std::move(modalResult).Unwrap();
    ASSERT_TRUE(modal.IsVisible());
    ImGuiWindow* nativeWindow = ImGui::GetCurrentWindowRead();
    ASSERT_NE(nativeWindow, nullptr);
    constexpr ImGuiWindowFlags kRequiredFlags =
        ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove |
        ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse;
    EXPECT_EQ(nativeWindow->Flags & kRequiredFlags, kRequiredFlags);

    EXPECT_TRUE(duct::dgui::CloseCurrentPopup(frame.Context()).IsOk());
    EXPECT_TRUE(modal.End().IsOk());
    EXPECT_TRUE(frame.End().IsOk());
    EndTestWindow();
}

TEST(DguiDrawContracts, ModalPopupRejectsDifferentModalInTheSameFrame) {
    ImGuiContextGuard guard;
    duct::dgui::DguiRuntime runtime;
    duct::ui_theme::UiThemeRuntimeStore theme;
    duct::ui_runtime::UiIconRegistry icons;
    duct::ui_runtime::UiTexturePolicy texturePolicy;
    auto draw = MakeDrawContext(theme, icons, texturePolicy);
    ASSERT_TRUE(draw.IsOk()) << draw.GetError().Message();

    BeginTestWindow();
    auto frameResult = duct::dgui::test::BeginFrame(runtime, draw.Unwrap());
    ASSERT_TRUE(frameResult.IsOk()) << frameResult.GetError().Message();
    auto frame = std::move(frameResult).Unwrap();
    ASSERT_TRUE(duct::dgui::OpenPopup(frame.Context(), "duct.test.modal.first").IsOk());
    auto firstModalResult = duct::dgui::DguiPopupScope::BeginModal(
        frame.Context(),
        duct::dgui::DguiPopupDesc{.stableId = "duct.test.modal.first", .title = "First Modal"});
    ASSERT_TRUE(firstModalResult.IsOk()) << firstModalResult.GetError().Message();
    auto firstModal = std::move(firstModalResult).Unwrap();
    ASSERT_TRUE(firstModal.IsVisible());
    // A regular popup is a valid child of the active modal.  Only another
    // modal is rejected as a same-frame replacement.
    ASSERT_TRUE(duct::dgui::OpenPopup(frame.Context(), "duct.test.modal.menu").IsOk());
    auto nestedPopup = duct::dgui::DguiPopupScope::Begin(
        frame.Context(), duct::dgui::DguiPopupDesc{.stableId = "duct.test.modal.menu"});
    ASSERT_TRUE(nestedPopup.IsOk()) << nestedPopup.GetError().Message();
    auto menu = std::move(nestedPopup).Unwrap();
    ASSERT_TRUE(menu.IsVisible());
    EXPECT_TRUE(menu.End().IsOk());

    auto secondModal = duct::dgui::DguiPopupScope::BeginModal(
        frame.Context(),
        duct::dgui::DguiPopupDesc{.stableId = "duct.test.modal.second", .title = "Second Modal"});
    ASSERT_TRUE(secondModal.IsErr());
    EXPECT_EQ(secondModal.GetError().Code(), duct::ErrorCode::InvalidData);

    EXPECT_TRUE(duct::dgui::CloseCurrentPopup(frame.Context()).IsOk());
    EXPECT_TRUE(firstModal.End().IsOk());
    EXPECT_TRUE(frame.End().IsOk());
    EndTestWindow();
}

TEST(DguiDrawContracts, ModalPopupReportsEscapeAndEnterInteractions) {
    ImGuiContextGuard guard;
    duct::dgui::DguiRuntime runtime;
    duct::ui_theme::UiThemeRuntimeStore theme;
    duct::ui_runtime::UiIconRegistry icons;
    duct::ui_runtime::UiTexturePolicy texturePolicy;
    auto draw = MakeDrawContext(theme, icons, texturePolicy);
    ASSERT_TRUE(draw.IsOk()) << draw.GetError().Message();

    ImGui::GetIO().AddKeyEvent(ImGuiKey_Enter, true);
    BeginTestWindow();
    auto enterFrameResult = duct::dgui::test::BeginFrame(runtime, draw.Unwrap());
    ASSERT_TRUE(enterFrameResult.IsOk()) << enterFrameResult.GetError().Message();
    auto enterFrame = std::move(enterFrameResult).Unwrap();
    ASSERT_TRUE(duct::dgui::OpenPopup(enterFrame.Context(), "duct.test.modal.enter").IsOk());
    auto enterModalResult = duct::dgui::DguiPopupScope::BeginModal(
        enterFrame.Context(), duct::dgui::DguiPopupDesc{.stableId = "duct.test.modal.enter",
                                                        .title = "Enter Modal",
                                                        .activateDefaultActionOnEnter = true});
    ASSERT_TRUE(enterModalResult.IsOk()) << enterModalResult.GetError().Message();
    auto enterModal = std::move(enterModalResult).Unwrap();
    ASSERT_TRUE(enterModal.IsVisible());
    EXPECT_TRUE(enterModal.Interaction().enterPressed);
    EXPECT_FALSE(enterModal.Interaction().escapePressed);
    EXPECT_TRUE(duct::dgui::CloseCurrentPopup(enterFrame.Context()).IsOk());
    EXPECT_TRUE(enterModal.End().IsOk());
    EXPECT_TRUE(enterFrame.End().IsOk());
    EndTestWindow();

    ImGui::GetIO().AddKeyEvent(ImGuiKey_Escape, true);
    BeginTestWindow();
    auto escapeFrameResult = duct::dgui::test::BeginFrame(runtime, draw.Unwrap());
    ASSERT_TRUE(escapeFrameResult.IsOk()) << escapeFrameResult.GetError().Message();
    auto escapeFrame = std::move(escapeFrameResult).Unwrap();
    ASSERT_TRUE(duct::dgui::OpenPopup(escapeFrame.Context(), "duct.test.modal.escape").IsOk());
    auto escapeModalResult = duct::dgui::DguiPopupScope::BeginModal(
        escapeFrame.Context(), duct::dgui::DguiPopupDesc{.stableId = "duct.test.modal.escape",
                                                         .title = "Escape Modal",
                                                         .closeOnEscape = true});
    ASSERT_TRUE(escapeModalResult.IsOk()) << escapeModalResult.GetError().Message();
    auto escapeModal = std::move(escapeModalResult).Unwrap();
    ASSERT_TRUE(escapeModal.IsVisible());
    EXPECT_FALSE(escapeModal.Interaction().enterPressed);
    EXPECT_TRUE(escapeModal.Interaction().escapePressed);
    EXPECT_TRUE(escapeModal.End().IsOk());
    EXPECT_TRUE(escapeFrame.End().IsOk());
    EndTestWindow();
}

TEST(DguiDrawContracts, ControlsInputAndSelectValidatePublicDesc) {
    ImGuiContextGuard guard;
    duct::dgui::DguiRuntime runtime;
    duct::ui_theme::UiThemeRuntimeStore theme;
    duct::ui_runtime::UiIconRegistry icons;
    duct::ui_runtime::UiTexturePolicy texturePolicy;
    auto draw = MakeDrawContext(theme, icons, texturePolicy);
    ASSERT_TRUE(draw.IsOk()) << draw.GetError().Message();

    BeginTestWindow();
    auto frameResult = duct::dgui::test::BeginFrame(runtime, draw.Unwrap());
    ASSERT_TRUE(frameResult.IsOk()) << frameResult.GetError().Message();
    auto frame = std::move(frameResult).Unwrap();
    auto missingBuffer =
        duct::dgui::TextInput(frame.Context(), duct::dgui::DguiTextInputDesc{
                                                   .id = duct::dgui::DguiId{.value = "test.input"},
                                               });
    auto missingDynamicValue = duct::dgui::TextInput(
        frame.Context(), duct::dgui::DguiDynamicTextInputDesc{
                             .id = duct::dgui::DguiId{.value = "test.dynamic_input"},
                         });
    char validBuffer[16]{};
    std::string validDynamicValue;
    auto invalidInputRole = duct::dgui::TextInput(
        frame.Context(), duct::dgui::DguiTextInputDesc{
                             .id = duct::dgui::DguiId{.value = "test.input.invalid_role"},
                             .buffer = validBuffer,
                             .bufferSize = std::size(validBuffer),
                             .font = static_cast<duct::ui_theme::UiFontRole>(255),
                         });
    auto invalidInputBinding = duct::dgui::TextInput(
        frame.Context(), duct::dgui::DguiTextInputDesc{
                             .id = duct::dgui::DguiId{.value = "test.input.invalid_binding"},
                             .buffer = validBuffer,
                             .bufferSize = std::size(validBuffer),
                             .font = duct::ui_theme::UiFontBinding{},
                         });
    auto staleDynamicBinding = duct::dgui::TextInput(
        frame.Context(),
        duct::dgui::DguiDynamicTextInputDesc{
            .id = duct::dgui::DguiId{.value = "test.dynamic_input.stale_binding"},
            .value = &validDynamicValue,
            .font =
                duct::ui_theme::UiFontBinding{
                    .handle = duct::ui_theme::UiFontHandle{.slot = 9, .generation = 9},
                    .sizePx = 11.0F,
                },
        });
    auto missingId = duct::dgui::SelectOption(frame.Context(), duct::dgui::DguiSelectOptionDesc{
                                                                   .label = "Option",
                                                               });
    auto missingLabel = duct::dgui::SelectOption(
        frame.Context(), duct::dgui::DguiSelectOptionDesc{
                             .id = duct::dgui::DguiId{.value = "test.option"},
                         });
    auto invalidFont = duct::dgui::SelectOption(
        frame.Context(), duct::dgui::DguiSelectOptionDesc{
                             .id = duct::dgui::DguiId{.value = "test.option.invalid_font"},
                             .label = "Option",
                             .fontRole = static_cast<duct::ui_theme::UiFontRole>(255),
                         });
    auto selectedOption = duct::dgui::SelectOption(
        frame.Context(), duct::dgui::DguiSelectOptionDesc{
                             .id = duct::dgui::DguiId{.value = "test.option.selected"},
                             .label = "Selected option",
                             .selected = true,
                         });

    EXPECT_TRUE(missingBuffer.IsErr());
    EXPECT_TRUE(missingDynamicValue.IsErr());
    EXPECT_TRUE(invalidInputRole.IsErr());
    EXPECT_TRUE(invalidInputBinding.IsErr());
    EXPECT_TRUE(staleDynamicBinding.IsErr());
    EXPECT_TRUE(missingId.IsErr());
    EXPECT_TRUE(missingLabel.IsErr());
    EXPECT_TRUE(invalidFont.IsErr());
    ASSERT_TRUE(selectedOption.IsOk()) << selectedOption.GetError().Message();
    EXPECT_TRUE(selectedOption.Unwrap().selected);

    auto ended = frame.End();
    EXPECT_TRUE(ended.IsOk()) << ended.GetError().Message();
    EndTestWindow();
}

TEST(DguiDrawContracts, TextInputUsesExplicitFontBindingSize) {
    ImGuiContextGuard guard;
    duct::dgui::DguiRuntime runtime;
    duct::ui_theme::UiThemeRuntimeStore theme;
    duct::ui_runtime::UiIconRegistry icons;
    duct::ui_runtime::UiTexturePolicy texturePolicy;
    auto draw = MakeDrawContext(theme, icons, texturePolicy);
    ASSERT_TRUE(draw.IsOk()) << draw.GetError().Message();
    char themeValue[16]{};
    char explicitValue[16]{};

    BeginTestWindow();
    auto frameResult = duct::dgui::test::BeginFrame(runtime, draw.Unwrap());
    ASSERT_TRUE(frameResult.IsOk()) << frameResult.GetError().Message();
    auto frame = std::move(frameResult).Unwrap();
    ASSERT_TRUE(
        duct::dgui::SetCursorScreenPosition(frame.Context(), {.x = 10.0F, .y = 10.0F}).IsOk());
    auto themeInput = duct::dgui::TextInput(
        frame.Context(), duct::dgui::DguiTextInputDesc{
                             .id = duct::dgui::DguiId{.value = "test.input.theme_font"},
                             .buffer = themeValue,
                             .bufferSize = std::size(themeValue),
                             .width = 100.0F,
                         });
    ASSERT_TRUE(themeInput.IsOk()) << themeInput.GetError().Message();
    auto themeRect = duct::dgui::LastItemRect(frame.Context());
    ASSERT_TRUE(themeRect.IsOk()) << themeRect.GetError().Message();

    ASSERT_TRUE(
        duct::dgui::SetCursorScreenPosition(frame.Context(), {.x = 10.0F, .y = 60.0F}).IsOk());
    auto explicitInput = duct::dgui::TextInput(
        frame.Context(),
        duct::dgui::DguiTextInputDesc{
            .id = duct::dgui::DguiId{.value = "test.input.explicit_font"},
            .buffer = explicitValue,
            .bufferSize = std::size(explicitValue),
            .font =
                duct::ui_theme::UiFontBinding{
                    .handle = duct::ui_theme::UiFontHandle{.slot = 1, .generation = 1},
                    .sizePx = 11.0F,
                },
            .width = 100.0F,
        });
    ASSERT_TRUE(explicitInput.IsOk()) << explicitInput.GetError().Message();
    auto explicitRect = duct::dgui::LastItemRect(frame.Context());
    ASSERT_TRUE(explicitRect.IsOk()) << explicitRect.GetError().Message();

    EXPECT_LT(explicitRect.Unwrap().max.y - explicitRect.Unwrap().min.y,
              themeRect.Unwrap().max.y - themeRect.Unwrap().min.y);
    EXPECT_TRUE(frame.End().IsOk());
    EndTestWindow();
}

TEST(DguiDrawContracts, DynamicTextInputPreservesOwnedTextBeyondLegacyPathCapacity) {
    ImGuiContextGuard guard;
    duct::dgui::DguiRuntime runtime;
    duct::ui_theme::UiThemeRuntimeStore theme;
    duct::ui_runtime::UiIconRegistry icons;
    duct::ui_runtime::UiTexturePolicy texturePolicy;
    auto draw = MakeDrawContext(theme, icons, texturePolicy);
    ASSERT_TRUE(draw.IsOk()) << draw.GetError().Message();
    const std::string expected =
        "D:/Projects/\xE9\xA1\xB9\xE7\x9B\xAE/\xF0\x9F\x98\x80/" + std::string(300, 'x');
    std::string value = expected;

    BeginTestWindow();
    auto frameResult = duct::dgui::test::BeginFrame(runtime, draw.Unwrap());
    ASSERT_TRUE(frameResult.IsOk()) << frameResult.GetError().Message();
    auto frame = std::move(frameResult).Unwrap();
    auto input = duct::dgui::TextInput(frame.Context(),
                                       duct::dgui::DguiDynamicTextInputDesc{
                                           .id = duct::dgui::DguiId{.value = "test.dynamic_input"},
                                           .value = &value,
                                       });

    ASSERT_TRUE(input.IsOk()) << input.GetError().Message();
    EXPECT_EQ(value, expected);
    EXPECT_TRUE(frame.End().IsOk());
    EndTestWindow();
}

TEST(DguiDrawContracts, DynamicTextInputGrowsOwnedStringThroughResizeCallback) {
    ImGuiContextGuard guard;
    duct::dgui::DguiRuntime runtime;
    duct::ui_theme::UiThemeRuntimeStore theme;
    duct::ui_runtime::UiIconRegistry icons;
    duct::ui_runtime::UiTexturePolicy texturePolicy;
    auto draw = MakeDrawContext(theme, icons, texturePolicy);
    ASSERT_TRUE(draw.IsOk()) << draw.GetError().Message();
    std::string value = "x";
    value.shrink_to_fit();

    BeginTestWindow();
    auto baselineFrameResult = duct::dgui::test::BeginFrame(runtime, draw.Unwrap());
    ASSERT_TRUE(baselineFrameResult.IsOk()) << baselineFrameResult.GetError().Message();
    auto baselineFrame = std::move(baselineFrameResult).Unwrap();
    auto baseline = duct::dgui::TextInput(
        baselineFrame.Context(), duct::dgui::DguiDynamicTextInputDesc{
                                     .id = duct::dgui::DguiId{.value = "test.dynamic_input.resize"},
                                     .value = &value,
                                 });
    ASSERT_TRUE(baseline.IsOk()) << baseline.GetError().Message();
    EXPECT_TRUE(baselineFrame.End().IsOk());
    EndTestWindow();

    duct::dgui::test::QueueMousePosition(20.0F, 35.0F);
    duct::dgui::test::QueuePrimaryMouseButton(true);
    BeginTestWindow();
    auto pressedFrameResult = duct::dgui::test::BeginFrame(runtime, draw.Unwrap());
    ASSERT_TRUE(pressedFrameResult.IsOk()) << pressedFrameResult.GetError().Message();
    auto pressedFrame = std::move(pressedFrameResult).Unwrap();
    auto pressed = duct::dgui::TextInput(
        pressedFrame.Context(), duct::dgui::DguiDynamicTextInputDesc{
                                    .id = duct::dgui::DguiId{.value = "test.dynamic_input.resize"},
                                    .value = &value,
                                });
    ASSERT_TRUE(pressed.IsOk()) << pressed.GetError().Message();
    EXPECT_TRUE(pressed.Unwrap().active);
    EXPECT_TRUE(pressedFrame.End().IsOk());
    EndTestWindow();

    const std::string appended = "\xF0\x9F\x98\x80" + std::string(300, 'z');
    duct::dgui::test::QueueMousePosition(20.0F, 35.0F);
    duct::dgui::test::QueuePrimaryMouseButton(false);
    BeginTestWindow();
    auto releaseFrameResult = duct::dgui::test::BeginFrame(runtime, draw.Unwrap());
    ASSERT_TRUE(releaseFrameResult.IsOk()) << releaseFrameResult.GetError().Message();
    auto releaseFrame = std::move(releaseFrameResult).Unwrap();
    auto released = duct::dgui::TextInput(
        releaseFrame.Context(), duct::dgui::DguiDynamicTextInputDesc{
                                    .id = duct::dgui::DguiId{.value = "test.dynamic_input.resize"},
                                    .value = &value,
                                });
    ASSERT_TRUE(released.IsOk()) << released.GetError().Message();
    EXPECT_TRUE(released.Unwrap().active);
    EXPECT_TRUE(releaseFrame.End().IsOk());
    EndTestWindow();

    ImGui::GetIO().AddInputCharactersUTF8(appended.c_str());
    BeginTestWindow();
    auto editFrameResult = duct::dgui::test::BeginFrame(runtime, draw.Unwrap());
    ASSERT_TRUE(editFrameResult.IsOk()) << editFrameResult.GetError().Message();
    auto editFrame = std::move(editFrameResult).Unwrap();
    auto edited = duct::dgui::TextInput(
        editFrame.Context(), duct::dgui::DguiDynamicTextInputDesc{
                                 .id = duct::dgui::DguiId{.value = "test.dynamic_input.resize"},
                                 .value = &value,
                             });
    ASSERT_TRUE(edited.IsOk()) << edited.GetError().Message();
    EXPECT_TRUE(editFrame.End().IsOk());
    EndTestWindow();

    EXPECT_EQ(value, "x" + appended);
}

TEST(DguiDrawContracts, FrameEndRejectsOpenSemanticScope) {
    ImGuiContextGuard guard;
    duct::dgui::DguiRuntime runtime;
    duct::ui_theme::UiThemeRuntimeStore theme;
    duct::ui_runtime::UiIconRegistry icons;
    duct::ui_runtime::UiTexturePolicy texturePolicy;
    auto draw = MakeDrawContext(theme, icons, texturePolicy);
    ASSERT_TRUE(draw.IsOk()) << draw.GetError().Message();

    BeginTestWindow();
    auto frameResult = duct::dgui::test::BeginFrame(runtime, draw.Unwrap());
    ASSERT_TRUE(frameResult.IsOk()) << frameResult.GetError().Message();
    auto frame = std::move(frameResult).Unwrap();

    auto styleResult = duct::dgui::DguiStyleScope::Begin(
        frame.Context(), duct::dgui::DguiStyleScopeDesc{
                             .preset = duct::dgui::DguiStylePreset::TransparentInput,
                             .padding = duct::dgui::DguiVec2{2.0F, 2.0F},
                         });
    ASSERT_TRUE(styleResult.IsOk()) << styleResult.GetError().Message();
    auto style = std::move(styleResult).Unwrap();

    auto blocked = frame.End();
    EXPECT_TRUE(blocked.IsErr());
    EXPECT_TRUE(style.End().IsOk());

    auto ended = frame.End();
    EXPECT_TRUE(ended.IsOk()) << ended.GetError().Message();
    EndTestWindow();
}

TEST(DguiDrawContracts, TransparentInputStyleCanOverrideTextAndPlaceholderColors) {
    ImGuiContextGuard guard;
    duct::dgui::DguiRuntime runtime;
    duct::ui_theme::UiThemeRuntimeStore theme;
    duct::ui_runtime::UiIconRegistry icons;
    duct::ui_runtime::UiTexturePolicy texturePolicy;
    auto draw = MakeDrawContext(theme, icons, texturePolicy);
    ASSERT_TRUE(draw.IsOk()) << draw.GetError().Message();

    BeginTestWindow();
    auto frameResult = duct::dgui::test::BeginFrame(runtime, draw.Unwrap());
    ASSERT_TRUE(frameResult.IsOk()) << frameResult.GetError().Message();
    auto frame = std::move(frameResult).Unwrap();

    constexpr ImU32 kText = IM_COL32(188, 188, 188, 255);
    constexpr ImU32 kPlaceholder = IM_COL32(120, 120, 120, 255);
    auto styleResult = duct::dgui::DguiStyleScope::Begin(
        frame.Context(), duct::dgui::DguiStyleScopeDesc{
                             .preset = duct::dgui::DguiStylePreset::TransparentInput,
                             .padding = duct::dgui::DguiVec2{4.0F, 5.0F},
                             .secondColor = kText,
                             .thirdColor = kPlaceholder,
                         });
    ASSERT_TRUE(styleResult.IsOk()) << styleResult.GetError().Message();
    auto style = std::move(styleResult).Unwrap();
    EXPECT_EQ(ImGui::ColorConvertFloat4ToU32(ImGui::GetStyleColorVec4(ImGuiCol_Text)), kText);
    EXPECT_EQ(ImGui::ColorConvertFloat4ToU32(ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled)),
              kPlaceholder);
    EXPECT_TRUE(style.End().IsOk());
    EXPECT_TRUE(frame.End().IsOk());
    EndTestWindow();
}

TEST(DguiDrawContracts, StyleScopeRejectsInvalidDescriptionWithoutPushingNativeState) {
    ImGuiContextGuard guard;
    duct::dgui::DguiRuntime runtime;
    duct::ui_theme::UiThemeRuntimeStore theme;
    duct::ui_runtime::UiIconRegistry icons;
    duct::ui_runtime::UiTexturePolicy texturePolicy;
    auto draw = MakeDrawContext(theme, icons, texturePolicy);
    ASSERT_TRUE(draw.IsOk()) << draw.GetError().Message();

    BeginTestWindow();
    auto frameResult = duct::dgui::test::BeginFrame(runtime, draw.Unwrap());
    ASSERT_TRUE(frameResult.IsOk()) << frameResult.GetError().Message();
    auto frame = std::move(frameResult).Unwrap();

    const int initialColorStackSize = GImGui->ColorStack.Size;
    const int initialStyleVarStackSize = GImGui->StyleVarStack.Size;
    auto invalidPreset = duct::dgui::DguiStyleScope::Begin(
        frame.Context(), duct::dgui::DguiStyleScopeDesc{
                             .preset = static_cast<duct::dgui::DguiStylePreset>(0xFFU),
                         });
    EXPECT_TRUE(invalidPreset.IsErr());
    auto invalidPadding = duct::dgui::DguiStyleScope::Begin(
        frame.Context(), duct::dgui::DguiStyleScopeDesc{
                             .padding =
                                 duct::dgui::DguiVec2{
                                     std::numeric_limits<float>::quiet_NaN(),
                                     0.0F,
                                 },
                         });
    EXPECT_TRUE(invalidPadding.IsErr());
    auto invalidScrollbar =
        duct::dgui::DguiStyleScope::Begin(frame.Context(), duct::dgui::DguiStyleScopeDesc{
                                                               .scrollbarSize = -1.0F,
                                                           });
    EXPECT_TRUE(invalidScrollbar.IsErr());
    EXPECT_EQ(GImGui->ColorStack.Size, initialColorStackSize);
    EXPECT_EQ(GImGui->StyleVarStack.Size, initialStyleVarStackSize);

    EXPECT_TRUE(frame.End().IsOk());
    EndTestWindow();
}

TEST(DguiDrawContracts, FrameAbortUnwindsSemanticScopes) {
    ImGuiContextGuard guard;
    duct::dgui::DguiRuntime runtime;
    duct::ui_theme::UiThemeRuntimeStore theme;
    duct::ui_runtime::UiIconRegistry icons;
    duct::ui_runtime::UiTexturePolicy texturePolicy;
    auto draw = MakeDrawContext(theme, icons, texturePolicy);
    ASSERT_TRUE(draw.IsOk()) << draw.GetError().Message();

    BeginTestWindow();
    auto frameResult = duct::dgui::test::BeginFrame(runtime, draw.Unwrap());
    ASSERT_TRUE(frameResult.IsOk()) << frameResult.GetError().Message();
    auto frame = std::move(frameResult).Unwrap();

    {
        auto styleResult = duct::dgui::DguiStyleScope::Begin(
            frame.Context(), duct::dgui::DguiStyleScopeDesc{
                                 .preset = duct::dgui::DguiStylePreset::ChildList,
                                 .padding = duct::dgui::DguiVec2{2.0F, 2.0F},
                             });
        ASSERT_TRUE(styleResult.IsOk()) << styleResult.GetError().Message();
        auto style = std::move(styleResult).Unwrap();
        auto childResult = duct::dgui::DguiChildScope::Begin(
            frame.Context(), duct::dgui::DguiChildDesc{
                                 .stableId = "duct.test.abort.child",
                                 .size = duct::dgui::DguiVec2{48.0F, 48.0F},
                             });
        ASSERT_TRUE(childResult.IsOk()) << childResult.GetError().Message();
        auto child = std::move(childResult).Unwrap();

        auto aborted = frame.Abort();
        EXPECT_TRUE(aborted.IsOk()) << aborted.GetError().Message();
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
    ASSERT_TRUE(draw.IsOk()) << draw.GetError().Message();

    BeginTestWindow();
    auto frameResult = duct::dgui::test::BeginFrame(runtime, draw.Unwrap());
    ASSERT_TRUE(frameResult.IsOk()) << frameResult.GetError().Message();
    auto frame = std::move(frameResult).Unwrap();

    auto groupResult = duct::dgui::DguiGroupScope::Begin(frame.Context());
    ASSERT_TRUE(groupResult.IsOk()) << groupResult.GetError().Message();
    auto group = std::move(groupResult).Unwrap();
    auto treeResult = duct::dgui::DguiTreeNodeScope::Begin(
        frame.Context(), duct::dgui::DguiTreeNodeDesc{
                             .id = duct::dgui::DguiId{.value = "scene.entity.open-scope"},
                             .label = "Entity",
                             .defaultOpen = true,
                         });
    ASSERT_TRUE(treeResult.IsOk()) << treeResult.GetError().Message();
    auto tree = std::move(treeResult).Unwrap();
    ASSERT_TRUE(tree.IsOpen());

    auto blocked = frame.End();
    EXPECT_TRUE(blocked.IsErr());
    EXPECT_TRUE(tree.End().IsOk());
    EXPECT_TRUE(group.End().IsOk());

    auto ended = frame.End();
    EXPECT_TRUE(ended.IsOk()) << ended.GetError().Message();
    EndTestWindow();
}

TEST(DguiDrawContracts, FrameAbortUnwindsGroupAndTreeScopes) {
    ImGuiContextGuard guard;
    duct::dgui::DguiRuntime runtime;
    duct::ui_theme::UiThemeRuntimeStore theme;
    duct::ui_runtime::UiIconRegistry icons;
    duct::ui_runtime::UiTexturePolicy texturePolicy;
    auto draw = MakeDrawContext(theme, icons, texturePolicy);
    ASSERT_TRUE(draw.IsOk()) << draw.GetError().Message();

    BeginTestWindow();
    auto frameResult = duct::dgui::test::BeginFrame(runtime, draw.Unwrap());
    ASSERT_TRUE(frameResult.IsOk()) << frameResult.GetError().Message();
    auto frame = std::move(frameResult).Unwrap();

    {
        auto groupResult = duct::dgui::DguiGroupScope::Begin(frame.Context());
        ASSERT_TRUE(groupResult.IsOk()) << groupResult.GetError().Message();
        auto group = std::move(groupResult).Unwrap();
        auto treeResult = duct::dgui::DguiTreeNodeScope::Begin(
            frame.Context(), duct::dgui::DguiTreeNodeDesc{
                                 .id = duct::dgui::DguiId{.value = "scene.entity.abort-scope"},
                                 .label = "Entity",
                                 .defaultOpen = true,
                             });
        ASSERT_TRUE(treeResult.IsOk()) << treeResult.GetError().Message();
        auto tree = std::move(treeResult).Unwrap();
        ASSERT_TRUE(tree.IsOpen());

        auto aborted = frame.Abort();
        EXPECT_TRUE(aborted.IsOk()) << aborted.GetError().Message();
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
    ASSERT_TRUE(draw.IsOk()) << draw.GetError().Message();

    BeginTestWindow();
    auto frameResult = duct::dgui::test::BeginFrame(runtime, draw.Unwrap());
    ASSERT_TRUE(frameResult.IsOk()) << frameResult.GetError().Message();
    auto frame = std::move(frameResult).Unwrap();
    auto disabledResult = duct::dgui::DguiDisabledScope::Begin(frame.Context());
    ASSERT_TRUE(disabledResult.IsOk()) << disabledResult.GetError().Message();
    auto disabled = std::move(disabledResult).Unwrap();

    auto blocked = frame.End();
    EXPECT_TRUE(blocked.IsErr());
    EXPECT_TRUE(disabled.End().IsOk());

    auto ended = frame.End();
    EXPECT_TRUE(ended.IsOk()) << ended.GetError().Message();
    EndTestWindow();
}

TEST(DguiDrawContracts, FrameAbortUnwindsDisabledScope) {
    ImGuiContextGuard guard;
    duct::dgui::DguiRuntime runtime;
    duct::ui_theme::UiThemeRuntimeStore theme;
    duct::ui_runtime::UiIconRegistry icons;
    duct::ui_runtime::UiTexturePolicy texturePolicy;
    auto draw = MakeDrawContext(theme, icons, texturePolicy);
    ASSERT_TRUE(draw.IsOk()) << draw.GetError().Message();

    BeginTestWindow();
    auto frameResult = duct::dgui::test::BeginFrame(runtime, draw.Unwrap());
    ASSERT_TRUE(frameResult.IsOk()) << frameResult.GetError().Message();
    auto frame = std::move(frameResult).Unwrap();

    {
        auto disabledResult = duct::dgui::DguiDisabledScope::Begin(frame.Context());
        ASSERT_TRUE(disabledResult.IsOk()) << disabledResult.GetError().Message();
        auto disabled = std::move(disabledResult).Unwrap();

        auto aborted = frame.Abort();
        EXPECT_TRUE(aborted.IsOk()) << aborted.GetError().Message();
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
    ASSERT_TRUE(draw.IsOk()) << draw.GetError().Message();

    BeginTestWindow();
    auto frameResult = duct::dgui::test::BeginFrame(runtime, draw.Unwrap());
    ASSERT_TRUE(frameResult.IsOk()) << frameResult.GetError().Message();
    auto frame = std::move(frameResult).Unwrap();
    auto canvasResult = duct::dgui::DguiCanvas::Create(frame);
    ASSERT_TRUE(canvasResult.IsOk()) << canvasResult.GetError().Message();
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
    ASSERT_TRUE(valid.IsOk()) << valid.GetError().Message();
    auto scope = std::move(valid).Unwrap();
    EXPECT_TRUE(scope.IsActive());
    EXPECT_TRUE(scope.End().IsOk());
    EXPECT_FALSE(scope.IsActive());

    auto ended = frame.End();
    EXPECT_TRUE(ended.IsOk()) << ended.GetError().Message();
    EndTestWindow();
}

TEST(DguiDrawContracts, FrameEndRejectsOpenCanvasClipScope) {
    ImGuiContextGuard guard;
    duct::dgui::DguiRuntime runtime;
    duct::ui_theme::UiThemeRuntimeStore theme;
    duct::ui_runtime::UiIconRegistry icons;
    duct::ui_runtime::UiTexturePolicy texturePolicy;
    auto draw = MakeDrawContext(theme, icons, texturePolicy);
    ASSERT_TRUE(draw.IsOk()) << draw.GetError().Message();

    BeginTestWindow();
    auto frameResult = duct::dgui::test::BeginFrame(runtime, draw.Unwrap());
    ASSERT_TRUE(frameResult.IsOk()) << frameResult.GetError().Message();
    auto frame = std::move(frameResult).Unwrap();
    auto canvasResult = duct::dgui::DguiCanvas::Create(frame);
    ASSERT_TRUE(canvasResult.IsOk()) << canvasResult.GetError().Message();
    auto canvas = std::move(canvasResult).Unwrap();
    auto clipResult = canvas.BeginClipScope(duct::dgui::DguiCanvasClipScopeDesc{
        .min = {.x = 1.0F, .y = 1.0F},
        .max = {.x = 20.0F, .y = 20.0F},
    });
    ASSERT_TRUE(clipResult.IsOk()) << clipResult.GetError().Message();
    auto clip = std::move(clipResult).Unwrap();

    auto blocked = frame.End();
    EXPECT_TRUE(blocked.IsErr());
    EXPECT_TRUE(clip.End().IsOk());

    auto ended = frame.End();
    EXPECT_TRUE(ended.IsOk()) << ended.GetError().Message();
    EndTestWindow();
}

TEST(DguiDrawContracts, FrameAbortUnwindsCanvasClipScope) {
    ImGuiContextGuard guard;
    duct::dgui::DguiRuntime runtime;
    duct::ui_theme::UiThemeRuntimeStore theme;
    duct::ui_runtime::UiIconRegistry icons;
    duct::ui_runtime::UiTexturePolicy texturePolicy;
    auto draw = MakeDrawContext(theme, icons, texturePolicy);
    ASSERT_TRUE(draw.IsOk()) << draw.GetError().Message();

    BeginTestWindow();
    auto frameResult = duct::dgui::test::BeginFrame(runtime, draw.Unwrap());
    ASSERT_TRUE(frameResult.IsOk()) << frameResult.GetError().Message();
    auto frame = std::move(frameResult).Unwrap();
    auto canvasResult = duct::dgui::DguiCanvas::Create(frame);
    ASSERT_TRUE(canvasResult.IsOk()) << canvasResult.GetError().Message();
    auto canvas = std::move(canvasResult).Unwrap();

    {
        auto clipResult = canvas.BeginClipScope(duct::dgui::DguiCanvasClipScopeDesc{
            .min = {.x = 1.0F, .y = 1.0F},
            .max = {.x = 20.0F, .y = 20.0F},
        });
        ASSERT_TRUE(clipResult.IsOk()) << clipResult.GetError().Message();
        auto clip = std::move(clipResult).Unwrap();

        auto aborted = frame.Abort();
        EXPECT_TRUE(aborted.IsOk()) << aborted.GetError().Message();
    }

    EndTestWindow();
}

TEST(DguiDrawContracts, ControlLayoutRequiresActiveContext) {
    auto inactiveFrame = duct::dgui::DguiFrame{};
    const auto& context = inactiveFrame.Context();

    EXPECT_TRUE(
        duct::dgui::SetCursorScreenPosition(context, duct::dgui::DguiVec2{1.0F, 1.0F}).IsErr());
    EXPECT_TRUE(duct::dgui::SetPointerCursorShape(
                    context, duct::dgui::DguiPointerCursorShape::ResizeEastWest)
                    .IsErr());
    EXPECT_TRUE(duct::dgui::SetNextItemWidth(context, 10.0F).IsErr());
    EXPECT_TRUE(
        duct::dgui::SetNextWindowPosition(context, duct::dgui::DguiVec2{1.0F, 1.0F}).IsErr());
    EXPECT_TRUE(duct::dgui::SetNextWindowSize(context, duct::dgui::DguiVec2{10.0F, 10.0F}).IsErr());
    EXPECT_TRUE(duct::dgui::Spacing(context).IsErr());
    EXPECT_TRUE(
        duct::dgui::KeyPressed(inactiveFrame.Context(), duct::dgui::DguiKey::Escape).IsErr());
    EXPECT_TRUE(duct::dgui::QueryInputState(inactiveFrame.Context()).IsErr());
    EXPECT_TRUE(duct::dgui::Dummy(context, duct::dgui::DguiVec2{1.0F, 1.0F}).IsErr());
}

TEST(DguiDrawContracts, CanvasLayoutAndDguiKeyQueriesValidatePublicInputs) {
    ImGuiContextGuard guard;
    duct::dgui::DguiRuntime runtime;
    duct::ui_theme::UiThemeRuntimeStore theme;
    duct::ui_runtime::UiIconRegistry icons;
    duct::ui_runtime::UiTexturePolicy texturePolicy;
    auto draw = MakeDrawContext(theme, icons, texturePolicy);
    ASSERT_TRUE(draw.IsOk()) << draw.GetError().Message();

    BeginTestWindow();
    auto frameResult = duct::dgui::test::BeginFrame(runtime, draw.Unwrap());
    ASSERT_TRUE(frameResult.IsOk()) << frameResult.GetError().Message();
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
    EXPECT_TRUE(duct::dgui::SetPointerCursorShape(
                    frame.Context(), duct::dgui::DguiPointerCursorShape::ResizeEastWest)
                    .IsOk());
    EXPECT_EQ(ImGui::GetMouseCursor(), ImGuiMouseCursor_ResizeEW);
    EXPECT_TRUE(duct::dgui::SetPointerCursorShape(
                    frame.Context(), static_cast<duct::dgui::DguiPointerCursorShape>(255))
                    .IsErr());
    EXPECT_TRUE(duct::dgui::SetNextItemWidth(frame.Context(), 20.0F).IsOk());
    EXPECT_TRUE(duct::dgui::SetNextWindowPosition(frame.Context(), duct::dgui::DguiVec2{8.0F, 8.0F})
                    .IsOk());
    EXPECT_TRUE(
        duct::dgui::SetNextWindowSize(frame.Context(), duct::dgui::DguiVec2{40.0F, 0.0F}).IsOk());
    EXPECT_TRUE(duct::dgui::Spacing(frame.Context()).IsOk());
    auto key = duct::dgui::KeyPressed(frame.Context(), duct::dgui::DguiKey::Escape);
    ASSERT_TRUE(key.IsOk()) << key.GetError().Message();
    EXPECT_FALSE(key.Unwrap().pressed);
    EXPECT_TRUE(duct::dgui::Dummy(frame.Context(), duct::dgui::DguiVec2{1.0F, 1.0F}).IsOk());

    auto ended = frame.End();
    EXPECT_TRUE(ended.IsOk()) << ended.GetError().Message();
    EndTestWindow();
}

TEST(DguiDrawContracts, TypedInputQueriesExposeKeysModifiersAndTextInputOwnership) {
    ImGuiContextGuard guard;
    duct::dgui::DguiRuntime runtime;
    duct::ui_theme::UiThemeRuntimeStore theme;
    duct::ui_runtime::UiIconRegistry icons;
    duct::ui_runtime::UiTexturePolicy texturePolicy;
    auto draw = MakeDrawContext(theme, icons, texturePolicy);
    ASSERT_TRUE(draw.IsOk()) << draw.GetError().Message();

    ImGuiIO& io = ImGui::GetIO();
    io.AddKeyEvent(ImGuiKey_Q, true);
    io.AddKeyEvent(ImGuiKey_A, true);
    io.AddKeyEvent(ImGuiKey_Insert, true);
    io.AddKeyEvent(ImGuiKey_Enter, true);
    io.AddKeyEvent(ImGuiKey_Tab, true);
    io.AddKeyEvent(ImGuiKey_UpArrow, true);
    io.AddKeyEvent(ImGuiKey_DownArrow, true);
    io.AddKeyEvent(ImGuiMod_Shift, true);
    io.AddMouseButtonEvent(ImGuiMouseButton_Left, true);
    BeginTestWindow();
    io.WantTextInput = true;

    auto frameResult = duct::dgui::test::BeginFrame(runtime, draw.Unwrap());
    ASSERT_TRUE(frameResult.IsOk()) << frameResult.GetError().Message();
    auto frame = std::move(frameResult).Unwrap();

    io.MousePos = ImVec2{143.0F, 287.0F};
    io.MouseDelta = ImVec2{-4.0F, 9.0F};
    io.MouseWheelH = -0.5F;
    io.MouseWheel = 1.25F;
    io.DisplayFramebufferScale = ImVec2{2.0F, 2.0F};

    for (const auto key :
         {duct::dgui::DguiKey::Q, duct::dgui::DguiKey::A, duct::dgui::DguiKey::Insert,
          duct::dgui::DguiKey::Enter, duct::dgui::DguiKey::Tab, duct::dgui::DguiKey::UpArrow,
          duct::dgui::DguiKey::DownArrow}) {
        auto pressed = duct::dgui::KeyPressed(frame.Context(), key, false);
        ASSERT_TRUE(pressed.IsOk()) << pressed.GetError().Message();
        EXPECT_TRUE(pressed.Unwrap().pressed);
    }
    auto notPressed = duct::dgui::KeyPressed(frame.Context(), duct::dgui::DguiKey::W, false);
    ASSERT_TRUE(notPressed.IsOk()) << notPressed.GetError().Message();
    EXPECT_FALSE(notPressed.Unwrap().pressed);
    EXPECT_TRUE(
        duct::dgui::KeyPressed(frame.Context(), static_cast<duct::dgui::DguiKey>(255), false)
            .IsErr());

    auto input = duct::dgui::QueryInputState(frame.Context());
    ASSERT_TRUE(input.IsOk()) << input.GetError().Message();
    EXPECT_TRUE(input.Unwrap().textInputActive);
    EXPECT_TRUE(input.Unwrap().shiftDown);
    EXPECT_TRUE(input.Unwrap().primaryPointerDown);
    EXPECT_TRUE(input.Unwrap().primaryPointerPressed);
    EXPECT_FALSE(input.Unwrap().primaryPointerReleased);
    EXPECT_FLOAT_EQ(input.Unwrap().pointerPosition.x, 143.0F);
    EXPECT_FLOAT_EQ(input.Unwrap().pointerPosition.y, 287.0F);
    EXPECT_FLOAT_EQ(input.Unwrap().pointerDelta.x, -4.0F);
    EXPECT_FLOAT_EQ(input.Unwrap().pointerDelta.y, 9.0F);
    EXPECT_FLOAT_EQ(input.Unwrap().scrollDelta.x, -0.5F);
    EXPECT_FLOAT_EQ(input.Unwrap().scrollDelta.y, 1.25F);

    auto ended = frame.End();
    EXPECT_TRUE(ended.IsOk()) << ended.GetError().Message();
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
    ASSERT_TRUE(draw.IsOk()) << draw.GetError().Message();

    ImGui::NewFrame();
    auto frameResult = duct::dgui::test::BeginFrame(runtime, draw.Unwrap());
    ASSERT_TRUE(frameResult.IsOk()) << frameResult.GetError().Message();
    auto frame = std::move(frameResult).Unwrap();
    auto windowResult = duct::dgui::DguiWindowScope::Begin(
        frame, duct::dgui::DguiWindowDesc{.stableId = "duct.test.menu.window",
                                          .title = "Menu Window",
                                          .noSavedState = true,
                                          .menuBar = true});
    ASSERT_TRUE(windowResult.IsOk()) << windowResult.GetError().Message();
    auto window = std::move(windowResult).Unwrap();
    ASSERT_TRUE(window.IsActive());

    auto missingMenu = duct::dgui::DguiMenuScope::Begin(frame.Context(), "");
    EXPECT_TRUE(missingMenu.IsErr());

    auto menuBarResult = duct::dgui::DguiMenuBarScope::Begin(frame.Context());
    ASSERT_TRUE(menuBarResult.IsOk()) << menuBarResult.GetError().Message();
    auto menuBar = std::move(menuBarResult).Unwrap();
    if (menuBar.IsVisible()) {
        auto menuResult = duct::dgui::DguiMenuScope::Begin(frame.Context(), "File");
        ASSERT_TRUE(menuResult.IsOk()) << menuResult.GetError().Message();
        auto menu = std::move(menuResult).Unwrap();
        if (menu.IsVisible()) {
            auto missingItem =
                duct::dgui::MenuItem(frame.Context(), duct::dgui::DguiMenuItemDesc{});
            EXPECT_TRUE(missingItem.IsErr());
            auto item = duct::dgui::MenuItem(
                frame.Context(),
                duct::dgui::DguiMenuItemDesc{.label = "Save", .shortcut = "Ctrl+S"});
            ASSERT_TRUE(item.IsOk()) << item.GetError().Message();
            EXPECT_FALSE(item.Unwrap().activated);
            EXPECT_TRUE(menu.End().IsOk());
        }
        EXPECT_TRUE(menuBar.End().IsOk());
    }

    EXPECT_TRUE(window.End().IsOk());
    auto ended = frame.End();
    EXPECT_TRUE(ended.IsOk()) << ended.GetError().Message();
    ImGui::Render();
}

TEST(DguiDrawContracts, CommandMenuPopupUsesCompactPanelTypographyAndRowHeight) {
    ImGuiContextGuard guard;
    duct::dgui::DguiRuntime runtime;
    duct::ui_theme::UiThemeRuntimeStore theme;
    duct::ui_runtime::UiIconRegistry icons;
    duct::ui_runtime::UiTexturePolicy texturePolicy;
    auto draw = MakeDrawContext(theme, icons, texturePolicy);
    ASSERT_TRUE(draw.IsOk()) << draw.GetError().Message();

    ImGui::NewFrame();
    auto frameResult = duct::dgui::test::BeginFrame(runtime, draw.Unwrap());
    ASSERT_TRUE(frameResult.IsOk()) << frameResult.GetError().Message();
    auto frame = std::move(frameResult).Unwrap();
    auto windowResult = duct::dgui::DguiWindowScope::Begin(
        frame, duct::dgui::DguiWindowDesc{.stableId = "duct.test.command_menu.window",
                                          .title = "Command Menu Window",
                                          .noSavedState = true});
    ASSERT_TRUE(windowResult.IsOk()) << windowResult.GetError().Message();
    auto window = std::move(windowResult).Unwrap();

    ASSERT_TRUE(duct::dgui::OpenPopup(frame.Context(), "duct.test.command_menu.popup").IsOk());
    ASSERT_TRUE(duct::dgui::SetNextWindowSize(frame.Context(), {.x = 168.0F, .y = 0.0F}).IsOk());
    auto styleResult = duct::dgui::DguiStyleScope::Begin(
        frame.Context(), {.preset = duct::dgui::DguiStylePreset::CommandMenuPopup});
    ASSERT_TRUE(styleResult.IsOk()) << styleResult.GetError().Message();
    auto style = std::move(styleResult).Unwrap();
    const auto chrome = duct::ui_theme::TryColor(theme, duct::ui_theme::UiColorRole::SurfaceChrome);
    const auto chromeText =
        duct::ui_theme::TryColor(theme, duct::ui_theme::UiColorRole::TextSecondary);
    ASSERT_TRUE(chrome.IsOk()) << chrome.GetError().Message();
    ASSERT_TRUE(chromeText.IsOk()) << chromeText.GetError().Message();
    EXPECT_FLOAT_EQ(ImGui::GetStyle().Colors[ImGuiCol_PopupBg].x, chrome.Unwrap().x);
    EXPECT_FLOAT_EQ(ImGui::GetStyle().Colors[ImGuiCol_PopupBg].y, chrome.Unwrap().y);
    EXPECT_FLOAT_EQ(ImGui::GetStyle().Colors[ImGuiCol_PopupBg].z, chrome.Unwrap().z);
    EXPECT_FLOAT_EQ(ImGui::GetStyle().Colors[ImGuiCol_Text].x, chromeText.Unwrap().x);
    EXPECT_FLOAT_EQ(ImGui::GetStyle().Colors[ImGuiCol_Text].y, chromeText.Unwrap().y);
    EXPECT_FLOAT_EQ(ImGui::GetStyle().Colors[ImGuiCol_Text].z, chromeText.Unwrap().z);
    auto popupResult = duct::dgui::DguiPopupScope::Begin(
        frame.Context(), {.stableId = "duct.test.command_menu.popup", .autoResize = true});
    ASSERT_TRUE(popupResult.IsOk()) << popupResult.GetError().Message();
    auto popup = std::move(popupResult).Unwrap();
    ASSERT_TRUE(popup.IsVisible());

    auto item =
        duct::dgui::MenuItem(frame.Context(), {.label = "Reset Workspace Layout",
                                               .fontRole = duct::ui_theme::UiFontRole::PanelTitle});
    ASSERT_TRUE(item.IsOk()) << item.GetError().Message();
    EXPECT_FLOAT_EQ(ImGui::GetItemRectSize().y, 24.0F);
    auto invalidFont = duct::dgui::MenuItem(
        frame.Context(),
        {.label = "Invalid",
         .fontRole = static_cast<duct::ui_theme::UiFontRole>(duct::ui_theme::kUiFontRoleCount)});
    EXPECT_TRUE(invalidFont.IsErr());

    EXPECT_TRUE(popup.End().IsOk());
    EXPECT_TRUE(style.End().IsOk());
    EXPECT_TRUE(window.End().IsOk());
    auto ended = frame.End();
    EXPECT_TRUE(ended.IsOk()) << ended.GetError().Message();
    ImGui::Render();
}

TEST(DguiDrawContracts, CommandMenuPopupPaddingFollowsDguiMetrics) {
    ImGuiContextGuard guard;
    duct::dgui::DguiRuntime runtime;
    duct::ui_theme::UiThemeRuntimeStore theme;
    duct::ui_runtime::UiIconRegistry icons;
    duct::ui_runtime::UiTexturePolicy texturePolicy;
    auto draw = MakeDrawContext(theme, icons, texturePolicy);
    ASSERT_TRUE(draw.IsOk()) << draw.GetError().Message();

    ImGui::NewFrame();
    auto frameResult = duct::dgui::test::BeginFrame(runtime, draw.Unwrap());
    ASSERT_TRUE(frameResult.IsOk()) << frameResult.GetError().Message();
    auto frame = std::move(frameResult).Unwrap();
    auto windowResult = duct::dgui::DguiWindowScope::Begin(
        frame, duct::dgui::DguiWindowDesc{.stableId = "duct.test.command_menu.metrics.window",
                                          .title = "Command Menu Metrics Window",
                                          .noSavedState = true});
    ASSERT_TRUE(windowResult.IsOk()) << windowResult.GetError().Message();
    auto window = std::move(windowResult).Unwrap();

    const auto& metrics = frame.Context().Style().metrics;
    auto styleResult = duct::dgui::DguiStyleScope::Begin(
        frame.Context(), {.preset = duct::dgui::DguiStylePreset::CommandMenuPopup});
    ASSERT_TRUE(styleResult.IsOk()) << styleResult.GetError().Message();
    auto style = std::move(styleResult).Unwrap();

    EXPECT_FLOAT_EQ(ImGui::GetStyle().WindowPadding.x, metrics.padXs);
    EXPECT_FLOAT_EQ(ImGui::GetStyle().WindowPadding.y, metrics.padXs);
    EXPECT_FLOAT_EQ(ImGui::GetStyle().FramePadding.x, metrics.padSm);
    EXPECT_FLOAT_EQ(ImGui::GetStyle().ItemSpacing.x, metrics.padXs);
    EXPECT_FLOAT_EQ(ImGui::GetStyle().PopupRounding, metrics.radiusXs);
    EXPECT_FLOAT_EQ(ImGui::GetStyle().WindowBorderSize, metrics.border);

    EXPECT_TRUE(style.End().IsOk());
    EXPECT_TRUE(window.End().IsOk());
    auto ended = frame.End();
    EXPECT_TRUE(ended.IsOk()) << ended.GetError().Message();
    ImGui::Render();
}

TEST(DguiDrawContracts, TreeNodeScopeRequiresStableIdentityAndUsesRaii) {
    ImGuiContextGuard guard;
    duct::dgui::DguiRuntime runtime;
    duct::ui_theme::UiThemeRuntimeStore theme;
    duct::ui_runtime::UiIconRegistry icons;
    duct::ui_runtime::UiTexturePolicy texturePolicy;
    auto draw = MakeDrawContext(theme, icons, texturePolicy);
    ASSERT_TRUE(draw.IsOk()) << draw.GetError().Message();

    BeginTestWindow();
    auto frameResult = duct::dgui::test::BeginFrame(runtime, draw.Unwrap());
    ASSERT_TRUE(frameResult.IsOk()) << frameResult.GetError().Message();
    auto frame = std::move(frameResult).Unwrap();

    auto missingId = duct::dgui::DguiTreeNodeScope::Begin(
        frame.Context(), duct::dgui::DguiTreeNodeDesc{.label = "Entity"});
    auto missingLabel = duct::dgui::DguiTreeNodeScope::Begin(
        frame.Context(), duct::dgui::DguiTreeNodeDesc{
                             .id = duct::dgui::DguiId{.value = "scene.entity.test"},
                         });
    auto valid = duct::dgui::DguiTreeNodeScope::Begin(
        frame.Context(), duct::dgui::DguiTreeNodeDesc{
                             .id = duct::dgui::DguiId{.value = "scene.entity.test"},
                             .label = "Entity",
                             .defaultOpen = true,
                         });

    EXPECT_TRUE(missingId.IsErr());
    EXPECT_TRUE(missingLabel.IsErr());
    ASSERT_TRUE(valid.IsOk()) << valid.GetError().Message();
    auto scope = std::move(valid).Unwrap();
    EXPECT_TRUE(scope.IsOpen());
    EXPECT_FALSE(scope.WasClicked());
    EXPECT_TRUE(scope.End().IsOk());

    auto ended = frame.End();
    EXPECT_TRUE(ended.IsOk()) << ended.GetError().Message();
    EndTestWindow();
}

TEST(DguiDrawContracts, PropertyEditControlsRequireStableIdentity) {
    ImGuiContextGuard guard;
    duct::dgui::DguiRuntime runtime;
    duct::ui_theme::UiThemeRuntimeStore theme;
    duct::ui_runtime::UiIconRegistry icons;
    duct::ui_runtime::UiTexturePolicy texturePolicy;
    auto draw = MakeDrawContext(theme, icons, texturePolicy);
    ASSERT_TRUE(draw.IsOk()) << draw.GetError().Message();

    BeginTestWindow();
    auto frameResult = duct::dgui::test::BeginFrame(runtime, draw.Unwrap());
    ASSERT_TRUE(frameResult.IsOk()) << frameResult.GetError().Message();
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

    auto valid = duct::dgui::FloatEdit(frame.Context(),
                                       duct::dgui::DguiFloatEditDesc{
                                           .id = duct::dgui::DguiId{.value = "inspector.speed"},
                                           .label = "Speed",
                                           .value = 1.0F,
                                       });
    ASSERT_TRUE(valid.IsOk()) << valid.GetError().Message();
    EXPECT_FALSE(valid.Unwrap().interaction.edited);

    auto ended = frame.End();
    EXPECT_TRUE(ended.IsOk()) << ended.GetError().Message();
    EndTestWindow();
}
