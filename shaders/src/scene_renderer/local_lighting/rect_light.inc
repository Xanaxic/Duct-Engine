// Heitz et al., Real-Time Polygonal-Light Shading with Linearly Transformed Cosines (2016).
#ifdef DUCT_RECT_GLSL
#define RECT_ATAN2 atan
#else
#define RECT_ATAN2 atan2
#endif

float3 RectRotate(float4 q, float3 v) {
    return v + 2.0 * cross(q.xyz, cross(q.xyz, v) + q.w * v);
}

float3 RectLocal(float3 a, float3 x, float3 y, float3 n) {
    return float3(dot(a, x), dot(a, y), dot(a, n));
}

struct RectPolygon {
    float3 a, b, c, d, e, f;
    int count;
};

RectPolygon RectEmpty() {
    RectPolygon p;
    p.a = p.b = p.c = p.d = p.e = p.f = float3(0.0, 0.0, 0.0);
    p.count = 0;
    return p;
}

void RectAppend(inout RectPolygon p, float3 v) {
    switch (p.count) {
    case 0: p.a = v; break;
    case 1: p.b = v; break;
    case 2: p.c = v; break;
    case 3: p.d = v; break;
    case 4: p.e = v; break;
    case 5: p.f = v; break;
    }
    ++p.count;
}

void RectClipEdge(inout RectPolygon p, float3 a, float3 b) {
    if (a.z >= 0.0)
        RectAppend(p, a);
    if ((a.z > 0.0 && b.z < 0.0) || (a.z < 0.0 && b.z > 0.0))
        RectAppend(p, float3((a.z * b.xy - b.z * a.xy) / (a.z - b.z), 0.0));
}

RectPolygon RectClipHorizon(RectPolygon p) {
    RectPolygon clipped = RectEmpty();
    if (p.count < 3)
        return clipped;
    RectClipEdge(clipped, p.a, p.b);
    RectClipEdge(clipped, p.b, p.c);
    if (p.count == 3)
        RectClipEdge(clipped, p.c, p.a);
    else {
        RectClipEdge(clipped, p.c, p.d);
        if (p.count == 4)
            RectClipEdge(clipped, p.d, p.a);
        else {
            RectClipEdge(clipped, p.d, p.e);
            RectClipEdge(clipped, p.e, p.a);
        }
    }
    return clipped;
}

float RectMinorEdge(float3 a, float3 b) {
    float3 axis = cross(a, b);
    float sine = length(axis);
    // Continuous limit atan2(sin(theta), cos(theta)) / sin(theta) -> 1.
    return sine <= 1e-7 ? axis.z : axis.z * (RECT_ATAN2(sine, dot(a, b)) / sine);
}

float RectEdge(float3 a, float3 b) {
    float3 ua = normalize(a), ub = normalize(b);
    if (dot(ua, ub) < -0.9999) {
        // Unnormalized points share the emitter plane, so their midpoint stays on the
        // correct minor arc even when unit endpoints nearly cancel.
        float3 middle = normalize(a + b);
        return RectMinorEdge(ua, middle) + RectMinorEdge(middle, ub);
    }
    return RectMinorEdge(ua, ub);
}

float RectCosine(RectPolygon p) {
    if (p.count < 3)
        return 0.0;
    float sum = RectEdge(p.a, p.b) + RectEdge(p.b, p.c);
    if (p.count == 3)
        sum += RectEdge(p.c, p.a);
    else {
        sum += RectEdge(p.c, p.d);
        if (p.count == 4)
            sum += RectEdge(p.d, p.a);
        else {
            sum += RectEdge(p.d, p.e);
            if (p.count == 5)
                sum += RectEdge(p.e, p.a);
            else
                sum += RectEdge(p.e, p.f) + RectEdge(p.f, p.a);
        }
    }
    return abs(sum) * (0.5 / kPi);
}

float RectFresnelWeight(float3 l, float3 v) {
    float3 h = v + normalize(l);
    float h2 = dot(h, h);
    if (h2 <= kVectorEpsilon)
        return 0.0;
    float f = 1.0 - clamp(dot(v, h) * rsqrt(h2), 0.0, 1.0);
    float f2 = f * f;
    return f2 * f2 * f;
}

float RectFresnelTriangle(float3 a, float3 b, float3 c, float3 v) {
    float area = abs(RectEdge(a, b) + RectEdge(b, c) + RectEdge(c, a)) * (0.5 / kPi);
    float3 ua = normalize(a), ub = normalize(b), uc = normalize(c);
    float3 sum = ua + ub + uc;
    return area * (RectFresnelWeight(sum + 3.0 * ua, v) +
                   RectFresnelWeight(sum + 3.0 * ub, v) +
                   RectFresnelWeight(sum + 3.0 * uc, v)) / 3.0;
}

float3 RectTransform(float3 r, float4 coefficients, float2 scales) {
    float x = scales.x * (r.x + coefficients.z * r.z);
    return float3(x, r.y, coefficients.w * x + scales.y * r.z);
}

float3 RectLighting(uint light, float3 p, float3 n, float3 v, float nv,
                    float3 albedo, float3 f0, float metallic, float roughness) {
    float3 center = ReadLightVector(light), r = p - center;
    float4 orientation = float4(ReadLightVector(light + 4u), asfloat(lightTable[light + 7u]));
    float3 lx = RectRotate(orientation, float3(1, 0, 0));
    float3 ly = RectRotate(orientation, float3(0, 1, 0));
    float h = dot(r, RectRotate(orientation, float3(0, 0, 1)));
    if (h <= 0.0)
        return float3(0, 0, 0);
    float2 size = 0.5 * float2(asfloat(lightTable[light + 12u]), asfloat(lightTable[light + 14u]));
    if (min(size.x, size.y) <= 0.0)
        return float3(0, 0, 0);
    float2 near = max(abs(float2(dot(r, lx), dot(r, ly))) - size, float2(0, 0));
    float range = asfloat(lightTable[light + 15u]);
    float rr = (dot(near, near) + h * h) / (range * range);
    if (rr >= 1.0)
        return float3(0, 0, 0);
    float falloff = 1.0 - rr * rr;
    float strength = asfloat(lightTable[light + 11u]) * falloff * falloff;
    float3 color = ReadLightVector(light + 8u);

    float signedNv = clamp(dot(n, v), -1.0, 1.0);
    float3 tangent = v - n * signedNv;
    float3 x = normalize(dot(tangent, tangent) > 1e-12
        ? tangent : cross(abs(n.y) < 0.8 ? float3(0, 1, 0) : float3(1, 0, 0), n));
    float3 y = cross(n, x);
    float3 c = RectLocal(-r, x, y, n);
    float3 dx = RectLocal(lx * size.x, x, y, n);
    float3 dy = RectLocal(ly * size.y, x, y, n);
    RectPolygon emitter = RectEmpty();
    emitter.a = c - dx - dy;
    emitter.b = c + dx - dy;
    emitter.c = c + dx + dy;
    emitter.d = c - dx + dy;
    emitter.count = 4;
    RectPolygon polygon = RectClipHorizon(emitter);
    if (polygon.count < 3)
        return float3(0, 0, 0);

    float3 diffuse = float3(0, 0, 0);
    if (metallic < 1.0) {
        float g0 = RectCosine(polygon);
        float3 view = RectLocal(v, x, y, n);
        float gc = RectFresnelTriangle(polygon.a, polygon.b, polygon.c, view);
        if (polygon.count >= 4)
            gc += RectFresnelTriangle(polygon.a, polygon.c, polygon.d, view);
        if (polygon.count == 5)
            gc += RectFresnelTriangle(polygon.a, polygon.d, polygon.e, view);
        diffuse = (1.0 - metallic) * albedo * (1.0 - f0) * (g0 - clamp(gc, 0.0, g0));
    }

    float2 atlas = EnvironmentLutSize();
    float2 brdfSize = atlas - float2(128.0, 64.0);
    float theta = acos(signedNv) * (2.0 / kPi);
    float row = theta <= 1.0 ? 47.0 * theta : 47.0 + 16.0 * (theta - 1.0);
    float column = 63.0 * clamp(log(roughness / kMinRoughness) / log(1.0 / kMinRoughness), 0.0, 1.0);
    float2 uv = brdfSize + clamp(float2(column, row), 0.0, 63.0) + 0.5;
    float4 shape = SampleEnvironmentLut(uv / atlas);
    float2 energy = SampleEnvironmentLut((uv + float2(64.0, 0.0)) / atlas).xy;
    float2 scales = exp2(shape.xy);
    polygon.a = RectTransform(polygon.a, shape, scales);
    polygon.b = RectTransform(polygon.b, shape, scales);
    polygon.c = RectTransform(polygon.c, shape, scales);
    polygon.d = RectTransform(polygon.d, shape, scales);
    polygon.e = RectTransform(polygon.e, shape, scales);
    // B^-T * (0,0,1) is (-v,0,1)/d for this triangular factorization.
    float mass = 0.5 * (1.0 + rsqrt(1.0 + shape.w * shape.w));
    float form = RectCosine(RectClipHorizon(polygon)) / mass;
    return (diffuse + form * (f0 * energy.x + (1.0 - f0) * energy.y)) * color * strength;
}

#undef RECT_ATAN2
