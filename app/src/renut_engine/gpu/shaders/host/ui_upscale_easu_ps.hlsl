#include "utility.hlsli"
#include "../../../../../thirdparty/fsr1/ffx_fsr1.hlsli"

float4 main(float4 position : SV_Position, float2 uv : TEXCOORD0) : SV_Target0
{
    Texture2D<float4> source = g_Textures[g_Push.textureIndex];
    const float4 filtered = source.SampleLevel(g_Samplers[g_Push.samplerIndex], uv, 0);
    // Sampler 1: kPointClampSamplerSlot (backend/video.h).
    return float4(FsrEasu(source, g_Samplers[1], uv * g_Push.translate - 0.5, g_Push.scale, filtered.rgb), filtered.a);
}
