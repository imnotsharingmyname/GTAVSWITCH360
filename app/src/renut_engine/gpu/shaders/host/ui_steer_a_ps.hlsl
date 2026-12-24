// GTAVSWITCH360 (2026-12-24, gtav_temporal_net; EXPERIMENTAL): what may differ, 16 values of 4x4 pixels to 8
// Written by nxup's v4/gen_hlsl.py from the trained network; do not edit.
#define UTILITY_OWN_TEXTURE_TABLE
#define UTILITY_OWN_PUSH
struct TemporalPush { float4 rows[4]; float4 size; uint color, depth, history, flags; };  // size.xy: one texel; color, depth: the inputs
#include "utility.hlsli"
#ifdef __spirv__
[[vk::push_constant]] ConstantBuffer<TemporalPush> g_T;
#else
ConstantBuffer<TemporalPush> g_T : register(b0, space2);
#endif
Texture2D<float4> g_Color[] : register(t0, space0);
SamplerState g_Samplers[] : register(s0, space1);
struct Out { float4 a : SV_Target0; float4 b : SV_Target1; };
Out main(float4 position : SV_Position, float2 uv : TEXCOORD0)
{
    SamplerState n = g_Samplers[1];
    const float2 d = g_T.size.xy;
    float4 o0 = float4(0.241545, 0.277813, -0.073666, 0.128263);
    float4 o1 = float4(0.340706, 0.265395, 0.227402, 0.219461);
    float4 t;
    t = g_Color[g_T.color].SampleLevel(n, uv + d * float2(-0.5, -0.5), 0);
    o0 += mul(t, float4x4(0.125235, -0.040509, 0.146311, -0.112008, -0.233119, -0.162548, 0.199086, 0.093114, -0.058645, -0.165308, 0.248535, -0.098072, 0.052229, -0.176023, -0.108958, 0.057976));
    o1 += mul(t, float4x4(-0.258073, -0.328510, 0.047983, 0.183925, -0.233608, 0.046370, 0.184054, 0.133689, 0.056132, -0.096134, -0.218813, -0.165470, 0.059698, 0.168165, 0.592630, -0.260487));
    t = g_Color[g_T.color].SampleLevel(n, uv + d * float2(0.5, -0.5), 0);
    o0 += mul(t, float4x4(-0.116186, -0.078319, -0.269561, -0.078439, 0.138508, -0.216128, -0.120203, -0.108916, -0.102315, -0.075359, -0.184714, -0.265013, -0.131442, 0.223153, 0.146214, 0.375916));
    o1 += mul(t, float4x4(-0.161846, -0.285559, 0.010179, -0.215721, -0.209074, -0.211235, -0.088181, 0.104229, -0.036551, 0.050444, -0.268504, 0.039481, 0.093002, 0.180233, 0.473089, -0.536066));
    t = g_Color[g_T.color].SampleLevel(n, uv + d * float2(-0.5, 0.5), 0);
    o0 += mul(t, float4x4(-0.056943, 0.169784, -0.262939, -0.276211, -0.055677, -0.091815, 0.078560, 0.211954, -0.035690, 0.062185, 0.180335, 0.056990, -0.055587, 0.135990, -0.116992, 0.368192));
    o1 += mul(t, float4x4(-0.020590, -0.086265, -0.136809, -0.018905, 0.139923, -0.293735, 0.098350, -0.230898, 0.069342, 0.074700, 0.150223, 0.260551, -0.245075, -0.050942, 0.501845, -0.636847));
    t = g_Color[g_T.color].SampleLevel(n, uv + d * float2(0.5, 0.5), 0);
    o0 += mul(t, float4x4(0.122788, 0.017224, -0.118922, -0.156933, 0.121316, -0.159775, -0.153030, 0.162047, -0.106378, 0.047577, -0.029599, -0.032191, -0.059286, 0.307032, 0.088007, 0.435533));
    o1 += mul(t, float4x4(0.010131, -0.091613, -0.105458, 0.131737, -0.046568, 0.154301, 0.066627, -0.229822, 0.047054, -0.055358, -0.066462, -0.110761, 0.096451, -0.002631, 0.606182, -0.451582));
    Out r;
    r.a = saturate(o0);
    r.b = saturate(o1);
    return r;
}
