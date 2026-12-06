#include "ocean_near_view.hlsli"
#ifdef __spirv__
[[vk::binding(3, 0), vk::image_format("rgba32f")]]
#endif
RWTexture2D<float4> triangles : register(u3, space0);
#ifdef __spirv__
[[vk::binding(4, 0), vk::image_format("r8")]]
#endif
RWTexture2D<unorm float> coverage : register(u4, space0);

float Orient(float2 a,float2 b) { return a.x*b.y-a.y*b.x; }
// One owner for a shared edge, independent of triangle winding.
bool InsideEdge(float w,float2 e) { return w>0 || (w==0 && (e.y>0 || (e.y==0 && e.x<0))); }
// Most resting patches in the horizontal L1 search disk send no displaced triangle into
// the near rectangle. Share the nonempty rows across 64 pixels; overflow retains every row.
groupshared uint activeCount;
groupshared uint2 activeRows[64];
struct Section { uint parity, sheets; bool cut; };
Section VerticalSection(float3 p,float3 dx,float3 dy,uint rows,bool checkCut) {
    Section s=(Section)0;
    float halfPixelY=.5*(abs(dx.y)+abs(dy.y));
    if(p.y+halfPixelY<ocean.optics.x-nearView.envelope.x) { s.parity=1; return s; }
    if(p.y-halfPixelY>ocean.optics.x+nearView.envelope.x) return s;
    float2 radius=.5*(abs(dx.xz)+abs(dy.xz));
    bool compact=activeCount<=64;
    for(uint k=0;k<(compact?activeCount:rows);++k) {
        uint row=compact?activeRows[k].x:k;
        uint n=compact?activeRows[k].y:uint(triangles[uint2(0,row)].x);
        for(uint i=0;i<n;++i) {
            float3 a=triangles[uint2(1+i*3,row)].xyz, b=triangles[uint2(2+i*3,row)].xyz, c=triangles[uint2(3+i*3,row)].xyz;
            if(any(max(a.xz,max(b.xz,c.xz))<p.xz-radius)||any(min(a.xz,min(b.xz,c.xz))>p.xz+radius)) continue;
            float3 ab=b-a,ac=c-a;
            float3 normal=cross(ab,ac);
            float dist=dot(normal,p-a);
            if(checkCut && abs(dist)<=.5*(abs(dot(normal,dx))+abs(dot(normal,dy))) && any(normal!=0)) s.cut=true;
            float signedArea=Orient(ab.xz,ac.xz);
            if(signedArea==0) continue;
            float signArea=sign(signedArea);
            float2 e0=b.xz-a.xz,e1=c.xz-b.xz,e2=a.xz-c.xz;
            if(InsideEdge(signArea*Orient(a.xz-p.xz,b.xz-p.xz),signArea*e0) &&
               InsideEdge(signArea*Orient(b.xz-p.xz,c.xz-p.xz),signArea*e1) &&
               InsideEdge(signArea*Orient(c.xz-p.xz,a.xz-p.xz),signArea*e2)) {
                ++s.sheets;
                if(dist*normal.y<0) s.parity^=1;
            }
        }
    }
    return s;
}
// Seed a local Newton solve with the inverse at the centre of the group. The
// tile plane test below certifies that no other sheet crosses these 8x8 rays.
groupshared float2 restCentre;
groupshared float4 jacobian;
groupshared float determinant;
groupshared uint uniformSide;
groupshared float signedHeights[64];
float2 InverseShift(float2 v) {
    return float2(jacobian.w*v.x-jacobian.z*v.y,-jacobian.y*v.x+jacobian.x*v.y)/determinant;
}
[numthreads(8,8,1)]
void main(uint3 id:SV_DispatchThreadID, uint lane:SV_GroupIndex, uint3 group:SV_GroupID) {
    if(lane==0) activeCount=0;
    GroupMemoryBarrierWithGroupSync();
    for(uint row=lane;row<uint(nearView.eyeAndPatchCount.w);row+=64) {
        uint count=uint(triangles[uint2(0,row)].x);
        if(count) {
            uint i; InterlockedAdd(activeCount,1,i);
            if(i<64) activeRows[i]=uint2(row,count);
        }
    }
    GroupMemoryBarrierWithGroupSync();
    float2 xy=float2(id.xy)+.5;
    float3 p=NearPoint(xy), dx=NearPoint(xy+float2(1,0))-p, dy=NearPoint(xy+float2(0,1))-p;
    float3 centre=NearPoint(float2(group.xy*8)+4);
    uint rows=uint(nearView.eyeAndPatchCount.w);
    if(lane==0) {
        Section tile=VerticalSection(centre,8*dx,8*dy,rows,true);
        uniformSide=(!tile.cut && tile.sheets==1)?tile.parity:2;
        restCentre=centre.xz;
        [unroll] for(uint i=0;i<3;++i) restCentre=centre.xz-OceanMeshWave(restCentre).xz;
        float e=kLengths.w/ocean.lighting.w;
        float2 w=OceanMeshWave(restCentre).xz;
        float2 jx=(OceanMeshWave(restCentre+float2(e,0)).xz-w)/e+float2(1,0);
        float2 jz=(OceanMeshWave(restCentre+float2(0,e)).xz-w)/e+float2(0,1);
        jacobian=float4(jx,jz); determinant=Orient(jx,jz);
    }
    GroupMemoryBarrierWithGroupSync();
    float residual=1e20;
    float f=0;
    if(uniformSide!=2 && determinant>.1) {
        float2 q=restCentre+InverseShift(p.xz-centre.xz);
        float3 w=OceanMeshWave(q);
        q+=InverseShift(p.xz-(q+w.xz));
        w=OceanMeshWave(q);
        residual=length(q+w.xz-p.xz);
        f=p.y-ocean.optics.x-w.y;
    }
    signedHeights[lane]=f;
    GroupMemoryBarrierWithGroupSync();
    if(any(id.xy>=uint2(ocean.ssrExtent.xy))) return;
    float footprint=abs(f-signedHeights[lane^1])+abs(f-signedHeights[lane^8]);
    if(uniformSide!=2 && residual<=max(length(dx.xz),length(dy.xz)) &&
       abs(f)>.5*footprint && uint(f<0)==uniformSide) {
        coverage[id.xy]=saturate(.5-f/max(footprint,1e-20)); return;
    }
    Section section=VerticalSection(p,dx,dy,rows,true);
    if(!section.cut) { coverage[id.xy]=section.parity; return; }
    uint votes=0;
    [unroll] for(uint j=0;j<4;++j) {
        float2 shift=float2(j&1,j>>1)*.5-.25;
        votes+=VerticalSection(p+shift.x*dx+shift.y*dy,0,0,rows,false).parity;
    }
    coverage[id.xy]=votes*.25;
}
