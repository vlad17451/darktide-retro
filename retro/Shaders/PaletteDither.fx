#define RETRO_EXPOSURE 2.0
#define RETRO_CONTRAST 1.125
#include "Retro.fxh"

texture2D Palette < source = "standard_color.png"; >
{
    Width = 256;
    Height = 16;
    Format = RGBA8;
};

sampler2D PalettePoint
{
    Texture = Palette;
    MinFilter = POINT;
    MagFilter = POINT;
    MipFilter = POINT;
};

float4 Dither(float4 position : SV_Position) : SV_Target
{
    uint2 cell;
    float4 source = RetroSample(position, cell);
    uint rank = Rank2(cell) * 16u + Rank2(cell >> 1u) * 4u + Rank2(cell >> 2u);
    float threshold = float(rank * 4u) / 255.0;
    float brightness = 1.0625 - threshold * 0.125;
    float3 color = saturate(source.rgb * brightness);
    int3 lattice = int3(floor(color * 15.0 + float3(0.5, 0.5, 0.0)));
    int2 coordinate = int2(lattice.z * 16 + lattice.x, lattice.y);
    return float4(tex2Dfetch(PalettePoint, coordinate).rgb, source.a);
}

technique PaletteDither
{
    pass
    {
        VertexShader = ScreenTriangle;
        PixelShader = Dither;
    }
}
