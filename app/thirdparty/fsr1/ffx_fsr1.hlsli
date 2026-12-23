// Copyright (c) 2021 Advanced Micro Devices, Inc. All rights reserved.
//
// Permission is hereby granted, free of charge, to any person obtaining a copy
// of this software and associated documentation files (the "Software"), to deal
// in the Software without restriction, including without limitation the rights
// to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
// copies of the Software, and to permit persons to whom the Software is
// furnished to do so, subject to the following conditions:
//
// The above copyright notice and this permission notice shall be included in
// all copies or substantial portions of the Software.
//
// THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
// IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
// FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT.  IN NO EVENT SHALL THE
// AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
// LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
// OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN
// THE SOFTWARE.
#pragma once

#define FSR_RCAS_LIMIT (0.25 - (1.0 / 16.0))

float FsrRcpLo(float a)
{
    return asfloat(0x7ef07ebbu - asuint(a));
}

float FsrRsqLo(float a)
{
    return asfloat(0x5f347d74u - (asuint(a) >> 1u));
}

float FsrRcpMed(float a)
{
    const float b = asfloat(0x7ef19fffu - asuint(a));
    return b * (-b * a + 2.0);
}

float FsrLuma2(float3 c)
{
    return c.b * 0.5 + (c.r * 0.5 + c.g);
}

void FsrEasuSet(inout float2 dir, inout float len, float w, float lA, float lB, float lC, float lD, float lE)
{
    const float dc = lD - lC;
    const float cb = lC - lB;
    float lenX = FsrRcpLo(max(abs(dc), abs(cb)));
    const float dirX = lD - lB;
    dir.x += dirX * w;
    lenX = saturate(abs(dirX) * lenX);
    lenX *= lenX;
    len += lenX * w;
    const float ec = lE - lC;
    const float ca = lC - lA;
    float lenY = FsrRcpLo(max(abs(ec), abs(ca)));
    const float dirY = lE - lA;
    dir.y += dirY * w;
    lenY = saturate(abs(dirY) * lenY);
    lenY *= lenY;
    len += lenY * w;
}

void FsrEasuTap(inout float3 aC, inout float aW, float2 v, float lob, float clp, float3 c)
{
    const float d2 = min(v.x * v.x + v.y * v.y, clp);
    float wB = 2.0 / 5.0 * d2 - 1.0;
    float wA = lob * d2 - 1.0;
    wB *= wB;
    wA *= wA;
    wB = 25.0 / 16.0 * wB - (25.0 / 16.0 - 1.0);
    const float w = wB * wA;
    aC += c * w;
    aW += w;
}

// GTAVSWITCH360 (2026-12-24): the texels read through a point sampler that clamps, with constant offsets, instead of loads
// whose coordinates the shader clamps: the same texels, fewer instructions. rcpSize: 1 / the source's size.
#define FSR_TEXEL(x, y) source.SampleLevel(pointClamp, centre, 0, int2(x, y)).rgb

// flatColor: the source filtered bilinearly at this pixel. Where the four nearest texels are within one 8-bit level of each
// other it is the answer: EASU's own is clamped to those four, so the two are at most that level apart.
float3 FsrEasu(Texture2D<float4> source, SamplerState pointClamp, float2 pp, float2 rcpSize, float3 flatColor)
{
    const float2 fp = floor(pp);
    pp -= fp;
    const float2 centre = (fp + 0.5) * rcpSize;
    const float3 fC = FSR_TEXEL(0, 0);
    const float3 g = FSR_TEXEL(1, 0);
    const float3 j = FSR_TEXEL(0, 1);
    const float3 k = FSR_TEXEL(1, 1);
    const float3 min4 = min(min(fC, g), min(j, k));
    const float3 max4 = max(max(fC, g), max(j, k));
    const float3 range = max4 - min4;
    [branch] if (max(range.r, max(range.g, range.b)) < 1.5 / 255.0)
        return flatColor;
    const float3 b = FSR_TEXEL(0, -1);
    const float3 c = FSR_TEXEL(1, -1);
    const float3 e = FSR_TEXEL(-1, 0);
    const float3 h = FSR_TEXEL(2, 0);
    const float3 i = FSR_TEXEL(-1, 1);
    const float3 l = FSR_TEXEL(2, 1);
    const float3 n = FSR_TEXEL(0, 2);
    const float3 o = FSR_TEXEL(1, 2);
    const float bL = FsrLuma2(b);
    const float cL = FsrLuma2(c);
    const float eL = FsrLuma2(e);
    const float fL = FsrLuma2(fC);
    const float gL = FsrLuma2(g);
    const float hL = FsrLuma2(h);
    const float iL = FsrLuma2(i);
    const float jL = FsrLuma2(j);
    const float kL = FsrLuma2(k);
    const float lL = FsrLuma2(l);
    const float nL = FsrLuma2(n);
    const float oL = FsrLuma2(o);
    float2 dir = float2(0.0, 0.0);
    float len = 0.0;
    FsrEasuSet(dir, len, (1.0 - pp.x) * (1.0 - pp.y), bL, eL, fL, gL, jL);
    FsrEasuSet(dir, len, pp.x * (1.0 - pp.y), cL, fL, gL, hL, kL);
    FsrEasuSet(dir, len, (1.0 - pp.x) * pp.y, fL, iL, jL, kL, nL);
    FsrEasuSet(dir, len, pp.x * pp.y, gL, jL, kL, lL, oL);
    const float2 dir2 = dir * dir;
    float dirR = dir2.x + dir2.y;
    const bool zro = dirR < 1.0 / 32768.0;
    dirR = FsrRsqLo(dirR);
    dirR = zro ? 1.0 : dirR;
    dir.x = zro ? 1.0 : dir.x;
    dir *= dirR;
    len = len * 0.5;
    len *= len;
    const float stretch = (dir.x * dir.x + dir.y * dir.y) * FsrRcpLo(max(abs(dir.x), abs(dir.y)));
    const float2 len2 = float2(1.0 + (stretch - 1.0) * len, 1.0 - 0.5 * len);
    const float lob = 0.5 + ((1.0 / 4.0 - 0.04) - 0.5) * len;
    const float clp = FsrRcpLo(lob);
    // GTAVSWITCH360 (2026-12-24): a tap's offset, rotated by dir and scaled by len2, is a column's part and a row's part:
    // each made once here instead of the whole product at every tap (the same sum in another order).
    const float2 stepX = float2(dir.x, -dir.y) * len2;
    const float2 stepY = float2(dir.y, dir.x) * len2;
    const float2 vx0 = stepX * -pp.x;
    const float2 vxm1 = vx0 - stepX;
    const float2 vx1 = vx0 + stepX;
    const float2 vx2 = vx1 + stepX;
    const float2 vy0 = stepY * -pp.y;
    const float2 vym1 = vy0 - stepY;
    const float2 vy1 = vy0 + stepY;
    const float2 vy2 = vy1 + stepY;
    float3 aC = float3(0.0, 0.0, 0.0);
    float aW = 0.0;
    FsrEasuTap(aC, aW, vx0 + vym1, lob, clp, b);
    FsrEasuTap(aC, aW, vx1 + vym1, lob, clp, c);
    FsrEasuTap(aC, aW, vxm1 + vy1, lob, clp, i);
    FsrEasuTap(aC, aW, vx0 + vy1, lob, clp, j);
    FsrEasuTap(aC, aW, vx0 + vy0, lob, clp, fC);
    FsrEasuTap(aC, aW, vxm1 + vy0, lob, clp, e);
    FsrEasuTap(aC, aW, vx1 + vy1, lob, clp, k);
    FsrEasuTap(aC, aW, vx2 + vy1, lob, clp, l);
    FsrEasuTap(aC, aW, vx2 + vy0, lob, clp, h);
    FsrEasuTap(aC, aW, vx1 + vy0, lob, clp, g);
    FsrEasuTap(aC, aW, vx1 + vy2, lob, clp, o);
    FsrEasuTap(aC, aW, vx0 + vy2, lob, clp, n);
    return min(max4, max(min4, aC * (1.0 / aW)));
}

float4 FsrRcas(Texture2D<float4> source, SamplerState pointClamp, float2 centre, float sharpness)
{
    const float3 b = FSR_TEXEL(0, -1);
    const float3 d = FSR_TEXEL(-1, 0);
    const float4 ee = source.SampleLevel(pointClamp, centre, 0);
    const float3 e = ee.rgb;
    const float3 f = FSR_TEXEL(1, 0);
    const float3 h = FSR_TEXEL(0, 1);
    const float3 mn4 = min(min(b, d), min(f, h));
    const float3 mx4 = max(max(b, d), max(f, h));
    const float3 hitMin = select(mx4 > 0.0, min(mn4, e) / (4.0 * mx4), float3(1.0, 1.0, 1.0));
    const float3 hitMax = select(mn4 < 1.0, (1.0 - max(mx4, e)) / (4.0 * mn4 - 4.0), float3(-1.0, -1.0, -1.0));
    const float3 lobeRGB = max(-hitMin, hitMax);
    const float lobe = max(-FSR_RCAS_LIMIT, min(max(lobeRGB.r, max(lobeRGB.g, lobeRGB.b)), 0.0)) * sharpness;
    const float rcpL = FsrRcpMed(4.0 * lobe + 1.0);
    return float4((lobe * b + lobe * d + lobe * h + lobe * f + e) * rcpL, ee.a);
}
