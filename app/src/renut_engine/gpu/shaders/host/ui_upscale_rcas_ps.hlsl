#include "utility.hlsli"
#include "../../../../../thirdparty/fsr1/ffx_fsr1.hlsli"

float4 main(float4 position : SV_Position, float2 uv : TEXCOORD0) : SV_Target0
{
    // position.xy is the pixel's centre.
    return FsrRcas(g_Textures[g_Push.textureIndex], g_Samplers[1], position.xy * g_Push.scale, g_Push.param0);
}
