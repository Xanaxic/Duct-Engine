#include "engine/ui/ui_runtime/ui_runtime.h"

#include "engine/core/error/error_code.h"

#include <string>
#include <vector>

namespace duct::ui_runtime {

namespace {

void UpsertAvailability(std::vector<TextureRoleAvailabilityDesc>& availability, TextureRole role,
                        std::uint32_t availableSlots) {
    for (TextureRoleAvailabilityDesc& existing : availability) {
        if (existing.role == role) {
            existing.availableSlots = availableSlots;
            return;
        }
    }
    availability.push_back(TextureRoleAvailabilityDesc{
        .role = role,
        .availableSlots = availableSlots,
    });
}

} // namespace

auto Runtime::Initialize(const RuntimeDesc& desc) -> Result<void> {
    if (initialized_) {
        return Result<void>::Err(ErrorCode::InvalidState, "EditorUiRuntime already initialized",
                                 duct::ErrorSubsystem::Editor);
    }
    if (desc.fontResolver == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidData, "EditorUiRuntime requires a font resolver",
                                 duct::ErrorSubsystem::Editor);
    }
    auto scaleValid = ValidateScaleEnvironment(desc.scale);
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
    std::vector<TextureRoleAvailabilityDesc> availability;
    availability.reserve(desc.texturePolicy.availabilityCount + 1);
    if (desc.texturePolicy.availability != nullptr) {
        for (std::size_t i = 0; i < desc.texturePolicy.availabilityCount; ++i) {
            availability.push_back(desc.texturePolicy.availability[i]);
        }
    }
    UpsertAvailability(availability, TextureRole::IconAtlas,
                       static_cast<std::uint32_t>(desc.iconAtlases.size()));
    TexturePolicyDesc texturePolicyDesc = desc.texturePolicy;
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

void Runtime::Reset() noexcept {
    initialized_ = false;
    themeStore_.Reset();
    iconRegistry_ = ui_runtime::IconRegistry{};
    texturePolicy_ = ui_runtime::TexturePolicy{};
    fontResolver_ = nullptr;
    scale_ = {};
}

auto Runtime::IsInitialized() const noexcept -> bool {
    return initialized_;
}

auto Runtime::ThemeStore() noexcept -> ui_theme::RuntimeStore& {
    return themeStore_;
}

auto Runtime::ThemeStore() const noexcept -> const ui_theme::RuntimeStore& {
    return themeStore_;
}

auto Runtime::IconRegistry() const noexcept -> const ui_runtime::IconRegistry& {
    return iconRegistry_;
}

auto Runtime::TexturePolicy() const noexcept -> const ui_runtime::TexturePolicy& {
    return texturePolicy_;
}

auto Runtime::CreateDrawContext() const -> Result<UiDrawContext> {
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

auto Runtime::ReapplyTheme(const ui_theme::SourceTokens& src) -> Result<void> {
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
