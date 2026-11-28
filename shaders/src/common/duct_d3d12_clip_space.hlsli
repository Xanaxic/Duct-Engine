#ifndef DUCT_D3D12_CLIP_SPACE_HLSLI
#define DUCT_D3D12_CLIP_SPACE_HLSLI

// Duct logical clip space is Vulkan-style: X grows right, Y grows down, and Z is [0, 1].
// D3D12 rasterization with the engine's positive-height viewport maps NDC Y in the opposite
// direction, so every product HLSL vertex stage crosses this ABI boundary exactly once.
float4 DuctLogicalClipToD3D12NativeClip(float4 logicalClip) {
    logicalClip.y = -logicalClip.y;
    return logicalClip;
}

// Shared vertex stages consume logical clip coordinates; only D3D12 needs conversion.
float4 DuctLogicalClipToNativeClip(float4 logicalClip) {
#ifdef __spirv__
    return logicalClip;
#else
    return DuctLogicalClipToD3D12NativeClip(logicalClip);
#endif
}

#endif
