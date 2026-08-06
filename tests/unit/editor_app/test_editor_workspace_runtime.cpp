#include "editor-app/app/workspace/editor_workspace_runtime.h"
#include "engine/ui/dgui/dgui_dock_topology.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <type_traits>
#include <variant>

namespace {

using namespace duct::editor;

constexpr auto Host(std::uint64_t value) -> EditorWorkspaceHostId {
    return EditorWorkspaceHostId{value};
}

constexpr auto Window(std::uint64_t value) -> EditorWindowHostId {
    return EditorWindowHostId{value};
}

constexpr auto Workspace(std::uint64_t value) -> EditorWorkspaceInstanceId {
    return EditorWorkspaceInstanceId{value};
}

auto InitialState() -> EditorWorkspaceRuntimeState {
    return {
        .hosts = {{.id = Host(1),
                   .windowHost = Window(11),
                   .orderedTabs = {Workspace(101), Workspace(102), Workspace(103), Workspace(104)},
                   .activeTab = Workspace(102),
                   .primary = true}}};
}

auto CreateRuntime() -> EditorWorkspaceRuntime {
    auto runtime = EditorWorkspaceRuntime::Create(InitialState());
    EXPECT_TRUE(runtime.IsOk()) << runtime.GetError().Message();
    return std::move(runtime).Unwrap();
}

template <typename Effect> auto HasEffect(const EditorWorkspaceRuntimeMutation& mutation) -> bool {
    return std::ranges::any_of(mutation.effects, [](const auto& effect) {
        return std::holds_alternative<Effect>(effect);
    });
}

const auto* FindHost(const EditorWorkspaceRuntimeState& state, EditorWorkspaceHostId id) {
    const auto found =
        std::ranges::find_if(state.hosts, [id](const auto& host) { return host.id == id; });
    return found == state.hosts.end() ? nullptr : &*found;
}

static_assert(!std::is_convertible_v<EditorWorkspaceDragPayload, duct::dgui::DguiDockPaneId>);
static_assert(!std::is_convertible_v<duct::dgui::DguiDockPaneId, EditorWorkspaceDragPayload>);

TEST(EditorWorkspaceRuntime, DetachCreatesTargetBeforeRemovingMiddleSourceTab) {
    auto runtime = CreateRuntime();
    ASSERT_TRUE(runtime.BeginDrag({.workspace = Workspace(102), .sourceHost = Host(1)}).IsOk());
    auto prepared = runtime.PrepareNewHost({.id = Host(2),
                                            .windowHost = Window(22),
                                            .orderedTabs = {},
                                            .activeTab = std::nullopt,
                                            .primary = false});
    ASSERT_TRUE(prepared.IsOk()) << prepared.GetError().Message();
    EXPECT_TRUE(HasEffect<EditorCreateWorkspaceHostEffect>(prepared.Unwrap()));
    EXPECT_EQ(runtime.State().hosts.front().orderedTabs,
              (std::vector{Workspace(101), Workspace(102), Workspace(103), Workspace(104)}));

    auto committed = runtime.ConfirmPreparedHostCreated();
    ASSERT_TRUE(committed.IsOk()) << committed.GetError().Message();
    const auto* primary = FindHost(runtime.State(), Host(1));
    const auto* auxiliary = FindHost(runtime.State(), Host(2));
    ASSERT_NE(primary, nullptr);
    ASSERT_NE(auxiliary, nullptr);
    EXPECT_EQ(primary->orderedTabs, (std::vector{Workspace(101), Workspace(103), Workspace(104)}));
    EXPECT_EQ(primary->activeTab, Workspace(103));
    EXPECT_EQ(auxiliary->orderedTabs, (std::vector{Workspace(102)}));
    EXPECT_EQ(runtime.DragState(), EditorWorkspaceDragSessionState::Idle);
}

TEST(EditorWorkspaceRuntime, FailedTargetCreationLeavesSourceOrderAndActiveTabUntouched) {
    auto runtime = CreateRuntime();
    ASSERT_TRUE(runtime.BeginDrag({.workspace = Workspace(102), .sourceHost = Host(1)}).IsOk());
    ASSERT_TRUE(runtime
                    .PrepareNewHost({.id = Host(2),
                                     .windowHost = Window(22),
                                     .orderedTabs = {},
                                     .activeTab = std::nullopt,
                                     .primary = false})
                    .IsOk());
    ASSERT_TRUE(runtime.RejectPreparedHostCreation().IsOk());
    ASSERT_EQ(runtime.State().hosts.size(), 1U);
    EXPECT_EQ(runtime.State().hosts.front().orderedTabs,
              (std::vector{Workspace(101), Workspace(102), Workspace(103), Workspace(104)}));
    EXPECT_EQ(runtime.State().hosts.front().activeTab, Workspace(102));
    EXPECT_EQ(runtime.DragState(), EditorWorkspaceDragSessionState::Idle);
}

TEST(EditorWorkspaceRuntime, InvalidDetachTargetDoesNotPoisonTheActiveDragSession) {
    auto runtime = CreateRuntime();
    ASSERT_TRUE(runtime.BeginDrag({.workspace = Workspace(102), .sourceHost = Host(1)}).IsOk());
    auto invalid = runtime.PrepareNewHost({.id = Host(2),
                                           .windowHost = Window(22),
                                           .orderedTabs = {},
                                           .activeTab = std::nullopt,
                                           .primary = false},
                                          1);
    EXPECT_TRUE(invalid.IsErr());
    EXPECT_EQ(runtime.DragState(), EditorWorkspaceDragSessionState::Dragging);

    auto valid = runtime.PrepareNewHost({.id = Host(2),
                                         .windowHost = Window(22),
                                         .orderedTabs = {},
                                         .activeTab = std::nullopt,
                                         .primary = false});
    EXPECT_TRUE(valid.IsOk()) << valid.GetError().Message();
}

TEST(EditorWorkspaceRuntime, AbortingAnAlreadyCreatedTargetRequestsItsDestructionOnly) {
    auto runtime = CreateRuntime();
    ASSERT_TRUE(runtime.BeginDrag({.workspace = Workspace(102), .sourceHost = Host(1)}).IsOk());
    ASSERT_TRUE(runtime
                    .PrepareNewHost({.id = Host(2),
                                     .windowHost = Window(22),
                                     .orderedTabs = {},
                                     .activeTab = std::nullopt,
                                     .primary = false})
                    .IsOk());
    auto aborted = runtime.AbortPreparedHostAfterCreation();
    ASSERT_TRUE(aborted.IsOk()) << aborted.GetError().Message();
    EXPECT_TRUE(HasEffect<EditorDestroyWorkspaceHostEffect>(aborted.Unwrap()));
    ASSERT_EQ(runtime.State().hosts.size(), 1U);
    EXPECT_EQ(runtime.State().hosts.front().orderedTabs,
              (std::vector{Workspace(101), Workspace(102), Workspace(103), Workspace(104)}));
}

TEST(EditorWorkspaceRuntime, ReordersWithinOneHostWithoutCreatingOrDestroyingWindows) {
    auto runtime = CreateRuntime();
    ASSERT_TRUE(runtime.BeginDrag({.workspace = Workspace(103), .sourceHost = Host(1)}).IsOk());
    auto reordered = runtime.DropOnExistingHost(Host(1), 0);
    ASSERT_TRUE(reordered.IsOk()) << reordered.GetError().Message();
    EXPECT_FALSE(HasEffect<EditorCreateWorkspaceHostEffect>(reordered.Unwrap()));
    EXPECT_FALSE(HasEffect<EditorDestroyWorkspaceHostEffect>(reordered.Unwrap()));
    EXPECT_EQ(runtime.State().hosts.front().orderedTabs,
              (std::vector{Workspace(103), Workspace(101), Workspace(102), Workspace(104)}));
}

TEST(EditorWorkspaceRuntime, DragBackMergesAtInsertionIndexAndDestroysEmptyAuxiliaryHost) {
    auto runtime = CreateRuntime();
    ASSERT_TRUE(runtime.BeginDrag({.workspace = Workspace(102), .sourceHost = Host(1)}).IsOk());
    ASSERT_TRUE(runtime
                    .PrepareNewHost({.id = Host(2),
                                     .windowHost = Window(22),
                                     .orderedTabs = {},
                                     .activeTab = std::nullopt,
                                     .primary = false})
                    .IsOk());
    ASSERT_TRUE(runtime.ConfirmPreparedHostCreated().IsOk());

    ASSERT_TRUE(runtime.BeginDrag({.workspace = Workspace(102), .sourceHost = Host(2)}).IsOk());
    auto merged = runtime.DropOnExistingHost(Host(1), 1);
    ASSERT_TRUE(merged.IsOk()) << merged.GetError().Message();
    EXPECT_TRUE(HasEffect<EditorDestroyWorkspaceHostEffect>(merged.Unwrap()));
    ASSERT_EQ(runtime.State().hosts.size(), 1U);
    EXPECT_EQ(runtime.State().hosts.front().orderedTabs,
              (std::vector{Workspace(101), Workspace(102), Workspace(103), Workspace(104)}));
}

TEST(EditorWorkspaceRuntime, ClosingAuxiliaryReturnsTabsToPrimaryInOrder) {
    EditorWorkspaceRuntimeState state = InitialState();
    state.hosts.front().orderedTabs = {Workspace(101), Workspace(102)};
    state.hosts.front().activeTab = Workspace(101);
    state.hosts.push_back({.id = Host(2),
                           .windowHost = Window(22),
                           .orderedTabs = {Workspace(103), Workspace(104)},
                           .activeTab = Workspace(104),
                           .primary = false});
    auto created = EditorWorkspaceRuntime::Create(std::move(state));
    ASSERT_TRUE(created.IsOk()) << created.GetError().Message();
    auto runtime = std::move(created).Unwrap();
    auto closed = runtime.CloseAuxiliaryHost(Host(2));
    ASSERT_TRUE(closed.IsOk()) << closed.GetError().Message();
    EXPECT_TRUE(HasEffect<EditorDestroyWorkspaceHostEffect>(closed.Unwrap()));
    EXPECT_EQ(runtime.State().hosts.front().orderedTabs,
              (std::vector{Workspace(101), Workspace(102), Workspace(103), Workspace(104)}));
}

TEST(EditorWorkspaceRuntime, EmptyPrimaryCanRestoreCanonicalWorkspaceSet) {
    EditorWorkspaceRuntimeState state{
        .hosts = {{.id = Host(1),
                   .windowHost = Window(11),
                   .orderedTabs = {},
                   .activeTab = std::nullopt,
                   .primary = true},
                  {.id = Host(2),
                   .windowHost = Window(22),
                   .orderedTabs = {Workspace(102)},
                   .activeTab = Workspace(102),
                   .primary = false}},
    };
    auto created = EditorWorkspaceRuntime::Create(std::move(state));
    ASSERT_TRUE(created.IsOk()) << created.GetError().Message();
    auto runtime = std::move(created).Unwrap();
    const std::array canonical{Workspace(101), Workspace(102), Workspace(103), Workspace(104)};
    auto restored = runtime.RestoreWorkspacesToPrimary(canonical);
    ASSERT_TRUE(restored.IsOk()) << restored.GetError().Message();
    ASSERT_EQ(runtime.State().hosts.size(), 1U);
    EXPECT_EQ(runtime.State().hosts.front().orderedTabs,
              (std::vector{Workspace(101), Workspace(102), Workspace(103), Workspace(104)}));
    EXPECT_EQ(runtime.State().hosts.front().activeTab, Workspace(101));
}

} // namespace
