#include "light.h"

DUCT_REFLECT_BEGIN_STABLE(duct::scene::DirectionalLight, "duct::scene::DirectionalLight")
DUCT_PROPERTY(directionTowardLight, "Direction Toward Light")
DUCT_PROPERTY(color, "Color")
DUCT_PROPERTY(intensity, "Intensity")
DUCT_PROPERTY(ambientStrength, "Ambient Strength")
DUCT_REFLECT_END()
