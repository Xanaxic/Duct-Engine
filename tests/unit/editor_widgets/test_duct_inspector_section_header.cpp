#include "tests/unit/dgui/dgui_test_frame.h"

#include "engine/ui/editor_widgets/duct_inspector_section_header.h"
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

struct InspectorHeaderFixture {
    duct::ui_theme::UiThemeRuntimeStore theme;
    duct::ui_runtime::UiIconRegistry icons;
    duct::ui_runtime::UiTexturePolicy texturePolicy;
    duct::ui_runtime::UiDrawContext ui;
    duct::ui_theme::UiFontBinding font;

    InspectorHeaderFixture() {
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
        const auto* current = theme.Current();
        EXPECT_NE(current, nullptr);
        font = current->fonts[static_cast<std::size_t>(duct::ui_theme::UiFontRole::PanelTitle)];
    }
};

[[nodiscard]] auto MakeDesc(const InspectorHeaderFixture& fixture)
    -> duct::editor_widgets::DuctInspectorSectionHeaderDesc {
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
        .uiScale = duct::test::MakeUiLayoutScale(),
    };
}

[[nodiscard]] auto DrawHeader(duct::dgui::DguiRuntime& runtime, InspectorHeaderFixture& fixture,
                              const duct::editor_widgets::DuctInspectorSectionHeaderDesc& desc)
    -> duct::Result<duct::editor_widgets::DuctInspectorSectionHeaderResult> {
    duct::dgui::test::ImGuiWindowScope window{"inspector header", 340.0F, 200.0F};
    auto frameResult = duct::dgui::test::BeginFrame(runtime, fixture.ui);
    if (frameResult.IsErr()) {
        return duct::Result<duct::editor_widgets::DuctInspectorSectionHeaderResult>::Err(
            std::move(frameResult).TakeError());
    }
    auto frame = std::move(frameResult).Unwrap();
    auto canvasResult = duct::dgui::DguiCanvas::Create(frame);
    if (canvasResult.IsErr()) {
        return duct::Result<duct::editor_widgets::DuctInspectorSectionHeaderResult>::Err(
            std::move(canvasResult).TakeError());
    }
    auto canvas = std::move(canvasResult).Unwrap();
    auto result = duct::editor_widgets::DrawDuctInspectorSectionHeader(canvas, desc);
    auto ended = frame.End();
    if (result.IsErr()) {
        return result;
    }
    if (ended.IsErr()) {
        return duct::Result<duct::editor_widgets::DuctInspectorSectionHeaderResult>::Err(
            std::move(ended).TakeError());
    }
    return result;
}

} // namespace

TEST(DuctInspectorSectionHeader, AcceptsFiniteZeroWidthGeometryWithoutDrawing) {
    InspectorHeaderFixture fixture;
    auto desc = MakeDesc(fixture);
    desc.rect.max.x = desc.rect.min.x;
    duct::dgui::DguiCanvas inactiveCanvas;

    const auto result = duct::editor_widgets::DrawDuctInspectorSectionHeader(inactiveCanvas, desc);

    ASSERT_TRUE(result.IsOk()) << result.GetError().Message();
    EXPECT_FALSE(result.Unwrap().hovered);
    EXPECT_FALSE(result.Unwrap().active);
    EXPECT_FALSE(result.Unwrap().toggleRequested);
}

TEST(DuctInspectorSectionHeader, RejectsReversedGeometryBeforeDrawing) {
    InspectorHeaderFixture fixture;
    auto desc = MakeDesc(fixture);
    desc.rect.max.x = desc.rect.min.x - 1.0F;
    duct::dgui::DguiCanvas inactiveCanvas;

    const auto result = duct::editor_widgets::DrawDuctInspectorSectionHeader(inactiveCanvas, desc);

    EXPECT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError().Code(), duct::ErrorCode::InvalidData);
}

TEST(DuctInspectorSectionHeader, ReturnsToggleIntentWithoutOwningExpandedState) {
    duct::dgui::test::ImGuiContextGuard guard(340.0F, 200.0F);
    InspectorHeaderFixture fixture;
    duct::dgui::DguiRuntime runtime;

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
    duct::dgui::DguiRuntime runtime;
    auto desc = MakeDesc(fixture);
    desc.interactionClip.min.y = desc.rect.max.y;

    const auto result = DrawHeader(runtime, fixture, desc);

    ASSERT_TRUE(result.IsOk()) << result.GetError().Message();
    EXPECT_FALSE(result.Unwrap().hovered);
    EXPECT_FALSE(result.Unwrap().active);
    EXPECT_FALSE(result.Unwrap().toggleRequested);
}
