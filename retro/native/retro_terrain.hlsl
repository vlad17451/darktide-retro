#include "retro_surface.hlsli"

cbuffer Ground : register(b1)
{
    uint cameraId : packoffset(c8.x);
    uint colorSampler : packoffset(c19.x);
    uint greenColor : packoffset(c23.z);
    uint greenMip : packoffset(c24.x);
    uint redColor : packoffset(c24.z);
    uint redMip : packoffset(c25.x);
    uint baseColor : packoffset(c25.z);
    uint baseMip : packoffset(c26.x);
};

Texture2D<float4> mixture : register(t0);
SamplerState mixtureFilter : register(s0);

struct GroundInput
{
    float4 pixel : SV_Position;
    float4 tint : COLOR0;
    float2 tile : CUSTOM0;
    float2 coverage : CUSTOM1;
    float2 projection : CUSTOM2;
    float3 basisX : CUSTOM3;
    float3 basisY : CUSTOM4;
    float3 basisZ : CUSTOM5;
    float3 world : CUSTOM6;
    float2 blend : CUSTOM7;
    float detail : CUSTOM8;
    float3 previous : CUSTOM9;
};

Surface shade_terrain(GroundInput input)
{
    float2 weight = mixture.Sample(mixtureFilter, input.coverage).rg;
    float2 steps = round(saturate(weight) * 4.0) * 0.25;
    float3 base = Pigment(baseColor, baseMip, colorSampler, input.tile);
    float3 red = Pigment(redColor, redMip, colorSampler, input.tile);
    float3 green = Pigment(greenColor, greenMip, colorSampler, input.tile);
    float3 sediment = lerp(lerp(base, red, steps.x), green, steps.y);
    return Matte(sediment, input.pixel.xy, input.world, input.previous, cameraId);
}
