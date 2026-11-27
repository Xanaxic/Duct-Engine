// The clustered fields (or their pads) end at byte 256 in both dialects.
#ifndef DUCT_CLUSTERED_LIGHTS
MEDIUM_F4 clusteredPadding0;
MEDIUM_F4 clusteredPadding1;
MEDIUM_F4 clusteredPadding2;
MEDIUM_F4 clusteredPadding3;
#endif
MEDIUM_U4 mediumFlags;
MEDIUM_F4 fogDensityHeightFalloffStart;
MEDIUM_F4 fogColorMaxOpacity;
MEDIUM_F4 fogSunRgbStrength;
MEDIUM_F4 apDistanceMap;
MEDIUM_F4 viewportOriginInvExtent;
MEDIUM_F4 jitterUvAndProjection;
