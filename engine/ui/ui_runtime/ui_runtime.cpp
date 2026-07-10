#include "engine/ui/ui_runtime/ui_runtime.h"

#include "engine/core/error/error_code.h"

#include <string>
#include <vector>

namespace duct::ui_runtime {

namespace {

void UpsertAvailability(std::vector<UiTextureRoleAvailabilityDesc>& availability,
                        UiTextureRole role, std::uint32_t availableSlots) {
    for (UiTextureRoleAvailabilityDesc& existing : availability) {
        if (existing.role == role) {
            existing.availableSlots = availableSlots;
            return;
        }
    }
    availability.push_back(UiTextureRoleAvailabilityDesc{
        .role = role,
        .availableSlots = availableSlots,
    });
}

} // namespace

auto EditorUiRuntime::Initialize(const EditorUiRuntimeDesc& desc) -> Result<void> {
    if (initialized_) {
        return Result<void>::Err(ErrorCode::InvalidData, "EditorUiRuntime already initialized");
    }
    if (desc.fontResolver == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "EditorUiRuntime requires a font resolver");
    }
    if (desc.dpiScale <= 0.0F || desc.dpiScale > 8.0F) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "EditorUiRuntime dpiScale out of range (0,8]");
    }

    fontResolver_ = desc.fontResolver;
    dpiScale_ = desc.dpiScale;

    auto source = imgui_theme::MakeThemeSource(desc.themeId);
    if (source.IsErr()) {
        return Result<void>::Err(source.GetError(), "EditorUiRuntime theme source: " +
                                                        std::string(source.GetMessage()));
    }

    auto runtime =
        imgui_theme::ResolveThemeTokens(source.Unwrap(), *desc.fontResolver, desc.dpiScale);
    if (runtime.IsErr()) {
        return Result<void>::Err(runtime.GetError(), "EditorUiRuntime theme resolve: " +
                                                         std::string(runtime.GetMessage()));
    }

    const auto& tokens = runtime.Unwrap();
    auto styleResult = imgui_theme::ApplyThemeToImGuiStyle(tokens);
    if (styleResult.IsErr()) {
        return Result<void>::Err(styleResult.GetError(), "EditorUiRuntime theme style: " +
                                                             std::string(styleResult.GetMessage()));
    }

    auto storeResult = themeStore_.Apply(tokens);
    if (storeResult.IsErr()) {
        return Result<void>::Err(storeResult.GetError(), "EditorUiRuntime theme store: " +
                                                             std::string(storeResult.GetMessage()));
    }

    auto iconResult = iconRegistry_.ApplyAtlases(desc.iconAtlases, desc.iconManifest);
    if (iconResult.IsErr()) {
        return Result<void>::Err(iconResult.GetError(), "EditorUiRuntime icon registry: " +
                                                            std::string(iconResult.GetMessage()));
    }

    auto effectResult = effectTextures_.Initialize(desc.effectTextures, desc.effectTextureCount);
    if (effectResult.IsErr()) {
        return Result<void>::Err(effectResult.GetError(),
                                 "EditorUiRuntime effect textures: " +
                                     std::string(effectResult.GetMessage()));
    }

    if (desc.texturePolicy.availability == nullptr && desc.texturePolicy.availabilityCount != 0) {
        return Result<void>::Err(
            ErrorCode::InvalidData,
            "EditorUiRuntime texture policy availabilityCount requires descriptors");
    }
    std::vector<UiTextureRoleAvailabilityDesc> availability;
    availability.reserve(desc.texturePolicy.availabilityCount + 1);
    if (desc.texturePolicy.availability != nullptr) {
        for (std::size_t i = 0; i < desc.texturePolicy.availabilityCount; ++i) {
            availability.push_back(desc.texturePolicy.availability[i]);
        }
    }
    UpsertAvailability(availability, UiTextureRole::IconAtlas,
                       static_cast<std::uint32_t>(desc.iconAtlases.size()));
    UpsertAvailability(availability, UiTextureRole::NoiseAtlas,
                       effectTextures_.HasTexture(UiTextureRole::NoiseAtlas) ? 1U : 0U);
    UpsertAvailability(availability, UiTextureRole::ShadowAtlas,
                       effectTextures_.HasTexture(UiTextureRole::ShadowAtlas) ? 1U : 0U);

    UiTexturePolicyDesc texturePolicyDesc = desc.texturePolicy;
    texturePolicyDesc.availability = availability.data();
    texturePolicyDesc.availabilityCount = availability.size();
    auto policyResult = texturePolicy_.Initialize(texturePolicyDesc);
    if (policyResult.IsErr()) {
        return Result<void>::Err(policyResult.GetError(),
                                 "EditorUiRuntime texture policy: " +
                                     std::string(policyResult.GetMessage()));
    }

    initialized_ = true;
    return Result<void>::Ok();
}

void EditorUiRuntime::Reset() noexcept {
    initialized_ = false;
    themeStore_.Reset();
    iconRegistry_ = UiIconRegistry{};
    texturePolicy_ = UiTexturePolicy{};
    effectTextures_ = UiEffectTextureCatalog{};
    fontResolver_ = nullptr;
    dpiScale_ = 1.0F;
}

auto EditorUiRuntime::IsInitialized() const noexcept -> bool {
    return initialized_;
}

auto EditorUiRuntime::ThemeStore() noexcept -> imgui_theme::EditorThemeRuntimeStore& {
    return themeStore_;
}

auto EditorUiRuntime::ThemeStore() const noexcept -> const imgui_theme::EditorThemeRuntimeStore& {
    return themeStore_;
}

auto EditorUiRuntime::IconRegistry() const noexcept -> const UiIconRegistry& {
    return iconRegistry_;
}

auto EditorUiRuntime::TexturePolicy() const noexcept -> const UiTexturePolicy& {
    return texturePolicy_;
}

auto EditorUiRuntime::EffectTextures() const noexcept -> const UiEffectTextureCatalog& {
    return effectTextures_;
}

auto EditorUiRuntime::CreateDrawContext() const -> Result<UiDrawContext> {
    if (!initialized_) {
        return Result<UiDrawContext>::Err(
            ErrorCode::InvalidData, "EditorUiRuntime draw context requested before initialization");
    }
    return Result<UiDrawContext>::Ok(UiDrawContext{
        .theme = &themeStore_,
        .icons = &iconRegistry_,
        .texturePolicy = &texturePolicy_,
        .effectTextures = &effectTextures_,
    });
}

auto EditorUiRuntime::ReapplyTheme(const imgui_theme::EditorThemeSourceTokens& src)
    -> Result<void> {
    if (!initialized_) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "EditorUiRuntime::ReapplyTheme requires prior Initialize");
    }
    if (fontResolver_ == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "EditorUiRuntime::ReapplyTheme requires a font resolver");
    }

    auto runtime = imgui_theme::ResolveThemeTokens(src, *fontResolver_, dpiScale_);
    if (runtime.IsErr()) {
        return Result<void>::Err(runtime.GetError(), "EditorUiRuntime::ReapplyTheme resolve: " +
                                                         std::string(runtime.GetMessage()));
    }

    const auto& tokens = runtime.Unwrap();
    auto styleResult = imgui_theme::ApplyThemeToImGuiStyle(tokens);
    if (styleResult.IsErr()) {
        return Result<void>::Err(styleResult.GetError(), "EditorUiRuntime::ReapplyTheme style: " +
                                                             std::string(styleResult.GetMessage()));
    }

    auto storeResult = themeStore_.Apply(tokens);
    if (storeResult.IsErr()) {
        return Result<void>::Err(storeResult.GetError(), "EditorUiRuntime::ReapplyTheme store: " +
                                                             std::string(storeResult.GetMessage()));
    }

    return Result<void>::Ok();
}

} // namespace duct::ui_runtime
