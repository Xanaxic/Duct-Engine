#include "labs/ui/dgui_lab/runtime/dgui_lab_runtime_host.h"

#include "engine/core/error/error_code.h"
#include "engine/core/io/vfs.h"
#include "engine/core/log/log.h"
#include "engine/platform/window.h"
#include "engine/rendering/rhi/rhi_command_list.h"
#include "engine/rendering/rhi/rhi_device.h"
#include "engine/rendering/rhi/rhi_swapchain.h"
#include "engine/ui/dgui/dgui_visual_budget.h"
#include "engine/ui/imgui_backend/imgui_font_assets.h"
#include "engine/ui/ui_runtime/generated/editor_icon_manifest.generated.h"

#include <chrono>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace duct::dgui_lab {

namespace {

constexpr log::Category kLogCategory{"DguiLab"};
constexpr std::uint32_t kDguiFoundationMaxUiTextures =
    static_cast<std::uint32_t>(dgui::kDguiFoundationGalleryBudget.maxUiTextures);

[[nodiscard]] auto ResolveOptionalUiAsset(io::VFS& vfs, std::string_view virtualPath,
                                          std::string& diagnostics)
    -> std::optional<std::filesystem::path> {
    auto resolved = vfs.Resolve(virtualPath);
    if (resolved.IsOk()) {
        return resolved.Unwrap();
    }
    const std::string message = "DguiLab optional UI asset: " + std::string(resolved.GetMessage());
    if (diagnostics.empty()) {
        diagnostics = message;
    }
    DUCT_LOG_WARN(kLogCategory, "%s", message.c_str());
    return std::nullopt;
}

} // namespace

DguiLabRuntimeHost::~DguiLabRuntimeHost() {
    Shutdown();
}

void DguiLabRuntimeHost::SetShaderDir(std::string shaderDir) {
    shaderDir_ = std::move(shaderDir);
}

auto DguiLabRuntimeHost::EnsureInitialized(app::EngineContext& engine,
                                           DguiLabDiagnostics& diagnostics) -> Result<void> {
    if (imguiInitialized_) {
        return Result<void>::Ok();
    }

    if (engine.window == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidData, "DguiLab requires a Window");
    }
    if (engine.rhiDevice == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidData, "DguiLab requires an RHI device");
    }
    if (engine.vfs == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidData, "DguiLab requires VFS for UI assets");
    }

    auto swapchainResult = engine.rhiDevice->GetSwapchain();
    if (swapchainResult.IsErr()) {
        return Result<void>::Err(swapchainResult.GetError(),
                                 "DguiLab ImGui init: " +
                                     std::string(swapchainResult.GetMessage()));
    }

    auto dpiScale = engine.window->GetDisplayScale();
    if (dpiScale.IsErr()) {
        return Result<void>::Err(dpiScale.GetError(),
                                 "DguiLab dpi scale: " + std::string(dpiScale.GetMessage()));
    }
    auto fontAssets = imgui_backend::BuildDuctGraphiteFontAssets(*engine.vfs, dpiScale.Unwrap());
    if (fontAssets.IsErr()) {
        return Result<void>::Err(fontAssets.GetError(), std::string(fontAssets.GetMessage()));
    }
    imgui_backend::ImGuiBackendDesc desc;
    desc.device = engine.rhiDevice;
    desc.shaderDir = shaderDir_;
    desc.textureBudget.maxTextures = kDguiFoundationMaxUiTextures;
    for (const auto& layout : ui_runtime::kGeneratedEditorIconAtlasLayouts) {
        auto iconPath = engine.vfs->Resolve(layout.virtualPath);
        if (iconPath.IsErr()) {
            return Result<void>::Err(iconPath.GetError(),
                                     "DguiLab icon atlas: " + std::string(iconPath.GetMessage()));
        }
        desc.iconAtlasPaths.push_back(iconPath.Unwrap().string());
    }
    auto noisePath = ResolveOptionalUiAsset(*engine.vfs, "/engine/ui/effects/duct_noise_atlas.png",
                                            diagnostics.dgui);
    if (noisePath.has_value()) {
        desc.noiseAtlasPath = noisePath->string();
    }
    auto shadowPath = ResolveOptionalUiAsset(
        *engine.vfs, "/engine/ui/effects/duct_shadow_atlas.png", diagnostics.dgui);
    if (shadowPath.has_value()) {
        desc.shadowAtlasPath = shadowPath->string();
    }
    desc.fontAssets = std::move(fontAssets).Unwrap();
    desc.colorFormat = swapchainResult.Unwrap().get().GetFormat();
    desc.framesInFlight = kFramesInFlight;

    auto initResult = imgui_.Initialize(desc);
    if (initResult.IsErr()) {
        return initResult;
    }

    auto iconAtlases = imgui_.GetIconAtlasInfos();
    if (iconAtlases.IsErr()) {
        imgui_.Shutdown();
        return Result<void>::Err(iconAtlases.GetError(), "DguiLab icon atlas info: " +
                                                             std::string(iconAtlases.GetMessage()));
    }

    std::vector<ui_runtime::UiEffectTextureDesc> effectTextures;
    auto noiseAtlas = imgui_.GetNoiseAtlasInfo();
    if (noiseAtlas.IsOk()) {
        const auto info = noiseAtlas.Unwrap();
        effectTextures.push_back(ui_runtime::UiEffectTextureDesc{
            .role = ui_runtime::UiTextureRole::NoiseAtlas,
            .textureId = info.textureId.Pack(),
            .width = info.width,
            .height = info.height,
        });
    } else if (!desc.noiseAtlasPath.empty() && diagnostics.dgui.empty()) {
        diagnostics.dgui = "DguiLab noise atlas info: " + std::string(noiseAtlas.GetMessage());
    }
    auto shadowAtlas = imgui_.GetShadowAtlasInfo();
    if (shadowAtlas.IsOk()) {
        const auto info = shadowAtlas.Unwrap();
        effectTextures.push_back(ui_runtime::UiEffectTextureDesc{
            .role = ui_runtime::UiTextureRole::ShadowAtlas,
            .textureId = info.textureId.Pack(),
            .width = info.width,
            .height = info.height,
        });
    } else if (!desc.shadowAtlasPath.empty() && diagnostics.dgui.empty()) {
        diagnostics.dgui = "DguiLab shadow atlas info: " + std::string(shadowAtlas.GetMessage());
    }

    std::vector<ui_runtime::UiIconAtlasDesc> runtimeIconAtlases;
    runtimeIconAtlases.reserve(iconAtlases.Unwrap().size());
    for (const auto& info : iconAtlases.Unwrap()) {
        runtimeIconAtlases.push_back(ui_runtime::UiIconAtlasDesc{
            .textureId = info.textureId.Pack(),
            .width = info.width,
            .height = info.height,
        });
    }
    ui_runtime::EditorUiRuntimeDesc runtimeDesc{
        .fontResolver = &imgui_.GetFontResolver(),
        .iconAtlases = runtimeIconAtlases,
        .iconManifest = ui_runtime::GeneratedEditorIconManifest(),
        .effectTextures = effectTextures.data(),
        .effectTextureCount = effectTextures.size(),
        .dpiScale = dpiScale.Unwrap(),
    };
    runtimeDesc.texturePolicy.maxTextures = kDguiFoundationMaxUiTextures;
    auto runtimeResult = uiRuntime_.Initialize(runtimeDesc);
    if (runtimeResult.IsErr()) {
        imgui_.Shutdown();
        return Result<void>::Err(runtimeResult.GetError(),
                                 "DguiLab UI runtime: " + std::string(runtimeResult.GetMessage()));
    }

    imguiInitialized_ = true;
    DUCT_LOG_INFO(kLogCategory, "DGUI Lab runtime host initialized");
    return Result<void>::Ok();
}

bool DguiLabRuntimeHost::IsInitialized() const noexcept {
    return imguiInitialized_;
}

auto DguiLabRuntimeHost::BeginFrame(app::EngineContext& engine) -> Result<void> {
    const auto now = std::chrono::steady_clock::now();
    float dt = 1.0F / 60.0F;
    if (haveLastTime_) {
        dt = std::chrono::duration<float>(now - lastTime_).count();
        if (dt <= 0.0F) {
            dt = 1.0F / 60.0F;
        }
    }
    lastTime_ = now;
    haveLastTime_ = true;
    return imgui_.BeginFrame(*engine.window, dt);
}

auto DguiLabRuntimeHost::EndFrame(app::EngineContext& engine) -> Result<void> {
    return imgui_.EndFrame(*engine.window);
}

auto DguiLabRuntimeHost::CreateDrawContext() const -> Result<ui_runtime::UiDrawContext> {
    return uiRuntime_.CreateDrawContext();
}

auto DguiLabRuntimeHost::Render(rhi::RHICommandList& commandList, std::uint32_t frameSlot)
    -> Result<void> {
    return imgui_.Render(commandList, frameSlot);
}

auto DguiLabRuntimeHost::ProcessEvent(const platform::Event& event) -> Result<void> {
    return imgui_.ProcessEvent(event);
}

bool DguiLabRuntimeHost::WantCaptureMouse() const noexcept {
    return imgui_.WantCaptureMouse();
}

bool DguiLabRuntimeHost::WantCaptureKeyboard() const noexcept {
    return imgui_.WantCaptureKeyboard();
}

auto DguiLabRuntimeHost::ThemeStore() noexcept -> imgui_theme::EditorThemeRuntimeStore& {
    return uiRuntime_.ThemeStore();
}

auto DguiLabRuntimeHost::ReapplyTheme(const imgui_theme::EditorThemeSourceTokens& src)
    -> Result<void> {
    return uiRuntime_.ReapplyTheme(src);
}

void DguiLabRuntimeHost::Shutdown() noexcept {
    if (imguiInitialized_) {
        imgui_.Shutdown();
        uiRuntime_.Reset();
        imguiInitialized_ = false;
        haveLastTime_ = false;
    }
}

} // namespace duct::dgui_lab
