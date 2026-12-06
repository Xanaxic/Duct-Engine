struct OceanPath { uint topology; bool waterline, contradiction; };
OceanPath ClassifyOceanPath(float coverage, uint tag, float interfaceDepth, float opaqueDepth) {
    bool wet=coverage>=.5;
    bool hit=tag!=0 && interfaceDepth<opaqueDepth;
    OceanPath path;
    path.topology=(wet?3:1)+uint(hit);
    path.waterline=coverage>0 && coverage<1;
    path.contradiction=hit && !path.waterline && tag!=(wet?2:1);
    return path;
}

float3 OceanBoundaryColor(uint mode, float c, uint tag, OceanPath path) {
    if(mode==16) {
        float3 color=lerp(float3(.014,.035,.13),float3(.01,.55,.42),c);
        if(tag==1) color+=float3(0,.14,0);
        if(tag==2) color+=float3(.17,.07,0);
        return path.waterline?1:color;
    }
    float3 colors[4]={float3(.58,.72,.84),float3(.03,.8,.27),float3(.02,.10,.35),float3(1,.36,.05)};
    return path.contradiction?float3(1,0,0):path.waterline?float3(1,0,1):colors[path.topology-1];
}
