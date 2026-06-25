#include "engine/ui/editor_framework/editor_command_registry.h"
#include "engine/ui/editor_framework/editor_menu_registry.h"
#include "engine/ui/editor_framework/editor_panel_registry.h"
#include "engine/ui/editor_framework/editor_services.h"

#include "engine/core/error/error_code.h"

#include <imgui.h>

#include <gtest/gtest.h>

#include <cstdint>
#include <memory>
#include <string>
#include <string_view>

namespace {

using duct::ErrorCode;
using duct::editor_framework::EditorCommandDesc;
using duct::editor_framework::EditorCommandId;
using duct::editor_framework::EditorCommandInvokeContext;
using duct::editor_framework::EditorCommandRegistry;
using duct::editor_framework::EditorDockSlot;
using duct::editor_framework::EditorMenuContext;
using duct::editor_framework::EditorMenuItemDesc;
using duct::editor_framework::EditorMenuRegistry;
using duct::editor_framework::EditorPanelContext;
using duct::editor_framework::EditorPanelDesc;
using duct::editor_framework::EditorPanelId;
using duct::editor_framework::EditorPanelRegistry;
using duct::editor_framework::IEditorCommandHandler;
using duct::editor_framework::IEditorPanel;
using duct::editor_framework::PlannedStubPanel;

// ---- Test panels ----

class TestPanel final : public IEditorPanel {
  public:
    explicit TestPanel(std::string stableName, std::string displayTitle, int& drawCount)
        : stableName_(std::move(stableName)), displayTitle_(std::move(displayTitle)),
          drawCount_(drawCount) {
        desc_.stableName = stableName_;
        desc_.displayTitle = displayTitle_;
        desc_.defaultDockSlot = EditorDockSlot::Center;
        desc_.openByDefault = true;
    }

    [[nodiscard]] auto Desc() const noexcept -> const EditorPanelDesc& override { return desc_; }
    auto Draw(EditorPanelContext& /*ctx*/) -> duct::Result<void> override {
        ++drawCount_;
        return duct::Result<void>::Ok();
    }

  private:
    std::string stableName_;
    std::string displayTitle_;
    int& drawCount_;
    EditorPanelDesc desc_{};
};

// ---- Test command handler ----

class CountingCommandHandler final : public IEditorCommandHandler {
  public:
    auto Execute(EditorCommandInvokeContext& /*ctx*/) -> duct::Result<void> override {
        ++count_;
        return duct::Result<void>::Ok();
    }
    [[nodiscard]] auto Count() const noexcept -> int { return count_; }

  private:
    int count_ = 0;
};

// ---- ImGui context guard ----

class ImGuiContextGuard {
  public:
    ImGuiContextGuard() {
        IMGUI_CHECKVERSION();
        ctx_ = ImGui::CreateContext();
        ImGui::SetCurrentContext(ctx_);
        ImGui::GetIO().Fonts->AddFontDefault();
        // Build the font atlas so ImGui::Begin/EndFrame can render text.
        unsigned char* px = nullptr;
        int w = 0;
        int h = 0;
        ImGui::GetIO().Fonts->GetTexDataAsRGBA32(&px, &w, &h);
        ImGui::GetIO().Fonts->SetTexID(static_cast<ImTextureID>(1));
        ImGui::GetIO().DisplaySize = ImVec2(100.0f, 100.0f);
        ImGui::GetIO().DeltaTime = 1.0f / 60.0f;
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
    ImGuiContextGuard(ImGuiContextGuard&&) = delete;
    auto operator=(ImGuiContextGuard&&) -> ImGuiContextGuard& = delete;

  private:
    ImGuiContext* ctx_ = nullptr;
};

} // namespace

// ============ EditorPanelRegistry ============

TEST(EditorPanelRegistry, RegisterReturnsValidId) {
    EditorPanelRegistry registry;
    int drawCount = 0;
    auto id = registry.Register(std::make_unique<TestPanel>("duct.test.panel", "Test", drawCount));
    ASSERT_TRUE(id.IsOk()) << id.GetMessage();
    EXPECT_TRUE(id.Unwrap().IsValid());
    EXPECT_NE(id.Unwrap().value, 0u);
}

TEST(EditorPanelRegistry, FindByStableNameReturnsId) {
    EditorPanelRegistry registry;
    int drawCount = 0;
    ASSERT_TRUE(registry.Register(std::make_unique<TestPanel>("duct.test.panel", "Test", drawCount))
                    .IsOk());
    auto found = registry.Find("duct.test.panel");
    ASSERT_TRUE(found.IsOk()) << found.GetMessage();
    EXPECT_TRUE(found.Unwrap().IsValid());
}

TEST(EditorPanelRegistry, FindUnknownReturnsErr) {
    EditorPanelRegistry registry;
    auto found = registry.Find("duct.does.not.exist");
    ASSERT_TRUE(found.IsErr());
    EXPECT_EQ(found.GetError(), ErrorCode::InvalidData);
}

TEST(EditorPanelRegistry, DuplicateStableNameReturnsErr) {
    EditorPanelRegistry registry;
    int drawCount = 0;
    ASSERT_TRUE(
        registry.Register(std::make_unique<TestPanel>("duct.dup", "Dup", drawCount)).IsOk());
    auto second = registry.Register(std::make_unique<TestPanel>("duct.dup", "Dup2", drawCount));
    ASSERT_TRUE(second.IsErr());
    EXPECT_EQ(second.GetError(), ErrorCode::AlreadyExists);
}

TEST(EditorPanelRegistry, EmptyDisplayTitleReturnsErr) {
    EditorPanelRegistry registry;
    int drawCount = 0;
    auto result = registry.Register(std::make_unique<TestPanel>("duct.empty.title", "", drawCount));

    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError(), ErrorCode::InvalidData);
}

TEST(EditorPanelRegistry, RegistrySurvivesPanelDestruction) {
    // Verify the registry copies stableName/displayTitle — after the panel
    // object is destroyed (moved into registry), Find still works.
    EditorPanelRegistry registry;
    {
        int drawCount = 0;
        auto panel = std::make_unique<TestPanel>("duct.lifetime", "Life", drawCount);
        ASSERT_TRUE(registry.Register(std::move(panel)).IsOk());
    } // panel unique_ptr moved into registry; original gone
    auto found = registry.Find("duct.lifetime");
    ASSERT_TRUE(found.IsOk()) << found.GetMessage();
}

TEST(EditorPanelRegistry, RegistryOwnedDescViewsStayValidAcrossGrowth) {
    EditorPanelRegistry registry;
    int drawCount = 0;

    for (int i = 0; i < 32; ++i) {
        const std::string stableName = "duct.registry.panel." + std::to_string(i);
        const std::string displayTitle = "Registry Panel " + std::to_string(i);
        ASSERT_TRUE(
            registry.Register(std::make_unique<TestPanel>(stableName, displayTitle, drawCount))
                .IsOk());
    }

    auto desc = registry.FindDesc("duct.registry.panel.0");
    ASSERT_TRUE(desc.IsOk()) << desc.GetMessage();
    EXPECT_EQ(desc.Unwrap()->stableName, "duct.registry.panel.0");
    EXPECT_EQ(desc.Unwrap()->displayTitle, "Registry Panel 0");

    auto label = registry.StableLabel("duct.registry.panel.0");
    ASSERT_TRUE(label.IsOk()) << label.GetMessage();
    EXPECT_EQ(label.Unwrap(), "Registry Panel 0###duct.registry.panel.0");
}

TEST(EditorPanelRegistry, GetByHandleReturnsPanel) {
    EditorPanelRegistry registry;
    int drawCount = 0;
    auto id = registry.Register(std::make_unique<TestPanel>("duct.get", "Get", drawCount));
    ASSERT_TRUE(id.IsOk());
    auto* panel = registry.Get(id.Unwrap());
    ASSERT_NE(panel, nullptr);
    EXPECT_EQ(panel->Desc().stableName, "duct.get");
}

TEST(EditorPanelRegistry, GetInvalidHandleReturnsNull) {
    EditorPanelRegistry registry;
    EXPECT_EQ(registry.Get(EditorPanelId{0}), nullptr);
    EXPECT_EQ(registry.Get(EditorPanelId{999999}), nullptr);
}

TEST(EditorPanelRegistry, DrawAllCallsEachPanel) {
    EditorPanelRegistry registry;
    int countA = 0;
    int countB = 0;
    ASSERT_TRUE(registry.Register(std::make_unique<TestPanel>("duct.a", "A", countA)).IsOk());
    ASSERT_TRUE(registry.Register(std::make_unique<TestPanel>("duct.b", "B", countB)).IsOk());
    EditorPanelContext ctx{};
    auto result = registry.DrawAll(ctx);
    ASSERT_TRUE(result.IsOk()) << result.GetMessage();
    EXPECT_EQ(countA, 1);
    EXPECT_EQ(countB, 1);
}

// ---- PlannedStubPanel ----

TEST(PlannedStubPanel, DescReturnsStableViews) {
    EditorPanelDesc desc{.stableName = "duct.stub",
                         .displayTitle = "Stub",
                         .defaultDockSlot = EditorDockSlot::Left,
                         .openByDefault = false};
    PlannedStubPanel panel(desc, "PR 10a");
    EXPECT_EQ(panel.Desc().stableName, "duct.stub");
    EXPECT_EQ(panel.Desc().displayTitle, "Stub");
    EXPECT_EQ(panel.Desc().defaultDockSlot, EditorDockSlot::Left);
    EXPECT_FALSE(panel.Desc().openByDefault);
}

TEST(PlannedStubPanel, DrawSucceedsWithContext) {
    ImGuiContextGuard guard;
    EditorPanelDesc desc{.stableName = "duct.stub.draw", .displayTitle = "Stub"};
    PlannedStubPanel panel(desc, "PR 10a");
    EditorPanelContext ctx{};
    auto result = panel.Draw(ctx);
    ASSERT_TRUE(result.IsOk()) << result.GetMessage();
}

TEST(PlannedStubPanel, DrawWithFutureDependenciesSucceeds) {
    ImGuiContextGuard guard;
    EditorPanelDesc desc{.stableName = "duct.content_browser_stub",
                         .displayTitle = "Content Browser"};
    PlannedStubPanel panel(desc, "duct_editor_content", "Asset Browser / Thumbnail Cache — E8");
    EditorPanelContext ctx{};
    auto result = panel.Draw(ctx);
    ASSERT_TRUE(result.IsOk()) << result.GetMessage();
}

// ============ EditorCommandRegistry ============

TEST(EditorCommandRegistry, RegisterReturnsValidId) {
    EditorCommandRegistry registry;
    auto id = registry.Register(EditorCommandDesc{.stableName = "duct.test.cmd",
                                                  .displayName = "Test",
                                                  .defaultActionName = ""},
                                std::make_unique<CountingCommandHandler>());
    ASSERT_TRUE(id.IsOk()) << id.GetMessage();
    EXPECT_TRUE(id.Unwrap().IsValid());
}

TEST(EditorCommandRegistry, FindByStableNameReturnsId) {
    EditorCommandRegistry registry;
    ASSERT_TRUE(registry
                    .Register(EditorCommandDesc{.stableName = "duct.find",
                                                .displayName = "Find",
                                                .defaultActionName = ""},
                              std::make_unique<CountingCommandHandler>())
                    .IsOk());
    auto found = registry.Find("duct.find");
    ASSERT_TRUE(found.IsOk()) << found.GetMessage();
}

TEST(EditorCommandRegistry, FindUnknownReturnsErr) {
    EditorCommandRegistry registry;
    auto found = registry.Find("duct.unknown.cmd");
    ASSERT_TRUE(found.IsErr());
    EXPECT_EQ(found.GetError(), ErrorCode::InvalidData);
}

TEST(EditorCommandRegistry, DuplicateStableNameReturnsErr) {
    EditorCommandRegistry registry;
    ASSERT_TRUE(registry
                    .Register(EditorCommandDesc{.stableName = "duct.dup",
                                                .displayName = "Dup",
                                                .defaultActionName = ""},
                              std::make_unique<CountingCommandHandler>())
                    .IsOk());
    auto second = registry.Register(
        EditorCommandDesc{.stableName = "duct.dup", .displayName = "Dup2", .defaultActionName = ""},
        std::make_unique<CountingCommandHandler>());
    ASSERT_TRUE(second.IsErr());
    EXPECT_EQ(second.GetError(), ErrorCode::AlreadyExists);
}

TEST(EditorCommandRegistry, ExecuteInvokesHandler) {
    EditorCommandRegistry registry;
    auto* handler = new CountingCommandHandler();
    auto id = registry.Register(EditorCommandDesc{.stableName = "duct.exec",
                                                  .displayName = "Exec",
                                                  .defaultActionName = ""},
                                std::unique_ptr<CountingCommandHandler>(handler));
    ASSERT_TRUE(id.IsOk());
    EditorCommandInvokeContext ctx{};
    ASSERT_TRUE(registry.Execute(id.Unwrap(), ctx).IsOk());
    EXPECT_EQ(handler->Count(), 1);
}

TEST(EditorCommandRegistry, ExecuteUnknownIdReturnsErr) {
    EditorCommandRegistry registry;
    EditorCommandInvokeContext ctx{};
    auto result = registry.Execute(EditorCommandId{999999}, ctx);
    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError(), ErrorCode::InvalidData);
}

TEST(EditorCommandRegistry, GetReturnsDesc) {
    EditorCommandRegistry registry;
    ASSERT_TRUE(registry
                    .Register(EditorCommandDesc{.stableName = "duct.get",
                                                .displayName = "Get",
                                                .defaultActionName = "duct.action.get"},
                              std::make_unique<CountingCommandHandler>())
                    .IsOk());
    auto found = registry.Find("duct.get");
    ASSERT_TRUE(found.IsOk());
    const auto* desc = registry.Get(found.Unwrap());
    ASSERT_NE(desc, nullptr);
    EXPECT_EQ(desc->stableName, "duct.get");
    EXPECT_EQ(desc->displayName, "Get");
    EXPECT_EQ(desc->defaultActionName, "duct.action.get");
}

// ============ EditorMenuRegistry ============

TEST(EditorMenuRegistry, RegisterMenuItemSucceeds) {
    EditorMenuRegistry registry;
    auto result = registry.RegisterMenuItem(EditorMenuItemDesc{
        .command = EditorCommandId{1},
        .path = "File/Save",
        .label = "Save",
        .shortcut = "Ctrl+S",
        .order = 0,
    });
    ASSERT_TRUE(result.IsOk()) << result.GetMessage();
}

TEST(EditorMenuRegistry, DuplicatePathCommandReturnsErr) {
    EditorMenuRegistry registry;
    const EditorCommandId cmd{1};
    ASSERT_TRUE(registry
                    .RegisterMenuItem(EditorMenuItemDesc{
                        .command = cmd, .path = "File/Save", .label = "Save", .shortcut = "Ctrl+S"})
                    .IsOk());
    auto dup = registry.RegisterMenuItem(EditorMenuItemDesc{
        .command = cmd, .path = "File/Save", .label = "Save2", .shortcut = "Ctrl+S"});
    ASSERT_TRUE(dup.IsErr());
    EXPECT_EQ(dup.GetError(), ErrorCode::AlreadyExists);
}

TEST(EditorMenuRegistry, DrawMenuItemsSucceedsWithOpenMenuBar) {
    ImGuiContextGuard guard;
    EditorMenuRegistry registry;
    ASSERT_TRUE(registry
                    .RegisterMenuItem(EditorMenuItemDesc{
                        .command = EditorCommandId{1},
                        .path = "File/Save",
                        .label = "Save",
                        .shortcut = "Ctrl+S",
                        .order = 0,
                    })
                    .IsOk());
    EditorMenuContext ctx{};
    duct::Result<void> result = duct::Result<void>::Ok();
    ImGui::Begin("Menu Registry Test", nullptr, ImGuiWindowFlags_MenuBar);
    ASSERT_TRUE(ImGui::BeginMenuBar());
    result = registry.DrawMenuItems(ctx);
    ImGui::EndMenuBar();
    ImGui::End();
    ASSERT_TRUE(result.IsOk()) << result.GetMessage();
}

TEST(EditorMenuRegistry, DrawMenuItemsEmptyRegistryIsOk) {
    ImGuiContextGuard guard;
    EditorMenuRegistry registry;
    EditorMenuContext ctx{};
    duct::Result<void> result = duct::Result<void>::Ok();
    ImGui::Begin("Empty Menu Registry Test", nullptr, ImGuiWindowFlags_MenuBar);
    ASSERT_TRUE(ImGui::BeginMenuBar());
    result = registry.DrawMenuItems(ctx);
    ImGui::EndMenuBar();
    ImGui::End();
    ASSERT_TRUE(result.IsOk());
}
