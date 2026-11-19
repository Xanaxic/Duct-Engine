#version 450

layout(set = 0, binding = 0) readonly buffer Records {
    uvec4 values[];
};
layout(location = 0) in vec2 uv;
layout(location = 0) out vec4 result;

void main() {
    result = vec4(values[uv.x >= 0.5 ? 1 : 0]) / 255.0;
}
