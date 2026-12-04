#include "ocean_common.hlsli"
// Contact distance fields cover the two finest foam domains at this many texels per side.
static const uint kContactSide = 512;

// Level 0 is the 64 m foam domain, level 1 the 256 m one.
uint ContactCascade(uint level) {
    return 3 - level;
}
