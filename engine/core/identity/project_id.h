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
    return ParseGuid(text).Map([&](auto guid) { return ProjectId(std::move(guid)); });
}

} // namespace duct::core
