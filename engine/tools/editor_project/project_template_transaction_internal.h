#pragma once

#include "engine/tools/editor_project/project_template.h"

#include <cstdint>
#include <functional>
#include <string_view>

namespace duct::editor_project::detail {

inline constexpr std::string_view kProjectTemplateStagingPrefix = ".duct-create-";

enum class CreationPhase : std::uint8_t {
    DirectoryTree,
    SceneWrite,
    EngineConfigWrite,
    ManifestWrite,
    Verify,
    CommitRename,
    Cleanup,
};

using CreationFaultInjector = std::function<Result<void>(CreationPhase)>;

[[nodiscard]] auto CreateFromTemplateWithFaultInjection(const ProjectCreateDesc& desc,
                                                        const CreationFaultInjector& faultInjector)
    -> Result<config::Project>;

} // namespace duct::editor_project::detail
