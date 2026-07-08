#include "labs/ui/authoring_tool_reference_shell/runtime/ui_authoring_reference_runtime_host.h"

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

namespace duct::ui_authoring_reference_shell {

namespace {

constexpr log::Category kLogCategory{"UiAuthoringReferenceShell"};
constexpr std::uint32_t kReferenceShellMaxUiTextures =
    static_cast<std::uint32_t>(dgui::kDguiFoundationGalleryBudget.maxUiTextures);

[[nodiscard]] auto ResolveOptionalUiAsset(io::VFS& vfs, std::string_view virtualPath,
                                          std::string& diagnostics)
    -> std::optional<std::filesystem::path> {
    auto resolved = vfs.Resolve(virtualPath);
    if (resolved.IsOk()) {
        return resolved.Unwrap();
    }
    const std::string message =
        "Reference shell optional UI asset: " + std::string(resolved.GetMessage());
    if (diagnostics.empty()) {
        diagnostics = message;
    }
    DUCT_LOG_WARN(kLogCategory, "%s", message.c_str());
    return std::nullopt;
}

} // namespace

UiAuthoringReferenceRuntimeHost::~UiAuthoringReferenceRuntimeHost() {
    Shutdown();
}

void UiAuthoringReferenceRuntimeHost::SetShaderDir(std::string shaderDir) {
    shaderDir_ = std::move(shaderDir);
}

auto UiAuthoringReferenceRuntimeHost::EnsureInitialized(app::EngineContext& engine,
                                                        std::string& diagnostics) -> Result<void> {
    if (imguiInitialized_) {
        return Result<void>::Ok();
    }
    if (engine.window == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "UI Authoring Reference Shell requires a Window");
    }
    if (engine.rhiDevice == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "UI Authoring Reference Shell requires an RHI device");
    }
    if (engine.vfs == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "UI Authoring Reference Shell requires VFS");
    }

    auto swapchainResult = engine.rhiDevice->GetSwapchain();
    if (swapchainResult.IsErr()) {
        return Result<void>::Err(swapchainResult.GetError(),
                                 "UI Authoring Reference Shell swapchain: " +
                                     std::string(swapchainResult.GetMessage()));
    }
    auto dpiScale = engine.window->GetDisplayScale();
    if (dpiScale.IsErr()) {
        return Result<void>::Err(dpiScale.GetError(), "UI Authoring Reference Shell dpi scale: " +
                                                          std::string(dpiScale.GetMessage()));
    }
    auto fontAssets = imgui_backend::BuildDuctGraphiteFontAssets(*engine.vfs, dpiScale.Unwrap());
    if (fontAssets.IsErr()) {
        return Result<void>::Err(fontAssets.GetError(), std::string(fontAssets.GetMessage()));
    }
    auto iconPath = engine.vfs->Resolve(ui_runtime::kGeneratedEditorIconAtlasVirtualPath);
    if (iconPath.IsErr()) {
        return Result<void>::Err(iconPath.GetError(), "UI Authoring Reference Shell icon atlas: " +
                                                          std::string(iconPath.GetMessage()));
    }

    imgui_backend::ImGuiBackendDesc desc;
    desc.device = engine.rhiDevice;
    desc.shaderDir = shaderDir_;
    desc.textureBudget.maxTextures = kReferenceShellMaxUiTextures;
    desc.iconAtlasPath = iconPath.Unwrap().string();
    auto noisePath =
        ResolveOptionalUiAsset(*engine.vfs, "/engine/ui/effects/duct_noise_atlas.png", diagnostics);
    if (noisePath.has_value()) {
        desc.noiseAtlasPath = noisePath->string();
    }
    auto shadowPath = ResolveOptionalUiAsset(
        *engine.vfs, "/engine/ui/effects/duct_shadow_atlas.png", diagnostics);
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

    auto iconAtlas = imgui_.GetIconAtlasInfo();
    if (iconAtlas.IsErr()) {
        imgui_.Shutdown();
        return Result<void>::Err(iconAtlas.GetError(),
                                 "UI Authoring Reference Shell icon atlas info: " +
                                     std::string(iconAtlas.GetMessage()));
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
    }

    const auto iconInfo = iconAtlas.Unwrap();
    ui_runtime::EditorUiRuntimeDesc runtimeDesc{
        .fontResolver = &imgui_.GetFontResolver(),
        .iconAtlas =
            ui_runtime::UiIconAtlasDesc{
                .textureId = iconInfo.textureId.Pack(),
                .width = iconInfo.width,
                .height = iconInfo.height,
            },
        .iconManifest = ui_runtime::GeneratedEditorIconManifest(),
        .effectTextures = effectTextures.data(),
        .effectTextureCount = effectTextures.size(),
        .dpiScale = dpiScale.Unwrap(),
    };
    runtimeDesc.texturePolicy.maxTextures = kReferenceShellMaxUiTextures;
    auto runtimeResult = uiRuntime_.Initialize(runtimeDesc);
    if (runtimeResult.IsErr()) {
        imgui_.Shutdown();
        return Result<void>::Err(runtimeResult.GetError(),
                                 "UI Authoring Reference Shell runtime: " +
                                     std::string(runtimeResult.GetMessage()));
    }

    imguiInitialized_ = true;
    DUCT_LOG_INFO(kLogCategory, "UI Authoring Reference Shell runtime host initialized");
    return Result<void>::Ok();
}

bool UiAuthoringReferenceRuntimeHost::IsInitialized() const noexcept {
    return imguiInitialized_;
}

auto UiAuthoringReferenceRuntimeHost::BeginFrame(app::EngineContext& engine) -> Result<void> {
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

auto UiAuthoringReferenceRuntimeHost::EndFrame(app::EngineContext& engine) -> Result<void> {
    return imgui_.EndFrame(*engine.window);
}

auto UiAuthoringReferenceRuntimeHost::CreateDrawContext() const
    -> Result<ui_runtime::UiDrawContext> {
    return uiRuntime_.CreateDrawContext();
}

auto UiAuthoringReferenceRuntimeHost::Render(rhi::RHICommandList& commandList,
                                             std::uint32_t frameSlot) -> Result<void> {
    return imgui_.Render(commandList, frameSlot);
}

auto UiAuthoringReferenceRuntimeHost::ProcessEvent(const platform::Event& event) -> Result<void> {
    return imgui_.ProcessEvent(event);
}

bool UiAuthoringReferenceRuntimeHost::WantCaptureMouse() const noexcept {
    return imgui_.WantCaptureMouse();
}

bool UiAuthoringReferenceRuntimeHost::WantCaptureKeyboard() const noexcept {
    return imgui_.WantCaptureKeyboard();
}

void UiAuthoringReferenceRuntimeHost::Shutdown() noexcept {
    if (imguiInitialized_) {
        imgui_.Shutdown();
        uiRuntime_.Reset();
        imguiInitialized_ = false;
        haveLastTime_ = false;
    }
}

} // namespace duct::ui_authoring_reference_shell
