texture2D Scene : COLOR;
uniform float Exposure <
    ui_type = "slider";
    ui_label = "Shadow exposure (EV)";
    ui_min = -1.0;
    ui_max = 4.0;
    ui_step = 0.05;
> = RETRO_EXPOSURE;
uniform float Contrast <
    ui_type = "slider";
    ui_label = "Contrast";
    ui_min = 0.75;
    ui_max = 1.5;
    ui_step = 0.005;
> = RETRO_CONTRAST;
uniform float ShadowGamma <
    ui_type = "slider";
    ui_label = "Shadow gamma";
    ui_min = 0.6;
    ui_max = 1.0;
    ui_step = 0.01;
> = 1.0;

sampler2D ScenePoint
{
    Texture = Scene;
    MinFilter = POINT;
    MagFilter = POINT;
    MipFilter = POINT;
    AddressU = CLAMP;
    AddressV = CLAMP;
};

void ScreenTriangle(uint vertex : SV_VertexID, out float4 position : SV_Position)
{
    position = float4(vertex == 1 ? 3.0 : -1.0, vertex == 2 ? -3.0 : 1.0, 0.0, 1.0);
}

uint Rank2(uint2 cell)
{
    return ((cell.x ^ cell.y) & 1u) * 2u + (cell.y & 1u);
}

float3 LiftShadows(float3 color)
{
    if (ShadowGamma != 1.0)
    {
        float peak = max(color.r, max(color.g, color.b));
        float gain = pow(max(peak, 1.0 / 255.0), ShadowGamma - 1.0);
        color *= lerp(gain, 1.0, smoothstep(0.1, 0.4, peak));
    }
    if (Exposure == 0.0 && Contrast == 1.0)
        return color;
    float gain = exp2(Exposure);
    float3 raised = color * gain / (1.0 + color * (gain - 1.0));
    return saturate((raised - 0.5) * Contrast + 0.5);
}

float4 RetroSample(float4 position, out uint2 cell)
{
#ifdef RETRO_PITCH
    const uint pitch = RETRO_PITCH;
#else
    const uint pitch = max(1u, (BUFFER_HEIGHT + 180u) / 360u);
#endif
    cell = uint2(position.xy) / pitch;
    uint2 sample_at = min(cell * pitch + pitch / 2u, uint2(BUFFER_WIDTH - 1, BUFFER_HEIGHT - 1));
    float4 pixel = tex2Dfetch(ScenePoint, int2(sample_at));
    return float4(LiftShadows(pixel.rgb), pixel.a);
}
