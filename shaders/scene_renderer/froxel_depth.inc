// Near slice starts at the eye. All remaining boundaries are radial distances in metres.
float FroxelBoundary(uint boundary, float nearDistance, float endDistance) {
    return boundary == 0u ? 0.0 :
        nearDistance * exp(log(endDistance / nearDistance) * (float(boundary - 1u) / 63.0));
}

float FroxelCoordinate(float distance, float nearDistance, float endDistance) {
    return distance < nearDistance ? distance / nearDistance :
        1.0 + 63.0 * log(distance / nearDistance) / log(endDistance / nearDistance);
}
