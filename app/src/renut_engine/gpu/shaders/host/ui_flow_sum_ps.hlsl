// GTAVSWITCH360 (2026-12-24, gtav_frame_motion; EXPERIMENTAL): the camera's motion and what moved besides it
// (ui_flow_ps.hlsl, the median of 3x3 so that a single wrong find goes), for ui_frame_ps.hlsl.
#define UTILITY_OWN_TEXTURE_TABLE
#define UTILITY_OWN_PUSH
struct FramePush { float4 size; float4 unused[4]; uint current, last, motion, flags; };  // current: ui_flow_ps.hlsl's
#include "utility.hlsli"
#ifdef __spirv__
[[vk::push_constant]] ConstantBuffer<FramePush> g_F;
#else
ConstantBuffer<FramePush> g_F : register(b0, space2);
#endif
Texture2D<float4> g_Color[] : register(t0, space0);
SamplerState g_Samplers[] : register(s0, space1);

void Order(inout float2 a, inout float2 b) { const float2 t = min(a, b); b = max(a, b); a = t; }

float2 main(float4 position : SV_Position, float2 uv : TEXCOORD0) : SV_Target0
{
    Texture2D<float4> flow = g_Color[g_F.current];
    SamplerState nearest = g_Samplers[1];
    const float2 d = float2(1.0 / 160.0, 1.0 / 90.0);
    float2 v[9];
    v[0] = flow.SampleLevel(nearest, uv + d * float2(-1, -1), 0).rg;
    v[1] = flow.SampleLevel(nearest, uv + d * float2(0, -1), 0).rg;
    v[2] = flow.SampleLevel(nearest, uv + d * float2(1, -1), 0).rg;
    v[3] = flow.SampleLevel(nearest, uv + d * float2(-1, 0), 0).rg;
    v[4] = flow.SampleLevel(nearest, uv, 0).rg;
    v[5] = flow.SampleLevel(nearest, uv + d * float2(1, 0), 0).rg;
    v[6] = flow.SampleLevel(nearest, uv + d * float2(-1, 1), 0).rg;
    v[7] = flow.SampleLevel(nearest, uv + d * float2(0, 1), 0).rg;
    v[8] = flow.SampleLevel(nearest, uv + d * float2(1, 1), 0).rg;
    Order(v[1], v[2]); Order(v[4], v[5]); Order(v[7], v[8]);
    Order(v[0], v[1]); Order(v[3], v[4]); Order(v[6], v[7]);
    Order(v[1], v[2]); Order(v[4], v[5]); Order(v[7], v[8]);
    Order(v[0], v[3]); Order(v[5], v[8]); Order(v[4], v[7]);
    Order(v[3], v[6]); Order(v[1], v[4]); Order(v[2], v[5]);
    Order(v[4], v[7]); Order(v[4], v[2]); Order(v[6], v[4]);
    Order(v[4], v[2]);
    return g_Color[g_F.motion].SampleLevel(nearest, uv, 0).rg + v[4];
}
