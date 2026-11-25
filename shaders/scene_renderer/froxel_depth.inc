// Radial distances in metres. The shifted distribution is independent of the near clip.
#define DUCT_FROXEL_DEPTH 128.0

float FroxelDepthLog(float scale, float endDistance) {
    return log(1.0 + endDistance / scale);
}

float FroxelDistance(float k, float scale, float depthLog) {
    return scale * (exp(depthLog * (k / DUCT_FROXEL_DEPTH)) - 1.0);
}

float FroxelBoundary(uint boundary, float scale, float endDistance, float depthLog) {
    return boundary == uint(DUCT_FROXEL_DEPTH) ? endDistance :
        FroxelDistance(float(boundary), scale, depthLog);
}

float FroxelCoordinate(float distance, float scale, float depthLog) {
    return DUCT_FROXEL_DEPTH * log(1.0 + max(distance, 0.0) / scale) / depthLog;
}
