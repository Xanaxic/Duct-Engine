#include "editor-app/app/render/editor_ui_runtime_assets.h"

#include "engine/core/io/vfs.h"
#include "engine/rendering/rhi/rhi_resource_desc.h"
#include "engine/ui/imgui_backend/imgui_backend.h"
#include "engine/ui/imgui_backend/imgui_font_assets.h"
#include "engine/ui/imgui_theme/imgui_theme.h"
#include "engine/ui/ui_runtime/generated/editor_icon_manifest.generated.h"
#include "engine/ui/ui_runtime/ui_runtime.h"

#include "tests/shared/rendering/mock_rhi_device.h"

#include <gtest/gtest.h>
#include <imgui.h>

#include <algorithm>
#include <array>
#include <filesystem>
#include <string_view>
#include <vector>

namespace {

class ImGuiContextGuard {
  public:
    ImGuiContextGuard() {
        IMGUI_CHECKVERSION();
        ctx_ = ImGui::CreateContext();
        ImGui::SetCurrentContext(ctx_);
    }

    ~ImGuiContextGuard() {
        if (ctx_ != nullptr) {
            ImGui::SetCurrentContext(ctx_);
            ImGui::DestroyContext(ctx_);
        }
    }

    ImGuiContextGuard(const ImGuiContextGuard&) = delete;
    auto operator=(const ImGuiContextGuard&) -> ImGuiContextGuard& = delete;

  private:
    ImGuiContext* ctx_ = nullptr;
};

class StubFontResolver final : public duct::imgui_theme::IEditorFontResolver {
  public:
    auto ResolveFont(const duct::imgui_theme::EditorFontSpec& spec)
        -> duct::Result<duct::imgui_theme::EditorFontBinding> override {
        if (spec.family.empty() || spec.style.empty() || spec.sizePx <= 0.0F) {
            return duct::Result<duct::imgui_theme::EditorFontBinding>::Err(
                duct::ErrorCode::InvalidData, "StubFontResolver: invalid font spec");
        }
        return duct::Result<duct::imgui_theme::EditorFontBinding>::Ok(
            duct::imgui_theme::EditorFontBinding{
                .font = static_cast<ImFont*>(static_cast<void*>(&sentinel_))});
    }

  private:
    int sentinel_ = 0;
};

constexpr auto MakeGeneratedTestAtlases() {
    std::array<duct::ui_runtime::UiIconAtlasDesc,
               duct::ui_runtime::kGeneratedEditorIconAtlasLayouts.size()>
        atlases{};
    for (std::size_t i = 0; i < atlases.size(); ++i) {
        const auto& layout = duct::ui_runtime::kGeneratedEditorIconAtlasLayouts[i];
        atlases[i] = duct::ui_runtime::UiIconAtlasDesc{
            .textureId = 0x0000000200000001ULL + i,
            .width = layout.width,
            .height = layout.height,
        };
    }
    return atlases;
}

inline constexpr auto kGeneratedTestAtlases = MakeGeneratedTestAtlases();

constexpr duct::imgui_backend::ImGuiEffectTextureInfo kNoiseAtlas{
    .textureId = duct::imgui_backend::UiTextureId{.index = 4, .generation = 3},
    .width = 64,
    .height = 64,
};

constexpr duct::imgui_backend::ImGuiEffectTextureInfo kShadowAtlas{
    .textureId = duct::imgui_backend::UiTextureId{.index = 5, .generation = 3},
    .width = 128,
    .height = 128,
};

auto RepoRoot() -> std::filesystem::path {
    return std::filesystem::path{__FILE__}.parent_path().parent_path().parent_path().parent_path();
}

auto MakeSampledTexture(duct::tests::rendering::MockDevice& device)
    -> duct::Result<duct::rhi::TextureHandle> {
    duct::rhi::TextureDesc desc{};
    desc.width = 1;
    desc.height = 1;
    desc.format = duct::rhi::Format::R8G8B8A8_UNorm;
    desc.usage = duct::rhi::TextureUsage::Sampled | duct::rhi::TextureUsage::TransferDst;
    return device.CreateTexture(desc);
}

auto MakeSampler(duct::tests::rendering::MockDevice& device)
    -> duct::Result<duct::rhi::SamplerHandle> {
    return device.CreateSampler(duct::rhi::SamplerDesc{});
}

class ScopedViewportTexture {
  public:
    explicit ScopedViewportTexture(duct::tests::rendering::MockDevice& device) noexcept
        : device_(&device) {}
    ScopedViewportTexture(const ScopedViewportTexture&) = delete;
    auto operator=(const ScopedViewportTexture&) -> ScopedViewportTexture& = delete;

    ~ScopedViewportTexture() noexcept { Reset(); }

    void Adopt(duct::rhi::TextureHandle texture, duct::rhi::SamplerHandle sampler) noexcept {
        Reset();
        texture_ = texture;
        sampler_ = sampler;
    }

    [[nodiscard]] auto Texture() const noexcept -> duct::rhi::TextureHandle { return texture_; }
    [[nodiscard]] auto Sampler() const noexcept -> duct::rhi::SamplerHandle { return sampler_; }

  private:
    void Reset() noexcept {
        if (device_ == nullptr) {
            return;
        }
        if (sampler_.IsValid()) {
            device_->DestroySampler(sampler_);
            sampler_.Reset();
        }
        if (texture_.IsValid()) {
            device_->DestroyTexture(texture_);
            texture_.Reset();
        }
    }

    duct::tests::rendering::MockDevice* device_ = nullptr;
    duct::rhi::TextureHandle texture_{};
    duct::rhi::SamplerHandle sampler_{};
};

} // namespace

TEST(EditorUiRuntimeAssets, ProductDescMakesNoiseAndShadowAvailableInDrawContext) {
    ImGuiContextGuard guard;
    StubFontResolver fonts;

    auto effectTextures = duct::editor::BuildEditorUiEffectTextures(kNoiseAtlas, kShadowAtlas);
    ASSERT_TRUE(effectTextures.IsOk()) << effectTextures.GetMessage();
    auto effectTextureArray = effectTextures.Unwrap();

    duct::ui_runtime::EditorUiRuntime runtime;
    duct::ui_runtime::EditorUiRuntimeDesc desc{};
    desc.fontResolver = &fonts;
    desc.iconAtlases = kGeneratedTestAtlases;
    desc.iconManifest = duct::ui_runtime::GeneratedEditorIconManifest();
    desc.effectTextures = effectTextureArray.data();
    desc.effectTextureCount = effectTextureArray.size();
    desc.texturePolicy = duct::editor::BuildEditorUiTexturePolicyDesc();
    desc.dpiScale = 1.0F;

    auto initialized = runtime.Initialize(desc);
    ASSERT_TRUE(initialized.IsOk()) << initialized.GetMessage();

    auto drawContext = runtime.CreateDrawContext();
    ASSERT_TRUE(drawContext.IsOk()) << drawContext.GetMessage();
    ASSERT_NE(drawContext.Unwrap().effectTextures, nullptr);
    EXPECT_TRUE(drawContext.Unwrap().effectTextures->HasTexture(
        duct::ui_runtime::UiTextureRole::NoiseAtlas));
    EXPECT_TRUE(drawContext.Unwrap().effectTextures->HasTexture(
        duct::ui_runtime::UiTextureRole::ShadowAtlas));
    ASSERT_NE(drawContext.Unwrap().texturePolicy, nullptr);
    EXPECT_EQ(drawContext.Unwrap().texturePolicy->MaxTextures(),
              duct::editor::kEditorDguiMaxUiTextures);
}

TEST(EditorUiRuntimeAssets, InvalidEffectTextureInfoReturnsErr) {
    auto invalidNoise = kNoiseAtlas;
    invalidNoise.textureId = duct::imgui_backend::UiTextureId{};

    auto result = duct::editor::BuildEditorUiEffectTextures(invalidNoise, kShadowAtlas);

    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError(), duct::ErrorCode::InvalidData);
    EXPECT_NE(result.GetMessage().find("noise"), std::string_view::npos);
}

TEST(EditorUiRuntimeAssets, ProductBackendResourcesPopulateRuntimeCatalog) {
    duct::io::VFS vfs;
    ASSERT_TRUE(vfs.Mount({"/engine", RepoRoot() / "resources/engine", 0}).IsOk());

    auto fontAssets = duct::imgui_backend::BuildDuctGraphiteFontAssets(vfs, 1.0F);
    ASSERT_TRUE(fontAssets.IsOk()) << fontAssets.GetMessage();
    auto noisePath = vfs.Resolve(duct::editor::kEditorDguiNoiseAtlasVirtualPath);
    ASSERT_TRUE(noisePath.IsOk()) << noisePath.GetMessage();
    auto shadowPath = vfs.Resolve(duct::editor::kEditorDguiShadowAtlasVirtualPath);
    ASSERT_TRUE(shadowPath.IsOk()) << shadowPath.GetMessage();

    duct::tests::rendering::MockDevice device;
    ScopedViewportTexture viewport(device);
    duct::imgui_backend::ImGuiBackend backend;
    duct::imgui_backend::ImGuiBackendDesc backendDesc{};
    backendDesc.device = &device;
    backendDesc.shaderDir = (RepoRoot() / "shaders").string();
    for (const auto& layout : duct::ui_runtime::kGeneratedEditorIconAtlasLayouts) {
        auto iconPath = vfs.Resolve(layout.virtualPath);
        ASSERT_TRUE(iconPath.IsOk()) << iconPath.GetMessage();
        backendDesc.iconAtlasPaths.push_back(iconPath.Unwrap().string());
    }
    backendDesc.noiseAtlasPath = noisePath.Unwrap().string();
    backendDesc.shadowAtlasPath = shadowPath.Unwrap().string();
    backendDesc.fontAssets = fontAssets.Unwrap();
    backendDesc.colorFormat = duct::rhi::Format::B8G8R8A8_UNorm;
    backendDesc.framesInFlight = 2;
    backendDesc.textureBudget.maxTextures = duct::editor::kEditorDguiMaxUiTextures;

    auto initialized = backend.Initialize(backendDesc);
    ASSERT_TRUE(initialized.IsOk()) << initialized.GetMessage();

    auto iconInfos = backend.GetIconAtlasInfos();
    ASSERT_TRUE(iconInfos.IsOk()) << iconInfos.GetMessage();
    ASSERT_EQ(iconInfos.Unwrap().size(), duct::ui_runtime::kGeneratedEditorIconAtlasLayouts.size());
    for (std::size_t i = 0; i < iconInfos.Unwrap().size(); ++i) {
        EXPECT_EQ(iconInfos.Unwrap()[i].width,
                  duct::ui_runtime::kGeneratedEditorIconAtlasLayouts[i].width);
        EXPECT_EQ(iconInfos.Unwrap()[i].height,
                  duct::ui_runtime::kGeneratedEditorIconAtlasLayouts[i].height);
    }

    auto noiseInfo = backend.GetNoiseAtlasInfo();
    ASSERT_TRUE(noiseInfo.IsOk()) << noiseInfo.GetMessage();
    EXPECT_EQ(noiseInfo.Unwrap().width, 8u);
    EXPECT_EQ(noiseInfo.Unwrap().height, 8u);
    auto shadowInfo = backend.GetShadowAtlasInfo();
    ASSERT_TRUE(shadowInfo.IsOk()) << shadowInfo.GetMessage();
    EXPECT_EQ(shadowInfo.Unwrap().width, 32u);
    EXPECT_EQ(shadowInfo.Unwrap().height, 32u);
    EXPECT_GE(device.GetTextureCreateCount(), 6u);
    EXPECT_GE(device.GetCopyToTexCount(), 6u);

    auto viewportTexture = MakeSampledTexture(device);
    ASSERT_TRUE(viewportTexture.IsOk()) << viewportTexture.GetMessage();
    auto viewportSampler = MakeSampler(device);
    ASSERT_TRUE(viewportSampler.IsOk()) << viewportSampler.GetMessage();
    viewport.Adopt(viewportTexture.Unwrap(), viewportSampler.Unwrap());
    auto viewportId = backend.RegisterTexture(viewport.Texture(), viewport.Sampler());
    ASSERT_TRUE(viewportId.IsOk()) << viewportId.GetMessage();

    auto effectTextures =
        duct::editor::BuildEditorUiEffectTextures(noiseInfo.Unwrap(), shadowInfo.Unwrap());
    ASSERT_TRUE(effectTextures.IsOk()) << effectTextures.GetMessage();
    auto effectTextureArray = effectTextures.Unwrap();

    duct::ui_runtime::EditorUiRuntime runtime;
    duct::ui_runtime::EditorUiRuntimeDesc runtimeDesc{};
    runtimeDesc.fontResolver = &backend.GetFontResolver();
    std::vector<duct::ui_runtime::UiIconAtlasDesc> runtimeIconAtlases;
    runtimeIconAtlases.reserve(iconInfos.Unwrap().size());
    for (const auto& info : iconInfos.Unwrap()) {
        runtimeIconAtlases.push_back(duct::ui_runtime::UiIconAtlasDesc{
            .textureId = info.textureId.Pack(),
            .width = info.width,
            .height = info.height,
        });
    }
    runtimeDesc.iconAtlases = runtimeIconAtlases;
    runtimeDesc.iconManifest = duct::ui_runtime::GeneratedEditorIconManifest();
    runtimeDesc.effectTextures = effectTextureArray.data();
    runtimeDesc.effectTextureCount = effectTextureArray.size();
    runtimeDesc.texturePolicy = duct::editor::BuildEditorUiTexturePolicyDesc();
    runtimeDesc.dpiScale = 1.0F;

    auto runtimeInitialized = runtime.Initialize(runtimeDesc);
    ASSERT_TRUE(runtimeInitialized.IsOk()) << runtimeInitialized.GetMessage();

    auto drawContext = runtime.CreateDrawContext();
    ASSERT_TRUE(drawContext.IsOk()) << drawContext.GetMessage();
    ASSERT_NE(drawContext.Unwrap().effectTextures, nullptr);
    EXPECT_TRUE(drawContext.Unwrap().effectTextures->HasTexture(
        duct::ui_runtime::UiTextureRole::NoiseAtlas));
    EXPECT_TRUE(drawContext.Unwrap().effectTextures->HasTexture(
        duct::ui_runtime::UiTextureRole::ShadowAtlas));
    ASSERT_NE(drawContext.Unwrap().texturePolicy, nullptr);
    EXPECT_EQ(drawContext.Unwrap().texturePolicy->MaxTextures(),
              duct::editor::kEditorDguiMaxUiTextures);

    backend.Shutdown();
}
