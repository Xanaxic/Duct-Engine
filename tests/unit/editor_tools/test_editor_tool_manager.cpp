#include "engine/ui/editor_tools/editor_tool_manager.h"

#include "engine/ui/editor_framework/editor_command_context.h"
#include "engine/ui/editor_framework/editor_command_stack.h"
#include "engine/ui/editor_framework/editor_document.h"
#include "engine/ui/editor_framework/editor_input_system.h"

#include <gtest/gtest.h>

#include <filesystem>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>

namespace {

class FakeCommandContext final : public duct::editor_framework::IEditorCommandContext {
  public:
    [[nodiscard]] auto DocumentType() const noexcept
        -> duct::editor_framework::EditorDocumentType override {
        return duct::editor_framework::EditorDocumentType::Scene;
    }
};

class FakeDocument final : public duct::editor_framework::IEditorDocument {
  public:
    [[nodiscard]] auto Id() const noexcept -> duct::editor_framework::EditorDocumentId override {
        return duct::editor_framework::EditorDocumentId::FromTransient(
            duct::editor_framework::EditorDocumentType::Scene, 1);
    }

    [[nodiscard]] auto Type() const noexcept
        -> duct::editor_framework::EditorDocumentType override {
        return duct::editor_framework::EditorDocumentType::Scene;
    }

    [[nodiscard]] auto DisplayName() const noexcept -> std::string_view override { return "Fake"; }

    [[nodiscard]] auto SourcePath() const noexcept
        -> std::optional<std::filesystem::path> override {
        return std::nullopt;
    }

    [[nodiscard]] auto Save() -> duct::Result<void> override { return duct::Result<void>::Ok(); }

    [[nodiscard]] auto IsDirty() const noexcept -> bool override { return false; }

    [[nodiscard]] auto CommandStack() noexcept
        -> duct::editor_framework::EditorCommandStack& override {
        return commandStack_;
    }

    [[nodiscard]] auto CommandContext() noexcept
        -> duct::editor_framework::IEditorCommandContext& override {
        return context_;
    }

  private:
    duct::editor_framework::EditorCommandStack commandStack_{};
    FakeCommandContext context_{};
};

class FakeTool final : public duct::editor::IEditorTool {
  public:
    explicit FakeTool(std::string_view name) : name_(name) {}

    [[nodiscard]] auto Tick(const duct::editor::EditorToolFrameDesc& /*desc*/)
        -> duct::Result<void> override {
        ++tickCount;
        return duct::Result<void>::Ok();
    }

    [[nodiscard]] auto Name() const noexcept -> std::string_view override { return name_; }

    int tickCount = 0;

  private:
    std::string name_;
};

class ClaimTool final : public duct::editor::IEditorTool {
  public:
    explicit ClaimTool(std::string_view name) : name_(name) {}

    [[nodiscard]] auto Tick(const duct::editor::EditorToolFrameDesc& desc)
        -> duct::Result<void> override {
        if (desc.gizmoClaim != nullptr) {
            desc.gizmoClaim->hovered = writeHovered;
            desc.gizmoClaim->active = writeActive;
        }
        return duct::Result<void>::Ok();
    }

    [[nodiscard]] auto Name() const noexcept -> std::string_view override { return name_; }

    bool writeHovered = false;
    bool writeActive = false;

  private:
    std::string name_;
};

} // namespace

TEST(EditorToolManager, ActivateCancelsActiveTransactionBeforeSwitchingTool) {
    duct::editor::EditorToolManager manager;
    ASSERT_TRUE(manager.Register(std::make_unique<FakeTool>("one")).IsOk());
    ASSERT_TRUE(manager.Register(std::make_unique<FakeTool>("two")).IsOk());
    ASSERT_TRUE(manager.Activate("one").IsOk());

    FakeDocument document;
    auto begin = manager.Transaction().Begin(document, {"Fake"});
    ASSERT_TRUE(begin.IsOk()) << begin.GetError().Message();
    ASSERT_TRUE(manager.Transaction().IsActive());

    auto switched = manager.Activate("two");
    ASSERT_TRUE(switched.IsOk()) << switched.GetError().Message();
    EXPECT_FALSE(manager.Transaction().IsActive());
    EXPECT_EQ(manager.ActiveToolName(), "two");
}

TEST(EditorToolManager, TickDoesNotSwitchToolsFromActionStates) {
    duct::editor::EditorToolManager manager;
    auto select = std::make_unique<FakeTool>("select");
    auto* selectPtr = select.get();
    ASSERT_TRUE(manager.Register(std::move(select)).IsOk());
    ASSERT_TRUE(manager.Register(std::make_unique<FakeTool>("translate")).IsOk());
    ASSERT_TRUE(manager.Activate("select").IsOk());

    const duct::editor_framework::EditorActionState state{
        .action = duct::editor_framework::EditorActionId{1},
        .kind = duct::editor_framework::EditorActionKind::Trigger,
        .pressed = true,
    };
    duct::editor::EditorToolFrameDesc desc{};
    desc.actionStates = std::span<const duct::editor_framework::EditorActionState>(&state, 1);

    auto tick = manager.Tick(desc);
    ASSERT_TRUE(tick.IsOk()) << tick.GetError().Message();
    EXPECT_EQ(manager.ActiveToolName(), "select");
    EXPECT_EQ(selectPtr->tickCount, 1);
}

TEST(EditorToolManager, TickRecordsThisFrameGizmoClaim) {
    duct::editor::EditorToolManager manager;
    auto tool = std::make_unique<ClaimTool>("select");
    auto* claimTool = tool.get();
    ASSERT_TRUE(manager.Register(std::move(tool)).IsOk());
    ASSERT_TRUE(manager.Activate("select").IsOk());
    claimTool->writeHovered = true;
    claimTool->writeActive = true;

    duct::editor::EditorToolFrameDesc desc{};
    auto tick = manager.Tick(desc);
    ASSERT_TRUE(tick.IsOk()) << tick.GetError().Message();
    EXPECT_TRUE(manager.ViewportGizmoClaim().hovered);
    EXPECT_TRUE(manager.ViewportGizmoClaim().active);

    claimTool->writeHovered = false;
    claimTool->writeActive = false;
    auto cleared = manager.Tick(desc);
    ASSERT_TRUE(cleared.IsOk()) << cleared.GetError().Message();
    EXPECT_FALSE(manager.ViewportGizmoClaim().hovered);
    EXPECT_FALSE(manager.ViewportGizmoClaim().active);
}
