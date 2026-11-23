static const uint kBins = 256u;
static const uint kMoment = 256u;
static const uint kLow = 512u;
static const uint kHigh = 768u;
static const uint kAdaptedEV = 1024u;
static const uint kCurrentExposure = 1025u;
static const uint kValidHistory = 1026u;
static const float kMinLogLum = -16.0;
static const float kBinWidth = 0.140625;

bool IsFiniteBits(float value) {
    return (asuint(value) & 0x7f800000u) != 0x7f800000u;
}
