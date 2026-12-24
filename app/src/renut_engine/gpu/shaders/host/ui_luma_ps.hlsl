// GTAVSWITCH360 (2026-12-24, gtav_frame_motion; EXPERIMENTAL): the finished picture's brightness at 320x180, for
// ui_flow_ps.hlsl.
#define UTILITY_OWN_TEXTURE_TABLE
#define UTILITY_OWN_PUSH
struct FramePush { float4 size; float4 unused[4]; uint current, last, motion, flags; };  // size: the picture's 1 / width, 1 / height
#include "utility.hlsli"
#ifdef __spirv__
[[vk::push_constant]] ConstantBuffer<FramePush> g_F;
#else
ConstantBuffer<FramePush> g_F : register(b0, space2);
#endif
Texture2D<float4> g_Color[] : register(t0, space0);
SamplerState g_Samplers[] : register(s0, space1);

float main(float4 position : SV_Position, float2 uv : TEXCOORD0) : SV_Target0
{
    Texture2D<float4> t = g_Color[g_F.current];
    SamplerState smooth = g_Samplers[0];
    const float2 d = g_F.size.xy;
    const float3 c = t.SampleLevel(smooth, uv + d * float2(-1, -1), 0).rgb + t.SampleLevel(smooth, uv + d * float2(1, -1), 0).rgb +
                     t.SampleLevel(smooth, uv + d * float2(-1, 1), 0).rgb + t.SampleLevel(smooth, uv + d * float2(1, 1), 0).rgb;
    return dot(c, float3(0.299, 0.587, 0.114) * 0.25);
}
