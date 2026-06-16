#include "transform.h"

DUCT_REFLECT_BEGIN_STABLE(duct::scene::Transform, "duct::scene::Transform")
    DUCT_PROPERTY_REPLICATED(position, "Position")
    DUCT_PROPERTY_REPLICATED(rotation, "Rotation")
    DUCT_PROPERTY(scale, "Scale")
DUCT_REFLECT_END()
