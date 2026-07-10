#include "engine/core/io/vfs.h"
#include "engine/ui/imgui_backend/imgui_font_assets.h"
#include "engine/ui/imgui_backend/imgui_font_registry.h"
#include "engine/ui/ui_runtime/builtin_imgui_font_resolver.h"
#include "engine/ui/ui_runtime/generated/editor_icon_manifest.generated.h"
#include "engine/ui/ui_runtime/ui_runtime.h"

#include <gtest/gtest.h>
#include <imgui.h>

#include <array>
#include <filesystem>
#include <iterator>
#include <span>
#include <string_view>

namespace {

constexpr duct::ui_runtime::UiIconAtlasDesc kTestAtlas{
    .textureId = 0x0000000200000001ULL,
    .width = 512,
    .height = 288,
};

constexpr auto MakeGeneratedTestAtlases() {
    std::array<duct::ui_runtime::UiIconAtlasDesc,
               duct::ui_runtime::kGeneratedEditorIconAtlasLayouts.size()>
        atlases{};
    for (std::size_t i = 0; i < atlases.size(); ++i) {
        const auto& layout = duct::ui_runtime::kGeneratedEditorIconAtlasLayouts[i];
        atlases[i] = duct::ui_runtime::UiIconAtlasDesc{
            .textureId = 0x0000000200000001ULL + i,
            .width = layout.width,
            .height = layout.height,
        };
    }
    return atlases;
}

inline constexpr auto kGeneratedTestAtlases = MakeGeneratedTestAtlases();

class ImGuiContextGuard {
  public:
    ImGuiContextGuard() {
        IMGUI_CHECKVERSION();
        ctx_ = ImGui::CreateContext();
        ImGui::SetCurrentContext(ctx_);
        ImGui::GetIO().Fonts->AddFontDefault();
    }

    ~ImGuiContextGuard() {
        if (ctx_ != nullptr) {
            ImGui::DestroyContext(ctx_);
        }
    }

    ImGuiContextGuard(const ImGuiContextGuard&) = delete;
    auto operator=(const ImGuiContextGuard&) -> ImGuiContextGuard& = delete;

    [[nodiscard]] auto Get() const noexcept -> ImGuiContext* { return ctx_; }

  private:
    ImGuiContext* ctx_ = nullptr;
};

auto RepoRoot() -> std::filesystem::path {
    return std::filesystem::path{__FILE__}.parent_path().parent_path().parent_path().parent_path();
}

auto RepoFontPath(std::string_view fileName) -> std::filesystem::path {
    return RepoRoot() / "resources/engine/ui/fonts" / fileName;
}

auto AddGraphiteFonts(duct::imgui_backend::ImGuiFontRegistry& registry, ImGuiContext* ctx)
    -> duct::Result<void> {
    duct::io::VFS vfs;
    auto mounted = vfs.Mount({"/engine", RepoRoot() / "resources/engine", 0});
    if (mounted.IsErr()) {
        return mounted;
    }
    auto fonts = duct::imgui_backend::BuildDuctGraphiteFontAssets(vfs, 1.0F);
    if (fonts.IsErr()) {
        return duct::Result<void>::Err(fonts.GetError(), std::string(fonts.GetMessage()));
    }
    return registry.AddFontAssets(ctx, fonts.Unwrap());
}

} // namespace

TEST(EditorUiRuntime, NullFontResolverReturnsErr) {
    duct::ui_runtime::EditorUiRuntime runtime;
    duct::ui_runtime::EditorUiRuntimeDesc desc{};

    auto result = runtime.Initialize(desc);

    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError(), duct::ErrorCode::InvalidData);
    EXPECT_NE(result.GetMessage().find("font resolver"), std::string_view::npos);
    EXPECT_FALSE(runtime.IsInitialized());
}

TEST(EditorUiRuntime, InvalidDpiReturnsErr) {
    ImGuiContextGuard guard;
    duct::imgui_backend::ImGuiFontRegistry fonts;
    ASSERT_TRUE(AddGraphiteFonts(fonts, guard.Get()).IsOk());
    duct::ui_runtime::EditorUiRuntime runtime;
    duct::ui_runtime::EditorUiRuntimeDesc desc{};
    desc.fontResolver = &fonts;
    desc.iconAtlases = kGeneratedTestAtlases;
    desc.iconManifest = duct::ui_runtime::GeneratedEditorIconManifest();
    desc.dpiScale = 0.0F;

    auto result = runtime.Initialize(desc);

    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError(), duct::ErrorCode::InvalidData);
}

TEST(EditorUiRuntime, MissingIconAtlasReturnsErr) {
    ImGuiContextGuard guard;
    duct::imgui_backend::ImGuiFontRegistry fonts;
    ASSERT_TRUE(AddGraphiteFonts(fonts, guard.Get()).IsOk());
    duct::ui_runtime::EditorUiRuntime runtime;
    duct::ui_runtime::EditorUiRuntimeDesc desc{};
    desc.fontResolver = &fonts;
    desc.iconManifest = duct::ui_runtime::GeneratedEditorIconManifest();
    auto result = runtime.Initialize(desc);

    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError(), duct::ErrorCode::InvalidData);
    EXPECT_NE(result.GetMessage().find("atlas"), std::string_view::npos);
    EXPECT_FALSE(runtime.IsInitialized());
}

TEST(BuiltInImGuiFontResolver, RejectsAssetFontFamilies) {
    ImGuiContextGuard guard;
    duct::ui_runtime::BuiltInImGuiFontResolver fonts;

    auto inter = fonts.ResolveFont(duct::imgui_theme::EditorFontSpec{
        .family = "Inter",
        .style = "Regular",
        .sizePx = 14.0F,
    });
    EXPECT_TRUE(inter.IsErr());

    auto mono = fonts.ResolveFont(duct::imgui_theme::EditorFontSpec{
        .family = "JetBrains Mono",
        .style = "Regular",
        .sizePx = 13.0F,
    });
    EXPECT_TRUE(mono.IsErr());
}

TEST(EditorUiRuntime, GraphiteThemeResolvesAllRepoFontRoles) {
    ImGuiContextGuard guard;
    duct::imgui_backend::ImGuiFontRegistry fonts;
    ASSERT_TRUE(AddGraphiteFonts(fonts, guard.Get()).IsOk());
    duct::ui_runtime::EditorUiRuntime runtime;
    duct::ui_runtime::EditorUiRuntimeDesc desc{};
    desc.fontResolver = &fonts;
    desc.iconAtlases = kGeneratedTestAtlases;
    desc.iconManifest = duct::ui_runtime::GeneratedEditorIconManifest();
    desc.dpiScale = 1.0F;

    auto initialized = runtime.Initialize(desc);

    ASSERT_TRUE(initialized.IsOk()) << initialized.GetMessage();
    ASSERT_NE(runtime.ThemeStore().Current(), nullptr);
    const auto& theme = *runtime.ThemeStore().Current();
    for (const auto& font : theme.fonts) {
        EXPECT_NE(font.font, nullptr);
    }
}

TEST(UiIconRegistry, MappedIconLookupReturnsAtlasUv) {
    duct::ui_runtime::UiIconRegistry icons;
    auto applied =
        icons.ApplyAtlases(kGeneratedTestAtlases, duct::ui_runtime::GeneratedEditorIconManifest());
    ASSERT_TRUE(applied.IsOk()) << applied.GetMessage();

    auto result = icons.Icon(duct::imgui_theme::EditorIconRole::DuctLogo);

    ASSERT_TRUE(result.IsOk()) << result.GetMessage();
    const auto icon = result.Unwrap();
    EXPECT_EQ(icon.textureId, kGeneratedTestAtlases[0].textureId);
    EXPECT_EQ(icon.pixelWidth, 48u);
    EXPECT_EQ(icon.pixelHeight, 48u);
    EXPECT_FLOAT_EQ(icon.uv.u0, 0.0F);
    EXPECT_FLOAT_EQ(icon.uv.v0, 0.0F);
}

TEST(UiIconRegistry, SelectsFirstVariantNotSmallerThanFramebufferScale) {
    duct::ui_runtime::UiIconRegistry icons;
    auto applied =
        icons.ApplyAtlases(kGeneratedTestAtlases, duct::ui_runtime::GeneratedEditorIconManifest());
    ASSERT_TRUE(applied.IsOk()) << applied.GetMessage();

    auto exact = icons.Icon(duct::imgui_theme::EditorIconRole::DuctLogo, 1.0F);
    auto intermediate = icons.Icon(duct::imgui_theme::EditorIconRole::DuctLogo, 1.25F);
    auto aboveAuthoredRange = icons.Icon(duct::imgui_theme::EditorIconRole::DuctLogo, 3.0F);

    ASSERT_TRUE(exact.IsOk()) << exact.GetMessage();
    ASSERT_TRUE(intermediate.IsOk()) << intermediate.GetMessage();
    ASSERT_TRUE(aboveAuthoredRange.IsOk()) << aboveAuthoredRange.GetMessage();
    EXPECT_EQ(exact.Unwrap().textureId, kGeneratedTestAtlases[0].textureId);
    EXPECT_EQ(exact.Unwrap().pixelWidth, 48u);
    EXPECT_EQ(intermediate.Unwrap().textureId, kGeneratedTestAtlases[1].textureId);
    EXPECT_EQ(intermediate.Unwrap().pixelWidth, 96u);
    EXPECT_EQ(aboveAuthoredRange.Unwrap().textureId, kGeneratedTestAtlases[1].textureId);
}

TEST(UiIconRegistry, RejectsDuplicateRoleScaleVariant) {
    auto entries = duct::ui_runtime::kGeneratedEditorIconManifestEntries;
    entries[1].role = entries[0].role;
    entries[1].scale = entries[0].scale;
    const duct::ui_runtime::UiIconManifestDesc manifest{
        .entries = entries.data(),
        .entryCount = entries.size(),
        .atlasCount = kGeneratedTestAtlases.size(),
    };
    duct::ui_runtime::UiIconRegistry icons;

    auto result = icons.ApplyAtlases(kGeneratedTestAtlases, manifest);

    ASSERT_TRUE(result.IsErr());
    EXPECT_NE(result.GetMessage().find("duplicate"), std::string_view::npos);
}

TEST(UiIconRegistry, RejectsManifestMissingSemanticRole) {
    auto entries = duct::ui_runtime::kGeneratedEditorIconManifestEntries;
    const duct::ui_runtime::UiIconManifestDesc manifest{
        .entries = entries.data(),
        .entryCount = entries.size() - 1,
        .atlasCount = kGeneratedTestAtlases.size(),
    };
    duct::ui_runtime::UiIconRegistry icons;

    auto result = icons.ApplyAtlases(kGeneratedTestAtlases, manifest);

    ASSERT_TRUE(result.IsErr());
    EXPECT_NE(result.GetMessage().find("every icon role"), std::string_view::npos);
}

TEST(UiIconRegistry, InitializationStateAndAtlasInfoAreRoleIndependent) {
    duct::ui_runtime::UiIconRegistry icons;
    EXPECT_FALSE(icons.IsInitialized());
    EXPECT_TRUE(icons.AtlasInfo().IsErr());

    auto applied =
        icons.ApplyAtlases(kGeneratedTestAtlases, duct::ui_runtime::GeneratedEditorIconManifest());
    ASSERT_TRUE(applied.IsOk()) << applied.GetMessage();

    EXPECT_TRUE(icons.IsInitialized());
    auto atlas = icons.AtlasInfo();
    ASSERT_TRUE(atlas.IsOk()) << atlas.GetMessage();
    EXPECT_EQ(atlas.Unwrap().textureId, kGeneratedTestAtlases[0].textureId);
    EXPECT_EQ(atlas.Unwrap().width, kGeneratedTestAtlases[0].width);
    EXPECT_EQ(atlas.Unwrap().height, kGeneratedTestAtlases[0].height);
}

TEST(UiIconRegistry, OutOfRangeRoleReturnsErr) {
    duct::ui_runtime::UiIconRegistry icons;
    ASSERT_TRUE(
        icons.ApplyAtlases(kGeneratedTestAtlases, duct::ui_runtime::GeneratedEditorIconManifest())
            .IsOk());

    auto result = icons.Icon(static_cast<duct::imgui_theme::EditorIconRole>(999));

    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError(), duct::ErrorCode::InvalidData);
}

TEST(UiIconRegistry, NegativeSentinelRoleReturnsErr) {
    duct::ui_runtime::UiIconRegistry icons;
    ASSERT_TRUE(
        icons.ApplyAtlases(kGeneratedTestAtlases, duct::ui_runtime::GeneratedEditorIconManifest())
            .IsOk());

    auto result = icons.Icon(static_cast<duct::imgui_theme::EditorIconRole>(-1));

    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError(), duct::ErrorCode::InvalidData);
}

TEST(EditorUiRuntime, DrawContextBeforeInitializeReturnsErr) {
    duct::ui_runtime::EditorUiRuntime runtime;

    auto draw = runtime.CreateDrawContext();

    ASSERT_TRUE(draw.IsErr());
    EXPECT_EQ(draw.GetError(), duct::ErrorCode::InvalidData);
}

TEST(EditorUiRuntime, InitializeProvidesThemeIconsAndDrawContext) {
    ImGuiContextGuard guard;
    duct::imgui_backend::ImGuiFontRegistry fonts;
    ASSERT_TRUE(AddGraphiteFonts(fonts, guard.Get()).IsOk());
    duct::ui_runtime::EditorUiRuntime runtime;
    duct::ui_runtime::EditorUiRuntimeDesc desc{};
    desc.fontResolver = &fonts;
    desc.iconAtlases = kGeneratedTestAtlases;
    desc.iconManifest = duct::ui_runtime::GeneratedEditorIconManifest();
    desc.dpiScale = 1.0F;

    auto initialized = runtime.Initialize(desc);

    ASSERT_TRUE(initialized.IsOk()) << initialized.GetMessage();
    EXPECT_TRUE(runtime.IsInitialized());
    EXPECT_NE(runtime.ThemeStore().Current(), nullptr);
    EXPECT_EQ(runtime.TexturePolicy().MaxTextures(), 3u);
    EXPECT_EQ(runtime.TexturePolicy().ReservedSlots(), 3u);

    auto iconPolicy = runtime.TexturePolicy().Role(duct::ui_runtime::UiTextureRole::IconAtlas);
    ASSERT_TRUE(iconPolicy.IsOk()) << iconPolicy.GetMessage();
    EXPECT_TRUE(iconPolicy.Unwrap().required);
    EXPECT_EQ(iconPolicy.Unwrap().availableSlots, kGeneratedTestAtlases.size());

    auto draw = runtime.CreateDrawContext();
    ASSERT_TRUE(draw.IsOk()) << draw.GetMessage();
    EXPECT_EQ(draw.Unwrap().theme, &runtime.ThemeStore());
    EXPECT_EQ(draw.Unwrap().icons, &runtime.IconRegistry());
    EXPECT_EQ(draw.Unwrap().texturePolicy, &runtime.TexturePolicy());
    EXPECT_EQ(draw.Unwrap().effectTextures, &runtime.EffectTextures());
}

TEST(EditorUiRuntime, ResetAllowsExplicitReinitialization) {
    ImGuiContextGuard guard;
    duct::imgui_backend::ImGuiFontRegistry fonts;
    ASSERT_TRUE(AddGraphiteFonts(fonts, guard.Get()).IsOk());
    duct::ui_runtime::EditorUiRuntime runtime;
    duct::ui_runtime::EditorUiRuntimeDesc desc{};
    desc.fontResolver = &fonts;
    desc.iconAtlases = kGeneratedTestAtlases;
    desc.iconManifest = duct::ui_runtime::GeneratedEditorIconManifest();
    desc.dpiScale = 1.0F;

    ASSERT_TRUE(runtime.Initialize(desc).IsOk());
    runtime.Reset();
    EXPECT_FALSE(runtime.IsInitialized());
    EXPECT_TRUE(runtime.CreateDrawContext().IsErr());

    auto reinitialized = runtime.Initialize(desc);

    ASSERT_TRUE(reinitialized.IsOk()) << reinitialized.GetMessage();
    EXPECT_TRUE(runtime.IsInitialized());
}

TEST(EditorUiRuntime, EffectTextureDescriptorsPopulateCatalogAndPolicyAvailability) {
    ImGuiContextGuard guard;
    duct::imgui_backend::ImGuiFontRegistry fonts;
    ASSERT_TRUE(AddGraphiteFonts(fonts, guard.Get()).IsOk());
    const duct::ui_runtime::UiEffectTextureDesc textures[]{
        duct::ui_runtime::UiEffectTextureDesc{
            .role = duct::ui_runtime::UiTextureRole::NoiseAtlas,
            .textureId = 0x0000000300000002ULL,
            .width = 8,
            .height = 8,
        },
        duct::ui_runtime::UiEffectTextureDesc{
            .role = duct::ui_runtime::UiTextureRole::ShadowAtlas,
            .textureId = 0x0000000400000003ULL,
            .width = 32,
            .height = 32,
        },
    };
    duct::ui_runtime::EditorUiRuntime runtime;
    duct::ui_runtime::EditorUiRuntimeDesc desc{};
    desc.fontResolver = &fonts;
    desc.iconAtlases = kGeneratedTestAtlases;
    desc.iconManifest = duct::ui_runtime::GeneratedEditorIconManifest();
    desc.effectTextures = textures;
    desc.effectTextureCount = std::size(textures);
    desc.dpiScale = 1.0F;

    auto initialized = runtime.Initialize(desc);

    ASSERT_TRUE(initialized.IsOk()) << initialized.GetMessage();
    auto noise = runtime.EffectTextures().Texture(duct::ui_runtime::UiTextureRole::NoiseAtlas);
    ASSERT_TRUE(noise.IsOk()) << noise.GetMessage();
    EXPECT_EQ(noise.Unwrap().textureId, textures[0].textureId);
    auto shadow = runtime.EffectTextures().Texture(duct::ui_runtime::UiTextureRole::ShadowAtlas);
    ASSERT_TRUE(shadow.IsOk()) << shadow.GetMessage();
    EXPECT_EQ(shadow.Unwrap().textureId, textures[1].textureId);

    auto noisePolicy = runtime.TexturePolicy().Role(duct::ui_runtime::UiTextureRole::NoiseAtlas);
    ASSERT_TRUE(noisePolicy.IsOk()) << noisePolicy.GetMessage();
    EXPECT_EQ(noisePolicy.Unwrap().availableSlots, 1u);
    auto shadowPolicy = runtime.TexturePolicy().Role(duct::ui_runtime::UiTextureRole::ShadowAtlas);
    ASSERT_TRUE(shadowPolicy.IsOk()) << shadowPolicy.GetMessage();
    EXPECT_EQ(shadowPolicy.Unwrap().availableSlots, 1u);

    auto draw = runtime.CreateDrawContext();
    ASSERT_TRUE(draw.IsOk()) << draw.GetMessage();
    EXPECT_EQ(draw.Unwrap().effectTextures, &runtime.EffectTextures());
}

TEST(EditorUiRuntime, EffectAvailabilityIsDerivedFromDescriptors) {
    ImGuiContextGuard guard;
    duct::imgui_backend::ImGuiFontRegistry fonts;
    ASSERT_TRUE(AddGraphiteFonts(fonts, guard.Get()).IsOk());
    const duct::ui_runtime::UiTextureRoleAvailabilityDesc claimedAvailability[]{
        duct::ui_runtime::UiTextureRoleAvailabilityDesc{
            .role = duct::ui_runtime::UiTextureRole::NoiseAtlas,
            .availableSlots = 1,
        },
        duct::ui_runtime::UiTextureRoleAvailabilityDesc{
            .role = duct::ui_runtime::UiTextureRole::ShadowAtlas,
            .availableSlots = 1,
        },
    };
    duct::ui_runtime::EditorUiRuntime runtime;
    duct::ui_runtime::EditorUiRuntimeDesc desc{};
    desc.fontResolver = &fonts;
    desc.iconAtlases = kGeneratedTestAtlases;
    desc.iconManifest = duct::ui_runtime::GeneratedEditorIconManifest();
    desc.texturePolicy.availability = claimedAvailability;
    desc.texturePolicy.availabilityCount = std::size(claimedAvailability);
    desc.dpiScale = 1.0F;

    auto initialized = runtime.Initialize(desc);

    ASSERT_TRUE(initialized.IsOk()) << initialized.GetMessage();
    auto noisePolicy = runtime.TexturePolicy().Role(duct::ui_runtime::UiTextureRole::NoiseAtlas);
    ASSERT_TRUE(noisePolicy.IsOk()) << noisePolicy.GetMessage();
    EXPECT_EQ(noisePolicy.Unwrap().availableSlots, 0u);
    auto shadowPolicy = runtime.TexturePolicy().Role(duct::ui_runtime::UiTextureRole::ShadowAtlas);
    ASSERT_TRUE(shadowPolicy.IsOk()) << shadowPolicy.GetMessage();
    EXPECT_EQ(shadowPolicy.Unwrap().availableSlots, 0u);
}

TEST(UiEffectTextureCatalog, RejectsInvalidEffectDescriptors) {
    duct::ui_runtime::UiEffectTextureCatalog catalog;
    const duct::ui_runtime::UiEffectTextureDesc badRole[]{
        duct::ui_runtime::UiEffectTextureDesc{
            .role = duct::ui_runtime::UiTextureRole::IconAtlas,
            .textureId = 1,
            .width = 8,
            .height = 8,
        },
    };
    auto result = catalog.Initialize(badRole, std::size(badRole));
    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError(), duct::ErrorCode::InvalidData);

    const duct::ui_runtime::UiEffectTextureDesc zeroTexture[]{
        duct::ui_runtime::UiEffectTextureDesc{
            .role = duct::ui_runtime::UiTextureRole::NoiseAtlas,
            .textureId = 0,
            .width = 8,
            .height = 8,
        },
    };
    result = catalog.Initialize(zeroTexture, std::size(zeroTexture));
    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError(), duct::ErrorCode::InvalidData);

    const duct::ui_runtime::UiEffectTextureDesc duplicate[]{
        duct::ui_runtime::UiEffectTextureDesc{
            .role = duct::ui_runtime::UiTextureRole::NoiseAtlas,
            .textureId = 1,
            .width = 8,
            .height = 8,
        },
        duct::ui_runtime::UiEffectTextureDesc{
            .role = duct::ui_runtime::UiTextureRole::NoiseAtlas,
            .textureId = 2,
            .width = 8,
            .height = 8,
        },
    };
    result = catalog.Initialize(duplicate, std::size(duplicate));
    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError(), duct::ErrorCode::InvalidData);
}

TEST(UiTexturePolicy, MaxTexturesZeroReturnsErr) {
    duct::ui_runtime::UiTexturePolicy policy;
    duct::ui_runtime::UiTexturePolicyDesc desc{};
    desc.maxTextures = 0;

    auto result = policy.Initialize(desc);

    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError(), duct::ErrorCode::InvalidData);
    EXPECT_NE(result.GetMessage().find("maxTextures"), std::string_view::npos);
}

TEST(UiTexturePolicy, RequiredPermanentRoleMissingAvailabilityReturnsErr) {
    const duct::ui_runtime::UiTextureRolePolicyDesc roles[]{
        duct::ui_runtime::UiTextureRolePolicyDesc{
            .role = duct::ui_runtime::UiTextureRole::NoiseAtlas,
            .textureClass = duct::ui_runtime::UiTextureClass::Permanent,
            .reservedSlots = 1,
            .required = true,
        },
    };
    duct::ui_runtime::UiTexturePolicy policy;
    duct::ui_runtime::UiTexturePolicyDesc desc{};
    desc.roles = roles;
    desc.roleCount = 1;

    auto result = policy.Initialize(desc);

    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError(), duct::ErrorCode::InvalidData);
    EXPECT_NE(result.GetMessage().find("required"), std::string_view::npos);
}

TEST(UiTexturePolicy, OptionalEffectRolesMayBeUnavailable) {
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

    auto result = policy.Initialize(desc);

    ASSERT_TRUE(result.IsOk()) << result.GetMessage();
    auto noise = policy.Role(duct::ui_runtime::UiTextureRole::NoiseAtlas);
    ASSERT_TRUE(noise.IsOk()) << noise.GetMessage();
    EXPECT_FALSE(noise.Unwrap().required);
    EXPECT_EQ(noise.Unwrap().availableSlots, 0u);
    auto shadow = policy.Role(duct::ui_runtime::UiTextureRole::ShadowAtlas);
    ASSERT_TRUE(shadow.IsOk()) << shadow.GetMessage();
    EXPECT_FALSE(shadow.Unwrap().required);
    EXPECT_EQ(shadow.Unwrap().availableSlots, 0u);
}

TEST(UiTexturePolicy, OutOfRangeRoleQueryReturnsErr) {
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
    ASSERT_TRUE(policy.Initialize(desc).IsOk());

    auto result = policy.Role(static_cast<duct::ui_runtime::UiTextureRole>(255));

    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError(), duct::ErrorCode::InvalidData);
}

TEST(UiTexturePolicy, DuplicateRoleReturnsErr) {
    const duct::ui_runtime::UiTextureRolePolicyDesc roles[]{
        duct::ui_runtime::UiTextureRolePolicyDesc{
            .role = duct::ui_runtime::UiTextureRole::IconAtlas,
            .textureClass = duct::ui_runtime::UiTextureClass::Permanent,
            .reservedSlots = 1,
            .required = true,
        },
        duct::ui_runtime::UiTextureRolePolicyDesc{
            .role = duct::ui_runtime::UiTextureRole::IconAtlas,
            .textureClass = duct::ui_runtime::UiTextureClass::Permanent,
            .reservedSlots = 1,
            .required = false,
        },
    };
    duct::ui_runtime::UiTexturePolicy policy;
    duct::ui_runtime::UiTexturePolicyDesc desc{};
    desc.roles = roles;
    desc.roleCount = 2;

    auto result = policy.Initialize(desc);

    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError(), duct::ErrorCode::InvalidData);
    EXPECT_NE(result.GetMessage().find("duplicate"), std::string_view::npos);
}

TEST(UiTexturePolicy, DuplicateAvailabilityReturnsErr) {
    const duct::ui_runtime::UiTextureRoleAvailabilityDesc availability[]{
        duct::ui_runtime::UiTextureRoleAvailabilityDesc{
            .role = duct::ui_runtime::UiTextureRole::IconAtlas,
            .availableSlots = 1,
        },
        duct::ui_runtime::UiTextureRoleAvailabilityDesc{
            .role = duct::ui_runtime::UiTextureRole::IconAtlas,
            .availableSlots = 1,
        },
    };
    duct::ui_runtime::UiTexturePolicy policy;
    duct::ui_runtime::UiTexturePolicyDesc desc{};
    desc.availability = availability;
    desc.availabilityCount = 2;

    auto result = policy.Initialize(desc);

    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError(), duct::ErrorCode::InvalidData);
    EXPECT_NE(result.GetMessage().find("duplicate"), std::string_view::npos);
}

TEST(UiTexturePolicy, ReservedSlotsOverBudgetReturnsErr) {
    const duct::ui_runtime::UiTextureRolePolicyDesc roles[]{
        duct::ui_runtime::UiTextureRolePolicyDesc{
            .role = duct::ui_runtime::UiTextureRole::IconAtlas,
            .textureClass = duct::ui_runtime::UiTextureClass::Permanent,
            .reservedSlots = 2,
            .required = true,
        },
        duct::ui_runtime::UiTextureRolePolicyDesc{
            .role = duct::ui_runtime::UiTextureRole::NoiseAtlas,
            .textureClass = duct::ui_runtime::UiTextureClass::Permanent,
            .reservedSlots = 2,
            .required = false,
        },
    };
    duct::ui_runtime::UiTexturePolicy policy;
    duct::ui_runtime::UiTexturePolicyDesc desc{};
    desc.maxTextures = 3;
    desc.roles = roles;
    desc.roleCount = 2;

    auto result = policy.Initialize(desc);

    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError(), duct::ErrorCode::InvalidData);
    EXPECT_NE(result.GetMessage().find("reserved"), std::string_view::npos);
}

TEST(UiIconRegistry, MissingManifestReturnsErr) {
    duct::ui_runtime::UiIconRegistry icons;

    auto result = icons.ApplyAtlas(kTestAtlas, duct::ui_runtime::UiIconManifestDesc{});

    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError(), duct::ErrorCode::InvalidData);
    EXPECT_NE(result.GetMessage().find("manifest"), std::string_view::npos);
}

TEST(UiIconRegistry, DuplicateManifestRoleReturnsErr) {
    if constexpr (duct::imgui_theme::kEditorIconRoleCount < 2) {
        GTEST_SKIP() << "Duplicate role validation requires at least two icon roles.";
    } else {
        auto entries = duct::ui_runtime::kGeneratedEditorIconManifestEntries;
        entries[1].role = entries[0].role;
        const duct::ui_runtime::UiIconManifestDesc manifest{
            .entries = entries.data(),
            .entryCount = entries.size(),
            .atlasCount = 1,
        };
        duct::ui_runtime::UiIconRegistry icons;

        auto result = icons.ApplyAtlas(kTestAtlas, manifest);

        ASSERT_TRUE(result.IsErr());
        EXPECT_EQ(result.GetError(), duct::ErrorCode::InvalidData);
        EXPECT_NE(result.GetMessage().find("duplicate"), std::string_view::npos);
    }
}

TEST(UiIconRegistry, ManifestRectOutOfBoundsReturnsErr) {
    auto entries = duct::ui_runtime::kGeneratedEditorIconManifestEntries;
    entries[0].rect.x = kTestAtlas.width;
    const duct::ui_runtime::UiIconManifestDesc manifest{
        .entries = entries.data(),
        .entryCount = entries.size(),
        .atlasCount = 1,
    };
    duct::ui_runtime::UiIconRegistry icons;

    auto result = icons.ApplyAtlas(kTestAtlas, manifest);

    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError(), duct::ErrorCode::InvalidData);
    EXPECT_NE(result.GetMessage().find("bounds"), std::string_view::npos);
}
