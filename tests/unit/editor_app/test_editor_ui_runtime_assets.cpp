#include "editor-app/app/editor_ui_runtime_assets.h"

#include "engine/ui/imgui_theme/imgui_theme.h"
#include "engine/ui/ui_runtime/generated/editor_icon_manifest.generated.h"
#include "engine/ui/ui_runtime/ui_runtime.h"

#include <gtest/gtest.h>
#include <imgui.h>

#include <string_view>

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

constexpr duct::ui_runtime::UiIconAtlasDesc kTestIconAtlas{
    .textureId = 0x0000000200000001ULL,
    .width = 512,
    .height = 384,
};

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
    desc.iconAtlas = kTestIconAtlas;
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
