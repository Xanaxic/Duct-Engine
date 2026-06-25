#include "engine/ui/editor_framework/editor_command_registry.h"
#include "engine/ui/editor_framework/editor_layout_manager.h"
#include "engine/ui/editor_framework/editor_menu_registry.h"
#include "engine/ui/editor_framework/editor_panel_registry.h"
#include "engine/ui/editor_framework/editor_shell.h"
#include "engine/ui/imgui_theme/imgui_theme.h"
#include "engine/ui/ui_runtime/generated/editor_icon_manifest.generated.h"
#include "engine/ui/ui_runtime/ui_draw_context.h"
#include "engine/ui/ui_runtime/ui_icon_registry.h"

#include "engine/core/error/error_code.h"

#include <imgui.h>

#include <gtest/gtest.h>

#include <memory>
#include <string>
#include <string_view>
#include <utility>

namespace {

using duct::ErrorCode;
using duct::editor_framework::EditorDockSlot;
using duct::editor_framework::EditorLayoutManager;
using duct::editor_framework::EditorMenuRegistry;
using duct::editor_framework::EditorPanelContext;
using duct::editor_framework::EditorPanelDesc;
using duct::editor_framework::EditorPanelRegistry;
using duct::editor_framework::EditorServices;
using duct::editor_framework::EditorShell;
using duct::editor_framework::EditorShellDrawDesc;
using duct::editor_framework::IEditorPanel;
using duct::imgui_theme::EditorThemeRuntimeStore;
using duct::ui_runtime::UiDrawContext;
using duct::ui_runtime::UiIconAtlasDesc;
using duct::ui_runtime::UiIconRegistry;

class ImGuiContextGuard {
  public:
    ImGuiContextGuard() {
        IMGUI_CHECKVERSION();
        ctx_ = ImGui::CreateContext();
        ImGui::SetCurrentContext(ctx_);
        ImGui::GetIO().ConfigFlags |= ImGuiConfigFlags_DockingEnable;
        ImGui::GetIO().Fonts->AddFontDefault();
        unsigned char* px = nullptr;
        int w = 0;
        int h = 0;
        ImGui::GetIO().Fonts->GetTexDataAsRGBA32(&px, &w, &h);
        ImGui::GetIO().Fonts->SetTexID(static_cast<ImTextureID>(1));
        ImGui::GetIO().DisplaySize = ImVec2(1280.0F, 720.0F);
        ImGui::GetIO().DeltaTime = 1.0F / 60.0F;
        ImGui::NewFrame();
    }

    ~ImGuiContextGuard() {
        if (ctx_ != nullptr) {
            ImGui::SetCurrentContext(ctx_);
            ImGui::EndFrame();
            ImGui::DestroyContext(ctx_);
        }
    }

    ImGuiContextGuard(const ImGuiContextGuard&) = delete;
    auto operator=(const ImGuiContextGuard&) -> ImGuiContextGuard& = delete;

  private:
    ImGuiContext* ctx_ = nullptr;
};

class ShellTestPanel final : public IEditorPanel {
  public:
    ShellTestPanel(std::string stableName, std::string displayTitle, EditorDockSlot dockSlot)
        : stableName_(std::move(stableName)), displayTitle_(std::move(displayTitle)) {
        desc_.stableName = stableName_;
        desc_.displayTitle = displayTitle_;
        desc_.defaultDockSlot = dockSlot;
    }

    [[nodiscard]] auto Desc() const noexcept -> const EditorPanelDesc& override { return desc_; }

    auto Draw(EditorPanelContext&) -> duct::Result<void> override {
        const std::string label = displayTitle_ + "###" + stableName_;
        ImGui::Begin(label.c_str());
        ImGui::TextUnformatted("shell test panel");
        ImGui::End();
        return duct::Result<void>::Ok();
    }

  private:
    std::string stableName_;
    std::string displayTitle_;
    EditorPanelDesc desc_{};
};

struct ShellUiFixture {
    EditorThemeRuntimeStore theme;
    UiIconRegistry icons;
    UiDrawContext ui{};

    void Init() {
        auto tokens = duct::imgui_theme::EditorThemeRuntimeTokens{};
        ASSERT_TRUE(theme.Apply(tokens).IsOk());
        ASSERT_TRUE(icons
                        .ApplyAtlas(UiIconAtlasDesc{.textureId = 1, .width = 512, .height = 384},
                                    duct::ui_runtime::GeneratedEditorIconManifest())
                        .IsOk());
        ui = UiDrawContext{.theme = &theme, .icons = &icons};
    }
};

} // namespace

TEST(EditorShell, DrawRejectsMissingServices) {
    EditorShell shell;

    auto result = shell.Draw(EditorShellDrawDesc{});

    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError(), ErrorCode::InvalidData);
}

TEST(EditorShell, DrawRejectsMissingUiDrawContext) {
    EditorPanelRegistry panels;
    EditorLayoutManager layout;
    EditorServices services{
        .panels = &panels,
        .layout = &layout,
    };

    EditorShell shell;
    auto result = shell.Draw(EditorShellDrawDesc{.services = &services});

    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError(), ErrorCode::InvalidData);
}

TEST(EditorShell, DrawRejectsUiDrawContextWithoutTheme) {
    UiDrawContext ui{};
    EditorServices services{
        .ui = &ui,
    };

    EditorShell shell;
    auto result = shell.Draw(EditorShellDrawDesc{.services = &services});

    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError(), ErrorCode::InvalidData);
    EXPECT_NE(result.GetMessage().find("theme"), std::string_view::npos);
}

TEST(EditorShell, DrawCreatesStableDockspaceAndAppliesDefaultLayout) {
    ImGuiContextGuard guard;
    EditorPanelRegistry panels;
    ASSERT_TRUE(panels
                    .Register(std::make_unique<ShellTestPanel>("duct.shell.viewport", "Viewport",
                                                               EditorDockSlot::Center))
                    .IsOk());

    EditorMenuRegistry menus;
    duct::editor_framework::EditorCommandRegistry commands;
    EditorLayoutManager layout;
    ShellUiFixture ui;
    ui.Init();
    EditorServices services{
        .ui = &ui.ui,
        .panels = &panels,
        .menus = &menus,
        .commands = &commands,
        .layout = &layout,
        .activeToolName = "select",
    };

    EditorShell shell;
    auto result = shell.Draw(EditorShellDrawDesc{.services = &services});

    ASSERT_TRUE(result.IsOk()) << result.GetMessage();
    EXPECT_NE(shell.LastDockspaceId(), 0u);
    EXPECT_FALSE(layout.NeedsBuiltInDefaultLayout());
}
