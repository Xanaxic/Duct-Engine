#include "engine/platform/native_dialog.h"

#include "engine/core/error/error_code.h"
#include "engine/platform/native_dialog_backend_internal.h"

#include <gtest/gtest.h>

#include <atomic>
#include <chrono>
#include <filesystem>
#include <optional>
#include <string>
#include <thread>
#include <vector>

TEST(NativeDialog, FilterStorageOwnsStringsAfterSourceIsDestroyed) {
    std::optional<duct::platform::detail::NativeDialogFilterStorage> storage;
    {
        std::vector<duct::platform::NativeDialogFilter> sourceFilters = {
            duct::platform::NativeDialogFilter{
                .name = "Duct Project",
                .pattern = "ductproj",
            },
            duct::platform::NativeDialogFilter{
                .name = "Duct Scene",
                .pattern = "ductscene",
            },
        };
        storage.emplace(sourceFilters);
    }

    const std::vector<std::string> heapChurn(64, std::string(128, 'x'));
    ASSERT_EQ(heapChurn.size(), 64U);

    const auto& filterViews = storage->Views();
    ASSERT_EQ(filterViews.size(), 2U);
    EXPECT_STREQ(filterViews[0].name, "Duct Project");
    EXPECT_STREQ(filterViews[0].pattern, "ductproj");
    EXPECT_STREQ(filterViews[1].name, "Duct Scene");
    EXPECT_STREQ(filterViews[1].pattern, "ductscene");
}

TEST(NativeDialog, CancelledBackendResultIsOkNullopt) {
    duct::platform::detail::NativeDialogBackendResult backend;
    backend.state = duct::platform::detail::NativeDialogBackendState::Cancelled;

    auto result = duct::platform::detail::NormalizeNativeDialogBackendResult(backend);

    ASSERT_TRUE(result.IsOk()) << result.GetError().Message();
    EXPECT_FALSE(result.Unwrap().has_value());
}

TEST(NativeDialog, SelectedBackendResultRequiresPath) {
    duct::platform::detail::NativeDialogBackendResult backend;
    backend.state = duct::platform::detail::NativeDialogBackendState::Selected;

    auto result = duct::platform::detail::NormalizeNativeDialogBackendResult(backend);

    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError().Code(), duct::ErrorCode::InvalidPath);
}

TEST(NativeDialog, SelectedBackendResultReturnsPath) {
    duct::platform::detail::NativeDialogBackendResult backend;
    backend.state = duct::platform::detail::NativeDialogBackendState::Selected;
    backend.path = std::filesystem::path("C:/Duct/Project.ductproj");

    auto result = duct::platform::detail::NormalizeNativeDialogBackendResult(backend);

    ASSERT_TRUE(result.IsOk()) << result.GetError().Message();
    ASSERT_TRUE(result.Unwrap().has_value());
    EXPECT_EQ(result.Unwrap()->generic_string(), "C:/Duct/Project.ductproj");
}

TEST(NativeDialog, ErrorBackendResultReturnsExplicitError) {
    duct::platform::detail::NativeDialogBackendResult backend;
    backend.state = duct::platform::detail::NativeDialogBackendState::Error;
    backend.message = "dialog backend failed";

    auto result = duct::platform::detail::NormalizeNativeDialogBackendResult(backend);

    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError().Code(), duct::ErrorCode::PlatformFailure);
    EXPECT_NE(std::string(result.GetError().Message()).find("dialog backend failed"),
              std::string::npos);
}

TEST(NativeDialog, BackendOperationStaysPendingWithoutCallback) {
    auto operation = duct::platform::detail::NativeDialogBackendAccess::CreatePendingOperation();

    auto result = operation.Poll();

    ASSERT_TRUE(result.IsOk()) << result.GetError().Message();
    EXPECT_EQ(result.Unwrap().status, duct::platform::NativeDialogOperationStatus::Pending);
}

TEST(NativeDialog, BackendOperationCompletesSelectedPath) {
    auto operation = duct::platform::detail::NativeDialogBackendAccess::CreatePendingOperation();
    duct::platform::detail::NativeDialogBackendResult backend;
    backend.state = duct::platform::detail::NativeDialogBackendState::Selected;
    backend.path = std::filesystem::path("C:/Duct/Scene.ductscene");

    auto completed =
        duct::platform::detail::NativeDialogBackendAccess::CompleteOperation(operation, backend);
    ASSERT_TRUE(completed.IsOk()) << completed.GetError().Message();
    auto result = operation.Poll();

    ASSERT_TRUE(result.IsOk()) << result.GetError().Message();
    EXPECT_EQ(result.Unwrap().status, duct::platform::NativeDialogOperationStatus::Completed);
    ASSERT_TRUE(result.Unwrap().path.has_value());
    EXPECT_EQ(result.Unwrap().path->generic_string(), "C:/Duct/Scene.ductscene");
}

TEST(NativeDialog, BackendOperationCompletesCancelAsOkNullopt) {
    auto operation = duct::platform::detail::NativeDialogBackendAccess::CreatePendingOperation();
    duct::platform::detail::NativeDialogBackendResult backend;
    backend.state = duct::platform::detail::NativeDialogBackendState::Cancelled;

    auto completed =
        duct::platform::detail::NativeDialogBackendAccess::CompleteOperation(operation, backend);
    ASSERT_TRUE(completed.IsOk()) << completed.GetError().Message();
    auto result = operation.Poll();

    ASSERT_TRUE(result.IsOk()) << result.GetError().Message();
    EXPECT_EQ(result.Unwrap().status, duct::platform::NativeDialogOperationStatus::Completed);
    EXPECT_FALSE(result.Unwrap().path.has_value());
}

TEST(NativeDialog, BackendOperationErrorPollReturnsExplicitError) {
    auto operation = duct::platform::detail::NativeDialogBackendAccess::CreatePendingOperation();
    duct::platform::detail::NativeDialogBackendResult backend;
    backend.state = duct::platform::detail::NativeDialogBackendState::Error;
    backend.message = "backend callback failed";

    auto completed =
        duct::platform::detail::NativeDialogBackendAccess::CompleteOperation(operation, backend);
    ASSERT_TRUE(completed.IsOk()) << completed.GetError().Message();
    auto result = operation.Poll();

    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError().Code(), duct::ErrorCode::PlatformFailure);
    EXPECT_NE(std::string(result.GetError().Message()).find("backend callback failed"),
              std::string::npos);
}

TEST(NativeDialog, BackendOperationRejectsDoubleCompletion) {
    auto operation = duct::platform::detail::NativeDialogBackendAccess::CreatePendingOperation();
    duct::platform::detail::NativeDialogBackendResult cancelled;
    cancelled.state = duct::platform::detail::NativeDialogBackendState::Cancelled;

    auto first =
        duct::platform::detail::NativeDialogBackendAccess::CompleteOperation(operation, cancelled);

    duct::platform::detail::NativeDialogBackendResult overwrite;
    overwrite.state = duct::platform::detail::NativeDialogBackendState::Selected;
    overwrite.path = std::filesystem::path("C:/Duct/Overwrite.ductscene");
    auto second =
        duct::platform::detail::NativeDialogBackendAccess::CompleteOperation(operation, overwrite);

    ASSERT_TRUE(first.IsOk()) << first.GetError().Message();
    ASSERT_TRUE(second.IsErr());
    EXPECT_EQ(second.GetError().Code(), duct::ErrorCode::InvalidData);

    auto result = operation.Poll();
    ASSERT_TRUE(result.IsOk()) << result.GetError().Message();
    EXPECT_EQ(result.Unwrap().status, duct::platform::NativeDialogOperationStatus::Completed);
    EXPECT_FALSE(result.Unwrap().path.has_value());
}

TEST(NativeDialog, RepeatedPollAfterCompletionIsIdempotent) {
    auto operation = duct::platform::detail::NativeDialogBackendAccess::CreatePendingOperation();
    duct::platform::detail::NativeDialogBackendResult backend;
    backend.state = duct::platform::detail::NativeDialogBackendState::Selected;
    backend.path = std::filesystem::path("C:/Duct/Idempotent.ductscene");
    ASSERT_TRUE(
        duct::platform::detail::NativeDialogBackendAccess::CompleteOperation(operation, backend)
            .IsOk());

    auto first = operation.Poll();
    auto second = operation.Poll();

    ASSERT_TRUE(first.IsOk()) << first.GetError().Message();
    ASSERT_TRUE(second.IsOk()) << second.GetError().Message();
    EXPECT_EQ(first.Unwrap().status, duct::platform::NativeDialogOperationStatus::Completed);
    EXPECT_EQ(second.Unwrap().status, duct::platform::NativeDialogOperationStatus::Completed);
    ASSERT_TRUE(first.Unwrap().path.has_value());
    ASSERT_TRUE(second.Unwrap().path.has_value());
    EXPECT_EQ(first.Unwrap().path->generic_string(), second.Unwrap().path->generic_string());
}

TEST(NativeDialog, RepeatedPollAfterFailureReturnsSameError) {
    auto operation = duct::platform::detail::NativeDialogBackendAccess::CreatePendingOperation();
    duct::platform::detail::NativeDialogBackendResult backend;
    backend.state = duct::platform::detail::NativeDialogBackendState::Error;
    backend.message = "backend callback failed";
    ASSERT_TRUE(
        duct::platform::detail::NativeDialogBackendAccess::CompleteOperation(operation, backend)
            .IsOk());

    auto first = operation.Poll();
    auto second = operation.Poll();

    ASSERT_TRUE(first.IsErr());
    ASSERT_TRUE(second.IsErr());
    EXPECT_EQ(first.GetError().Code(), second.GetError().Code());
    EXPECT_EQ(first.GetError().Message(), second.GetError().Message());
}

TEST(NativeDialog, CompletionFromAnotherThreadIsVisibleToOwnerThreadPoll) {
    auto operation = duct::platform::detail::NativeDialogBackendAccess::CreatePendingOperation();
    std::atomic<bool> published = false;
    std::thread publisher([&operation, &published] {
        duct::platform::detail::NativeDialogBackendResult backend;
        backend.state = duct::platform::detail::NativeDialogBackendState::Selected;
        backend.path = std::filesystem::path("C:/Duct/Async.ductscene");
        auto completed = duct::platform::detail::NativeDialogBackendAccess::CompleteOperation(
            operation, backend);
        published = completed.IsOk();
    });

    duct::platform::NativeDialogOperationResult observed;
    bool observedOk = false;
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
    while (std::chrono::steady_clock::now() < deadline) {
        auto polled = operation.Poll();
        if (polled.IsErr()) {
            break;
        }
        observed = polled.Unwrap();
        observedOk = true;
        if (observed.status == duct::platform::NativeDialogOperationStatus::Completed) {
            break;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    publisher.join();

    ASSERT_TRUE(published.load());
    ASSERT_TRUE(observedOk);
    EXPECT_EQ(observed.status, duct::platform::NativeDialogOperationStatus::Completed);
    ASSERT_TRUE(observed.path.has_value());
    EXPECT_EQ(observed.path->generic_string(), "C:/Duct/Async.ductscene");
}

TEST(NativeDialog, CompletionAfterOperationIsDestroyedKeepsStateAlive) {
    auto state = duct::platform::detail::NativeDialogBackendAccess::CreatePendingState();
    {
        auto operation = duct::platform::detail::NativeDialogBackendAccess::CreateOperation(state);
        ASSERT_TRUE(operation.IsValid());
        auto pending = operation.Poll();
        ASSERT_TRUE(pending.IsOk()) << pending.GetError().Message();
        EXPECT_EQ(pending.Unwrap().status, duct::platform::NativeDialogOperationStatus::Pending);
    }

    duct::platform::detail::NativeDialogBackendResult selected;
    selected.state = duct::platform::detail::NativeDialogBackendState::Selected;
    selected.path = std::filesystem::path("C:/Duct/Late.ductscene");
    auto first = duct::platform::detail::NativeDialogBackendAccess::CompleteState(state, selected);
    ASSERT_TRUE(first.IsOk()) << first.GetError().Message();

    duct::platform::detail::NativeDialogBackendResult late;
    late.state = duct::platform::detail::NativeDialogBackendState::Error;
    late.message = "late callback";
    auto second = duct::platform::detail::NativeDialogBackendAccess::CompleteState(state, late);
    ASSERT_TRUE(second.IsErr());
    EXPECT_EQ(second.GetError().Code(), duct::ErrorCode::InvalidData);

    auto revived = duct::platform::detail::NativeDialogBackendAccess::CreateOperation(state);
    auto result = revived.Poll();
    ASSERT_TRUE(result.IsOk()) << result.GetError().Message();
    EXPECT_EQ(result.Unwrap().status, duct::platform::NativeDialogOperationStatus::Completed);
    ASSERT_TRUE(result.Unwrap().path.has_value());
    EXPECT_EQ(result.Unwrap().path->generic_string(), "C:/Duct/Late.ductscene");
}

TEST(NativeDialog, OpenFileRequiresOwnerWindow) {
    duct::platform::NativeFileDialogDesc desc;
    desc.title = "Open Project";
    desc.filters.push_back(duct::platform::NativeDialogFilter{
        .name = "Duct Project",
        .pattern = "ductproj",
    });

    auto result = duct::platform::OpenFileDialog(desc);

    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError().Code(), duct::ErrorCode::InvalidData);
}

TEST(NativeDialog, BeginOpenFileRequiresOwnerWindow) {
    duct::platform::NativeFileDialogDesc desc;
    desc.title = "Open Project";
    desc.filters.push_back(duct::platform::NativeDialogFilter{
        .name = "Duct Project",
        .pattern = "ductproj",
    });

    auto result = duct::platform::BeginOpenFileDialog(desc);

    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError().Code(), duct::ErrorCode::InvalidData);
}

TEST(NativeDialog, SaveFileRequiresOwnerWindow) {
    duct::platform::NativeFileDialogDesc desc;
    desc.title = "Save Scene";
    desc.defaultFileName = "Untitled.ductscene";
    desc.filters.push_back(duct::platform::NativeDialogFilter{
        .name = "Duct Scene",
        .pattern = "ductscene",
    });

    auto result = duct::platform::SaveFileDialog(desc);

    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError().Code(), duct::ErrorCode::InvalidData);
}

TEST(NativeDialog, BeginSaveFileRequiresOwnerWindow) {
    duct::platform::NativeFileDialogDesc desc;
    desc.title = "Save Scene";
    desc.defaultFileName = "Untitled.ductscene";
    desc.filters.push_back(duct::platform::NativeDialogFilter{
        .name = "Duct Scene",
        .pattern = "ductscene",
    });

    auto result = duct::platform::BeginSaveFileDialog(desc);

    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError().Code(), duct::ErrorCode::InvalidData);
}

TEST(NativeDialog, SelectFolderRequiresOwnerWindow) {
    duct::platform::NativeFolderDialogDesc desc;
    desc.title = "Select Project Parent";

    auto result = duct::platform::SelectFolderDialog(desc);

    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError().Code(), duct::ErrorCode::InvalidData);
}

TEST(NativeDialog, BeginSelectFolderRequiresOwnerWindow) {
    duct::platform::NativeFolderDialogDesc desc;
    desc.title = "Select Project Parent";

    auto result = duct::platform::BeginSelectFolderDialog(desc);

    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError().Code(), duct::ErrorCode::InvalidData);
}
