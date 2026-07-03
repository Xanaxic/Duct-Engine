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

class NativeDialogOperation;

namespace detail {
class NativeDialogBackendAccess;
} // namespace detail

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

    friend class detail::NativeDialogBackendAccess;

    NativeDialogOperation() noexcept = default;

    [[nodiscard]] auto IsValid() const noexcept -> bool;
    [[nodiscard]] auto Poll() const -> Result<NativeDialogOperationResult>;

  private:
    explicit NativeDialogOperation(std::shared_ptr<State> state) noexcept;

    std::shared_ptr<State> state_;
};

[[nodiscard]] auto BeginOpenFileDialog(const NativeFileDialogDesc& desc)
    -> Result<NativeDialogOperation>;

[[nodiscard]] auto BeginSaveFileDialog(const NativeFileDialogDesc& desc)
    -> Result<NativeDialogOperation>;

[[nodiscard]] auto BeginSelectFolderDialog(const NativeFolderDialogDesc& desc)
    -> Result<NativeDialogOperation>;

// Blocking wrappers are test/tooling convenience only. Product editor UI must use Begin*Dialog()
// and poll NativeDialogOperation from the normal frame loop so modal ownership, event routing, and
// close-veto state stay observable.
[[nodiscard]] auto OpenFileDialog(const NativeFileDialogDesc& desc)
    -> Result<std::optional<std::filesystem::path>>;

[[nodiscard]] auto SaveFileDialog(const NativeFileDialogDesc& desc)
    -> Result<std::optional<std::filesystem::path>>;

[[nodiscard]] auto SelectFolderDialog(const NativeFolderDialogDesc& desc)
    -> Result<std::optional<std::filesystem::path>>;

} // namespace duct::platform
