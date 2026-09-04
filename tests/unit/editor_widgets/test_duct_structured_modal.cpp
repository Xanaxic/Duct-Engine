#include "tests/unit/dgui/dgui_test_frame.h"

#include "engine/core/error/error_code.h"
#include "engine/ui/editor_widgets/duct_structured_modal.h"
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

struct StructuredModalFixture {
    duct::ui_theme::UiThemeRuntimeStore theme;
    duct::ui_runtime::UiIconRegistry icons;
    duct::ui_runtime::UiTexturePolicy texturePolicy;
    duct::ui_runtime::UiDrawContext ui;

    StructuredModalFixture() {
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

[[nodiscard]] auto MakeDesc() -> duct::editor_widgets::DuctStructuredModalDesc {
    return {
        .id = {.value = "test.structured_modal"},
        .title = "Settings",
        .titleFontRole = duct::ui_theme::UiFontRole::PanelTitleStrong,
        .modalRect = {.min = {.x = 20.0F, .y = 20.0F}, .max = {.x = 400.0F, .y = 280.0F}},
        .headerRect = {.min = {.x = 20.0F, .y = 20.0F}, .max = {.x = 400.0F, .y = 78.0F}},
        .bodyRect = {.min = {.x = 20.0F, .y = 78.0F}, .max = {.x = 400.0F, .y = 220.0F}},
        .footerRect = {.min = {.x = 20.0F, .y = 220.0F}, .max = {.x = 400.0F, .y = 280.0F}},
        .sidebarRect = duct::dgui::DguiRect{.min = {.x = 20.0F, .y = 78.0F},
                                            .max = {.x = 132.0F, .y = 220.0F}},
        .sidebarInsetRect = duct::dgui::DguiRect{.min = {.x = 28.0F, .y = 86.0F},
                                                 .max = {.x = 124.0F, .y = 212.0F}},
    };
}

[[nodiscard]] auto DrawModal(duct::dgui::DguiRuntime& runtime, StructuredModalFixture& fixture,
                             const duct::editor_widgets::DuctStructuredModalDesc& desc)
    -> duct::Result<duct::editor_widgets::DuctStructuredModalResult> {
    duct::dgui::test::ImGuiWindowScope window{"structured modal", 440.0F, 320.0F};
    auto frameResult = duct::dgui::test::BeginFrame(runtime, fixture.ui);
    if (frameResult.IsErr()) {
        return duct::Result<duct::editor_widgets::DuctStructuredModalResult>::Err(
            std::move(frameResult).TakeError());
    }
    auto frame = std::move(frameResult).Unwrap();
    auto canvasResult = duct::dgui::DguiCanvas::Create(frame);
    if (canvasResult.IsErr()) {
        return duct::Result<duct::editor_widgets::DuctStructuredModalResult>::Err(
            std::move(canvasResult).TakeError());
    }
    auto canvas = std::move(canvasResult).Unwrap();
    auto result = duct::editor_widgets::DuctStructuredModal(frame.Context(), canvas, desc);
    auto ended = frame.End();
    if (result.IsErr()) {
        return result;
    }
    if (ended.IsErr()) {
        return duct::Result<duct::editor_widgets::DuctStructuredModalResult>::Err(
            std::move(ended).TakeError());
    }
    return result;
}

} // namespace

TEST(DuctStructuredModal, TilesHeaderBodyFooterAndRejectsInvalidBands) {
    const duct::dgui::DguiRect modal{.min = {.x = 100.0F, .y = 80.0F},
                                     .max = {.x = 500.0F, .y = 264.0F}};
    const auto regions =
        duct::editor_widgets::ResolveDuctStructuredModalRegions(modal, 48.0F, 56.0F);
    ASSERT_TRUE(regions.IsOk()) << regions.GetError().Message();
    EXPECT_FLOAT_EQ(regions.Unwrap().headerRect.min.x, 100.0F);
    EXPECT_FLOAT_EQ(regions.Unwrap().headerRect.min.y, 80.0F);
    EXPECT_FLOAT_EQ(regions.Unwrap().headerRect.max.y, 128.0F);
    EXPECT_FLOAT_EQ(regions.Unwrap().bodyRect.min.y, 128.0F);
    EXPECT_FLOAT_EQ(regions.Unwrap().bodyRect.max.y, 208.0F);
    EXPECT_FLOAT_EQ(regions.Unwrap().footerRect.min.y, 208.0F);
    EXPECT_FLOAT_EQ(regions.Unwrap().footerRect.max.y, 264.0F);

    const auto shortHeader =
        duct::editor_widgets::ResolveDuctStructuredModalRegions(modal, 24.0F, 56.0F);
    ASSERT_TRUE(shortHeader.IsErr());
    EXPECT_EQ(shortHeader.GetError().Code(), duct::ErrorCode::InvalidData);

    const auto noBody =
        duct::editor_widgets::ResolveDuctStructuredModalRegions(modal, 80.0F, 120.0F);
    ASSERT_TRUE(noBody.IsErr());
    EXPECT_EQ(noBody.GetError().Code(), duct::ErrorCode::InvalidData);
}

TEST(DuctStructuredModal, ResolvesCatalogHeaderAndCloseGeometry) {
    const auto geometry = duct::editor_widgets::ResolveDuctStructuredModalGeometry(MakeDesc());
    ASSERT_TRUE(geometry.IsOk()) << geometry.GetError().Message();
    EXPECT_FLOAT_EQ(geometry.Unwrap().titleRect.min.x, 40.0F);
    EXPECT_FLOAT_EQ(geometry.Unwrap().titleRect.max.x, 344.0F);
    EXPECT_FLOAT_EQ(geometry.Unwrap().closeButtonRect.min.x, 352.0F);
    EXPECT_FLOAT_EQ(geometry.Unwrap().closeButtonRect.min.y, 31.0F);
    EXPECT_FLOAT_EQ(geometry.Unwrap().closeButtonRect.max.x, 388.0F);
    EXPECT_FLOAT_EQ(geometry.Unwrap().closeButtonRect.max.y, 67.0F);
}

TEST(DuctStructuredModal, RejectsUntiledRegionsAndOrphanSidebarInset) {
    auto untiled = MakeDesc();
    untiled.bodyRect.min.y += 1.0F;
    const auto untiledResult = duct::editor_widgets::ResolveDuctStructuredModalGeometry(untiled);
    ASSERT_TRUE(untiledResult.IsErr());
    EXPECT_EQ(untiledResult.GetError().Code(), duct::ErrorCode::InvalidData);

    auto orphanInset = MakeDesc();
    orphanInset.sidebarRect.reset();
    const auto orphanResult = duct::editor_widgets::ResolveDuctStructuredModalGeometry(orphanInset);
    ASSERT_TRUE(orphanResult.IsErr());
    EXPECT_EQ(orphanResult.GetError().Code(), duct::ErrorCode::InvalidData);
}

TEST(DuctStructuredModal, DrawsOptionalSidebarAndReturnsCloseClick) {
    duct::dgui::test::ImGuiContextGuard guard(440.0F, 320.0F);
    StructuredModalFixture fixture;
    duct::dgui::DguiRuntime runtime;
    const auto desc = MakeDesc();

    auto initial = DrawModal(runtime, fixture, desc);
    ASSERT_TRUE(initial.IsOk()) << initial.GetError().Message();
    EXPECT_FALSE(initial.Unwrap().closeClicked);

    duct::dgui::test::QueueMousePosition(370.0F, 49.0F);
    duct::dgui::test::QueuePrimaryMouseButton(true);
    ASSERT_TRUE(DrawModal(runtime, fixture, desc).IsOk());
    duct::dgui::test::QueueMousePosition(370.0F, 49.0F);
    duct::dgui::test::QueuePrimaryMouseButton(false);
    auto clicked = DrawModal(runtime, fixture, desc);

    ASSERT_TRUE(clicked.IsOk()) << clicked.GetError().Message();
    EXPECT_TRUE(clicked.Unwrap().closeClicked);
}
