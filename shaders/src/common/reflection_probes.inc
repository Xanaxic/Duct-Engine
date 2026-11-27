struct LocalReflectionWeights {
    int first;
    int second;
    float firstWeight;
    float secondWeight;
    float globalWeight;
};

float ReflectionEdgeWeight(DUCT_INDIRECT_FLOAT3 position, DUCT_INDIRECT_FLOAT3 lo,
                           DUCT_INDIRECT_FLOAT3 hi, float width) {
    float edge = min(min(position.x - lo.x, hi.x - position.x),
                     min(min(position.y - lo.y, hi.y - position.y),
                         min(position.z - lo.z, hi.z - position.z)));
    return width > 0.0F ? clamp(edge / width, 0.0F, 1.0F) : 1.0F;
}

LocalReflectionWeights SelectLocalReflectionWeights(DUCT_INDIRECT_FLOAT3 position, uint mask,
                                                     int count) {
    LocalReflectionWeights result;
    result.first = -1;
    result.second = -1;
    result.firstWeight = 0.0F;
    result.secondWeight = 0.0F;
    result.globalWeight = 1.0F;
    int priority = 0;
    // Slots are sorted by priority, volume, stable SceneEntityId on the CPU.
    for (int i = 0; i < count; ++i) {
        if ((mask & (1u << uint(i))) == 0u) continue;
        DUCT_INDIRECT_FLOAT3 lo = DUCT_PROBE_MIN(i).xyz;
        DUCT_INDIRECT_FLOAT3 hi = DUCT_PROBE_MAX(i).xyz;
        if (position.x < lo.x || position.y < lo.y || position.z < lo.z ||
            position.x > hi.x || position.y > hi.y || position.z > hi.z) continue;
        int candidatePriority = DUCT_PROBE_PRIORITY(i);
        if (result.first >= 0 && candidatePriority != priority) break;
        float weight = ReflectionEdgeWeight(position, lo, hi, DUCT_PROBE_MIN(i).w);
        if (result.first < 0) {
            result.first = i;
            priority = candidatePriority;
            result.firstWeight = weight;
        } else {
            result.second = i;
            result.secondWeight = weight;
            break;
        }
    }
    float sum = result.firstWeight + result.secondWeight;
    if (sum > 0.0F) {
        float coverage = max(result.firstWeight, result.secondWeight);
        result.firstWeight = coverage * result.firstWeight / sum;
        result.secondWeight = coverage * result.secondWeight / sum;
        result.globalWeight = 1.0F - coverage;
    }
    return result;
}

DUCT_INDIRECT_FLOAT3 ReflectionParallaxDirection(DUCT_INDIRECT_FLOAT3 position,
                                                 DUCT_INDIRECT_FLOAT3 ray, int slot) {
    DUCT_INDIRECT_FLOAT3 lo = DUCT_PROBE_MIN(slot).xyz;
    DUCT_INDIRECT_FLOAT3 hi = DUCT_PROBE_MAX(slot).xyz;
    // An exactly parallel axis must not create NaN at a box face (0/0).
    float tx = ray.x == 0.0F ? 3.402823e38F : ((ray.x > 0.0F ? hi.x : lo.x) - position.x) / ray.x;
    float ty = ray.y == 0.0F ? 3.402823e38F : ((ray.y > 0.0F ? hi.y : lo.y) - position.y) / ray.y;
    float tz = ray.z == 0.0F ? 3.402823e38F : ((ray.z > 0.0F ? hi.z : lo.z) - position.z) / ray.z;
    DUCT_INDIRECT_FLOAT3 direction = position + ray * min(tx, min(ty, tz)) - DUCT_PROBE_CAPTURE(slot).xyz;
    // At the capture point on a box face, the zero-length exit vector has limit ray.
    return direction.x == 0.0F && direction.y == 0.0F && direction.z == 0.0F ? ray : direction;
}
