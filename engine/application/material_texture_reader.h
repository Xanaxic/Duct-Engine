#pragma once

#include "engine/resource/material_texture_source.h"

#include <memory>

namespace duct::jobs {
class JobSystem;
}

namespace duct::app {

[[nodiscard]] auto MakeMaterialTextureReader(jobs::JobSystem& jobs)
    -> std::unique_ptr<resource::MaterialTextureReader>;

} // namespace duct::app
