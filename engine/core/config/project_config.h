#pragma once

#include "engine/core/error/result.h"
#include "engine/core/identity/project_id.h"

#include <filesystem>
#include <string>
#include <string_view>

namespace duct::config {

struct Project {
    core::ProjectId id = core::ProjectId::Null();
    std::string name;
    std::filesystem::path projectPath;
    std::filesystem::path projectRoot;
    std::filesystem::path contentRoot;
    std::filesystem::path defaultScene;
    std::filesystem::path engineConfigPath;
};

[[nodiscard]] auto LoadProject(const char* projectPath) -> Result<Project>;

[[nodiscard]] auto ResolveProjectContentPath(const Project& project, std::string_view relativePath)
    -> Result<std::filesystem::path>;

[[nodiscard]] auto ResolveProjectDefaultScenePath(const Project& project)
    -> Result<std::filesystem::path>;

} // namespace duct::config
