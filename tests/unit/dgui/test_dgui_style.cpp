#include "engine/ui/dgui/dgui_context.h"
#include "engine/ui/dgui/dgui_style.h"
#include "engine/ui/ui_runtime/generated/editor_icon_manifest.generated.h"
#include "engine/ui/ui_runtime/ui_icon_registry.h"
#include "engine/ui/ui_runtime/ui_texture_policy.h"

#include <gtest/gtest.h>
#include <imgui.h>

#include <cstddef>
#include <string_view>

namespace {

using duct::ErrorCode;

class StubFontResolver final : public duct::imgui_theme::IEditorFontResolver {
  public:
    auto ResolveFont(const duct::imgui_theme::EditorFontSpec& spec)
        -> duct::Result<duct::imgui_theme::EditorFontBinding> override {
        if (spec.family.empty() || spec.style.empty() || spec.sizePx <= 0.0F) {
            return duct::Result<duct::imgui_theme::EditorFontBinding>::Err(
                ErrorCode::InvalidData, "StubFontResolver: invalid font spec");
        }
        return duct::Result<duct::imgui_theme::EditorFontBinding>::Ok(
            duct::imgui_theme::EditorFontBinding{
                .font = static_cast<ImFont*>(static_cast<void*>(&sentinel_))});
    }

  private:
    int sentinel_ = 0;
};

[[nodiscard]] auto ApplyThemeStore(duct::imgui_theme::EditorThemeRuntimeStore& store,
                                   float dpiScale) -> duct::Result<void> {
    StubFontResolver fonts;
    auto source = duct::imgui_theme::MakeThemeSource(
        duct::imgui_theme::EditorThemeId::DuctIndustrialGraphite);
    if (source.IsErr()) {
        return duct::Result<void>::Err(source.GetError(), "MakeThemeStore: source failed");
    }
    auto tokens = duct::imgui_theme::ResolveThemeTokens(source.Unwrap(), fonts, dpiScale);
    if (tokens.IsErr()) {
        return duct::Result<void>::Err(tokens.GetError(), "MakeThemeStore: token resolve failed");
    }
    auto applied = store.Apply(tokens.Unwrap());
    if (applied.IsErr()) {
        return duct::Result<void>::Err(applied.GetError(), "MakeThemeStore: store apply failed");
    }
    return duct::Result<void>::Ok();
}

[[nodiscard]] auto MakeIconRegistry() -> duct::ui_runtime::UiIconRegistry {
    duct::ui_runtime::UiIconRegistry icons;
    const duct::ui_runtime::UiIconAtlasDesc atlas{
        .textureId = 0x0000000200000001ULL,
        .width = 512,
        .height = 384,
    };
    auto applied = icons.ApplyAtlas(atlas, duct::ui_runtime::GeneratedEditorIconManifest());
    EXPECT_TRUE(applied.IsOk()) << applied.GetMessage();
    return icons;
}

[[nodiscard]] auto MakeTexturePolicy() -> duct::ui_runtime::UiTexturePolicy {
    duct::ui_runtime::UiTexturePolicy policy;
    const duct::ui_runtime::UiTextureRoleAvailabilityDesc availability[]{
        duct::ui_runtime::UiTextureRoleAvailabilityDesc{
            .role = duct::ui_runtime::UiTextureRole::IconAtlas,
            .availableSlots = 1,
        },
    };
    duct::ui_runtime::UiTexturePolicyDesc desc{};
    desc.availability = availability;
    desc.availabilityCount = 1;
    auto initialized = policy.Initialize(desc);
    EXPECT_TRUE(initialized.IsOk()) << initialized.GetMessage();
    return policy;
}

} // namespace

TEST(DguiStyle, EmptyThemeStoreReturnsErr) {
    duct::imgui_theme::EditorThemeRuntimeStore store;
    ASSERT_EQ(store.Current(), nullptr);

    auto result = duct::dgui::ResolveDguiStyle(store);

    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError(), ErrorCode::InvalidData);
    EXPECT_NE(result.GetMessage().find("empty"), std::string_view::npos);
}

TEST(DguiStyle, ResolvesSemanticRolesWithNonZeroAlpha) {
    duct::imgui_theme::EditorThemeRuntimeStore store;
    auto applied = ApplyThemeStore(store, 1.0F);
    ASSERT_TRUE(applied.IsOk()) << applied.GetMessage();
    ASSERT_NE(store.Current(), nullptr);

    auto style = duct::dgui::ResolveDguiStyle(store);

    ASSERT_TRUE(style.IsOk()) << style.GetMessage();
    for (std::size_t i = 0; i < style.Unwrap().surfaces.size(); ++i) {
        EXPECT_GT(style.Unwrap().surfaces[i].w, 0.0F) << "surface role " << i;
    }
    EXPECT_GT(
        style.Unwrap().strokes[static_cast<std::size_t>(duct::dgui::DguiStrokeRole::Accent)].w,
        0.0F);
    EXPECT_GT(
        style.Unwrap().strokes[static_cast<std::size_t>(duct::dgui::DguiStrokeRole::Success)].w,
        0.0F);
    EXPECT_GT(
        style.Unwrap().strokes[static_cast<std::size_t>(duct::dgui::DguiStrokeRole::Warning)].w,
        0.0F);
    EXPECT_GT(style.Unwrap().strokes[static_cast<std::size_t>(duct::dgui::DguiStrokeRole::Error)].w,
              0.0F);
}

TEST(DguiStyle, MetricsScaleWithThemeDpi) {
    duct::imgui_theme::EditorThemeRuntimeStore oneX;
    duct::imgui_theme::EditorThemeRuntimeStore twoX;
    auto appliedOneX = ApplyThemeStore(oneX, 1.0F);
    auto appliedTwoX = ApplyThemeStore(twoX, 2.0F);
    ASSERT_TRUE(appliedOneX.IsOk()) << appliedOneX.GetMessage();
    ASSERT_TRUE(appliedTwoX.IsOk()) << appliedTwoX.GetMessage();
    ASSERT_NE(oneX.Current(), nullptr);
    ASSERT_NE(twoX.Current(), nullptr);

    auto styleOneX = duct::dgui::ResolveDguiStyle(oneX);
    auto styleTwoX = duct::dgui::ResolveDguiStyle(twoX);

    ASSERT_TRUE(styleOneX.IsOk()) << styleOneX.GetMessage();
    ASSERT_TRUE(styleTwoX.IsOk()) << styleTwoX.GetMessage();
    EXPECT_FLOAT_EQ(styleTwoX.Unwrap().metrics.grid, styleOneX.Unwrap().metrics.grid * 2.0F);
    EXPECT_FLOAT_EQ(styleTwoX.Unwrap().metrics.rowHeight,
                    styleOneX.Unwrap().metrics.rowHeight * 2.0F);
    EXPECT_FLOAT_EQ(styleTwoX.Unwrap().metrics.radiusSm,
                    styleOneX.Unwrap().metrics.radiusSm * 2.0F);
}

TEST(DguiContext, NullDrawContextMembersReturnErr) {
    duct::ui_runtime::UiIconRegistry icons = MakeIconRegistry();
    duct::ui_runtime::UiIconRegistry emptyIcons;
    duct::ui_runtime::UiTexturePolicy policy = MakeTexturePolicy();
    duct::imgui_theme::EditorThemeRuntimeStore store;
    auto applied = ApplyThemeStore(store, 1.0F);
    ASSERT_TRUE(applied.IsOk()) << applied.GetMessage();
    ASSERT_NE(store.Current(), nullptr);

    EXPECT_TRUE(duct::dgui::BeginDguiFrame(duct::ui_runtime::UiDrawContext{
                                               .theme = nullptr,
                                               .icons = &icons,
                                               .texturePolicy = &policy,
                                           })
                    .IsErr());
    EXPECT_TRUE(duct::dgui::BeginDguiFrame(duct::ui_runtime::UiDrawContext{
                                               .theme = &store,
                                               .icons = nullptr,
                                               .texturePolicy = &policy,
                                           })
                    .IsErr());
    EXPECT_TRUE(duct::dgui::BeginDguiFrame(duct::ui_runtime::UiDrawContext{
                                               .theme = &store,
                                               .icons = &emptyIcons,
                                               .texturePolicy = &policy,
                                           })
                    .IsErr());
    EXPECT_TRUE(duct::dgui::BeginDguiFrame(duct::ui_runtime::UiDrawContext{
                                               .theme = &store,
                                               .icons = &icons,
                                               .texturePolicy = nullptr,
                                           })
                    .IsErr());
}

TEST(DguiContext, ValidDrawContextReturnsResolvedStyle) {
    duct::imgui_theme::EditorThemeRuntimeStore store;
    auto applied = ApplyThemeStore(store, 1.0F);
    ASSERT_TRUE(applied.IsOk()) << applied.GetMessage();
    ASSERT_NE(store.Current(), nullptr);
    duct::ui_runtime::UiIconRegistry icons = MakeIconRegistry();
    duct::ui_runtime::UiTexturePolicy policy = MakeTexturePolicy();
    const duct::ui_runtime::UiDrawContext ui{
        .theme = &store,
        .icons = &icons,
        .texturePolicy = &policy,
    };

    auto context = duct::dgui::BeginDguiFrame(ui);

    ASSERT_TRUE(context.IsOk()) << context.GetMessage();
    EXPECT_EQ(context.Unwrap().ui, &ui);
    EXPECT_GT(context.Unwrap().style.metrics.grid, 0.0F);
}
