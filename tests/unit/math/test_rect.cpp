#include "engine/core/math/math.h"

#include <cassert>
#include <cmath>

int main() {
    using duct::math::Expand;
    using duct::math::Extent2D;
    using duct::math::IntRect;
    using duct::math::Overlap;
    using duct::math::Rect;
    using duct::math::Viewport;

    // Rect
    Rect r{{0, 0}, {10, 20}};
    assert(r.Width() == 10 && r.Height() == 20);
    assert(r.Area() == 200);
    assert(r.Contains({5, 10}));
    assert(!r.Contains({-1, 0}));
    assert(!r.IsEmpty());

    Rect empty = Rect::Empty();
    assert(empty.IsEmpty());

    // Overlap
    Rect a{{0, 0}, {5, 5}};
    Rect b{{3, 3}, {8, 8}};
    Rect c{{10, 10}, {15, 15}};
    assert(Overlap(a, b));
    assert(!Overlap(a, c));

    // Intersection
    auto inter = duct::math::Intersection(a, b);
    assert(inter.min.x == 3 && inter.min.y == 3);
    assert(inter.max.x == 5 && inter.max.y == 5);

    // Union
    auto un = duct::math::Union(a, b);
    assert(un.min.x == 0 && un.max.x == 8);

    // Expand
    auto exp = Expand(Rect{{0, 0}, {4, 4}}, 1.0F);
    assert(exp.min.x == -1 && exp.min.y == -1);
    assert(exp.max.x == 5 && exp.max.y == 5);

    // IntRect
    IntRect ir{{0, 0}, {100, 50}};
    assert(ir.Width() == 100 && ir.Height() == 50);
    assert(ir.Contains({50, 25}));

    // Extent2D
    Extent2D ext{1920, 1080};
    (void)ext;

    // Viewport
    Viewport vp{0, 0, 1920, 1080, 0, 1};
    assert(vp.AspectRatio() > 1.0F);

    return 0;
}
