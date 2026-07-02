#pragma once

#include "engine/core/error/result.h"
#include "engine/ui/imgui_backend/imgui_backend.h"
#include "engine/ui/ui_runtime/ui_texture_policy.h"

#include <array>
#include <cstdint>

namespace duct::editor {

inline constexpr const char* kEditorDguiNoiseAtlasVirtualPath =
    "/engine/ui/effects/duct_noise_atlas.png";
inline constexpr const char* kEditorDguiShadowAtlasVirtualPath =
    "/engine/ui/effects/duct_shadow_atlas.png";

// Product editor DGUI texture registry ceiling. Covers permanent font/icon/noise/shadow
// atlases, the viewport texture, and room for later thumbnail/session slots.
inline constexpr std::uint32_t kEditorDguiMaxUiTextures = 16;

using EditorUiEffectTextureArray = std::array<ui_runtime::UiEffectTextureDesc, 2>;

[[nodiscard]] auto
BuildEditorUiEffectTextures(const imgui_backend::ImGuiEffectTextureInfo& noiseAtlas,
                            const imgui_backend::ImGuiEffectTextureInfo& shadowAtlas)
    -> Result<EditorUiEffectTextureArray>;

[[nodiscard]] auto BuildEditorUiTexturePolicyDesc() noexcept -> ui_runtime::UiTexturePolicyDesc;

} // namespace duct::editor
