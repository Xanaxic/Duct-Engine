#version 450
#extension GL_GOOGLE_include_directive : require
layout(set=0, binding=0) uniform sampler2DArray atlas;
layout(set=0, binding=1) buffer Result { vec4 values[]; };
#define F2 vec2
#define F3 vec3
#define F4 vec4
#define U4 uvec4
#define SAMPLE(a) textureLod(atlas, a, 0)
#define DUCT_LM_F2 F2
#define DUCT_LM_F3 F3
#define DUCT_LM_U4 U4
#include "../../../shaders/src/common/lightmap_address.inc"

void Store(uint i, F2 uv, U4 grid) {
    const F3 address = LightmapPlaneAddress(uv, grid, F2(8.0, 8.0));
    values[i] = F4(SAMPLE(address).r, SAMPLE(address+F3(0,0,1)).r,
                   SAMPLE(address).a, SAMPLE(address+F3(0,0,1)).a);
}

void ReadResults() {
    Store(0u, F2(.25,.25), U4(0,1,1,1));
    Store(1u, F2(.25,.25), U4(1,1,1,1));
    Store(2u, F2(.25,.25), U4(2,1,1,1));
    Store(3u, F2(.4921875,.50), U4(3,2,2,1));
    Store(4u, F2(.5078125,.50), U4(3,2,2,1));
    Store(5u, F2(.50,.4921875), U4(3,2,2,1));
    Store(6u, F2(.50,.5078125), U4(3,2,2,1));
    Store(7u, F2(.50,.50), U4(3,2,2,1));
}

layout(local_size_x=1) in; void main() { ReadResults(); }
