#include "editor_product_ui_backend.h"

#include "engine/application/engine_context.h"
#include "engine/core/error/error_code.h"
#include "engine/core/io/vfs.h"
#include "engine/platform/window.h"
#include "engine/rendering/rhi/rhi_device.h"
#include "engine/rendering/rhi/rhi_swapchain.h"
#include "engine/ui/imgui_backend/imgui_font_assets.h"
#include "engine/ui/ui_runtime/generated/editor_icon_manifest.generated.h"

#include <string>
#include <utility>

namespace duct::editor {

namespace {

[[nodiscard]] auto Prefix(std::string_view ownerName, std::string_view label) -> std::string {
    std::string out{ownerName};
    out += " ";
    out += label;
    return out;
}

} // namespace

auto InitializeEditorProductUiBackend(imgui_backend::ImGuiBackend& imgui,
                                      app::EngineContext& engine, std::uint32_t framesInFlight,
                                      std::string_view shaderDir, std::string_view ownerName)
    -> Result<EditorProductUiBackendInitResult> {
    if (engine.window == nullptr || engine.rhiDevice == nullptr || engine.vfs == nullptr) {
        return Result<EditorProductUiBackendInitResult>::Err(
            ErrorCode::InvalidData,
            Prefix(ownerName, "requires window, RHI device, and VFS services"));
    }

    if (framesInFlight == 0) {
        return Result<EditorProductUiBackendInitResult>::Err(
            ErrorCode::InvalidData, Prefix(ownerName, "has zero framesInFlight"));
    }

    auto swapchainResult = engine.rhiDevice->GetSwapchain();
    if (swapchainResult.IsErr()) {
        return Result<EditorProductUiBackendInitResult>::Err(
            swapchainResult.GetError(),
            Prefix(ownerName, "ImGui init: ") + std::string(swapchainResult.GetMessage()));
    }
    const auto& swapchain = swapchainResult.Unwrap().get();

    auto dpiScale = engine.window->GetDisplayScale();
    if (dpiScale.IsErr()) {
        return Result<EditorProductUiBackendInitResult>::Err(
            dpiScale.GetError(),
            Prefix(ownerName, "dpi scale: ") + std::string(dpiScale.GetMessage()));
    }

    auto fontAssets = imgui_backend::BuildDuctGraphiteFontAssets(*engine.vfs, dpiScale.Unwrap());
    if (fontAssets.IsErr()) {
        return Result<EditorProductUiBackendInitResult>::Err(fontAssets.GetError(),
                                                             std::string(fontAssets.GetMessage()));
    }

    imgui_backend::ImGuiBackendDesc desc;
    desc.device = engine.rhiDevice;
    desc.shaderDir = std::string{shaderDir};

    desc.iconAtlasPaths.reserve(ui_runtime::kGeneratedEditorIconAtlasLayouts.size());
    for (const auto& layout : ui_runtime::kGeneratedEditorIconAtlasLayouts) {
        auto iconPath = engine.vfs->Resolve(layout.virtualPath);
        if (iconPath.IsErr()) {
            return Result<EditorProductUiBackendInitResult>::Err(
                iconPath.GetError(),
                Prefix(ownerName, "icon atlas: ") + std::string(iconPath.GetMessage()));
        }
        desc.iconAtlasPaths.push_back(iconPath.Unwrap().string());
    }

    auto noisePath = engine.vfs->Resolve(kEditorDguiNoiseAtlasVirtualPath);
    if (noisePath.IsErr()) {
        return Result<EditorProductUiBackendInitResult>::Err(
            noisePath.GetError(),
            Prefix(ownerName, "noise atlas: ") + std::string(noisePath.GetMessage()));
    }
    desc.noiseAtlasPath = noisePath.Unwrap().string();

    auto shadowPath = engine.vfs->Resolve(kEditorDguiShadowAtlasVirtualPath);
    if (shadowPath.IsErr()) {
        return Result<EditorProductUiBackendInitResult>::Err(
            shadowPath.GetError(),
            Prefix(ownerName, "shadow atlas: ") + std::string(shadowPath.GetMessage()));
    }
    desc.shadowAtlasPath = shadowPath.Unwrap().string();

    desc.fontAssets = std::move(fontAssets).Unwrap();
    desc.colorFormat = swapchain.GetFormat();
    desc.framesInFlight = framesInFlight;
    desc.textureBudget.maxTextures = kEditorDguiMaxUiTextures;

    auto initResult = imgui.Initialize(desc);
    if (initResult.IsErr()) {
        return Result<EditorProductUiBackendInitResult>::Err(initResult.GetError(),
                                                             std::string(initResult.GetMessage()));
    }

    auto iconInfoResult = imgui.GetIconAtlasInfos();
    if (iconInfoResult.IsErr()) {
        imgui.Shutdown();
        return Result<EditorProductUiBackendInitResult>::Err(
            iconInfoResult.GetError(),
            Prefix(ownerName, "icon atlas info: ") + std::string(iconInfoResult.GetMessage()));
    }

    auto noiseInfoResult = imgui.GetNoiseAtlasInfo();
    if (noiseInfoResult.IsErr()) {
        imgui.Shutdown();
        return Result<EditorProductUiBackendInitResult>::Err(
            noiseInfoResult.GetError(),
            Prefix(ownerName, "noise atlas info: ") + std::string(noiseInfoResult.GetMessage()));
    }

    auto shadowInfoResult = imgui.GetShadowAtlasInfo();
    if (shadowInfoResult.IsErr()) {
        imgui.Shutdown();
        return Result<EditorProductUiBackendInitResult>::Err(
            shadowInfoResult.GetError(),
            Prefix(ownerName, "shadow atlas info: ") + std::string(shadowInfoResult.GetMessage()));
    }

    auto effectResult =
        BuildEditorUiEffectTextures(noiseInfoResult.Unwrap(), shadowInfoResult.Unwrap());
    if (effectResult.IsErr()) {
        imgui.Shutdown();
        return Result<EditorProductUiBackendInitResult>::Err(
            effectResult.GetError(),
            Prefix(ownerName, "effect textures: ") + std::string(effectResult.GetMessage()));
    }

    auto effectTextures = effectResult.Unwrap();
    auto iconInfos = std::move(iconInfoResult).Unwrap();
    std::vector<ui_runtime::UiIconAtlasDesc> iconAtlases;
    iconAtlases.reserve(iconInfos.size());
    for (const auto& info : iconInfos) {
        iconAtlases.push_back(ui_runtime::UiIconAtlasDesc{
            .textureId = info.textureId.Pack(),
            .width = info.width,
            .height = info.height,
        });
    }
    return Result<EditorProductUiBackendInitResult>::Ok(EditorProductUiBackendInitResult{
        .iconAtlases = std::move(iconAtlases),
        .effectTextures = effectTextures,
        .effectTextureCount = effectTextures.size(),
        .texturePolicy = BuildEditorUiTexturePolicyDesc(),
        .dpiScale = dpiScale.Unwrap(),
        .framesInFlight = framesInFlight,
    });
}

} // namespace duct::editor
