#include "editor_product_ui_backend.h"

#include "engine/application/engine_context.h"
#include "engine/core/error/error_code.h"
#include "engine/core/io/vfs.h"
#include "engine/platform/window.h"
#include "engine/rendering/rhi/rhi_device.h"
#include "engine/ui/imgui_backend/imgui_font_assets.h"
#include "engine/ui/ui_runtime/generated/editor_icon_manifest.generated.h"

#include <cmath>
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

auto ConfigureEditorProductMultiViewportBackend(imgui_backend::ImGuiBackendDesc& backendDesc,
                                                const app::EngineContext& engine,
                                                const EditorProductUiBackendOptions& options)
    -> Result<void> {
    backendDesc.multiViewportPolicy = options.multiViewportPolicy;
    if (options.multiViewportPolicy == imgui_backend::MultiViewportPolicy::Disabled) {
        return Result<void>::Ok();
    }
    if (options.multiViewportPolicy != imgui_backend::MultiViewportPolicy::Required) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "Editor product UI multi-viewport policy is invalid",
                                 ErrorSubsystem::Editor);
    }
    if (engine.platform == nullptr || engine.window == nullptr || engine.rhiDevice == nullptr ||
        !engine.primaryPresentationTarget.IsValid()) {
        return Result<void>::Err(
            ErrorCode::NotInitialized,
            "Required Editor product multi-viewport needs Platform, primary Window, RHI device "
            "and primary presentation target",
            ErrorSubsystem::Editor);
    }
    if (options.multiViewportBudget.maxManagedAuxiliaryWindows == 0 ||
        options.multiViewportBudget.maxQueuedFaults == 0) {
        return Result<void>::Err(
            ErrorCode::InvalidData,
            "Required Editor product multi-viewport budgets must both be non-zero",
            ErrorSubsystem::Editor);
    }
    auto surfaceIntent =
        imgui_backend::ResolveRequiredMultiViewportSurfaceIntent(engine.rhiDevice->GetBackend());
    if (surfaceIntent.IsErr()) {
        return Result<void>::Err(std::move(surfaceIntent).TakeError());
    }

    backendDesc.platform = engine.platform;
    backendDesc.primaryWindow = engine.window;
    backendDesc.primaryPresentationTarget = engine.primaryPresentationTarget;
    backendDesc.supplementalWindowSurfaceIntent = surfaceIntent.Unwrap();
    backendDesc.supplementalPresentMode = options.supplementalPresentMode;
    backendDesc.multiViewportBudget = options.multiViewportBudget;
    return Result<void>::Ok();
}

auto InitializeEditorProductUiBackend(imgui_backend::ImGuiBackend& imgui,
                                      app::EngineContext& engine, std::uint32_t framesInFlight,
                                      std::string_view shaderDir, std::string_view ownerName,
                                      const EditorProductUiBackendOptions& options,
                                      float dpiScaleOverride)
    -> Result<EditorProductUiBackendInitResult> {
    if (engine.window == nullptr || engine.rhiDevice == nullptr || engine.vfs == nullptr) {
        return Result<EditorProductUiBackendInitResult>::Err(
            ErrorCode::InvalidData,
            Prefix(ownerName, "requires window, RHI device, and VFS services"),
            duct::ErrorSubsystem::Editor);
    }

    if (framesInFlight == 0) {
        return Result<EditorProductUiBackendInitResult>::Err(
            ErrorCode::InvalidData, Prefix(ownerName, "has zero framesInFlight"),
            duct::ErrorSubsystem::Editor);
    }

    auto targetInfoResult =
        engine.rhiDevice->GetPresentationTargetInfo(engine.primaryPresentationTarget);
    if (targetInfoResult.IsErr()) {
        return duct::PropagateError(std::move(targetInfoResult).TakeError(),
                                    Prefix(ownerName, "ImGui init"));
    }
    const auto targetInfo = targetInfoResult.Unwrap();

    float dpiScale = dpiScaleOverride;
    if (dpiScaleOverride == 0.0F) {
        auto displayScale = engine.window->GetDisplayScale();
        if (displayScale.IsErr()) {
            return duct::PropagateError(std::move(displayScale).TakeError(),
                                        Prefix(ownerName, "dpi scale"));
        }
        dpiScale = displayScale.Unwrap();
    } else if (!std::isfinite(dpiScaleOverride) || dpiScaleOverride < 0.0F ||
               dpiScaleOverride > 8.0F) {
        return Result<EditorProductUiBackendInitResult>::Err(
            ErrorCode::InvalidData,
            Prefix(ownerName, "dpi scale override must be finite and in (0,8]"),
            duct::ErrorSubsystem::Editor);
    }

    auto fontAssets = imgui_backend::BuildDuctGraphiteFontAssets(*engine.vfs, dpiScale);
    if (fontAssets.IsErr()) {
        return Result<EditorProductUiBackendInitResult>::Err(std::move(fontAssets).TakeError());
    }

    imgui_backend::ImGuiBackendDesc desc;
    desc.device = engine.rhiDevice;
    desc.shaderDir = std::string{shaderDir};

    desc.iconAtlasPaths.reserve(ui_runtime::kGeneratedEditorIconAtlasLayouts.size());
    for (const auto& layout : ui_runtime::kGeneratedEditorIconAtlasLayouts) {
        auto iconPath = engine.vfs->Resolve(layout.virtualPath);
        if (iconPath.IsErr()) {
            return duct::PropagateError(std::move(iconPath).TakeError(),
                                        Prefix(ownerName, "icon atlas"));
        }
        desc.iconAtlasPaths.push_back(iconPath.Unwrap().string());
    }

    desc.fontAssets = std::move(fontAssets).Unwrap();
    desc.colorFormat = targetInfo.colorFormat;
    desc.framesInFlight = framesInFlight;
    desc.textureBudget.maxTextures = kEditorUiMaxTextures;
    auto multiViewport = ConfigureEditorProductMultiViewportBackend(desc, engine, options);
    if (multiViewport.IsErr()) {
        return duct::PropagateError(std::move(multiViewport).TakeError(),
                                    Prefix(ownerName, "multi-viewport configuration"));
    }

    auto initResult = imgui.Initialize(desc);
    if (initResult.IsErr()) {
        return Result<EditorProductUiBackendInitResult>::Err(std::move(initResult).TakeError());
    }

    auto iconInfoResult = imgui.GetIconAtlasInfos();
    if (iconInfoResult.IsErr()) {
        imgui.Shutdown();
        return duct::PropagateError(std::move(iconInfoResult).TakeError(),
                                    Prefix(ownerName, "icon atlas info"));
    }

    auto iconInfos = std::move(iconInfoResult).Unwrap();
    std::vector<ui_runtime::UiIconAtlasDesc> iconAtlases;
    iconAtlases.reserve(iconInfos.size());
    for (const auto& info : iconInfos) {
        iconAtlases.push_back(ui_runtime::UiIconAtlasDesc{
            .texture = info.texture,
            .width = info.width,
            .height = info.height,
        });
    }
    return Result<EditorProductUiBackendInitResult>::Ok(EditorProductUiBackendInitResult{
        .iconAtlases = std::move(iconAtlases),
        .texturePolicy = BuildEditorUiTexturePolicyDesc(),
        .dpiScale = dpiScale,
        .framesInFlight = framesInFlight,
    });
}

} // namespace duct::editor
