#pragma once

#include "engine/core/error/result.h"

#include <string>

namespace duct::editor {

struct ProjectLauncherLaunchDesc {
    const char* startupError = nullptr;
    const char* engineResourceRoot = nullptr;
    const char* launcherConfigPath = nullptr;
};

[[nodiscard]] auto ResolveProjectLauncherConfigPath(const ProjectLauncherLaunchDesc& launchDesc)
    -> duct::Result<std::string>;

[[nodiscard]] auto RunProjectLauncher(const ProjectLauncherLaunchDesc& launchDesc)
    -> duct::Result<void>;

} // namespace duct::editor
