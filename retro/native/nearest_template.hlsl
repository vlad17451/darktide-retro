Texture2D<float4> textures[1] : register(t0);
static float minimumLevel;

#define RETRO_MIP_INPUT minimumLevel
#include "nearest.hlsli"

float3 nearest_template(float3 coords : TEXCOORD) : SV_Target
{
    minimumLevel = coords.z;
    return Pigment(0, 0, 0, coords.xy);
}
