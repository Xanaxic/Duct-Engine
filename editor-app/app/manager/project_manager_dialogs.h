#pragma once

#include "engine/platform/native_dialog.h"

#include <filesystem>

namespace duct::editor {

[[nodiscard]] auto BuildOpenProjectDialogDesc(platform::Window* owner,
                                              const std::filesystem::path& currentPath)
    -> platform::NativeFileDialogDesc;

[[nodiscard]] auto BuildImportProjectDialogDesc(platform::Window* owner,
                                                const std::filesystem::path& currentPath)
    -> platform::NativeFileDialogDesc;

[[nodiscard]] auto BuildCreateProjectParentDialogDesc(platform::Window* owner,
                                                      const std::filesystem::path& currentPath)
    -> platform::NativeFolderDialogDesc;

[[nodiscard]] auto BuildScanProjectFolderDialogDesc(platform::Window* owner,
                                                    const std::filesystem::path& currentPath)
    -> platform::NativeFolderDialogDesc;

[[nodiscard]] auto BuildBrowseProjectLocationDialogDesc(platform::Window* owner,
                                                        const std::filesystem::path& currentPath)
    -> platform::NativeFolderDialogDesc;

} // namespace duct::editor
