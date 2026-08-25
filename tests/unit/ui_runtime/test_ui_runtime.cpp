#include "engine/ui/ui_runtime/generated/editor_icon_manifest.generated.h"
#include "engine/ui/ui_runtime/ui_runtime.h"
#include "engine/ui/ui_runtime/ui_user_scale.h"

#include <gtest/gtest.h>

#include <array>
#include <cstdint>
#include <string_view>
#include <type_traits>

static_assert(!std::is_default_constructible_v<duct::ui_runtime::UiLayoutScale>);
static_assert(!std::is_constructible_v<duct::ui_runtime::UiLayoutScale, float>);
static_assert(!std::is_convertible_v<duct::ui_runtime::UiLayoutScale, float>);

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

class StubFontResolver final : public duct::ui_theme::IUiFontResolver {
  public:
    auto ResolveFont(const duct::ui_theme::UiFontSpec& spec)
        -> duct::Result<duct::ui_theme::UiFontBinding> override {
        if (spec.family.empty() || spec.style.empty() || spec.sizePx <= 0.0F) {
            return duct::Result<duct::ui_theme::UiFontBinding>::Err(
                duct::ErrorCode::InvalidData, "StubFontResolver: invalid font spec",
                duct::ErrorSubsystem::Editor);
        }
        return duct::Result<duct::ui_theme::UiFontBinding>::Ok(duct::ui_theme::UiFontBinding{
            .handle = duct::ui_theme::UiFontHandle{.slot = nextHandle_++, .generation = 1},
            .sizePx = spec.sizePx});
    }

  private:
    std::uint32_t nextHandle_ = 1;
};

} // namespace

TEST(EditorUiRuntime, NullFontResolverReturnsErr) {
    duct::ui_runtime::EditorUiRuntime runtime;
    ASSERT_TRUE(runtime.Initialize(duct::ui_runtime::EditorUiRuntimeDesc{}).IsErr());
    EXPECT_FALSE(runtime.IsInitialized());
}

TEST(EditorUiRuntime, InvalidScaleEnvironmentReturnsErr) {
    StubFontResolver fonts;
    duct::ui_runtime::EditorUiRuntimeDesc desc{
        .fontResolver = &fonts,
        .iconAtlases = kGeneratedTestAtlases,
        .iconManifest = duct::ui_runtime::GeneratedEditorIconManifest(),
        .scale = {.framebufferScale = 0.0F, .userScale = 1.0F, .fontRasterScale = 0.0F}};
    duct::ui_runtime::EditorUiRuntime runtime;
    auto result = runtime.Initialize(desc);
    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError().Code(), duct::ErrorCode::InvalidData);
}

TEST(UiScaleEnvironment, SeparatesLogicalAndRasterScale) {
    auto environment = duct::ui_runtime::MakeUiScaleEnvironment(1.5F, 1.25F);
    ASSERT_TRUE(environment.IsOk()) << environment.GetError().Message();
    EXPECT_FLOAT_EQ(environment.Unwrap().framebufferScale, 1.5F);
    EXPECT_FLOAT_EQ(environment.Unwrap().userScale, 1.25F);
    EXPECT_FLOAT_EQ(environment.Unwrap().fontRasterScale, 1.875F);
    EXPECT_TRUE(duct::ui_runtime::ValidateUiScaleEnvironment(environment.Unwrap()).IsOk());
}

TEST(UiScaleEnvironment, RejectsInconsistentRasterProjection) {
    const duct::ui_runtime::UiScaleEnvironment environment{
        .framebufferScale = 1.5F,
        .userScale = 1.25F,
        .fontRasterScale = 1.5F,
    };
    auto result = duct::ui_runtime::ValidateUiScaleEnvironment(environment);
    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError().Code(), duct::ErrorCode::InvalidData);
}

TEST(UiScaleEnvironment, ResolvesLayoutScaleFromValidatedEnvironment) {
    auto environment = duct::ui_runtime::MakeUiScaleEnvironment(2.0F, 1.5F);
    ASSERT_TRUE(environment.IsOk()) << environment.GetError().Message();

    auto layoutScale = duct::ui_runtime::ResolveUiLayoutScale(environment.Unwrap());

    ASSERT_TRUE(layoutScale.IsOk()) << layoutScale.GetError().Message();
    EXPECT_FLOAT_EQ(layoutScale.Unwrap().Value(), 1.5F);
}

TEST(UiUserScale, ResolvesEverySupportedPreference) {
    auto percent100 =
        duct::ui_runtime::ResolveUiUserScaleMultiplier(duct::ui_runtime::UiUserScale::Percent100);
    auto percent125 =
        duct::ui_runtime::ResolveUiUserScaleMultiplier(duct::ui_runtime::UiUserScale::Percent125);
    auto percent150 =
        duct::ui_runtime::ResolveUiUserScaleMultiplier(duct::ui_runtime::UiUserScale::Percent150);

    ASSERT_TRUE(percent100.IsOk()) << percent100.GetError().Message();
    ASSERT_TRUE(percent125.IsOk()) << percent125.GetError().Message();
    ASSERT_TRUE(percent150.IsOk()) << percent150.GetError().Message();
    EXPECT_FLOAT_EQ(percent100.Unwrap(), 1.0F);
    EXPECT_FLOAT_EQ(percent125.Unwrap(), 1.25F);
    EXPECT_FLOAT_EQ(percent150.Unwrap(), 1.5F);
}

TEST(UiUserScale, RejectsValuesOutsideTheClosedPreferenceSet) {
    auto result = duct::ui_runtime::ResolveUiUserScaleMultiplier(
        static_cast<duct::ui_runtime::UiUserScale>(255));

    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError().Code(), duct::ErrorCode::InvalidData);
}

TEST(UiUserScale, ResolvesLayoutScaleFromSupportedPreference) {
    auto layoutScale =
        duct::ui_runtime::ResolveUiLayoutScale(duct::ui_runtime::UiUserScale::Percent125);

    ASSERT_TRUE(layoutScale.IsOk()) << layoutScale.GetError().Message();
    EXPECT_FLOAT_EQ(layoutScale.Unwrap().Value(), 1.25F);
}

TEST(EditorUiRuntime, GraphiteThemeAndDrawContextResolve) {
    StubFontResolver fonts;
    duct::ui_runtime::EditorUiRuntimeDesc desc{.fontResolver = &fonts,
                                               .iconAtlases = kGeneratedTestAtlases,
                                               .iconManifest =
                                                   duct::ui_runtime::GeneratedEditorIconManifest()};
    duct::ui_runtime::EditorUiRuntime runtime;
    ASSERT_TRUE(runtime.Initialize(desc).IsOk());
    ASSERT_NE(runtime.ThemeStore().Current(), nullptr);
    for (const auto& font : runtime.ThemeStore().Current()->fonts) {
        EXPECT_TRUE(font.handle.IsValid());
    }
    auto draw = runtime.CreateDrawContext();
    ASSERT_TRUE(draw.IsOk()) << draw.GetError().Message();
    EXPECT_EQ(draw.Unwrap().theme, &runtime.ThemeStore());
    EXPECT_EQ(draw.Unwrap().icons, &runtime.IconRegistry());
    EXPECT_EQ(draw.Unwrap().texturePolicy, &runtime.TexturePolicy());
    EXPECT_FLOAT_EQ(draw.Unwrap().scale.framebufferScale, 1.0F);
    EXPECT_FLOAT_EQ(draw.Unwrap().scale.userScale, 1.0F);
    EXPECT_FLOAT_EQ(draw.Unwrap().scale.fontRasterScale, 1.0F);
}

TEST(EditorUiRuntime, ResetAllowsReinitialization) {
    StubFontResolver fonts;
    duct::ui_runtime::EditorUiRuntimeDesc desc{.fontResolver = &fonts,
                                               .iconAtlases = kGeneratedTestAtlases,
                                               .iconManifest =
                                                   duct::ui_runtime::GeneratedEditorIconManifest()};
    duct::ui_runtime::EditorUiRuntime runtime;
    ASSERT_TRUE(runtime.Initialize(desc).IsOk());
    runtime.Reset();
    EXPECT_FALSE(runtime.IsInitialized());
    EXPECT_TRUE(runtime.CreateDrawContext().IsErr());
    EXPECT_TRUE(runtime.Initialize(desc).IsOk());
}

TEST(UiIconRegistry, MappedIconLookupReturnsAtlasUv) {
    duct::ui_runtime::UiIconRegistry icons;
    ASSERT_TRUE(
        icons.ApplyAtlases(kGeneratedTestAtlases, duct::ui_runtime::GeneratedEditorIconManifest())
            .IsOk());
    auto result = icons.Icon(duct::ui_theme::EditorIconRole::DuctLogo);
    ASSERT_TRUE(result.IsOk()) << result.GetError().Message();
    EXPECT_EQ(result.Unwrap().texture, kGeneratedTestAtlases[0].texture);
    EXPECT_EQ(result.Unwrap().pixelWidth, 48u);
}

TEST(UiIconRegistry, FunctionalIconLookupSelectsHighDensityVariant) {
    duct::ui_runtime::UiIconRegistry icons;
    ASSERT_TRUE(
        icons.ApplyAtlases(kGeneratedTestAtlases, duct::ui_runtime::GeneratedEditorIconManifest())
            .IsOk());

    auto oneX = icons.Icon(duct::ui_theme::EditorIconRole::EditorSelect, 1.0F);
    auto highDensity = icons.Icon(duct::ui_theme::EditorIconRole::EditorSelect, 1.25F);
    ASSERT_TRUE(oneX.IsOk()) << oneX.GetError().Message();
    ASSERT_TRUE(highDensity.IsOk()) << highDensity.GetError().Message();
    EXPECT_EQ(oneX.Unwrap().texture, kGeneratedTestAtlases[2].texture);
    EXPECT_EQ(oneX.Unwrap().pixelWidth, 20U);
    EXPECT_EQ(highDensity.Unwrap().texture, kGeneratedTestAtlases[3].texture);
    EXPECT_EQ(highDensity.Unwrap().pixelWidth, 40U);
}

TEST(UiIconRegistry, RejectsOutOfRangeRole) {
    duct::ui_runtime::UiIconRegistry icons;
    ASSERT_TRUE(
        icons.ApplyAtlases(kGeneratedTestAtlases, duct::ui_runtime::GeneratedEditorIconManifest())
            .IsOk());
    auto result = icons.Icon(static_cast<duct::ui_theme::EditorIconRole>(999));
    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError().Code(), duct::ErrorCode::InvalidData);
}

TEST(UiTexturePolicy, RequiredIconRoleNeedsAvailability) {
    duct::ui_runtime::UiTexturePolicy policy;
    const duct::ui_runtime::UiTextureRolePolicyDesc roles[]{
        {.role = duct::ui_runtime::UiTextureRole::IconAtlas,
         .textureClass = duct::ui_runtime::UiTextureClass::Permanent,
         .reservedSlots = 1,
         .required = true},
    };
    duct::ui_runtime::UiTexturePolicyDesc desc{.roles = roles, .roleCount = 1};
    EXPECT_TRUE(policy.Initialize(desc).IsErr());
}

TEST(UiTexturePolicy, DuplicateAvailabilityReturnsErr) {
    duct::ui_runtime::UiTexturePolicy policy;
    const duct::ui_runtime::UiTextureRoleAvailabilityDesc availability[]{
        {.role = duct::ui_runtime::UiTextureRole::IconAtlas, .availableSlots = 1},
        {.role = duct::ui_runtime::UiTextureRole::IconAtlas, .availableSlots = 1},
    };
    duct::ui_runtime::UiTexturePolicyDesc desc{.availability = availability,
                                               .availabilityCount = 2};
    auto result = policy.Initialize(desc);
    ASSERT_TRUE(result.IsErr());
    EXPECT_NE(result.GetError().Message().find("duplicate"), std::string_view::npos);
}
