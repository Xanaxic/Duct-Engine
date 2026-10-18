#include "light.h"

DUCT_REFLECT_BEGIN_STABLE(duct::scene::DirectionalLight, "duct::scene::DirectionalLight")
DUCT_PROPERTY(color, "Color")
DUCT_PROPERTY(intensity, "Intensity")
DUCT_PROPERTY(ambientStrength, "Ambient Strength")
DUCT_VERSION(3)
DUCT_PROPERTY(castsShadow, "Casts Shadow")
DUCT_PROPERTY(shadowDepthBias, "Shadow Depth Bias")
DUCT_PROPERTY(shadowNormalOffset, "Shadow Normal Offset")
DUCT_PROPERTY(shadowDistance, "Shadow Distance")
DUCT_REFLECT_END()
