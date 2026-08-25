#include "tests/unit/dgui/dgui_test_frame.h"

#include "engine/core/error/result_macros.h"
#include "engine/ui/dgui/dgui_controls.h"
#include "engine/ui/editor_widgets/duct_button.h"
#include "engine/ui/editor_widgets/duct_dialog_button_row.h"
#include "engine/ui/ui_runtime/generated/editor_icon_manifest.generated.h"
#include "engine/ui/ui_runtime/ui_icon_registry.h"
#include "engine/ui/ui_runtime/ui_texture_policy.h"
#include "engine/ui/ui_theme/ui_theme.h"
#include "tests/support/ui_layout_scale_test_support.h"

#include <gtest/gtest.h>

#include <array>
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

struct DialogFixture {
    duct::ui_theme::UiThemeRuntimeStore theme;
    duct::ui_runtime::UiIconRegistry icons;
    duct::ui_runtime::UiTexturePolicy texturePolicy;
    duct::ui_runtime::UiDrawContext ui;

    DialogFixture() {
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

[[nodiscard]] auto MakeButtons() -> std::array<duct::editor_widgets::DuctDialogButtonDesc, 3> {
    using namespace duct::editor_widgets;
    return {{
        {.action = {.actionId = {.value = 3},
                    .label = "Delete",
                    .semantics = {.role = DuctActionRole::Secondary,
                                  .effect = DuctActionEffect::DestructiveCommit},
                    .width = 80.0F,
                    .height = 32.0F}},
        {.action = {.actionId = {.value = 2}, .label = "Cancel", .width = 80.0F, .height = 32.0F}},
        {.action = {.actionId = {.value = 1},
                    .label = "Save",
                    .semantics = {.role = DuctActionRole::Primary},
                    .width = 80.0F,
                    .height = 32.0F},
         .defaultFocused = true},
    }};
}

[[nodiscard]] auto DrawRow(duct::dgui::DguiRuntime& runtime, DialogFixture& fixture,
                           std::span<const duct::editor_widgets::DuctDialogButtonDesc> buttons)
    -> duct::Result<duct::editor_widgets::DuctDialogButtonRowResult> {
    duct::dgui::test::ImGuiWindowScope window{"dialog button row", 420.0F, 140.0F};
    auto frameResult = duct::dgui::test::BeginFrame(runtime, fixture.ui);
    if (frameResult.IsErr()) {
        return duct::Result<duct::editor_widgets::DuctDialogButtonRowResult>::Err(
            std::move(frameResult).TakeError());
    }
    auto frame = std::move(frameResult).Unwrap();
    DUCT_TRY(duct::dgui::SetCursorScreenPosition(frame.Context(), {.x = 20.0F, .y = 40.0F}));
    auto result = duct::editor_widgets::DuctDialogButtonRow(
        frame.Context(), {.id = {.value = "test.dialog.actions"}, .buttons = buttons});
    auto ended = frame.End();
    if (result.IsErr()) {
        return result;
    }
    if (ended.IsErr()) {
        return duct::Result<duct::editor_widgets::DuctDialogButtonRowResult>::Err(
            std::move(ended).TakeError());
    }
    return result;
}

} // namespace

TEST(DuctActionSemantics, ValidatesRoleAndEffectIndependently) {
    using namespace duct::editor_widgets;
    EXPECT_TRUE(IsValid(DuctActionSemantics{.role = DuctActionRole::Primary}));
    EXPECT_TRUE(IsValid(DuctActionSemantics{.role = DuctActionRole::Utility}));
    EXPECT_TRUE(IsValid(DuctActionSemantics{
        .effect = DuctActionEffect::DestructiveEntry,
    }));
    EXPECT_TRUE(IsValid(DuctActionSemantics{
        .effect = DuctActionEffect::DestructiveCommit,
    }));
    EXPECT_FALSE(IsValid(DuctActionSemantics{
        .role = static_cast<DuctActionRole>(255),
    }));
    EXPECT_FALSE(IsValid(DuctActionSemantics{
        .effect = static_cast<DuctActionEffect>(255),
    }));
}

TEST(DuctButtonSemantics, AllCatalogRoleAndEffectMappingsDraw) {
    duct::dgui::test::ImGuiContextGuard guard(420.0F, 180.0F);
    duct::dgui::test::ImGuiWindowScope window{"button variants", 420.0F, 180.0F};
    DialogFixture fixture;
    duct::dgui::DguiRuntime runtime;
    auto frameResult = duct::dgui::test::BeginFrame(runtime, fixture.ui);
    ASSERT_TRUE(frameResult.IsOk()) << frameResult.GetError().Message();
    auto frame = std::move(frameResult).Unwrap();

    auto canvasResult = duct::dgui::DguiCanvas::Create(frame);
    ASSERT_TRUE(canvasResult.IsOk()) << canvasResult.GetError().Message();
    auto canvas = std::move(canvasResult).Unwrap();
    constexpr duct::dgui::DguiRect kRect{.min = {.x = 20.0F, .y = 40.0F},
                                         .max = {.x = 160.0F, .y = 72.0F}};
    const std::array semantics{
        duct::editor_widgets::DuctButtonDesc{
            .id = {.value = "primary"},
            .rect = kRect,
            .kind = duct::editor_widgets::DuctButtonKind::Dialog,
            .semantics = {.role = duct::editor_widgets::DuctActionRole::Primary},
            .label = "Primary",
            .scale = duct::test::MakeUiLayoutScale()},
        duct::editor_widgets::DuctButtonDesc{.id = {.value = "secondary"},
                                             .rect = kRect,
                                             .kind = duct::editor_widgets::DuctButtonKind::Dialog,
                                             .label = "Secondary",
                                             .scale = duct::test::MakeUiLayoutScale()},
        duct::editor_widgets::DuctButtonDesc{
            .id = {.value = "destructive-entry"},
            .rect = kRect,
            .kind = duct::editor_widgets::DuctButtonKind::Dialog,
            .semantics = {.effect = duct::editor_widgets::DuctActionEffect::DestructiveEntry},
            .label = "Destructive Entry",
            .scale = duct::test::MakeUiLayoutScale()},
        duct::editor_widgets::DuctButtonDesc{
            .id = {.value = "destructive-commit"},
            .rect = kRect,
            .kind = duct::editor_widgets::DuctButtonKind::Dialog,
            .semantics = {.effect = duct::editor_widgets::DuctActionEffect::DestructiveCommit},
            .label = "Destructive Commit",
            .scale = duct::test::MakeUiLayoutScale()},
        duct::editor_widgets::DuctButtonDesc{
            .id = {.value = "utility"},
            .rect = kRect,
            .kind = duct::editor_widgets::DuctButtonKind::ConsoleToolbar,
            .semantics = {.role = duct::editor_widgets::DuctActionRole::Utility},
            .label = "Utility",
            .fontRole = duct::ui_theme::UiFontRole::Body,
            .scale = duct::test::MakeUiLayoutScale()},
    };
    for (const auto& desc : semantics) {
        const auto result = duct::editor_widgets::DuctButton(frame.Context(), canvas, desc);
        EXPECT_TRUE(result.IsOk()) << result.GetError().Message();
    }
    EXPECT_TRUE(frame.End().IsOk());
}

TEST(DuctDialogButtonRow, PreservesCallerOrderAndDefaultFocusMarker) {
    duct::dgui::test::ImGuiContextGuard guard(420.0F, 140.0F);
    DialogFixture fixture;
    duct::dgui::DguiRuntime runtime;
    const auto buttons = MakeButtons();

    auto initial = DrawRow(runtime, fixture, buttons);
    ASSERT_TRUE(initial.IsOk()) << initial.GetError().Message();
    EXPECT_EQ(initial.Unwrap().defaultFocusedActionId.value, 1U);

    duct::dgui::test::QueueMousePosition(60.0F, 56.0F);
    duct::dgui::test::QueuePrimaryMouseButton(true);
    ASSERT_TRUE(DrawRow(runtime, fixture, buttons).IsOk());
    duct::dgui::test::QueueMousePosition(60.0F, 56.0F);
    duct::dgui::test::QueuePrimaryMouseButton(false);
    auto clicked = DrawRow(runtime, fixture, buttons);

    ASSERT_TRUE(clicked.IsOk()) << clicked.GetError().Message();
    EXPECT_EQ(clicked.Unwrap().clickedActionId.value, 3U);
    EXPECT_EQ(clicked.Unwrap().defaultFocusedActionId.value, 1U);
}

TEST(DuctDialogButtonRow, RejectsUtilityDuplicateIdsAndDisabledDefaultFocus) {
    duct::dgui::test::ImGuiContextGuard guard(420.0F, 140.0F);
    duct::dgui::test::ImGuiWindowScope window{"invalid dialog row", 420.0F, 140.0F};
    DialogFixture fixture;
    duct::dgui::DguiRuntime runtime;
    auto frameResult = duct::dgui::test::BeginFrame(runtime, fixture.ui);
    ASSERT_TRUE(frameResult.IsOk()) << frameResult.GetError().Message();
    auto frame = std::move(frameResult).Unwrap();

    const std::array utility{
        duct::editor_widgets::DuctDialogButtonDesc{
            .action = {.actionId = {.value = 1},
                       .label = "Close",
                       .semantics = {.role = duct::editor_widgets::DuctActionRole::Utility}}},
    };
    const auto utilityResult = duct::editor_widgets::DuctDialogButtonRow(
        frame.Context(), {.id = {.value = "utility"}, .buttons = utility});
    ASSERT_TRUE(utilityResult.IsErr());
    EXPECT_EQ(utilityResult.GetError().Code(), duct::ErrorCode::InvalidData);

    auto duplicate = MakeButtons();
    duplicate[1].action.actionId = duplicate[0].action.actionId;
    const auto duplicateResult = duct::editor_widgets::DuctDialogButtonRow(
        frame.Context(), {.id = {.value = "duplicate"}, .buttons = duplicate});
    ASSERT_TRUE(duplicateResult.IsErr());
    EXPECT_EQ(duplicateResult.GetError().Code(), duct::ErrorCode::InvalidData);

    auto disabledDefault = MakeButtons();
    disabledDefault[2].action.disabled = true;
    const auto disabledResult = duct::editor_widgets::DuctDialogButtonRow(
        frame.Context(), {.id = {.value = "disabled"}, .buttons = disabledDefault});
    ASSERT_TRUE(disabledResult.IsErr());
    EXPECT_EQ(disabledResult.GetError().Code(), duct::ErrorCode::InvalidData);

    EXPECT_TRUE(frame.Abort().IsOk());
}
