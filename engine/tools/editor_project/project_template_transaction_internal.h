#pragma once

#include "engine/tools/editor_project/project_template.h"

#include <cstdint>
#include <functional>
#include <string_view>

namespace duct::editor_project::detail {

inline constexpr std::string_view kProjectTemplateStagingPrefix = ".duct-create-";

enum class CreateProjectTemplatePhase : std::uint8_t {
    DirectoryTree,
    SceneWrite,
    EngineConfigWrite,
    ManifestWrite,
    Verify,
    CommitRename,
    Cleanup,
};

using CreateProjectTemplateFaultInjector = std::function<Result<void>(CreateProjectTemplatePhase)>;

[[nodiscard]] auto
CreateProjectFromTemplateWithFaultInjection(const CreateProjectTemplateDesc& desc,
                                            const CreateProjectTemplateFaultInjector& faultInjector)
    -> Result<config::Project>;

} // namespace duct::editor_project::detail
