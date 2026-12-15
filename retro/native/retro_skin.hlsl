#include "retro_surface.hlsli"

cbuffer Appearance : register(b3)
{
    uint colorSampler : packoffset(c0.x);
    uint baseColor : packoffset(c4.z);
    uint baseMip : packoffset(c5.x);
    uint cameraId : packoffset(c27.x);
};

struct SkinInput
{
    float4 pixel : SV_Position;
    float3 world : TEXCOORD15;
    float2 uv : CUSTOM0;
    float2 layer : CUSTOM1;
    float4 tint : CUSTOM2;
    float3 projection : CUSTOM3;
    float weight : CUSTOM4;
    float3 detail5 : CUSTOM5;
    float2 mask : CUSTOM6;
    float3 detail7 : CUSTOM7;
    float3 detail8 : CUSTOM8;
    float3 detail9 : CUSTOM9;
    float3 basisX : CUSTOM10;
    float3 basisY : CUSTOM11;
    float3 basisZ : CUSTOM12;
    nointerpolation uint instance : CUSTOM13;
    float3 previous : CUSTOM14;
    float3 lastWorld : CUSTOM15;
};

Surface shade_skin(SkinInput input)
{
    float3 color = Pigment(baseColor, baseMip, colorSampler, input.uv);
    Surface surface = Matte(color, input.pixel.xy, input.world, input.previous, cameraId);
    surface.velocity = input.world - input.lastWorld;
    return surface;
}
