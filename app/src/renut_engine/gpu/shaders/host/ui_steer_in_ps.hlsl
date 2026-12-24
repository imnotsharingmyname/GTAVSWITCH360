// GTAVSWITCH360 (2026-12-24, gtav_temporal_net; EXPERIMENTAL): what the network behind ui_temporal_ps.hlsl looks at, at
// half the output's size: how far the last picture lies outside the colours here now (moved with the camera, and from
// the same place), how much they differ, and how far things moved. nxup's v4/steer.py, step().
#define UTILITY_OWN_TEXTURE_TABLE
#define UTILITY_OWN_PUSH
struct TemporalPush { float4 rows[4]; float4 size; uint color, depth, history, flags; };  // ui_temporal_ps.hlsl's
#include "utility.hlsli"
#ifdef __spirv__
[[vk::push_constant]] ConstantBuffer<TemporalPush> g_T;
#else
ConstantBuffer<TemporalPush> g_T : register(b0, space2);
#endif
Texture2D<float4> g_Color[] : register(t0, space0);
SamplerState g_Samplers[] : register(s0, space1);

float Luma(float3 c) { return dot(c, float3(0.299, 0.587, 0.114)); }

float4 main(float4 position : SV_Position, float2 uv : TEXCOORD0) : SV_Target0
{
    const float2 source = float2(g_T.rows[2].w, g_T.rows[3].w), texel = 1.0 / source;
    const float2 p = (floor(uv * source + float2(g_T.rows[0].w, g_T.rows[1].w)) + 0.5) * texel;
    Texture2D<float4> color = g_Color[g_T.color], history = g_Color[g_T.history];
    SamplerState smooth = g_Samplers[0], nearest = g_Samplers[1];
    const float own = Luma(color.SampleLevel(nearest, p, 0).rgb);
    const float4 around = float4(Luma(color.SampleLevel(nearest, p - float2(texel.x, 0), 0).rgb),
                                 Luma(color.SampleLevel(nearest, p + float2(texel.x, 0), 0).rgb),
                                 Luma(color.SampleLevel(nearest, p - float2(0, texel.y), 0).rgb),
                                 Luma(color.SampleLevel(nearest, p + float2(0, texel.y), 0).rgb));
    const float low = min(own, min(min(around.x, around.y), min(around.z, around.w)));
    const float high = max(own, max(max(around.x, around.y), max(around.z, around.w)));
    const float depth = g_Color[g_T.depth].SampleLevel(nearest, p, 0).r;
    const float3 was = uv.x * g_T.rows[0].xyz + uv.y * g_T.rows[1].xyz + depth * g_T.rows[2].xyz + g_T.rows[3].xyz;
    const float2 before = was.xy / max(was.z, 1e-6);
    const float moved = Luma(history.SampleLevel(smooth, before, 0).rgb);
    const float still = Luma(history.SampleLevel(smooth, uv, 0).rgb);
    return saturate(float4((moved - clamp(moved, low, high)) * 2.0 + 0.5, (still - clamp(still, low, high)) * 2.0 + 0.5,
                           (high - low) * 1.5, length((before - uv) * g_T.size.zw) * 0.125));
}
