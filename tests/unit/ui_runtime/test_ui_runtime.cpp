#include "engine/ui/ui_runtime/builtin_imgui_font_resolver.h"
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
    desc.dpiScale = 0.0F;

    auto result = runtime.Initialize(desc);

    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError(), duct::ErrorCode::InvalidData);
}

TEST(UiIconRegistry, SentinelCodepointReturnsErr) {
    ImGuiContextGuard guard;
    duct::ui_runtime::BuiltInImGuiFontResolver fonts;
    duct::ui_runtime::EditorUiRuntime runtime;
    duct::ui_runtime::EditorUiRuntimeDesc desc{};
    desc.fontResolver = &fonts;
    auto initialized = runtime.Initialize(desc);
    ASSERT_TRUE(initialized.IsOk()) << initialized.GetMessage();

    auto result = runtime.IconRegistry().Codepoint(duct::imgui_theme::EditorIconRole::Save);

    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError(), duct::ErrorCode::InvalidData);
    EXPECT_NE(result.GetMessage().find("unbound"), std::string_view::npos);
}

TEST(EditorUiRuntime, InitializeProvidesThemeIconsAndDrawContext) {
    ImGuiContextGuard guard;
    duct::ui_runtime::BuiltInImGuiFontResolver fonts;
    duct::ui_runtime::EditorUiRuntime runtime;
    duct::ui_runtime::EditorUiRuntimeDesc desc{};
    desc.fontResolver = &fonts;
    desc.dpiScale = 1.0F;

    auto initialized = runtime.Initialize(desc);

    ASSERT_TRUE(initialized.IsOk()) << initialized.GetMessage();
    EXPECT_TRUE(runtime.IsInitialized());
    EXPECT_NE(runtime.ThemeStore().Current(), nullptr);

    auto draw = runtime.CreateDrawContext();
    EXPECT_EQ(draw.theme, &runtime.ThemeStore());
    EXPECT_EQ(draw.icons, &runtime.IconRegistry());
}
