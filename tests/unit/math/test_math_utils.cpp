#include "engine/core/math/math.h"

#include <cassert>

int main() {
    using duct::math::Clamp;
    using duct::math::Fract;
    using duct::math::InverseLerp;
    using duct::math::IsPowerOfTwo;
    using duct::math::Lerp;
    using duct::math::MoveTowards;
    using duct::math::NextPowerOfTwo;
    using duct::math::PingPong;
    using duct::math::Remap;
    using duct::math::SmoothStep;
    using duct::math::Wrap;

    assert(Clamp(5, 0, 10) == 5);
    assert(Clamp(-1, 0, 10) == 0);
    assert(Clamp(15, 0, 10) == 10);

    assert(Lerp(0.0F, 10.0F, 0.25F) == 2.5F);

    const float smooth = SmoothStep(0.0F, 1.0F, 0.5F);
    assert(smooth > 0.49F && smooth < 0.51F);

    assert(IsPowerOfTwo(1U));
    assert(IsPowerOfTwo(8U));
    assert(!IsPowerOfTwo(0U));
    assert(!IsPowerOfTwo(10U));

    assert(NextPowerOfTwo(1U) == 1U);
    assert(NextPowerOfTwo(5U) == 8U);
    assert(NextPowerOfTwo(16U) == 16U);

    // Remap
    assert(Remap(0.5f, 0.0f, 1.0f, 0.0f, 100.0f) == 50.0f);
    assert(Remap(0.0f, 0.0f, 1.0f, 10.0f, 20.0f) == 10.0f);
    assert(Remap(1.0f, 0.0f, 1.0f, 10.0f, 20.0f) == 20.0f);

    // InverseLerp
    assert(InverseLerp(10.0f, 20.0f, 15.0f) == 0.5f);
    assert(InverseLerp(0.0f, 1.0f, 0.25f) == 0.25f);

    // Fract
    float f = Fract(3.14f);
    assert(f > 0.13f && f < 0.15f);
    assert(Fract(-1.2f) > 0.79f && Fract(-1.2f) < 0.81f);

    // Wrap
    float w = Wrap(5.5f, 2.0f);
    assert(w > 1.49f && w < 1.51f);

    // MoveTowards
    float mt = MoveTowards(0.0f, 10.0f, 3.0f);
    assert(mt == 3.0f);
    mt = MoveTowards(0.0f, 2.0f, 5.0f);
    assert(mt == 2.0f); // capped at target
    mt = MoveTowards(10.0f, 0.0f, 3.0f);
    assert(mt == 7.0f);

    // PingPong
    float pp = PingPong(0.0f, 5.0f);
    assert(pp == 0.0f);
    pp = PingPong(5.0f, 5.0f);
    assert(pp == 5.0f);
    pp = PingPong(7.5f, 5.0f);
    assert(pp > 2.49f && pp < 2.51f); // bounces back

    return 0;
}
