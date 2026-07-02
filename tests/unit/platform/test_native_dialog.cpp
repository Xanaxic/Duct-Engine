#include "engine/platform/native_dialog.h"

#include "engine/core/error/error_code.h"

#include <gtest/gtest.h>

#include <filesystem>

TEST(NativeDialog, CancelledBackendResultIsOkNullopt) {
    duct::platform::NativeDialogBackendResult backend;
    backend.state = duct::platform::NativeDialogBackendState::Cancelled;

    auto result = duct::platform::NormalizeNativeDialogBackendResult(backend);

    ASSERT_TRUE(result.IsOk()) << result.GetMessage();
    EXPECT_FALSE(result.Unwrap().has_value());
}

TEST(NativeDialog, SelectedBackendResultRequiresPath) {
    duct::platform::NativeDialogBackendResult backend;
    backend.state = duct::platform::NativeDialogBackendState::Selected;

    auto result = duct::platform::NormalizeNativeDialogBackendResult(backend);

    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError(), duct::ErrorCode::InvalidPath);
}

TEST(NativeDialog, SelectedBackendResultReturnsPath) {
    duct::platform::NativeDialogBackendResult backend;
    backend.state = duct::platform::NativeDialogBackendState::Selected;
    backend.path = std::filesystem::path("C:/Duct/Project.ductproj");

    auto result = duct::platform::NormalizeNativeDialogBackendResult(backend);

    ASSERT_TRUE(result.IsOk()) << result.GetMessage();
    ASSERT_TRUE(result.Unwrap().has_value());
    EXPECT_EQ(result.Unwrap()->generic_string(), "C:/Duct/Project.ductproj");
}

TEST(NativeDialog, ErrorBackendResultReturnsExplicitError) {
    duct::platform::NativeDialogBackendResult backend;
    backend.state = duct::platform::NativeDialogBackendState::Error;
    backend.message = "dialog backend failed";

    auto result = duct::platform::NormalizeNativeDialogBackendResult(backend);

    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError(), duct::ErrorCode::Unknown);
    EXPECT_NE(std::string(result.GetMessage()).find("dialog backend failed"), std::string::npos);
}

TEST(NativeDialog, BackendOperationStaysPendingWithoutCallback) {
    auto operation = duct::platform::native_dialog_backend::CreatePendingOperation();

    auto result = operation.Poll();

    ASSERT_TRUE(result.IsOk()) << result.GetMessage();
    EXPECT_EQ(result.Unwrap().status, duct::platform::NativeDialogOperationStatus::Pending);
}

TEST(NativeDialog, BackendOperationCompletesSelectedPath) {
    auto operation = duct::platform::native_dialog_backend::CreatePendingOperation();
    duct::platform::NativeDialogBackendResult backend;
    backend.state = duct::platform::NativeDialogBackendState::Selected;
    backend.path = std::filesystem::path("C:/Duct/Scene.ductscene");

    auto completed = duct::platform::native_dialog_backend::CompleteOperation(operation, backend);
    ASSERT_TRUE(completed.IsOk()) << completed.GetMessage();
    auto result = operation.Poll();

    ASSERT_TRUE(result.IsOk()) << result.GetMessage();
    EXPECT_EQ(result.Unwrap().status, duct::platform::NativeDialogOperationStatus::Completed);
    ASSERT_TRUE(result.Unwrap().path.has_value());
    EXPECT_EQ(result.Unwrap().path->generic_string(), "C:/Duct/Scene.ductscene");
}

TEST(NativeDialog, BackendOperationCompletesCancelAsOkNullopt) {
    auto operation = duct::platform::native_dialog_backend::CreatePendingOperation();
    duct::platform::NativeDialogBackendResult backend;
    backend.state = duct::platform::NativeDialogBackendState::Cancelled;

    auto completed = duct::platform::native_dialog_backend::CompleteOperation(operation, backend);
    ASSERT_TRUE(completed.IsOk()) << completed.GetMessage();
    auto result = operation.Poll();

    ASSERT_TRUE(result.IsOk()) << result.GetMessage();
    EXPECT_EQ(result.Unwrap().status, duct::platform::NativeDialogOperationStatus::Completed);
    EXPECT_FALSE(result.Unwrap().path.has_value());
}

TEST(NativeDialog, BackendOperationErrorPollReturnsExplicitError) {
    auto operation = duct::platform::native_dialog_backend::CreatePendingOperation();
    duct::platform::NativeDialogBackendResult backend;
    backend.state = duct::platform::NativeDialogBackendState::Error;
    backend.message = "backend callback failed";

    auto completed = duct::platform::native_dialog_backend::CompleteOperation(operation, backend);
    ASSERT_TRUE(completed.IsOk()) << completed.GetMessage();
    auto result = operation.Poll();

    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError(), duct::ErrorCode::Unknown);
    EXPECT_NE(std::string(result.GetMessage()).find("backend callback failed"), std::string::npos);
}

TEST(NativeDialog, BackendOperationRejectsDoubleCompletion) {
    auto operation = duct::platform::native_dialog_backend::CreatePendingOperation();
    duct::platform::NativeDialogBackendResult backend;
    backend.state = duct::platform::NativeDialogBackendState::Cancelled;

    auto first = duct::platform::native_dialog_backend::CompleteOperation(operation, backend);
    auto second = duct::platform::native_dialog_backend::CompleteOperation(operation, backend);

    ASSERT_TRUE(first.IsOk()) << first.GetMessage();
    ASSERT_TRUE(second.IsErr());
    EXPECT_EQ(second.GetError(), duct::ErrorCode::InvalidData);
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
    EXPECT_EQ(result.GetError(), duct::ErrorCode::InvalidData);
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
    EXPECT_EQ(result.GetError(), duct::ErrorCode::InvalidData);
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
    EXPECT_EQ(result.GetError(), duct::ErrorCode::InvalidData);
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
    EXPECT_EQ(result.GetError(), duct::ErrorCode::InvalidData);
}

TEST(NativeDialog, SelectFolderRequiresOwnerWindow) {
    duct::platform::NativeFolderDialogDesc desc;
    desc.title = "Select Project Parent";

    auto result = duct::platform::SelectFolderDialog(desc);

    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError(), duct::ErrorCode::InvalidData);
}

TEST(NativeDialog, BeginSelectFolderRequiresOwnerWindow) {
    duct::platform::NativeFolderDialogDesc desc;
    desc.title = "Select Project Parent";

    auto result = duct::platform::BeginSelectFolderDialog(desc);

    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError(), duct::ErrorCode::InvalidData);
}
