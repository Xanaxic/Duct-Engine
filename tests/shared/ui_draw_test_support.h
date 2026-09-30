#pragma once

#include "tests/shared/font_resolver_test_support.h"

#include "engine/core/error/result_macros.h"
#include "engine/ui/ui_runtime/generated/editor_icon_manifest.generated.h"
#include "engine/ui/ui_runtime/ui_draw_context.h"
#include "engine/ui/ui_runtime/ui_icon_registry.h"
#include "engine/ui/ui_runtime/ui_texture_policy.h"

#include <array>
#include <cstdint>

namespace duct::tests::ui_draw {

inline constexpr std::uint64_t kDefaultTextureHandleBase = 0x0000000200000001ULL;

constexpr auto MakeIconAtlases(std::uint64_t textureHandleBase = kDefaultTextureHandleBase) {
    std::array<ui_runtime::IconAtlasDesc, ui_runtime::kGeneratedEditorIconAtlasLayouts.size()>
        atlases{};
    for (std::size_t index = 0; index < atlases.size(); ++index) {
        const auto& layout = ui_runtime::kGeneratedEditorIconAtlasLayouts[index];
        atlases[index] = {.texture = ui_runtime::UiTextureHandle::Unpack(textureHandleBase + index),
                          .width = layout.width,
                          .height = layout.height};
    }
    return atlases;
}

struct Setup {
    float themeUserScale = 1.0F;
    float themeFramebufferScale = 1.0F;
    std::uint64_t textureHandleBase = kDefaultTextureHandleBase;
    // Some contracts deliberately supply a draw scale different from the theme's scale.
    ui_runtime::ScaleEnvironment drawScale{};
};

struct Context {
    duct::ui_theme::RuntimeStore theme;
    ui_runtime::IconRegistry icons;
    ui_runtime::TexturePolicy texturePolicy;
    ui_runtime::UiDrawContext ui;

    [[nodiscard]] auto Initialize(const Setup& setup = {}) -> Result<void> {
        tests::ui_theme::FontResolver fonts;
        DUCT_TRY_ASSIGN(auto source,
                        duct::ui_theme::MakeThemeSource(duct::ui_theme::ThemeId::EditorGraphite));
        DUCT_TRY_ASSIGN(auto tokens,
                        duct::ui_theme::ResolveThemeTokens(source, fonts, setup.themeUserScale,
                                                           setup.themeFramebufferScale));
        DUCT_TRY(theme.Apply(tokens));
        const auto atlases = MakeIconAtlases(setup.textureHandleBase);
        DUCT_TRY(icons.ApplyAtlases(atlases, ui_runtime::GeneratedEditorIconManifest()));
        const ui_runtime::TextureRoleAvailabilityDesc availability{
            .role = ui_runtime::TextureRole::IconAtlas, .availableSlots = 1};
        DUCT_TRY(texturePolicy.Initialize({.availability = &availability, .availabilityCount = 1}));
        ui = {.theme = &theme,
              .icons = &icons,
              .texturePolicy = &texturePolicy,
              .scale = setup.drawScale};
        return Result<void>::Ok();
    }
};

} // namespace duct::tests::ui_draw
