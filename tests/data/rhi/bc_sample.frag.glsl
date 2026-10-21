#version 450
layout(location=0) in vec2 uv;
layout(location=0) out vec4 color;
#ifdef SAMPLE_CUBE
layout(set=0,binding=0) uniform samplerCube sourceTexture;
#else
layout(set=0,binding=0) uniform sampler2D sourceTexture;
#endif
layout(push_constant) uniform SampleParams { vec4 value; } params;
void main() {
#ifdef SAMPLE_CUBE
    const vec3 directions[6] = vec3[6](vec3(1,0,0),vec3(-1,0,0),vec3(0,1,0),
                                      vec3(0,-1,0),vec3(0,0,1),vec3(0,0,-1));
    color = textureLod(sourceTexture, directions[int(params.value.y)], params.value.x);
#else
    color = textureLod(sourceTexture, uv, params.value.x);
#endif
}
