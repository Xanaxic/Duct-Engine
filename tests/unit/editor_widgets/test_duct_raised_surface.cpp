#include "engine/ui/editor_widgets/duct_raised_surface.h"

#include "engine/core/error/error_code.h"
#include "engine/ui/dgui/dgui_frame.h"
#include "engine/ui/ui_runtime/generated/editor_icon_manifest.generated.h"
#include "engine/ui/ui_runtime/ui_icon_registry.h"
#include "engine/ui/ui_runtime/ui_texture_policy.h"
#include "engine/ui/ui_theme/ui_theme.h"

#include "tests/unit/dgui/dgui_test_frame.h"

#include <gtest/gtest.h>

#include <array>
#include <cstddef>

namespace {

constexpr auto MakeGeneratedTestAtlases() {
    std::array<duct::ui_runtime::UiIconAtlasDesc,
               duct::ui_runtime::kGeneratedEditorIconAtlasLayouts.size()>
        atlases{};
    for (std::size_t index = 0; index < atlases.size(); ++index) {
        const auto& layout = duct::ui_runtime::kGeneratedEditorIconAtlasLayouts[index];
        atlases[index] = duct::ui_runtime::UiIconAtlasDesc{
            .texture = duct::ui_runtime::UiTextureHandle::Unpack(0x0000000200000001ULL + index),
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
        return duct::Result<duct::ui_theme::UiFontBinding>::Ok({
            .handle = {.slot = 1, .generation = 1},
            .sizePx = spec.sizePx,
        });
    }
};

struct InsetFixture {
    duct::ui_theme::UiThemeRuntimeStore theme;
    duct::ui_runtime::UiIconRegistry icons;
    duct::ui_runtime::UiTexturePolicy texturePolicy;
    duct::ui_runtime::UiDrawContext ui;

    InsetFixture() {
        TestFontResolver resolver;
        auto source = duct::ui_theme::MakeThemeSource(duct::ui_theme::UiThemeId::EditorGraphite);
        EXPECT_TRUE(source.IsOk()) << source.GetError().Message();
        auto tokens = duct::ui_theme::ResolveThemeTokens(source.Unwrap(), resolver, 1.0F, 1.0F);
        EXPECT_TRUE(tokens.IsOk()) << tokens.GetError().Message();
        EXPECT_TRUE(theme.Apply(tokens.Unwrap()).IsOk());
        EXPECT_TRUE(icons
                        .ApplyAtlases(kGeneratedTestAtlases,
                                      duct::ui_runtime::GeneratedEditorIconManifest())
                        .IsOk());
        const duct::ui_runtime::UiTextureRoleAvailabilityDesc availability{
            .role = duct::ui_runtime::UiTextureRole::IconAtlas,
            .availableSlots = 1,
        };
        duct::ui_runtime::UiTexturePolicyDesc policy{};
        policy.availability = &availability;
        policy.availabilityCount = 1;
        EXPECT_TRUE(texturePolicy.Initialize(policy).IsOk());
        ui = {.theme = &theme, .icons = &icons, .texturePolicy = &texturePolicy};
    }
};

} // namespace

TEST(DuctInsetSurface, RejectsInvalidGeometryBeforeDrawing) {
    duct::dgui::DguiCanvas inactiveCanvas;
    const duct::editor_widgets::DuctInsetSurfaceDesc desc{
        .rect = {.min = {.x = 12.0F, .y = 18.0F}, .max = {.x = 12.0F, .y = 42.0F}},
        .rounding = 2.0F,
        .scale = 1.0F,
    };
    const duct::dgui::DguiFrame inactiveFrame;

    const auto result =
        duct::editor_widgets::DrawDuctInsetSurface(inactiveFrame.Context(), inactiveCanvas, desc);

    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError().Code(), duct::ErrorCode::InvalidData);
}

TEST(DuctInsetSurface, RejectsNonPositiveScaleBeforeDrawing) {
    duct::dgui::DguiCanvas inactiveCanvas;
    const duct::editor_widgets::DuctInsetSurfaceDesc desc{
        .rect = {.min = {.x = 12.0F, .y = 18.0F}, .max = {.x = 80.0F, .y = 42.0F}},
        .rounding = 2.0F,
        .scale = 0.0F,
    };
    const duct::dgui::DguiFrame inactiveFrame;

    const auto result =
        duct::editor_widgets::DrawDuctInsetSurface(inactiveFrame.Context(), inactiveCanvas, desc);

    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError().Code(), duct::ErrorCode::InvalidData);
}

TEST(DuctInsetSurface, DrawsWithActiveThemeAtSupportedScales) {
    duct::dgui::test::ImGuiContextGuard guard(200.0F, 140.0F);
    duct::dgui::test::ImGuiWindowScope window{"inset surface", 200.0F, 140.0F};
    InsetFixture fixture;
    duct::dgui::DguiRuntime runtime;
    auto frameResult = duct::dgui::test::BeginFrame(runtime, fixture.ui);
    ASSERT_TRUE(frameResult.IsOk()) << frameResult.GetError().Message();
    auto frame = std::move(frameResult).Unwrap();
    auto canvasResult = duct::dgui::DguiCanvas::Create(frame);
    ASSERT_TRUE(canvasResult.IsOk()) << canvasResult.GetError().Message();
    auto canvas = std::move(canvasResult).Unwrap();
    const duct::editor_widgets::DuctInsetSurfaceDesc scaleOneDesc{
        .rect = {.min = {.x = 20.0F, .y = 30.0F}, .max = {.x = 120.0F, .y = 70.0F}},
        .rounding = 0.0F,
        .scale = 1.0F,
    };

    const auto scaleOneDrawn =
        duct::editor_widgets::DrawDuctInsetSurface(frame.Context(), canvas, scaleOneDesc);
    ASSERT_TRUE(scaleOneDrawn.IsOk()) << scaleOneDrawn.GetError().Message();
    auto scaleTwoDesc = scaleOneDesc;
    scaleTwoDesc.scale = 2.0F;
    const auto scaleTwoDrawn =
        duct::editor_widgets::DrawDuctInsetSurface(frame.Context(), canvas, scaleTwoDesc);
    ASSERT_TRUE(scaleTwoDrawn.IsOk()) << scaleTwoDrawn.GetError().Message();
    EXPECT_TRUE(frame.End().IsOk());
}
