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
        return Result<void>::Err(ErrorCode::InvalidState, "EditorUiRuntime already initialized",
                                 duct::ErrorSubsystem::Editor);
    }
    if (desc.fontResolver == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidData, "EditorUiRuntime requires a font resolver",
                                 duct::ErrorSubsystem::Editor);
    }
    auto scaleValid = ValidateUiScaleEnvironment(desc.scale);
    if (scaleValid.IsErr()) {
        return duct::PropagateError(std::move(scaleValid).TakeError(),
                                    "EditorUiRuntime scale environment");
    }

    fontResolver_ = desc.fontResolver;
    scale_ = desc.scale;

    auto source = ui_theme::MakeThemeSource(desc.themeId);
    if (source.IsErr()) {
        return duct::PropagateError(std::move(source).TakeError(), "EditorUiRuntime theme source");
    }

    auto runtime = ui_theme::ResolveThemeTokens(source.Unwrap(), *desc.fontResolver,
                                                desc.scale.userScale, desc.scale.framebufferScale);
    if (runtime.IsErr()) {
        return duct::PropagateError(std::move(runtime).TakeError(),
                                    "EditorUiRuntime theme resolve");
    }

    const auto& tokens = runtime.Unwrap();
    auto storeResult = themeStore_.Apply(tokens);
    if (storeResult.IsErr()) {
        return duct::PropagateError(std::move(storeResult).TakeError(),
                                    "EditorUiRuntime theme store");
    }

    auto iconResult = iconRegistry_.ApplyAtlases(desc.iconAtlases, desc.iconManifest);
    if (iconResult.IsErr()) {
        return duct::PropagateError(std::move(iconResult).TakeError(),
                                    "EditorUiRuntime icon registry");
    }

    if (desc.texturePolicy.availability == nullptr && desc.texturePolicy.availabilityCount != 0) {
        return Result<void>::Err(
            ErrorCode::InvalidData,
            "EditorUiRuntime texture policy availabilityCount requires descriptors",
            duct::ErrorSubsystem::Editor);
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
    UiTexturePolicyDesc texturePolicyDesc = desc.texturePolicy;
    texturePolicyDesc.availability = availability.data();
    texturePolicyDesc.availabilityCount = availability.size();
    auto policyResult = texturePolicy_.Initialize(texturePolicyDesc);
    if (policyResult.IsErr()) {
        return duct::PropagateError(std::move(policyResult).TakeError(),
                                    "EditorUiRuntime texture policy");
    }

    initialized_ = true;
    return Result<void>::Ok();
}

void EditorUiRuntime::Reset() noexcept {
    initialized_ = false;
    themeStore_.Reset();
    iconRegistry_ = UiIconRegistry{};
    texturePolicy_ = UiTexturePolicy{};
    fontResolver_ = nullptr;
    scale_ = {};
}

auto EditorUiRuntime::IsInitialized() const noexcept -> bool {
    return initialized_;
}

auto EditorUiRuntime::ThemeStore() noexcept -> ui_theme::UiThemeRuntimeStore& {
    return themeStore_;
}

auto EditorUiRuntime::ThemeStore() const noexcept -> const ui_theme::UiThemeRuntimeStore& {
    return themeStore_;
}

auto EditorUiRuntime::IconRegistry() const noexcept -> const UiIconRegistry& {
    return iconRegistry_;
}

auto EditorUiRuntime::TexturePolicy() const noexcept -> const UiTexturePolicy& {
    return texturePolicy_;
}

auto EditorUiRuntime::CreateDrawContext() const -> Result<UiDrawContext> {
    if (!initialized_) {
        return Result<UiDrawContext>::Err(
            ErrorCode::NotInitialized,
            "EditorUiRuntime draw context requested before initialization",
            duct::ErrorSubsystem::Editor);
    }
    return Result<UiDrawContext>::Ok(UiDrawContext{
        .theme = &themeStore_,
        .icons = &iconRegistry_,
        .texturePolicy = &texturePolicy_,
        .scale = scale_,
    });
}

auto EditorUiRuntime::ReapplyTheme(const ui_theme::UiThemeSourceTokens& src) -> Result<void> {
    if (!initialized_) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "EditorUiRuntime::ReapplyTheme requires prior Initialize",
                                 duct::ErrorSubsystem::Editor);
    }
    if (fontResolver_ == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "EditorUiRuntime::ReapplyTheme requires a font resolver",
                                 duct::ErrorSubsystem::Editor);
    }

    auto runtime = ui_theme::ResolveThemeTokens(src, *fontResolver_, scale_.userScale,
                                                scale_.framebufferScale);
    if (runtime.IsErr()) {
        return duct::PropagateError(std::move(runtime).TakeError(),
                                    "EditorUiRuntime::ReapplyTheme resolve");
    }

    const auto& tokens = runtime.Unwrap();
    auto storeResult = themeStore_.Apply(tokens);
    if (storeResult.IsErr()) {
        return duct::PropagateError(std::move(storeResult).TakeError(),
                                    "EditorUiRuntime::ReapplyTheme store");
    }

    return Result<void>::Ok();
}

} // namespace duct::ui_runtime
