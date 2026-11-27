#version 450
layout(location = 3) in float vPlaneDist;
void main() {
    if (vPlaneDist <= 0.0) discard;
}
