// GTAVSWITCH360 (2026-12-24, gtav_frame_motion; EXPERIMENTAL): where each part of the picture was in the last frame, by the
// camera's motion alone: (last - this) in parts of the picture. The nearest of 5 depths, so an edge moves with what is in
// front. For ui_frame_ps.hlsl; render/temporal.cpp draws it when the 3D is done.
#define UTILITY_OWN_TEXTURE_TABLE
#define UTILITY_OWN_PUSH
struct TemporalPush  // ui_temporal_ps.hlsl's
{
    float4 rows[4];
    float4 size;
    uint color, depth, history, flags;
};
#include "utility.hlsli"
#ifdef __spirv__
[[vk::push_constant]] ConstantBuffer<TemporalPush> g_T;
#else
ConstantBuffer<TemporalPush> g_T : register(b0, space2);
#endif
Texture2D<float4> g_Color[] : register(t0, space0);
SamplerState g_Samplers[] : register(s0, space1);

float2 main(float4 position : SV_Position, float2 uv : TEXCOORD0) : SV_Target0
{
    const float2 texel = 1.0 / float2(g_T.rows[2].w, g_T.rows[3].w);
    const float2 p = uv + float2(g_T.rows[0].w, g_T.rows[1].w) * texel;
    Texture2D<float4> depths = g_Color[g_T.depth];
    SamplerState nearest = g_Samplers[1];
    const float4 around = float4(depths.SampleLevel(nearest, p - 1.5 * texel, 0).r,
                                 depths.SampleLevel(nearest, p + 1.5 * texel, 0).r,
                                 depths.SampleLevel(nearest, p + float2(1.5, -1.5) * texel, 0).r,
                                 depths.SampleLevel(nearest, p + float2(-1.5, 1.5) * texel, 0).r);
    const float own = depths.SampleLevel(nearest, p, 0).r;
    const float depth = (g_T.flags & 2)
        ? max(own, max(max(around.x, around.y), max(around.z, around.w)))
        : min(own, min(min(around.x, around.y), min(around.z, around.w)));
    const float3 was = uv.x * g_T.rows[0].xyz + uv.y * g_T.rows[1].xyz + depth * g_T.rows[2].xyz + g_T.rows[3].xyz;
    return was.z <= 0.0 ? float2(0.0, 0.0) : clamp(was.xy / max(was.z, 1e-6) - uv, -1.0, 1.0);
}
