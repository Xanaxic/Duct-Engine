#include "project_launcher_dialogs.h"

#include "engine/core/error/error_code.h"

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

auto BuildCreateProjectParentDialogDesc(platform::Window* owner,
                                        const std::filesystem::path& currentPath)
    -> platform::NativeFolderDialogDesc {
    platform::NativeFolderDialogDesc desc;
    desc.owner = owner;
    desc.title = "Select Project Parent Folder";
    desc.initialDirectory = currentPath;
    return desc;
}

auto CopyDialogPathToBuffer(const std::filesystem::path& path, std::span<char> buffer,
                            std::string_view bufferName) -> Result<void> {
    if (buffer.empty()) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "Project launcher dialog path buffer is empty");
    }

    const std::string text = path.string();
    if (text.size() + 1 > buffer.size()) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "Selected " + std::string(bufferName) +
                                     " path is too long for the launcher input buffer");
    }

    std::fill(buffer.begin(), buffer.end(), '\0');
    std::copy(text.begin(), text.end(), buffer.begin());
    return Result<void>::Ok();
}

} // namespace duct::editor
