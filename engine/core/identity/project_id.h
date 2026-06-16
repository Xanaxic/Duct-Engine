#pragma once

#include "engine/core/identity/typed_guid.h"

namespace duct::core {

struct ProjectIdTag;
using ProjectId = TypedGuid<ProjectIdTag>;
using ProjectIdHash = TypedGuidHash<ProjectIdTag>;

[[nodiscard]] inline auto GenerateProjectIdV4() -> ProjectId {
    return ProjectId(GenerateGuidV4());
}

[[nodiscard]] inline auto ParseProjectId(std::string_view text) -> Result<ProjectId> {
    auto guidResult = ParseGuid(text);
    if (guidResult.IsErr()) {
        return Result<ProjectId>::Err(guidResult.GetError(),
                                      std::string(guidResult.GetMessage()));
    }
    return Result<ProjectId>::Ok(ProjectId(std::move(guidResult).Unwrap()));
}

} // namespace duct::core
