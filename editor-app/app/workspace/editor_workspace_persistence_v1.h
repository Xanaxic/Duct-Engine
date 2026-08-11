#pragma once

#include "editor_workspace_persistence.h"

#include <string_view>

namespace duct::editor::detail {

[[nodiscard]] auto DecodeAndMigrateEditorWorkspaceLayoutV1(std::string_view text)
    -> Result<EditorWorkspaceLayoutBundle>;

} // namespace duct::editor::detail
