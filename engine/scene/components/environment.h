#pragma once

#include "engine/resource/resource_ref.h"
#include "engine/serialization/reflection_macros.h"

namespace duct::resource {
class EnvironmentResource;
} // namespace duct::resource

namespace duct::scene {

struct EnvironmentComponent {
    duct::resource::Ref<duct::resource::EnvironmentResource> environment;
    bool isActive = true;

    DUCT_REFLECT()
};

} // namespace duct::scene
