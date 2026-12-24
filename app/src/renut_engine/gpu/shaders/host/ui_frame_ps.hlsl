// GTAVSWITCH360 (2026-12-24, gtav_frame_motion; EXPERIMENTAL): the picture at any moment between two finished frames, at the
// display's full size, from both of them and the motion between them (ui_flow_sum_ps.hlsl).
//   Both frames moved to that moment agree nearly everywhere. Where they do not:
//   - what stays put on the screen (the HUD, the player's car) fits better unmoved: then unmoved
//   - a side that brought the HUD along with the scene is left out
// On nxup's test scenes with a HUD over them: 26 and 30 dB to the true picture; the last frame shown again 11 and 21.
#define UTILITY_OWN_TEXTURE_TABLE
#define UTILITY_OWN_PUSH
struct FramePush
{
    float4 when;  // x: the moment, 0 the last frame, 1 the current one
    float4 unused[4];
    uint current, last, motion, flags;  // flags: 1 no motion known: the current frame as it is
};
#include "utility.hlsli"
#ifdef __spirv__
[[vk::push_constant]] ConstantBuffer<FramePush> g_F;
#else
ConstantBuffer<FramePush> g_F : register(b0, space2);
#endif
Texture2D<float4> g_Color[] : register(t0, space0);
SamplerState g_Samplers[] : register(s0, space1);

float Luma(float3 c) { return dot(c, float3(0.299, 0.587, 0.114)); }

float4 main(float4 position : SV_Position, float2 uv : TEXCOORD0) : SV_Target0
{
    Texture2D<float4> current = g_Color[g_F.current];
    Texture2D<float4> last = g_Color[g_F.last];
    Texture2D<float4> motions = g_Color[g_F.motion];
    SamplerState smooth = g_Samplers[0], nearest = g_Samplers[1];
    if (g_F.flags & 1)
        return float4(current.SampleLevel(nearest, uv, 0).rgb, 1.0);

    // The motion belongs to the current frame's places: looked up again from where it says this one came from.
    const float now = g_F.when.x;
    float2 m = motions.SampleLevel(nearest, uv, 0).rg;
    m = motions.SampleLevel(nearest, uv - m * (1.0 - now), 0).rg;
    const float2 at_a = uv - m * (1.0 - now), at_b = uv + m * now;
    const float3 a = current.SampleLevel(smooth, at_a, 0).rgb;
    const float3 b = last.SampleLevel(smooth, at_b, 0).rgb;
    const float3 both = lerp(b, a, now);
    const float moved_off = Luma(abs(a - b));
    [branch] if (moved_off < 0.02)
        return float4(both, 1.0);

    const float3 c = current.SampleLevel(nearest, uv, 0).rgb;
    const float3 d = last.SampleLevel(nearest, uv, 0).rgb;
    if (Luma(abs(c - d)) * 2.0 < moved_off)
        return float4(lerp(d, c, now), 1.0);

    const bool in_a = all(at_a == saturate(at_a)), in_b = all(at_b == saturate(at_b));
    const bool still_a = Luma(abs(a - last.SampleLevel(smooth, at_a, 0).rgb)) < 0.01;
    const bool still_b = Luma(abs(b - current.SampleLevel(smooth, at_b, 0).rgb)) < 0.01;
    float3 one = both;
    if (in_a != in_b)
        one = in_a ? a : b;
    else if (still_a != still_b)
        one = still_a ? b : a;
    return float4(lerp(both, one, saturate((moved_off - 0.1) * 5.0)), 1.0);
}
