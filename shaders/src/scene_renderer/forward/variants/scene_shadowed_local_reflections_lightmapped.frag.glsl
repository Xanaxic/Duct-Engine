#version 450
#extension GL_GOOGLE_include_directive : require
#define DUCT_LIGHTMAP
#define DUCT_CLUSTERED_LIGHTS
#define DUCT_INDIRECT_DEBUG
#define DUCT_CSM
#define DUCT_LOCAL_REFLECTIONS
#include "../scene_shading.glsli"
