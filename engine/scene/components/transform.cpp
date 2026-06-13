#include "transform.h"

DUCT_REFLECT_BEGIN_STABLE(duct::scene::Transform, "duct::scene::Transform")
    DUCT_PROPERTY(position, "Position")
    DUCT_PROPERTY(rotation, "Rotation")
    DUCT_PROPERTY(scale, "Scale")
DUCT_REFLECT_END()
