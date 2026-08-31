#include "engine/ui/editor_widgets/duct_row.h"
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

struct RowFixture {
    duct::ui_theme::UiThemeRuntimeStore theme;
    duct::ui_runtime::UiIconRegistry icons;
    duct::ui_runtime::UiTexturePolicy texturePolicy;
    duct::ui_runtime::UiDrawContext ui;

    RowFixture() {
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

[[nodiscard]] auto DrawRow(duct::dgui::DguiRuntime& runtime, RowFixture& fixture,
                           const duct::editor_widgets::DuctRowDesc& desc)
    -> duct::Result<duct::editor_widgets::DuctRowResult> {
    duct::dgui::test::ImGuiWindowScope window{"ordinary row", 320.0F, 180.0F};
    auto frameResult = duct::dgui::test::BeginFrame(runtime, fixture.ui);
    if (frameResult.IsErr()) {
        return duct::Result<duct::editor_widgets::DuctRowResult>::Err(
            std::move(frameResult).TakeError());
    }
    auto frame = std::move(frameResult).Unwrap();
    auto canvasResult = duct::dgui::DguiCanvas::Create(frame);
    if (canvasResult.IsErr()) {
        return duct::Result<duct::editor_widgets::DuctRowResult>::Err(
            std::move(canvasResult).TakeError());
    }
    auto canvas = std::move(canvasResult).Unwrap();
    auto result = duct::editor_widgets::DuctRow(frame.Context(), canvas, desc);
    auto ended = frame.End();
    if (result.IsErr()) {
        return result;
    }
    if (ended.IsErr()) {
        return duct::Result<duct::editor_widgets::DuctRowResult>::Err(std::move(ended).TakeError());
    }
    return result;
}

TEST(DuctRow, RejectsInvalidStaticContractsBeforeDrawing) {
    duct::dgui::DguiCanvas inactiveCanvas;
    const duct::dgui::DguiFrame inactiveFrame;
    const auto& inactiveContext = inactiveFrame.Context();

    duct::editor_widgets::DuctRowDesc missingId{
        .rect = {.min = {.x = 20.0F, .y = 40.0F}, .max = {.x = 240.0F, .y = 63.0F}},
        .kind = duct::editor_widgets::DuctRowKind::Tree,
        .scale = duct::test::MakeUiLayoutScale(),
    };
    auto missingIdResult =
        duct::editor_widgets::DuctRow(inactiveContext, inactiveCanvas, missingId);
    ASSERT_TRUE(missingIdResult.IsErr());
    EXPECT_EQ(missingIdResult.GetError().Code(), duct::ErrorCode::InvalidData);

    auto emptyRect = missingId;
    emptyRect.id = {.value = "test.tree.row"};
    emptyRect.rect.max = emptyRect.rect.min;
    auto emptyRectResult =
        duct::editor_widgets::DuctRow(inactiveContext, inactiveCanvas, emptyRect);
    ASSERT_TRUE(emptyRectResult.IsErr());
    EXPECT_EQ(emptyRectResult.GetError().Code(), duct::ErrorCode::InvalidData);
}

TEST(DuctRow, AcceptsLogSemanticKindBeforeDrawing) {
    duct::dgui::DguiCanvas inactiveCanvas;
    const duct::dgui::DguiFrame inactiveFrame;
    const auto& inactiveContext = inactiveFrame.Context();

    const duct::editor_widgets::DuctRowDesc logRow{
        .id = {.value = "test.log.row"},
        .rect = {.min = {.x = 20.0F, .y = 40.0F}, .max = {.x = 240.0F, .y = 67.0F}},
        .primaryActionRect = {.min = {.x = 20.0F, .y = 40.0F}, .max = {.x = 240.0F, .y = 67.0F}},
        .kind = duct::editor_widgets::DuctRowKind::Log,
        .scale = duct::test::MakeUiLayoutScale(),
    };

    const auto result = duct::editor_widgets::DuctRow(inactiveContext, inactiveCanvas, logRow);
    ASSERT_TRUE(result.IsErr());
    EXPECT_NE(result.GetError().Message().find("active DGUI context"), std::string::npos);
}

TEST(DuctRow, AcceptsProjectManagerProjectKindBeforeDrawing) {
    duct::dgui::DguiCanvas inactiveCanvas;
    const duct::dgui::DguiFrame inactiveFrame;
    const auto& inactiveContext = inactiveFrame.Context();

    const duct::editor_widgets::DuctRowDesc projectRow{
        .id = {.value = "test.project-manager.project-row"},
        .rect = {.min = {.x = 20.0F, .y = 40.0F}, .max = {.x = 280.0F, .y = 160.0F}},
        .primaryActionRect = {.min = {.x = 20.0F, .y = 40.0F}, .max = {.x = 280.0F, .y = 160.0F}},
        .kind = duct::editor_widgets::DuctRowKind::ProjectManagerProject,
        .scale = duct::test::MakeUiLayoutScale(),
    };

    const auto result = duct::editor_widgets::DuctRow(inactiveContext, inactiveCanvas, projectRow);
    ASSERT_TRUE(result.IsErr());
    EXPECT_NE(result.GetError().Message().find("active DGUI context"), std::string::npos);
}

TEST(DuctRow, PropertyHitReportsPressedWithoutOwningPropertyState) {
    duct::dgui::test::ImGuiContextGuard guard(320.0F, 180.0F);
    RowFixture fixture;
    duct::dgui::DguiRuntime runtime;
    const duct::editor_widgets::DuctRowDesc propertyRow{
        .id = {.value = "test.property.row"},
        .rect = {.min = {.x = 20.0F, .y = 40.0F}, .max = {.x = 240.0F, .y = 67.0F}},
        .primaryActionRect = {.min = {.x = 120.0F, .y = 40.0F}, .max = {.x = 240.0F, .y = 67.0F}},
        .kind = duct::editor_widgets::DuctRowKind::Property,
        .scale = duct::test::MakeUiLayoutScale(),
    };

    auto initial = DrawRow(runtime, fixture, propertyRow);
    ASSERT_TRUE(initial.IsOk()) << initial.GetError().Message();
    duct::dgui::test::QueueMousePosition(160.0F, 52.0F);
    duct::dgui::test::QueuePrimaryMouseButton(true);
    auto held = DrawRow(runtime, fixture, propertyRow);
    ASSERT_TRUE(held.IsOk()) << held.GetError().Message();
    duct::dgui::test::QueueMousePosition(160.0F, 52.0F);
    duct::dgui::test::QueuePrimaryMouseButton(false);
    auto pressed = DrawRow(runtime, fixture, propertyRow);

    ASSERT_TRUE(pressed.IsOk()) << pressed.GetError().Message();
    EXPECT_TRUE(pressed.Unwrap().interaction.pressed);
}

} // namespace
