#include "retro_surface.hlsli"

cbuffer Appearance : register(b3)
{
    uint colorSampler : packoffset(c0.x);
    uint baseColor : packoffset(c4.z);
    uint baseMip : packoffset(c5.x);
    uint cameraId : packoffset(c27.x);
};

struct WalkerInput
{
    float4 pixel : SV_Position;
    float3 world : TEXCOORD15;
    float2 uv : CUSTOM0;
    float2 layer1 : CUSTOM1;
    float2 layer2 : CUSTOM2;
    float2 layer3 : CUSTOM3;
    float2 layer4 : CUSTOM4;
    float4 tint : CUSTOM5;
    float3 projection : CUSTOM6;
    float weight : CUSTOM7;
    float2 layer8 : CUSTOM8;
    float3 detail9 : CUSTOM9;
    float3 detail10 : CUSTOM10;
    float4 detail11 : CUSTOM11;
    float3 detail12 : CUSTOM12;
    float3 detail13 : CUSTOM13;
    float blend : CUSTOM14;
    float3 basisX : CUSTOM15;
    float3 basisY : CUSTOM16;
    float3 basisZ : CUSTOM17;
    nointerpolation uint instance : CUSTOM18;
    float3 previous : CUSTOM19;
    float3 lastWorld : CUSTOM20;
};

Surface shade_walker(WalkerInput input)
{
    float3 color = Pigment(baseColor, baseMip, colorSampler, input.uv);
    Surface surface = Matte(color, input.pixel.xy, input.world, input.previous, cameraId);
    surface.velocity = input.world - input.lastWorld;
    return surface;
}
