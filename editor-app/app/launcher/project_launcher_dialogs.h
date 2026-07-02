#pragma once

#include "engine/core/error/result.h"
#include "engine/platform/native_dialog.h"

#include <filesystem>
#include <span>
#include <string_view>

namespace duct::editor {

[[nodiscard]] auto BuildOpenProjectDialogDesc(platform::Window* owner,
                                              const std::filesystem::path& currentPath)
    -> platform::NativeFileDialogDesc;

[[nodiscard]] auto BuildCreateProjectParentDialogDesc(platform::Window* owner,
                                                      const std::filesystem::path& currentPath)
    -> platform::NativeFolderDialogDesc;

[[nodiscard]] auto CopyDialogPathToBuffer(const std::filesystem::path& path, std::span<char> buffer,
                                          std::string_view bufferName) -> Result<void>;

} // namespace duct::editor
