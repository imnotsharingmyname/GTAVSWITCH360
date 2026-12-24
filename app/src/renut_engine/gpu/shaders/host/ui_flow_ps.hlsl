// GTAVSWITCH360 (2026-12-24, gtav_frame_motion; EXPERIMENTAL): what moved besides the camera (cars, people, the HUD), in
// parts of the picture, one value for 8x8 pixels of 1280x720. The game tells no object's motion, so it is looked for around
// the camera's: 15 places 8 pixels apart, then 15 around the best 2 apart, 8 brightness samples each. Kept only where it
// halves the difference. nxup's scenes, the frame between: a car moving by itself 18.9 -> 27.9 dB, the rest unchanged.
#define UTILITY_OWN_TEXTURE_TABLE
#define UTILITY_OWN_PUSH
struct FramePush { float4 size; float4 unused[4]; uint current, last, motion, flags; };  // current, last: ui_luma_ps.hlsl's
#include "utility.hlsli"
#ifdef __spirv__
[[vk::push_constant]] ConstantBuffer<FramePush> g_F;
#else
ConstantBuffer<FramePush> g_F : register(b0, space2);
#endif
Texture2D<float4> g_Color[] : register(t0, space0);
SamplerState g_Samplers[] : register(s0, space1);

static const float2 kTexel = float2(1.0 / 320.0, 1.0 / 180.0);

void Read(Texture2D<float4> t, SamplerState s, float2 at, out float4 a, out float4 b)
{
    a = float4(t.SampleLevel(s, at + float2(-1.5, -0.5) * kTexel, 0).r, t.SampleLevel(s, at + float2(-1.5, 1.5) * kTexel, 0).r,
               t.SampleLevel(s, at + float2(-0.5, -1.5) * kTexel, 0).r, t.SampleLevel(s, at + float2(-0.5, 0.5) * kTexel, 0).r);
    b = float4(t.SampleLevel(s, at + float2(0.5, -0.5) * kTexel, 0).r, t.SampleLevel(s, at + float2(0.5, 1.5) * kTexel, 0).r,
               t.SampleLevel(s, at + float2(1.5, -1.5) * kTexel, 0).r, t.SampleLevel(s, at + float2(1.5, 0.5) * kTexel, 0).r);
}

float2 main(float4 position : SV_Position, float2 uv : TEXCOORD0) : SV_Target0
{
    Texture2D<float4> last = g_Color[g_F.last];
    SamplerState smooth = g_Samplers[0], nearest = g_Samplers[1];
    const float2 from = uv + g_Color[g_F.motion].SampleLevel(nearest, uv, 0).rg;
    float4 wa, wb, a, b;
    Read(g_Color[g_F.current], nearest, uv, wa, wb);
    Read(last, smooth, from, a, b);
    const float still = dot(abs(a - wa) + abs(b - wb), 0.125);
    [branch] if (still < 0.004)
        return float2(0.0, 0.0);
    float best = still - 0.004;
    float2 found = float2(0.0, 0.0);
    float2 pace = float2(8.0 / 1280.0, 8.0 / 720.0);
    [loop] for (int round = 0; round < 2; ++round)
    {
        const float2 around = found;
        [loop] for (int i = 0; i < 15; ++i)
        {
            const float2 r = around + float2(float(i % 5) - 2.0, float(i / 5) - 1.0) * pace;
            Read(last, smooth, from + r, a, b);
            const float cost = dot(abs(a - wa) + abs(b - wb), 0.125);
            if (cost < best)
            {
                best = cost;
                found = r;
            }
        }
        pace *= 0.25;
    }
    return best < still * 0.5 ? found : float2(0.0, 0.0);
}
