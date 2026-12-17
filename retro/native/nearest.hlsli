float3 Pigment(uint atlas, uint available, uint filtering, float2 uv)
{
    uint width, height, levels;
    textures[atlas].GetDimensions(0, width, height, levels);
    float2 extent = float2(width, height);
    float2 dx = ddx(uv) * extent;
    float2 dy = ddy(uv) * extent;
    float footprint = max(dot(dx, dx), dot(dy, dy));
    float desired = 0.5 * log2(max(footprint, 1e-8)) + 0.75;
#ifdef RETRO_MIP_INPUT
    float finest = RETRO_MIP_INPUT;
#else
    float finest = textures[available].Sample(mipFilter, uv).r * 32.0;
#endif
    float selected = max(floor(desired + 0.5), max(2.0, ceil(finest)));
    uint mip = min(uint(selected), max(levels, 1u) - 1u);
    uint2 size = max(uint2(width, height) >> mip, 1u);
    uint2 cell = min(uint2((uv - floor(uv)) * size), size - 1u);
    return textures[atlas].Load(int3(cell, mip)).rgb;
}
