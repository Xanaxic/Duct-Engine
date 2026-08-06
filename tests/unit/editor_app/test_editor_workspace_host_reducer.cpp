#include "editor-app/app/workspace/editor_workspace_host_reducer.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <cstdint>
#include <initializer_list>
#include <optional>
#include <span>
#include <type_traits>
#include <variant>
#include <vector>

namespace {

using namespace duct::editor;

static_assert(!std::is_convertible_v<EditorWindowHostId, EditorWorkspaceHostId>);
static_assert(!std::is_convertible_v<EditorWorkspaceHostId, EditorWorkspaceInstanceId>);

constexpr auto HostId(std::uint64_t value) -> EditorWorkspaceHostId {
    return EditorWorkspaceHostId{value};
}

constexpr auto WindowId(std::uint64_t value) -> EditorWindowHostId {
    return EditorWindowHostId{value};
}

constexpr auto WorkspaceId(std::uint64_t value) -> EditorWorkspaceInstanceId {
    return EditorWorkspaceInstanceId{value};
}

auto Host(std::uint64_t id, std::uint64_t window, std::initializer_list<std::uint64_t> tabs,
          std::optional<std::uint64_t> active, bool primary) -> EditorWorkspaceHostState {
    EditorWorkspaceHostState host{
        .id = HostId(id),
        .windowHost = WindowId(window),
        .primary = primary,
    };
    for (const std::uint64_t tab : tabs) {
        host.orderedTabs.push_back(WorkspaceId(tab));
    }
    if (active.has_value()) {
        host.activeTab = WorkspaceId(*active);
    }
    return host;
}

auto FindHost(const EditorWorkspaceRuntimeState& state, EditorWorkspaceHostId id)
    -> const EditorWorkspaceHostState* {
    const auto found = std::find_if(state.hosts.begin(), state.hosts.end(),
                                    [id](const auto& host) { return host.id == id; });
    return found != state.hosts.end() ? &*found : nullptr;
}

template <typename Effect>
auto HasEffect(std::span<const EditorWorkspaceHostEffect> effects) -> bool {
    return std::ranges::any_of(effects, [](const EditorWorkspaceHostEffect& effect) {
        return std::holds_alternative<Effect>(effect);
    });
}

TEST(EditorWorkspaceHostReducer, RemovingMiddleActiveTabSelectsNewSameIndex) {
    const EditorWorkspaceRuntimeState state{
        .hosts = {Host(1, 11, {101, 102, 103}, 102, true), Host(2, 12, {}, std::nullopt, false)},
    };

    auto reduced = ReduceEditorWorkspaceHostAction(
        state, EditorWorkspaceMoveRequest{.workspace = WorkspaceId(102),
                                          .sourceHost = HostId(1),
                                          .targetHost = HostId(2),
                                          .targetIndex = 0});

    ASSERT_TRUE(reduced.IsOk()) << reduced.GetError().Message();
    const auto* source = FindHost(reduced.Unwrap().next, HostId(1));
    ASSERT_NE(source, nullptr);
    EXPECT_EQ(source->orderedTabs, (std::vector{WorkspaceId(101), WorkspaceId(103)}));
    EXPECT_EQ(source->activeTab, WorkspaceId(103));
}

TEST(EditorWorkspaceHostReducer, RemovingLastActiveTabSelectsPreviousLastItem) {
    const EditorWorkspaceRuntimeState state{
        .hosts = {Host(1, 11, {101, 102, 103}, 103, true), Host(2, 12, {}, std::nullopt, false)},
    };

    auto reduced = ReduceEditorWorkspaceHostAction(
        state, EditorWorkspaceMoveRequest{.workspace = WorkspaceId(103),
                                          .sourceHost = HostId(1),
                                          .targetHost = HostId(2),
                                          .targetIndex = 0});

    ASSERT_TRUE(reduced.IsOk()) << reduced.GetError().Message();
    const auto* source = FindHost(reduced.Unwrap().next, HostId(1));
    ASSERT_NE(source, nullptr);
    EXPECT_EQ(source->activeTab, WorkspaceId(102));
}

TEST(EditorWorkspaceHostReducer, MovingOnlyPrimaryTabKeepsEmptyPrimaryHost) {
    const EditorWorkspaceRuntimeState state{
        .hosts = {Host(1, 11, {101}, 101, true), Host(2, 12, {102}, 102, false)},
    };

    auto reduced = ReduceEditorWorkspaceHostAction(
        state, EditorWorkspaceMoveRequest{.workspace = WorkspaceId(101),
                                          .sourceHost = HostId(1),
                                          .targetHost = HostId(2),
                                          .targetIndex = 1});

    ASSERT_TRUE(reduced.IsOk()) << reduced.GetError().Message();
    const auto& value = reduced.Unwrap();
    const auto* primary = FindHost(value.next, HostId(1));
    ASSERT_NE(primary, nullptr);
    EXPECT_TRUE(primary->orderedTabs.empty());
    EXPECT_FALSE(primary->activeTab.has_value());
    EXPECT_FALSE(HasEffect<EditorDestroyWorkspaceHostEffect>(value.effects));
}

TEST(EditorWorkspaceHostReducer, EmptyAuxiliaryHostRequestsDestruction) {
    const EditorWorkspaceRuntimeState state{
        .hosts = {Host(1, 11, {}, std::nullopt, true), Host(2, 12, {101}, 101, false)},
    };

    auto reduced = ReduceEditorWorkspaceHostAction(
        state, EditorWorkspaceMoveRequest{.workspace = WorkspaceId(101),
                                          .sourceHost = HostId(2),
                                          .targetHost = HostId(1),
                                          .targetIndex = 0});

    ASSERT_TRUE(reduced.IsOk()) << reduced.GetError().Message();
    const auto& value = reduced.Unwrap();
    EXPECT_EQ(FindHost(value.next, HostId(2)), nullptr);
    EXPECT_TRUE(HasEffect<EditorDestroyWorkspaceHostEffect>(value.effects));
}

TEST(EditorWorkspaceHostReducer, DuplicateWorkspaceInsideOneHostIsRejected) {
    const EditorWorkspaceRuntimeState state{
        .hosts = {Host(1, 11, {101, 101}, 101, true)},
    };

    auto validated = ValidateEditorWorkspaceRuntimeState(state);

    EXPECT_TRUE(validated.IsErr());
}

TEST(EditorWorkspaceHostReducer, WorkspaceCannotExistInTwoHosts) {
    const EditorWorkspaceRuntimeState state{
        .hosts = {Host(1, 11, {101}, 101, true), Host(2, 12, {101}, 101, false)},
    };

    auto validated = ValidateEditorWorkspaceRuntimeState(state);

    EXPECT_TRUE(validated.IsErr());
}

TEST(EditorWorkspaceHostReducer, ReordersWithinOneHost) {
    const EditorWorkspaceRuntimeState state{
        .hosts = {Host(1, 11, {101, 102, 103}, 102, true)},
    };

    auto reduced = ReduceEditorWorkspaceHostAction(
        state, EditorWorkspaceMoveRequest{.workspace = WorkspaceId(102),
                                          .sourceHost = HostId(1),
                                          .targetHost = HostId(1),
                                          .targetIndex = 0});

    ASSERT_TRUE(reduced.IsOk()) << reduced.GetError().Message();
    const auto* host = FindHost(reduced.Unwrap().next, HostId(1));
    ASSERT_NE(host, nullptr);
    EXPECT_EQ(host->orderedTabs,
              (std::vector{WorkspaceId(102), WorkspaceId(101), WorkspaceId(103)}));
    EXPECT_EQ(host->activeTab, WorkspaceId(102));
}

TEST(EditorWorkspaceHostReducer, InsertsWorkspaceAtBeginning) {
    const EditorWorkspaceRuntimeState state{
        .hosts = {Host(1, 11, {101}, 101, true), Host(2, 12, {102, 103}, 102, false)},
    };

    auto reduced = ReduceEditorWorkspaceHostAction(
        state, EditorWorkspaceMoveRequest{.workspace = WorkspaceId(101),
                                          .sourceHost = HostId(1),
                                          .targetHost = HostId(2),
                                          .targetIndex = 0});

    ASSERT_TRUE(reduced.IsOk()) << reduced.GetError().Message();
    EXPECT_EQ(FindHost(reduced.Unwrap().next, HostId(2))->orderedTabs,
              (std::vector{WorkspaceId(101), WorkspaceId(102), WorkspaceId(103)}));
}

TEST(EditorWorkspaceHostReducer, InsertsWorkspaceAtMiddle) {
    const EditorWorkspaceRuntimeState state{
        .hosts = {Host(1, 11, {101}, 101, true), Host(2, 12, {102, 103}, 102, false)},
    };

    auto reduced = ReduceEditorWorkspaceHostAction(
        state, EditorWorkspaceMoveRequest{.workspace = WorkspaceId(101),
                                          .sourceHost = HostId(1),
                                          .targetHost = HostId(2),
                                          .targetIndex = 1});

    ASSERT_TRUE(reduced.IsOk()) << reduced.GetError().Message();
    EXPECT_EQ(FindHost(reduced.Unwrap().next, HostId(2))->orderedTabs,
              (std::vector{WorkspaceId(102), WorkspaceId(101), WorkspaceId(103)}));
}

TEST(EditorWorkspaceHostReducer, InsertsWorkspaceAtEnd) {
    const EditorWorkspaceRuntimeState state{
        .hosts = {Host(1, 11, {101}, 101, true), Host(2, 12, {102, 103}, 102, false)},
    };

    auto reduced = ReduceEditorWorkspaceHostAction(
        state, EditorWorkspaceMoveRequest{.workspace = WorkspaceId(101),
                                          .sourceHost = HostId(1),
                                          .targetHost = HostId(2),
                                          .targetIndex = 2});

    ASSERT_TRUE(reduced.IsOk()) << reduced.GetError().Message();
    EXPECT_EQ(FindHost(reduced.Unwrap().next, HostId(2))->orderedTabs,
              (std::vector{WorkspaceId(102), WorkspaceId(103), WorkspaceId(101)}));
}

TEST(EditorWorkspaceHostReducer, ClosingAuxiliaryHostReturnsTabsInOriginalOrder) {
    const EditorWorkspaceRuntimeState state{
        .hosts = {Host(1, 11, {101, 102}, 101, true), Host(2, 12, {103, 104}, 104, false)},
    };

    auto reduced =
        ReduceEditorWorkspaceHostAction(state, EditorCloseWorkspaceHostRequest{.host = HostId(2)});

    ASSERT_TRUE(reduced.IsOk()) << reduced.GetError().Message();
    const auto& value = reduced.Unwrap();
    const auto* primary = FindHost(value.next, HostId(1));
    ASSERT_NE(primary, nullptr);
    EXPECT_EQ(primary->orderedTabs, (std::vector{WorkspaceId(101), WorkspaceId(102),
                                                 WorkspaceId(103), WorkspaceId(104)}));
    EXPECT_EQ(primary->activeTab, WorkspaceId(101));
    EXPECT_EQ(FindHost(value.next, HostId(2)), nullptr);
    EXPECT_TRUE(HasEffect<EditorDestroyWorkspaceHostEffect>(value.effects));
    EXPECT_TRUE(HasEffect<EditorFocusWorkspaceHostEffect>(value.effects));
    EXPECT_TRUE(HasEffect<EditorPersistWorkspaceLayoutEffect>(value.effects));
}

} // namespace
