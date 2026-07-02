#pragma once

#include "engine/core/error/result.h"

#include <cstdint>
#include <filesystem>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace duct::platform {

class Window;

struct NativeDialogFilter {
    std::string name;
    std::string pattern;
};

struct NativeFileDialogDesc {
    Window* owner = nullptr;
    std::string title;
    std::vector<NativeDialogFilter> filters;
    std::filesystem::path initialDirectory;
    std::string defaultFileName;
};

struct NativeFolderDialogDesc {
    Window* owner = nullptr;
    std::string title;
    std::filesystem::path initialDirectory;
};

enum class NativeDialogBackendState : std::uint8_t {
    Selected,
    Cancelled,
    Error,
};

struct NativeDialogBackendResult {
    NativeDialogBackendState state = NativeDialogBackendState::Cancelled;
    std::filesystem::path path;
    std::string message;
};

class NativeDialogOperation;

namespace native_dialog_backend {

// Backend/test seam. Product code should create operations through Begin*Dialog. A submitted
// backend operation must be completed exactly once; no-callback operations remain Pending.
[[nodiscard]] auto CreatePendingOperation() -> NativeDialogOperation;
[[nodiscard]] auto CompleteOperation(const NativeDialogOperation& operation,
                                     NativeDialogBackendResult result) -> Result<void>;

} // namespace native_dialog_backend

enum class NativeDialogOperationStatus : std::uint8_t {
    Pending,
    Completed,
};

struct NativeDialogOperationResult {
    NativeDialogOperationStatus status = NativeDialogOperationStatus::Pending;
    std::optional<std::filesystem::path> path;
};

class NativeDialogOperation {
  public:
    struct State;

    friend auto native_dialog_backend::CreatePendingOperation() -> NativeDialogOperation;
    friend auto native_dialog_backend::CompleteOperation(const NativeDialogOperation& operation,
                                                         NativeDialogBackendResult result)
        -> Result<void>;

    NativeDialogOperation() noexcept = default;
    explicit NativeDialogOperation(std::shared_ptr<State> state) noexcept;

    [[nodiscard]] auto IsValid() const noexcept -> bool;
    [[nodiscard]] auto Poll() const -> Result<NativeDialogOperationResult>;

  private:
    std::shared_ptr<State> state_;
};

[[nodiscard]] auto NormalizeNativeDialogBackendResult(const NativeDialogBackendResult& backend)
    -> Result<std::optional<std::filesystem::path>>;

[[nodiscard]] auto BeginOpenFileDialog(const NativeFileDialogDesc& desc)
    -> Result<NativeDialogOperation>;

[[nodiscard]] auto BeginSaveFileDialog(const NativeFileDialogDesc& desc)
    -> Result<NativeDialogOperation>;

[[nodiscard]] auto BeginSelectFolderDialog(const NativeFolderDialogDesc& desc)
    -> Result<NativeDialogOperation>;

[[nodiscard]] auto OpenFileDialog(const NativeFileDialogDesc& desc)
    -> Result<std::optional<std::filesystem::path>>;

[[nodiscard]] auto SaveFileDialog(const NativeFileDialogDesc& desc)
    -> Result<std::optional<std::filesystem::path>>;

[[nodiscard]] auto SelectFolderDialog(const NativeFolderDialogDesc& desc)
    -> Result<std::optional<std::filesystem::path>>;

} // namespace duct::platform
