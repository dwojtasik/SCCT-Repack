// ------------------------------------------------------------------------------------------------
// smaa.inc - SMAA 1x (Jimenez et al., Enhanced Subpixel Morphological Antialiasing,
// https://github.com/iryoku/smaa) for the frames drawn without multisampling for the depth of
// field (dof.inc: its depth needs single-sampled targets where the driver cannot resolve the
// game's multisampled one): the scene, before it is blurred, gets the anti-aliasing the game's MSAA
// would have given it. Preset Ultra, three passes at the screen's
// size: edges (luma, and depth: SMAA_MAIN_EDGE), blending weights (AreaTex / SearchTex lookup
// textures), neighbourhood blending (in linear light where the format allows sRGB reads and writes).
//
// SMAA.hlsl and its lookup textures (AreaTex.h, SearchTex.h) are the original's, unchanged but for
// its comments taken out (the shader) and the packing below (the textures). Their licence:
//
// Copyright (C) 2013 Jorge Jimenez (jorge@iryoku.com)
// Copyright (C) 2013 Jose I. Echevarria (joseignacioechevarria@gmail.com)
// Copyright (C) 2013 Belen Masia (bmasia@unizar.es)
// Copyright (C) 2013 Fernando Navarro (fernandn@microsoft.com)
// Copyright (C) 2013 Diego Gutierrez (diegog@unizar.es)
//
// Permission is hereby granted, free of charge, to any person obtaining a copy
// this software and associated documentation files (the "Software"), to deal in
// the Software without restriction, including without limitation the rights to
// use, copy, modify, merge, publish, distribute, sublicense, and/or sell copies
// of the Software, and to permit persons to whom the Software is furnished to
// do so, subject to the following conditions:
//
// The above copyright notice and this permission notice shall be included in
// all copies or substantial portions of the Software. As clarification, there
// is no requirement that the copyright notice and permission be included in
// binary distributions of the Software.
//
// THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
// IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
// FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
// AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
// LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
// OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
// SOFTWARE.
// ------------------------------------------------------------------------------------------------

#include <vector>

// SMAA.hlsl (comments taken out)
static const char SMAA_HLSL[] = R"SMAA(
#if defined(SMAA_PRESET_LOW)
#define SMAA_THRESHOLD 0.15
#define SMAA_MAX_SEARCH_STEPS 4
#define SMAA_DISABLE_DIAG_DETECTION
#define SMAA_DISABLE_CORNER_DETECTION
#elif defined(SMAA_PRESET_MEDIUM)
#define SMAA_THRESHOLD 0.1
#define SMAA_MAX_SEARCH_STEPS 8
#define SMAA_DISABLE_DIAG_DETECTION
#define SMAA_DISABLE_CORNER_DETECTION
#elif defined(SMAA_PRESET_HIGH)
#define SMAA_THRESHOLD 0.1
#define SMAA_MAX_SEARCH_STEPS 16
#define SMAA_MAX_SEARCH_STEPS_DIAG 8
#define SMAA_CORNER_ROUNDING 25
#elif defined(SMAA_PRESET_ULTRA)
#define SMAA_THRESHOLD 0.05
#define SMAA_MAX_SEARCH_STEPS 32
#define SMAA_MAX_SEARCH_STEPS_DIAG 16
#define SMAA_CORNER_ROUNDING 25
#endif
#ifndef SMAA_THRESHOLD
#define SMAA_THRESHOLD 0.1
#endif
#ifndef SMAA_DEPTH_THRESHOLD
#define SMAA_DEPTH_THRESHOLD (0.1 * SMAA_THRESHOLD)
#endif
#ifndef SMAA_MAX_SEARCH_STEPS
#define SMAA_MAX_SEARCH_STEPS 16
#endif
#ifndef SMAA_MAX_SEARCH_STEPS_DIAG
#define SMAA_MAX_SEARCH_STEPS_DIAG 8
#endif
#ifndef SMAA_CORNER_ROUNDING
#define SMAA_CORNER_ROUNDING 25
#endif
#ifndef SMAA_LOCAL_CONTRAST_ADAPTATION_FACTOR
#define SMAA_LOCAL_CONTRAST_ADAPTATION_FACTOR 2.0
#endif
#ifndef SMAA_PREDICATION
#define SMAA_PREDICATION 0
#endif
#ifndef SMAA_PREDICATION_THRESHOLD
#define SMAA_PREDICATION_THRESHOLD 0.01
#endif
#ifndef SMAA_PREDICATION_SCALE
#define SMAA_PREDICATION_SCALE 2.0
#endif
#ifndef SMAA_PREDICATION_STRENGTH
#define SMAA_PREDICATION_STRENGTH 0.4
#endif
#ifndef SMAA_REPROJECTION
#define SMAA_REPROJECTION 0
#endif
#ifndef SMAA_REPROJECTION_WEIGHT_SCALE
#define SMAA_REPROJECTION_WEIGHT_SCALE 30.0
#endif
#ifndef SMAA_INCLUDE_VS
#define SMAA_INCLUDE_VS 1
#endif
#ifndef SMAA_INCLUDE_PS
#define SMAA_INCLUDE_PS 1
#endif
#ifndef SMAA_AREATEX_SELECT
#if defined(SMAA_HLSL_3)
#define SMAA_AREATEX_SELECT(sample) sample.ra
#else
#define SMAA_AREATEX_SELECT(sample) sample.rg
#endif
#endif
#ifndef SMAA_SEARCHTEX_SELECT
#define SMAA_SEARCHTEX_SELECT(sample) sample.r
#endif
#ifndef SMAA_DECODE_VELOCITY
#define SMAA_DECODE_VELOCITY(sample) sample.rg
#endif
#define SMAA_AREATEX_MAX_DISTANCE 16
#define SMAA_AREATEX_MAX_DISTANCE_DIAG 20
#define SMAA_AREATEX_PIXEL_SIZE (1.0 / float2(160.0, 560.0))
#define SMAA_AREATEX_SUBTEX_SIZE (1.0 / 7.0)
#define SMAA_SEARCHTEX_SIZE float2(66.0, 33.0)
#define SMAA_SEARCHTEX_PACKED_SIZE float2(64.0, 16.0)
#define SMAA_CORNER_ROUNDING_NORM (float(SMAA_CORNER_ROUNDING) / 100.0)
#if defined(SMAA_HLSL_3)
#define SMAATexture2D(tex) sampler2D tex
#define SMAATexturePass2D(tex) tex
#define SMAASampleLevelZero(tex, coord) tex2Dlod(tex, float4(coord, 0.0, 0.0))
#define SMAASampleLevelZeroPoint(tex, coord) tex2Dlod(tex, float4(coord, 0.0, 0.0))
#define SMAASampleLevelZeroOffset(tex, coord, offset) tex2Dlod(tex, float4(coord + offset * SMAA_RT_METRICS.xy, 0.0, 0.0))
#define SMAASample(tex, coord) tex2D(tex, coord)
#define SMAASamplePoint(tex, coord) tex2D(tex, coord)
#define SMAASampleOffset(tex, coord, offset) tex2D(tex, coord + offset * SMAA_RT_METRICS.xy)
#define SMAA_FLATTEN [flatten]
#define SMAA_BRANCH [branch]
#endif
#if defined(SMAA_HLSL_4) || defined(SMAA_HLSL_4_1)
SamplerState LinearSampler { Filter = MIN_MAG_LINEAR_MIP_POINT; AddressU = Clamp; AddressV = Clamp; };
SamplerState PointSampler { Filter = MIN_MAG_MIP_POINT; AddressU = Clamp; AddressV = Clamp; };
#define SMAATexture2D(tex) Texture2D tex
#define SMAATexturePass2D(tex) tex
#define SMAASampleLevelZero(tex, coord) tex.SampleLevel(LinearSampler, coord, 0)
#define SMAASampleLevelZeroPoint(tex, coord) tex.SampleLevel(PointSampler, coord, 0)
#define SMAASampleLevelZeroOffset(tex, coord, offset) tex.SampleLevel(LinearSampler, coord, 0, offset)
#define SMAASample(tex, coord) tex.Sample(LinearSampler, coord)
#define SMAASamplePoint(tex, coord) tex.Sample(PointSampler, coord)
#define SMAASampleOffset(tex, coord, offset) tex.Sample(LinearSampler, coord, offset)
#define SMAA_FLATTEN [flatten]
#define SMAA_BRANCH [branch]
#define SMAATexture2DMS2(tex) Texture2DMS<float4, 2> tex
#define SMAALoad(tex, pos, sample) tex.Load(pos, sample)
#if defined(SMAA_HLSL_4_1)
#define SMAAGather(tex, coord) tex.Gather(LinearSampler, coord, 0)
#endif
#endif
#if defined(SMAA_GLSL_3) || defined(SMAA_GLSL_4)
#define SMAATexture2D(tex) sampler2D tex
#define SMAATexturePass2D(tex) tex
#define SMAASampleLevelZero(tex, coord) textureLod(tex, coord, 0.0)
#define SMAASampleLevelZeroPoint(tex, coord) textureLod(tex, coord, 0.0)
#define SMAASampleLevelZeroOffset(tex, coord, offset) textureLodOffset(tex, coord, 0.0, offset)
#define SMAASample(tex, coord) texture(tex, coord)
#define SMAASamplePoint(tex, coord) texture(tex, coord)
#define SMAASampleOffset(tex, coord, offset) texture(tex, coord, offset)
#define SMAA_FLATTEN
#define SMAA_BRANCH
#define lerp(a, b, t) mix(a, b, t)
#define saturate(a) clamp(a, 0.0, 1.0)
#if defined(SMAA_GLSL_4)
#define mad(a, b, c) fma(a, b, c)
#define SMAAGather(tex, coord) textureGather(tex, coord)
#else
#define mad(a, b, c) (a * b + c)
#endif
#define float2 vec2
#define float3 vec3
#define float4 vec4
#define int2 ivec2
#define int3 ivec3
#define int4 ivec4
#define bool2 bvec2
#define bool3 bvec3
#define bool4 bvec4
#endif
#if !defined(SMAA_HLSL_3) && !defined(SMAA_HLSL_4) && !defined(SMAA_HLSL_4_1) && !defined(SMAA_GLSL_3) && !defined(SMAA_GLSL_4) && !defined(SMAA_CUSTOM_SL)
#error you must define the shading language: SMAA_HLSL_*, SMAA_GLSL_* or SMAA_CUSTOM_SL
#endif
float3 SMAAGatherNeighbours(float2 texcoord,
                            float4 offset[3],
                            SMAATexture2D(tex)) {
    #ifdef SMAAGather
    return SMAAGather(tex, texcoord + SMAA_RT_METRICS.xy * float2(-0.5, -0.5)).grb;
    #else
    float P = SMAASamplePoint(tex, texcoord).r;
    float Pleft = SMAASamplePoint(tex, offset[0].xy).r;
    float Ptop  = SMAASamplePoint(tex, offset[0].zw).r;
    return float3(P, Pleft, Ptop);
    #endif
}
float2 SMAACalculatePredicatedThreshold(float2 texcoord,
                                        float4 offset[3],
                                        SMAATexture2D(predicationTex)) {
    float3 neighbours = SMAAGatherNeighbours(texcoord, offset, SMAATexturePass2D(predicationTex));
    float2 delta = abs(neighbours.xx - neighbours.yz);
    float2 edges = step(SMAA_PREDICATION_THRESHOLD, delta);
    return SMAA_PREDICATION_SCALE * SMAA_THRESHOLD * (1.0 - SMAA_PREDICATION_STRENGTH * edges);
}
void SMAAMovc(bool2 cond, inout float2 variable, float2 value) {
    SMAA_FLATTEN if (cond.x) variable.x = value.x;
    SMAA_FLATTEN if (cond.y) variable.y = value.y;
}
void SMAAMovc(bool4 cond, inout float4 variable, float4 value) {
    SMAAMovc(cond.xy, variable.xy, value.xy);
    SMAAMovc(cond.zw, variable.zw, value.zw);
}
#if SMAA_INCLUDE_VS
void SMAAEdgeDetectionVS(float2 texcoord,
                         out float4 offset[3]) {
    offset[0] = mad(SMAA_RT_METRICS.xyxy, float4(-1.0, 0.0, 0.0, -1.0), texcoord.xyxy);
    offset[1] = mad(SMAA_RT_METRICS.xyxy, float4( 1.0, 0.0, 0.0,  1.0), texcoord.xyxy);
    offset[2] = mad(SMAA_RT_METRICS.xyxy, float4(-2.0, 0.0, 0.0, -2.0), texcoord.xyxy);
}
void SMAABlendingWeightCalculationVS(float2 texcoord,
                                     out float2 pixcoord,
                                     out float4 offset[3]) {
    pixcoord = texcoord * SMAA_RT_METRICS.zw;
    offset[0] = mad(SMAA_RT_METRICS.xyxy, float4(-0.25, -0.125,  1.25, -0.125), texcoord.xyxy);
    offset[1] = mad(SMAA_RT_METRICS.xyxy, float4(-0.125, -0.25, -0.125,  1.25), texcoord.xyxy);
    offset[2] = mad(SMAA_RT_METRICS.xxyy,
                    float4(-2.0, 2.0, -2.0, 2.0) * float(SMAA_MAX_SEARCH_STEPS),
                    float4(offset[0].xz, offset[1].yw));
}
void SMAANeighborhoodBlendingVS(float2 texcoord,
                                out float4 offset) {
    offset = mad(SMAA_RT_METRICS.xyxy, float4( 1.0, 0.0, 0.0,  1.0), texcoord.xyxy);
}
#endif
#if SMAA_INCLUDE_PS
float2 SMAALumaEdgeDetectionPS(float2 texcoord,
                               float4 offset[3],
                               SMAATexture2D(colorTex)
                               #if SMAA_PREDICATION
                               , SMAATexture2D(predicationTex)
                               #endif
                               ) {
    #if SMAA_PREDICATION
    float2 threshold = SMAACalculatePredicatedThreshold(texcoord, offset, SMAATexturePass2D(predicationTex));
    #else
    float2 threshold = float2(SMAA_THRESHOLD, SMAA_THRESHOLD);
    #endif
    float3 weights = float3(0.2126, 0.7152, 0.0722);
    float L = dot(SMAASamplePoint(colorTex, texcoord).rgb, weights);
    float Lleft = dot(SMAASamplePoint(colorTex, offset[0].xy).rgb, weights);
    float Ltop  = dot(SMAASamplePoint(colorTex, offset[0].zw).rgb, weights);
    float4 delta;
    delta.xy = abs(L - float2(Lleft, Ltop));
    float2 edges = step(threshold, delta.xy);
    if (dot(edges, float2(1.0, 1.0)) == 0.0)
        discard;
    float Lright = dot(SMAASamplePoint(colorTex, offset[1].xy).rgb, weights);
    float Lbottom  = dot(SMAASamplePoint(colorTex, offset[1].zw).rgb, weights);
    delta.zw = abs(L - float2(Lright, Lbottom));
    float2 maxDelta = max(delta.xy, delta.zw);
    float Lleftleft = dot(SMAASamplePoint(colorTex, offset[2].xy).rgb, weights);
    float Ltoptop = dot(SMAASamplePoint(colorTex, offset[2].zw).rgb, weights);
    delta.zw = abs(float2(Lleft, Ltop) - float2(Lleftleft, Ltoptop));
    maxDelta = max(maxDelta.xy, delta.zw);
    float finalDelta = max(maxDelta.x, maxDelta.y);
    edges.xy *= step(finalDelta, SMAA_LOCAL_CONTRAST_ADAPTATION_FACTOR * delta.xy);
    return edges;
}
float2 SMAAColorEdgeDetectionPS(float2 texcoord,
                                float4 offset[3],
                                SMAATexture2D(colorTex)
                                #if SMAA_PREDICATION
                                , SMAATexture2D(predicationTex)
                                #endif
                                ) {
    #if SMAA_PREDICATION
    float2 threshold = SMAACalculatePredicatedThreshold(texcoord, offset, predicationTex);
    #else
    float2 threshold = float2(SMAA_THRESHOLD, SMAA_THRESHOLD);
    #endif
    float4 delta;
    float3 C = SMAASamplePoint(colorTex, texcoord).rgb;
    float3 Cleft = SMAASamplePoint(colorTex, offset[0].xy).rgb;
    float3 t = abs(C - Cleft);
    delta.x = max(max(t.r, t.g), t.b);
    float3 Ctop  = SMAASamplePoint(colorTex, offset[0].zw).rgb;
    t = abs(C - Ctop);
    delta.y = max(max(t.r, t.g), t.b);
    float2 edges = step(threshold, delta.xy);
    if (dot(edges, float2(1.0, 1.0)) == 0.0)
        discard;
    float3 Cright = SMAASamplePoint(colorTex, offset[1].xy).rgb;
    t = abs(C - Cright);
    delta.z = max(max(t.r, t.g), t.b);
    float3 Cbottom  = SMAASamplePoint(colorTex, offset[1].zw).rgb;
    t = abs(C - Cbottom);
    delta.w = max(max(t.r, t.g), t.b);
    float2 maxDelta = max(delta.xy, delta.zw);
    float3 Cleftleft  = SMAASamplePoint(colorTex, offset[2].xy).rgb;
    t = abs(C - Cleftleft);
    delta.z = max(max(t.r, t.g), t.b);
    float3 Ctoptop = SMAASamplePoint(colorTex, offset[2].zw).rgb;
    t = abs(C - Ctoptop);
    delta.w = max(max(t.r, t.g), t.b);
    maxDelta = max(maxDelta.xy, delta.zw);
    float finalDelta = max(maxDelta.x, maxDelta.y);
    edges.xy *= step(finalDelta, SMAA_LOCAL_CONTRAST_ADAPTATION_FACTOR * delta.xy);
    return edges;
}
float2 SMAADepthEdgeDetectionPS(float2 texcoord,
                                float4 offset[3],
                                SMAATexture2D(depthTex)) {
    float3 neighbours = SMAAGatherNeighbours(texcoord, offset, SMAATexturePass2D(depthTex));
    float2 delta = abs(neighbours.xx - float2(neighbours.y, neighbours.z));
    float2 edges = step(SMAA_DEPTH_THRESHOLD, delta);
    if (dot(edges, float2(1.0, 1.0)) == 0.0)
        discard;
    return edges;
}
#if !defined(SMAA_DISABLE_DIAG_DETECTION)
float2 SMAADecodeDiagBilinearAccess(float2 e) {
    e.r = e.r * abs(5.0 * e.r - 5.0 * 0.75);
    return round(e);
}
float4 SMAADecodeDiagBilinearAccess(float4 e) {
    e.rb = e.rb * abs(5.0 * e.rb - 5.0 * 0.75);
    return round(e);
}
float2 SMAASearchDiag1(SMAATexture2D(edgesTex), float2 texcoord, float2 dir, out float2 e) {
    float4 coord = float4(texcoord, -1.0, 1.0);
    float3 t = float3(SMAA_RT_METRICS.xy, 1.0);
    while (coord.z < float(SMAA_MAX_SEARCH_STEPS_DIAG - 1) &&
           coord.w > 0.9) {
        coord.xyz = mad(t, float3(dir, 1.0), coord.xyz);
        e = SMAASampleLevelZero(edgesTex, coord.xy).rg;
        coord.w = dot(e, float2(0.5, 0.5));
    }
    return coord.zw;
}
float2 SMAASearchDiag2(SMAATexture2D(edgesTex), float2 texcoord, float2 dir, out float2 e) {
    float4 coord = float4(texcoord, -1.0, 1.0);
    coord.x += 0.25 * SMAA_RT_METRICS.x;
    float3 t = float3(SMAA_RT_METRICS.xy, 1.0);
    while (coord.z < float(SMAA_MAX_SEARCH_STEPS_DIAG - 1) &&
           coord.w > 0.9) {
        coord.xyz = mad(t, float3(dir, 1.0), coord.xyz);
        e = SMAASampleLevelZero(edgesTex, coord.xy).rg;
        e = SMAADecodeDiagBilinearAccess(e);
        coord.w = dot(e, float2(0.5, 0.5));
    }
    return coord.zw;
}
float2 SMAAAreaDiag(SMAATexture2D(areaTex), float2 dist, float2 e, float offset) {
    float2 texcoord = mad(float2(SMAA_AREATEX_MAX_DISTANCE_DIAG, SMAA_AREATEX_MAX_DISTANCE_DIAG), e, dist);
    texcoord = mad(SMAA_AREATEX_PIXEL_SIZE, texcoord, 0.5 * SMAA_AREATEX_PIXEL_SIZE);
    texcoord.x += 0.5;
    texcoord.y += SMAA_AREATEX_SUBTEX_SIZE * offset;
    return SMAA_AREATEX_SELECT(SMAASampleLevelZero(areaTex, texcoord));
}
float2 SMAACalculateDiagWeights(SMAATexture2D(edgesTex), SMAATexture2D(areaTex), float2 texcoord, float2 e, float4 subsampleIndices) {
    float2 weights = float2(0.0, 0.0);
    float4 d;
    float2 end;
    if (e.r > 0.0) {
        d.xz = SMAASearchDiag1(SMAATexturePass2D(edgesTex), texcoord, float2(-1.0,  1.0), end);
        d.x += float(end.y > 0.9);
    } else
        d.xz = float2(0.0, 0.0);
    d.yw = SMAASearchDiag1(SMAATexturePass2D(edgesTex), texcoord, float2(1.0, -1.0), end);
    SMAA_BRANCH
    if (d.x + d.y > 2.0) {
        float4 coords = mad(float4(-d.x + 0.25, d.x, d.y, -d.y - 0.25), SMAA_RT_METRICS.xyxy, texcoord.xyxy);
        float4 c;
        c.xy = SMAASampleLevelZeroOffset(edgesTex, coords.xy, int2(-1,  0)).rg;
        c.zw = SMAASampleLevelZeroOffset(edgesTex, coords.zw, int2( 1,  0)).rg;
        c.yxwz = SMAADecodeDiagBilinearAccess(c.xyzw);
        float2 cc = mad(float2(2.0, 2.0), c.xz, c.yw);
        SMAAMovc(bool2(step(0.9, d.zw)), cc, float2(0.0, 0.0));
        weights += SMAAAreaDiag(SMAATexturePass2D(areaTex), d.xy, cc, subsampleIndices.z);
    }
    d.xz = SMAASearchDiag2(SMAATexturePass2D(edgesTex), texcoord, float2(-1.0, -1.0), end);
    if (SMAASampleLevelZeroOffset(edgesTex, texcoord, int2(1, 0)).r > 0.0) {
        d.yw = SMAASearchDiag2(SMAATexturePass2D(edgesTex), texcoord, float2(1.0, 1.0), end);
        d.y += float(end.y > 0.9);
    } else
        d.yw = float2(0.0, 0.0);
    SMAA_BRANCH
    if (d.x + d.y > 2.0) {
        float4 coords = mad(float4(-d.x, -d.x, d.y, d.y), SMAA_RT_METRICS.xyxy, texcoord.xyxy);
        float4 c;
        c.x  = SMAASampleLevelZeroOffset(edgesTex, coords.xy, int2(-1,  0)).g;
        c.y  = SMAASampleLevelZeroOffset(edgesTex, coords.xy, int2( 0, -1)).r;
        c.zw = SMAASampleLevelZeroOffset(edgesTex, coords.zw, int2( 1,  0)).gr;
        float2 cc = mad(float2(2.0, 2.0), c.xz, c.yw);
        SMAAMovc(bool2(step(0.9, d.zw)), cc, float2(0.0, 0.0));
        weights += SMAAAreaDiag(SMAATexturePass2D(areaTex), d.xy, cc, subsampleIndices.w).gr;
    }
    return weights;
}
#endif
float SMAASearchLength(SMAATexture2D(searchTex), float2 e, float offset) {
    float2 scale = SMAA_SEARCHTEX_SIZE * float2(0.5, -1.0);
    float2 bias = SMAA_SEARCHTEX_SIZE * float2(offset, 1.0);
    scale += float2(-1.0,  1.0);
    bias  += float2( 0.5, -0.5);
    scale *= 1.0 / SMAA_SEARCHTEX_PACKED_SIZE;
    bias *= 1.0 / SMAA_SEARCHTEX_PACKED_SIZE;
    return SMAA_SEARCHTEX_SELECT(SMAASampleLevelZero(searchTex, mad(scale, e, bias)));
}
float SMAASearchXLeft(SMAATexture2D(edgesTex), SMAATexture2D(searchTex), float2 texcoord, float end) {
    float2 e = float2(0.0, 1.0);
    while (texcoord.x > end &&
           e.g > 0.8281 &&
           e.r == 0.0) {
        e = SMAASampleLevelZero(edgesTex, texcoord).rg;
        texcoord = mad(-float2(2.0, 0.0), SMAA_RT_METRICS.xy, texcoord);
    }
    float offset = mad(-(255.0 / 127.0), SMAASearchLength(SMAATexturePass2D(searchTex), e, 0.0), 3.25);
    return mad(SMAA_RT_METRICS.x, offset, texcoord.x);
}
float SMAASearchXRight(SMAATexture2D(edgesTex), SMAATexture2D(searchTex), float2 texcoord, float end) {
    float2 e = float2(0.0, 1.0);
    while (texcoord.x < end &&
           e.g > 0.8281 &&
           e.r == 0.0) {
        e = SMAASampleLevelZero(edgesTex, texcoord).rg;
        texcoord = mad(float2(2.0, 0.0), SMAA_RT_METRICS.xy, texcoord);
    }
    float offset = mad(-(255.0 / 127.0), SMAASearchLength(SMAATexturePass2D(searchTex), e, 0.5), 3.25);
    return mad(-SMAA_RT_METRICS.x, offset, texcoord.x);
}
float SMAASearchYUp(SMAATexture2D(edgesTex), SMAATexture2D(searchTex), float2 texcoord, float end) {
    float2 e = float2(1.0, 0.0);
    while (texcoord.y > end &&
           e.r > 0.8281 &&
           e.g == 0.0) {
        e = SMAASampleLevelZero(edgesTex, texcoord).rg;
        texcoord = mad(-float2(0.0, 2.0), SMAA_RT_METRICS.xy, texcoord);
    }
    float offset = mad(-(255.0 / 127.0), SMAASearchLength(SMAATexturePass2D(searchTex), e.gr, 0.0), 3.25);
    return mad(SMAA_RT_METRICS.y, offset, texcoord.y);
}
float SMAASearchYDown(SMAATexture2D(edgesTex), SMAATexture2D(searchTex), float2 texcoord, float end) {
    float2 e = float2(1.0, 0.0);
    while (texcoord.y < end &&
           e.r > 0.8281 &&
           e.g == 0.0) {
        e = SMAASampleLevelZero(edgesTex, texcoord).rg;
        texcoord = mad(float2(0.0, 2.0), SMAA_RT_METRICS.xy, texcoord);
    }
    float offset = mad(-(255.0 / 127.0), SMAASearchLength(SMAATexturePass2D(searchTex), e.gr, 0.5), 3.25);
    return mad(-SMAA_RT_METRICS.y, offset, texcoord.y);
}
float2 SMAAArea(SMAATexture2D(areaTex), float2 dist, float e1, float e2, float offset) {
    float2 texcoord = mad(float2(SMAA_AREATEX_MAX_DISTANCE, SMAA_AREATEX_MAX_DISTANCE), round(4.0 * float2(e1, e2)), dist);
    texcoord = mad(SMAA_AREATEX_PIXEL_SIZE, texcoord, 0.5 * SMAA_AREATEX_PIXEL_SIZE);
    texcoord.y = mad(SMAA_AREATEX_SUBTEX_SIZE, offset, texcoord.y);
    return SMAA_AREATEX_SELECT(SMAASampleLevelZero(areaTex, texcoord));
}
void SMAADetectHorizontalCornerPattern(SMAATexture2D(edgesTex), inout float2 weights, float4 texcoord, float2 d) {
    #if !defined(SMAA_DISABLE_CORNER_DETECTION)
    float2 leftRight = step(d.xy, d.yx);
    float2 rounding = (1.0 - SMAA_CORNER_ROUNDING_NORM) * leftRight;
    rounding /= leftRight.x + leftRight.y;
    float2 factor = float2(1.0, 1.0);
    factor.x -= rounding.x * SMAASampleLevelZeroOffset(edgesTex, texcoord.xy, int2(0,  1)).r;
    factor.x -= rounding.y * SMAASampleLevelZeroOffset(edgesTex, texcoord.zw, int2(1,  1)).r;
    factor.y -= rounding.x * SMAASampleLevelZeroOffset(edgesTex, texcoord.xy, int2(0, -2)).r;
    factor.y -= rounding.y * SMAASampleLevelZeroOffset(edgesTex, texcoord.zw, int2(1, -2)).r;
    weights *= saturate(factor);
    #endif
}
void SMAADetectVerticalCornerPattern(SMAATexture2D(edgesTex), inout float2 weights, float4 texcoord, float2 d) {
    #if !defined(SMAA_DISABLE_CORNER_DETECTION)
    float2 leftRight = step(d.xy, d.yx);
    float2 rounding = (1.0 - SMAA_CORNER_ROUNDING_NORM) * leftRight;
    rounding /= leftRight.x + leftRight.y;
    float2 factor = float2(1.0, 1.0);
    factor.x -= rounding.x * SMAASampleLevelZeroOffset(edgesTex, texcoord.xy, int2( 1, 0)).g;
    factor.x -= rounding.y * SMAASampleLevelZeroOffset(edgesTex, texcoord.zw, int2( 1, 1)).g;
    factor.y -= rounding.x * SMAASampleLevelZeroOffset(edgesTex, texcoord.xy, int2(-2, 0)).g;
    factor.y -= rounding.y * SMAASampleLevelZeroOffset(edgesTex, texcoord.zw, int2(-2, 1)).g;
    weights *= saturate(factor);
    #endif
}
float4 SMAABlendingWeightCalculationPS(float2 texcoord,
                                       float2 pixcoord,
                                       float4 offset[3],
                                       SMAATexture2D(edgesTex),
                                       SMAATexture2D(areaTex),
                                       SMAATexture2D(searchTex),
                                       float4 subsampleIndices) {
    float4 weights = float4(0.0, 0.0, 0.0, 0.0);
    float2 e = SMAASample(edgesTex, texcoord).rg;
    SMAA_BRANCH
    if (e.g > 0.0) {
        #if !defined(SMAA_DISABLE_DIAG_DETECTION)
        weights.rg = SMAACalculateDiagWeights(SMAATexturePass2D(edgesTex), SMAATexturePass2D(areaTex), texcoord, e, subsampleIndices);
        SMAA_BRANCH
        if (weights.r == -weights.g) {
        #endif
        float2 d;
        float3 coords;
        coords.x = SMAASearchXLeft(SMAATexturePass2D(edgesTex), SMAATexturePass2D(searchTex), offset[0].xy, offset[2].x);
        coords.y = offset[1].y;
        d.x = coords.x;
        float e1 = SMAASampleLevelZero(edgesTex, coords.xy).r;
        coords.z = SMAASearchXRight(SMAATexturePass2D(edgesTex), SMAATexturePass2D(searchTex), offset[0].zw, offset[2].y);
        d.y = coords.z;
        d = abs(round(mad(SMAA_RT_METRICS.zz, d, -pixcoord.xx)));
        float2 sqrt_d = sqrt(d);
        float e2 = SMAASampleLevelZeroOffset(edgesTex, coords.zy, int2(1, 0)).r;
        weights.rg = SMAAArea(SMAATexturePass2D(areaTex), sqrt_d, e1, e2, subsampleIndices.y);
        coords.y = texcoord.y;
        SMAADetectHorizontalCornerPattern(SMAATexturePass2D(edgesTex), weights.rg, coords.xyzy, d);
        #if !defined(SMAA_DISABLE_DIAG_DETECTION)
        } else
            e.r = 0.0;
        #endif
    }
    SMAA_BRANCH
    if (e.r > 0.0) {
        float2 d;
        float3 coords;
        coords.y = SMAASearchYUp(SMAATexturePass2D(edgesTex), SMAATexturePass2D(searchTex), offset[1].xy, offset[2].z);
        coords.x = offset[0].x;
        d.x = coords.y;
        float e1 = SMAASampleLevelZero(edgesTex, coords.xy).g;
        coords.z = SMAASearchYDown(SMAATexturePass2D(edgesTex), SMAATexturePass2D(searchTex), offset[1].zw, offset[2].w);
        d.y = coords.z;
        d = abs(round(mad(SMAA_RT_METRICS.ww, d, -pixcoord.yy)));
        float2 sqrt_d = sqrt(d);
        float e2 = SMAASampleLevelZeroOffset(edgesTex, coords.xz, int2(0, 1)).g;
        weights.ba = SMAAArea(SMAATexturePass2D(areaTex), sqrt_d, e1, e2, subsampleIndices.x);
        coords.x = texcoord.x;
        SMAADetectVerticalCornerPattern(SMAATexturePass2D(edgesTex), weights.ba, coords.xyxz, d);
    }
    return weights;
}
float4 SMAANeighborhoodBlendingPS(float2 texcoord,
                                  float4 offset,
                                  SMAATexture2D(colorTex),
                                  SMAATexture2D(blendTex)
                                  #if SMAA_REPROJECTION
                                  , SMAATexture2D(velocityTex)
                                  #endif
                                  ) {
    float4 a;
    a.x = SMAASample(blendTex, offset.xy).a;
    a.y = SMAASample(blendTex, offset.zw).g;
    a.wz = SMAASample(blendTex, texcoord).xz;
    SMAA_BRANCH
    if (dot(a, float4(1.0, 1.0, 1.0, 1.0)) < 1e-5) {
        float4 color = SMAASampleLevelZero(colorTex, texcoord);
        #if SMAA_REPROJECTION
        float2 velocity = SMAA_DECODE_VELOCITY(SMAASampleLevelZero(velocityTex, texcoord));
        color.a = sqrt(5.0 * length(velocity));
        #endif
        return color;
    } else {
        bool h = max(a.x, a.z) > max(a.y, a.w);
        float4 blendingOffset = float4(0.0, a.y, 0.0, a.w);
        float2 blendingWeight = a.yw;
        SMAAMovc(bool4(h, h, h, h), blendingOffset, float4(a.x, 0.0, a.z, 0.0));
        SMAAMovc(bool2(h, h), blendingWeight, a.xz);
        blendingWeight /= dot(blendingWeight, float2(1.0, 1.0));
        float4 blendingCoord = mad(blendingOffset, float4(SMAA_RT_METRICS.xy, -SMAA_RT_METRICS.xy), texcoord.xyxy);
        float4 color = blendingWeight.x * SMAASampleLevelZero(colorTex, blendingCoord.xy);
        color += blendingWeight.y * SMAASampleLevelZero(colorTex, blendingCoord.zw);
        #if SMAA_REPROJECTION
        float2 velocity = blendingWeight.x * SMAA_DECODE_VELOCITY(SMAASampleLevelZero(velocityTex, blendingCoord.xy));
        velocity += blendingWeight.y * SMAA_DECODE_VELOCITY(SMAASampleLevelZero(velocityTex, blendingCoord.zw));
        color.a = sqrt(5.0 * length(velocity));
        #endif
        return color;
    }
}
float4 SMAAResolvePS(float2 texcoord,
                     SMAATexture2D(currentColorTex),
                     SMAATexture2D(previousColorTex)
                     #if SMAA_REPROJECTION
                     , SMAATexture2D(velocityTex)
                     #endif
                     ) {
    #if SMAA_REPROJECTION
    float2 velocity = -SMAA_DECODE_VELOCITY(SMAASamplePoint(velocityTex, texcoord).rg);
    float4 current = SMAASamplePoint(currentColorTex, texcoord);
    float4 previous = SMAASamplePoint(previousColorTex, texcoord + velocity);
    float delta = abs(current.a * current.a - previous.a * previous.a) / 5.0;
    float weight = 0.5 * saturate(1.0 - sqrt(delta) * SMAA_REPROJECTION_WEIGHT_SCALE);
    return lerp(current, previous, weight);
    #else
    float4 current = SMAASamplePoint(currentColorTex, texcoord);
    float4 previous = SMAASamplePoint(previousColorTex, texcoord);
    return lerp(current, previous, 0.5);
    #endif
}
#ifdef SMAALoad
void SMAASeparatePS(float4 position,
                    float2 texcoord,
                    out float4 target0,
                    out float4 target1,
                    SMAATexture2DMS2(colorTexMS)) {
    int2 pos = int2(position.xy);
    target0 = SMAALoad(colorTexMS, pos, 0);
    target1 = SMAALoad(colorTexMS, pos, 1);
}
#endif
#endif
)SMAA";

// Shader Model 3 (SMAA_HLSL_3), preset Ultra, the frame's size in c0 (SMAA_RT_METRICS); the vertex
// shader functions run in the pixel shaders (the full-screen pass has only the texture coordinates).
static const char* SMAA_PRE = "#define SMAA_HLSL_3\n#define SMAA_RT_METRICS c0\n#define SMAA_PRESET_ULTRA\n";
// Edges: SMAA's luma edges (SMAALumaEdgeDetectionPS, without its discard: every pixel written),
// and the scene's depth edges, so that silhouettes too dark for the luma threshold (much of this
// game) are found: a depth step to the left / top neighbour much larger than the steps on either
// side of it (a silhouette, not a slanted surface), with some contrast across it.
// s0 = the scene (gamma), s1 = depth (INTZ). c1.x = linearized depth's far plane, c1.y = smallest
// depth step (of the nearer depth), c1.z = smallest contrast of a depth edge.
static const char* SMAA_MAIN_EDGE =
    "float Luma(float2 uv) { return dot(tex2Dlod(s0, float4(uv, 0, 0)).rgb, float3(0.2126, 0.7152, 0.0722)); }\n"
    "float Depth(float2 uv) { float d = tex2Dlod(s1, float4(uv, 0, 0)).r; return d / (c1.x - d * (c1.x - 1.0)); }\n"
    "float4 main(float2 uv : TEXCOORD0) : COLOR0 {\n"
    "  float4 offset[3];\n"
    "  SMAAEdgeDetectionVS(uv, offset);\n"
    "  float l = Luma(uv), ll = Luma(offset[0].xy), lt = Luma(offset[0].zw);\n"
    "  float4 delta;\n"
    "  delta.xy = abs(l - float2(ll, lt));\n"
    "  float2 edges = step(SMAA_THRESHOLD, delta.xy);\n"
    "  delta.zw = abs(l - float2(Luma(offset[1].xy), Luma(offset[1].zw)));\n"
    "  float2 maxDelta = max(delta.xy, delta.zw);\n"
    "  delta.zw = abs(float2(ll, lt) - float2(Luma(offset[2].xy), Luma(offset[2].zw)));\n"
    "  maxDelta = max(maxDelta.xy, delta.zw);\n"
    "  float finalDelta = max(maxDelta.x, maxDelta.y);\n"
    "  edges *= step(finalDelta, SMAA_LOCAL_CONTRAST_ADAPTATION_FACTOR * delta.xy);\n"
    "  float d = Depth(uv);\n"
    "  float2 dn = float2(Depth(offset[0].xy), Depth(offset[0].zw));\n"
    "  float2 dFar = float2(Depth(offset[2].xy), Depth(offset[2].zw));\n"
    "  float2 dNext = float2(Depth(offset[1].xy), Depth(offset[1].zw));\n"
    "  float2 jump = abs(d - dn);\n"
    "  float2 around = min(abs(dn - dFar), abs(dNext - d));\n"
    "  float2 depthEdges = step(around * 2.0 + c1.y * min(d, dn), jump) * step(c1.z, delta.xy);\n"
    "  return float4(max(edges, depthEdges), 0.0, 0.0);\n"
    "}\n";
static const char* SMAA_MAIN_BLEND =  // s0 = edges, s1 = AreaTex, s2 = SearchTex
    "float4 main(float2 uv : TEXCOORD0) : COLOR0 {\n"
    "  float2 pix;\n"
    "  float4 offset[3];\n"
    "  SMAABlendingWeightCalculationVS(uv, pix, offset);\n"
    "  return SMAABlendingWeightCalculationPS(uv, pix, offset, s0, s1, s2, float4(0.0, 0.0, 0.0, 0.0));\n"
    "}\n";
static const char* SMAA_MAIN_NEIGHBOUR =  // s0 = the scene, s1 = blending weights
    "float4 main(float2 uv : TEXCOORD0) : COLOR0 {\n"
    "  float4 offset;\n"
    "  SMAANeighborhoodBlendingVS(uv, offset);\n"
    "  return SMAANeighborhoodBlendingPS(uv, offset, s0, s1);\n"
    "}\n";

// AreaTex (160x560, two channels: .ra of an A8R8G8B8 texture as SMAA_HLSL_3 reads it) and
// SearchTex (64x16, .r).
static const UINT SMAA_AREA_W = 160, SMAA_AREA_H = 560, SMAA_SEARCH_W = 64, SMAA_SEARCH_H = 16;
static const char SMAA_AREA_PACKED[] =
    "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";

static const char SMAA_SEARCH_PACKED[] =
    "gP4AAn8AgQAHAAMxAQADfwCBDgAABwABf4H/FwABHgAHAQAJQAA8AQA8wAC8AQA8qwAIfcAAEQAXAALAABRAADzAAPwBALw=";

// The SMAA lookup textures, packed (SmaaUnpack): bytes as differences from the one before,
// compressed (LZ77: a flag byte for every 8 items, each a literal byte or a copy: 16-bit distance,
// length - 4), base64 encoded. AreaTex: its two channels one after the other.
static bool SmaaUnpack(const char* b64, BYTE* out, UINT n, bool planes) {
    std::vector<BYTE> p;
    p.reserve(strlen(b64) * 3 / 4);
    DWORD acc = 0;
    int bits = 0;
    for (const char* c = b64; *c; c++) {
        int v;
        if (*c >= 'A' && *c <= 'Z') v = *c - 'A';
        else if (*c >= 'a' && *c <= 'z') v = *c - 'a' + 26;
        else if (*c >= '0' && *c <= '9') v = *c - '0' + 52;
        else if (*c == '+') v = 62;
        else if (*c == '/') v = 63;
        else continue;                                  // ('=' padding)
        acc = (acc << 6) | v;
        bits += 6;
        if (bits >= 8) { bits -= 8; p.push_back((BYTE)(acc >> bits)); }
    }
    std::vector<BYTE> d(n);
    UINT o = 0;
    size_t i = 0;
    while (o < n && i < p.size()) {
        const BYTE f = p[i++];
        for (int k = 0; k < 8 && o < n; k++) {
            if (f >> k & 1) {
                if (i + 3 > p.size()) return false;
                const UINT off = p[i] | p[i + 1] << 8, len = p[i + 2] + 4u;
                i += 3;
                if (!off || off > o || o + len > n) return false;
                for (UINT j = 0; j < len; j++, o++) d[o] = d[o - off];
            } else {
                if (i >= p.size()) return false;
                d[o++] = p[i++];
            }
        }
    }
    if (o != n) return false;
    for (UINT j = 1; j < n; j++) d[j] = (BYTE)(d[j] + d[j - 1]);
    for (UINT j = 0; j < n; j++) out[j] = planes ? d[(j & 1) * (n / 2) + j / 2] : d[j];
    return true;
}

static struct {
    IDirect3DTexture9 *area, *search;   // the lookup textures (managed: kept over a device reset)
    IDirect3DTexture9 *edges, *weights, *out;
    IDirect3DSurface9 *edgesS, *weightsS, *outS;
    UINT w, h;
    D3DFORMAT fmt;                      // out: the scene's format
    int srgb;                           // ... read and written as sRGB (blending in linear light)
    IDirect3DPixelShader9 *psEdge, *psBlend, *psNeighbour;
    int shadersFailed;                  // a shader did not compile: off
    int failed;                         // the textures could not be made: tried again 5 s later
    DWORD failedAt;
} g_smaa;
static std::string g_smaaSrc[3];        // edges, blending weights, neighbourhood blending

// The three shaders' sources (before any is compiled: Smaa_Warm's thread keys on them).
static void Smaa_Sources() {
    if (!g_smaaSrc[0].empty()) return;
    const char* mains[3] = {SMAA_MAIN_EDGE, SMAA_MAIN_BLEND, SMAA_MAIN_NEIGHBOUR};
    for (int i = 0; i < 3; i++)
        g_smaaSrc[i] = std::string(SMAA_PRE) + (i == 1 ? "sampler2D s2 : register(s2);\n" : "") + SMAA_HLSL + mains[i];
}

// Compiled ahead on a thread of its own (dof.inc's warm-up).
static void Smaa_Warm() {
    for (const std::string& s : g_smaaSrc) if (!s.empty()) HlslCode(s.c_str(), true);
}

static void SmaaFreeTargets() {
    REL(g_smaa.edgesS); REL(g_smaa.edges);
    REL(g_smaa.weightsS); REL(g_smaa.weights);
    REL(g_smaa.outS); REL(g_smaa.out);
    g_smaa.w = g_smaa.h = 0;
}

// OnRelease_C (through Dof_Release): the device is reset (keepShaders) or released.
static void Smaa_Release(bool keepShaders) {
    SmaaFreeTargets();
    g_smaa.failed = 0;
    if (!keepShaders) {
        REL(g_smaa.area); REL(g_smaa.search);
        REL(g_smaa.psEdge); REL(g_smaa.psBlend); REL(g_smaa.psNeighbour);
    }
}

static bool SmaaShaders(IDirect3DDevice9* d) {
    if (g_smaa.psNeighbour) return true;
    if (g_smaa.shadersFailed || g_smaaSrc[0].empty()) return false;
    const bool ok = MakePS(d, g_smaaSrc[0].c_str(), &g_smaa.psEdge) && MakePS(d, g_smaaSrc[1].c_str(), &g_smaa.psBlend) &&
                    MakePS(d, g_smaaSrc[2].c_str(), &g_smaa.psNeighbour);
    if (!ok) {
        REL(g_smaa.psEdge); REL(g_smaa.psBlend); REL(g_smaa.psNeighbour);
        g_smaa.shadersFailed = 1;
        RLog("SMAA: shaders not compiled, depth of field frames drawn without anti-aliasing");
    }
    return ok;
}

// A lookup texture, A8R8G8B8: AreaTex's two channels into red and alpha, SearchTex's one into red.
static IDirect3DTexture9* SmaaLut(IDirect3DDevice9* d, const char* packed, UINT w, UINT h, bool area) {
    const UINT n = w * h * (area ? 2 : 1);
    std::vector<BYTE> b(n);
    if (!SmaaUnpack(packed, b.data(), n, area)) return 0;
    IDirect3DTexture9* t = 0;
    if (FAILED(d->CreateTexture(w, h, 1, 0, D3DFMT_A8R8G8B8, D3DPOOL_MANAGED, &t, 0))) return 0;
    D3DLOCKED_RECT lr;
    if (FAILED(t->LockRect(0, &lr, 0, 0))) { t->Release(); return 0; }
    for (UINT y = 0; y < h; y++) {
        DWORD* row = (DWORD*)((BYTE*)lr.pBits + y * lr.Pitch);
        for (UINT x = 0; x < w; x++)
            row[x] = area ? D3DCOLOR_ARGB(b[(y * w + x) * 2 + 1], b[(y * w + x) * 2], 0, 0) : D3DCOLOR_ARGB(255, b[y * w + x], 0, 0);
    }
    t->UnlockRect(0);
    return t;
}

static bool SmaaMake(IDirect3DDevice9* d, IDirect3DTexture9** t, IDirect3DSurface9** s, UINT w, UINT h, D3DFORMAT f) {
    if (FAILED(d->CreateTexture(w, h, 1, D3DUSAGE_RENDERTARGET, f, D3DPOOL_DEFAULT, t, 0))) { *t = 0; return false; }
    if (FAILED((*t)->GetSurfaceLevel(0, s))) { REL(*t); return false; }
    return true;
}

static bool SmaaTargets(IDirect3DDevice9* d, UINT w, UINT h, D3DFORMAT fmt) {
    if (g_smaa.out && g_smaa.w == w && g_smaa.h == h && g_smaa.fmt == fmt) return true;
    SmaaFreeTargets();
    if (!g_smaa.area) g_smaa.area = SmaaLut(d, SMAA_AREA_PACKED, SMAA_AREA_W, SMAA_AREA_H, true);
    if (!g_smaa.search) g_smaa.search = SmaaLut(d, SMAA_SEARCH_PACKED, SMAA_SEARCH_W, SMAA_SEARCH_H, false);
    const bool ok = g_smaa.area && g_smaa.search &&
                    SmaaMake(d, &g_smaa.edges, &g_smaa.edgesS, w, h, D3DFMT_A8R8G8B8) &&
                    SmaaMake(d, &g_smaa.weights, &g_smaa.weightsS, w, h, D3DFMT_A8R8G8B8) &&
                    SmaaMake(d, &g_smaa.out, &g_smaa.outS, w, h, fmt);
    if (!ok) { SmaaFreeTargets(); return false; }
    g_smaa.w = w; g_smaa.h = h; g_smaa.fmt = fmt;
    g_smaa.srgb = 0;                    // sRGB reads and writes of the scene's format (8-bit RGB)
    IDirect3D9* d3d = 0;
    D3DDEVICE_CREATION_PARAMETERS cp;
    if ((fmt == D3DFMT_A8R8G8B8 || fmt == D3DFMT_X8R8G8B8) && SUCCEEDED(d->GetDirect3D(&d3d)) && d3d) {
        if (SUCCEEDED(d->GetCreationParameters(&cp)))
            g_smaa.srgb = SUCCEEDED(d3d->CheckDeviceFormat(cp.AdapterOrdinal, cp.DeviceType, D3DFMT_X8R8G8B8,
                                                          D3DUSAGE_RENDERTARGET | D3DUSAGE_QUERY_SRGBREAD | D3DUSAGE_QUERY_SRGBWRITE,
                                                          D3DRTYPE_TEXTURE, fmt));
        d3d->Release();
    }
    return true;
}

static void SmaaSampler(IDirect3DDevice9* d, DWORD s, bool linear) {
    const DWORD f = linear ? D3DTEXF_LINEAR : D3DTEXF_POINT;
    d->SetSamplerState(s, D3DSAMP_MINFILTER, f);
    d->SetSamplerState(s, D3DSAMP_MAGFILTER, f);
    d->SetSamplerState(s, D3DSAMP_MIPFILTER, D3DTEXF_NONE);
    d->SetSamplerState(s, D3DSAMP_ADDRESSU, D3DTADDRESS_CLAMP);
    d->SetSamplerState(s, D3DSAMP_ADDRESSV, D3DTADDRESS_CLAMP);
    d->SetSamplerState(s, D3DSAMP_SRGBTEXTURE, FALSE);
}

static const float SMAA_DEPTH_FAR      = 1000.0f;  // linearized depth's far plane (dof.inc's)
static const float SMAA_DEPTH_STEP     = 0.02f;    // depth edges: steps of 2% of the nearer depth or more ...
static const float SMAA_DEPTH_CONTRAST = 0.01f;    // ... with this much luma contrast across them

// The scene in 'src' (its depth in the INTZ texture 'depth') anti-aliased into a texture of ours (0:
// not done, 'src' as it is). Inside our own passes (SetCommonState); leaves stages 0 - 2 empty.
static IDirect3DTexture9* Smaa_Apply(IDirect3DDevice9* d, IDirect3DTexture9* src, IDirect3DTexture9* depth) {
    D3DSURFACE_DESC sd;
    if (!src || FAILED(src->GetLevelDesc(0, &sd)) || !SmaaShaders(d)) return 0;
    if (g_smaa.failed && GetTickCount() - g_smaa.failedAt < 5000) return 0;
    if (!SmaaTargets(d, sd.Width, sd.Height, sd.Format)) {
        g_smaa.failed = 1;
        g_smaa.failedAt = GetTickCount();
        static int s_logged;
        if (!s_logged++) RLog("SMAA: textures not made (%ux%u, format %d), tried again later", sd.Width, sd.Height, (int)sd.Format);
        return 0;
    }
    g_smaa.failed = 0;
    const UINT w = sd.Width, h = sd.Height;
    // (without the depth: luma edges only, the depth edges' step out of reach)
    const float c[8] = {1.0f / w, 1.0f / h, (float)w, (float)h,
                        SMAA_DEPTH_FAR, depth ? SMAA_DEPTH_STEP : 1e9f, SMAA_DEPTH_CONTRAST, 0.0f};
    HRESULT hr[3];
    // edges
    SmaaSampler(d, 0, false);
    SmaaSampler(d, 1, false);
    hr[0] = Pass(g_smaa.edgesS, w, h, g_smaa.psEdge, src, depth ? depth : src, c, 2);
    // blending weights
    SmaaSampler(d, 0, true);
    SmaaSampler(d, 1, true);
    SmaaSampler(d, 2, false);
    d->SetTexture(2, g_smaa.search);
    hr[1] = Pass(g_smaa.weightsS, w, h, g_smaa.psBlend, g_smaa.edges, g_smaa.area, c, 1);
    d->SetTexture(2, 0);
    // neighbourhood blending
    SmaaSampler(d, 0, true);
    if (g_smaa.srgb) {
        d->SetSamplerState(0, D3DSAMP_SRGBTEXTURE, TRUE);
        d->SetRenderState(D3DRS_SRGBWRITEENABLE, TRUE);
    }
    hr[2] = Pass(g_smaa.outS, w, h, g_smaa.psNeighbour, src, g_smaa.weights, c, 1);
    if (g_smaa.srgb) {
        d->SetSamplerState(0, D3DSAMP_SRGBTEXTURE, FALSE);
        d->SetRenderState(D3DRS_SRGBWRITEENABLE, FALSE);
    }
    d->SetTexture(0, 0);
    d->SetTexture(1, 0);
    for (const HRESULT r : hr)
        if (FAILED(r)) {
            static int s_logged;
            if (!s_logged++) RLog("SMAA: drawing it failed (%08lX)", (unsigned long)r);
            return 0;
        }
    static int s_logged;
    if (!s_logged++) RLog("SMAA: on for the depth of field frames (%ux%u, %s blending, %s edges)", w, h,
                          g_smaa.srgb ? "linear" : "gamma", depth ? "luma and depth" : "luma");
    return g_smaa.out;
}
