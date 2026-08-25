#include "engine/ui/editor_widgets/duct_card.h"
#include "tests/support/ui_layout_scale_test_support.h"

#include "tests/unit/dgui/dgui_test_frame.h"

#include "engine/ui/ui_runtime/generated/editor_icon_manifest.generated.h"
#include "engine/ui/ui_runtime/ui_icon_registry.h"
#include "engine/ui/ui_runtime/ui_texture_policy.h"
#include "engine/ui/ui_theme/ui_theme.h"

#include <gtest/gtest.h>

#include <array>
#include <cstddef>
#include <utility>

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

struct CardFixture {
    duct::ui_theme::UiThemeRuntimeStore theme;
    duct::ui_runtime::UiIconRegistry icons;
    duct::ui_runtime::UiTexturePolicy texturePolicy;
    duct::ui_runtime::UiDrawContext ui;

    CardFixture() {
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

[[nodiscard]] auto DrawCard(duct::dgui::DguiRuntime& runtime, CardFixture& fixture,
                            const duct::editor_widgets::DuctCardDesc& desc)
    -> duct::Result<duct::editor_widgets::DuctCardResult> {
    duct::dgui::test::ImGuiWindowScope window{"catalog card", 360.0F, 240.0F};
    auto frameResult = duct::dgui::test::BeginFrame(runtime, fixture.ui);
    if (frameResult.IsErr()) {
        return duct::Result<duct::editor_widgets::DuctCardResult>::Err(
            std::move(frameResult).TakeError());
    }
    auto frame = std::move(frameResult).Unwrap();
    auto canvasResult = duct::dgui::DguiCanvas::Create(frame);
    if (canvasResult.IsErr()) {
        return duct::Result<duct::editor_widgets::DuctCardResult>::Err(
            std::move(canvasResult).TakeError());
    }
    auto canvas = std::move(canvasResult).Unwrap();
    auto result = duct::editor_widgets::DuctCard(frame.Context(), canvas, desc);
    auto ended = frame.End();
    if (result.IsErr()) {
        return result;
    }
    if (ended.IsErr()) {
        return duct::Result<duct::editor_widgets::DuctCardResult>::Err(
            std::move(ended).TakeError());
    }
    return result;
}

} // namespace

TEST(DuctCard, RejectsInvalidStaticContractsBeforeDrawing) {
    duct::dgui::DguiCanvas inactiveCanvas;
    const duct::dgui::DguiFrame inactiveFrame;
    const auto& inactiveContext = inactiveFrame.Context();

    duct::editor_widgets::DuctCardDesc missingId{
        .rect = {.min = {.x = 20.0F, .y = 40.0F}, .max = {.x = 300.0F, .y = 210.0F}},
        .scale = duct::test::MakeUiLayoutScale(),
    };
    const auto missingIdResult =
        duct::editor_widgets::DuctCard(inactiveContext, inactiveCanvas, missingId);
    ASSERT_TRUE(missingIdResult.IsErr());
    EXPECT_EQ(missingIdResult.GetError().Code(), duct::ErrorCode::InvalidData);

    auto emptyRect = missingId;
    emptyRect.id = {.value = "test.template.card"};
    emptyRect.rect.max = emptyRect.rect.min;
    const auto emptyRectResult =
        duct::editor_widgets::DuctCard(inactiveContext, inactiveCanvas, emptyRect);
    ASSERT_TRUE(emptyRectResult.IsErr());
    EXPECT_EQ(emptyRectResult.GetError().Code(), duct::ErrorCode::InvalidData);
}

TEST(DuctCard, ReportsTemplateCardPressWithoutOwningSelectionState) {
    duct::dgui::test::ImGuiContextGuard guard(360.0F, 240.0F);
    CardFixture fixture;
    duct::dgui::DguiRuntime runtime;
    const duct::editor_widgets::DuctCardDesc card{
        .id = {.value = "test.template.card"},
        .rect = {.min = {.x = 20.0F, .y = 30.0F}, .max = {.x = 320.0F, .y = 210.0F}},
        .kind = duct::editor_widgets::DuctCardKind::ProjectManagerTemplate,
        .scale = duct::test::MakeUiLayoutScale(),
    };

    auto initial = DrawCard(runtime, fixture, card);
    ASSERT_TRUE(initial.IsOk()) << initial.GetError().Message();
    duct::dgui::test::QueueMousePosition(160.0F, 120.0F);
    duct::dgui::test::QueuePrimaryMouseButton(true);
    auto held = DrawCard(runtime, fixture, card);
    ASSERT_TRUE(held.IsOk()) << held.GetError().Message();
    duct::dgui::test::QueueMousePosition(160.0F, 120.0F);
    duct::dgui::test::QueuePrimaryMouseButton(false);
    auto pressed = DrawCard(runtime, fixture, card);

    ASSERT_TRUE(pressed.IsOk()) << pressed.GetError().Message();
    EXPECT_TRUE(pressed.Unwrap().interaction.pressed);
}
