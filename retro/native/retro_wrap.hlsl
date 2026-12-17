#include "retro_surface.hlsli"

cbuffer Appearance : register(b3)
{
    uint colorSampler : packoffset(c0.x);
    uint baseColor : packoffset(c9.z);
    uint baseMip : packoffset(c10.x);
    uint cameraId : packoffset(c37.x);
    float fade : packoffset(c37.y);
};

struct WrapInput
{
    float4 pixel : SV_Position;
    float3 world : TEXCOORD15;
    float2 weave : CUSTOM0;
    float2 lining : CUSTOM1;
    float2 uv : CUSTOM2;
    float2 mask : CUSTOM3;
    float4 tint : CUSTOM4;
    float3 projection : CUSTOM5;
    float weight : CUSTOM6;
    float2 layer7 : CUSTOM7;
    float2 layer8 : CUSTOM8;
    float2 layer9 : CUSTOM9;
    float3 detail10 : CUSTOM10;
    float3 detail11 : CUSTOM11;
    float2 decal : CUSTOM12;
    float3 detail13 : CUSTOM13;
    float3 detail14 : CUSTOM14;
    float3 detail15 : CUSTOM15;
    float3 detail16 : CUSTOM16;
    float3 detail17 : CUSTOM17;
    float3 basisX : CUSTOM18;
    float3 basisY : CUSTOM19;
    float3 basisZ : CUSTOM20;
    nointerpolation uint instance : CUSTOM21;
    bool front : SV_IsFrontFace;
    float3 previous : CUSTOM22;
    float3 lastWorld : CUSTOM23;
};

uint Rank(uint2 pixel)
{
    return ((pixel.x ^ pixel.y) & 1u) * 2u + (pixel.y & 1u);
}

Surface shade_wrap(WrapInput input)
{
    float4 color = DiffuseLayer(baseColor, baseMip, colorSampler, input.uv);
#ifdef RETRO_PIXEL_TEXTURES
    Surface surface = Matte(Pigment(baseColor, baseMip, colorSampler, input.uv), input.pixel.xy, input.world, input.previous, cameraId);
#else
    Surface surface = Matte(color.rgb, input.pixel.xy, input.world, input.previous, cameraId);
#endif
    surface.velocity = input.world - input.lastWorld;
    uint2 pixel = uint2(input.pixel.xy);
    float threshold = (Rank(pixel) * 4u + Rank(pixel >> 1) + 0.5) / 16.0;
    clip(min(color.a - 0.5, 1.0 - fade - threshold));
    return surface;
}
