#ifdef DUCT_RECT_GLSL
#define RectConst const
#define RectAtan2 atan
#define RectAtan atan
#else
#define RectConst static const
#define RectAtan2 atan2
#define RectAtan atan
#endif

#include "rect_light_gauss.inc"

RectConst float kRectPi = 3.14159265358979323846;
RectConst float kRectHalfPi = kRectPi * 0.5;
RectConst float kRectTau = 2.0 * kRectPi;
RectConst float kRectGeom = 1.0e-6;
RectConst float kRectFloorD = 0.00564189583548;

float3 RectRotate(float4 q, float3 v) {
    return v + 2.0 * cross(q.xyz, cross(q.xyz, v) + q.w * v);
}
float RectCross2(float3 a, float3 b) { return a.x*b.y-a.y*b.x; }
float3 RectLocal(float3 a, float3 x, float3 y, float3 n) {
    return float3(dot(a,x),dot(a,y),dot(a,n));
}
void RectPushAngle(inout float angles[25], inout int n, float3 direction) {
    if(dot(direction.xy,direction.xy)<=kRectGeom*kRectGeom) return;
    float a=RectAtan2(direction.y,direction.x);
    angles[n++]=a<0.0?a+kRectTau:a;
}
int RectEvents(float3 ray[4], float3 v, float3 planes[5], out float angles[25], out float projectedCosine) {
    float3 polygon[6];
    int count=0, size=0;
    projectedCosine = 0.0;
    for(int i=0;i<4;++i) {
        float3 a=ray[i],b=ray[(i+1)%4];
        if(a.z>=0.0) polygon[count++]=normalize(a);
        if(a.z*b.z<0.0) polygon[count++]=normalize(a+(b-a)*(a.z/(a.z-b.z)));
    }
    if(count<3) return 0;
    for(int i=0;i<count;++i) {
        float3 a=polygon[i],end=polygon[(i+1)%count];
        RectPushAngle(angles,size,v+a);
        float cosLen=clamp(dot(end,a),-1.0,1.0);
        float3 tangent=end-a*cosLen;
        if(dot(tangent,tangent)<=kRectGeom*kRectGeom) continue;
        float3 b = normalize(tangent);
        float k = RectCross2(a, b);
        // The z component of the spherical polygon's vector area gives the
        // exact integral of N.L over the clipped solid angle.
        projectedCosine += 0.5 * k * acos(cosLen);
        float2 coeff = float2(RectCross2(v, b), -RectCross2(v, a));
        float len2 = dot(coeff, coeff);
        float discr = len2 - k * k;
        if (len2 > kRectGeom * kRectGeom && discr > 0.0) {
            // Solve the great-circle extremum directly for (cos(s), sin(s)).
            float2 along = (-k / len2) * coeff;
            float2 offset = (sqrt(discr) / len2) * float2(-coeff.y, coeff.x);
            for (int j = 0; j < 2; ++j) {
                float2 direction = along + (j == 0 ? -offset : offset);
                if (direction.y > 0.0 && direction.x > cosLen)
                    RectPushAngle(angles, size, v + a * direction.x + b * direction.y);
            }
        }
    }
    for(int i=0;i<5;++i) {
        float3 e=planes[i];
        if(abs(2.0*e.z*v.z-dot(e,v))<kRectGeom) {
            float3 g=e*v.z+v*e.z;
            RectPushAngle(angles,size,float3(-g.y,g.x,0.0));
            RectPushAngle(angles,size,float3(g.y,-g.x,0.0));
        }
    }
    for(int i=1;i<size;++i) {
        float a=angles[i]; int j=i;
        while(j>0) {
            if(angles[j-1]<=a) break;
            angles[j]=angles[j-1]; --j;
        }
        angles[j]=a;
    }
    int outCount=0;
    for(int i=0;i<size;++i) {
        if(outCount>0 && angles[i]-angles[outCount-1]<=kRectGeom) continue;
        angles[outCount++]=angles[i];
    }
    return outCount;
}

int RectRadial(float3 v, float3 u, float3 planes[5], out float2 spans[6]) {
    // Outside a positive-leading quadratic's two roots is allowed. Intersect
    // the linear/negative-leading bounds first; only then cut out any holes.
    const float inf = 1.0e20;
    float lower = 0.0, upper = inf;
    float2 holes[5];
    int holeCount = 0;
    float vu = dot(v, u);
    for (int i = 0; i < 5; ++i) {
        float3 e = planes[i];
        float eu = dot(e, u), ev = dot(e, v);
        float a = 2.0 * eu * vu - ev;
        float b = 2.0 * (e.z * vu + eu * v.z);
        float c = 2.0 * e.z * v.z - ev;
        if (abs(a) < kRectGeom) {
            if (abs(b) < kRectGeom) {
                if (c < 0.0) return 0;
            } else {
                float t = -c / b;
                if (b > 0.0) lower = max(lower, t);
                else upper = min(upper, t);
            }
        } else {
            float disc = b*b - 4.0*a*c;
            if (disc <= 0.0) {
                if (a < 0.0) return 0;
            } else {
                float q = -0.5 * (b + (b >= 0.0 ? 1.0 : -1.0) * sqrt(disc));
                float first = q / a, second = c / q;
                float lo = min(first, second), hi = max(first, second);
                if (a < 0.0) {
                    lower = max(lower, lo);
                    upper = min(upper, hi);
                } else if (lo <= lower) {
                    if (hi > lower) lower = hi;
                } else if (hi >= upper) {
                    upper = min(upper, lo);
                } else {
                    holes[holeCount++] = float2(lo, hi);
                }
            }
        }
        if (upper <= lower) return 0;
    }
    int count = 0;
    float angularStart = RectAtan(lower);
    float angularEnd = upper < inf ? RectAtan(upper) : kRectHalfPi;
    // Find the next hole by start, and then advance across the union of holes.
    // One convex outer slope interval can be split into at most six intervals.
    for (int j = 0; j < holeCount && lower < upper; ++j) {
        float nextLo = upper, nextHi = lower;
        for (int k = 0; k < holeCount; ++k) {
            float2 gap = holes[k];
            if (gap.y <= lower || gap.x >= nextLo) continue;
            nextLo = gap.x;
            nextHi = gap.y;
        }
        if (nextHi <= lower) break;
        if (nextLo > lower) {
            float next = RectAtan(nextLo);
            if (next - angularStart > kRectGeom)
                spans[count++] = float2(angularStart, next);
        }
        lower = nextHi;
        angularStart = RectAtan(lower);
    }
    if (angularEnd - angularStart > kRectGeom)
        spans[count++] = float2(angularStart, angularEnd);
    return count;
}
void RectPartition(inout float3 pieces[8],inout int count,float lo,float hi,int band) {
    if(hi-lo>kRectGeom) pieces[count++]=float3(lo,hi,float(band));
}
void RectAllocate(inout float weights[25],int count,int budget,int reserve,out int result[25]) {
    float total=0.0;
    for(int i=0;i<count;++i) total+=weights[i];
    int extra=budget-count*reserve, used=0;
    for(int i=0;i<count;++i) {
        float exact=float(extra)*weights[i]/total;
        int floorCount=int(exact); used+=floorCount;
        result[i]=floorCount+reserve; weights[i]=exact-float(floorCount);
    }
    for(int i=used;i<extra;++i) {
        int best=0;
        for(int j=1;j<count;++j)
            if(weights[j]>weights[best]) best=j;
        ++result[best]; weights[best]=-1.0;
    }
}
float RectCut(float a2,float den) {
    if(a2>=den) return 0.0;
    if(den>=1.0) return kRectHalfPi;
    return RectAtan(sqrt((den-a2)/(1.0-den)));
}
float RectInvTanMass(float theta,float a2) {
    float c=cos(theta),s=sin(theta);
    return c*c/(a2*c*c+s*s);
}
float RectProjectedMass(float3 p,float a2) {
    if(p.z==0.0) {
        float a=sin(p.x),b=sin(p.y);
        return a2/(2.0*kEpsilon)*(b*b-a*a);
    }
    return a2/(2.0*kRectPi)*(RectInvTanMass(p.x,a2)-RectInvTanMass(p.y,a2));
}
// sin(theta), cos(theta), and the radial solid-angle weight.
float3 RectSample(float3 p, float a2, float scale, float z) {
    if (p.z == 0.0) {
        float a = cos(p.x), b = cos(p.y);
        float c = clamp(a + (b - a) * z, 0.0, 1.0);
        return float3(sqrt(max(1.0 - c * c, 0.0)), c, a - b);
    }
    if (p.z == 1.0) {
        float a = scale * RectInvTanMass(p.x, a2), b = scale * RectInvTanMass(p.y, a2);
        float t = a + (b - a) * z;
        float slope2 = max(scale / t - a2, 0.0);
        float c = rsqrt(1.0 + slope2);
        return float3(sqrt(slope2) * c, c, (a - b) * scale / (2.0 * t * t) * c * c * c);
    }
    float w = p.y - p.x;
    float theta = p.x + w * z;
    float sn = sin(theta);
    return float3(sn, cos(theta), w * sn);
}

float3 RectLighting(uint light,float3 p,float3 n,float3 v,float nv,
                    float3 albedo,float3 f0,float metallic,float roughness) {
    float3 c=ReadLightVector(light),r=p-c;
    float4 q=float4(ReadLightVector(light+4u),asfloat(lightTable[light+7u]));
    float3 lx=RectRotate(q,float3(1,0,0)),ly=RectRotate(q,float3(0,1,0));
    float3 face=RectRotate(q,float3(0,0,1));
    float h=dot(r,face);
    if(h<=0.0) return float3(0,0,0);
    float2 size=0.5*float2(asfloat(lightTable[light+12u]),asfloat(lightTable[light+14u]));
    float2 near=max(abs(float2(dot(r,lx),dot(r,ly)))-size,float2(0,0));
    float range=asfloat(lightTable[light+15u]);
    float rr=(dot(near,near)+h*h)/(range*range);
    if(rr>=1.0) return float3(0,0,0);
    float falloff=1.0-rr*rr;
    float strength=asfloat(lightTable[light+11u])*falloff*falloff;
    float3 color=ReadLightVector(light+8u);
    float3 x=normalize(cross(abs(n.y)<0.8?float3(0,1,0):float3(1,0,0),n)), y=cross(n,x);
    float3 vL=RectLocal(v,x,y,n);
    float3 center=RectLocal(-r,x,y,n);
    float3 dx=RectLocal(lx*size.x,x,y,n),dy=RectLocal(ly*size.y,x,y,n);
    float3 rays[4]; rays[0]=center-dx-dy;rays[1]=center+dx-dy;
    rays[2]=center+dx+dy;rays[3]=center-dx+dy;
    float3 planes[5];
    for(int i=0;i<4;++i) {
        float3 e=normalize(cross(rays[i],rays[(i+1)%4]));
        planes[i]=dot(e,center)>=0.0?e:-e;
    }
    planes[4]=float3(0,0,1);
    float angles[25];
    float projectedCosine;
    int events = RectEvents(rays, vL, planes, angles, projectedCosine);
    if(events==0) return float3(0,0,0);
    float2 sectors[25]; float weights[25]; int sectorCount=0;
    for(int i=0;i<events;++i) {
        float a=angles[i];
        float b=i+1<events?angles[i+1]:angles[0]+kRectTau;
        if(b-a<=kRectGeom) continue;
        float mid=(a+b)*0.5;float2 spans[6];
        if(RectRadial(vL,float3(cos(mid),sin(mid),0),planes,spans)==0) continue;
        sectors[sectorCount]=float2(a,b);
        weights[sectorCount++]=b-a;
    }
    if(sectorCount==0) return float3(0,0,0);
    int phiNodes[25];
    RectAllocate(weights, sectorCount, max(18, sectorCount), sectorCount <= 9 ? 2 : 1, phiNodes);
    float rho=roughness*roughness;float a2=rho*rho;
    float scale=max(a2,kRectFloorD);
    float2 cuts=float2(RectCut(a2,kRectFloorD),RectCut(a2,2.0*scale));
    float gView = GeometrySchlickGGX(nv, roughness);
    float3 diffuse = (1.0 - metallic) * albedo / kPi;
    float rPlus = roughness + 1.0;
    float smithK = rPlus * rPlus / 8.0;
    float3 result=float3(0,0,0);
    for(int j=0;j<sectorCount;++j) {
        float2 sec=sectors[j]; float width=sec.y-sec.x;
        int nPhi=phiNodes[j];
        for(int i=0;i<nPhi;++i) {
            float2 g=RectGauss(nPhi,i);
            float t=g.x;
            float phi=sec.x+width*t*t*(3.0-2.0*t);
            float wp=g.y*width*(6.0*t*(1.0-t));
            float3 u=float3(cos(phi),sin(phi),0);
            float vu = dot(vL, u);
            float2 spans[6]; int nSpan=RectRadial(vL,u,planes,spans);
            float3 parts[8];int split=0;
            for(int k=0;k<nSpan;++k) {
                float2 interval=spans[k];
                float a=clamp(cuts.x,interval.x,interval.y), b=clamp(cuts.y,interval.x,interval.y);
                RectPartition(parts,split,interval.x,a,0);
                RectPartition(parts,split,a,b,1);
                RectPartition(parts,split,b,interval.y,2);
            }
            if(split==0) continue;
            int thetaNodes[25];
            if (split >= 4) {
                for (int k = 0; k < split; ++k) thetaNodes[k] = 1;
            } else if (split == 1) {
                thetaNodes[0] = 4;
            } else {
                float weightsR[25], solidR[8];
                float gd = 0.0, solid = 0.0;
                for (int k = 0; k < split; ++k) {
                    weightsR[k] = max(RectProjectedMass(parts[k], a2), 0.0);
                    gd += weightsR[k];
                    solidR[k] = cos(parts[k].x) - cos(parts[k].y);
                    solid += solidR[k];
                }
                if (gd <= 0.0 || solid <= 0.0) continue;
                for (int k = 0; k < split; ++k)
                    weightsR[k] = weightsR[k] / gd + solidR[k] / solid;
                RectAllocate(weightsR, split, 4, 1, thetaNodes);
            }
            for(int k=0;k<split;++k) {
                int nTheta=thetaNodes[k];
                for(int m=0;m<nTheta;++m) {
                    float2 gz=RectGauss(nTheta,m);
                    float3 sampleAngle = RectSample(parts[k], a2, scale, gz.x);
                    float nh = sampleAngle.y;
                    float vh = vu * sampleAngle.x + nv * nh;
                    float nl = 2.0 * vh * nh - nv;
                    if (nl <= 0.0 || 4.0 * vh * vh <= kVectorEpsilon)
                        continue;
                    float dDen = nh * nh * (a2 - 1.0) + 1.0;
                    float distribution = a2 / max(kPi * dDen * dDen, kEpsilon);
                    float gLight = nl / max(nl * (1.0 - smithK) + smithK, kEpsilon);
                    float specular = distribution * gView * gLight / max(4.0 * nv * nl, kEpsilon);
                    float3 f = FresnelSchlick(vh, f0);
                    float domega = 4.0 * abs(vh) * wp * gz.y * sampleAngle.z;
                    result += ((f0 - f) * diffuse + specular * f) * (domega * nl);
                }
            }
        }
    }
    // The constant part of diffuse is analytic. Only Schlick's angular
    // remainder and the unchanged specular BRDF need quadrature.
    result += abs(projectedCosine) * ((1.0 - f0) * diffuse);
    return max(result, float3(0.0, 0.0, 0.0)) * color * strength;
}
#undef RectConst
#undef RectAtan2
#undef RectAtan
