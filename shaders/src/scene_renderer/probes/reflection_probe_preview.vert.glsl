#version 450
layout(push_constant) uniform ProbePreviewPush {
    vec4 centerRadius;
    vec4 bounds;
    vec4 options;
} pc;
layout(location = 0) out vec2 vNdc;
const vec2 corners[6] = vec2[](vec2(0,0), vec2(1,0), vec2(1,1),
                              vec2(1,1), vec2(0,1), vec2(0,0));
void main() {
    vNdc = mix(max(pc.bounds.xy, vec2(-1)), min(pc.bounds.zw, vec2(1)), corners[gl_VertexIndex]);
    gl_Position = vec4(vNdc, 0, 1);
}
