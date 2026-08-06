#include "editor-app/app/workspace/editor_workspace_drag_transaction.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <cstdint>
#include <optional>
#include <variant>

namespace {

using namespace duct::editor;

constexpr auto HostId(std::uint64_t value) -> EditorWorkspaceHostId {
    return EditorWorkspaceHostId{value};
}

constexpr auto WindowId(std::uint64_t value) -> EditorWindowHostId {
    return EditorWindowHostId{value};
}

constexpr auto WorkspaceId(std::uint64_t value) -> EditorWorkspaceInstanceId {
    return EditorWorkspaceInstanceId{value};
}

auto PrimaryState() -> EditorWorkspaceRuntimeState {
    return {.hosts = {{.id = HostId(1),
                       .windowHost = WindowId(11),
                       .orderedTabs = {WorkspaceId(101), WorkspaceId(102)},
                       .activeTab = WorkspaceId(101),
                       .primary = true}}};
}

auto NewAuxiliaryHost() -> EditorWorkspaceHostState {
    return {.id = HostId(2),
            .windowHost = WindowId(12),
            .orderedTabs = {},
            .activeTab = std::nullopt,
            .primary = false};
}

TEST(EditorWorkspaceDragTransaction, CannotCommitBeforeTargetIsPrepared) {
    EditorWorkspaceMoveTransaction transaction;
    auto begun = transaction.Begin({.workspace = WorkspaceId(102),
                                    .sourceHost = HostId(1),
                                    .targetHost = HostId(2),
                                    .targetIndex = 0,
                                    .createTargetHost = NewAuxiliaryHost()});
    ASSERT_TRUE(begun.IsOk()) << begun.GetError().Message();

    auto committed = transaction.Commit(PrimaryState());

    EXPECT_TRUE(committed.IsErr());
    EXPECT_EQ(transaction.State(), EditorWorkspaceMoveTransactionState::Dragging);
}

TEST(EditorWorkspaceDragTransaction, MissingTargetEmitsCreateWithoutRemovingSource) {
    const auto state = PrimaryState();
    EditorWorkspaceMoveTransaction transaction;
    ASSERT_TRUE(transaction
                    .Begin({.workspace = WorkspaceId(102),
                            .sourceHost = HostId(1),
                            .targetHost = HostId(2),
                            .targetIndex = 0,
                            .createTargetHost = NewAuxiliaryHost()})
                    .IsOk());

    auto prepared = transaction.PrepareTarget(state);

    ASSERT_TRUE(prepared.IsOk()) << prepared.GetError().Message();
    ASSERT_EQ(prepared.Unwrap().size(), 1U);
    EXPECT_TRUE(std::holds_alternative<EditorCreateWorkspaceHostEffect>(prepared.Unwrap().front()));
    EXPECT_EQ(transaction.State(), EditorWorkspaceMoveTransactionState::Dragging);
    EXPECT_EQ(state.hosts.front().orderedTabs, (std::vector{WorkspaceId(101), WorkspaceId(102)}));
}

TEST(EditorWorkspaceDragTransaction, CommitsOnlyAfterCreatedTargetIsConfirmed) {
    auto state = PrimaryState();
    EditorWorkspaceMoveTransaction transaction;
    ASSERT_TRUE(transaction
                    .Begin({.workspace = WorkspaceId(102),
                            .sourceHost = HostId(1),
                            .targetHost = HostId(2),
                            .targetIndex = 0,
                            .createTargetHost = NewAuxiliaryHost()})
                    .IsOk());
    ASSERT_TRUE(transaction.PrepareTarget(state).IsOk());
    state.hosts.push_back(NewAuxiliaryHost());

    auto confirmed = transaction.ConfirmTargetPrepared(state);
    ASSERT_TRUE(confirmed.IsOk()) << confirmed.GetError().Message();
    EXPECT_EQ(transaction.State(), EditorWorkspaceMoveTransactionState::TargetPrepared);
    auto committed = transaction.Commit(state);

    ASSERT_TRUE(committed.IsOk()) << committed.GetError().Message();
    EXPECT_EQ(transaction.State(), EditorWorkspaceMoveTransactionState::Committed);
    const auto& next = committed.Unwrap().next;
    const auto target = std::find_if(next.hosts.begin(), next.hosts.end(),
                                     [](const auto& host) { return host.id == HostId(2); });
    ASSERT_NE(target, next.hosts.end());
    EXPECT_EQ(target->orderedTabs, (std::vector{WorkspaceId(102)}));
}

TEST(EditorWorkspaceDragTransaction, ExistingTargetPreparesImmediately) {
    auto state = PrimaryState();
    state.hosts.push_back(NewAuxiliaryHost());
    EditorWorkspaceMoveTransaction transaction;
    ASSERT_TRUE(transaction
                    .Begin({.workspace = WorkspaceId(102),
                            .sourceHost = HostId(1),
                            .targetHost = HostId(2),
                            .targetIndex = 0})
                    .IsOk());

    auto prepared = transaction.PrepareTarget(state);

    ASSERT_TRUE(prepared.IsOk()) << prepared.GetError().Message();
    EXPECT_TRUE(prepared.Unwrap().empty());
    EXPECT_EQ(transaction.State(), EditorWorkspaceMoveTransactionState::TargetPrepared);
}

TEST(EditorWorkspaceDragTransaction, FailedCreationKeepsOriginalStateUnchanged) {
    const auto state = PrimaryState();
    EditorWorkspaceMoveTransaction transaction;
    ASSERT_TRUE(transaction
                    .Begin({.workspace = WorkspaceId(102),
                            .sourceHost = HostId(1),
                            .targetHost = HostId(2),
                            .targetIndex = 0,
                            .createTargetHost = NewAuxiliaryHost()})
                    .IsOk());
    ASSERT_TRUE(transaction.PrepareTarget(state).IsOk());

    auto failed = transaction.MarkFailed();

    ASSERT_TRUE(failed.IsOk()) << failed.GetError().Message();
    EXPECT_EQ(transaction.State(), EditorWorkspaceMoveTransactionState::Failed);
    EXPECT_EQ(state.hosts.front().orderedTabs, (std::vector{WorkspaceId(101), WorkspaceId(102)}));
}

TEST(EditorWorkspaceDragTransaction, CancelProducesTerminalCanceledState) {
    EditorWorkspaceMoveTransaction transaction;
    ASSERT_TRUE(transaction
                    .Begin({.workspace = WorkspaceId(102),
                            .sourceHost = HostId(1),
                            .targetHost = HostId(2),
                            .targetIndex = 0,
                            .createTargetHost = NewAuxiliaryHost()})
                    .IsOk());

    auto canceled = transaction.Cancel();

    ASSERT_TRUE(canceled.IsOk()) << canceled.GetError().Message();
    EXPECT_EQ(transaction.State(), EditorWorkspaceMoveTransactionState::Canceled);
}

} // namespace
