#include "engine/ui/editor_tools/editor_tool_manager.h"
#include "engine/ui/editor_tools/translate_tool.h"

#include "engine/ui/editor_framework/edit_context.h"
#include "engine/ui/editor_framework/editor_input_system.h"

#include <gtest/gtest.h>

#include <memory>
#include <span>
#include <string>
#include <string_view>

namespace {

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
        if (desc.gizmoObservation != nullptr) {
            desc.gizmoObservation->available = writeAvailable;
            desc.gizmoObservation->usingGizmo = writeUsing;
            desc.gizmoObservation->changed = writeChanged;
        }
        return duct::Result<void>::Ok();
    }

    [[nodiscard]] auto Name() const noexcept -> std::string_view override { return name_; }

    bool writeHovered = false;
    bool writeActive = false;
    bool writeAvailable = false;
    bool writeUsing = false;
    bool writeChanged = false;

  private:
    std::string name_;
};

} // namespace

TEST(EditorToolManager, ActivateSwitchesTheActiveTool) {
    duct::editor::EditorToolManager manager;
    ASSERT_TRUE(manager.Register(std::make_unique<FakeTool>("one")).IsOk());
    ASSERT_TRUE(manager.Register(std::make_unique<FakeTool>("two")).IsOk());
    ASSERT_TRUE(manager.Activate("one").IsOk());
    auto switched = manager.Activate("two");
    ASSERT_TRUE(switched.IsOk()) << switched.GetError().Message();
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

TEST(EditorToolManager, TickRecordsThisFrameGizmoClaimAndObservation) {
    duct::editor::EditorToolManager manager;
    auto tool = std::make_unique<ClaimTool>("select");
    auto* claimTool = tool.get();
    ASSERT_TRUE(manager.Register(std::move(tool)).IsOk());
    ASSERT_TRUE(manager.Activate("select").IsOk());
    claimTool->writeHovered = true;
    claimTool->writeActive = true;
    claimTool->writeAvailable = true;
    claimTool->writeUsing = true;
    claimTool->writeChanged = true;

    duct::editor::EditorToolFrameDesc desc{};
    auto tick = manager.Tick(desc);
    ASSERT_TRUE(tick.IsOk()) << tick.GetError().Message();
    EXPECT_TRUE(manager.ViewportGizmoClaim().hovered);
    EXPECT_TRUE(manager.ViewportGizmoClaim().active);
    EXPECT_TRUE(manager.LastGizmoObservation().available);
    EXPECT_TRUE(manager.LastGizmoObservation().usingGizmo);
    EXPECT_TRUE(manager.LastGizmoObservation().changed);

    claimTool->writeHovered = false;
    claimTool->writeActive = false;
    claimTool->writeAvailable = false;
    claimTool->writeUsing = false;
    claimTool->writeChanged = false;
    auto cleared = manager.Tick(desc);
    ASSERT_TRUE(cleared.IsOk()) << cleared.GetError().Message();
    EXPECT_FALSE(manager.ViewportGizmoClaim().hovered);
    EXPECT_FALSE(manager.ViewportGizmoClaim().active);
    EXPECT_FALSE(manager.LastGizmoObservation().available);
    EXPECT_FALSE(manager.LastGizmoObservation().usingGizmo);
}

TEST(EditorToolManager, TickWithNoSelectionDoesNotRequireACanvas) {
    duct::editor::EditorToolManager manager;
    ASSERT_TRUE(manager.Register(std::make_unique<duct::editor::TranslateTool>()).IsOk());
    ASSERT_TRUE(manager.Activate("translate").IsOk());

    duct::editor_framework::EditContext editContext{};
    duct::editor::EditorToolFrameDesc desc{};
    desc.editContext = &editContext;
    auto tick = manager.Tick(desc);
    ASSERT_TRUE(tick.IsOk()) << tick.GetError().Message();
    EXPECT_FALSE(manager.LastGizmoObservation().available);
    EXPECT_FALSE(manager.LastGizmoObservation().usingGizmo);
}
