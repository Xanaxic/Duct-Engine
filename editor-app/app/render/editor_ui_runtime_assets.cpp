#include "editor_ui_runtime_assets.h"

#include "engine/core/error/error_code.h"

#include <string>
#include <string_view>

namespace duct::editor {

namespace {

[[nodiscard]] auto BuildEffectTextureDesc(ui_runtime::UiTextureRole role, std::string_view label,
                                          const imgui_backend::ImGuiEffectTextureInfo& info)
    -> Result<ui_runtime::UiEffectTextureDesc> {
    if (!info.textureId.IsValid()) {
        return Result<ui_runtime::UiEffectTextureDesc>::Err(
            ErrorCode::InvalidData, "Editor " + std::string(label) + " texture id is invalid");
    }
    if (info.width == 0 || info.height == 0) {
        return Result<ui_runtime::UiEffectTextureDesc>::Err(
            ErrorCode::InvalidData, "Editor " + std::string(label) + " texture size is empty");
    }
    return Result<ui_runtime::UiEffectTextureDesc>::Ok(ui_runtime::UiEffectTextureDesc{
        .role = role,
        .textureId = info.textureId.Pack(),
        .width = info.width,
        .height = info.height,
    });
}

} // namespace

auto BuildEditorUiEffectTextures(const imgui_backend::ImGuiEffectTextureInfo& noiseAtlas,
                                 const imgui_backend::ImGuiEffectTextureInfo& shadowAtlas)
    -> Result<EditorUiEffectTextureArray> {
    auto noise =
        BuildEffectTextureDesc(ui_runtime::UiTextureRole::NoiseAtlas, "noise atlas", noiseAtlas);
    if (noise.IsErr()) {
        return Result<EditorUiEffectTextureArray>::Err(noise.GetError(),
                                                       std::string(noise.GetMessage()));
    }
    auto shadow =
        BuildEffectTextureDesc(ui_runtime::UiTextureRole::ShadowAtlas, "shadow atlas", shadowAtlas);
    if (shadow.IsErr()) {
        return Result<EditorUiEffectTextureArray>::Err(shadow.GetError(),
                                                       std::string(shadow.GetMessage()));
    }

    return Result<EditorUiEffectTextureArray>::Ok(EditorUiEffectTextureArray{
        noise.Unwrap(),
        shadow.Unwrap(),
    });
}

auto BuildEditorUiTexturePolicyDesc() noexcept -> ui_runtime::UiTexturePolicyDesc {
    ui_runtime::UiTexturePolicyDesc desc{};
    desc.maxTextures = kEditorDguiMaxUiTextures;
    return desc;
}

} // namespace duct::editor
