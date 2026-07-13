#pragma once

#include "engine/core/error/error_code.h"
#include "engine/core/error/result.h"

#include <algorithm>
#include <string>
#include <string_view>
#include <vector>

namespace duct::resource::detail {

[[nodiscard]] inline auto SplitPathComponents(std::string_view path)
    -> std::vector<std::string_view> {
    std::vector<std::string_view> components;
    std::size_t start = 0;
    while (start < path.size()) {
        auto slashPos = path.find('/', start);
        if (slashPos == std::string_view::npos) {
            components.push_back(path.substr(start));
            break;
        }
        components.push_back(path.substr(start, slashPos - start));
        start = slashPos + 1;
    }
    return components;
}

[[nodiscard]] inline auto HasEmptyPathComponents(std::string_view path) -> bool {
    if (path.empty()) {
        return true;
    }
    if (path.front() == '/' || path.back() == '/') {
        return true;
    }
    return path.find("//") != std::string_view::npos;
}

[[nodiscard]] inline auto ContainsParentTraversal(std::string_view path) -> bool {
    auto components = SplitPathComponents(path);
    return std::any_of(components.begin(), components.end(),
                       [](std::string_view c) { return c == ".."; });
}

[[nodiscard]] inline auto ValidateVirtualRoot(std::string_view virtualRoot) -> Result<void> {
    if (virtualRoot.empty()) {
        return Result<void>::Err(ErrorCode::InvalidPath, "Virtual root must not be empty",
                                 duct::ErrorSubsystem::Asset);
    }
    if (!virtualRoot.starts_with('/')) {
        return Result<void>::Err(ErrorCode::InvalidPath,
                                 "Virtual root must start with '/': " + std::string(virtualRoot),
                                 duct::ErrorSubsystem::Asset);
    }
    if (virtualRoot.find('\\') != std::string_view::npos) {
        return Result<void>::Err(ErrorCode::InvalidPath,
                                 "Virtual root must not contain backslashes: " +
                                     std::string(virtualRoot),
                                 duct::ErrorSubsystem::Asset);
    }
    if (virtualRoot == "/") {
        return Result<void>::Ok();
    }
    if (ContainsParentTraversal(virtualRoot)) {
        return Result<void>::Err(ErrorCode::InvalidPath,
                                 "Virtual root must not contain '..': " + std::string(virtualRoot),
                                 duct::ErrorSubsystem::Asset);
    }
    if (HasEmptyPathComponents(virtualRoot.substr(1))) {
        return Result<void>::Err(ErrorCode::InvalidPath,
                                 "Virtual root must not contain empty components: " +
                                     std::string(virtualRoot),
                                 duct::ErrorSubsystem::Asset);
    }
    return Result<void>::Ok();
}

[[nodiscard]] inline auto JoinVfsPath(std::string_view virtualRoot, std::string_view relPath)
    -> std::string {
    if (virtualRoot.ends_with('/')) {
        std::string result{virtualRoot};
        result.append(relPath);
        return result;
    }
    std::string result{virtualRoot};
    result.push_back('/');
    result.append(relPath);
    return result;
}

} // namespace duct::resource::detail
