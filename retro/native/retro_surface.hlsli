cbuffer View : register(b0)
{
    float3 eye : packoffset(c1);
    float2 renderSize : packoffset(c92.z);
    float4 viewport : packoffset(c101);
};

Texture2D<float4> textures[] : register(t0, space2);
SamplerState filters[] : register(s0, space2);
SamplerState mipFilter : register(s0, space31);

struct Surface
{
    float4 albedo : SV_Target0;
    float4 normal : SV_Target1;
    float4 material : SV_Target2;
    float2 motion : SV_Target3;
    float camera : SV_Target4;
    float3 emission : SV_Target5;
    float3 velocity : SV_Target6;
};

float4 DiffuseLayer(uint atlas, uint available, uint filtering, float2 uv)
{
    float finest = textures[available].Sample(mipFilter, uv).r * 32.0;
    return textures[atlas].SampleBias(filters[filtering], uv, 0.75, int2(0, 0), max(2.0, finest));
}

#ifdef RETRO_PIXEL_TEXTURES
#include "nearest.hlsli"
#else
float3 Pigment(uint atlas, uint available, uint filtering, float2 uv)
{
    return DiffuseLayer(atlas, available, filtering, uv).rgb;
}
#endif

float2 Facet(float3 world)
{
    float3 face = cross(ddx(world), ddy(world));
    if (dot(eye - world, face) < 0.0)
        face = -face;
    float3 projected = face / max(dot(abs(face), 1.0.xxx), 1e-16);
    float2 signs = float2(projected.x < 0.0 ? -1.0 : 1.0, projected.y < 0.0 ? -1.0 : 1.0);
    float2 octant = projected.z < 0.0 ? (1.0 - abs(projected.yx)) * signs : projected.xy;
    return octant * 0.5 + 0.5;
}

Surface Matte(float3 pigment, float2 pixel, float3 world, float3 previous, uint cameraId)
{
    Surface surface = (Surface)0;
    surface.albedo = float4(saturate(pigment), 1.0);
    surface.normal = float4(Facet(world), 1.0, 0.0);
    surface.material = float4(0.04, 0.0, 0.0, 0.0);
    float2 previousUV = previous.xy / max(previous.z, 1e-6);
    surface.motion = pixel / renderSize - (viewport.zw + previousUV * viewport.xy);
    surface.camera = cameraId * (1.0 / 255.0);
    return surface;
}
