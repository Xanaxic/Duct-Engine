#include "engine/core/math/math.h"

#include <cassert>
#include <cstdint>
#include <vector>

int main() {
    using duct::math::AABB;
    using duct::math::CullAABBs;
    using duct::math::CullSpheres;
    using duct::math::Frustum;
    using duct::math::Plane;
    using duct::math::Sphere;
    using duct::math::TryCullAABBs;
    using duct::math::TryCullSpheres;

    // Build a simple box frustum enclosing [-1,1]³.
    // Plane: dot(normal, p) + distance = 0. Normal points inward.
    Frustum f{};
    f.planes[0] = {{ 1,  0,  0},  1}; // Left:   x = -1  (normal inward +X)
    f.planes[1] = {{-1,  0,  0},  1}; // Right:  x =  1
    f.planes[2] = {{ 0,  1,  0},  1}; // Bottom: y = -1
    f.planes[3] = {{ 0, -1,  0},  1}; // Top:    y =  1
    f.planes[4] = {{ 0,  0,  1},  1}; // Near:   z = -1
    f.planes[5] = {{ 0,  0, -1},  1}; // Far:    z =  1

    // CullAABBs
    std::vector<AABB> boxes = {
        {{-0.5F, -0.5F, -0.5F}, {0.5F, 0.5F, 0.5F}}, // 0: inside
        {{ 2.0F,  0.0F,  0.0F}, {3.0F, 1.0F, 1.0F}}, // 1: outside
        {{ 0.5F,  0.0F,  0.0F}, {1.5F, 1.0F, 1.0F}}, // 2: intersect
        {{-5.0F, -5.0F, -5.0F}, {-4.0F, -4.0F, -4.0F}}, // 3: outside
    };
    std::vector<uint8_t> maskA(4);
    CullAABBs(boxes, f, maskA);
    assert(maskA[0] == 1); // inside
    assert(maskA[1] == 0); // outside
    assert(maskA[2] == 1); // intersect (partial)
    assert(maskA[3] == 0); // outside
    std::vector<uint8_t> tooSmallA(1);
    assert(TryCullAABBs(boxes, f, tooSmallA).IsErr());

    // CullSpheres
    std::vector<Sphere> spheres = {
        {{ 0.0F,  0.0F,  0.0F}, 0.5F}, // inside
        {{ 3.0F,  0.0F,  0.0F}, 0.5F}, // outside
        {{ 2.0F,  0.0F,  0.0F}, 5.0F}, // large, intersects
    };
    std::vector<uint8_t> maskS(3);
    CullSpheres(spheres, f, maskS);
    assert(maskS[0] == 1);
    assert(maskS[1] == 0);
    assert(maskS[2] == 1); // large sphere still intersects
    std::vector<uint8_t> tooSmallS(1);
    assert(TryCullSpheres(spheres, f, tooSmallS).IsErr());

    return 0;
}
