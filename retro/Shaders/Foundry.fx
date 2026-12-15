#define RETRO_EXPOSURE 0.0
#define RETRO_CONTRAST 1.0
#include "Retro.fxh"

float4 Grade(float4 position : SV_Position) : SV_Target
{
    uint2 cell;
    float4 pixel = RetroSample(position, cell);
    float light = dot(pixel.rgb, float3(0.22, 0.70, 0.08));
    float3 enamel = lerp(light.xxx, pixel.rgb, 1.16);
    float3 tint = lerp(float3(-0.045, 0.012, 0.052), float3(0.053, 0.012, -0.045), light);
    float3 color = saturate(enamel + (0.021 + tint) * (4.0 * light * (1.0 - light)));
    float threshold = (4u * Rank2(cell) + Rank2(cell >> 1u) + 0.5) / 16.0;
    const float3 steps = float3(15.0, 19.0, 15.0);
    return float4(floor(color * steps + threshold) / steps, pixel.a);
}

technique Foundry
{
    pass
    {
        VertexShader = ScreenTriangle;
        PixelShader = Grade;
    }
}
