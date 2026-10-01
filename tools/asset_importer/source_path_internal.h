#pragma once

#include <algorithm>
#include <cctype>
#include <filesystem>
#include <string>

namespace duct::asset_importer::detail {

[[nodiscard]] inline auto LowerExtension(const std::filesystem::path& path) -> std::string {
    auto extension = path.extension().string();
    std::ranges::transform(extension, extension.begin(), [](unsigned char value) {
        return static_cast<char>(std::tolower(value));
    });
    return extension;
}

} // namespace duct::asset_importer::detail
