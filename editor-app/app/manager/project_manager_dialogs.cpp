#include "project_manager_dialogs.h"

#include <algorithm>
#include <cctype>
#include <filesystem>
#include <string>

namespace duct::editor {

namespace {

[[nodiscard]] auto HasDuctProjectExtension(const std::filesystem::path& path) -> bool {
    std::string extension = path.extension().string();
    std::transform(extension.begin(), extension.end(), extension.begin(),
                   [](unsigned char ch) { return static_cast<char>(std::tolower(ch)); });
    return extension == ".ductproj";
}

[[nodiscard]] auto InitialOpenProjectDirectory(const std::filesystem::path& currentPath)
    -> std::filesystem::path {
    if (currentPath.empty()) {
        return {};
    }
    if (HasDuctProjectExtension(currentPath)) {
        return currentPath.parent_path();
    }
    return currentPath;
}

} // namespace

auto BuildOpenProjectDialogDesc(platform::Window* owner, const std::filesystem::path& currentPath)
    -> platform::NativeFileDialogDesc {
    platform::NativeFileDialogDesc desc;
    desc.owner = owner;
    desc.title = "Open Project";
    desc.filters.push_back(platform::NativeDialogFilter{
        .name = "Duct Project",
        .pattern = "ductproj",
    });
    desc.initialDirectory = InitialOpenProjectDirectory(currentPath);
    return desc;
}

auto BuildImportProjectDialogDesc(platform::Window* owner, const std::filesystem::path& currentPath)
    -> platform::NativeFileDialogDesc {
    auto desc = BuildOpenProjectDialogDesc(owner, currentPath);
    desc.title = "Import Project";
    return desc;
}

auto BuildCreateProjectParentDialogDesc(platform::Window* owner,
                                        const std::filesystem::path& currentPath)
    -> platform::NativeFolderDialogDesc {
    platform::NativeFolderDialogDesc desc;
    desc.owner = owner;
    desc.title = "Select Project Parent Folder";
    desc.initialDirectory = currentPath;
    return desc;
}

auto BuildScanProjectFolderDialogDesc(platform::Window* owner,
                                      const std::filesystem::path& currentPath)
    -> platform::NativeFolderDialogDesc {
    platform::NativeFolderDialogDesc desc;
    desc.owner = owner;
    desc.title = "Scan Project Folder";
    desc.initialDirectory = currentPath;
    return desc;
}

auto BuildBrowseProjectLocationDialogDesc(platform::Window* owner,
                                          const std::filesystem::path& currentPath)
    -> platform::NativeFolderDialogDesc {
    platform::NativeFolderDialogDesc desc;
    desc.owner = owner;
    desc.title = "Select Project Location";
    desc.initialDirectory = currentPath;
    return desc;
}

} // namespace duct::editor
