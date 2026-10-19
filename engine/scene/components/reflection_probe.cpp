#include "reflection_probe.h"

#include "engine/resource/resource_types/reflection_probe_resource.h"
#include "engine/scene/serialization/asset_reflection_bridge.h"

DUCT_ASSET_REF_REFLECT(duct::resource::ReflectionProbeResource)

DUCT_REFLECT_BEGIN_STABLE(duct::scene::ReflectionProbe, "duct::scene::ReflectionProbe")
DUCT_PROPERTY(capturePosition, "Capture Position (m)")
DUCT_PROPERTY(boxMin, "World Box Min (m)")
DUCT_PROPERTY(boxMax, "World Box Max (m)")
DUCT_PROPERTY(priority, "Priority")
DUCT_PROPERTY(blendDistance, "Edge Transition (m)")
DUCT_PROPERTY(reflection, "Reflection")
DUCT_REFLECT_END()
