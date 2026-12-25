// GTAVSWITCH360 (2026-12-24, gtav_picture 4 and 5; EXPERIMENTAL): the 3D picture enlarged with the frames before it.
// Every frame's 3D is drawn shifted by a part of a pixel (render/temporal.cpp); this pass adds its samples to the picture
// kept from the last frame, moved by the camera's own motion (from the depth and the two frames' matrices).
//   colour  5 samples (a cross), weighted by their true distance from this pixel
//   motion  of the nearest of 5 depths, so an edge moves with what is in front
//   history Catmull-Rom in 5 reads, held to the colours around the pixel now. Where that fails (what moves with the
//           camera: the player's car), the picture from the same place on the screen, when it fits better
// Tuned on nxup's test scenes at 2x in both directions, after RCAS: 24.4 / 34.6 dB, FSR 1 18.6 / 28.4.
// 2026-12-25: the spread was 2.4 to 1.25. nxup v4/rule7.py, abl7.py, at 576 and 648 lines: things that move by themselves
// +0.6 to 1.0 dB and 6-11 % less flicker, the camera alone within 0.04 dB and 1 %. At 360 lines, which the game does not
// use, it loses 0.5 to 0.7 dB where the motion is known. More weight for the new frame gained as much but flickers more
// under the moving camera, so it stayed out. Not seen on the console.
#define UTILITY_OWN_TEXTURE_TABLE
#define UTILITY_OWN_PUSH
struct TemporalPush
{
    // (u, v, depth, 1) of this frame -> (u * w, v * w, w) of the last, xyz of the rows; w: the shift x, y in source
    // pixels, the source's width, height
    float4 rows[4];
    float4 size;  // the output's 1 / width, 1 / height, width, height
    uint color, depth, history, flags;  // flags: 1 no history, 2 greater depths are nearer; from bit 8: the network's slot
};
#include "utility.hlsli"
#ifdef __spirv__
[[vk::push_constant]] ConstantBuffer<TemporalPush> g_T;
#else
ConstantBuffer<TemporalPush> g_T : register(b0, space2);
#endif
Texture2D<float4> g_Color[] : register(t0, space0);
SamplerState g_Samplers[] : register(s0, space1);  // 0 linear clamp, 1 point clamp

#ifdef STEERED
#define SPREAD_STILL 2.4
#define SPREAD_MOVING 1.25
#else
#define SPREAD_STILL 1.5426
#define SPREAD_MOVING 0.7713
#endif

float Luma(float3 c) { return dot(c, float3(0.299, 0.587, 0.114)); }

float4 main(float4 position : SV_Position, float2 uv : TEXCOORD0) : SV_Target0
{
    const float2 source = float2(g_T.rows[2].w, g_T.rows[3].w), texel = 1.0 / source;
    const float2 at = uv * source + float2(g_T.rows[0].w, g_T.rows[1].w);
    const float2 centre = floor(at) + 0.5;
    const float2 d = centre - at;
    const float2 p = centre * texel;

    Texture2D<float4> color = g_Color[g_T.color];
    SamplerState nearest = g_Samplers[1];
    const float3 c0 = color.SampleLevel(nearest, p, 0).rgb;
    const float3 c1 = color.SampleLevel(nearest, p - float2(texel.x, 0), 0).rgb;
    const float3 c2 = color.SampleLevel(nearest, p + float2(texel.x, 0), 0).rgb;
    const float3 c3 = color.SampleLevel(nearest, p - float2(0, texel.y), 0).rgb;
    const float3 c4 = color.SampleLevel(nearest, p + float2(0, texel.y), 0).rgb;
    // exp(-3.5 |d + offset|^2), exp(-3.5 |d|^2) taken out of all five
    const float2 e = exp2(-5.0494 * (1.0 + 2.0 * d)), f = exp2(-5.0494 * (1.0 - 2.0 * d));
    const float3 now = (c0 + c1 * f.x + c2 * e.x + c3 * f.y + c4 * e.y) / (1.0 + e.x + f.x + e.y + f.y);
    if (g_T.flags & 1)
        return float4(now, 1.0);

    Texture2D<float4> depths = g_Color[g_T.depth];
    const float4 around = float4(depths.SampleLevel(nearest, p - texel, 0).r,
                                 depths.SampleLevel(nearest, p + texel, 0).r,
                                 depths.SampleLevel(nearest, p + float2(texel.x, -texel.y), 0).r,
                                 depths.SampleLevel(nearest, p + float2(-texel.x, texel.y), 0).r);
    const float own = depths.SampleLevel(nearest, p, 0).r;
    const float depth = (g_T.flags & 2)
        ? max(own, max(max(around.x, around.y), max(around.z, around.w)))
        : min(own, min(min(around.x, around.y), min(around.z, around.w)));
    const float3 was = uv.x * g_T.rows[0].xyz + uv.y * g_T.rows[1].xyz + depth * g_T.rows[2].xyz + g_T.rows[3].xyz;
    const float2 before = was.xy / max(was.z, 1e-6);
    if (was.z <= 0.0 || any(before != saturate(before)))
        return float4(now, 1.0);

    // Catmull-Rom, the corners left out (Jimenez, "Filmic SMAA").
    Texture2D<float4> history = g_Color[g_T.history];
    SamplerState smooth = g_Samplers[0];
    const float2 h = before * g_T.size.zw, hc = floor(h - 0.5) + 0.5, t = h - hc;
    const float2 w0 = t * (-0.5 + t * (1.0 - 0.5 * t));
    const float2 w1 = 1.0 + t * t * (-2.5 + 1.5 * t);
    const float2 w2 = t * (0.5 + t * (2.0 - 1.5 * t));
    const float2 w3 = t * t * (-0.5 + 0.5 * t);
    const float2 w12 = w1 + w2;
    const float2 p0 = (hc - 1.0) * g_T.size.xy, p3 = (hc + 2.0) * g_T.size.xy, p12 = (hc + w2 / w12) * g_T.size.xy;
    const float a0 = w12.x * w0.y, a1 = w0.x * w12.y, a2 = w12.x * w12.y, a3 = w3.x * w12.y, a4 = w12.x * w3.y;
    const float3 kept = saturate((history.SampleLevel(smooth, float2(p12.x, p0.y), 0).rgb * a0 +
                                  history.SampleLevel(smooth, float2(p0.x, p12.y), 0).rgb * a1 +
                                  history.SampleLevel(smooth, p12, 0).rgb * a2 +
                                  history.SampleLevel(smooth, float2(p3.x, p12.y), 0).rgb * a3 +
                                  history.SampleLevel(smooth, float2(p12.x, p3.y), 0).rgb * a4) /
                                 (a0 + a1 + a2 + a3 + a4));

    // The colours it may have: the cross's range, narrowed to its spread, less narrow while little moves.
    const float moved = saturate(length((before - uv) * g_T.size.zw) * 0.125);
    const float3 mean = (c0 + c1 + c2 + c3 + c4) * 0.2;
    const float3 spread = sqrt(max((c0 * c0 + c1 * c1 + c2 * c2 + c3 * c3 + c4 * c4) * 0.2 - mean * mean, 0.0)) *
                          lerp(SPREAD_STILL, SPREAD_MOVING, moved);
    const float3 least = min(c0, min(min(c1, c2), min(c3, c4))), most = max(c0, max(max(c1, c2), max(c3, c4)));
#ifdef STEERED
    // -1 to 1 each: how loose the colours are held, the new sample's weight, the pull to it, and the picture from the
    // same place against the moved one
    const float4 steer = g_Color[g_T.flags >> 8].SampleLevel(smooth, uv, 0) * 2.0 - 1.0;
    const float3 room = max(steer.x, 0.0) * (most - least), reach = spread * exp2(2.0 * steer.x);
    const float3 low = max(least - room, mean - reach), high = min(most + room, mean + reach);
#else
    const float3 low = max(least, mean - spread);
    const float3 high = min(most, mean + spread);
#endif
    float3 held = min(max(kept, low), high);
    float off = Luma(abs(kept - held));
#ifdef STEERED
    [branch] if (moved > 0.05 && off + 0.3 * steer.w > 0.035)
    {
        const float3 still = history.SampleLevel(nearest, uv, 0).rgb;
        const float3 still_held = min(max(still, low), high);
        const float still_off = Luma(abs(still - still_held));
        const float take = saturate((off - still_off - 0.06 + 0.3 * steer.w) * 20.0 + 0.5);
        held = lerp(held, still_held, take);
        off = lerp(off, still_off, take);
    }
    float amount = min((0.03 + 0.35 * exp2(-5.7708 * dot(d, d))) * exp2(3.0 * steer.y), 1.0);
    amount += (1.0 - amount) * min(max(off - 0.05, 0.0) * 6.0 * exp2(2.0 * steer.z), 0.7 + 0.3 * max(steer.z, 0.0));
#else
    [branch] if (off > 0.1 && moved > 0.05)
    {
        const float3 still = history.SampleLevel(nearest, uv, 0).rgb;
        const float3 still_held = min(max(still, low), high);
        const float still_off = Luma(abs(still - still_held));
        if (still_off + 0.06 < off)
        {
            held = still_held;
            off = still_off;
        }
    }
    float amount = 0.03 + 0.35 * exp2(-5.7708 * dot(d, d));
    amount += (1.0 - amount) * min(max(off - 0.05, 0.0) * 6.0, 0.7);
#endif
    return float4(lerp(held, now, amount), 1.0);
}
