#pragma once

#include "engine/core/error/result.h"

#include <cstdint>
#include <filesystem>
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

[[nodiscard]] auto NormalizeNativeDialogBackendResult(const NativeDialogBackendResult& backend)
    -> Result<std::optional<std::filesystem::path>>;

[[nodiscard]] auto OpenFileDialog(const NativeFileDialogDesc& desc)
    -> Result<std::optional<std::filesystem::path>>;

[[nodiscard]] auto SaveFileDialog(const NativeFileDialogDesc& desc)
    -> Result<std::optional<std::filesystem::path>>;

[[nodiscard]] auto SelectFolderDialog(const NativeFolderDialogDesc& desc)
    -> Result<std::optional<std::filesystem::path>>;

} // namespace duct::platform
