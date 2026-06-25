#include "engine/ui/ui_runtime/builtin_imgui_font_resolver.h"
#include "engine/ui/ui_runtime/generated/editor_icon_manifest.generated.h"
#include "engine/ui/ui_runtime/ui_runtime.h"

#include <gtest/gtest.h>
#include <imgui.h>

#include <string_view>

namespace {

constexpr duct::ui_runtime::UiIconAtlasDesc kTestAtlas{
    .textureId = 0x0000000200000001ULL,
    .width = 512,
    .height = 384,
};

class ImGuiContextGuard {
  public:
    ImGuiContextGuard() {
        IMGUI_CHECKVERSION();
        ctx_ = ImGui::CreateContext();
        ImGui::GetIO().Fonts->AddFontDefault();
    }

    ~ImGuiContextGuard() {
        if (ctx_ != nullptr) {
            ImGui::DestroyContext(ctx_);
        }
    }

    ImGuiContextGuard(const ImGuiContextGuard&) = delete;
    auto operator=(const ImGuiContextGuard&) -> ImGuiContextGuard& = delete;

  private:
    ImGuiContext* ctx_ = nullptr;
};

} // namespace

TEST(EditorUiRuntime, NullFontResolverReturnsErr) {
    duct::ui_runtime::EditorUiRuntime runtime;
    duct::ui_runtime::EditorUiRuntimeDesc desc{};

    auto result = runtime.Initialize(desc);

    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError(), duct::ErrorCode::InvalidData);
    EXPECT_NE(result.GetMessage().find("font resolver"), std::string_view::npos);
    EXPECT_FALSE(runtime.IsInitialized());
}

TEST(EditorUiRuntime, InvalidDpiReturnsErr) {
    ImGuiContextGuard guard;
    duct::ui_runtime::BuiltInImGuiFontResolver fonts;
    duct::ui_runtime::EditorUiRuntime runtime;
    duct::ui_runtime::EditorUiRuntimeDesc desc{};
    desc.fontResolver = &fonts;
    desc.iconAtlas = kTestAtlas;
    desc.iconManifest = duct::ui_runtime::GeneratedEditorIconManifest();
    desc.dpiScale = 0.0F;

    auto result = runtime.Initialize(desc);

    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError(), duct::ErrorCode::InvalidData);
}

TEST(EditorUiRuntime, MissingIconAtlasReturnsErr) {
    ImGuiContextGuard guard;
    duct::ui_runtime::BuiltInImGuiFontResolver fonts;
    duct::ui_runtime::EditorUiRuntime runtime;
    duct::ui_runtime::EditorUiRuntimeDesc desc{};
    desc.fontResolver = &fonts;
    desc.iconManifest = duct::ui_runtime::GeneratedEditorIconManifest();
    auto result = runtime.Initialize(desc);

    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError(), duct::ErrorCode::InvalidData);
    EXPECT_NE(result.GetMessage().find("atlas"), std::string_view::npos);
    EXPECT_FALSE(runtime.IsInitialized());
}

TEST(UiIconRegistry, MappedIconLookupReturnsAtlasUv) {
    duct::ui_runtime::UiIconRegistry icons;
    auto applied = icons.ApplyAtlas(kTestAtlas, duct::ui_runtime::GeneratedEditorIconManifest());
    ASSERT_TRUE(applied.IsOk()) << applied.GetMessage();

    auto result = icons.Icon(duct::imgui_theme::EditorIconRole::OpenFolder);

    ASSERT_TRUE(result.IsOk()) << result.GetMessage();
    const auto icon = result.Unwrap();
    EXPECT_EQ(icon.textureId, kTestAtlas.textureId);
    EXPECT_EQ(icon.pixelWidth, 128u);
    EXPECT_EQ(icon.pixelHeight, 128u);
    EXPECT_FLOAT_EQ(icon.uv.u0, 0.5F);
    EXPECT_FLOAT_EQ(icon.uv.v0, 0.0F);
}

TEST(UiIconRegistry, OutOfRangeRoleReturnsErr) {
    duct::ui_runtime::UiIconRegistry icons;
    ASSERT_TRUE(icons.ApplyAtlas(kTestAtlas, duct::ui_runtime::GeneratedEditorIconManifest())
                    .IsOk());

    auto result = icons.Icon(static_cast<duct::imgui_theme::EditorIconRole>(999));

    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError(), duct::ErrorCode::InvalidData);
}

TEST(UiIconRegistry, NegativeSentinelRoleReturnsErr) {
    duct::ui_runtime::UiIconRegistry icons;
    ASSERT_TRUE(icons.ApplyAtlas(kTestAtlas, duct::ui_runtime::GeneratedEditorIconManifest())
                    .IsOk());

    auto result = icons.Icon(static_cast<duct::imgui_theme::EditorIconRole>(-1));

    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError(), duct::ErrorCode::InvalidData);
}

TEST(EditorUiRuntime, DrawContextBeforeInitializeReturnsErr) {
    duct::ui_runtime::EditorUiRuntime runtime;

    auto draw = runtime.CreateDrawContext();

    ASSERT_TRUE(draw.IsErr());
    EXPECT_EQ(draw.GetError(), duct::ErrorCode::InvalidData);
}

TEST(EditorUiRuntime, InitializeProvidesThemeIconsAndDrawContext) {
    ImGuiContextGuard guard;
    duct::ui_runtime::BuiltInImGuiFontResolver fonts;
    duct::ui_runtime::EditorUiRuntime runtime;
    duct::ui_runtime::EditorUiRuntimeDesc desc{};
    desc.fontResolver = &fonts;
    desc.iconAtlas = kTestAtlas;
    desc.iconManifest = duct::ui_runtime::GeneratedEditorIconManifest();
    desc.dpiScale = 1.0F;

    auto initialized = runtime.Initialize(desc);

    ASSERT_TRUE(initialized.IsOk()) << initialized.GetMessage();
    EXPECT_TRUE(runtime.IsInitialized());
    EXPECT_NE(runtime.ThemeStore().Current(), nullptr);

    auto draw = runtime.CreateDrawContext();
    ASSERT_TRUE(draw.IsOk()) << draw.GetMessage();
    EXPECT_EQ(draw.Unwrap().theme, &runtime.ThemeStore());
    EXPECT_EQ(draw.Unwrap().icons, &runtime.IconRegistry());
}

TEST(UiIconRegistry, MissingManifestReturnsErr) {
    duct::ui_runtime::UiIconRegistry icons;

    auto result = icons.ApplyAtlas(kTestAtlas, duct::ui_runtime::UiIconManifestDesc{});

    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError(), duct::ErrorCode::InvalidData);
    EXPECT_NE(result.GetMessage().find("manifest"), std::string_view::npos);
}

TEST(UiIconRegistry, DuplicateManifestRoleReturnsErr) {
    auto entries = duct::ui_runtime::kGeneratedEditorIconManifestEntries;
    entries[1].role = entries[0].role;
    const duct::ui_runtime::UiIconManifestDesc manifest{
        .entries = entries.data(),
        .entryCount = entries.size(),
        .atlasCount = 1,
    };
    duct::ui_runtime::UiIconRegistry icons;

    auto result = icons.ApplyAtlas(kTestAtlas, manifest);

    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError(), duct::ErrorCode::InvalidData);
    EXPECT_NE(result.GetMessage().find("duplicate"), std::string_view::npos);
}

TEST(UiIconRegistry, ManifestRectOutOfBoundsReturnsErr) {
    auto entries = duct::ui_runtime::kGeneratedEditorIconManifestEntries;
    entries[0].rect.x = kTestAtlas.width;
    const duct::ui_runtime::UiIconManifestDesc manifest{
        .entries = entries.data(),
        .entryCount = entries.size(),
        .atlasCount = 1,
    };
    duct::ui_runtime::UiIconRegistry icons;

    auto result = icons.ApplyAtlas(kTestAtlas, manifest);

    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError(), duct::ErrorCode::InvalidData);
    EXPECT_NE(result.GetMessage().find("bounds"), std::string_view::npos);
}
