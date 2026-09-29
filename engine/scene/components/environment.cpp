#include "environment.h"

#include "engine/resource/resource_types/environment_resource.h"
#include "engine/scene/serialization/asset_reflection_bridge.h"

DUCT_ASSET_REF_REFLECT(duct::resource::EnvironmentResource)

DUCT_REFLECT_BEGIN_STABLE(duct::scene::EnvironmentComponent, "duct::scene::EnvironmentComponent")
DUCT_PROPERTY(environment, "Environment")
DUCT_PROPERTY(isActive, "Active")
DUCT_REFLECT_END()
